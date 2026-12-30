#include "Core/UI/Kit/Context.h"

#include <algorithm>
#include <cstring>

// Tab bars and tables.
namespace Engine::UiKit
{
namespace
{
constexpr float NarrowestTab = 84.f;
constexpr float NarrowestColumn = 20.f;
}

// ---- Tabs ----
float Context::TabWidth(std::string_view label, bool closable)
{ return std::ceil(TextWidth(label) + m_theme.padding * 2.6f + (closable ? 16.f * m_scale : 0.f)); }

// One tab of a bar or of a docked panel. Returns true when its close button was pressed.
bool Context::DrawTab(const Rect& rect, Id id, std::string_view label, bool selected, bool focused, bool closable, bool& pressed)
{
    bool closed = false;
    const float side = 15.f * m_scale;
    const Rect cross = Rect::FromSize({ rect.x1 - side - 6.f * m_scale, std::round(rect.Center().y - side * .5f) }, { side, side });
    const Id closeId = Hash("##close", id);
    ButtonState close;
    // The close button first: it lies on the tab.
    const bool roomy = closable && rect.Width() > side * 2.6f;
    if (roomy) close = ButtonBehavior(cross, closeId);
    ItemAdd(rect, id);
    const ButtonState state = close.hovered || close.held ? ButtonState{} : ButtonBehavior(rect, id, 1, true);
    const bool hovered = state.hovered || close.hovered;
    pressed = state.pressed;
    closed = close.pressed || (closable && state.hovered && m_mouseClicked[2]);

    const float glow = Animate(id, hovered, 24.f), on = Animate(Hash("##selected", id), selected, 24.f);
    const float radius = std::min(m_theme.radius + 1.f, rect.Height() * .4f);
    if (selected) Draw().Box(rect, Style(GuiCol_TabSelected), radius, CornersTop);
    else if (glow > 0.f) Draw().Box(Rect{ rect.x0 + 1.f, rect.y0 + 2.f, rect.x1 - 1.f, rect.y1 - 3.f }, Style(GuiCol_TabHovered).Faded(glow), radius);
    if (on > 0.f)
    {
        const float half = (rect.Width() * .5f - radius) * on, middle = rect.Center().x;
        Draw().Box({ middle - half, rect.y0, middle + half, rect.y0 + 2.f * m_scale },
            Style(focused ? GuiCol_TabSelectedOverline : GuiCol_TabDimmedSelectedOverline), 1.f);
    }
    const Color text = Lerp(Style(GuiCol_TextDisabled), Style(GuiCol_Text), std::max(on, glow * .7f));
    const float inset = m_theme.padding * 1.3f;
    DrawTextIn({ rect.x0 + std::min(inset, rect.Width() * .15f), rect.y0 + 1.f, roomy ? cross.x0 - 2.f : rect.x1 - 3.f, rect.y1 }, text, label);
    if (roomy)
    {
        const float shown = std::max({ glow, on * .6f, Animate(closeId, close.hovered) });
        if (close.hovered) Draw().Box(cross, Style(GuiCol_ButtonHovered), 3.f * m_scale);
        const Vec2 center = cross.Center();
        const float arm = 3.f * m_scale;
        const Color color = Style(close.hovered ? GuiCol_Text : GuiCol_TextDisabled).Faded(shown);
        Draw().Line({ center.x - arm, center.y - arm }, { center.x + arm, center.y + arm }, color, 1.2f * m_scale);
        Draw().Line({ center.x - arm, center.y + arm }, { center.x + arm, center.y - arm }, color, 1.2f * m_scale);
    }
    return closed;
}

void Context::FitTabs(TabStrip& strip, const std::vector<std::pair<Id, float>>& tabs, Id selected, const Rect& rect)
{
    const auto total = [&](float cap)
    {
        float width = 0.f;
        for (const auto& [id, wanted] : tabs) width += std::min(wanted, cap) + 2.f;
        return width;
    };
    strip.cap = 1e6f;
    if (total(strip.cap) > rect.Width())
    {
        float low = NarrowestTab * m_scale, high = std::max(rect.Width(), low);
        for (int step = 0; step < 12; ++step)
        {
            const float middle = (low + high) * .5f;
            (total(middle) <= rect.Width() ? low : high) = middle;
        }
        strip.cap = std::floor(low);
    }
    strip.hidden = std::max(total(strip.cap) - rect.Width(), 0.f);
    if (strip.hidden > 0.f && m_hoveredWindow == m_current && !m_current->barY && rect.Contains(m_mouse))
        strip.scroll -= (m_wheel.y != 0.f ? m_wheel.y : m_wheel.x) * 70.f * m_scale;
    if (strip.shown != selected)
    {
        strip.shown = selected;
        float x = 0.f;
        for (const auto& [id, wanted] : tabs)
        {
            const float width = std::min(wanted, strip.cap) + 2.f, margin = 24.f * m_scale;
            if (id == selected) strip.scroll = std::clamp(strip.scroll, x + width + margin - rect.Width(), std::max(x - margin, x + width + margin - rect.Width()));
            x += width;
        }
    }
    strip.scroll = std::round(std::clamp(strip.scroll, 0.f, strip.hidden));
}

void Context::FadeTabs(const TabStrip& strip, const Rect& rect, const Color& below)
{
    const float width = std::min(22.f * m_scale, rect.Width() * .3f);
    if (strip.scroll > 0.f)
        Draw().BoxGradient({ rect.x0, rect.y0, rect.x0 + width, rect.y1 - 1.f }, below, below.Faded(0.f), 0.f, CornersAll, true);
    if (strip.scroll < strip.hidden)
        Draw().BoxGradient({ rect.x1 - width, rect.y0, rect.x1, rect.y1 - 1.f }, below.Faded(0.f), below, 0.f, CornersAll, true);
}

bool Context::BeginTabBar(const char* id, GuiTabBarFlags)
{
    if (Current().skip) return false;
    const Id barId = MakeId(id);
    std::unique_ptr<TabBar>& stored = m_tabBars[barId];
    if (!stored) stored = std::make_unique<TabBar>();
    TabBar& bar = *stored;
    bar.id = barId;
    if (bar.next) { bar.selected = bar.next; bar.next = 0; }
    const Layout& layout = Current().layout;
    const float height = std::round(m_lineHeight + 11.f * m_scale);
    bar.rect = Rect::FromSize(layout.cursor, { std::max(layout.work.x1 - layout.cursor.x, 1.f), height });
    bar.x = bar.rect.x0;
    bar.lastFrame = m_frame;
    bar.window = Current().id;
    // By what the tabs needed in the last frame.
    std::vector<std::pair<Id, float>> widths;
    for (const TabBar::Tab& tab : bar.tabs) widths.push_back({ tab.id, tab.width });
    FitTabs(bar.strip, widths, bar.selected, bar.rect);
    bar.x -= bar.strip.scroll;
    Draw().Box({ bar.rect.x0, bar.rect.y1 - 1.f, bar.rect.x1, bar.rect.y1 }, Style(GuiCol_Border));
    ItemSize({ 0.f, height });
    PushID(id);
    m_tabStack.push_back(&bar);
    return true;
}

void Context::EndTabBar()
{
    if (m_tabStack.empty()) return;
    TabBar& bar = *m_tabStack.back();
    m_tabStack.pop_back();
    if (!Current().skip) FadeTabs(bar.strip, bar.rect, Style(GuiCol_WindowBg));
    bar.tabs.erase(std::remove_if(bar.tabs.begin(), bar.tabs.end(), [&](const TabBar::Tab& tab) { return tab.seen != m_frame; }), bar.tabs.end());
    const bool there = std::any_of(bar.tabs.begin(), bar.tabs.end(), [&](const TabBar::Tab& tab) { return tab.id == bar.selected; });
    if (!there && !bar.tabs.empty()) { bar.next = bar.tabs.front().id; m_wantFrame = true; }
    PopID();
}

bool Context::BeginTabItem(const char* label, bool* open, GuiTabItemFlags flags)
{
    if (m_tabStack.empty() || (open && !*open)) return false;
    TabBar& bar = *m_tabStack.back();
    const Id id = MakeId(label);
    const std::string_view text = Visible(label);
    auto found = std::find_if(bar.tabs.begin(), bar.tabs.end(), [&](const TabBar::Tab& tab) { return tab.id == id; });
    if (found == bar.tabs.end()) { bar.tabs.push_back({ id }); found = std::prev(bar.tabs.end()); m_wantFrame = true; }
    found->seen = m_frame;
    found->width = TabWidth(text, open != nullptr);
    if (!bar.selected) bar.selected = id;
    if (flags & 2) { bar.next = id; m_wantFrame = true; }       // set selected
    const float width = std::min(found->width, bar.strip.cap);
    const Rect rect{ bar.x, bar.rect.y0, bar.x + width, bar.rect.y1 };
    bar.x += width + 2.f;
    const bool selected = bar.selected == id;
    bool pressed = false;
    Draw().PushClip(bar.rect);
    const bool closed = DrawTab(rect, id, text, selected, true, open != nullptr, pressed);
    Record(WidgetKind::Tab, label, {}, selected);
    Draw().PopClip();
    if (pressed) { bar.next = id; m_wantFrame = true; }
    if (closed) { *open = false; m_wantFrame = true; }
    if (!selected || closed) return false;
    Current().ids.push_back(id);
    return true;
}

void Context::EndTabItem() { PopID(); }

// ---- Tables ----
bool Context::BeginTable(const char* id, int columns, GuiTableFlags flags, const GuiVec2& size)
{
    if (columns <= 0 || Current().skip) return false;
    const Id tableId = MakeId(id);
    std::unique_ptr<Table>& stored = m_tables[tableId];
    if (!stored) stored = std::make_unique<Table>();
    Table& table = *stored;
    if (table.lastFrame == m_frame) return false;       // the same table twice
    const bool fresh = table.lastFrame < m_frame - 1;
    table.id = tableId;
    if (table.columns.size() != static_cast<size_t>(columns)) table.columns.assign(static_cast<size_t>(columns), {});
    if (table.lastFrame < 0)
        if (const auto saved = m_savedTables.find(tableId); saved != m_savedTables.end() && saved->second.size() == table.columns.size())
            for (size_t index = 0; index < table.columns.size(); ++index)
            {
                table.columns[index].share = table.columns[index].width = saved->second[index];
                table.columns[index].sized = true;
            }
    table.lastFrame = m_frame;
    table.flags = flags;
    table.child = (flags & GuiTableFlags_ScrollY) != 0;
    if (table.child)
    {
        BeginChild(id, size, 0, 0);
        if (Current().skip) { EndChild(); return false; }
    }
    table.window = m_current;
    Layout& layout = Current().layout;
    table.cellPadding = { std::round(6.f * m_scale), std::round(2.f * m_scale) };
    const float width = !table.child && size.x > 0.f ? size.x : std::max(layout.work.x1 - layout.cursor.x + (table.child ? 0.f : size.x), 1.f);
    table.outer = Rect::FromSize(layout.cursor, { width, 0.f });
    table.rowTop = table.rowBottom = table.bodyTop = layout.cursor.y;
    table.headerHeight = 0.f;
    table.setup = 0;
    table.column = table.row = -1;
    table.rowOpen = table.cellOpen = table.laidOut = table.clipPushed = false;
    for (Column& column : table.columns)
    {
        // Widths by content only grow while the table is open: changing numbers do not make it jump.
        column.content = fresh ? column.contentNow : std::max(column.content, column.contentNow);
        column.contentNow = 0.f;
        column.flags = 0;
        column.given = 0.f;
        column.label.clear();
    }
    if (fresh) m_wantFrame = true;
    table.saved = layout;
    PushID(id);
    m_tableStack.push_back(&table);
    return true;
}

void Context::TableSetupColumn(const char* label, GuiTableColumnFlags flags, float width)
{
    if (m_tableStack.empty()) return;
    Table& table = *m_tableStack.back();
    if (table.setup >= static_cast<int>(table.columns.size())) return;
    Column& column = table.columns[static_cast<size_t>(table.setup++)];
    column.label = Visible(label);
    column.flags = flags;
    column.given = width;
}

void Context::LayoutColumns(Table& table)
{
    if (table.laidOut) return;
    table.laidOut = true;
    const int sizing = table.flags & 0xE000;
    const float padding = table.cellPadding.x * 2.f;
    const auto isFixed = [&](const Column& column)
    { return (column.flags & GuiTableColumnFlags_WidthFixed) || (sizing == GuiTableFlags_SizingFixedFit && !(column.flags & GuiTableColumnFlags_WidthStretch)); };
    float fixed = 0.f, shares = 0.f;
    for (Column& column : table.columns)
    {
        if (isFixed(column))
        {
            if (!column.sized) column.width = (column.given > 0.f ? column.given : std::max(column.content, 8.f)) + padding;
            fixed += column.width;
            continue;
        }
        if (!column.sized)
            column.share = (column.flags & GuiTableColumnFlags_WidthStretch) && column.given > 0.f ? column.given
                : sizing == GuiTableFlags_SizingStretchProp ? std::max(column.content, 12.f) + padding : 1.f;
        shares += column.share;
    }
    const float total = table.outer.Width();
    const float shrink = fixed > total && fixed > 0.f ? total / fixed : 1.f;
    const float rest = std::max(total - fixed * shrink, 0.f);
    float x = table.outer.x0;
    for (Column& column : table.columns)
    {
        column.x0 = std::round(x);
        x += isFixed(column) ? column.width * shrink : shares > 0.f ? rest * column.share / shares : 0.f;
        column.x1 = std::round(x);
    }
}

void Context::BeginCell(Table& table, int index)
{
    table.column = index;
    table.cellOpen = true;
    const Column& column = CurrentColumn(table);
    Window& window = Current();
    Layout& layout = window.layout;
    const float left = column.x0 + table.cellPadding.x;
    layout.start.x = left;
    layout.cursor = layout.maximum = { left, table.rowTop + table.cellPadding.y };
    layout.previousEnd = layout.cursor;
    layout.indent = layout.lineHeight = layout.baseline = layout.previousHeight = layout.previousBaseline = 0.f;
    layout.sameLine = false;
    layout.fillId = 0;
    layout.cell = left - window.rect.x0 + window.shownScroll.x;
    layout.work.x0 = left;
    layout.work.x1 = std::max(column.x1 - table.cellPadding.x, left + 1.f);
    const Rect clip = Draw().Clip();
    Draw().PushClip({ column.x0 + 1.f, clip.y0, column.x1, clip.y1 });
}

void Context::EndCell(Table& table)
{
    if (!table.cellOpen) return;
    table.cellOpen = false;
    const Layout& layout = Current().layout;
    Column& column = CurrentColumn(table);
    column.contentNow = std::max(column.contentNow, layout.maximum.x - layout.start.x);
    table.rowBottom = std::max(table.rowBottom, layout.maximum.y + table.cellPadding.y);
    Draw().PopClip();
}

void Context::EndRow(Table& table)
{
    if (!table.rowOpen) return;
    EndCell(table);
    table.rowOpen = false;
    table.rowBottom = std::round(table.rowBottom);
    const Rect row{ table.outer.x0, table.rowTop, table.outer.x1, table.rowBottom };
    if (table.stripe != NoStripe) Draw().MoveBox(table.stripe, row);
    if ((table.flags & 0x80) && table.row > 0)       // inner horizontal borders
        Draw().Box({ row.x0, row.y0, row.x1, row.y0 + 1.f }, Style(GuiCol_TableBorderLight));
    table.rowTop = table.rowBottom;
}

void Context::TableNextRow()
{
    if (m_tableStack.empty()) return;
    Table& table = *m_tableStack.back();
    LayoutColumns(table);
    EndRow(table);
    ++table.row;
    table.column = -1;
    table.rowOpen = true;
    table.rowBottom = table.rowTop + m_lineHeight * .5f;
    // Its height is known at its end; the box waits here, below the cells.
    table.stripe = (table.flags & GuiTableFlags_RowBg) && (table.row & 1) ? Draw().PlaceBox(Style(GuiCol_TableRowBgAlt)) : NoStripe;
}

bool Context::TableNextColumn()
{
    if (m_tableStack.empty()) return false;
    Table& table = *m_tableStack.back();
    if (!table.rowOpen || table.column + 1 >= static_cast<int>(table.columns.size())) TableNextRow();
    const int next = table.column + 1;
    EndCell(table);
    BeginCell(table, next);
    return true;
}

void Context::TableHeadersRow()
{
    if (m_tableStack.empty()) return;
    Table& table = *m_tableStack.back();
    LayoutColumns(table);
    EndRow(table);
    const Window& window = Current();
    const float height = std::round(m_lineHeight + 7.f * m_scale);
    // The header of a scrolling table stays at its top.
    const float y = table.child ? table.rowTop + window.shownScroll.y : table.rowTop;
    const Rect header{ table.outer.x0, y, table.outer.x1, y + height };
    Draw().Box(header, Style(GuiCol_TableHeaderBg), m_theme.radius, CornersTop);
    Draw().Box({ header.x0, header.y1 - 1.f, header.x1, header.y1 }, Style(GuiCol_TableBorderStrong));
    for (size_t index = 0; index < table.columns.size(); ++index)
    {
        Column& column = table.columns[index];
        const Rect cell{ column.x0 + table.cellPadding.x, y, column.x1 - table.cellPadding.x * .5f, y + height };
        ItemAdd({ column.x0, y, column.x1, y + height }, 0);
        DrawTextIn(cell, Style(GuiCol_TextDisabled), column.label, 0.f, FontFace::Semibold, m_theme.smallSize);
        column.contentNow = std::max(column.contentNow, TextWidth(column.label, FontFace::Semibold, m_theme.smallSize));
        Record(WidgetKind::Text, column.label.c_str());
    }
    table.headerHeight = height;
    table.rowTop += height;
    table.rowBottom = table.bodyTop = table.rowTop;
    const Rect clip = Draw().Clip();
    Draw().PushClip({ clip.x0, header.y1, clip.x1, clip.y1 });
    table.clipPushed = true;
}

void Context::EndTable()
{
    if (m_tableStack.empty()) return;
    Table& table = *m_tableStack.back();
    LayoutColumns(table);
    EndRow(table);
    if (table.clipPushed) Draw().PopClip();
    table.outer.y1 = table.rowBottom;
    Window& window = Current();
    // Lines of a scrolling table reach over what shows of it.
    const Rect shown = table.child ? Rect{ table.outer.x0, window.inner.y0, table.outer.x1, std::max(window.inner.y1, table.outer.y1) } : table.outer;
    const size_t count = table.columns.size();
    if (table.flags & GuiTableFlags_BordersInnerV)
        for (size_t index = 0; index + 1 < count; ++index)
            Draw().Box({ table.columns[index].x1, shown.y0, table.columns[index].x1 + 1.f, shown.y1 }, Style(GuiCol_TableBorderLight));
    if (table.flags & GuiTableFlags_Resizable)
        for (size_t index = 0; index + 1 < count; ++index)
        {
            const float x = table.columns[index].x1, reach = 3.f * m_scale;
            const float bottom = table.headerHeight > 0.f ? shown.y0 + table.headerHeight : shown.y1;
            const Id id = Hash("##resize" + std::to_string(index), table.id);
            const ButtonState state = ButtonBehavior({ x - reach, shown.y0, x + reach + 1.f, bottom }, id, 1, true);
            if (!state.hovered && !state.held) continue;
            m_cursor = GuiMouseCursor_ResizeEW;
            Draw().Box({ x - .5f, shown.y0, x + 1.5f, shown.y1 }, Style(GuiCol_SeparatorActive));
            if (state.pressed) m_activeOffset.x = x - m_mouse.x;
            if (!state.held || state.pressed) continue;
            for (Column& column : table.columns) { column.width = column.share = column.x1 - column.x0; column.sized = true; }
            Column& left = table.columns[index];
            Column& right = table.columns[index + 1];
            const float both = left.width + right.width, least = std::min(NarrowestColumn * m_scale, both * .5f);
            left.width = left.share = std::clamp(m_mouse.x + m_activeOffset.x - left.x0, least, both - least);
            right.width = right.share = both - left.width;
            m_layoutDirty = true;
        }
    if (table.flags & 0x500)        // outer borders
        Draw().BoxStroke(shown, Style(GuiCol_TableBorderStrong), table.child ? 0.f : m_theme.radius);
    PopID();
    window.layout = table.saved;
    const Rect outer = table.outer;
    m_tableStack.pop_back();
    ItemSize({ outer.Width(), outer.Height() });
    ItemAdd(outer, 0);
    if (table.child) EndChild();
}
}
