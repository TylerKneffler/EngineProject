#pragma once

#include "Core/UI/Kit/Context.h"

namespace Engine::UiKit
{
// GuiDrawList on one of the toolkit's draw lists.
class Context::ListAdapter final : public GuiDrawList
{
public:
    ListAdapter(Context& context, DrawList& list) : m_context(context), m_list(list) {}
    using GuiDrawList::AddText;

    void PushClipRect(const GuiVec2& a, const GuiVec2& b, bool intersect) override { m_list.PushClip({ a.x, a.y, b.x, b.y }, intersect); }
    void PopClipRect() override { m_list.PopClip(); }
    GuiVec2 GetClipRectMin() const override { return { m_list.Clip().x0, m_list.Clip().y0 }; }
    GuiVec2 GetClipRectMax() const override { return { m_list.Clip().x1, m_list.Clip().y1 }; }
    void AddLine(const GuiVec2& a, const GuiVec2& b, GuiU32 color, float thickness) override
    { m_list.Line(ToVec(a), ToVec(b), ToColor(color), thickness); }
    void AddRect(const GuiVec2& a, const GuiVec2& b, GuiU32 color, float rounding, GuiDrawFlags flags, float thickness) override
    { m_list.BoxStroke({ a.x, a.y, b.x, b.y }, ToColor(color), rounding, thickness, ToCorners(flags)); }
    void AddRectFilled(const GuiVec2& a, const GuiVec2& b, GuiU32 color, float rounding, GuiDrawFlags flags) override
    { m_list.Box(Ordered(a, b), ToColor(color), rounding, ToCorners(flags)); }
    void AddRectFilledMultiColor(const GuiVec2& a, const GuiVec2& b, GuiU32 topLeft, GuiU32 topRight, GuiU32 bottomRight,
        GuiU32 bottomLeft) override
    {
        const GuiVec2 corners[] = { a, { b.x, a.y }, b, { a.x, b.y } };
        const GuiU32 colors[] = { topLeft, topRight, bottomRight, bottomLeft };
        Vertex vertices[4];
        for (int index = 0; index < 4; ++index)
        {
            vertices[index].position = ToVec(corners[index]);
            vertices[index].color = ToColor(colors[index]);
        }
        const uint32_t indices[] = { 0, 1, 2, 0, 2, 3 };
        m_list.Mesh(0, vertices, 4, indices, 6);
    }
    void AddCircle(const GuiVec2& center, float radius, GuiU32 color, int, float thickness) override
    { m_list.CircleStroke(ToVec(center), radius + thickness * .5f, ToColor(color), thickness); }
    void AddCircleFilled(const GuiVec2& center, float radius, GuiU32 color, int) override
    { m_list.Circle(ToVec(center), radius, ToColor(color)); }
    void AddPolyline(const GuiVec2* points, int count, GuiU32 color, GuiDrawFlags flags, float thickness) override
    {
        static_assert(sizeof(GuiVec2) == sizeof(Vec2));
        m_list.Polyline(reinterpret_cast<const Vec2*>(points), static_cast<size_t>(std::max(count, 0)), ToColor(color), thickness,
            (flags & GuiDrawFlags_Closed) != 0);
    }
    void AddConvexPolyFilled(const GuiVec2* points, int count, GuiU32 color) override
    { m_list.Polygon(reinterpret_cast<const Vec2*>(points), static_cast<size_t>(std::max(count, 0)), ToColor(color)); }
    void AddText(const GuiFont*, float size, const GuiVec2& position, GuiU32 color, const char* begin, const char* end) override
    {
        std::string_view text = end ? std::string_view(begin, static_cast<size_t>(end - begin)) : std::string_view(begin);
        const float em = m_context.EmOf(size);
        Vec2 at = ToVec(position);
        while (true)
        {
            const size_t newLine = text.find('\n');
            m_list.Text(m_context.m_fonts, FontFace::Regular, em, at, ToColor(color), text.substr(0, newLine));
            if (newLine == std::string_view::npos) return;
            text.remove_prefix(newLine + 1);
            at.y += size > 0.f ? size : m_context.m_lineHeight;
        }
    }
    void AddTextUpwards(const GuiVec2& center, GuiU32 color, const char* text) override
    {
        const float width = m_context.TextWidth(text);
        const size_t first = m_list.Vertices().size();
        m_list.Text(m_context.m_fonts, FontFace::Regular, m_context.m_theme.textSize,
            { std::round(center.x - width * .5f), std::round(center.y - m_context.m_lineHeight * .5f) }, ToColor(color), text);
        m_list.TurnLeft(first, ToVec(center));
    }
    void AddImage(GuiTextureID texture, const GuiVec2& a, const GuiVec2& b, const GuiVec2& uv0, const GuiVec2& uv1, GuiU32 color) override
    { m_list.Image(texture, { a.x, a.y, b.x, b.y }, ToVec(uv0), ToVec(uv1), ToColor(color)); }
    void AddImageRounded(GuiTextureID texture, const GuiVec2& a, const GuiVec2& b, const GuiVec2& uv0, const GuiVec2& uv1,
        GuiU32 color, float rounding, GuiDrawFlags) override
    { m_list.Image(texture, { a.x, a.y, b.x, b.y }, ToVec(uv0), ToVec(uv1), ToColor(color), rounding); }

private:
    static Rect Ordered(const GuiVec2& a, const GuiVec2& b)
    { return { std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y) }; }
    static uint32_t ToCorners(GuiDrawFlags flags)
    {
        if (!(flags & GuiDrawFlags_RoundCornersAll)) return CornersAll;
        uint32_t corners = 0;
        if (flags & 0x10) corners |= CornerTopLeft;
        if (flags & 0x20) corners |= CornerTopRight;
        if (flags & 0x40) corners |= CornerBottomLeft;
        if (flags & 0x80) corners |= CornerBottomRight;
        return corners;
    }

    Context& m_context;
    DrawList& m_list;
};
}
