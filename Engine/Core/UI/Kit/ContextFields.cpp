#include "Core/UI/Kit/Context.h"

#include <algorithm>
#include <cfloat>
#include <cstdlib>
#include <cstring>

// Text editing, numbers and colours.
namespace Engine::UiKit
{
namespace
{
bool IsContinuation(char character) { return (static_cast<uint8_t>(character) & 0xC0) == 0x80; }
size_t Previous(const std::string& text, size_t offset)
{
    if (offset == 0) return 0;
    do --offset; while (offset > 0 && IsContinuation(text[offset]));
    return offset;
}
size_t Next(const std::string& text, size_t offset)
{
    if (offset >= text.size()) return text.size();
    do ++offset; while (offset < text.size() && IsContinuation(text[offset]));
    return offset;
}
bool IsWord(char character) { return static_cast<uint8_t>(character) >= 0x80 || std::isalnum(static_cast<uint8_t>(character)) || character == '_'; }
size_t PreviousWord(const std::string& text, size_t offset)
{
    while (offset > 0 && !IsWord(text[offset - 1])) --offset;
    while (offset > 0 && IsWord(text[offset - 1])) --offset;
    return offset;
}
size_t NextWord(const std::string& text, size_t offset)
{
    while (offset < text.size() && IsWord(text[offset])) ++offset;
    while (offset < text.size() && !IsWord(text[offset])) ++offset;
    return offset;
}

// What is typed into a number field: numbers with + - * / and brackets, so "1080/2" works.
class Calculator
{
public:
    explicit Calculator(const char* text) : m_at(text) {}
    bool Run(double& result)
    {
        result = Sum();
        Skip();
        return m_ok && std::isfinite(result);
    }

private:
    void Skip() { while (*m_at == ' ') ++m_at; }
    double Sum()
    {
        double value = Product();
        for (Skip(); *m_at == '+' || *m_at == '-'; Skip()) value = *m_at++ == '+' ? value + Product() : value - Product();
        return value;
    }
    double Product()
    {
        double value = Factor();
        for (Skip(); *m_at == '*' || *m_at == '/'; Skip()) value = *m_at++ == '*' ? value * Factor() : value / Factor();
        return value;
    }
    double Factor()
    {
        Skip();
        if (*m_at == '-') { ++m_at; return -Factor(); }
        if (*m_at == '+') { ++m_at; return Factor(); }
        if (*m_at == '(')
        {
            ++m_at;
            const double value = Sum();
            Skip();
            if (*m_at == ')') ++m_at;
            return value;
        }
        char* end = nullptr;
        const double value = std::strtod(m_at, &end);
        if (end == m_at) { m_ok = false; return 0.; }
        m_at = end;
        return value;
    }
    const char* m_at;
    bool m_ok = true;
};

int Decimals(const char* format)
{
    const char* mark = format ? std::strchr(format, '%') : nullptr;
    while (mark && mark[1] == '%') mark = std::strchr(mark + 2, '%');
    if (!mark) return -1;
    for (++mark; *mark && !std::isalpha(static_cast<uint8_t>(*mark)); ++mark)
        if (*mark == '.') return std::atoi(mark + 1);
    return *mark == 'd' || *mark == 'i' || *mark == 'u' ? 0 : *mark == 'f' ? 6 : -1;
}

void RgbToHsv(const float* rgb, float& h, float& s, float& v)
{
    const float high = std::max({ rgb[0], rgb[1], rgb[2] }), low = std::min({ rgb[0], rgb[1], rgb[2] }), range = high - low;
    v = high;
    s = high > 0.f ? range / high : 0.f;
    if (range <= 0.f) return;       // keeps the hue
    h = high == rgb[0] ? (rgb[1] - rgb[2]) / range : high == rgb[1] ? 2.f + (rgb[2] - rgb[0]) / range : 4.f + (rgb[0] - rgb[1]) / range;
    h /= 6.f;
    if (h < 0.f) h += 1.f;
}
}

// ---- Text editing ----
void Context::StartEdit(Id id, const std::string& text, bool selectAll, bool number)
{
    m_edit = {};
    m_edit.id = id;
    m_edit.text = m_edit.original = text;
    m_edit.cursor = text.size();
    m_edit.anchor = selectAll ? 0 : m_edit.cursor;
    m_edit.number = number;
    m_edit.startFrame = m_edit.seenFrame = m_frame;
    m_wantFrame = true;
}

void Context::PushUndo(bool typing)
{
    if (!typing || !m_edit.typing || m_edit.undo.empty()) m_edit.undo.push_back({ m_edit.text, m_edit.cursor });
    if (m_edit.undo.size() > 200) m_edit.undo.erase(m_edit.undo.begin());
    m_edit.redo.clear();
    m_edit.typing = typing;
}

bool Context::EditText(Id id, const Rect& rect, std::string& text, size_t capacity, const char* hint, GuiInputTextFlags flags,
    bool& submitted, bool number)
{
    const bool readOnly = (flags & GuiInputTextFlags_ReadOnly) != 0;
    const float size = m_theme.textSize;
    const float left = rect.x0 + m_style.FramePadding.x, room = std::max(rect.Width() - m_style.FramePadding.x * 2.f, 1.f);
    submitted = false;
    if (id == m_activeId) m_activeSeen = true;

    const bool hovered = ItemHoverable(rect, id);
    if (hovered) m_cursor = GuiMouseCursor_TextInput;
    bool editing = m_edit.id == id;
    const bool requested = m_focusId == id || m_focusRequest == 1;
    if (m_focusRequest > 0) --m_focusRequest;
    if (requested && !editing)
    {
        m_focusId = 0;
        StartEdit(id, text, true, number);
        SetActive(id);
        editing = true;
    }
    if (hovered && m_mouseClicked[0])
    {
        if (!editing) { StartEdit(id, text, (flags & GuiInputTextFlags_AutoSelectAll) != 0, number); editing = true; }
        SetActive(id);
        m_edit.selecting = m_edit.startFrame != m_frame || !(flags & GuiInputTextFlags_AutoSelectAll);
        if (m_edit.selecting)
        {
            m_edit.cursor = m_fonts.OffsetAt(FontFace::Regular, size, m_edit.text, m_mouse.x - left + m_edit.scroll);
            if (!m_io.KeyShift) m_edit.anchor = m_edit.cursor;
        }
        m_edit.typing = false;
        m_edit.blink = 0.f;
    }
    if (editing && hovered && m_mouseDouble[0])
    {
        size_t from = m_edit.cursor, to = m_edit.cursor;
        while (from > 0 && IsWord(m_edit.text[from - 1])) --from;
        while (to < m_edit.text.size() && IsWord(m_edit.text[to])) ++to;
        m_edit.anchor = from;
        m_edit.cursor = to;
        m_edit.selecting = false;
    }
    // A click elsewhere, or another item that became active, ends it; what was typed stays.
    if (editing && ((m_mouseClicked[0] && !hovered) || (m_activeId && m_activeId != id)))
    {
        const std::string kept = m_edit.text;
        const bool changed = m_edit.changed;
        if (m_activeId == id) { m_activeEdited = changed; SetActive(0); }
        m_edit = {};
        editing = false;
        m_wantFrame = true;
        if (number && changed) { text = kept; submitted = true; }
    }

    bool changed = false;
    if (editing)
    {
        TextEdit& edit = m_edit;
        edit.seenFrame = m_frame;
        SetActive(id);
        if (edit.selecting && m_mouseDown[0] && !m_mouseClicked[0])
            edit.cursor = m_fonts.OffsetAt(FontFace::Regular, size, edit.text, m_mouse.x - left + edit.scroll);
        if (!m_mouseDown[0]) edit.selecting = false;
        edit.cursor = std::min(edit.cursor, edit.text.size());
        edit.anchor = std::min(edit.anchor, edit.text.size());

        const auto selected = [&] { return std::pair{ std::min(edit.cursor, edit.anchor), std::max(edit.cursor, edit.anchor) }; };
        const auto erase = [&]
        {
            const auto [from, to] = selected();
            edit.text.erase(from, to - from);
            edit.cursor = edit.anchor = from;
        };
        const auto insert = [&](std::string added)
        {
            erase();
            const size_t limit = capacity > 0 ? capacity - 1 : 0;
            if (edit.text.size() + added.size() > limit)
            {
                size_t keep = limit > edit.text.size() ? limit - edit.text.size() : 0;
                while (keep > 0 && keep < added.size() && IsContinuation(added[keep])) --keep;
                added.resize(std::min(keep, added.size()));
            }
            edit.text.insert(edit.cursor, added);
            edit.cursor += added.size();
            edit.anchor = edit.cursor;
            changed = true;
        };
        const auto move = [&](size_t to) { edit.cursor = to; if (!m_io.KeyShift) edit.anchor = to; edit.typing = false; edit.blink = 0.f; };
        const bool control = m_io.KeyCtrl && !m_io.KeyAlt;
        const auto [from, to] = selected();
        if (IsKeyPressed(GuiKey_LeftArrow, true)) move(from != to && !m_io.KeyShift ? from : control ? PreviousWord(edit.text, edit.cursor) : Previous(edit.text, edit.cursor));
        if (IsKeyPressed(GuiKey_RightArrow, true)) move(from != to && !m_io.KeyShift ? to : control ? NextWord(edit.text, edit.cursor) : Next(edit.text, edit.cursor));
        if (IsKeyPressed(GuiKey_Home, true) || (IsKeyPressed(GuiKey_UpArrow, true) && !number)) move(0);
        if (IsKeyPressed(GuiKey_End, true) || (IsKeyPressed(GuiKey_DownArrow, true) && !number)) move(edit.text.size());
        if (control && IsKeyPressed(GuiKey_A, false)) { edit.anchor = 0; edit.cursor = edit.text.size(); }
        const bool copies = control && (IsKeyPressed(GuiKey_C, false) || IsKeyPressed(GuiKey_Insert, false));
        const bool cuts = control && IsKeyPressed(GuiKey_X, false) && !readOnly;
        if ((copies || cuts) && writeClipboard)
        {
            const auto [begin, end] = selected();
            if (end > begin) writeClipboard(edit.text.substr(begin, end - begin));
            if (cuts && end > begin) { PushUndo(false); erase(); changed = true; }
        }
        if (!readOnly)
        {
            if (control && IsKeyPressed(GuiKey_V, true) && readClipboard)
            {
                std::string pasted = readClipboard();
                pasted.erase(std::remove_if(pasted.begin(), pasted.end(), [](char c) { return c == '\r' || c == '\n'; }), pasted.end());
                if (!pasted.empty()) { PushUndo(false); insert(pasted); }
            }
            const auto step = [&](auto& source, auto& target)
            {
                if (source.empty()) return;
                target.push_back({ edit.text, edit.cursor });
                edit.text = source.back().first;
                edit.cursor = edit.anchor = std::min(source.back().second, edit.text.size());
                source.pop_back();
                edit.typing = false;
                changed = true;
            };
            if (control && !m_io.KeyShift && IsKeyPressed(GuiKey_Z, true)) step(edit.undo, edit.redo);
            else if (control && (IsKeyPressed(GuiKey_Y, true) || (m_io.KeyShift && IsKeyPressed(GuiKey_Z, true)))) step(edit.redo, edit.undo);
            const bool back = IsKeyPressed(GuiKey_Backspace, true), forward = IsKeyPressed(GuiKey_Delete, true);
            if (back || forward)
            {
                if (edit.cursor == edit.anchor)
                    edit.anchor = back ? (control ? PreviousWord(edit.text, edit.cursor) : Previous(edit.text, edit.cursor))
                        : (control ? NextWord(edit.text, edit.cursor) : Next(edit.text, edit.cursor));
                if (edit.cursor != edit.anchor) { const size_t start = edit.anchor, end = edit.cursor; PushUndo(false); edit.anchor = start; edit.cursor = end; erase(); changed = true; }
                edit.blink = 0.f;
            }
            std::string typed;
            for (const uint32_t codepoint : m_typed)
            {
                if (m_io.KeyCtrl != m_io.KeyAlt) continue;      // shortcuts; AltGr is both
                if (((flags & GuiInputTextFlags_CharsDecimal) || number) && !std::strchr("0123456789.-+*/()eE ", static_cast<int>(std::min(codepoint, 127u)))) continue;
                AppendUtf8(typed, codepoint);
            }
            if (!typed.empty()) { PushUndo(edit.cursor == edit.anchor); insert(typed); edit.blink = 0.f; }
        }
        if (changed) { edit.changed = true; m_activeEdited = true; text = edit.text; m_last.edited = true; }
        if (IsKeyPressed(GuiKey_Enter, false) || IsKeyPressed(GuiKey_KeypadEnter, false) || IsKeyPressed(GuiKey_Tab, false))
        {
            submitted = !IsKeyPressed(GuiKey_Tab, false) || number;
            text = edit.text;
            // Tab goes on to the next field.
            if (IsKeyPressed(GuiKey_Tab, false)) { if (m_io.KeyShift) m_focusId = m_previousField; else m_focusRequest = 1; }
            const bool wasEdited = edit.changed;
            m_activeEdited = wasEdited;
            SetActive(0);
            m_edit = {};
            editing = false;
        }
        else if (IsKeyPressed(GuiKey_Escape, false))
        {
            changed = edit.text != edit.original && !number;
            text = edit.original;
            m_activeEdited = false;
            SetActive(0);
            m_edit = {};
            editing = false;
        }
    }
    m_previousField = id;

    // ---- Drawing ----
    DrawFrame(rect, id, hovered, editing);
    Draw().PushClip({ rect.x0 + 2.f, rect.y0, rect.x1 - 2.f, rect.y1 });
    const std::string& shown = editing ? m_edit.text : text;
    const float height = m_lineHeight, top = std::round(rect.y0 + (rect.Height() - height) * .5f);
    if (editing)
    {
        const float caret = m_fonts.Measure(FontFace::Regular, size, std::string_view(shown).substr(0, m_edit.cursor));
        const float whole = m_fonts.Measure(FontFace::Regular, size, shown);
        if (caret - m_edit.scroll > room - 1.f) m_edit.scroll = caret - room + 1.f;
        if (caret - m_edit.scroll < 0.f) m_edit.scroll = std::max(caret - room * .25f, 0.f);
        m_edit.scroll = std::clamp(m_edit.scroll, 0.f, std::max(whole - room + 1.f, 0.f));
        const float x = left - std::round(m_edit.scroll);
        const size_t from = std::min(m_edit.cursor, m_edit.anchor), to = std::max(m_edit.cursor, m_edit.anchor);
        if (from != to)
            Draw().Box({ x + m_fonts.Measure(FontFace::Regular, size, std::string_view(shown).substr(0, from)), top,
                x + m_fonts.Measure(FontFace::Regular, size, std::string_view(shown).substr(0, to)), top + height }, Style(GuiCol_TextSelectedBg), 2.f);
        DrawLabel({ x, top }, Style(GuiCol_Text), shown);
        if (std::fmod(m_edit.blink, 1.06f) < .6f)
            Draw().Box({ std::round(x + caret), top, std::round(x + caret) + std::max(std::round(1.4f * m_scale), 1.f), top + height }, Style(GuiCol_InputTextCursor));
        m_edit.caret = { x + caret, top + height };
    }
    else if (shown.empty() && hint) DrawLabel({ left, top }, Style(GuiCol_TextDisabled), hint);
    else if (number) DrawTextIn({ left, rect.y0, left + room, rect.y1 }, Style(GuiCol_Text), shown, .5f);
    else DrawTextIn({ left, rect.y0, left + room, rect.y1 }, Style(GuiCol_Text), shown);
    if (editing && shown.empty() && hint) DrawLabel({ left, top }, Style(GuiCol_TextDisabled).Faded(.6f), hint);
    Draw().PopClip();
    return changed;
}

bool Context::InputText(const char* label, const char* hint, char* buffer, size_t size, GuiInputTextFlags flags)
{
    const Id id = MakeId(label);
    const Row row = FieldRow(label, id);
    if (!ItemAdd(row.field, id)) { if (m_focusRequest > 0) --m_focusRequest; return false; }
    if (m_typeRequest == id) { m_focusId = id; m_typeRequest = 0; }
    std::string text(buffer, strnlen(buffer, size));
    bool submitted = false;
    const bool changed = EditText(id, row.field, text, size, hint, flags, submitted, false);
    const bool report = flags & GuiInputTextFlags_EnterReturnsTrue ? submitted : changed;
    // With EnterReturnsTrue the buffer still follows the typing, as elsewhere.
    if ((changed || submitted) && size > 0 && !(flags & GuiInputTextFlags_ReadOnly))
    {
        const size_t length = std::min(text.size(), size - 1);
        std::memcpy(buffer, text.data(), length);
        buffer[length] = 0;
    }
    FieldLabel(row, label);
    Record(WidgetKind::Field, label, text.empty() && hint ? hint : text);
    return report;
}

// ---- Numbers ----
double Context::ReadNumber(GuiDataType type, const void* value)
{
    switch (type)
    {
    case GuiDataType_S32: return *static_cast<const int32_t*>(value);
    case GuiDataType_U32: return *static_cast<const uint32_t*>(value);
    case GuiDataType_Double: return *static_cast<const double*>(value);
    default: return *static_cast<const float*>(value);
    }
}

bool Context::WriteNumber(GuiDataType type, void* value, double number)
{
    if (!std::isfinite(number)) return false;
    const double before = ReadNumber(type, value);
    switch (type)
    {
    case GuiDataType_S32: *static_cast<int32_t*>(value) = static_cast<int32_t>(std::clamp(std::round(number), -2147483648.0, 2147483647.0)); break;
    case GuiDataType_U32: *static_cast<uint32_t*>(value) = static_cast<uint32_t>(std::clamp(std::round(number), 0.0, 4294967295.0)); break;
    case GuiDataType_Double: *static_cast<double*>(value) = number; break;
    default: *static_cast<float*>(value) = static_cast<float>(number); break;
    }
    return ReadNumber(type, value) != before;
}

std::string Context::FormatNumber(GuiDataType type, double value, const char* format)
{
    char text[96];
    if (!format) format = type == GuiDataType_S32 || type == GuiDataType_U32 ? "%d" : "%.3f";
    if (type == GuiDataType_S32 || type == GuiDataType_U32)
    {
        const int decimals = Decimals(format);
        const char* mark = std::strchr(format, '%');
        const bool real = mark && std::strpbrk(mark, "feg") && decimals != 0;
        if (real) std::snprintf(text, sizeof(text), format, value);
        else if (type == GuiDataType_S32) std::snprintf(text, sizeof(text), format, static_cast<int32_t>(value));
        else std::snprintf(text, sizeof(text), format, static_cast<uint32_t>(value));
    }
    else std::snprintf(text, sizeof(text), format, value == 0. ? 0. : value);
    return text;
}

double Context::RoundToFormat(double value, const char* format)
{
    const int decimals = Decimals(format);
    if (decimals < 0 || decimals > 9) return value;
    const double factor = std::pow(10., decimals);
    return std::round(value * factor) / factor;
}

bool Context::NumberTyping(Id id, const Rect& rect, GuiDataType type, void* value, const void* minimum, const void* maximum,
    const char* format, GuiSliderFlags flags)
{
    (void)format;
    char start[64];
    const double before = ReadNumber(type, value);
    std::snprintf(start, sizeof(start), type == GuiDataType_Float || type == GuiDataType_Double ? "%.6g" : "%.0f", before);
    if (m_edit.id != id) { StartEdit(id, start, true, true); SetActive(id); m_edit.selecting = false; }
    std::string text = m_edit.text;
    bool submitted = false;
    EditText(id, rect, text, 63, nullptr, 0, submitted, true);
    if (!submitted) return false;
    double number = 0.;
    if (!Calculator(text.c_str()).Run(number)) return false;
    const double low = minimum ? ReadNumber(type, minimum) : 0., high = maximum ? ReadNumber(type, maximum) : 0.;
    if ((flags & GuiSliderFlags_AlwaysClamp) && low < high) number = std::clamp(number, low, high);
    const bool changed = WriteNumber(type, value, number);
    if (changed) m_deactivatedEdited = true;
    return changed;
}

bool Context::DragField(Id id, const Rect& rect, GuiDataType type, void* value, float speed, const void* minimum, const void* maximum,
    const char* format, GuiSliderFlags flags, const Color* stripe, const char* label)
{
    if (!ItemAdd(rect, id)) return false;
    const bool whole = type == GuiDataType_S32 || type == GuiDataType_U32;
    const double low = minimum ? ReadNumber(type, minimum) : 0., high = maximum ? ReadNumber(type, maximum) : 0.;
    const bool limited = low < high || (minimum && maximum && low == high && (low != 0. || type == GuiDataType_U32) && false);
    const std::string shown = FormatNumber(type, ReadNumber(type, value), format);
    const bool typeNow = m_typeRequest == id || m_focusId == id || m_focusRequest == 1;
    if (m_edit.id == id || (typeNow && !(flags & GuiSliderFlags_NoInput)))
    {
        if (m_typeRequest == id) m_typeRequest = 0;
        if (m_focusId == id) m_focusId = 0;
        if (m_focusRequest == 1 && m_edit.id != id) m_focusRequest = 0;
        const bool changed = NumberTyping(id, rect, type, value, minimum, maximum, format, flags);
        Record(WidgetKind::Field, label, shown);
        return changed;
    }
    if (m_focusRequest > 0) --m_focusRequest;

    const bool wasActive = m_activeId == id;
    const ButtonState state = ButtonBehavior(rect, id);
    if (state.hovered || state.held) m_cursor = GuiMouseCursor_ResizeEW;
    bool changed = false;
    const float moved = m_io.MouseDragMaxDistanceSqr[0];
    if (m_activeId == id && !wasActive) m_dragValue = ReadNumber(type, value);
    if (!(flags & GuiSliderFlags_NoInput) && ((state.hovered && m_mouseDouble[0]) || (state.pressed && moved < 9.f) ||
        (state.hovered && m_mouseClicked[0] && m_io.KeyCtrl)))
    {
        // A click without a drag types, as does a double click.
        StartEdit(id, "", true, true);
        m_edit = {};
        m_typeRequest = id;
        m_wantFrame = true;
    }
    else if (state.held && moved >= 9.f && m_io.MouseDelta.x != 0.f)
    {
        double step = speed != 0.f ? speed : limited ? (high - low) * .005 : 1.;
        if (m_io.KeyShift) step *= 10.;
        if (m_io.KeyAlt) step *= .01;
        // Small steps in a wide range follow the value, on a logarithmic field.
        if ((flags & GuiSliderFlags_Logarithmic) && limited) step *= std::max(std::abs(m_dragValue) / std::max(std::abs(high), 1e-9) * 10., .01);
        m_dragValue += m_io.MouseDelta.x / m_scale * step;
        if (limited) m_dragValue = std::clamp(m_dragValue, low, high);
        changed = WriteNumber(type, value, whole ? m_dragValue : RoundToFormat(m_dragValue, format));
        if (changed) MarkEdited();
    }
    DrawFrame(rect, id, state.hovered || state.held, state.held);
    float left = rect.x0 + 3.f;
    if (stripe)
    {
        Draw().Box({ rect.x0, rect.y0, rect.x0 + 3.f * m_scale, rect.y1 }, Tint(*stripe), m_style.FrameRounding, CornersLeft);
        left += 3.f * m_scale;
    }
    if (limited && high > low && !whole)
    {
        // How far along its range the value is.
        const float share = Saturate(static_cast<float>((ReadNumber(type, value) - low) / (high - low)));
        const float inset = 1.f;
        if (share > 0.f) Draw().Box({ rect.x0 + inset, rect.y1 - 2.f * m_scale - inset, rect.x0 + inset + (rect.Width() - inset * 2.f) * share, rect.y1 - inset }, Style(GuiCol_SliderGrab).Faded(.75f), 1.f);
    }
    DrawTextIn({ left, rect.y0, rect.x1 - 3.f, rect.y1 }, Style(GuiCol_Text), shown, .5f);
    Record(WidgetKind::Field, label, shown);
    return changed;
}

bool Context::DragScalar(const char* label, GuiDataType type, void* values, int components, float speed, const void* minimum,
    const void* maximum, const char* format, GuiSliderFlags flags)
{
    const Id id = MakeId(label);
    const Row row = FieldRow(label, id);
    if (components == 1)
    {
        const bool changed = DragField(id, row.field, type, values, speed, minimum, maximum, format, flags, nullptr, label);
        FieldLabel(row, label);
        return changed;
    }
    const float gap = 3.f * m_scale;
    const float width = (row.field.Width() - gap * static_cast<float>(components - 1)) / static_cast<float>(components);
    bool changed = false, edited = false;
    const int touches = m_touches;
    PushID(label);
    for (int index = 0; index < components; ++index)
    {
        char name[8];
        std::snprintf(name, sizeof(name), "##%d", index);
        const float x = std::round(row.field.x0 + (width + gap) * static_cast<float>(index));
        const Rect rect{ x, row.field.y0, index + 1 == components ? row.field.x1 : std::round(x + width), row.field.y1 };
        // Three or four numbers are nearly always X, Y, Z and W.
        changed |= DragField(MakeId(name), rect, type, static_cast<uint8_t*>(values) + TypeSize(type) * static_cast<size_t>(index), speed,
            minimum, maximum, format, flags, components > 2 && m_showAxes ? &m_theme.axis[index] : nullptr, name);
        edited |= m_last.edited;
    }
    PopID();
    FieldLabel(row, label);
    ItemAdd(row.field, 0);
    m_last.edited = edited;
    m_last.id = m_touches != touches ? m_touchedId : id;
    return changed;
}

bool Context::DragFloatRange2(const char* label, float* low, float* high, float speed, float minimum, float maximum, const char* format,
    const char* formatHigh, GuiSliderFlags flags)
{
    const Id id = MakeId(label);
    const Row row = FieldRow(label, id);
    const float middle = std::round(row.field.Center().x), gap = 2.f * m_scale;
    const bool limited = minimum < maximum;
    const float lowLimits[] = { limited ? minimum : -FLT_MAX, limited ? std::min(maximum, *high) : *high };
    const float highLimits[] = { limited ? std::max(minimum, *low) : *low, limited ? maximum : FLT_MAX };
    const int touches = m_touches;
    PushID(label);
    bool changed = DragField(MakeId("##low"), { row.field.x0, row.field.y0, middle - gap, row.field.y1 }, GuiDataType_Float, low, speed,
        &lowLimits[0], &lowLimits[1], format, flags, nullptr, "##low");
    changed |= DragField(MakeId("##high"), { middle + gap, row.field.y0, row.field.x1, row.field.y1 }, GuiDataType_Float, high, speed,
        &highLimits[0], &highLimits[1], formatHigh ? formatHigh : format, flags, nullptr, "##high");
    PopID();
    FieldLabel(row, label);
    ItemAdd(row.field, 0);
    m_last.id = m_touches != touches ? m_touchedId : id;
    return changed;
}

bool Context::SliderScalar(const char* label, GuiDataType type, void* value, const void* minimum, const void* maximum, const char* format,
    GuiSliderFlags flags)
{
    const Id id = MakeId(label);
    const Row row = FieldRow(label, id);
    const Rect& rect = row.field;
    if (!ItemAdd(rect, id)) return false;
    const double low = ReadNumber(type, minimum), high = ReadNumber(type, maximum);
    const bool whole = type == GuiDataType_S32 || type == GuiDataType_U32;
    const std::string shown = FormatNumber(type, ReadNumber(type, value), format);
    const bool typeNow = m_typeRequest == id || m_focusId == id || m_focusRequest == 1;
    if (m_edit.id == id || (typeNow && !(flags & GuiSliderFlags_NoInput)))
    {
        if (m_typeRequest == id) m_typeRequest = 0;
        if (m_focusId == id) m_focusId = 0;
        if (m_focusRequest == 1 && m_edit.id != id) m_focusRequest = 0;
        const bool changed = NumberTyping(id, rect, type, value, minimum, maximum, format, flags);
        FieldLabel(row, label);
        Record(WidgetKind::Field, label, shown);
        return changed;
    }
    if (m_focusRequest > 0) --m_focusRequest;

    const bool logarithmic = (flags & GuiSliderFlags_Logarithmic) && low >= 0. && high > low;
    const double floor = logarithmic ? std::max(low, high * 1e-4) : low;
    const auto share = [&](double number)
    {
        if (high == low) return 0.f;
        if (logarithmic) return Saturate(static_cast<float>(std::log(std::max(number, floor) / floor) / std::log(high / floor)));
        return Saturate(static_cast<float>((number - low) / (high - low)));
    };
    // The value stands in a column at the right, so the track stays readable.
    const float valueWidth = std::min(std::max(TextWidth(shown) + 10.f * m_scale, 46.f * m_scale), rect.Width() * .45f);
    const Rect box{ rect.x1 - valueWidth, rect.y0, rect.x1, rect.y1 };
    const float knob = 6.5f * m_scale;
    const Rect track{ rect.x0 + knob, rect.y0, std::max(box.x0 - m_style.ItemInnerSpacing.x - knob, rect.x0 + knob + 1.f), rect.y1 };
    const bool onValue = m_mouse.x >= box.x0 - 1.f;
    const ButtonState state = ButtonBehavior(rect, id);
    if (m_activeId == id && m_activatedFrame == m_frame) m_dragValue = onValue ? 1. : 0.;
    bool changed = false;
    if (state.hovered && !(flags & GuiSliderFlags_NoInput) && ((m_mouseClicked[0] && m_io.KeyCtrl) || (onValue && m_mouseClicked[0]) || m_mouseDouble[0]))
    {
        m_typeRequest = id;
        m_wantFrame = true;
    }
    else if (state.held && m_dragValue == 0.)
    {
        const double at = Saturate((m_mouse.x - track.x0) / track.Width());
        double number = logarithmic ? (at <= 0. ? low : floor * std::pow(high / floor, at)) : low + (high - low) * at;
        if (!whole) number = RoundToFormat(number, format);
        changed = WriteNumber(type, value, std::clamp(number, std::min(low, high), std::max(low, high)));
        if (changed) MarkEdited();
    }
    const float glow = Animate(id, state.hovered || state.held);
    const float middle = std::round(rect.Center().y), thickness = 2.f * m_scale;
    const float x = track.x0 + track.Width() * share(ReadNumber(type, value));
    Draw().Box({ track.x0 - knob, middle - thickness, track.x1 + knob, middle + thickness }, Style(GuiCol_FrameBg), thickness);
    Draw().BoxStroke({ track.x0 - knob, middle - thickness, track.x1 + knob, middle + thickness }, Style(GuiCol_Border), thickness);
    Draw().Box({ track.x0 - knob, middle - thickness, x, middle + thickness }, Lerp(Style(GuiCol_SliderGrab), Style(GuiCol_SliderGrabActive), glow), thickness);
    Draw().Circle({ x, middle + 1.f }, knob, Tint(m_theme.shadow).Faded(.5f));
    Draw().Circle({ x, middle }, knob, Lerp(Style(GuiCol_SliderGrab), Style(GuiCol_SliderGrabActive), glow));
    Draw().Circle({ x, middle }, Lerp(knob * .55f, knob * .4f, state.held ? 1.f : glow), Tint(m_theme.textOnAccent));
    const float valueGlow = Animate(id + 1, state.hovered && onValue);
    Draw().Box(box, Lerp(Style(GuiCol_FrameBg), Style(GuiCol_FrameBgHovered), valueGlow), m_style.FrameRounding);
    Draw().BoxStroke(box, Lerp(Style(GuiCol_Border), Style(GuiCol_BorderShadow), valueGlow), m_style.FrameRounding);
    DrawTextIn(box.Expanded(-3.f), Style(GuiCol_Text), shown, .5f);
    if (state.hovered && onValue) m_cursor = GuiMouseCursor_TextInput;
    FieldLabel(row, label);
    Record(WidgetKind::Field, label, shown);
    return changed;
}

bool Context::InputScalar(const char* label, GuiDataType type, void* value, const void* step, const void* stepFast, const char* format,
    GuiInputTextFlags flags)
{
    const Id id = MakeId(label);
    const Row row = FieldRow(label, id);
    const float side = step ? std::min(row.field.Height(), row.field.Width() * .25f) : 0.f;
    Rect field = row.field;
    field.x1 -= side * 2.f;
    if (!ItemAdd(field, id)) return false;
    const std::string shown = FormatNumber(type, ReadNumber(type, value), format);
    if (m_typeRequest == id) { m_focusId = id; m_typeRequest = 0; }
    std::string text = m_edit.id == id ? m_edit.text : shown;
    bool submitted = false;
    const bool typed = EditText(id, field, text, 63, nullptr, flags | GuiInputTextFlags_AutoSelectAll, submitted, true);
    bool changed = false;
    double number = 0.;
    const bool wantsEnter = (flags & GuiInputTextFlags_EnterReturnsTrue) != 0;
    if ((submitted || (typed && !wantsEnter)) && !(flags & GuiInputTextFlags_ReadOnly) && Calculator(text.c_str()).Run(number))
        changed = WriteNumber(type, value, number) || (wantsEnter && submitted);
    const Item item = m_last;
    Record(WidgetKind::Field, label, shown);
    if (step)
    {
        PushID(label);
        const double amount = ReadNumber(type, m_io.KeyCtrl && stepFast ? stepFast : step);
        for (int index = 0; index < 2; ++index)
        {
            const Id button = MakeId(index ? "##more" : "##less");
            const Rect rect{ field.x1 + side * static_cast<float>(index), field.y0, field.x1 + side * static_cast<float>(index + 1), field.y1 };
            ItemAdd(rect, button);
            const ButtonState state = ButtonBehavior(rect.Expanded(-1.f), button);
            const bool repeats = state.held && state.hovered && IsMouseClicked(0, true) && !m_mouseClicked[0];
            Draw().Box(rect.Expanded(-2.f), Style(GuiCol_ButtonHovered).Faded(Animate(button, state.hovered)), m_style.FrameRounding);
            const Vec2 center{ std::round(rect.Center().x), std::round(rect.Center().y) };
            const float arm = 3.5f * m_scale;
            const Color color = Style(state.hovered ? GuiCol_Text : GuiCol_TextDisabled);
            Draw().Box({ center.x - arm, center.y - .7f, center.x + arm, center.y + .7f }, color);
            if (index) Draw().Box({ center.x - .7f, center.y - arm, center.x + .7f, center.y + arm }, color);
            if (state.pressed || repeats)
            {
                StopTyping();
                changed |= WriteNumber(type, value, ReadNumber(type, value) + (index ? amount : -amount));
            }
            Record(WidgetKind::Button, index ? "+" : "-");
        }
        PopID();
    }
    m_last = item;
    m_last.rect = row.field;
    if (changed) MarkEdited();
    FieldLabel(row, label);
    return changed;
}

// ---- Colours ----
void Context::ColorPicker(float* color, bool alpha, bool& changed)
{
    float hue = m_pickerHue, saturation = m_pickerSaturation, value = 0.f;
    RgbToHsv(color, hue, saturation, value);
    if (value <= 0.f) saturation = m_pickerSaturation;      // black keeps where the marker was
    if (std::abs(hue) < 1e-4f && m_pickerHue > .999f) hue = m_pickerHue;
    const float scale = std::max(value, 1.f);       // brighter than white: the field shows the colour below its strength
    const float side = 190.f * m_scale, bar = 16.f * m_scale, gap = 8.f * m_scale;
    const Vec2 origin = Current().layout.cursor;
    const Rect field = Rect::FromSize(origin, { side, side });
    const Rect hueBar = Rect::FromSize({ field.x1 + gap, origin.y }, { bar, side });
    const Rect alphaBar = Rect::FromSize({ hueBar.x1 + gap, origin.y }, { bar, side });
    ItemSize({ (alpha ? alphaBar.x1 : hueBar.x1) - origin.x, side });
    const auto rgbOf = [](float h, float s, float v) { float r, g, b; Gui::ColorConvertHSVtoRGB(h, s, v, r, g, b); return Color{ r, g, b, 1.f }; };
    bool moved = false;

    const Id fieldId = MakeId("##field"), hueId = MakeId("##hue"), alphaId = MakeId("##alpha");
    ItemAdd(field, fieldId);
    if (ButtonBehavior(field, fieldId, 1, true).held)
    {
        saturation = Saturate((m_mouse.x - field.x0) / side);
        value = Saturate(1.f - (m_mouse.y - field.y0) / side) * scale;
        moved = true;
    }
    ItemAdd(hueBar, hueId);
    if (ButtonBehavior(hueBar, hueId, 1, true).held) { hue = std::min(Saturate((m_mouse.y - hueBar.y0) / side), .9999f); moved = true; }
    if (alpha)
    {
        ItemAdd(alphaBar, alphaId);
        if (ButtonBehavior(alphaBar, alphaId, 1, true).held)
        {
            const float next = Saturate(1.f - (m_mouse.y - alphaBar.y0) / side);
            changed |= next != color[3];
            color[3] = next;
        }
    }
    m_pickerHue = hue;
    m_pickerSaturation = saturation;
    if (moved)
    {
        const Color rgb = rgbOf(hue, saturation, value);
        changed |= rgb.r != color[0] || rgb.g != color[1] || rgb.b != color[2];
        color[0] = rgb.r; color[1] = rgb.g; color[2] = rgb.b;
    }

    const float radius = m_theme.radius;
    Draw().BoxGradient(field, { 1.f, 1.f, 1.f, 1.f }, rgbOf(hue, 1.f, 1.f), radius, CornersAll, true);
    Draw().BoxGradient(field, { 0.f, 0.f, 0.f, 0.f }, { 0.f, 0.f, 0.f, 1.f }, radius);
    Draw().BoxStroke(field, Style(GuiCol_BorderShadow), radius);
    for (int part = 0; part < 6; ++part)
        Draw().BoxGradient({ hueBar.x0, hueBar.y0 + side * static_cast<float>(part) / 6.f, hueBar.x1, hueBar.y0 + side * static_cast<float>(part + 1) / 6.f },
            rgbOf(static_cast<float>(part) / 6.f, 1.f, 1.f), rgbOf(static_cast<float>(part + 1) / 6.f, 1.f, 1.f), radius,
            part == 0 ? CornersTop : part == 5 ? CornersBottom : CornersNone);
    const auto handle = [&](const Rect& strip, float at)
    {
        const float y = strip.y0 + side * at;
        Draw().BoxStroke({ strip.x0 - 3.f, y - 4.f, strip.x1 + 3.f, y + 4.f }, { 0.f, 0.f, 0.f, .6f }, 4.f, 3.f);
        Draw().BoxStroke({ strip.x0 - 2.f, y - 3.f, strip.x1 + 2.f, y + 3.f }, { 1.f, 1.f, 1.f, 1.f }, 3.f, 1.6f);
    };
    handle(hueBar, hue);
    if (alpha)
    {
        const float opaque[4] = { color[0], color[1], color[2], 1.f };
        DrawColor(alphaBar, opaque, false, radius);
        const Color solid{ Saturate(color[0]), Saturate(color[1]), Saturate(color[2]), 1.f };
        Draw().Box(alphaBar, Color::Hex(0x909090), radius);
        Draw().BoxGradient(alphaBar, solid, solid.WithAlpha(0.f), radius);
        handle(alphaBar, 1.f - Saturate(color[3]));
    }
    const Vec2 marker{ field.x0 + side * saturation, field.y0 + side * (1.f - Saturate(value / scale)) };
    Draw().Circle(marker, 6.f * m_scale, { Saturate(color[0]), Saturate(color[1]), Saturate(color[2]), 1.f });
    Draw().CircleStroke(marker, 7.5f * m_scale, { 0.f, 0.f, 0.f, .5f }, 1.5f);
    Draw().CircleStroke(marker, 6.5f * m_scale, { 1.f, 1.f, 1.f, 1.f }, 1.8f);
}

bool Context::ColorEdit(const char* label, float* color, bool alpha, GuiColorEditFlags flags)
{
    alpha = alpha && !(flags & GuiColorEditFlags_NoAlpha);
    const Id id = MakeId(label), popupId = Hash("##picker", id);
    const float side = FrameHeight();
    bool changed = false;
    const bool fields = !(flags & GuiColorEditFlags_NoInputs);
    Row row;
    if (fields) row = FieldRow(label, id);
    else
    {
        row.field = Rect::FromSize(Current().layout.cursor, { side, side });
        row.labelWidth = flags & GuiColorEditFlags_NoLabel ? 0.f : TextWidth(Visible(label));
        ItemSize({ side + (row.labelWidth > 0.f ? m_style.ItemInnerSpacing.x + row.labelWidth : 0.f), side }, m_style.FramePadding.y);
    }
    const int touches = m_touches;
    PushID(label);
    const Rect swatch{ row.field.x0, row.field.y0, row.field.x0 + (fields ? std::min(side * 1.5f, row.field.Width() * .3f) : side), row.field.y1 };
    const Id swatchId = MakeId("##swatch");
    if (ItemAdd(swatch, swatchId))
    {
        const ButtonState state = ButtonBehavior(swatch, swatchId);
        DrawColor(swatch, color, alpha, m_style.FrameRounding);
        if (const float glow = Animate(swatchId, state.hovered); glow > 0.f) Draw().BoxStroke(swatch, Style(GuiCol_CheckMark).Faded(glow), m_style.FrameRounding, 1.5f);
        if (state.pressed && !(flags & GuiColorEditFlags_NoPicker) &&
            std::find(m_closedPopups.begin(), m_closedPopups.end(), popupId) == m_closedPopups.end())
        {
            char hex[16];
            std::snprintf(hex, sizeof(hex), "%02X%02X%02X", static_cast<int>(Saturate(color[0]) * 255.f + .5f), static_cast<int>(Saturate(color[1]) * 255.f + .5f), static_cast<int>(Saturate(color[2]) * 255.f + .5f));
            m_pickerHex = hex;
            OpenPopupId(popupId, Popup::Place::Below, swatch, 0.f, false);
        }
        Record(WidgetKind::Button, label);
    }
    if (fields)
    {
        const int count = alpha ? 4 : 3;
        const float gap = 3.f * m_scale, start = swatch.x1 + gap;
        const float width = (row.field.x1 - start - gap * static_cast<float>(count - 1)) / static_cast<float>(count);
        for (int index = 0; index < count; ++index)
        {
            char name[8];
            std::snprintf(name, sizeof(name), "##%c", "RGBA"[index]);
            const float x = std::round(start + (width + gap) * static_cast<float>(index));
            const float zero = 0.f, none = 0.f;
            const Color stripes[] = { m_theme.axis[0], m_theme.axis[1], m_theme.axis[2], m_theme.axis[3] };
            const float before = color[index];
            const bool edited = DragField(MakeId(name), { x, row.field.y0, index + 1 == count ? row.field.x1 : std::round(x + width), row.field.y1 }, GuiDataType_Float,
                &color[index], .004f, &zero, &none, width < 44.f * m_scale ? "%.2f" : "%.3f", 0, &stripes[index], name);
            if (edited) color[index] = std::max(color[index], 0.f);
            changed |= color[index] != before;
        }
    }
    if (BeginPopupId(popupId, nullptr, nullptr, 0, false, false))
    {
        const Item item = m_last;
        ColorPicker(color, alpha, changed);
        const float width = (190.f + 8.f + 16.f + (alpha ? 24.f : 0.f)) * m_scale;
        m_showAxes = true;
        SetNextItemWidth(width);
        const float zero = 0.f;
        if (DragScalar("##values", GuiDataType_Float, color, alpha ? 4 : 3, .004f, &zero, &zero, "%.3f", 0))
        {
            for (int index = 0; index < (alpha ? 4 : 3); ++index) color[index] = std::max(color[index], 0.f);
            changed = true;
        }
        char hex[16] = {};
        if (m_edit.id != MakeId("##hex"))
            std::snprintf(hex, sizeof(hex), "%02X%02X%02X", static_cast<int>(Saturate(color[0]) * 255.f + .5f), static_cast<int>(Saturate(color[1]) * 255.f + .5f), static_cast<int>(Saturate(color[2]) * 255.f + .5f));
        else std::snprintf(hex, sizeof(hex), "%s", m_pickerHex.c_str());
        SetNextItemWidth(width);
        if (InputText("##hex", "RRGGBB", hex, sizeof(hex), 0))
        {
            const char* digits = hex[0] == '#' ? hex + 1 : hex;
            char* end = nullptr;
            const unsigned long rgb = std::strtoul(digits, &end, 16);
            if (end - digits == 6)
            {
                const Color parsed = Color::Hex(static_cast<uint32_t>(rgb));
                color[0] = parsed.r; color[1] = parsed.g; color[2] = parsed.b;
                changed = true;
            }
        }
        m_pickerHex = hex;
        EndPopup();
        m_last = item;
    }
    PopID();
    if (!(flags & GuiColorEditFlags_NoLabel)) FieldLabel(row, label);
    ItemAdd(row.field, 0);
    m_last.id = m_touches != touches ? m_touchedId : id;
    if (changed) MarkEdited();
    return changed;
}

// ---- Long text ----
void Context::TextBlock(const char* label, const char* text, const GuiVec2& size, bool scrollToBottom)
{
    const Id id = MakeId(label);
    BeginChild(label, size, GuiChildFlags_FrameStyle, GuiWindowFlags_HorizontalScrollbar);
    Window& window = Current();
    if (!window.skip)
    {
        const std::string_view whole(text);
        const Vec2 start = window.layout.cursor;
        // Lines are counted, and only those that show are drawn.
        std::vector<size_t> lines{ 0 };
        for (size_t offset = 0; offset < whole.size(); ++offset)
            if (whole[offset] == '\n') lines.push_back(offset + 1);
        const auto lineText = [&](size_t index)
        {
            const size_t end = index + 1 < lines.size() ? lines[index + 1] - 1 : whole.size();
            std::string_view line = whole.substr(lines[index], end - lines[index]);
            if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
            return line;
        };
        BlockSelection& selection = m_blockSelection;
        const Id area = Hash("##text", id);
        const auto offsetAt = [&](Vec2 point)
        {
            const float row = std::floor((point.y - start.y) / m_lineHeight);
            const size_t index = static_cast<size_t>(std::clamp(row, 0.f, static_cast<float>(lines.size() - 1)));
            return lines[index] + m_fonts.OffsetAt(FontFace::Mono, m_theme.smallSize, lineText(index), point.x - start.x);
        };
        const ButtonState state = ButtonBehavior(window.clip, area, 1, true);
        if (state.hovered) m_cursor = GuiMouseCursor_TextInput;
        if (state.pressed) { selection = { id, offsetAt(m_mouse), offsetAt(m_mouse) }; m_focused = &window; }
        else if (state.held && selection.id == id)
        {
            selection.end = offsetAt(m_mouse);
            if (m_mouse.y > window.clip.y1) window.scrollGoal.y += m_lineHeight;
            if (m_mouse.y < window.clip.y0) window.scrollGoal.y -= m_lineHeight;
        }
        const bool keys = m_focused == &window && !m_edit.id && m_io.KeyCtrl;
        if (keys && IsKeyPressed(GuiKey_A, false)) selection = { id, 0, whole.size() };
        const size_t from = std::min(std::min(selection.begin, selection.end), whole.size()), to = std::min(std::max(selection.begin, selection.end), whole.size());
        if (keys && IsKeyPressed(GuiKey_C, false) && selection.id == id && to > from && writeClipboard) writeClipboard(std::string(whole.substr(from, to - from)));

        const Rect clip = Draw().Clip();
        const size_t first = static_cast<size_t>(std::clamp((clip.y0 - start.y) / m_lineHeight, 0.f, static_cast<float>(lines.size())));
        float widest = window.content.x;
        for (size_t index = first; index < lines.size(); ++index)
        {
            const float y = start.y + static_cast<float>(index) * m_lineHeight;
            if (y > clip.y1) break;
            const std::string_view line = lineText(index);
            if (selection.id == id && to > from && lines[index] < to && lines[index] + line.size() + 1 > from)
            {
                const size_t a = from > lines[index] ? from - lines[index] : 0, b = std::min(to - lines[index], line.size());
                const float x0 = m_fonts.Measure(FontFace::Mono, m_theme.smallSize, line.substr(0, std::min(a, line.size())));
                const float x1 = m_fonts.Measure(FontFace::Mono, m_theme.smallSize, line.substr(0, b)) + (to > lines[index] + line.size() ? 5.f : 0.f);
                Draw().Box({ start.x + x0, y, start.x + x1, y + m_lineHeight }, Style(GuiCol_TextSelectedBg));
            }
            DrawLabel({ start.x, y + std::floor((m_lineHeight - m_fonts.LineHeight(FontFace::Mono, m_theme.smallSize)) * .5f) }, Style(GuiCol_Text), line, FontFace::Mono, m_theme.smallSize);
            widest = std::max(widest, m_fonts.Measure(FontFace::Mono, m_theme.smallSize, line));
        }
        const Vec2 extent{ widest, static_cast<float>(lines.size()) * m_lineHeight };
        ItemSize(extent);
        ItemAdd(Rect::FromSize(start, extent), id);
        if (m_recording) Record(WidgetKind::Field, label, std::string(whole.substr(0, 4000)));
        if (scrollToBottom)
        {
            window.scrollGoal.y = std::max(extent.y + window.padding.y * 2.f - window.inner.Height(), 0.f);
            window.scroll.y = window.scrollGoal.y;
        }
    }
    EndChild();
}
}
