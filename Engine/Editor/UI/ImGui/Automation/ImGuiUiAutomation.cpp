#include "pch.h"
#include "Editor/UI/ImGui/Automation/ImGuiUiAutomation.h"

#include "Editor/UI/ImGui/Layout/ImGuiDockspace.h"
#include "Editor/UI/ImGui/Panels/ImGuiPanelHost.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <utility>

namespace Engine::Editor
{
namespace
{
// After the user's last click or key, before a command takes the input.
constexpr auto UserPause = std::chrono::milliseconds(500);

UiRect ToRect(const ImRect& rect) { return { rect.Min.x, rect.Min.y, rect.Max.x, rect.Max.y }; }

std::string Trimmed(const std::string& text)
{
    const size_t first = text.find_first_not_of(" \r\n\t");
    if (first == std::string::npos) return {};
    return text.substr(first, text.find_last_not_of(" \r\n\t") - first + 1);
}

bool HasVisibleText(const std::string& label) { return ImGui::FindRenderedTextEnd(label.c_str()) != label.c_str(); }

ImGuiKey FindKey(const std::string& name)
{
    for (int value = ImGuiKey_NamedKey_BEGIN; value < ImGuiKey_NamedKey_END; ++value)
        if (const char* candidate = ImGui::GetKeyName(static_cast<ImGuiKey>(value)); candidate && name == candidate)
            return static_cast<ImGuiKey>(value);
    return ImGuiKey_None;
}

// The window a person would name: out of child regions, but not out of a menu
// or, for a docked panel (which ImGui makes a child too), into its dock host.
ImGuiWindow* OwnerWindow(ImGuiWindow* window)
{
    constexpr ImGuiWindowFlags own = ImGuiWindowFlags_Popup | ImGuiWindowFlags_ChildMenu | ImGuiWindowFlags_Tooltip;
    while (window && (window->Flags & ImGuiWindowFlags_ChildWindow) && !(window->Flags & own) &&
        !window->DockIsActive && window->ParentWindow)
        window = window->ParentWindow;
    return window;
}

UiWindowKind KindOf(const ImGuiWindow& window)
{
    if (window.Flags & ImGuiWindowFlags_Tooltip) return UiWindowKind::Tooltip;
    if (window.Flags & ImGuiWindowFlags_ChildMenu) return UiWindowKind::Menu;
    if (window.Flags & ImGuiWindowFlags_Popup) return UiWindowKind::Popup;
    if (std::strcmp(window.Name, "##MainMenuBar") == 0) return UiWindowKind::MenuBar;
    if ((window.Flags & ImGuiWindowFlags_DockNodeHost) || window.DockNodeAsHost) return UiWindowKind::DockHost;
    return UiWindowKind::Window;
}

ImGuiDockNode* FindMainDockspace()
{
    ImGuiContext& context = *ImGui::GetCurrentContext();
    for (int index = 0; index < context.DockContext.Nodes.Data.Size; ++index)
    {
        auto* node = static_cast<ImGuiDockNode*>(context.DockContext.Nodes.Data[index].val_p);
        if (!node || !node->IsRootNode() || !node->IsDockSpace()) continue;
        if (node->HostWindow && node->HostWindow->Viewport == ImGui::GetMainViewport()) return node;
    }
    return nullptr;
}

ImGuiInputEvent NewEvent(ImGuiContext& context, ImGuiInputEventType type, ImGuiInputSource source)
{
    ImGuiInputEvent event;
    event.Type = type;
    event.Source = source;
    event.EventId = context.InputEventsNextEventId++;
    event.AddedByTestEngine = true;
    return event;
}
}

ImGuiUiAutomation::ImGuiUiAutomation() : m_context(*ImGui::GetCurrentContext())
{
    ImGuiTestHooks::SetListener(this);
    const auto add = [this](ImGuiContextHookType type, ImGuiContextHookCallback callback)
    {
        ImGuiContextHook hook{};
        hook.Type = type;
        hook.Callback = callback;
        hook.UserData = this;
        m_hooks.push_back(ImGui::AddContextHook(&m_context, &hook));
    };
    add(ImGuiContextHookType_NewFramePre, [](ImGuiContext*, ImGuiContextHook* hook)
        { static_cast<ImGuiUiAutomation*>(hook->UserData)->BeforeFrame(); });
    add(ImGuiContextHookType_NewFramePost, [](ImGuiContext*, ImGuiContextHook* hook)
        { static_cast<ImGuiUiAutomation*>(hook->UserData)->FrameStarted(); });
    add(ImGuiContextHookType_EndFramePre, [](ImGuiContext*, ImGuiContextHook* hook)
        { static_cast<ImGuiUiAutomation*>(hook->UserData)->FrameEnding(); });
}

ImGuiUiAutomation::~ImGuiUiAutomation()
{
    m_context.TestEngineHookItems = false;
    for (const ImGuiID hook : m_hooks) ImGui::RemoveContextHook(&m_context, hook);
    ImGuiTestHooks::SetListener(nullptr);
}

uint32_t ImGuiUiAutomation::HashLabel(const std::string& label, uint32_t parent) const
{
    return ImHashStr(label.c_str(), 0, parent);
}

// ---- Frames ----------------------------------------------------------------
void ImGuiUiAutomation::BeforeFrame()
{
    if (!m_layoutToLoad.empty())
    {
        const std::string layout = std::exchange(m_layoutToLoad, {});
        ImGui::LoadIniSettingsFromMemory(layout.c_str(), layout.size());
        ImGui::MarkIniSettingsDirty();
    }
    FilterInput();
}

void ImGuiUiAutomation::FrameStarted()
{
    const auto actions = std::exchange(m_actions, {});
    for (const auto& action : actions) action();
    // Somebody else's text log (ImGui's "copy to clipboard"): the next frame then.
    if (!m_record || m_context.LogEnabled) return;
    m_record = false;
    m_recording = true;
    m_items.clear();
    m_textItem = -1;
    m_textWindow = nullptr;
    m_textStart = 0;
    ImGui::LogToBuffer(0);      // 0: leave closed tree nodes closed
    m_context.TestEngineHookItems = true;
}

void ImGuiUiAutomation::FrameEnding()
{
    if (!std::exchange(m_recording, false)) return;
    Attribute(TakeText());
    m_context.TestEngineHookItems = false;
    ImGui::LogFinish();
    BuildSnapshot();
}

// ---- Recording -------------------------------------------------------------
std::string ImGuiUiAutomation::TakeText()
{
    const ImGuiTextBuffer& log = m_context.LogBuffer;
    const int size = log.size();
    std::string text;
    if (size > m_textStart) text.assign(log.begin() + m_textStart, log.begin() + size);
    m_textStart = size;
    return text;
}

void ImGuiUiAutomation::AddText(const std::string& text)
{
    if (!m_textWindow) return;
    for (size_t begin = 0; begin < text.size();)
    {
        const size_t end = std::min(text.find('\n', begin), text.size());
        const std::string line = Trimmed(text.substr(begin, end - begin));
        begin = end + 1;
        // A window's own title, which it draws before anything else.
        const char* name = m_textWindow->Name;
        if (line.empty() || line == std::string(name, ImGui::FindRenderedTextEnd(name))) continue;
        Recorded entry;
        entry.window = m_textWindow;
        entry.item.kind = UiItemKind::Text;
        entry.item.label = line;
        m_items.push_back(std::move(entry));
    }
}

// Text since the last item belongs to that item when ImGui does not describe
// it (a combo); more lines, and text after a described item, stand alone.
void ImGuiUiAutomation::Attribute(std::string text)
{
    if (m_textItem < 0) { AddText(text); return; }
    const size_t first = text.find_first_not_of(" \r\n\t");
    if (first != std::string::npos)
    {
        const size_t end = std::min(text.find('\n', first), text.size());
        m_items[static_cast<size_t>(m_textItem)].text += Trimmed(text.substr(first, end - first));
        m_textItem = -1;
        AddText(text.substr(end));
    }
    m_textItem = -1;
}

void ImGuiUiAutomation::ItemAdded(ImGuiID id, const ImRect& rect, const ImGuiLastItemData* data)
{
    ImGuiWindow* window = m_context.CurrentWindow;
    Attribute(TakeText());
    m_textWindow = window;
    // A window, its title bar, and a child region its parent has just closed.
    if (!data || id == window->ID || id == window->MoveId || m_context.WithinEndChildID != 0) return;
    Recorded entry;
    entry.window = window;
    entry.item.id = id;
    entry.item.owner = window->ID;
    entry.item.path.assign(window->IDStack.begin(), window->IDStack.end());
    entry.item.rect = ToRect(rect);
    entry.item.clip = ToRect(window->ClipRect);
    entry.item.enabled = (data->ItemFlags & ImGuiItemFlags_Disabled) == 0;
    m_textItem = static_cast<int>(m_items.size());
    m_items.push_back(std::move(entry));
}

ImGuiUiAutomation::Recorded* ImGuiUiAutomation::FindRecorded(ImGuiID id)
{
    if (id)
        for (size_t count = 0; count < std::min<size_t>(m_items.size(), 64); ++count)
            if (Recorded& entry = m_items[m_items.size() - 1 - count]; entry.item.id == id) return &entry;
    return nullptr;
}

void ImGuiUiAutomation::ItemDescribed(ImGuiID id, const char* label, ImGuiItemStatusFlags flags)
{
    const Recorded* known = FindRecorded(id);
    if (!known) return;
    const size_t index = static_cast<size_t>(known - m_items.data());
    std::string text = TakeText();
    // Text of another item that came in between, such as a step button, or after
    // an item that only gets a name here (ImGuiTestHooks::NameItem).
    if (m_textItem >= 0 ? static_cast<size_t>(m_textItem) != index : known->described && !flags)
    {
        Attribute(std::move(text));
        text.clear();
    }
    m_textItem = -1;
    Recorded& entry = m_items[index];
    entry.text += Trimmed(text);
    entry.described = true;
    UiItem& item = entry.item;
    if (label && (item.label.empty() || HasVisibleText(label))) item.label = label;
    if (flags & ImGuiItemStatusFlags_Inputable) item.kind = UiItemKind::Field;
    if (flags & ImGuiItemStatusFlags_Openable)
    {
        item.kind = UiItemKind::Tree;
        item.open = (flags & ImGuiItemStatusFlags_Opened) != 0;
    }
    if (flags & ImGuiItemStatusFlags_Checkable)
    {
        item.kind = UiItemKind::Checkbox;
        item.checked = (flags & ImGuiItemStatusFlags_Checked) != 0;
    }
}

void ImGuiUiAutomation::ItemTooltip(ImGuiID id, const char* text)
{
    if (Recorded* entry = FindRecorded(id); entry && text) entry->item.tooltip = text;
}

void ImGuiUiAutomation::RegionNamed(const char* label, const ImRect& rect)
{
    Attribute(TakeText());
    ImGuiWindow* window = m_context.CurrentWindow;
    Recorded entry;
    entry.window = window;
    entry.described = true;
    entry.item.kind = UiItemKind::Button;
    entry.item.owner = window->ID;
    entry.item.path.assign(window->IDStack.begin(), window->IDStack.end());
    entry.item.label = label;
    entry.item.rect = ToRect(rect);
    entry.item.clip = ToRect(window->ClipRect);
    m_items.push_back(std::move(entry));
}

void ImGuiUiAutomation::BuildSnapshot()
{
    UiSnapshot snapshot;
    snapshot.serial = m_snapshot.serial + 1;
    std::vector<const ImGuiWindow*> windows;
    const ImGuiWindow* focused = OwnerWindow(m_context.NavWindow);
    for (ImGuiWindow* window : m_context.Windows)
    {
        if (!window->Active || window->IsFallbackWindow || OwnerWindow(window) != window) continue;
        UiWindow entry;
        entry.name = window->Name;
        entry.kind = KindOf(*window);
        entry.id = window->ID;
        entry.rect = ToRect(window->Rect());
        if (const ImGuiViewportP* viewport = window->Viewport)
        {
            entry.viewport = ToRect(viewport->GetMainRect());
            entry.viewportId = viewport->ID;
            entry.nativeWindow = viewport->PlatformHandleRaw ? viewport->PlatformHandleRaw : viewport->PlatformHandle;
        }
        entry.dock = window->DockNode ? window->DockNode->ID : 0;
        entry.front = !window->Hidden;
        entry.focused = window == focused;
        entry.collapsed = window->Collapsed;
        windows.push_back(window);
        snapshot.windows.push_back(std::move(entry));
    }
    const auto indexOf = [&](ImGuiWindow* window)
    {
        const auto found = std::find(windows.begin(), windows.end(), OwnerWindow(window));
        return found == windows.end() ? -1 : static_cast<int>(found - windows.begin());
    };
    for (const ImGuiPopupData& popup : m_context.OpenPopupStack)
        if (popup.Window && popup.Window->Active)
            if (const int index = indexOf(popup.Window); index >= 0) snapshot.popups.push_back(index);

    std::string lineText;       // the text drawn just before, a label on the left
    for (Recorded& entry : m_items)
    {
        UiItem& item = entry.item;
        item.window = indexOf(entry.window);
        if (item.window < 0) continue;
        if (item.kind == UiItemKind::Text)
        {
            lineText = item.label;
            snapshot.items.push_back(std::move(item));
            continue;
        }
        const size_t open = entry.text.find('{'), close = entry.text.rfind('}');
        const bool hasValue = open != std::string::npos && close != std::string::npos && close > open;
        if (hasValue) item.value = Trimmed(entry.text.substr(open + 1, close - open - 1));
        if (!entry.described)
        {
            const std::string shown = Trimmed(hasValue ? entry.text.substr(close + 1) : entry.text);
            if (hasValue) item.kind = UiItemKind::Combo;
            if (!shown.empty()) item.label = shown;
        }
        else if (item.kind == UiItemKind::Other)
        {
            if (entry.text.find("(x)") == 0 || entry.text.find("( )") == 0)
            {
                item.kind = UiItemKind::Radio;
                item.checked = entry.text[1] == 'x';
            }
            else if (entry.text.find('[') == 0) item.kind = UiItemKind::Button;
        }
        const UiWindowKind windowKind = snapshot.windows[static_cast<size_t>(item.window)].kind;
        if (windowKind == UiWindowKind::Menu || windowKind == UiWindowKind::MenuBar || windowKind == UiWindowKind::Popup)
        {
            // A context menu is a popup; its submenus end in an arrow.
            if (item.kind == UiItemKind::Tree && (windowKind != UiWindowKind::Popup ||
                (!entry.text.empty() && entry.text.back() == '>'))) item.kind = UiItemKind::Menu;
            if (item.kind == UiItemKind::Checkbox && entry.text.find('[') != 0) item.kind = UiItemKind::MenuItem;
        }
        // The inspector draws the label on the left and pushes it as the ID above an unlabelled field.
        if (!HasVisibleText(item.label) && !lineText.empty())
            for (size_t level = 1; level < item.path.size(); ++level)
                if (ImHashStr(lineText.c_str(), 0, item.path[level - 1]) == item.path[level])
                {
                    item.label = lineText + item.label;
                    if (!snapshot.items.empty() && snapshot.items.back().kind == UiItemKind::Text &&
                        snapshot.items.back().label == lineText) snapshot.items.pop_back();
                    break;
                }
        snapshot.items.push_back(std::move(item));
    }
    m_items.clear();
    m_snapshot = std::move(snapshot);
}

// ---- Input -----------------------------------------------------------------
// Runs every frame, after the backend queued the user's events and before ImGui
// reads them. Notes what the user does; while a command has the input, drops it.
void ImGuiUiAutomation::FilterInput()
{
    ImVector<ImGuiInputEvent>& queue = m_context.InputEventsQueue;
    for (const ImGuiInputEvent& event : queue)
    {
        if (event.AddedByTestEngine) continue;
        switch (event.Type)
        {
        case ImGuiInputEventType_MousePos: m_userX = event.MousePos.PosX; m_userY = event.MousePos.PosY; break;
        case ImGuiInputEventType_MouseViewport: m_userViewport = event.MouseViewport.HoveredViewportID; break;
        case ImGuiInputEventType_MouseButton:
        case ImGuiInputEventType_MouseWheel:
        case ImGuiInputEventType_Key:
        case ImGuiInputEventType_Text: m_userActive = Clock::now(); break;
        case ImGuiInputEventType_Focus: if (m_inputTaken) m_userFocus = event.AppFocused.Focused; break;
        default: break;
        }
    }
    if (!m_inputTaken && !m_returning) return;
    for (int index = queue.Size - 1; index >= 0; --index)
        if (!queue[index].AddedByTestEngine) queue.erase(queue.Data + index);

    for (const UiInput& input : std::exchange(m_input, {})) Push(input);
    if (!std::exchange(m_returning, false)) return;

    // Let go of what is held, then the user's pointer and focus again.
    for (int button = 0; button < ImGuiMouseButton_COUNT; ++button)
        if (m_context.IO.MouseDown[button])
        {
            UiInput release;
            release.button = button;
            Push(release);
        }
    UiInput back;
    for (int value = ImGuiKey_NamedKey_BEGIN; value < ImGuiKey_NamedKey_END; ++value)
    {
        const auto key = static_cast<ImGuiKey>(value);
        if (!ImGui::IsAliasKey(key) && ImGui::GetKeyData(&m_context, key)->Down) back.keys.push_back({ ImGui::GetKeyName(key), false });
    }
    if (m_context.IO.KeyCtrl) back.keys.push_back({ "Ctrl", false });
    if (m_context.IO.KeyShift) back.keys.push_back({ "Shift", false });
    if (m_context.IO.KeyAlt) back.keys.push_back({ "Alt", false });
    back.hasPosition = true;
    back.x = m_userX;
    back.y = m_userY;
    back.viewportId = m_userViewport;
    Push(back);
    if (m_userFocus)
    {
        ImGuiInputEvent event = NewEvent(m_context, ImGuiInputEventType_Focus, ImGuiInputSource_None);
        event.AppFocused.Focused = *m_userFocus;
        queue.push_back(event);
        m_userFocus.reset();
    }
}

// In the order ImGui accepts within one frame: pointer, keys, button.
void ImGuiUiAutomation::Push(const UiInput& input)
{
    ImVector<ImGuiInputEvent>& queue = m_context.InputEventsQueue;
    if (input.hasPosition)
    {
        ImGuiInputEvent viewport = NewEvent(m_context, ImGuiInputEventType_MouseViewport, ImGuiInputSource_Mouse);
        viewport.MouseViewport.HoveredViewportID = input.viewportId;
        queue.push_back(viewport);
        ImGuiInputEvent position = NewEvent(m_context, ImGuiInputEventType_MousePos, ImGuiInputSource_Mouse);
        position.MousePos.PosX = input.x > -FLT_MAX ? std::floor(input.x) : input.x;
        position.MousePos.PosY = input.y > -FLT_MAX ? std::floor(input.y) : input.y;
        position.MousePos.MouseSource = ImGuiMouseSource_Mouse;
        queue.push_back(position);
    }
    if (input.wheel != 0.f)
    {
        ImGuiInputEvent wheel = NewEvent(m_context, ImGuiInputEventType_MouseWheel, ImGuiInputSource_Mouse);
        wheel.MouseWheel.WheelX = 0.f;
        wheel.MouseWheel.WheelY = input.wheel;
        wheel.MouseWheel.MouseSource = ImGuiMouseSource_Mouse;
        queue.push_back(wheel);
    }
    for (const auto& [name, down] : input.keys)
    {
        // A modifier is two keys to ImGui: the physical one and the "any side" one.
        std::vector<ImGuiKey> keys;
        if (name == "Ctrl") keys = { ImGuiKey_LeftCtrl, ImGuiMod_Ctrl };
        else if (name == "Shift") keys = { ImGuiKey_LeftShift, ImGuiMod_Shift };
        else if (name == "Alt") keys = { ImGuiKey_LeftAlt, ImGuiMod_Alt };
        else if (const ImGuiKey key = FindKey(name); key != ImGuiKey_None) keys = { key };
        for (const ImGuiKey key : keys)
        {
            ImGuiInputEvent event = NewEvent(m_context, ImGuiInputEventType_Key, ImGuiInputSource_Keyboard);
            event.Key.Key = key;
            event.Key.Down = down;
            event.Key.AnalogValue = down ? 1.f : 0.f;
            queue.push_back(event);
        }
    }
    if (input.button >= 0)
    {
        ImGuiInputEvent button = NewEvent(m_context, ImGuiInputEventType_MouseButton, ImGuiInputSource_Mouse);
        button.MouseButton.Button = input.button;
        button.MouseButton.Down = input.down;
        button.MouseButton.MouseSource = ImGuiMouseSource_Mouse;
        queue.push_back(button);
    }
    for (const char* text = input.text.c_str(); *text;)
    {
        unsigned int character = 0;
        text += std::max(1, ImTextCharFromUtf8(&character, text, nullptr));
        if (!character) continue;
        ImGuiInputEvent event = NewEvent(m_context, ImGuiInputEventType_Text, ImGuiInputSource_Keyboard);
        event.Text.Char = character;
        queue.push_back(event);
    }
}

bool ImGuiUiAutomation::TakeInput()
{
    if (m_inputTaken) return true;
    if (m_returning || ImGui::IsAnyMouseDown() || Clock::now() - m_userActive < UserPause) return false;
    m_inputTaken = true;
    return true;
}

void ImGuiUiAutomation::ReturnInput()
{
    if (!std::exchange(m_inputTaken, false)) return;
    m_returning = true;
}

void ImGuiUiAutomation::Send(UiInput input)
{
    if (m_inputTaken) m_input.push_back(std::move(input));
}

bool ImGuiUiAutomation::IsKey(const std::string& name) const { return FindKey(name) != ImGuiKey_None; }

// ---- Windows and items -----------------------------------------------------
void ImGuiUiAutomation::FocusWindow(const std::string& name)
{
    m_actions.push_back([name] { ImGui::SetWindowFocus(name.c_str()); });
}

void ImGuiUiAutomation::ClosePopups()
{
    m_actions.push_back([]
    {
        if (!ImGui::GetCurrentContext()->OpenPopupStack.empty()) ImGui::ClosePopupToLevel(0, true);
    });
}

void ImGuiUiAutomation::ScrollTo(const UiItem& item)
{
    m_actions.push_back([owner = item.owner, rect = item.rect]
    {
        if (ImGuiWindow* window = ImGui::FindWindowByID(owner))
            ImGui::ScrollToRect(window, ImRect(rect.left, rect.top, rect.right, rect.bottom),
                ImGuiScrollFlags_KeepVisibleEdgeX | ImGuiScrollFlags_KeepVisibleCenterY);
    });
}

bool ImGuiUiAutomation::ScrollBy(uint32_t owner, float lines)
{
    ImGuiWindow* window = ImGui::FindWindowByID(owner);
    if (!window || window->ScrollMax.y <= 0.f) return false;
    m_actions.push_back([owner, lines]
    {
        if (ImGuiWindow* target = ImGui::FindWindowByID(owner))
            ImGui::SetScrollY(target, std::clamp(target->Scroll.y + lines * ImGui::GetTextLineHeightWithSpacing(),
                0.f, target->ScrollMax.y));
    });
    return true;
}

// As Tab and Enter reach a field: without the mouse, also where it is clipped.
void ImGuiUiAutomation::StartTyping(const UiItem& item)
{
    ImGui::ActivateItemByID(item.id);
    m_context.NavNextActivateFlags = ImGuiActivateFlags_PreferInput;
}

uint32_t ImGuiUiAutomation::TypingInto() const
{
    return m_context.ActiveId && m_context.ActiveId == m_context.InputTextState.ID ? m_context.ActiveId : 0;
}

bool ImGuiUiAutomation::IsTypingNumber() const
{
    return m_context.ActiveId && m_context.ActiveId == m_context.TempInputId;
}

void ImGuiUiAutomation::StopTyping() { ImGui::ClearActiveID(); }

std::string ImGuiUiAutomation::WindowUnderPointer() const
{
    const ImGuiWindow* window = OwnerWindow(m_context.HoveredWindow);
    return window ? window->Name : "";
}

// ---- Layout ----------------------------------------------------------------
bool ImGuiUiAutomation::Dock(const std::string& window, const std::string& target, UiDockSide side, float ratio,
    std::string& error)
{
    const ImGuiWindow* moved = ImGui::FindWindowByName(window.c_str());
    const ImGuiWindow* beside = ImGui::FindWindowByName(target.c_str());
    if (!moved || !beside) { error = "That window has not been drawn yet."; return false; }
    if (moved == beside) { error = "A panel cannot be docked to itself."; return false; }
    if (!beside->DockNode) { error = target + " floats by itself. Dock it first, or name a docked panel."; return false; }
    if (moved->Flags & ImGuiWindowFlags_NoDocking) { error = window + " cannot be docked."; return false; }
    const ImGuiID node = beside->DockNode->ID;
    m_actions.push_back([window, node, side, ratio]
    {
        const ImGuiDockNode* found = ImGui::DockBuilderGetNode(node);
        if (!found) return;
        ImGuiID place = node;
        if (side != UiDockSide::Tab)
        {
            const ImGuiDir direction = side == UiDockSide::Left ? ImGuiDir_Left : side == UiDockSide::Right ? ImGuiDir_Right
                : side == UiDockSide::Top ? ImGuiDir_Up : ImGuiDir_Down;
            ImGui::DockBuilderSplitNode(node, direction, ratio, &place, nullptr);
        }
        ImGui::DockBuilderDockWindow(window.c_str(), place);
        if (ImGuiDockNode* placed = ImGui::DockBuilderGetNode(place))
            ImGui::DockBuilderFinish(ImGui::DockNodeGetRootNode(placed)->ID);
        ImGui::MarkIniSettingsDirty();
    });
    return true;
}

void ImGuiUiAutomation::Undock(const std::string& window)
{
    m_actions.push_back([window]
    {
        if (ImGuiWindow* found = ImGui::FindWindowByName(window.c_str()); found && found->DockNode)
            ImGui::DockContextQueueUndockWindow(ImGui::GetCurrentContext(), found);
        ImGui::MarkIniSettingsDirty();
    });
}

void ImGuiUiAutomation::PlaceWindow(const std::string& window, float x, float y, float width, float height)
{
    m_actions.push_back([window, x, y, width, height]
    {
        ImGui::SetWindowPos(window.c_str(), { x, y });
        if (width > 0.f && height > 0.f) ImGui::SetWindowSize(window.c_str(), { width, height });
    });
}

void ImGuiUiAutomation::ResetLayout()
{
    m_actions.push_back([]
    {
        // ImGuiDockspace::Draw builds the default when the dock space is empty.
        if (const ImGuiDockNode* root = FindMainDockspace())
        {
            ImGui::DockBuilderRemoveNodeDockedWindows(root->ID, true);
            ImGui::DockBuilderRemoveNodeChildNodes(root->ID);
        }
        ImGuiPanelHost::ResetToolbarLayout();
        ImGui::MarkIniSettingsDirty();
    });
}

bool ImGuiUiAutomation::SaveLayout(const std::string& file, std::string& error)
{
    size_t size = 0;
    const char* text = ImGui::SaveIniSettingsToMemory(&size);
    std::ofstream output(std::filesystem::u8path(file), std::ios::binary | std::ios::trunc);
    output.write(text, static_cast<std::streamsize>(size));
    output.flush();
    if (!output) { error = "Could not write " + file + "."; return false; }
    return true;
}

bool ImGuiUiAutomation::LoadLayout(const std::string& file, std::string& error)
{
    std::ifstream input(std::filesystem::u8path(file), std::ios::binary);
    std::string text{ std::istreambuf_iterator<char>(input), {} };
    if (!input && text.empty()) { error = "Could not read " + file + "."; return false; }
    if (text.find("[Docking][Data]") == std::string::npos)
    {
        error = file + " is not a layout: 'engine layout save' writes one, and imgui.ini is one.";
        return false;
    }
    m_layoutToLoad = std::move(text);
    return true;
}
}
