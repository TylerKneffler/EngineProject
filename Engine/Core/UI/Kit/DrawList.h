#pragma once

#include "Core/UI/Kit/Types.h"
#include <string_view>
#include <vector>

namespace Engine::UiKit
{
class FontAtlas;
enum class FontFace : uint8_t;

// What the pixel shader does with a vertex (UiKit.hlsl; ShadePixel in SoftwareRenderer.cpp is the same code).
enum class VertexMode : uint32_t
{
    Solid = 0,      // colour only
    Box = 1,        // rounded box, anti-aliased
    BoxStroke = 2,  // its outline, `stroke` pixels inside the edge
    Shadow = 3,     // rounded box with an edge `softness` pixels wide to each side
    Glyph = 4,      // colour with the texture's alpha as coverage; UVs in texels
    Image = 5,      // texture times colour, cut to the rounded box
    Mesh = 6        // texture times colour
};

enum Corners : uint32_t
{
    CornerTopLeft = 1, CornerTopRight = 2, CornerBottomRight = 4, CornerBottomLeft = 8,
    CornersTop = 3, CornersBottom = 12, CornersLeft = 9, CornersRight = 6, CornersAll = 15, CornersNone = 0
};

struct Vertex
{
    Vec2 position;
    Vec2 uv;
    Color color;
    Vec2 local;             // from the middle of the box, before any rotation
    Vec2 half;              // half the box's size
    float radius = 0.f;
    float stroke = 0.f;
    float softness = 0.f;
    float mode = 0.f;       // VertexMode + 8 * the rounded Corners
};
static_assert(sizeof(Vertex) == 64, "vertex layout (GpuRenderer.cpp, UiKit.hlsl)");

struct DrawCommand
{
    Rect clip;
    TextureId texture = 0;
    uint32_t firstIndex = 0;
    uint32_t indexCount = 0;
};

// Shapes in the order they are drawn. Boxes, lines and circles are distance fields in the pixel shader, so their
// edges, rounded corners and shadows are smooth at any size and cost one quad each.
class DrawList
{
public:
    void Clear(const Rect& surface);
    void PushClip(const Rect& rect, bool intersect = true);
    void PopClip();
    const Rect& Clip() const { return m_clips.back(); }

    void Box(const Rect& rect, const Color& color, float radius = 0.f, uint32_t corners = CornersAll);
    void BoxGradient(const Rect& rect, const Color& top, const Color& bottom, float radius = 0.f,
        uint32_t corners = CornersAll, bool horizontal = false);
    void BoxStroke(const Rect& rect, const Color& color, float radius = 0.f, float width = 1.f,
        uint32_t corners = CornersAll);
    void Shadow(const Rect& rect, const Color& color, float radius, float softness, Vec2 offset = {});
    void Line(Vec2 from, Vec2 to, const Color& color, float width = 1.f);
    void Polyline(const Vec2* points, size_t count, const Color& color, float width = 1.f, bool closed = false);
    void Circle(Vec2 center, float radius, const Color& color);
    void CircleStroke(Vec2 center, float radius, const Color& color, float width = 1.f);
    // Convex; either winding.
    void Polygon(const Vec2* points, size_t count, const Color& color);
    void Image(TextureId texture, const Rect& rect, Vec2 uv0 = { 0.f, 0.f }, Vec2 uv1 = { 1.f, 1.f },
        const Color& tint = {}, float radius = 0.f);
    // Triangles with their own vertices, for meshes and for drawing another UI's output.
    void Mesh(TextureId texture, const Vertex* vertices, size_t vertexCount, const uint32_t* indices, size_t indexCount);
    // One line, `position` at its top left. Returns the width.
    float Text(FontAtlas& fonts, FontFace face, float size, Vec2 position, const Color& color, std::string_view text);

    // A box whose place is known only after what lies on it was drawn.
    size_t PlaceBox(const Color& color);
    void MoveBox(size_t box, const Rect& rect);
    // Turns everything from a vertex on a quarter to the left, for text that reads upwards.
    void TurnLeft(size_t firstVertex, Vec2 center);

    const std::vector<Vertex>& Vertices() const { return m_vertices; }
    const std::vector<uint32_t>& Indices() const { return m_indices; }
    const std::vector<DrawCommand>& Commands() const { return m_commands; }

private:
    void Reserve(TextureId texture, uint32_t indices);
    void Quad(const Rect& rect, const Rect& uv, const Color (&colors)[4], TextureId texture, VertexMode mode, float grow,
        float radius, float stroke, float softness, uint32_t corners);
    std::vector<Vertex> m_vertices;
    std::vector<uint32_t> m_indices;
    std::vector<DrawCommand> m_commands;
    std::vector<Rect> m_clips;
};
}
