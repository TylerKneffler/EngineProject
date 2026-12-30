#include "Core/UI/Kit/Context.h"
#include "Core/UI/Kit/ThemeFile.h"
#include "Core/UI/Kit/ListAdapter.h"

#include <algorithm>
#include <cfloat>
#include <cstring>

// The layout cursor, IDs, style and the last item.
namespace Engine::UiKit
{
namespace
{
constexpr float FieldShare = .62f;      // of a row without room for a label column
constexpr float LabelColumnFrom = 210.f;
}

// ---- Layout ----
void Context::ItemSize(Vec2 size, float baseline)
{
    Layout& layout = Current().layout;
    // Text on a line with buttons moves down to their text, and buttons stay where they are.
    const float drop = baseline >= 0.f ? std::max(0.f, layout.baseline - baseline) : 0.f;
    const float top = layout.sameLine ? layout.previousEnd.y : layout.cursor.y;
    const float height = std::max(layout.lineHeight, size.y + drop);
    layout.previousEnd = { layout.cursor.x + size.x, top };
    layout.maximum = { std::max(layout.maximum.x, layout.previousEnd.x), std::max(layout.maximum.y, top + height) };
    if (layout.sameLine && layout.fillId)
    {
        // The next frame leaves this much room beside the field that fills the row.
        m_trailing[layout.fillId] = std::max(m_trailing[layout.fillId], layout.previousEnd.x - layout.fillRight);
        m_trailingSeen[layout.fillId] = m_frame;
    }
    else layout.fillId = 0;
    layout.cursor = { layout.start.x + layout.indent, top + height + m_style.ItemSpacing.y };
    layout.previousHeight = height;
    layout.previousBaseline = std::max(layout.baseline, baseline);
    layout.lineHeight = layout.baseline = 0.f;
    layout.sameLine = false;
    if (layout.menuBar) SameLine(0.f, -1.f);
}

void Context::NewLine() { ItemSize({ 0.f, Current().layout.lineHeight > 0.f ? 0.f : m_lineHeight }); }

void Context::SameLine(float offset, float spacing)
{
    Window& window = Current();
    Layout& layout = window.layout;
    if (offset != 0.f)
        layout.cursor.x = window.rect.x0 - window.shownScroll.x + offset + std::max(spacing, 0.f) + layout.cell;
    else layout.cursor.x = layout.previousEnd.x + (spacing >= 0.f ? spacing : m_style.ItemSpacing.x);
    layout.cursor.y = layout.previousEnd.y;
    layout.lineHeight = layout.previousHeight;
    layout.baseline = layout.previousBaseline;
    layout.sameLine = true;
}

bool Context::ItemAdd(const Rect& rect, Id id)
{
    m_last = {};
    m_last.id = id;
    m_last.rect = rect;
    m_last.clip = Draw().Clip();
    m_last.disabled = m_disabled > 0;
    if (id)
    {
        if (id == m_activeId) { m_activeSeen = true; ++m_touches; m_touchedId = id; }
        else if (id == m_deactivatedId) { ++m_touches; m_touchedId = id; }
        if (m_edit.id == id) m_edit.seenFrame = m_frame;
    }
    m_nextOverlap = false;
    if (Current().skip) return false;
    m_last.visible = rect.x1 >= m_last.clip.x0 && rect.x0 <= m_last.clip.x1 && rect.y1 >= m_last.clip.y0 && rect.y0 <= m_last.clip.y1 &&
        !m_last.clip.IsEmpty();
    return m_last.visible || m_recording || (id && (id == m_activeId || id == m_edit.id || id == m_focusId || id == m_typeRequest));
}

bool Context::ItemHoverable(const Rect& rect, Id id)
{
    if (m_hoveredWindow != m_current || !Draw().Clip().Contains(m_mouse) || !rect.Contains(m_mouse)) return false;
    if (m_activeId && m_activeId != id) return false;
    if (m_drag.active && m_drag.source != id) return false;
    if (PopupBlocks(m_current) || m_disabled) return false;
    // An item that lets others lie over it has the mouse only if none of them had it in the last frame.
    if (m_nextOverlap || m_overlapId == id)
    {
        m_overlapId = id;
        m_hoveredId = id;
        return !m_hoveredBefore || m_hoveredBefore == id;
    }
    m_hoveredId = id;
    return true;
}

void Context::SetActive(Id id)
{
    if (m_activeId && m_activeId != id)
    {
        m_deactivatedId = m_activeId;
        m_deactivatedEdited = m_activeEdited;
        // In its own code, or before it was drawn: true this frame. After it was drawn: in the next.
        m_deactivatedFrame = m_last.id != m_activeId && m_activeSeen ? m_frame + 1 : m_frame;
    }
    if (id && id != m_activeId) { m_activatedFrame = m_frame; m_activeEdited = false; }
    m_activeId = id;
    m_activeWindow = id ? m_current : nullptr;
    if (id) m_activeSeen = true;
}

void Context::MarkEdited()
{
    m_last.edited = true;
    if (m_last.id == m_activeId || m_activeWindow == m_current) m_activeEdited = true;
    if (m_deactivatedId == m_last.id && m_deactivatedFrame >= m_frame) m_deactivatedEdited = true;
}

float Context::Animate(Id id, bool on, float speed)
{
    Animation& animation = m_animations[id];
    if (animation.frame < m_frame - 1 && !on) animation.value = 0.f;
    const float target = on ? 1.f : 0.f;
    if (animation.frame != m_frame && animation.value != target)
    {
        animation.value = Lerp(animation.value, target, 1.f - std::exp(-speed * m_delta));
        if (std::abs(animation.value - target) < .01f) animation.value = target;
        else m_animating = true;
    }
    animation.frame = m_frame;
    return animation.value;
}

void Context::Spacing() { ItemSize({}); ItemAdd({}, 0); }

void Context::Dummy(const GuiVec2& size)
{
    const Rect rect = Rect::FromSize(Current().layout.cursor, ToVec(size));
    ItemSize(ToVec(size));
    ItemAdd(rect, 0);
}

void Context::BeginGroup()
{
    Layout& layout = Current().layout;
    Group group;
    group.cursor = layout.cursor;
    group.maximum = layout.maximum;
    group.indent = layout.indent;
    group.startX = layout.start.x;
    group.lineHeight = layout.lineHeight;
    group.baseline = layout.baseline;
    group.sameLine = layout.sameLine;
    group.previousEnd = layout.previousEnd;
    group.touches = m_touches;
    group.cell = layout.cell;
    m_groups.push_back(group);
    layout.cell = layout.cursor.x - Current().rect.x0 + Current().shownScroll.x;
    layout.start.x = layout.cursor.x;
    layout.indent = 0.f;
    layout.maximum = layout.cursor;
    layout.lineHeight = 0.f;
    layout.sameLine = false;
    layout.fillId = 0;
}

void Context::EndGroup()
{
    if (m_groups.empty()) return;
    const Group group = m_groups.back();
    m_groups.pop_back();
    Layout& layout = Current().layout;
    const Rect rect{ group.cursor.x, group.cursor.y, std::max(layout.maximum.x, group.cursor.x), std::max(layout.maximum.y, group.cursor.y) };
    const float baseline = layout.previousBaseline;
    layout.start.x = group.startX;
    layout.cell = group.cell;
    layout.indent = group.indent;
    layout.maximum = { std::max(group.maximum.x, layout.maximum.x), std::max(group.maximum.y, layout.maximum.y) };
    layout.cursor = group.cursor;
    layout.lineHeight = group.lineHeight;
    layout.baseline = group.baseline;
    layout.sameLine = group.sameLine;
    layout.previousEnd = group.previousEnd;
    const bool edited = m_last.edited;
    ItemSize({ rect.Width(), rect.Height() }, baseline);
    ItemAdd(rect, 0);
    m_last.edited = edited;
    // The group counts as the item that is, or was, held in it.
    if (m_touches != group.touches) m_last.id = m_touchedId;
}

void Context::AlignTextToFramePadding()
{
    Layout& layout = Current().layout;
    layout.lineHeight = std::max(layout.lineHeight, FrameHeight());
    layout.baseline = std::max(layout.baseline, m_style.FramePadding.y);
}

void Context::PushItemWidth(float width) { Current().layout.itemWidths.push_back(width); }
void Context::PopItemWidth() { if (auto& widths = Current().layout.itemWidths; !widths.empty()) widths.pop_back(); }

GuiVec2 Context::GetCursorPos()
{
    const Window& window = Current();
    return ToGui(window.layout.cursor - window.rect.Min() + window.shownScroll);
}
void Context::SetCursorPos(const GuiVec2& position)
{
    Window& window = Current();
    window.layout.cursor = window.rect.Min() - window.shownScroll + ToVec(position);
}
GuiVec2 Context::GetCursorScreenPos() { return ToGui(Current().layout.cursor); }
void Context::SetCursorScreenPos(const GuiVec2& position) { Current().layout.cursor = ToVec(position); }

GuiVec2 Context::GetContentRegionAvail()
{
    const Layout& layout = Current().layout;
    return { layout.work.x1 - layout.cursor.x, layout.work.y1 - layout.cursor.y };
}
GuiVec2 Context::GetWindowContentRegionMax()
{
    const Window& window = Current();
    return { window.layout.work.x1 - window.rect.x0 + window.shownScroll.x, window.layout.work.y1 - window.rect.y0 + window.shownScroll.y };
}

float Context::GetScrollX() { return Current().shownScroll.x; }
void Context::SetScrollX(float scroll)
{ Window& window = Current(); window.scroll.x = window.scrollGoal.x = std::clamp(scroll, 0.f, std::max(window.ScrollLimit().x, 0.f)); }

void Context::SetScrollHereY(float ratio)
{
    // The row above the cursor, in the content's own pixels.
    // Applied when the window begins again: only then is the height of a new window and of its content known.
    Window& window = Current();
    const Layout& layout = window.layout;
    window.scrollTo = { layout.previousEnd.y - layout.start.y + window.padding.y + layout.previousHeight * ratio, ratio };
    window.scrollPending = true;
    window.scrollAtOnce = window.appearing;
    m_wantFrame = true;
}

void Context::Indent(float width)
{
    Layout& layout = Current().layout;
    layout.indent += width > 0.f ? width : m_style.IndentSpacing;
    layout.cursor.x = layout.start.x + layout.indent;
}
void Context::Unindent(float width)
{
    Layout& layout = Current().layout;
    layout.indent -= width > 0.f ? width : m_style.IndentSpacing;
    layout.cursor.x = layout.start.x + layout.indent;
}

void Context::PushTextWrapPos(float x) { Current().layout.wraps.push_back(x); }
void Context::PopTextWrapPos() { if (auto& wraps = Current().layout.wraps; !wraps.empty()) wraps.pop_back(); }

bool Context::IsRectVisible(const GuiVec2& size)
{
    if (m_recording) return true;
    return !Current().skip && Rect::FromSize(Current().layout.cursor, ToVec(size)).Overlaps(Draw().Clip());
}

void Context::PushClipRect(const GuiVec2& minimum, const GuiVec2& maximum, bool intersect)
{ Draw().PushClip({ minimum.x, minimum.y, maximum.x, maximum.y }, intersect); }
void Context::PopClipRect() { Draw().PopClip(); }

// ---- Rows with a label ----
float Context::DefaultWidth()
{
    const Layout& layout = Current().layout;
    const float room = std::max(layout.work.x1 - layout.cursor.x, 1.f);
    float width = 0.f;
    if (m_hasNextWidth) width = m_nextWidth;
    else if (!layout.itemWidths.empty()) width = layout.itemWidths.back();
    m_hasNextWidth = false;
    if (width == 0.f)
    {
        const float whole = std::max(layout.work.x1 - layout.start.x, 1.f);
        width = Current().fitX > 0 || (Current().flags & GuiWindowFlags_AlwaysAutoResize) || Current().root->role != Window::Role::Window
            ? std::round(m_lineHeight * 13.f) : std::floor(whole * FieldShare);
        return layout.sameLine ? std::min(width, room) : width;
    }
    return width < 0.f ? std::max(room + width, 1.f) : width;
}

Context::Row Context::FieldRow(const char* label, Id id, float height)
{
    Row row;
    Layout& layout = Current().layout;
    if (height <= 0.f) height = FrameHeight();
    row.origin = layout.cursor;
    const std::string_view text = Visible(label);
    const float labelWidth = text.empty() ? 0.f : TextWidth(text);
    const float whole = layout.work.x1 - layout.cursor.x;
    const Window& window = Current();
    const bool grows = (window.flags & GuiWindowFlags_AlwaysAutoResize) || window.root->role == Window::Role::Popup ||
        window.root->role == Window::Role::Menu || window.fitX > 0;
    const bool given = m_hasNextWidth || !layout.itemWidths.empty();
    // What followed this field on its line in the last frame: a field that fills the row leaves that much room.
    const auto trailing = [&]
    {
        float room = 0.f;
        if (const auto found = m_trailing.find(id); found != m_trailing.end())
        {
            if (m_trailingSeen[id] < m_frame - 1) m_trailing.erase(found);
            else { room = found->second; found->second = 0.f; }
        }
        return room;
    };
    if (labelWidth > 0.f && !given && !layout.sameLine && !grows && m_groups.empty() && whole >= LabelColumnFrom * m_scale)
    {
        // A property row: labels in a column, fields under each other up to the right edge.
        const float left = layout.start.x + layout.indent;
        const float edge = std::max(layout.work.x1 - window.layout.start.x, 1.f);
        float column = std::min(std::round(edge * m_theme.labelShare), m_theme.labelMaximum) - (left - layout.start.x);
        column = std::max(column, std::min(labelWidth + m_style.ItemSpacing.x * 1.5f, whole * .55f));
        row.labelLeft = true;
        row.labelWidth = std::max(column - m_style.ItemSpacing.x, 8.f);
        row.field = Rect::FromSize({ std::round(layout.cursor.x + column), layout.cursor.y },
            { std::max(std::floor(whole - column - trailing()), 24.f), height });
        layout.fillId = id;
        layout.fillRight = row.field.x1;
        m_pendingFill = { id, row.field.x1 };
    }
    else
    {
        row.labelWidth = labelWidth;
        const float asked = m_hasNextWidth ? m_nextWidth : layout.itemWidths.empty() ? 0.f : layout.itemWidths.back();
        const bool fills = asked < 0.f && asked > -1.f && text.empty();      // SetNextItemWidth(-FLT_MIN)
        float width = DefaultWidth();
        if (fills) width = std::max(std::floor(width - trailing()), 24.f);
        // The label stays inside the window.
        if (labelWidth > 0.f && !given && !grows) width = std::max(std::min(width, whole - labelWidth - m_style.ItemInnerSpacing.x), 40.f * m_scale);
        row.field = Rect::FromSize(layout.cursor, { width, height });
        m_pendingFill = fills ? std::pair<Id, float>{ id, row.field.x1 } : std::pair<Id, float>{};
    }
    const float total = row.labelLeft ? row.field.x1 - row.origin.x
        : row.field.Width() + (labelWidth > 0.f ? m_style.ItemInnerSpacing.x + labelWidth : 0.f);
    ItemSize({ total, height }, std::max((height - m_lineHeight) * .5f, 0.f));
    layout.fillId = m_pendingFill.first;
    layout.fillRight = m_pendingFill.second;
    return row;
}

void Context::FieldLabel(const Row& row, const char* label)
{
    const std::string_view text = Visible(label);
    if (text.empty()) return;
    const Rect rect = row.labelLeft ? Rect{ row.origin.x, row.field.y0, row.origin.x + row.labelWidth, row.field.y1 }
        : Rect{ row.field.x1 + m_style.ItemInnerSpacing.x, row.field.y0, row.field.x1 + m_style.ItemInnerSpacing.x + row.labelWidth + 1.f, row.field.y1 };
    DrawTextIn(rect, Style(GuiCol_Text), text);
}

// ---- Text ----
std::string_view Context::Visible(const char* label, const char* end)
{
    if (!label) return {};
    const std::string_view text = end ? std::string_view(label, static_cast<size_t>(end - label)) : std::string_view(label);
    return text.substr(0, text.find("##"));
}

float Context::TextWidth(std::string_view text, FontFace face, float size)
{ return std::ceil(m_fonts.Measure(face, size > 0.f ? size : m_theme.textSize, text)); }

void Context::DrawLabel(Vec2 position, const Color& color, std::string_view text, FontFace face, float size)
{ Draw().Text(m_fonts, face, size > 0.f ? size : m_theme.textSize, position, color, text); }

void Context::DrawTextIn(const Rect& rect, const Color& color, std::string_view text, float align, FontFace face, float size)
{
    if (size <= 0.f) size = m_theme.textSize;
    const float height = m_fonts.LineHeight(face, size);
    if (text.find('\n') != std::string_view::npos)
    {
        // Each line by itself, all of them centred in the height.
        const auto lines = static_cast<float>(1 + std::count(text.begin(), text.end(), '\n'));
        for (float y = rect.y0 + (rect.Height() - height * lines) * .5f;; y += height)
        {
            const size_t end = text.find('\n');
            DrawTextIn({ rect.x0, y, rect.x1, y + height }, color, text.substr(0, end), align, face, size);
            if (end == std::string_view::npos) return;
            text.remove_prefix(end + 1);
        }
    }
    const float width = m_fonts.Measure(face, size, text), room = rect.Width();
    const float y = std::round(rect.y0 + (rect.Height() - height) * .5f);
    if (width <= room + .5f)
    {
        Draw().Text(m_fonts, face, size, { std::round(rect.x0 + (room - width) * align), y }, color, text);
        return;
    }
    const float dots = m_fonts.Measure(face, size, "\xE2\x80\xA6");
    if (room <= dots) return;
    size_t keep = m_fonts.OffsetAt(face, size, text, room - dots);
    while (keep > 0 && m_fonts.Measure(face, size, text.substr(0, keep)) > room - dots)
        do --keep; while (keep > 0 && (static_cast<uint8_t>(text[keep]) & 0xC0) == 0x80);
    const float x = rect.x0 + Draw().Text(m_fonts, face, size, { rect.x0, y }, color, text.substr(0, keep));
    Draw().Text(m_fonts, face, size, { x, y }, color, "\xE2\x80\xA6");
}

float Context::WrapLines(std::string_view text, float width, const std::function<void(std::string_view, float)>& line)
{
    float widest = 0.f;
    const float size = m_theme.textSize;
    size_t start = 0;
    while (start <= text.size())
    {
        size_t end = text.find('\n', start);
        if (end == std::string_view::npos) end = text.size();
        std::string_view rest = text.substr(start, end - start);
        do
        {
            size_t taken = rest.size();
            if (width > 0.f && m_fonts.Measure(FontFace::Regular, size, rest) > width)
            {
                // The last space that fits; a word longer than the line breaks anywhere.
                float x = 0.f;
                size_t offset = 0, space = 0, fits = 0;
                while (offset < rest.size())
                {
                    const size_t before = offset;
                    const uint32_t codepoint = DecodeUtf8(rest, offset);
                    x += m_fonts.GetGlyph(FontFace::Regular, size, codepoint).advance;
                    if (codepoint == ' ') space = offset;
                    if (x > width && codepoint != ' ') { fits = before; break; }
                    fits = offset;
                }
                taken = space ? space : std::max<size_t>(fits, 1);
            }
            const std::string_view part = rest.substr(0, taken);
            const float partWidth = m_fonts.Measure(FontFace::Regular, size, part);
            widest = std::max(widest, partWidth);
            line(part, partWidth);
            rest.remove_prefix(taken);
        } while (!rest.empty());
        start = end + 1;
        if (end == text.size()) break;
    }
    return std::ceil(widest);
}

GuiVec2 Context::CalcTextSize(const char* begin, const char* end, bool hideAfterHashes, float wrapWidth, float size)
{
    if (!begin) return {};
    std::string_view text = end ? std::string_view(begin, static_cast<size_t>(end - begin)) : std::string_view(begin);
    if (hideAfterHashes) text = Visible(begin, end);
    if (size <= 0.f && wrapWidth <= 0.f && text.find('\n') == std::string_view::npos) return { TextWidth(text), m_lineHeight };
    const float ratio = size > 0.f ? size / m_lineHeight : 1.f;
    int lines = 0;
    const float width = WrapLines(text, wrapWidth > 0.f ? wrapWidth / ratio : 0.f, [&](std::string_view, float) { ++lines; });
    return { width * ratio, m_lineHeight * ratio * static_cast<float>(std::max(lines, 1)) };
}

bool Context::FontHasGlyph(GuiWchar codepoint) { return m_fonts.Contains(FontFace::Regular, codepoint); }

float Context::EmOf(float height) const { return height > 0.f ? height * m_theme.textSize / m_lineHeight : m_theme.textSize; }

// ---- Identity and state ----
void Context::PushID(const char* id) { Current().ids.push_back(MakeId(id)); }
void Context::PushID(const void* id) { Current().ids.push_back(HashPointer(id, Current().ids.back())); }
void Context::PushID(int id)
{ Current().ids.push_back(Hash(std::string_view(reinterpret_cast<const char*>(&id), sizeof(id)), Current().ids.back() ^ 0x5bd1e995u)); }
void Context::PopID() { if (Current().ids.size() > 1) Current().ids.pop_back(); }
GuiID Context::GetID(const char* id) { return MakeId(id); }

void Context::BeginDisabled(bool disabled)
{
    m_disabledStack.push_back(disabled);
    if (disabled && ++m_disabled == 1) m_alpha = .45f;
}
void Context::EndDisabled()
{
    if (m_disabledStack.empty()) return;
    if (m_disabledStack.back() && --m_disabled == 0) m_alpha = 1.f;
    m_disabledStack.pop_back();
}

void Context::SetNextItemOpen(bool open, GuiCond condition) { m_nextOpen = open ? 1 : 0; m_nextOpenCondition = condition ? condition : GuiCond_Always; }
void Context::SetItemOpen(const char* label, bool open) { Current().state[MakeId(label)] = open ? 1 : 0; }
int Context::GetStateInt(GuiID id)
{
    const auto found = Current().state.find(id);
    return found == Current().state.end() ? 0 : found->second;
}
void Context::SetStateInt(GuiID id, int value) { Current().state[id] = value; }

void Context::SetKeyboardFocusHere(int offset)
{
    if (offset < 0) m_focusId = m_last.id;
    else m_focusRequest = offset + 1;
    m_wantFrame = true;
}

// ---- Style ----
void Context::SetTheme(const Theme& theme, float scale)
{
    m_themeName = theme.name;
    m_baseTheme = theme;
    m_scale = m_baseScale = scale;
    m_theme = theme.Scaled(scale);
    m_lineHeight = std::max(m_fonts.LineHeight(FontFace::Regular, m_theme.textSize), 8.f);
    m_style.FramePadding = { m_theme.fieldPadding, std::max(std::round((m_theme.rowHeight - m_lineHeight) * .5f), 1.f) };
    m_style.ItemSpacing = { m_theme.itemSpacing, m_theme.spacing };
    m_style.ItemInnerSpacing = { m_theme.itemSpacing, m_theme.itemSpacing };
    m_style.WindowPadding = { m_theme.padding, m_theme.padding };
    m_style.FrameRounding = m_theme.radius;
    m_style.IndentSpacing = m_theme.indent;
    m_childRounding = m_theme.radius;
    m_colorStack.clear();
    m_styleStack.clear();

    const Theme& t = m_theme;
    const std::pair<GuiCol, Color> colors[] = {
        { GuiCol_Text, t.text }, { GuiCol_TextDisabled, t.textDim }, { GuiCol_WindowBg, t.panel }, { GuiCol_ChildBg, t.panel.WithAlpha(0.f) },
        { GuiCol_PopupBg, t.panelRaised }, { GuiCol_Border, t.border }, { GuiCol_BorderShadow, t.borderStrong }, { GuiCol_FrameBg, t.field },
        { GuiCol_FrameBgHovered, t.fieldHover }, { GuiCol_FrameBgActive, t.field }, { GuiCol_TitleBg, t.header }, { GuiCol_TitleBgActive, t.header },
        { GuiCol_TitleBgCollapsed, t.header }, { GuiCol_MenuBarBg, t.backdrop }, { GuiCol_ScrollbarBg, t.panel.WithAlpha(0.f) },
        { GuiCol_ScrollbarGrab, t.textDim.WithAlpha(.35f) }, { GuiCol_ScrollbarGrabHovered, t.textDim.WithAlpha(.6f) },
        { GuiCol_ScrollbarGrabActive, t.textDim.WithAlpha(.85f) }, { GuiCol_CheckMark, t.accent }, { GuiCol_CheckboxSelectedBg, t.accent },
        { GuiCol_SliderGrab, t.accent }, { GuiCol_SliderGrabActive, t.accentHover }, { GuiCol_Button, t.button }, { GuiCol_ButtonHovered, t.buttonHover },
        { GuiCol_ButtonActive, t.buttonHeld }, { GuiCol_Header, t.selection }, { GuiCol_HeaderHovered, t.hover }, { GuiCol_HeaderActive, t.selection },
        { GuiCol_Separator, t.border }, { GuiCol_SeparatorHovered, t.accent }, { GuiCol_SeparatorActive, t.accent }, { GuiCol_ResizeGrip, t.border },
        { GuiCol_ResizeGripHovered, t.accent }, { GuiCol_ResizeGripActive, t.accentHover }, { GuiCol_InputTextCursor, t.text },
        { GuiCol_TabHovered, t.hover }, { GuiCol_Tab, t.header }, { GuiCol_TabSelected, t.panel }, { GuiCol_TabSelectedOverline, t.accent },
        { GuiCol_TabDimmed, t.header }, { GuiCol_TabDimmedSelected, t.panel }, { GuiCol_TabDimmedSelectedOverline, t.borderStrong },
        { GuiCol_DockingPreview, t.accent.WithAlpha(.35f) }, { GuiCol_DockingEmptyBg, t.backdrop }, { GuiCol_PlotLines, t.accent },
        { GuiCol_PlotLinesHovered, t.accentHover }, { GuiCol_PlotHistogram, t.accent }, { GuiCol_PlotHistogramHovered, t.accentHover },
        { GuiCol_TableHeaderBg, t.header }, { GuiCol_TableBorderStrong, t.border }, { GuiCol_TableBorderLight, t.border.Faded(.6f) },
        { GuiCol_TableRowBg, t.stripe.WithAlpha(0.f) }, { GuiCol_TableRowBgAlt, t.stripe }, { GuiCol_TextLink, t.accentHover },
        { GuiCol_TextSelectedBg, t.accent.WithAlpha(.40f) }, { GuiCol_TreeLines, t.border }, { GuiCol_DragDropTarget, t.accentHover },
        { GuiCol_DragDropTargetBg, t.selection }, { GuiCol_UnsavedMarker, t.warning }, { GuiCol_NavCursor, t.accent },
        { GuiCol_NavWindowingHighlight, t.accent }, { GuiCol_NavWindowingDimBg, Color::Hex(0x000000, .3f) }, { GuiCol_ModalWindowDimBg, Color::Hex(0x000000, .45f) } };
    static_assert(sizeof(colors) / sizeof(colors[0]) == GuiCol_COUNT, "a colour for every GuiCol");
    for (const auto& [index, color] : colors) m_colors[index] = color;
}

// While a window on a screen with another scaling is open, everything that has a size follows that screen.
void Context::EnterScale(float factor)
{
    const float scale = m_baseScale * factor;
    if (std::abs(scale - m_scale) < .001f) return;
    m_scaleStack.push_back({ m_stack.size(), m_scale, m_lineHeight, m_childRounding, m_theme, m_style });
    const float change = scale / m_scale;
    m_scale = scale;
    m_theme = m_baseTheme.Scaled(scale);
    m_lineHeight = std::max(m_fonts.LineHeight(FontFace::Regular, m_theme.textSize), 8.f);
    // Not the theme's values: the program may have pushed others for this window.
    for (GuiVec2* value : { &m_style.FramePadding, &m_style.ItemSpacing, &m_style.ItemInnerSpacing, &m_style.WindowPadding })
        *value = { std::round(value->x * change), std::round(value->y * change) };
    for (float* value : { &m_style.FrameRounding, &m_style.IndentSpacing, &m_childRounding }) *value = std::round(*value * change);
}

bool Context::RefreshThemes(std::string* message)
{
    std::string problems;
    m_themes = BuiltInThemes();
    if (!themeFolder.empty()) ReadThemeFolder(themeFolder, m_themes, problems);
    m_themeNames.clear();
    for (const Theme& theme : m_themes) m_themeNames.push_back(theme.name);
    if (message) *message = problems;
    return true;
}

bool Context::ApplyTheme(const std::string& name, std::string* error)
{
    const auto theme = std::find_if(m_themes.begin(), m_themes.end(), [&](const Theme& candidate) { return candidate.name == name; });
    if (theme == m_themes.end())
    {
        // The project may name a theme whose file is gone.
        if (error) *error = "There is no theme '" + name + "'.";
        return false;
    }
    m_pendingTheme = *theme;
    m_themeEdited = false;
    m_wantFrame = true;
    return true;
}

std::vector<GuiThemeValue> Context::ThemeValues()
{
    Theme theme = m_pendingTheme ? *m_pendingTheme : m_baseTheme;
    std::vector<GuiThemeValue> values;
    for (const ThemeValue& value : UiKit::ThemeValues(theme))
    {
        GuiThemeValue& result = values.emplace_back();
        result.name = value.name;
        result.group = value.group;
        result.isColor = value.color != nullptr;
        result.value = value.color ? GuiVec4{ value.color->r, value.color->g, value.color->b, value.color->a } : GuiVec4{ *value.size, 0.f, 0.f, 0.f };
        result.minimum = value.minimum;
        result.maximum = value.maximum;
    }
    return values;
}

bool Context::SetThemeValue(const std::string& name, const GuiVec4& value)
{
    if (!m_pendingTheme) m_pendingTheme = m_baseTheme;
    for (const ThemeValue& entry : UiKit::ThemeValues(*m_pendingTheme))
    {
        if (name != entry.name) continue;
        if (entry.color) *entry.color = { Saturate(value.x), Saturate(value.y), Saturate(value.z), Saturate(value.w) };
        else *entry.size = std::clamp(value.x, entry.minimum, entry.maximum);
        m_themeEdited = m_wantFrame = true;
        return true;
    }
    return false;
}

bool Context::SaveTheme(const std::string& name, std::string* error)
{
    Theme theme = m_pendingTheme ? *m_pendingTheme : m_baseTheme;
    theme.name = name;
    std::string problem;
    if (themeFolder.empty()) problem = "This program has no folder for themes.";
    else if (WriteThemeFile(themeFolder, theme, problem))
    {
        RefreshThemes(nullptr);
        return ApplyTheme(name, error);
    }
    if (error) *error = problem;
    return false;
}

bool Context::DeleteTheme(const std::string& name, std::string* error)
{
    std::string problem;
    if (!DeleteThemeFile(themeFolder, name, problem))
    {
        if (error) *error = problem;
        return false;
    }
    RefreshThemes(nullptr);
    // A file may have replaced a built-in theme, which is back now.
    const std::string current = m_pendingTheme ? m_pendingTheme->name : m_themeName;
    if (current == name && !ApplyTheme(name, nullptr)) return ApplyTheme(m_themeNames.front(), error);
    return true;
}

void Context::PushStyleColor(GuiCol index, const GuiVec4& color)
{
    m_colorStack.push_back({ index, m_colors[index] });
    m_colors[index] = { color.x, color.y, color.z, color.w };
}
void Context::PopStyleColor(int count)
{
    for (; count > 0 && !m_colorStack.empty(); --count)
    {
        m_colors[m_colorStack.back().first] = m_colorStack.back().second;
        m_colorStack.pop_back();
    }
}

float* Context::StyleValue(GuiStyleVar index, int& components)
{
    components = 1;
    switch (index)
    {
    case GuiStyleVar_WindowPadding: components = 2; return &m_style.WindowPadding.x;
    case GuiStyleVar_FramePadding: components = 2; return &m_style.FramePadding.x;
    case GuiStyleVar_ItemSpacing: components = 2; return &m_style.ItemSpacing.x;
    case GuiStyleVar_ItemInnerSpacing: components = 2; return &m_style.ItemInnerSpacing.x;
    case GuiStyleVar_IndentSpacing: return &m_style.IndentSpacing;
    case GuiStyleVar_FrameRounding: return &m_style.FrameRounding;
    case GuiStyleVar_ChildRounding: return &m_childRounding;
    case GuiStyleVar_Alpha: return &m_alpha;
    case GuiStyleVar_FrameBorderSize: return &m_frameBorder;
    default: return &m_unusedStyle[0];      // window borders and the like are the theme's
    }
}

void Context::PushStyleVar(GuiStyleVar index, float value) { PushStyleVar(index, GuiVec2{ value, 0.f }); }
void Context::PushStyleVar(GuiStyleVar index, const GuiVec2& value)
{
    int components = 1;
    float* target = StyleValue(index, components);
    m_styleStack.push_back({ index, { target[0], components > 1 ? target[1] : 0.f } });
    target[0] = value.x;
    if (components > 1) target[1] = value.y;
}
void Context::PopStyleVar(int count)
{
    for (; count > 0 && !m_styleStack.empty(); --count)
    {
        int components = 1;
        float* target = StyleValue(m_styleStack.back().index, components);
        target[0] = m_styleStack.back().value.x;
        if (components > 1) target[1] = m_styleStack.back().value.y;
        m_styleStack.pop_back();
    }
}

GuiVec4 Context::GetStyleColor(GuiCol index)
{
    const Color& color = m_colors[index];
    return { color.r, color.g, color.b, color.a };
}

GuiDrawList* Context::GetWindowDrawList()
{
    Window& window = Current();
    Window& root = *window.root;
    if (!root.adapter) root.adapter = std::make_unique<ListAdapter>(*this, *root.ownList);
    return root.adapter.get();
}
GuiDrawList* Context::GetForegroundDrawList() { return m_foregroundAdapter.get(); }

// ---- The last item ----
bool Context::IsItemHovered(GuiHoveredFlags flags)
{
    if (IsOutside() || !m_hoveredWindow || m_current->skip) return false;
    if (!m_last.rect.Intersected(m_last.clip).Contains(m_mouse)) return false;
    if (m_last.disabled && !(flags & GuiHoveredFlags_AllowWhenDisabled)) return false;
    if (!(flags & GuiHoveredFlags_AllowWhenBlockedByPopup) && PopupBlocks(m_current)) return false;
    if (!(flags & GuiHoveredFlags_AllowWhenBlockedByActiveItem) && m_activeId && m_activeId != m_last.id) return false;
    if (m_drag.active && !(flags & GuiHoveredFlags_AllowWhenBlockedByActiveItem) && m_drag.source != m_last.id) return false;
    // Other windows and regions in between; a group may hold regions of its own.
    if (!IsWithin(m_hoveredWindow, m_current)) return false;
    if (m_hoveredWindow != m_current && m_last.id && m_last.id != m_hoveredWindow->id && !m_last.id) return false;
    if (flags & (GuiHoveredFlags_DelayShort | GuiHoveredFlags_DelayNormal))
    {
        const Id id = m_last.id ? m_last.id : Hash("##place", static_cast<Id>(m_last.rect.x0 * 7.f + m_last.rect.y0 * 1013.f));
        if (m_hoverTimeId != id || m_hoverTimeFrame < m_frame - 1) { m_hoverTimeId = id; m_hoverTime = 0.f; }
        if (m_hoverTimeFrame != m_frame) m_hoverTime += m_delta;
        m_hoverTimeFrame = m_frame;
        if (m_hoverTime < (flags & GuiHoveredFlags_DelayNormal ? .45f : .28f)) { m_wantFrame = true; return false; }
    }
    return true;
}

bool Context::IsItemClicked(GuiMouseButton button) { return m_mouseClicked[button] && IsItemHovered(0); }
bool Context::IsItemDeactivated() { return m_last.id && m_deactivatedId == m_last.id && m_deactivatedFrame == m_frame && m_activeId != m_last.id; }
bool Context::IsItemDeactivatedAfterEdit() { return IsItemDeactivated() && m_deactivatedEdited; }

// ---- What automation reads ----
bool Context::Record(WidgetKind kind, const char* label, std::string value, bool checked, bool open)
{
    if (!m_recording || Current().skip || Current().root->hidden) return false;
    RecordedWidget widget;
    widget.kind = kind;
    widget.id = m_last.id;
    widget.window = Current().root->id;
    widget.owner = Current().id;
    widget.path = Current().ids;
    widget.label = label ? label : "";
    widget.value = std::move(value);
    widget.rect = m_last.rect;
    widget.clip = m_last.clip;
    widget.enabled = m_disabled == 0;
    widget.checked = checked;
    widget.open = open;
    m_last.record = static_cast<int>(m_recorded.size());
    m_recorded.push_back(std::move(widget));
    return true;
}

void Context::NameItem(const char* label)
{
    if (!m_recording) return;
    if (m_last.record >= 0) m_recorded[static_cast<size_t>(m_last.record)].label = label;
    else Record(WidgetKind::Other, label);
}
void Context::DescribeItem(const char* tooltip)
{
    if (!m_recording) return;
    // Of text and pictures no program can name.
    if (m_last.record < 0 && !m_last.id) return;
    if (m_last.record < 0) Record(WidgetKind::Other, "");
    if (m_last.record >= 0) m_recorded[static_cast<size_t>(m_last.record)].tooltip = tooltip;
}
void Context::NameRegion(const char* label, const GuiVec2& minimum, const GuiVec2& maximum)
{
    if (!m_recording) return;
    const Item last = m_last;
    m_last = {};
    m_last.rect = { minimum.x, minimum.y, maximum.x, maximum.y };
    m_last.clip = Draw().Clip();
    Record(WidgetKind::Other, label);
    m_last = last;
}
}
