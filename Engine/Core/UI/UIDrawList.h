#pragma once

#include <glm/glm.hpp>
#include <cstdint>
#include <memory>
#include <vector>

namespace Engine::Graphics { class IGraphicsTexture; }

namespace Engine::UI
{
// The screen-space UI of one frame as plain draw data (todo.md "Performance:
// the frame as a pipeline", A3). Built on the scene's owner thread in
// preparation (UIRenderer::BuildDrawList: layout, images, line graphs,
// buttons, text runs, clipped and in draw order); the UI pass replays only
// this (UIRenderer::Replay), so recording reads no UI component. No component
// pointers: textures are held by their shared owners until the list goes.
// An image drawn with Nearest filtering (UIImage::filter) has this added to its UVs; UI.hlsl
// takes it off and loads whole texels. Image UVs are otherwise inside 0..1.
constexpr float NearestUvOffset = 4.f;

struct UIDrawVertex
{
    glm::vec2 position{};   // normalized device coordinates
    glm::vec2 uv{};
    glm::vec4 color{ 1.f };
};

// A corner of a box with round corners, a border or a shadow (Components/UI/UIShape, UIShape.hlsl).
struct UIShapeVertex
{
    glm::vec2 position{};   // normalized device coordinates
    glm::vec2 uv{};
    glm::vec4 color{ 1.f };
    glm::vec2 local{};      // from the middle of the box, canvas units
    glm::vec2 half{};       // half the box's size
    // Corner radius; border width (0: filled); how far a shadow fades (0: a sharp edge); round corners (UIShape::CornerBits).
    // Radius below 0: text, whose texture is the glyphs' coverage.
    glm::vec4 shape{ 0.f, 0.f, 0.f, 15.f };
    // Parents with round corners that clip their children: middle and half size of the box, canvas units (half 0: none).
    glm::vec4 clipBox{ 0.f };
    glm::vec4 clipAt{ 0.f };                // this corner in canvas units; the clip box's radius and round corners
    // A shadow leaves out the box that casts it, which would show it through where it is translucent: from the middle of the
    // shadow to that of the box; the box's radius (below 0: nothing left out) and round corners.
    glm::vec4 hole{ 0.f, 0.f, -1.f, 0.f };
};

// A run of vertices with one texture and one pipeline (image, font or shape).
struct UIDrawSegment
{
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> texture;
    uint32_t firstVertex = 0;
    uint32_t vertexCount = 0;
    bool font = false;
    bool shape = false;     // of `shapeVertices`
    int layer = 0;          // UIObject::GetComputedLayer; the list's segments are sorted by it
};

struct UIDrawList
{
    std::vector<UIDrawVertex> vertices;   // triangle list, clipped
    std::vector<UIShapeVertex> shapeVertices;
    std::vector<UIDrawSegment> segments;  // in draw order
    // What the list was built for (aspect of the target, text pixel height).
    float viewportAspect = 1.f;
    float viewportPixelHeight = 0.f;
    bool Empty() const { return segments.empty() || (vertices.empty() && shapeVertices.empty()); }
};
}
