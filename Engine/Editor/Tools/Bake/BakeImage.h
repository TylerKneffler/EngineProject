#pragma once

#include <glm/glm.hpp>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

// Images and the orthographic software renderer the asset bakes share
// (impostors, card crowns, tree coverage). Row 0 is the top of an image.
namespace Engine::Editor::Bake
{
struct Image
{
    int width = 0, height = 0, channels = 0;
    std::vector<float> data;

    Image() = default;
    Image(int w, int h, int c, float value = 0.f)
        : width(w), height(h), channels(c), data(size_t(w) * h * c, value) {}
    float* At(int x, int y) { return data.data() + (size_t(y) * width + x) * channels; }
    const float* At(int x, int y) const { return data.data() + (size_t(y) * width + x) * channels; }
    float Mean() const;
};

float SrgbToLinear(float value);
float LinearToSrgb(float value);

// The mean of each factor x factor block.
Image Downsample(const Image& image, int factor);
// Colour where weight is 0 from the weighted average around it.
Image PushPullFill(const Image& color, const Image& weight);
// Unit vectors as a normal map stores them.
Image EncodeNormals(Image normals);
// Three box passes, close to a Gaussian.
Image Blur(const Image& image, int radius);
// 8-bit PNG of a 3 channel image and, when given, an alpha image. Throws.
void WritePng(const std::filesystem::path& path, const Image& color, const Image* alpha, bool toSrgb);

// Linear RGBA, sampled bilinearly and repeating; v = 0 is the top row.
struct Texture
{
    Image rgba;
    glm::vec4 Sample(const glm::dvec2& uv) const;
};

struct SurfaceVertices
{
    std::vector<glm::dvec3> positions, normals;
    std::vector<glm::dvec2> uvs;
    std::vector<glm::dvec3> colors;     // linear; empty: not used
};

// One draw: triangles and their material.
struct Surface
{
    std::shared_ptr<const SurfaceVertices> vertices;
    std::vector<glm::uvec3> triangles;
    std::shared_ptr<const Texture> texture;
    glm::dvec3 baseColor{ 1. };
    double alphaCutoff = 0.;
    double triplanarScale = 0.;     // metres per repeat (Material::triplanarScale); 0: the uvs
};

// An orthographic camera: right, up and forward (toward the camera) are unit
// axes; `low` the image's lower left corner along right and up.
struct View
{
    glm::dvec3 forward{ 0., 0., 1. }, right{ 1., 0., 0. }, up{ 0., 1., 0. };
    glm::dvec2 low{ 0. };
    double scale = 1.;      // pixels per metre
    int width = 0, height = 0;

    // Where the pixel's centre lies, at this depth along forward.
    glm::dvec3 WorldAt(int x, int y, double depth) const;
};
// A view along `forward` with the image's up axis toward `reference`.
View LookAlong(const glm::dvec3& forward, const glm::dvec3& reference);
// The same view framing the square of `radius` round `center`.
View Framed(View view, const glm::dvec3& center, double radius, int pixels);

struct Render
{
    Image albedo, normal;       // linear; world normal turned toward the camera
    Image alpha;                // 1 where something was drawn
    Image depth;                // along forward, larger is nearer; -infinity where nothing was
};
Render Rasterize(const std::vector<Surface>& surfaces, const View& view);
// Only the covered share of the image (0..1).
double CoveredShare(const std::vector<Surface>& surfaces, const View& view);

// The corners of the surfaces' vertices, and the largest distance from their middle.
struct Bounds
{
    glm::dvec3 low{ 0. }, high{ 0. };
    glm::dvec3 Center() const { return (low + high) * .5; }
    double radius = 0.;
};
Bounds BoundsOf(const std::vector<Surface>& surfaces);

// Runs work(0..count-1) on several threads and waits. Throws what one threw.
void Parallel(int count, const std::function<void(int)>& work);
}
