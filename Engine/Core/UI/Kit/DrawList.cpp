#include "Core/UI/Kit/DrawList.h"
#include "Core/UI/Kit/FontAtlas.h"

namespace Engine::UiKit
{
void DrawList::Clear(const Rect& surface)
{
    m_vertices.clear();
    m_indices.clear();
    m_commands.clear();
    m_clips.assign(1, surface);
}

void DrawList::PushClip(const Rect& rect, bool intersect)
{
    m_clips.push_back(intersect && !m_clips.empty() ? rect.Intersected(m_clips.back()) : rect);
}

void DrawList::PopClip()
{
    if (m_clips.size() > 1) m_clips.pop_back();
}

void DrawList::Reserve(TextureId texture, uint32_t indices)
{
    // Shapes without a texture join a run that has one, so text on boxes stays one draw.
    if (!m_commands.empty())
    {
        DrawCommand& last = m_commands.back();
        if (last.clip == m_clips.back() && (!texture || !last.texture || last.texture == texture))
        {
            if (texture) last.texture = texture;
            last.indexCount += indices;
            return;
        }
    }
    m_commands.push_back({ m_clips.back(), texture, static_cast<uint32_t>(m_indices.size()), indices });
}

void DrawList::Quad(const Rect& rect, const Rect& uv, const Color (&colors)[4], TextureId texture, VertexMode mode,
    float grow, float radius, float stroke, float softness, uint32_t corners)
{
    const Rect outer = rect.Expanded(grow);
    if (!outer.Overlaps(m_clips.back())) return;
    Reserve(texture, 6);
    const Vec2 center = rect.Center();
    const Vec2 half{ rect.Width() * .5f, rect.Height() * .5f };
    const float uPerPixel = rect.Width() > 0.f ? uv.Width() / rect.Width() : 0.f;
    const float vPerPixel = rect.Height() > 0.f ? uv.Height() / rect.Height() : 0.f;
    const Vec2 points[4] = { { outer.x0, outer.y0 }, { outer.x1, outer.y0 }, { outer.x1, outer.y1 }, { outer.x0, outer.y1 } };
    const uint32_t first = static_cast<uint32_t>(m_vertices.size());
    for (int i = 0; i < 4; ++i)
    {
        Vertex vertex;
        vertex.position = points[i];
        vertex.uv = { uv.x0 + (points[i].x - rect.x0) * uPerPixel, uv.y0 + (points[i].y - rect.y0) * vPerPixel };
        vertex.color = colors[i];
        vertex.local = points[i] - center;
        vertex.half = half;
        vertex.radius = std::min(radius, std::min(half.x, half.y));
        vertex.stroke = stroke;
        vertex.softness = softness;
        vertex.mode = static_cast<float>(static_cast<uint32_t>(mode) + 8u * corners);
        m_vertices.push_back(vertex);
    }
    for (const uint32_t index : { 0u, 1u, 2u, 0u, 2u, 3u }) m_indices.push_back(first + index);
}

void DrawList::Box(const Rect& rect, const Color& color, float radius, uint32_t corners)
{
    if (color.a <= 0.f || rect.IsEmpty()) return;
    Quad(rect, {}, { color, color, color, color }, 0, VertexMode::Box, 1.f, radius, 0.f, 0.f, corners);
}

size_t DrawList::PlaceBox(const Color& color)
{
    Reserve(0, 6);
    const uint32_t first = static_cast<uint32_t>(m_vertices.size());
    Vertex vertex;
    vertex.color = color;
    vertex.mode = static_cast<float>(static_cast<uint32_t>(VertexMode::Solid));
    m_vertices.insert(m_vertices.end(), 4, vertex);
    for (const uint32_t index : { 0u, 1u, 2u, 0u, 2u, 3u }) m_indices.push_back(first + index);
    return first;
}

void DrawList::MoveBox(size_t box, const Rect& rect)
{
    const Vec2 points[4] = { { rect.x0, rect.y0 }, { rect.x1, rect.y0 }, { rect.x1, rect.y1 }, { rect.x0, rect.y1 } };
    for (size_t index = 0; index < 4; ++index) m_vertices[box + index].position = points[index];
}

void DrawList::TurnLeft(size_t firstVertex, Vec2 center)
{
    for (size_t index = firstVertex; index < m_vertices.size(); ++index)
    {
        Vec2& position = m_vertices[index].position;
        position = { center.x + (position.y - center.y), center.y - (position.x - center.x) };
    }
}

void DrawList::BoxGradient(const Rect& rect, const Color& top, const Color& bottom, float radius, uint32_t corners,
    bool horizontal)
{
    if (rect.IsEmpty()) return;
    if (horizontal)
        Quad(rect, {}, { top, bottom, bottom, top }, 0, VertexMode::Box, 1.f, radius, 0.f, 0.f, corners);
    else
        Quad(rect, {}, { top, top, bottom, bottom }, 0, VertexMode::Box, 1.f, radius, 0.f, 0.f, corners);
}

void DrawList::BoxStroke(const Rect& rect, const Color& color, float radius, float width, uint32_t corners)
{
    if (color.a <= 0.f || rect.IsEmpty() || width <= 0.f) return;
    Quad(rect, {}, { color, color, color, color }, 0, VertexMode::BoxStroke, 1.f, radius, width, 0.f, corners);
}

void DrawList::Shadow(const Rect& rect, const Color& color, float radius, float softness, Vec2 offset)
{
    if (color.a <= 0.f || rect.IsEmpty()) return;
    Quad(rect.Offset(offset), {}, { color, color, color, color }, 0, VertexMode::Shadow, softness, radius, 0.f,
        std::max(softness, .001f), CornersAll);
}

void DrawList::Line(Vec2 from, Vec2 to, const Color& color, float width)
{
    const Vec2 delta = to - from;
    const float length = std::sqrt(delta.x * delta.x + delta.y * delta.y);
    if (length <= 0.f || color.a <= 0.f) return;
    // Thinner than a pixel: a pixel wide and fainter.
    const float drawn = std::max(width, 1.f);
    const Color shade = color.Faded(std::min(width, 1.f));
    const Vec2 along = delta * (1.f / length), across{ -along.y, along.x };
    const Vec2 half{ length * .5f, drawn * .5f };
    const Vec2 center = (from + to) * .5f;
    const float reach = std::max(half.x, half.y) + 2.f;
    if (!Rect{ center.x - reach, center.y - reach, center.x + reach, center.y + reach }.Overlaps(m_clips.back())) return;
    Reserve(0, 6);
    const uint32_t first = static_cast<uint32_t>(m_vertices.size());
    for (const Vec2 corner : { Vec2{ -1.f, -1.f }, Vec2{ 1.f, -1.f }, Vec2{ 1.f, 1.f }, Vec2{ -1.f, 1.f } })
    {
        Vertex vertex;
        vertex.local = { corner.x * (half.x + 1.f), corner.y * (half.y + 1.f) };
        vertex.position = center + along * vertex.local.x + across * vertex.local.y;
        vertex.color = shade;
        vertex.half = half;
        vertex.mode = static_cast<float>(static_cast<uint32_t>(VertexMode::Box));
        m_vertices.push_back(vertex);
    }
    for (const uint32_t index : { 0u, 1u, 2u, 0u, 2u, 3u }) m_indices.push_back(first + index);
}

void DrawList::Polyline(const Vec2* points, size_t count, const Color& color, float width, bool closed)
{
    for (size_t i = 0; i + 1 < count; ++i)
    {
        Line(points[i], points[i + 1], color, width);
        // Fills the wedge between two thick segments.
        if (width >= 1.5f && i + 2 < count) Circle(points[i + 1], width * .5f, color);
    }
    if (closed && count > 2) Line(points[count - 1], points[0], color, width);
}

void DrawList::Circle(Vec2 center, float radius, const Color& color)
{
    Box({ center.x - radius, center.y - radius, center.x + radius, center.y + radius }, color, radius);
}

void DrawList::CircleStroke(Vec2 center, float radius, const Color& color, float width)
{
    BoxStroke({ center.x - radius, center.y - radius, center.x + radius, center.y + radius }, color, radius, width);
}

void DrawList::Polygon(const Vec2* points, size_t count, const Color& color)
{
    if (count < 3 || color.a <= 0.f) return;
    float area = 0.f;
    Rect bounds{ points[0].x, points[0].y, points[0].x, points[0].y };
    for (size_t i = 0; i < count; ++i)
    {
        const Vec2 a = points[i], b = points[(i + 1) % count];
        area += a.x * b.y - b.x * a.y;
        bounds = { std::min(bounds.x0, a.x), std::min(bounds.y0, a.y), std::max(bounds.x1, a.x), std::max(bounds.y1, a.y) };
    }
    if (area == 0.f || !bounds.Expanded(1.f).Overlaps(m_clips.back())) return;
    const float side = area > 0.f ? 1.f : -1.f;
    Reserve(0, static_cast<uint32_t>((count - 2) * 3 + count * 6));
    const uint32_t first = static_cast<uint32_t>(m_vertices.size());
    // Half a pixel in at full colour, half a pixel out at none.
    for (size_t i = 0; i < count; ++i)
    {
        const Vec2 previous = points[(i + count - 1) % count], here = points[i], next = points[(i + 1) % count];
        const auto normal = [side](Vec2 a, Vec2 b)
        {
            const Vec2 edge = b - a;
            const float length = std::max(std::sqrt(edge.x * edge.x + edge.y * edge.y), .0001f);
            return Vec2{ edge.y / length * side, -edge.x / length * side };
        };
        const Vec2 n0 = normal(previous, here), n1 = normal(here, next);
        Vec2 miter = (n0 + n1) * .5f;
        const float squared = std::max(miter.x * miter.x + miter.y * miter.y, .2f);
        miter = miter * (.5f / squared);
        for (const float direction : { -1.f, 1.f })
        {
            Vertex vertex;
            vertex.position = here + miter * direction;
            vertex.color = direction < 0.f ? color : color.WithAlpha(0.f);
            m_vertices.push_back(vertex);
        }
    }
    const uint32_t corners = static_cast<uint32_t>(count);
    for (uint32_t i = 1; i + 1 < corners; ++i)
        for (const uint32_t index : { 0u, i, i + 1u }) m_indices.push_back(first + index * 2u);
    for (uint32_t i = 0; i < corners; ++i)
    {
        const uint32_t inner0 = first + i * 2u, inner1 = first + ((i + 1u) % corners) * 2u;
        for (const uint32_t index : { inner0, inner0 + 1u, inner1 + 1u, inner0, inner1 + 1u, inner1 }) m_indices.push_back(index);
    }
}

void DrawList::Image(TextureId texture, const Rect& rect, Vec2 uv0, Vec2 uv1, const Color& tint, float radius)
{
    if (!texture || rect.IsEmpty()) return;
    // No grown edge: it would sample outside the image's part of the texture.
    Quad(rect, { uv0.x, uv0.y, uv1.x, uv1.y }, { tint, tint, tint, tint }, texture, VertexMode::Image, 0.f, radius, 0.f, 0.f,
        CornersAll);
}

void DrawList::Mesh(TextureId texture, const Vertex* vertices, size_t vertexCount, const uint32_t* indices,
    size_t indexCount)
{
    if (!vertexCount || !indexCount) return;
    Reserve(texture, static_cast<uint32_t>(indexCount));
    const uint32_t first = static_cast<uint32_t>(m_vertices.size());
    m_vertices.insert(m_vertices.end(), vertices, vertices + vertexCount);
    for (size_t i = 0; i < indexCount; ++i) m_indices.push_back(first + indices[i]);
}

float DrawList::Text(FontAtlas& fonts, FontFace face, float size, Vec2 position, const Color& color, std::string_view text)
{
    if (text.empty()) return 0.f;
    const float height = fonts.LineHeight(face, size);
    const Rect& clip = m_clips.back();
    if (position.y > clip.y1 || position.y + height < clip.y0 || position.x > clip.x1)
        return fonts.Measure(face, size, text);
    const float baseline = std::round(position.y + fonts.Ascent(face, size));
    float x = position.x;
    uint32_t previous = 0;
    size_t offset = 0;
    while (offset < text.size())
    {
        const uint32_t codepoint = DecodeUtf8(text, offset);
        x += fonts.Kerning(face, size, previous, codepoint);
        previous = codepoint;
        const float whole = std::floor(x);
        // One of four glyph images a quarter of a pixel apart, each drawn texel on pixel: sharp and evenly spaced.
        const Glyph& glyph = fonts.GetGlyph(face, size, codepoint, x - whole);
        if (glyph.width && x < clip.x1 && x + glyph.advance + size > clip.x0)
        {
            const Rect quad = Rect::FromSize({ whole + glyph.offsetX, baseline + glyph.offsetY },
                { static_cast<float>(glyph.width), static_cast<float>(glyph.height) });
            const Rect uv = Rect::FromSize({ static_cast<float>(glyph.atlasX), static_cast<float>(glyph.atlasY) },
                { static_cast<float>(glyph.width), static_cast<float>(glyph.height) });
            Quad(quad, uv, { color, color, color, color }, FontTexture, VertexMode::Glyph, 0.f, 0.f, 0.f, 0.f, CornersNone);
        }
        x += glyph.advance;
    }
    return x - position.x;
}
}
