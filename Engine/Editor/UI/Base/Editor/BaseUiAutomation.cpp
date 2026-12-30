#include "pch.h"
#include "Editor/UI/Base/Editor/BaseUiAutomation.h"

#include "Editor/UI/Shell/PanelHost.h"
#include <filesystem>
#include <fstream>
#include <iterator>

namespace Engine::Editor
{
namespace
{
// After the user's last click or key, before a command takes the input.
constexpr auto UserPause = std::chrono::milliseconds(500);

UiRect ToRect(const UiKit::Rect& rect) { return { rect.x0, rect.y0, rect.x1, rect.y1 }; }

// Up to the "##" that hides the rest.
bool HasVisibleText(const std::string& label) { return !label.empty() && label.rfind("##", 0) != 0; }

UiWindowKind ToKind(UiKit::WindowInfo::Kind kind)
{
    switch (kind)
    {
    case UiKit::WindowInfo::Kind::Popup: return UiWindowKind::Popup;
    case UiKit::WindowInfo::Kind::Menu: return UiWindowKind::Menu;
    case UiKit::WindowInfo::Kind::MenuBar: return UiWindowKind::MenuBar;
    case UiKit::WindowInfo::Kind::Tooltip: return UiWindowKind::Tooltip;
    case UiKit::WindowInfo::Kind::DockHost: return UiWindowKind::DockHost;
    default: return UiWindowKind::Window;
    }
}

UiItemKind ToKind(UiKit::WidgetKind kind)
{
    switch (kind)
    {
    case UiKit::WidgetKind::Text: return UiItemKind::Text;
    case UiKit::WidgetKind::Button: return UiItemKind::Button;
    case UiKit::WidgetKind::Checkbox: return UiItemKind::Checkbox;
    case UiKit::WidgetKind::Radio: return UiItemKind::Radio;
    case UiKit::WidgetKind::Field: return UiItemKind::Field;
    case UiKit::WidgetKind::Combo: return UiItemKind::Combo;
    case UiKit::WidgetKind::Tree: return UiItemKind::Tree;
    case UiKit::WidgetKind::Menu: return UiItemKind::Menu;
    case UiKit::WidgetKind::MenuItem: return UiItemKind::MenuItem;
    default: return UiItemKind::Other;
    }
}
}

// ---- Input -----------------------------------------------------------------
GuiKey BaseUiAutomation::FindKey(const std::string& name) const
{
    if (name == "Ctrl") return GuiKey_LeftCtrl;
    if (name == "Shift") return GuiKey_LeftShift;
    if (name == "Alt") return GuiKey_LeftAlt;
    for (int key = GuiKey_NamedKey_BEGIN; key <= GuiKey_Oem102; ++key)
        if (name == m_ui.GetKeyName(static_cast<GuiKey>(key))) return static_cast<GuiKey>(key);
    return GuiKey_None;
}

// Pointer, keys, button: what the toolkit reads within one frame.
void BaseUiAutomation::Push(const UiInput& input)
{
    if (input.hasPosition) m_ui.AddMouseMove({ std::floor(input.x), std::floor(input.y) });
    if (input.wheel != 0.f) m_ui.AddMouseWheel(0.f, input.wheel);
    for (const auto& [name, down] : input.keys)
        if (const GuiKey key = FindKey(name); key != GuiKey_None) m_ui.AddKey(key, down);
    if (input.button >= 0 && input.button < 3) m_ui.AddMouseButton(input.button, input.down);
    for (size_t offset = 0; offset < input.text.size();) m_ui.AddText(UiKit::DecodeUtf8(input.text, offset));
}

void BaseUiAutomation::BeforeFrame()
{
    for (const UiInput& input : std::exchange(m_input, {})) Push(input);
    if (!std::exchange(m_returning, false)) return;
    m_ui.AddFocusLost();        // lets go of every key and button
    if (m_userInside) m_ui.AddMouseMove(m_userMouse);
    else m_ui.AddMouseLeave();
}

bool BaseUiAutomation::TakeInput()
{
    if (m_inputTaken) return true;
    if (m_returning || m_ui.IsAnyMouseDown() || Clock::now() - m_userActive < UserPause) return false;
    m_inputTaken = true;
    return true;
}

void BaseUiAutomation::ReturnInput()
{
    if (std::exchange(m_inputTaken, false)) m_returning = true;
}

void BaseUiAutomation::Send(UiInput input)
{
    if (m_inputTaken) m_input.push_back(std::move(input));
}

void BaseUiAutomation::ScrollTo(const UiItem& item)
{
    m_ui.ScrollTo(item.owner, { item.rect.left, item.rect.top, item.rect.right, item.rect.bottom });
}

// ---- What was drawn --------------------------------------------------------
void BaseUiAutomation::FrameEnded()
{
    if (m_snapshot.serial != m_ui.RecordSerial()) BuildSnapshot();
}

void BaseUiAutomation::FindWindows(const std::function<void*(UiKit::Id surface)>& find)
{
    for (UiWindow& window : m_snapshot.windows)
    {
        if (!window.viewportId || window.nativeWindow != m_nativeWindow) continue;
        const auto host = std::find_if(m_snapshot.windows.begin(), m_snapshot.windows.end(),
            [&](const UiWindow& candidate) { return candidate.id == window.viewportId; });
        if (void* native = find(window.viewportId); native && host != m_snapshot.windows.end())
        {
            window.nativeWindow = native;
            window.viewport = host->rect;
        }
    }
}

void BaseUiAutomation::BuildSnapshot()
{
    UiSnapshot snapshot;
    snapshot.serial = m_ui.RecordSerial();
    const GuiVec2 size = m_ui.GetMainViewport()->Size;
    std::unordered_map<UiKit::Id, int> indices;
    for (const UiKit::WindowInfo& info : m_ui.Windows())
    {
        UiWindow window;
        window.name = info.name;
        window.kind = ToKind(info.kind);
        window.id = info.id;
        window.rect = ToRect(info.rect);
        window.viewport = { 0.f, 0.f, size.x, size.y };
        window.nativeWindow = m_nativeWindow;
        window.viewportId = info.surface;
        window.dock = info.dock;
        window.host = info.host;
        window.front = info.front;
        window.focused = info.focused;
        const int index = static_cast<int>(snapshot.windows.size());
        indices[info.id] = index;
        if (window.kind == UiWindowKind::Popup || window.kind == UiWindowKind::Menu) snapshot.popups.push_back(index);
        snapshot.windows.push_back(std::move(window));
    }
    std::string lineText;       // the text drawn just before, a label on the left
    for (const UiKit::RecordedWidget& widget : m_ui.Recorded())
    {
        const auto window = indices.find(widget.window);
        if (window == indices.end()) continue;
        UiItem item;
        item.kind = ToKind(widget.kind);
        item.window = window->second;
        item.id = widget.id;
        item.owner = widget.owner;
        item.path = widget.path;
        item.label = widget.label;
        item.tooltip = widget.tooltip;
        item.value = widget.value;
        item.rect = ToRect(widget.rect);
        item.clip = ToRect(widget.clip);
        item.enabled = widget.enabled;
        item.checked = widget.checked;
        item.open = widget.open;
        if (item.kind == UiItemKind::Text) lineText = item.label;
        // The inspector draws the label on the left and pushes it as the ID above an unlabelled field.
        else if (!HasVisibleText(item.label) && !lineText.empty())
            for (size_t level = 1; level < item.path.size(); ++level)
                if (UiKit::Context::Hash(lineText, item.path[level - 1]) == item.path[level])
                {
                    item.label = lineText + item.label;
                    if (!snapshot.items.empty() && snapshot.items.back().kind == UiItemKind::Text &&
                        snapshot.items.back().label == lineText) snapshot.items.pop_back();
                    break;
                }
        snapshot.items.push_back(std::move(item));
    }
    m_snapshot = std::move(snapshot);
}

// ---- Layout ----------------------------------------------------------------
bool BaseUiAutomation::Dock(const std::string& window, const std::string& target, UiDockSide side, float ratio, std::string& error)
{
    if (window == target) { error = "A panel cannot be docked to itself."; return false; }
    return m_ui.Dock(window, target, static_cast<UiKit::DockSide>(side), ratio, error);
}

void BaseUiAutomation::PlaceWindow(const std::string& window, float x, float y, float width, float height)
{
    m_ui.PlaceWindow(window, { x, y }, { width, height });
}

void BaseUiAutomation::ResetLayout()
{
    m_ui.ResetLayout();
    PanelHost::ResetToolbarLayout();
}

bool BaseUiAutomation::SaveLayout(const std::string& file, std::string& error)
{
    std::ofstream output(std::filesystem::u8path(file), std::ios::binary | std::ios::trunc);
    output << m_ui.SaveLayout();
    output.flush();
    if (!output) { error = "Could not write " + file + "."; return false; }
    return true;
}

bool BaseUiAutomation::LoadLayout(const std::string& file, std::string& error)
{
    std::ifstream input(std::filesystem::u8path(file), std::ios::binary);
    const std::string text{ std::istreambuf_iterator<char>(input), {} };
    if (!input && text.empty()) { error = "Could not read " + file + "."; return false; }
    if (text.find("[Dock][") == std::string::npos)
    {
        error = file + " is not a layout: 'engine layout save' writes one.";
        return false;
    }
    m_ui.LoadLayout(text);
    return true;
}
}
