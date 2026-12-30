#include "Editor/Commands/UiQuery.h"

#include "Editor/Commands/EditorCommandText.h"

#include <algorithm>
#include <cstdio>

namespace Engine::Editor
{
namespace
{
std::string WithoutDots(std::string text)
{
    while (!text.empty() && text.back() == '.') text.pop_back();
    return text;
}

std::string IdText(uint32_t id)
{
    char text[16];
    std::snprintf(text, sizeof(text), "#%08x", id);
    return text;
}

// Whether the labels lead to the item's ID. One that shows no text itself
// ("##value" in an inspector row) also goes by the label right above it.
// Without the icon font's characters (U+E000 to U+F8FF: three bytes, 0xEE or 0xEF first) and spaces at the start.
std::string WithoutIcon(const std::string& text)
{
    size_t start = 0;
    while (start < text.size())
    {
        const auto lead = static_cast<unsigned char>(text[start]);
        if (lead == ' ') ++start;
        else if (start + 2 < text.size() && (lead == 0xEE || (lead == 0xEF && static_cast<unsigned char>(text[start + 1]) < 0xA4)))
            start += 3;
        else break;
    }
    return text.substr(start);
}

bool MatchesPath(const UiItem& item, const std::vector<std::string>& labels, const UiHash& hash)
{
    if (!item.id || !hash || item.path.empty()) return false;
    std::vector<uint32_t> ids = item.path;
    // A header drawn as PushID(label) and an empty label has its own ID there already.
    if (ids.back() != item.id) ids.push_back(item.id);
    const bool shows = !VisibleLabel(item.label).empty();
    for (size_t begin = 1; begin + labels.size() <= ids.size(); ++begin)
    {
        size_t matched = 0;
        while (matched < labels.size() && hash(labels[matched], ids[begin + matched - 1]) == ids[begin + matched]) ++matched;
        if (matched < labels.size()) continue;
        const size_t below = ids.size() - (begin + matched);
        if (below == 0 || (!shows && below <= 2)) return true;
    }
    return false;
}

std::vector<std::string> Split(const std::string& text)
{
    std::vector<std::string> parts;
    for (size_t begin = 0; begin <= text.size();)
    {
        const size_t end = std::min(text.find('/', begin), text.size());
        parts.push_back(text.substr(begin, end - begin));
        begin = end + 1;
    }
    return parts;
}

// 0: no match; higher is closer.
int Closeness(const UiItem& item, const std::string& typed, const UiHash& hash)
{
    const std::string shown = VisibleLabel(item.label);
    if (item.label == typed || (!shown.empty() && shown == typed)) return 5;
    const std::string wanted = Lower(typed);
    if (!shown.empty() && Lower(shown) == wanted) return 4;
    if (!shown.empty() && !wanted.empty() && WithoutDots(Lower(shown)) == WithoutDots(wanted)) return 4;
    // An icon in front of the text cannot be typed.
    if (const std::string plain = WithoutIcon(shown); plain.size() != shown.size() && !plain.empty() && Lower(plain) == wanted) return 4;
    if (!item.tooltip.empty() && Lower(item.tooltip) == wanted) return 3;
    if (item.id && wanted == IdText(item.id)) return 2;
    if (MatchesPath(item, { typed }, hash)) return 2;
    return typed.find('/') != std::string::npos && MatchesPath(item, Split(typed), hash) ? 2 : 0;
}

bool IsHeader(const UiItem& item) { return item.kind == UiItemKind::Tree; }
}

std::string VisibleLabel(const std::string& label) { return label.substr(0, label.find("##")); }

const char* UiItemKindName(UiItemKind kind)
{
    switch (kind)
    {
    case UiItemKind::Text: return "text";
    case UiItemKind::Button: return "button";
    case UiItemKind::Checkbox: return "checkbox";
    case UiItemKind::Radio: return "radio";
    case UiItemKind::Field: return "field";
    case UiItemKind::Combo: return "combo";
    case UiItemKind::Tree: return "tree";
    case UiItemKind::Menu: return "menu";
    case UiItemKind::MenuItem: return "menu item";
    default: return "item";
    }
}

const char* UiWindowKindName(UiWindowKind kind)
{
    switch (kind)
    {
    case UiWindowKind::Popup: return "popup";
    case UiWindowKind::Menu: return "menu";
    case UiWindowKind::MenuBar: return "menu bar";
    case UiWindowKind::Tooltip: return "tooltip";
    case UiWindowKind::DockHost: return "dock host";
    default: return "window";
    }
}

std::string UiWindowTitle(const UiWindow& window)
{
    const std::string title = VisibleLabel(window.name);
    return title.empty() ? window.name : title;
}

const UiWindow* FindUiWindow(const UiSnapshot& snapshot, const std::string& typed, std::string& error)
{
    const std::string wanted = Lower(typed);
    if (wanted == "popup")
    {
        if (!snapshot.popups.empty()) return &snapshot.windows[static_cast<size_t>(snapshot.popups.back())];
        error = "No popup or menu is open.";
        return nullptr;
    }
    // Front to back; a window that is drawn before a tab behind another.
    const UiWindow* found = nullptr;
    for (auto window = snapshot.windows.rbegin(); window != snapshot.windows.rend(); ++window)
    {
        // "level.scene *": the mark of unsaved changes comes and goes.
        const std::string title = Lower(UiWindowTitle(*window));
        const bool same = window->name == typed || title == wanted || title == wanted + " *" ||
            (wanted == "menubar" && window->kind == UiWindowKind::MenuBar);
        if (same && (!found || (!found->front && window->front))) found = &*window;
    }
    if (found) return found;
    std::vector<std::string> titles;
    for (const UiWindow& window : snapshot.windows)
        if (window.kind != UiWindowKind::DockHost) titles.push_back(UiWindowTitle(window));
    error = "No window '" + typed + "' is open. 'engine ui windows' lists them; 'engine layout open' opens a panel and "
        "'engine ui menu' a tool." + Similar(titles, typed);
    return nullptr;
}

std::vector<const UiItem*> FindUiItems(const UiSnapshot& snapshot, const UiWindow& window, const std::string& typed,
    const std::string& under, const UiHash& hash, bool texts)
{
    const int index = static_cast<int>(&window - snapshot.windows.data());
    std::vector<const UiItem*> all;
    for (const UiItem& item : snapshot.items)
        if (item.window == index) all.push_back(&item);
    if (!under.empty())
    {
        std::vector<const UiItem*> section;
        const UiItem* header = nullptr;
        for (const UiItem* item : all)
        {
            if (IsHeader(*item) && header && item->path.size() <= header->path.size()) header = nullptr;
            if (header) section.push_back(item);
            else if (IsHeader(*item) && Closeness(*item, under, hash)) header = item;
        }
        all = std::move(section);
    }
    std::vector<const UiItem*> best;
    int closest = 1;
    for (const UiItem* item : all)
    {
        if (item->kind == UiItemKind::Text && !texts) continue;
        const int closeness = Closeness(*item, typed, hash);
        if (closeness < closest) continue;
        if (closeness > closest) best.clear();
        closest = closeness;
        best.push_back(item);
    }
    return best;
}

std::string UiItemName(const UiItem& item)
{
    if (const std::string shown = VisibleLabel(item.label); !shown.empty()) return shown;
    return item.tooltip.empty() ? item.label : item.tooltip;
}

std::string DescribeUiItem(const UiItem& item)
{
    if (item.kind == UiItemKind::Text) return item.label;
    const std::string name = UiItemName(item);
    std::string text = std::string("[") + UiItemKindName(item.kind) + "] " + (name.empty() ? IdText(item.id) : name);
    if (item.kind == UiItemKind::Field || item.kind == UiItemKind::Combo) text += " = " + item.value;
    std::string state;
    const auto add = [&](const char* word) { state += (state.empty() ? "" : ", ") + std::string(word); };
    if (item.kind == UiItemKind::Checkbox) add(item.checked ? "on" : "off");
    else if (item.checked) add(item.kind == UiItemKind::Radio ? "chosen" : "on");
    if (item.kind == UiItemKind::Tree) add(item.open ? "open" : "closed");
    if (!item.enabled) add("disabled");
    return state.empty() ? text : text + "  (" + state + ")";
}

std::string UiArea(const UiRect& rect, const UiRect& viewport)
{
    const float width = viewport.right - viewport.left, height = viewport.bottom - viewport.top;
    if (width <= 0.f || height <= 0.f) return "unknown";
    const float x = ((rect.left + rect.right) * .5f - viewport.left) / width;
    const float y = ((rect.top + rect.bottom) * .5f - viewport.top) / height;
    const std::string across = x < .33f ? "left" : x > .67f ? "right" : "";
    // A panel over most of the height is at a side, not at the top or bottom.
    const bool tall = rect.bottom - rect.top > height * .6f;
    const std::string down = tall ? "" : y < .33f ? "top" : y > .67f ? "bottom" : "";
    if (across.empty() && down.empty()) return "center";
    return down.empty() ? across : across.empty() ? down : down + " " + across;
}
}
