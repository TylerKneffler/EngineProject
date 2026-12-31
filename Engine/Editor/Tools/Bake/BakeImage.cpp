#include "pch.h"
#include "Core/Platform/WinApi.h"
#include "Editor/Tools/Bake/BakeImage.h"

#include "Editor/Core/Paint/PngPaintWriter.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <limits>
#include <mutex>
#include <numeric>
#include <stdexcept>
#include <thread>

namespace Engine::Editor::Bake
{
float Image::Mean() const
{
    return data.empty() ? 0.f : float(std::accumulate(data.begin(), data.end(), 0.) / double(data.size()));
}

float SrgbToLinear(float value)
{
    return value <= .04045f ? value / 12.92f : std::pow((value + .055f) / 1.055f, 2.4f);
}

float LinearToSrgb(float value)
{
    value = std::clamp(value, 0.f, 1.f);
    return value <= .0031308f ? value * 12.92f : 1.055f * std::pow(value, 1.f / 2.4f) - .055f;
}

Image Downsample(const Image& image, int factor)
{
    Image out(image.width / factor, image.height / factor, image.channels);
    const float share = 1.f / float(factor * factor);
    for (int y = 0; y < out.height; ++y)
        for (int x = 0; x < out.width; ++x)
        {
            float* target = out.At(x, y);
            for (int row = 0; row < factor; ++row)
                for (int column = 0; column < factor; ++column)
                {
                    const float* source = image.At(x * factor + column, y * factor + row);
                    for (int channel = 0; channel < image.channels; ++channel) target[channel] += source[channel] * share;
                }
        }
    return out;
}

Image PushPullFill(const Image& color, const Image& weight)
{
    struct Level { Image sum, weight; };
    std::vector<Level> levels(1);
    levels[0].weight = weight;
    levels[0].sum = color;
    for (size_t pixel = 0; pixel < weight.data.size(); ++pixel)
        for (int channel = 0; channel < color.channels; ++channel)
            levels[0].sum.data[pixel * color.channels + channel] *= weight.data[pixel];
    while (std::min(levels.back().weight.width, levels.back().weight.height) > 1)
    {
        Level half{ Downsample(levels.back().sum, 2), Downsample(levels.back().weight, 2) };
        levels.push_back(std::move(half));
    }
    Image filled;
    for (size_t index = levels.size(); index-- > 0;)
    {
        const Level& level = levels[index];
        Image next(level.weight.width, level.weight.height, color.channels);
        for (int y = 0; y < next.height; ++y)
            for (int x = 0; x < next.width; ++x)
            {
                const float own = *level.weight.At(x, y), share = filled.data.empty() ? 1.f : std::clamp(own, 0.f, 1.f);
                const float* around = filled.data.empty() ? nullptr
                    : filled.At(std::min(x / 2, filled.width - 1), std::min(y / 2, filled.height - 1));
                for (int channel = 0; channel < color.channels; ++channel)
                    next.At(x, y)[channel] = level.sum.At(x, y)[channel] / std::max(own, 1e-8f) * share +
                        (around ? around[channel] * (1.f - share) : 0.f);
            }
        filled = std::move(next);
    }
    return filled;
}

Image EncodeNormals(Image normals)
{
    for (size_t pixel = 0; pixel + 2 < normals.data.size(); pixel += 3)
    {
        float* n = normals.data.data() + pixel;
        n[2] += 1e-6f;
        const float length = std::max(std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]), 1e-12f);
        for (int axis = 0; axis < 3; ++axis) n[axis] = n[axis] / length * .5f + .5f;
    }
    return normals;
}

Image Blur(const Image& image, int radius)
{
    Image out = image;
    const double share = 1. / double(2 * radius + 1);
    for (int pass = 0; pass < 6; ++pass)
    {
        const bool rows = pass % 2 == 0;
        const Image source = out;
        const int length = rows ? image.width : image.height, lines = rows ? image.height : image.width;
        for (int line = 0; line < lines; ++line)
            for (int channel = 0; channel < image.channels; ++channel)
            {
                const auto read = [&](int at) {
                    at = std::clamp(at, 0, length - 1);
                    return double((rows ? source.At(at, line) : source.At(line, at))[channel]);
                };
                double sum = 0.;
                for (int at = -radius; at <= radius; ++at) sum += read(at);
                for (int at = 0; at < length; ++at)
                {
                    (rows ? out.At(at, line) : out.At(line, at))[channel] = float(sum * share);
                    sum += read(at + radius + 1) - read(at - radius);
                }
            }
    }
    return out;
}

void WritePng(const std::filesystem::path& path, const Image& color, const Image* alpha, bool toSrgb)
{
    std::vector<uint8_t> rgba(size_t(color.width) * color.height * 4, 255);
    const auto store = [](float value) { return uint8_t(std::clamp(value, 0.f, 1.f) * 255.f + .5f); };
    for (size_t pixel = 0; pixel < rgba.size() / 4; ++pixel)
    {
        for (int channel = 0; channel < 3; ++channel)
        {
            const float value = color.data[pixel * color.channels + channel];
            rgba[pixel * 4 + channel] = store(toSrgb ? LinearToSrgb(value) : value);
        }
        if (alpha) rgba[pixel * 4 + 3] = store(alpha->data[pixel]);
    }
    std::filesystem::create_directories(path.parent_path());
    std::string error;
    if (!Paint::SavePng(path, uint32_t(color.width), uint32_t(color.height), rgba, error)) throw std::runtime_error(error);
}

glm::vec4 Texture::Sample(const glm::dvec2& uv) const
{
    const double u = (uv.x - std::floor(uv.x)) * rgba.width - .5, v = (uv.y - std::floor(uv.y)) * rgba.height - .5;
    const int left = int(std::floor(u)), top = int(std::floor(v));
    const float fx = float(u - left), fy = float(v - top);
    const auto wrap = [](int value, int size) { return (value % size + size) % size; };
    const int x0 = wrap(left, rgba.width), x1 = wrap(left + 1, rgba.width);
    const int y0 = wrap(top, rgba.height), y1 = wrap(top + 1, rgba.height);
    const float *a = rgba.At(x0, y0), *b = rgba.At(x1, y0), *c = rgba.At(x0, y1), *d = rgba.At(x1, y1);
    glm::vec4 result;
    for (int channel = 0; channel < 4; ++channel)
        result[channel] = (a[channel] * (1.f - fx) + b[channel] * fx) * (1.f - fy) +
            (c[channel] * (1.f - fx) + d[channel] * fx) * fy;
    return result;
}

glm::dvec3 View::WorldAt(int x, int y, double depth) const
{
    return right * (low.x + (x + .5) / scale) + up * (low.y + (height - y - .5) / scale) + forward * depth;
}

View LookAlong(const glm::dvec3& forward, const glm::dvec3& reference)
{
    View view;
    view.forward = glm::normalize(forward);
    view.right = glm::normalize(glm::cross(reference, view.forward));
    view.up = glm::cross(view.forward, view.right);
    return view;
}

View Framed(View view, const glm::dvec3& center, double radius, int pixels)
{
    view.low = { glm::dot(center, view.right) - radius, glm::dot(center, view.up) - radius };
    view.scale = pixels / (2. * radius);
    view.width = view.height = pixels;
    return view;
}

namespace
{
// ObjectMaterialSampling.hlsli SampleTriplanar, in the object's frame (the
// shader projects in the world's).
glm::vec4 SampleTriplanar(const Texture& texture, const glm::dvec3& position, const glm::dvec3& normal)
{
    glm::dvec3 weights = glm::pow(glm::abs(normal), glm::dvec3(4.));
    weights /= std::max(weights.x + weights.y + weights.z, 1e-5);
    weights = glm::clamp((weights - .04) / .96, 0., 1.);
    weights /= std::max(weights.x + weights.y + weights.z, 1e-5);
    const glm::dvec2 uvs[3]{ { position.z, -position.y }, { position.x, position.z }, { position.x, -position.y } };
    glm::vec4 result(0.f);
    for (int axis = 0; axis < 3; ++axis)
        if (weights[axis] > 0.) result += texture.Sample(uvs[axis]) * float(weights[axis]);
    return result;
}
}

Render Rasterize(const std::vector<Surface>& surfaces, const View& view)
{
    Render out;
    out.albedo = out.normal = Image(view.width, view.height, 3);
    out.alpha = Image(view.width, view.height, 1);
    out.depth = Image(view.width, view.height, 1, -std::numeric_limits<float>::infinity());
    std::vector<glm::dvec3> screen;
    for (const Surface& surface : surfaces)
    {
        const SurfaceVertices& vertices = *surface.vertices;
        screen.resize(vertices.positions.size());
        for (size_t index = 0; index < screen.size(); ++index)
        {
            const glm::dvec3& position = vertices.positions[index];
            screen[index] = { (glm::dot(position, view.right) - view.low.x) * view.scale,
                view.height - (glm::dot(position, view.up) - view.low.y) * view.scale, glm::dot(position, view.forward) };
        }
        for (const glm::uvec3& triangle : surface.triangles)
        {
            const glm::dvec3 &a = screen[triangle.x], &b = screen[triangle.y], &c = screen[triangle.z];
            const double area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
            if (std::abs(area) < 1e-12) continue;
            const int x0 = std::max(0, int(std::floor(std::min({ a.x, b.x, c.x }))));
            const int x1 = std::min(view.width - 1, int(std::ceil(std::max({ a.x, b.x, c.x }))));
            const int y0 = std::max(0, int(std::floor(std::min({ a.y, b.y, c.y }))));
            const int y1 = std::min(view.height - 1, int(std::ceil(std::max({ a.y, b.y, c.y }))));
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x)
                {
                    const double px = x + .5, py = y + .5;
                    const double wa = ((b.x - px) * (c.y - py) - (c.x - px) * (b.y - py)) / area;
                    const double wb = ((c.x - px) * (a.y - py) - (a.x - px) * (c.y - py)) / area;
                    const double wc = 1. - wa - wb;
                    if (wa < -1e-6 || wb < -1e-6 || wc < -1e-6) continue;
                    const float depth = float(wa * a.z + wb * b.z + wc * c.z);
                    if (!(depth > *out.depth.At(x, y))) continue;
                    glm::dvec3 color = surface.baseColor;
                    if (surface.texture)
                    {
                        const auto blend = [&](const auto& values) { return values[triangle.x] * wa + values[triangle.y] * wb + values[triangle.z] * wc; };
                        const glm::vec4 texel = surface.triplanarScale > 0.
                            ? SampleTriplanar(*surface.texture, blend(vertices.positions) / surface.triplanarScale, glm::normalize(blend(vertices.normals)))
                            : surface.texture->Sample(blend(vertices.uvs));
                        if (texel.a < surface.alphaCutoff) continue;
                        color *= glm::dvec3(texel);
                    }
                    if (!vertices.colors.empty())
                        color *= vertices.colors[triangle.x] * wa + vertices.colors[triangle.y] * wb + vertices.colors[triangle.z] * wc;
                    glm::dvec3 normal = vertices.normals[triangle.x] * wa + vertices.normals[triangle.y] * wb +
                        vertices.normals[triangle.z] * wc;
                    normal /= std::max(glm::length(normal), 1e-12);
                    // Two-sided cards face the camera.
                    if (glm::dot(normal, view.forward) < 0.) normal = -normal;
                    *out.depth.At(x, y) = depth;
                    *out.alpha.At(x, y) = 1.f;
                    for (int channel = 0; channel < 3; ++channel)
                    {
                        out.albedo.At(x, y)[channel] = float(color[channel]);
                        out.normal.At(x, y)[channel] = float(normal[channel]);
                    }
                }
        }
    }
    return out;
}

double CoveredShare(const std::vector<Surface>& surfaces, const View& view)
{
    return Rasterize(surfaces, view).alpha.Mean();
}

Bounds BoundsOf(const std::vector<Surface>& surfaces)
{
    Bounds bounds;
    bounds.low = glm::dvec3(std::numeric_limits<double>::max());
    bounds.high = -bounds.low;
    for (const Surface& surface : surfaces)
        for (const auto& position : surface.vertices->positions)
        {
            bounds.low = glm::min(bounds.low, position);
            bounds.high = glm::max(bounds.high, position);
        }
    if (bounds.low.x > bounds.high.x) throw std::runtime_error("The meshes have no vertices.");
    for (const Surface& surface : surfaces)
        for (const auto& position : surface.vertices->positions)
            bounds.radius = std::max(bounds.radius, glm::length(position - bounds.Center()));
    return bounds;
}

void Parallel(int count, const std::function<void(int)>& work)
{
    std::atomic<int> next{ 0 };
    std::mutex mutex;
    std::exception_ptr failure;
    const auto run = [&]
    {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        for (int index = next++; index < count; index = next++)
            try { work(index); }
            catch (...)
            {
                std::lock_guard lock(mutex);
                if (!failure) failure = std::current_exception();
                next = count;
            }
    };
    // Some cores stay free for the editor.
    const int threads = std::clamp(int(std::thread::hardware_concurrency()) * 3 / 4, 1, std::max(count, 1));
    std::vector<std::thread> workers;
    for (int index = 0; index < threads; ++index) workers.emplace_back(run);
    for (auto& worker : workers) worker.join();
    if (failure) std::rethrow_exception(failure);
}
}
