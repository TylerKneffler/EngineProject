#include "Core/UI/Gui/Gui.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace Engine
{
namespace
{
IGuiBackend* s_backend = nullptr;

// Most texts fit the stack buffer.
class Formatted
{
public:
    Formatted(const char* format, va_list arguments)
    {
        va_list again;
        va_copy(again, arguments);
        const int length = std::vsnprintf(m_short, sizeof(m_short), format, arguments);
        if (length >= static_cast<int>(sizeof(m_short)))
        {
            m_long.resize(static_cast<size_t>(length) + 1);
            std::vsnprintf(m_long.data(), m_long.size(), format, again);
        }
        va_end(again);
    }
    const char* Text() const { return m_long.empty() ? m_short : m_long.c_str(); }

private:
    char m_short[512] = {};
    std::string m_long;
};
}

bool GuiFont::IsGlyphInFont(GuiWchar codepoint) const { return Gui::Backend().FontHasGlyph(codepoint); }
GuiVec2 GuiFont::CalcTextSizeA(float size, float, float wrapWidth, const char* text) const
{ return Gui::Backend().CalcTextSize(text, nullptr, false, wrapWidth > 0.f ? wrapWidth : -1.f, size); }

void GuiDrawList::AddEllipse(const GuiVec2& center, const GuiVec2& radius, GuiU32 color, float thickness)
{
    constexpr int count = 32;
    GuiVec2 points[count];
    for (int index = 0; index < count; ++index)
    {
        const float angle = 6.2831853f * static_cast<float>(index) / count;
        points[index] = { center.x + std::cos(angle) * radius.x, center.y + std::sin(angle) * radius.y };
    }
    AddPolyline(points, count, color, GuiDrawFlags_Closed, thickness);
}

void GuiDrawList::AddArc(const GuiVec2& center, float radius, float from, float to, GuiU32 color, float thickness)
{
    GuiVec2 points[33];
    const int segments = std::clamp(static_cast<int>(std::abs(to - from) * (3.f + radius * .35f)), 6, 32);
    for (int index = 0; index <= segments; ++index)
    {
        const float angle = from + (to - from) * static_cast<float>(index) / static_cast<float>(segments);
        points[index] = { center.x + std::cos(angle) * radius, center.y + std::sin(angle) * radius };
    }
    AddPolyline(points, segments + 1, color, 0, thickness);
}

namespace Gui
{
void SetBackend(IGuiBackend* backend) { s_backend = backend; }
bool IsAvailable() { return s_backend != nullptr; }
IGuiBackend& Backend()
{
    if (!s_backend) throw std::logic_error("Editor UI code ran without a UI package (Gui::SetBackend).");
    return *s_backend;
}

#define GUI_FORMATTED(FORMAT) \
    va_list arguments; va_start(arguments, FORMAT); const Formatted text(FORMAT, arguments); va_end(arguments)

void SetTooltip(const char* format, ...) { GUI_FORMATTED(format); Backend().SetTooltip(text.Text()); }
void SetItemTooltip(const char* format, ...) { GUI_FORMATTED(format); Backend().SetItemTooltip(text.Text()); }
void Text(const char* format, ...)
{ GUI_FORMATTED(format); Backend().Text(IGuiBackend::TextKind::Normal, {}, text.Text(), nullptr); }
void TextDisabled(const char* format, ...)
{ GUI_FORMATTED(format); Backend().Text(IGuiBackend::TextKind::Disabled, {}, text.Text(), nullptr); }
void TextWrapped(const char* format, ...)
{ GUI_FORMATTED(format); Backend().Text(IGuiBackend::TextKind::Wrapped, {}, text.Text(), nullptr); }
void TextColored(const GuiVec4& color, const char* format, ...)
{ GUI_FORMATTED(format); Backend().Text(IGuiBackend::TextKind::Colored, color, text.Text(), nullptr); }
#undef GUI_FORMATTED

bool Combo(const char* label, int* current, const char* itemsSeparatedByZeros, int maximumHeight)
{
    std::vector<const char*> items;
    for (const char* item = itemsSeparatedByZeros; *item; item += std::strlen(item) + 1) items.push_back(item);
    return Backend().Combo(label, current, items.data(), static_cast<int>(items.size()), maximumHeight);
}

GuiVec4 ColorConvertU32ToFloat4(GuiU32 color)
{
    constexpr float scale = 1.f / 255.f;
    return { static_cast<float>(color & 255u) * scale, static_cast<float>((color >> 8) & 255u) * scale,
        static_cast<float>((color >> 16) & 255u) * scale, static_cast<float>(color >> 24) * scale };
}

GuiU32 ColorConvertFloat4ToU32(const GuiVec4& color)
{
    const auto byte = [](float value) { return static_cast<GuiU32>(std::clamp(value, 0.f, 1.f) * 255.f + .5f); };
    return byte(color.x) | byte(color.y) << 8 | byte(color.z) << 16 | byte(color.w) << 24;
}

void ColorConvertHSVtoRGB(float h, float s, float v, float& r, float& g, float& b)
{
    if (s == 0.f) { r = g = b = v; return; }
    h = std::fmod(h, 1.f) * 6.f;
    const int sector = static_cast<int>(h);
    const float part = h - static_cast<float>(sector);
    const float p = v * (1.f - s), q = v * (1.f - s * part), t = v * (1.f - s * (1.f - part));
    switch (sector)
    {
    case 0: r = v; g = t; b = p; break;
    case 1: r = q; g = v; b = p; break;
    case 2: r = p; g = v; b = t; break;
    case 3: r = p; g = q; b = v; break;
    case 4: r = t; g = p; b = v; break;
    default: r = v; g = p; b = q; break;
    }
}

GuiU32 GetColorU32(GuiCol index, float alpha)
{
    GuiVec4 color = Backend().GetStyleColor(index);
    color.w *= alpha * Backend().GetAlpha();
    return ColorConvertFloat4ToU32(color);
}
GuiU32 GetColorU32(const GuiVec4& color)
{ return ColorConvertFloat4ToU32({ color.x, color.y, color.z, color.w * Backend().GetAlpha() }); }

const GuiFont* GetFont()
{
    static const GuiFont font;
    return &font;
}
}
}
