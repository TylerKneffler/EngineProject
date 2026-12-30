#include "Core/UI/Kit/Context.h"

#include <algorithm>
#include <cfloat>
#include <cstring>

// Text, buttons, choices, menus and trees.
namespace Engine::UiKit
{
Context::ButtonState Context::ButtonBehavior(const Rect& rect, Id id, GuiButtonFlags buttons, bool onPress)
{
    ButtonState state;
    if (id == m_activeId) m_activeSeen = true;
    state.hovered = ItemHoverable(rect, id);
    if (!buttons) buttons = 1;
    if (state.hovered && !m_activeId)
        for (int button = 0; button < 3; ++button)
            if ((buttons & (1 << button)) && m_mouseClicked[button])
            {
                SetActive(id);
                m_activeButton = button;
                state.pressed = onPress;
                break;
            }
    if (m_activeId == id && m_activeId)
    {
        if (m_mouseDown[m_activeButton]) state.held = true;
        else
        {
            const bool dragged = m_drag.active && m_drag.source == id;
            if (state.hovered && !onPress && !dragged && m_mouseReleased[m_activeButton]) state.pressed = true;
            SetActive(0);
        }
    }
    return state;
}

// ---- Text ----
void Context::Text(TextKind kind, const GuiVec4& color, const char* begin, const char* end)
{
    if (!begin) return;
    Layout& layout = Current().layout;
    const std::string_view text = end ? std::string_view(begin, static_cast<size_t>(end - begin)) : std::string_view(begin);
    float wrap = -1.f;
    if (kind == TextKind::Wrapped) wrap = 0.f;
    if (!layout.wraps.empty()) wrap = layout.wraps.back();
    if (Current().fitX > 0 && Current().flags & GuiWindowFlags_AlwaysAutoResize && wrap == 0.f) wrap = m_lineHeight * 26.f + layout.cursor.x - Current().rect.x0;
    float width = 0.f;
    if (wrap >= 0.f)
        width = std::max((wrap > 0.f ? Current().rect.x0 - Current().shownScroll.x + wrap : layout.work.x1) - layout.cursor.x, 20.f);
    const Vec2 position{ layout.cursor.x, layout.cursor.y + layout.baseline };
    const Color shade = kind == TextKind::Colored ? Color{ color.x, color.y, color.z, color.w * m_alpha }
        : Style(kind == TextKind::Disabled ? GuiCol_TextDisabled : GuiCol_Text);
    if (width <= 0.f && text.find('\n') == std::string_view::npos)
    {
        const Vec2 size{ TextWidth(text), m_lineHeight };
        ItemSize(size, 0.f);
        if (ItemAdd(Rect::FromSize(position, size), 0)) DrawLabel(position, shade, text);
    }
    else
    {
        // A long text costs only the lines that show.
        const Rect clip = Draw().Clip();
        float y = position.y;
        const float widest = WrapLines(text, width, [&](std::string_view line, float)
        {
            if (y + m_lineHeight >= clip.y0 && y <= clip.y1) DrawLabel({ position.x, y }, shade, line);
            y += m_lineHeight;
        });
        const Vec2 size{ widest, y - position.y };
        ItemSize(size, 0.f);
        ItemAdd(Rect::FromSize(position, size), 0);
    }
    if (m_recording) Record(WidgetKind::Text, std::string(text).c_str());
}

void Context::LabelText(const char* label, const char* text)
{
    const Id id = MakeId(label);
    const Row row = FieldRow(label, id);
    if (!ItemAdd(row.field, 0)) return;
    DrawTextIn(row.field, Style(GuiCol_Text), text);
    FieldLabel(row, label);
    const std::string shown(Visible(label));
    Record(WidgetKind::Text, (shown.empty() ? text : shown + " " + text).c_str());
}

void Context::Separator()
{
    Layout& layout = Current().layout;
    if (layout.menuBar)
    {
        const float x = layout.cursor.x + 2.f;
        Draw().Line({ x, layout.cursor.y + 1.f }, { x, layout.cursor.y + m_lineHeight - 1.f }, Style(GuiCol_Separator));
        ItemSize({ 5.f, m_lineHeight });
        return;
    }
    if (layout.sameLine) NewLine();
    const float room = 2.f * m_scale;
    // Menu rows touch each other, so the gap that others leave before the line is missing.
    const Window::Role role = Current().root->role;
    if (role == Window::Role::Menu || role == Window::Role::Popup) layout.cursor.y += m_style.ItemSpacing.y;
    const Rect rect{ layout.start.x + layout.indent, layout.cursor.y, layout.work.x1, layout.cursor.y + room * 2.f + 1.f };
    ItemSize({ 0.f, rect.Height() });
    if (!ItemAdd(rect, 0)) return;
    const float y = std::round(rect.y0 + room);
    Draw().Box({ rect.x0, y, rect.x1, y + 1.f }, Style(GuiCol_Separator));
}

void Context::SeparatorText(const char* label)
{
    Layout& layout = Current().layout;
    const std::string_view text = Visible(label);
    const float size = m_theme.smallSize;
    const float height = m_lineHeight + 8.f * m_scale;
    const Rect rect{ layout.cursor.x, layout.cursor.y, layout.work.x1, layout.cursor.y + height };
    ItemSize({ TextWidth(text) + 20.f, height });
    if (!ItemAdd(rect, 0)) return;
    const Rect line{ rect.x0, rect.y0 + 4.f * m_scale, rect.x1, rect.y1 - 1.f };
    DrawTextIn(line, Style(GuiCol_TextDisabled), text, 0.f, FontFace::Semibold, size);
    const float x = rect.x0 + TextWidth(text, FontFace::Semibold, size) + 8.f * m_scale, y = std::round(line.Center().y);
    if (x < rect.x1) Draw().Box({ x, y, rect.x1, y + 1.f }, Style(GuiCol_Separator));
    Record(WidgetKind::Text, label);
}

// ---- Buttons ----
void Context::DrawFrame(const Rect& rect, Id id, bool hovered, bool focused)
{
    const float glow = Animate(id, hovered || focused);
    const float radius = m_style.FrameRounding;
    Draw().Box(rect, Lerp(Style(GuiCol_FrameBg), Style(GuiCol_FrameBgHovered), glow), radius);
    Draw().BoxStroke(rect, focused ? Style(GuiCol_NavCursor) : Lerp(Style(GuiCol_Border), Style(GuiCol_BorderShadow), glow), radius);
}

bool Context::ButtonSized(const char* label, Vec2 size, Vec2 padding)
{
    const Id id = MakeId(label);
    const std::string_view text = Visible(label);
    const float room = Current().layout.work.x1 - Current().layout.cursor.x, high = Current().layout.work.y1 - Current().layout.cursor.y;
    const Vec2 textSize = ToVec(CalcTextSize(text.data(), text.data() + text.size(), false, 0.f, 0.f));
    if (size.x == 0.f) size.x = textSize.x + padding.x * 2.f;
    else if (size.x < 0.f) size.x = std::max(room + size.x, 4.f);
    if (size.y == 0.f) size.y = textSize.y + padding.y * 2.f;
    else if (size.y < 0.f) size.y = std::max(high + size.y, 4.f);
    Vec2 position = Current().layout.cursor;
    if (padding.y < m_style.FramePadding.y) position.y += std::max(Current().layout.baseline - padding.y, 0.f);
    const Rect rect = Rect::FromSize(position, size);
    ItemSize(size, padding.y);
    const bool overlap = m_nextOverlap;
    if (!ItemAdd(rect, id)) return false;
    m_nextOverlap = overlap;
    const ButtonState state = ButtonBehavior(rect, id);
    m_nextOverlap = false;
    const float glow = Animate(id, state.hovered);
    const float radius = m_style.FrameRounding;
    const Color base = Style(GuiCol_Button);
    const Color fill = state.held ? Style(GuiCol_ButtonActive) : Lerp(base, Style(GuiCol_ButtonHovered), glow);
    Draw().Box(rect, fill, radius);
    if (base.a > .02f || glow > 0.f)
        Draw().BoxStroke(rect, (m_frameBorder > 1.f ? Style(GuiCol_CheckMark) : Style(GuiCol_BorderShadow).Faded(base.a > .02f ? .55f : glow * .5f)), radius,
            m_frameBorder > 1.f ? m_frameBorder : 1.f);
    if (!text.empty())
    {
        const float inset = std::min(padding.x * .5f, 3.f);
        DrawTextIn({ rect.x0 + inset, rect.y0, rect.x1 - inset, rect.y1 }, Style(GuiCol_Text), text, .5f);
    }
    Record(WidgetKind::Button, label);
    return state.pressed;
}

bool Context::Button(const char* label, const GuiVec2& size)
{
    // A little wider than a field: the text is centred.
    Vec2 padding = ToVec(m_style.FramePadding);
    if (size.x == 0.f && TextWidth(Visible(label)) > m_lineHeight * 1.3f) padding.x += 3.f * m_scale;
    return ButtonSized(label, ToVec(size), padding);
}
bool Context::SmallButton(const char* label) { return ButtonSized(label, {}, { m_style.FramePadding.x - 2.f, 0.f }); }

bool Context::ArrowButton(const char* name, GuiDir direction)
{
    const Id id = MakeId(name);
    const float side = FrameHeight();
    const Rect rect = Rect::FromSize(Current().layout.cursor, { side, side });
    ItemSize({ side, side }, m_style.FramePadding.y);
    if (!ItemAdd(rect, id)) return false;
    const ButtonState state = ButtonBehavior(rect, id);
    Draw().Box(rect, state.held ? Style(GuiCol_ButtonActive) : Lerp(Style(GuiCol_Button), Style(GuiCol_ButtonHovered), Animate(id, state.hovered)),
        m_style.FrameRounding);
    static constexpr float turns[] = { 1.f, 0.f, -.5f, .5f };   // half turns from pointing right
    DrawChevron(rect.Center(), side * .17f, turns[direction], Style(GuiCol_Text));
    Record(WidgetKind::Button, name);
    return state.pressed;
}

bool Context::InvisibleButton(const char* name, const GuiVec2& size, GuiButtonFlags flags)
{
    const Id id = MakeId(name);
    const GuiVec2 room = GetContentRegionAvail();
    const Vec2 real{ size.x > 0.f ? size.x : std::max(room.x + size.x, 4.f), size.y > 0.f ? size.y : std::max(room.y + size.y, 4.f) };
    const Rect rect = Rect::FromSize(Current().layout.cursor, real);
    ItemSize(real);
    const bool overlap = m_nextOverlap;
    if (!ItemAdd(rect, id)) return false;
    m_nextOverlap = overlap;
    const ButtonState state = ButtonBehavior(rect, id, flags & 7);
    m_nextOverlap = false;
    Record(WidgetKind::Button, name);
    return state.pressed;
}

void Context::DrawColor(const Rect& rect, const float* color, bool alpha, float radius)
{
    const Color solid{ Saturate(color[0]), Saturate(color[1]), Saturate(color[2]), m_alpha };
    if (alpha && color[3] < 1.f)
    {
        // Half solid, half over a checker, to see both.
        const float cell = std::max(std::floor(rect.Height() / 4.f), 3.f);
        Draw().Box(rect, Color::Hex(0xB8B8B8, m_alpha), radius);
        Draw().PushClip(rect);
        for (int y = 0; static_cast<float>(y) * cell < rect.Height(); ++y)
            for (int x = y & 1; static_cast<float>(x) * cell < rect.Width(); x += 2)
                Draw().Box(Rect::FromSize({ rect.x0 + static_cast<float>(x) * cell, rect.y0 + static_cast<float>(y) * cell }, { cell, cell }),
                    Color::Hex(0x808080, m_alpha));
        Draw().PopClip();
        Draw().Box(rect, solid.Faded(Saturate(color[3])), radius);
        const float middle = std::round(rect.Center().x);
        Draw().Box({ rect.x0, rect.y0, middle, rect.y1 }, solid, radius, CornersLeft);
    }
    else Draw().Box(rect, solid, radius);
    Draw().BoxStroke(rect, Style(GuiCol_BorderShadow), radius);
}

bool Context::ColorButton(const char* name, const GuiVec4& color, GuiColorEditFlags flags, const GuiVec2& size)
{
    const Id id = MakeId(name);
    const float side = FrameHeight();
    const Vec2 real{ size.x > 0.f ? size.x : side, size.y > 0.f ? size.y : side };
    const Rect rect = Rect::FromSize(Current().layout.cursor, real);
    ItemSize(real, real.y >= side ? m_style.FramePadding.y : 0.f);
    if (!ItemAdd(rect, id)) return false;
    const ButtonState state = ButtonBehavior(rect, id);
    DrawColor(rect, &color.x, !(flags & GuiColorEditFlags_NoAlpha), std::min(m_style.FrameRounding, real.y * .3f));
    if (const float glow = Animate(id, state.hovered); glow > 0.f) Draw().BoxStroke(rect, Style(GuiCol_CheckMark).Faded(glow), m_style.FrameRounding, 1.5f);
    Record(WidgetKind::Button, name);
    if (state.hovered && !(flags & GuiColorEditFlags_NoTooltip))
    {
        char text[96];
        std::snprintf(text, sizeof(text), "R %.3f  G %.3f  B %.3f  A %.3f", color.x, color.y, color.z, color.w);
        SetTooltip(text);
    }
    return state.pressed;
}

// ---- Choices ----
void Context::DrawCheck(const Rect& box, const Color& color, float amount)
{
    const float side = box.Width();
    const Vec2 a{ box.x0 + side * .24f, box.y0 + side * .52f }, b{ box.x0 + side * .43f, box.y0 + side * .71f },
        c{ box.x0 + side * .77f, box.y0 + side * .31f };
    const float width = std::max(1.6f * m_scale, side * .11f);
    // The stroke grows from its left end.
    const float first = Saturate(amount * 2.5f), second = Saturate(amount * 1.67f - .67f);
    Draw().Line(a, a + (b - a) * first, color, width);
    if (second > 0.f) { Draw().Circle(b, width * .5f, color); Draw().Line(b, b + (c - b) * second, color, width); }
}

void Context::DrawChevron(Vec2 center, float size, float turn, const Color& color, float width)
{
    const float angle = turn * 3.14159265f, cosine = std::cos(angle), sine = std::sin(angle);
    const auto point = [&](float x, float y) { return Vec2{ center.x + (x * cosine - y * sine) * size, center.y + (x * sine + y * cosine) * size }; };
    const Vec2 points[] = { point(-.5f, -1.f), point(.5f, 0.f), point(-.5f, 1.f) };
    Draw().Polyline(points, 3, color, width * m_scale);
}

bool Context::Checkbox(const char* label, bool* value)
{
    const Id id = MakeId(label);
    const std::string_view text = Visible(label);
    const float height = FrameHeight(), side = std::round(std::min(height, 16.f * m_scale));
    const float labelWidth = text.empty() ? 0.f : TextWidth(text) + m_style.ItemInnerSpacing.x;
    const Vec2 size{ (text.empty() ? height : side) + labelWidth, height };
    const Rect rect = Rect::FromSize(Current().layout.cursor, size);
    ItemSize(size, m_style.FramePadding.y);
    if (!ItemAdd(rect, id)) return false;
    const ButtonState state = ButtonBehavior(rect, id);
    if (state.pressed) { *value = !*value; MarkEdited(); }
    const float x = text.empty() ? std::round(rect.x0 + (height - side) * .5f) : rect.x0;
    const Rect box = Rect::FromSize({ x, std::round(rect.y0 + (height - side) * .5f) }, { side, side });
    const bool mixed = m_mixed > 0;
    const float on = Animate(id, *value || mixed, 22.f), glow = Animate(id + 1, state.hovered);
    const float radius = std::min(m_theme.radius, side * .28f);
    Draw().Box(box, Lerp(Style(GuiCol_FrameBg), Style(GuiCol_FrameBgHovered), glow), radius);
    Draw().Box(box, Lerp(Style(GuiCol_CheckboxSelectedBg), Style(GuiCol_SliderGrabActive), glow).Faded(on), radius);
    Draw().BoxStroke(box, Lerp(Style(GuiCol_BorderShadow), Style(GuiCol_CheckMark), std::max(on, glow * .7f)), radius);
    const Color mark = Tint(m_theme.textOnAccent).Faded(on);
    if (mixed) Draw().Box(Rect{ box.x0 + side * .25f, box.Center().y - 1.f, box.x1 - side * .25f, box.Center().y + 1.f }, mark, 1.f);
    else if (on > 0.f) DrawCheck(box, mark, *value ? on : 1.f);
    if (!text.empty()) DrawTextIn({ box.x1 + m_style.ItemInnerSpacing.x, rect.y0, rect.x1 + 2.f, rect.y1 }, Style(GuiCol_Text), text);
    Record(WidgetKind::Checkbox, label, {}, *value);
    return state.pressed;
}

bool Context::RadioButton(const char* label, bool active)
{
    const Id id = MakeId(label);
    const std::string_view text = Visible(label);
    const float height = FrameHeight(), side = std::round(std::min(height, 16.f * m_scale));
    const Vec2 size{ side + (text.empty() ? 0.f : TextWidth(text) + m_style.ItemInnerSpacing.x), height };
    const Rect rect = Rect::FromSize(Current().layout.cursor, size);
    ItemSize(size, m_style.FramePadding.y);
    if (!ItemAdd(rect, id)) return false;
    const ButtonState state = ButtonBehavior(rect, id);
    if (state.pressed) MarkEdited();
    const Vec2 center{ rect.x0 + side * .5f, std::round(rect.y0 + (height - side) * .5f) + side * .5f };
    const float on = Animate(id, active, 22.f), glow = Animate(id + 1, state.hovered);
    Draw().Circle(center, side * .5f, Lerp(Lerp(Style(GuiCol_FrameBg), Style(GuiCol_FrameBgHovered), glow), Style(GuiCol_CheckboxSelectedBg), on));
    Draw().CircleStroke(center, side * .5f, Lerp(Style(GuiCol_BorderShadow), Style(GuiCol_CheckMark), std::max(on, glow * .7f)));
    if (on > 0.f) Draw().Circle(center, side * .19f * on, Tint(m_theme.textOnAccent).Faded(on));
    if (!text.empty()) DrawTextIn({ rect.x0 + side + m_style.ItemInnerSpacing.x, rect.y0, rect.x1 + 2.f, rect.y1 }, Style(GuiCol_Text), text);
    Record(WidgetKind::Radio, label, {}, active);
    return state.pressed;
}

bool Context::Selectable(const char* label, bool selected, GuiSelectableFlags flags, const GuiVec2& size)
{
    const Id id = MakeId(label);
    const std::string_view text = Visible(label);
    Layout& layout = Current().layout;
    const Vec2 textSize = ToVec(CalcTextSize(text.data(), text.data() + text.size(), false, 0.f, 0.f));
    const Vec2 position{ layout.cursor.x, layout.cursor.y + layout.baseline };
    const Vec2 own{ size.x != 0.f ? (size.x > 0.f ? size.x : std::max(layout.work.x1 - position.x + size.x, 4.f)) : textSize.x, size.y > 0.f ? size.y : textSize.y };
    ItemSize(own, 0.f);
    Rect rect = Rect::FromSize(position, own);
    Rect clip = Draw().Clip();
    const bool spanning = (flags & GuiSelectableFlags_SpanAllColumns) && !m_tableStack.empty();
    if (spanning)
    {
        const Table& table = *m_tableStack.back();
        rect.x0 = table.columns.front().x0;
        rect.x1 = table.columns.back().x1;
        clip = { std::max(table.outer.x0, m_current->clip.x0), clip.y0, std::min(table.outer.x1, m_current->clip.x1), clip.y1 };
    }
    else if (size.x == 0.f) rect.x1 = std::max(layout.work.x1, rect.x1);
    // Rows touch each other: half the gap belongs to each.
    const float half = std::floor(m_style.ItemSpacing.y * .5f), inset = std::min(m_style.ItemSpacing.x * .5f, 4.f);
    if (!spanning) { rect.y0 -= half; rect.y1 += m_style.ItemSpacing.y - half; rect.x0 -= inset; rect.x1 += size.x == 0.f ? inset : 0.f; }
    if (spanning) Draw().PushClip(clip, false);
    const bool overlap = m_nextOverlap || (flags & GuiSelectableFlags_AllowOverlap);
    const bool shown = ItemAdd(rect, id);
    bool pressed = false;
    if (shown)
    {
        const bool disabled = (flags & GuiSelectableFlags_Disabled) != 0;
        if (disabled) BeginDisabled(true);
        m_nextOverlap = overlap;
        const ButtonState state = ButtonBehavior(rect, id);
        m_nextOverlap = false;
        pressed = state.pressed || ((flags & GuiSelectableFlags_AllowDoubleClick) && state.hovered && m_mouseDouble[0]);
        const float radius = std::min(m_theme.radius, 4.f * m_scale);
        if (selected) Draw().Box(rect, Style(GuiCol_Header), radius);
        if (const float glow = Animate(id, state.hovered, 24.f); glow > 0.f) Draw().Box(rect, Style(GuiCol_HeaderHovered).Faded(glow), radius);
        // The row spans the table, its text only the cell.
        const float textEnd = spanning ? layout.work.x1 : std::max(rect.x1, position.x + textSize.x + 1.f);
        DrawTextIn({ position.x, position.y, textEnd, position.y + own.y }, Style(GuiCol_Text), text);
        if (disabled) EndDisabled();
        Record(WidgetKind::Other, label, {}, selected);
    }
    if (spanning) Draw().PopClip();
    if (pressed && !m_popupStack.empty() && m_current->root == m_popups[std::min(m_popupStack.back(), m_popups.size() - 1)].window &&
        !m_popups[m_popupStack.back()].modal && !(flags & GuiSelectableFlags_NoAutoClosePopups))
        CloseCurrentPopup();
    return pressed;
}

bool Context::BeginCombo(const char* label, const char* preview, GuiComboFlags flags)
{
    const NextWindow next = m_next;
    m_next = {};
    const Id id = MakeId(label), popupId = Hash("##combo", id);
    const Row row = FieldRow(label, id);
    if (!ItemAdd(row.field, id)) return false;
    const ButtonState state = ButtonBehavior(row.field, id);
    const size_t level = m_popupStack.size();
    const bool open = m_popups.size() > level && m_popups[level].id == popupId;
    const Rect& rect = row.field;
    DrawFrame(rect, id, state.hovered, open);
    const float arrow = std::min(rect.Height(), 22.f * m_scale);
    DrawTextIn({ rect.x0 + m_style.FramePadding.x, rect.y0, rect.x1 - arrow, rect.y1 }, Style(GuiCol_Text), preview ? preview : "");
    DrawChevron({ rect.x1 - arrow * .5f, rect.Center().y }, 3.4f * m_scale, .5f, Style(GuiCol_TextDisabled));
    FieldLabel(row, label);
    Record(WidgetKind::Combo, label, preview ? preview : "", false, open);
    const Item item = m_last;
    // The press that closed it does not open it again.
    if (state.pressed && !open && std::find(m_closedPopups.begin(), m_closedPopups.end(), popupId) == m_closedPopups.end())
        OpenPopupId(popupId, Popup::Place::Below, rect, rect.Width(), false);
    m_next = next;
    if (!next.constrained)
    {
        const float lines = flags & GuiComboFlags_HeightLargest ? 40.f : 14.f;
        m_next.minimum = { 0.f, 0.f };
        m_next.maximum = { m_surface.x, (m_lineHeight + m_style.ItemSpacing.y) * lines + 16.f };
        m_next.constrained = true;
    }
    if (!BeginPopupId(popupId, nullptr, nullptr, 0, false, false)) { m_last = item; return false; }
    return true;
}

bool Context::Combo(const char* label, int* current, const char* const* items, int count, int)
{
    const char* preview = *current >= 0 && *current < count ? items[*current] : "";
    if (!BeginCombo(label, preview, 0)) return false;
    bool changed = false;
    for (int index = 0; index < count; ++index)
    {
        PushID(index);
        if (Selectable(items[index], index == *current, 0, {}) && index != *current) { *current = index; changed = true; }
        if (index == *current && Current().appearing) SetScrollHereY(.5f);
        PopID();
    }
    EndCombo();
    if (changed) MarkEdited();
    return changed;
}

// ---- Menus ----
bool Context::BeginMenu(const char* label, bool enabled)
{
    const Id id = MakeId(label);
    const std::string_view text = Visible(label);
    Window& window = Current();
    Layout& layout = window.layout;
    const bool bar = layout.menuBar;
    const float padding = bar ? 8.f * m_scale : m_style.ItemSpacing.x;
    const float textWidth = TextWidth(text);
    const Vec2 position = layout.cursor;
    const float height = bar ? m_lineHeight : m_theme.listRowHeight;
    if (!enabled) BeginDisabled(true);
    Rect rect;
    if (bar)
    {
        rect = { position.x, position.y - 3.f * m_scale, position.x + textWidth + padding * 2.f, position.y + m_lineHeight + 3.f * m_scale };
        layout.cursor.x -= 0.f;
        ItemSize({ rect.Width() - m_style.ItemSpacing.x + 2.f, m_lineHeight });
    }
    else
    {
        const float icon = m_theme.listRowHeight;
        ItemSize({ icon + textWidth + 40.f * m_scale, height - m_style.ItemSpacing.y });
        rect = { layout.start.x, position.y, layout.work.x1, position.y + height };
        layout.maximum.y = std::max(layout.maximum.y, rect.y1);
    }
    const bool shown = ItemAdd(rect, id);
    const size_t level = m_popupStack.size();
    const bool open = m_popups.size() > level && m_popups[level].id == id;
    // Menus of one bar or list: the mouse moves on to the next while one is open.
    const bool sibling = m_popups.size() > level && m_popups[level].menu && m_popups[level].opener == &window;
    const bool inside = shown && !m_disabled && rect.Contains(m_mouse) && m_hoveredWindow == &window;
    bool pressed = false;
    if (shown)
    {
        const ButtonState state = ButtonBehavior(rect, id, 1, true);
        pressed = state.pressed;
        const float glow = Animate(id, open || (inside && (state.hovered || sibling)), 24.f);
        Draw().Box(rect, (open ? Style(GuiCol_ButtonHovered) : Style(GuiCol_HeaderHovered)).Faded(glow), std::min(m_theme.radius, 4.f * m_scale));
        if (bar) DrawTextIn(rect, Style(GuiCol_Text), text, .5f);
        else
        {
            DrawTextIn({ rect.x0 + m_theme.listRowHeight, rect.y0, rect.x1, rect.y1 }, Style(GuiCol_Text), text);
            DrawChevron({ rect.x1 - 10.f * m_scale, rect.Center().y }, 3.4f * m_scale, 0.f, Style(GuiCol_TextDisabled));
        }
        Record(WidgetKind::Menu, label, {}, false, open);
    }
    const bool closedNow = std::find(m_closedPopups.begin(), m_closedPopups.end(), id) != m_closedPopups.end();
    const auto place = bar ? Popup::Place::Below : Popup::Place::Beside;
    if (bar)
    {
        if (pressed && !open && !(closedNow && m_mouseClicked[0])) OpenPopupId(id, place, rect, 0.f, true);
        else if (inside && !open && sibling) OpenPopupId(id, place, rect, 0.f, true);
    }
    else if (inside && !open)
    {
        // A short wait, so the mouse can cross other rows on its way into an open submenu.
        if (m_menuHover != id) { m_menuHover = id; m_menuHoverTime = 0.f; }
        m_menuHoverTime += m_delta;
        m_wantFrame = true;
        if (pressed || m_menuHoverTime > (sibling ? .22f : .08f)) OpenPopupId(id, place, rect, 0.f, true);
    }
    else if (!inside && m_menuHover == id) m_menuHover = 0;
    if (!enabled) EndDisabled();
    if (!open && !(m_popups.size() > level && m_popups[level].id == id)) return false;
    m_popups[level].anchor = rect;
    return BeginPopupId(id, nullptr, nullptr, 0, false, true);
}

void Context::EndMenu() { EndPopup(); }

bool Context::MenuItem(const char* label, const char* shortcut, bool selected, bool enabled)
{
    const Id id = MakeId(label);
    const std::string_view text = Visible(label);
    Window& window = Current();
    Layout& layout = window.layout;
    const float textWidth = TextWidth(text), shortcutWidth = shortcut && *shortcut ? TextWidth(shortcut, FontFace::Regular, m_theme.smallSize) : 0.f;
    const Vec2 position = layout.cursor;
    const float icon = layout.menuBar ? 8.f * m_scale : m_theme.listRowHeight, height = layout.menuBar ? m_lineHeight : m_theme.listRowHeight;
    ItemSize({ icon + textWidth + (shortcutWidth > 0.f ? shortcutWidth + 34.f * m_scale : 18.f * m_scale), layout.menuBar ? height : height - m_style.ItemSpacing.y });
    const Rect rect = layout.menuBar ? Rect{ position.x, position.y - 3.f, position.x + icon * 2.f + textWidth, position.y + height + 3.f }
        : Rect{ layout.start.x, position.y, layout.work.x1, position.y + height };
    if (!layout.menuBar) layout.maximum.y = std::max(layout.maximum.y, rect.y1);
    if (!enabled) BeginDisabled(true);
    bool pressed = false;
    if (ItemAdd(rect, id))
    {
        const ButtonState state = ButtonBehavior(rect, id);
        pressed = state.pressed;
        if (const float glow = Animate(id, state.hovered, 30.f); glow > 0.f)
            Draw().Box(rect, m_theme.accent.Faded(glow * m_alpha), std::min(m_theme.radius, 4.f * m_scale));
        const float glow = Animate(id, state.hovered, 30.f);
        const Color color = Lerp(Style(GuiCol_Text), Tint(m_theme.textOnAccent), glow);
        DrawTextIn({ rect.x0 + icon, rect.y0, rect.x1, rect.y1 }, color, text);
        if (shortcutWidth > 0.f)
            DrawTextIn({ rect.x0, rect.y0, rect.x1 - 8.f * m_scale, rect.y1 }, Lerp(Style(GuiCol_TextDisabled), Tint(m_theme.textOnAccent), glow),
                shortcut, 1.f, FontFace::Regular, m_theme.smallSize);
        if (selected)
        {
            const float side = 15.f * m_scale;
            DrawCheck(Rect::FromSize({ rect.x0 + (icon - side) * .5f, rect.Center().y - side * .5f }, { side, side }),
                Lerp(Style(GuiCol_CheckMark), Tint(m_theme.textOnAccent), glow), 1.f);
        }
        // Resting on a plain row closes the submenu beside it.
        const size_t level = m_popupStack.size();
        if (state.hovered && m_popups.size() > level && m_popups[level].menu && m_popups[level].opener == &window)
        {
            if (m_menuHover != id) { m_menuHover = id; m_menuHoverTime = 0.f; }
            m_menuHoverTime += m_delta;
            m_wantFrame = true;
            if (m_menuHoverTime > .22f) ClosePopupsTo(level);
        }
        Record(WidgetKind::MenuItem, label, shortcut ? shortcut : "", selected);
    }
    if (!enabled) EndDisabled();
    if (pressed) CloseCurrentPopup();
    return pressed;
}

// ---- Trees ----
bool Context::TreeNodeId(Id id, const char* label, GuiTreeNodeFlags flags)
{
    Window& window = Current();
    Layout& layout = window.layout;
    const bool leaf = (flags & GuiTreeNodeFlags_Leaf) != 0, framed = (flags & GuiTreeNodeFlags_Framed) != 0;
    const std::string_view text = Visible(label);
    auto stored = window.state.find(id);
    bool open = leaf || (stored != window.state.end() ? stored->second != 0 : (flags & GuiTreeNodeFlags_DefaultOpen) != 0);
    if (m_nextOpen >= 0 && !leaf)
    {
        if ((m_nextOpenCondition & GuiCond_Always) || stored == window.state.end()) { open = m_nextOpen != 0; window.state[id] = m_nextOpen; }
        stored = window.state.find(id);
    }
    m_nextOpen = -1;

    const bool tall = framed || (flags & GuiTreeNodeFlags_FramePadding);
    const float paddingY = tall ? m_style.FramePadding.y : std::min(layout.baseline, m_style.FramePadding.y);
    const float height = m_lineHeight + paddingY * 2.f;
    const float arrowWidth = std::round(m_lineHeight + (framed ? 4.f : 0.f));
    const float textWidth = TextWidth(text, framed ? FontFace::Semibold : FontFace::Regular);
    const Vec2 position = layout.cursor;
    ItemSize({ arrowWidth + textWidth, height }, paddingY);
    const bool wide = framed || (flags & (GuiTreeNodeFlags_SpanAvailWidth | 0x1000));
    Rect rect{ position.x, position.y, wide ? std::max(layout.work.x1, position.x + arrowWidth + textWidth) : position.x + arrowWidth + textWidth + 6.f, position.y + height };
    const bool overlap = m_nextOverlap || (flags & GuiTreeNodeFlags_AllowOverlap);
    const bool shown = ItemAdd(rect, id);
    bool toggled = false;
    if (shown)
    {
        m_nextOverlap = overlap;
        const bool onArrow = m_mouse.x < position.x + arrowWidth;
        const bool arrowOnly = !framed && (flags & (GuiTreeNodeFlags_OpenOnArrow | GuiTreeNodeFlags_OpenOnDoubleClick));
        const ButtonState state = ButtonBehavior(rect, id, 1, arrowOnly);
        m_nextOverlap = false;
        if (!leaf)
        {
            if (!arrowOnly) toggled = state.pressed;
            else if (onArrow && state.pressed) toggled = true;
            else if ((flags & GuiTreeNodeFlags_OpenOnDoubleClick) && state.hovered && m_mouseDouble[0]) toggled = true;
        }
        if (toggled) { open = !open; window.state[id] = open ? 1 : 0; }
        const float glow = Animate(id, state.hovered, 24.f);
        const float radius = framed ? m_style.FrameRounding : std::min(m_theme.radius, 4.f * m_scale);
        if (framed)
        {
            Draw().Box(rect, Lerp(Tint(m_theme.panelRaised), Style(GuiCol_Button), glow), radius);
            Draw().BoxStroke(rect, Style(GuiCol_Border), radius);
        }
        else
        {
            if (flags & GuiTreeNodeFlags_Selected) Draw().Box(rect, Style(GuiCol_Header), radius);
            if (glow > 0.f && !overlap) Draw().Box(rect, Style(GuiCol_HeaderHovered).Faded(glow), radius);
        }
        if (!leaf)
        {
            const float turn = Animate(Hash("##turn", id), open, 22.f);
            const Vec2 center{ position.x + arrowWidth * .5f, rect.Center().y };
            DrawChevron(center, 3.4f * m_scale, turn * .5f, Lerp(Style(GuiCol_TextDisabled), Style(GuiCol_Text), std::max(glow, framed ? .5f : 0.f)));
        }
        DrawTextIn({ position.x + arrowWidth, rect.y0, std::max(rect.x1, position.x + arrowWidth + textWidth + 1.f), rect.y1 }, Style(GuiCol_Text), text, 0.f,
            framed ? FontFace::Semibold : FontFace::Regular);
        Record(WidgetKind::Tree, label, {}, (flags & GuiTreeNodeFlags_Selected) != 0, open);
    }
    m_last.toggled = toggled;
    if (open && !(flags & GuiTreeNodeFlags_NoTreePushOnOpen))
    {
        Indent(0.f);
        window.ids.push_back(id);
    }
    return open;
}

bool Context::TreeNode(const char* label, GuiTreeNodeFlags flags) { return TreeNodeId(MakeId(label), label, flags); }
bool Context::TreeNode(const void* id, const char* label, GuiTreeNodeFlags flags)
{ return TreeNodeId(HashPointer(id, Current().ids.back()), label, flags); }
void Context::TreePush(const char* id) { Indent(0.f); PushID(id); }
void Context::TreePop() { Unindent(0.f); PopID(); }
bool Context::CollapsingHeader(const char* label, GuiTreeNodeFlags flags)
{ return TreeNodeId(MakeId(label), label, flags | GuiTreeNodeFlags_Framed | GuiTreeNodeFlags_NoTreePushOnOpen); }

// ---- Others ----
void Context::ProgressBar(float fraction, const GuiVec2& size, const char* overlay)
{
    const float room = Current().layout.work.x1 - Current().layout.cursor.x;
    const Vec2 real{ size.x > 0.f ? size.x : size.x < 0.f ? std::max(room + size.x, 4.f) : DefaultWidth(), size.y > 0.f ? size.y : FrameHeight() };
    const Rect rect = Rect::FromSize(Current().layout.cursor, real);
    ItemSize(real, m_style.FramePadding.y);
    if (!ItemAdd(rect, 0)) return;
    const float radius = m_style.FrameRounding;
    Draw().Box(rect, Style(GuiCol_FrameBg), radius);
    fraction = Saturate(fraction);
    if (fraction > 0.f)
    {
        const Rect filled{ rect.x0, rect.y0, rect.x0 + std::max(rect.Width() * fraction, std::min(radius * 2.f, rect.Width())), rect.y1 };
        const Color color = Style(GuiCol_PlotHistogram);
        Draw().BoxGradient(filled, Lerp(color, Tint(m_theme.textOnAccent), .08f), color, radius);
    }
    Draw().BoxStroke(rect, Style(GuiCol_Border), radius);
    char text[16];
    std::snprintf(text, sizeof(text), "%.0f %%", fraction * 100.f);
    const char* shown = overlay ? overlay : text;
    if (rect.Height() >= m_lineHeight - 2.f) DrawTextIn(rect, Style(GuiCol_Text), shown, .5f);
    Record(WidgetKind::Other, "", shown);
}

void Context::Image(GuiTextureID texture, const GuiVec2& size, const GuiVec2& uv0, const GuiVec2& uv1)
{
    const Rect rect = Rect::FromSize(Current().layout.cursor, ToVec(size));
    ItemSize(ToVec(size));
    if (ItemAdd(rect, 0)) Draw().Image(texture, rect, ToVec(uv0), ToVec(uv1), Tint({ 1.f, 1.f, 1.f, 1.f }));
}
}
