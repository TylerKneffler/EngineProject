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

// A run of vertices with one texture and one pipeline (image or font).
struct UIDrawSegment
{
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> texture;
    uint32_t firstVertex = 0;
    uint32_t vertexCount = 0;
    bool font = false;
};

struct UIDrawList
{
    std::vector<UIDrawVertex> vertices;   // triangle list, clipped
    std::vector<UIDrawSegment> segments;  // in draw order
    // What the list was built for (aspect of the target, text pixel height).
    float viewportAspect = 1.f;
    float viewportPixelHeight = 0.f;
    bool Empty() const { return vertices.empty() || segments.empty(); }
};
}
