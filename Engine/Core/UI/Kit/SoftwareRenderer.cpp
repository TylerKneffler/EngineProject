#include "Core/UI/Kit/SoftwareRenderer.h"
#include "Core/UI/Kit/FontAtlas.h"

namespace Engine::UiKit
{
namespace
{
struct Pixel
{
    Vec2 uv, local, half;
    Color color;
    float radius, stroke, softness;
    uint32_t mode, corners;
};

float BoxDistance(const Pixel& pixel)
{
    const uint32_t corner = pixel.local.x < 0.f ? (pixel.local.y < 0.f ? CornerTopLeft : CornerBottomLeft)
        : (pixel.local.y < 0.f ? CornerTopRight : CornerBottomRight);
    const float radius = pixel.corners & corner ? pixel.radius : 0.f;
    const float x = std::abs(pixel.local.x) - pixel.half.x + radius, y = std::abs(pixel.local.y) - pixel.half.y + radius;
    const float outside = std::sqrt(std::max(x, 0.f) * std::max(x, 0.f) + std::max(y, 0.f) * std::max(y, 0.f));
    return outside + std::min(std::max(x, y), 0.f) - radius;
}

Color ShadePixel(const Pixel& pixel, TextureId texture, const FontAtlas& fonts, const std::function<Color(TextureId, Vec2)>& sample)
{
    Color color = pixel.color;
    const auto mode = static_cast<VertexMode>(pixel.mode);
    if (mode == VertexMode::Glyph)
    {
        const auto x = static_cast<uint32_t>(std::max(pixel.uv.x, 0.f)), y = static_cast<uint32_t>(std::max(pixel.uv.y, 0.f));
        const float coverage = x < fonts.Width() && y < fonts.Height() ? static_cast<float>(fonts.Pixels()[y * fonts.Width() + x]) / 255.f : 0.f;
        return color.Faded(coverage);
    }
    if ((mode == VertexMode::Image || mode == VertexMode::Mesh) && texture && sample)
    {
        const Color texel = sample(texture, pixel.uv);
        color = { color.r * texel.r, color.g * texel.g, color.b * texel.b, color.a * texel.a };
    }
    if (mode == VertexMode::Solid || mode == VertexMode::Mesh) return color;
    const float distance = BoxDistance(pixel);
    float coverage = Saturate(.5f - distance);
    if (mode == VertexMode::BoxStroke) coverage *= Saturate(.5f + distance + pixel.stroke);
    if (mode == VertexMode::Shadow)
    {
        const float t = Saturate(.5f - distance / (2.f * pixel.softness));
        coverage = t * t * (3.f - 2.f * t);
    }
    return color.Faded(coverage);
}

float Edge(Vec2 a, Vec2 b, Vec2 point) { return (b.x - a.x) * (point.y - a.y) - (b.y - a.y) * (point.x - a.x); }
}

void SoftwareImage::Resize(uint32_t newWidth, uint32_t newHeight, const Color& fill)
{
    width = newWidth;
    height = newHeight;
    pixels.resize(static_cast<size_t>(width) * height * 4);
    const uint8_t bytes[4] = { static_cast<uint8_t>(fill.r * 255.f + .5f), static_cast<uint8_t>(fill.g * 255.f + .5f),
        static_cast<uint8_t>(fill.b * 255.f + .5f), 255 };
    for (size_t index = 0; index < pixels.size(); ++index) pixels[index] = bytes[index & 3];
}

void RenderSoftware(SoftwareImage& image, const std::vector<const DrawList*>& lists, const FontAtlas& fonts,
    const std::function<Color(TextureId, Vec2)>& sample)
{
    for (const DrawList* list : lists)
        for (const DrawCommand& command : list->Commands())
            for (uint32_t index = command.firstIndex; index + 2 < command.firstIndex + command.indexCount; index += 3)
            {
                const Vertex* v[3];
                for (uint32_t corner = 0; corner < 3; ++corner) v[corner] = &list->Vertices()[list->Indices()[index + corner]];
                float area = Edge(v[0]->position, v[1]->position, v[2]->position);
                if (area == 0.f) continue;
                if (area < 0.f) { std::swap(v[1], v[2]); area = -area; }
                const auto [x0, x1] = std::minmax({ v[0]->position.x, v[1]->position.x, v[2]->position.x });
                const auto [y0, y1] = std::minmax({ v[0]->position.y, v[1]->position.y, v[2]->position.y });
                const Rect bounds = Rect{ x0, y0, x1, y1 }.Intersected({ std::round(command.clip.x0), std::round(command.clip.y0),
                    std::round(command.clip.x1), std::round(command.clip.y1) })
                    .Intersected({ 0.f, 0.f, static_cast<float>(image.width), static_cast<float>(image.height) });
                // A pixel on an edge that two triangles share belongs to one of them.
                float bias[3];
                for (int edge = 0; edge < 3; ++edge)
                {
                    const Vec2 a = v[(edge + 1) % 3]->position, b = v[(edge + 2) % 3]->position;
                    bias[edge] = (a.y == b.y && b.x > a.x) || b.y < a.y ? 0.f : 1e-5f;
                }
                for (int y = static_cast<int>(bounds.y0); static_cast<float>(y) < bounds.y1; ++y)
                    for (int x = static_cast<int>(bounds.x0); static_cast<float>(x) < bounds.x1; ++x)
                    {
                        const Vec2 point{ static_cast<float>(x) + .5f, static_cast<float>(y) + .5f };
                        if (point.x < bounds.x0 || point.y < bounds.y0 || point.x >= bounds.x1 || point.y >= bounds.y1) continue;
                        float w[3];
                        bool inside = true;
                        for (int edge = 0; edge < 3 && inside; ++edge)
                        {
                            w[edge] = Edge(v[(edge + 1) % 3]->position, v[(edge + 2) % 3]->position, point);
                            inside = w[edge] >= bias[edge];
                        }
                        if (!inside) continue;
                        for (float& weight : w) weight /= area;
                        const auto blend = [&](float Vertex::* member)
                        { return v[0]->*member * w[0] + v[1]->*member * w[1] + v[2]->*member * w[2]; };
                        const auto blend2 = [&](Vec2 Vertex::* member)
                        { return v[0]->*member * w[0] + v[1]->*member * w[1] + v[2]->*member * w[2]; };
                        Pixel pixel;
                        pixel.uv = blend2(&Vertex::uv);
                        pixel.local = blend2(&Vertex::local);
                        pixel.half = v[0]->half;
                        pixel.radius = blend(&Vertex::radius);
                        pixel.stroke = blend(&Vertex::stroke);
                        pixel.softness = blend(&Vertex::softness);
                        pixel.color = { 0.f, 0.f, 0.f, 0.f };
                        for (int corner = 0; corner < 3; ++corner)
                        {
                            const Color& c = v[corner]->color;
                            pixel.color.r += c.r * w[corner]; pixel.color.g += c.g * w[corner];
                            pixel.color.b += c.b * w[corner]; pixel.color.a += c.a * w[corner];
                        }
                        const auto packed = static_cast<uint32_t>(v[0]->mode + .5f);
                        pixel.mode = packed & 7u;
                        pixel.corners = packed >> 3;
                        const Color color = ShadePixel(pixel, command.texture, fonts, sample);
                        const float alpha = Saturate(color.a);
                        if (alpha <= 0.f) continue;
                        uint8_t* target = &image.pixels[(static_cast<size_t>(y) * image.width + static_cast<size_t>(x)) * 4];
                        const float channels[3] = { color.r, color.g, color.b };
                        for (int channel = 0; channel < 3; ++channel)
                            target[channel] = static_cast<uint8_t>(Lerp(static_cast<float>(target[channel]), Saturate(channels[channel]) * 255.f, alpha) + .5f);
                    }
            }
}
}
