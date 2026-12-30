#include "Core/UI/Kit/Context.h"
#include "Core/UI/Kit/ListAdapter.h"

#include <algorithm>
#include <cfloat>
#include <cstring>

// Frames, input, windows and popups. Layout: ContextLayout.cpp; widgets: ContextWidgets.cpp, ContextFields.cpp and
// ContextTables.cpp; docking and the layout file: ContextDocking.cpp.
namespace Engine::UiKit
{
namespace
{
constexpr float ResizeBorder = 5.f;
constexpr double DoubleClickSeconds = .3;
constexpr float DragThreshold = 5.f;
// A clip for what may lie on any surface; each surface cuts to its own size.
constexpr Rect Everywhere{ -100000.f, -100000.f, 100000.f, 100000.f };

float Squared(Vec2 value) { return value.x * value.x + value.y * value.y; }
}

Context::Context(FontAtlas& fonts) : m_fonts(fonts), m_keys(GuiKey_NamedKey_END)
{
    m_themes = BuiltInThemes();
    for (const Theme& theme : m_themes) m_themeNames.push_back(theme.name);
    m_foregroundAdapter = std::make_unique<ListAdapter>(*this, m_foreground);
    SetTheme(BuiltInThemes().front());
    ClearOutside();
}

Context::~Context() = default;

// ---- Input ----
void Context::AddMouseMove(Vec2 position) { m_events.push_back({ Event::Kind::Move, 0, false, position }); }
void Context::AddMouseLeave() { m_events.push_back({ Event::Kind::Leave, 0, false, {} }); }
void Context::AddMouseButton(int button, bool down)
{ if (button >= 0 && button < 3) m_events.push_back({ Event::Kind::Button, button, down, {} }); }
void Context::AddMouseWheel(float horizontal, float vertical)
{ m_events.push_back({ Event::Kind::Wheel, 0, false, { horizontal, vertical } }); }
void Context::AddKey(GuiKey key, bool down)
{ if (key > 0 && key < GuiKey_NamedKey_END) m_events.push_back({ Event::Kind::Key, key, down, {} }); }
void Context::AddText(uint32_t codepoint)
{ if (codepoint >= 32 && codepoint != 127) m_events.push_back({ Event::Kind::Text, static_cast<int>(codepoint), true, {} }); }
void Context::AddFocusLost() { m_events.push_back({ Event::Kind::FocusLost, 0, false, {} }); }

// A press and its release never fall into the same frame, however fast they came: the rest of the queue waits.
void Context::ReadEvents()
{
    m_typed.clear();
    m_wheel = {};
    for (int button = 0; button < 3; ++button) m_mouseClicked[button] = m_mouseReleased[button] = m_mouseDouble[button] = false;
    for (KeyState& key : m_keys) key.pressed = key.repeated = false;
    bool buttonChanged = false;
    bool changedButtons[3] = {};
    std::vector<int> changedKeys;
    size_t read = 0;
    for (; read < m_events.size(); ++read)
    {
        const Event& event = m_events[read];
        if (event.kind == Event::Kind::Move)
        {
            if (buttonChanged) break;
            m_mouse = event.value;
        }
        else if (event.kind == Event::Kind::Leave)
        {
            if (buttonChanged) break;
            if (!IsAnyMouseDown()) m_mouse = { -10000.f, -10000.f };
        }
        else if (event.kind == Event::Kind::Button)
        {
            const int button = event.code;
            if (changedButtons[button]) break;
            if (m_mouseDown[button] == event.down) continue;
            changedButtons[button] = buttonChanged = true;
            m_mouseDown[button] = event.down;
            if (event.down)
            {
                m_mouseClicked[button] = true;
                const bool close = Squared(m_mouse - ToVec(m_io.MouseClickedPos[button])) < 36.f;
                m_mouseDouble[button] = close && m_time - m_clickTime[button] < DoubleClickSeconds;
                m_clickTime[button] = m_mouseDouble[button] ? -10. : m_time;
                m_io.MouseClickedPos[button] = ToGui(m_mouse);
                m_io.MouseDragMaxDistanceSqr[button] = 0.f;
                m_mouseHeld[button] = 0.f;
            }
            else m_mouseReleased[button] = true;
        }
        else if (event.kind == Event::Kind::Wheel) m_wheel = m_wheel + event.value;
        else if (event.kind == Event::Kind::Key)
        {
            KeyState& key = m_keys[static_cast<size_t>(event.code)];
            if (std::find(changedKeys.begin(), changedKeys.end(), event.code) != changedKeys.end()) break;
            if (event.down && key.down) { key.repeated = true; continue; }
            if (key.down == event.down) continue;
            changedKeys.push_back(event.code);
            key.down = event.down;
            key.pressed = event.down;
            key.held = 0.f;
        }
        else if (event.kind == Event::Kind::Text) m_typed.push_back(static_cast<uint32_t>(event.code));
        else if (event.kind == Event::Kind::FocusLost)
        {
            for (KeyState& key : m_keys) key = {};
            for (int button = 0; button < 3; ++button)
            {
                if (m_mouseDown[button]) m_mouseReleased[button] = true;
                m_mouseDown[button] = false;
            }
        }
    }
    m_events.erase(m_events.begin(), m_events.begin() + static_cast<ptrdiff_t>(read));
}

bool Context::IsKeyDown(GuiKey key) { return key > 0 && key < GuiKey_NamedKey_END && m_keys[static_cast<size_t>(key)].down; }

bool Context::IsKeyPressed(GuiKey key, bool repeat)
{
    if (key <= 0 || key >= GuiKey_NamedKey_END) return false;
    const KeyState& state = m_keys[static_cast<size_t>(key)];
    return state.pressed || (repeat && state.repeated);
}

bool Context::IsMouseClicked(GuiMouseButton button, bool repeat)
{
    if (m_mouseClicked[button]) return true;
    if (!repeat || !m_mouseDown[button] || m_mouseHeld[button] < .3f) return false;
    const float before = m_mouseHeld[button] - m_delta;
    return std::floor(m_mouseHeld[button] / .06f) > std::floor(before / .06f);
}

bool Context::IsMouseDragging(GuiMouseButton button, float threshold)
{
    const float limit = threshold < 0.f ? DragThreshold * m_scale : threshold;
    return m_mouseDown[button] && m_io.MouseDragMaxDistanceSqr[button] >= limit * limit;
}

bool Context::IsMouseHoveringRect(const GuiVec2& minimum, const GuiVec2& maximum, bool clip)
{
    Rect rect{ minimum.x, minimum.y, maximum.x, maximum.y };
    if (clip && !IsOutside()) rect = rect.Intersected(Draw().Clip());
    return rect.Contains(m_mouse);
}

const char* Context::GetKeyName(GuiKey key)
{
    static const char* const names[] = { "Tab", "LeftArrow", "RightArrow", "UpArrow", "DownArrow", "PageUp", "PageDown", "Home",
        "End", "Insert", "Delete", "Backspace", "Space", "Enter", "Escape", "LeftCtrl", "LeftShift", "LeftAlt", "LeftSuper",
        "RightCtrl", "RightShift", "RightAlt", "RightSuper", "Menu", "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "A", "B",
        "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M", "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z",
        "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12", "F13", "F14", "F15", "F16", "F17", "F18",
        "F19", "F20", "F21", "F22", "F23", "F24", "Apostrophe", "Comma", "Minus", "Period", "Slash", "Semicolon", "Equal",
        "LeftBracket", "Backslash", "RightBracket", "GraveAccent", "CapsLock", "ScrollLock", "NumLock", "PrintScreen", "Pause",
        "Keypad0", "Keypad1", "Keypad2", "Keypad3", "Keypad4", "Keypad5", "Keypad6", "Keypad7", "Keypad8", "Keypad9",
        "KeypadDecimal", "KeypadDivide", "KeypadMultiply", "KeypadSubtract", "KeypadAdd", "KeypadEnter", "KeypadEqual",
        "AppBack", "AppForward", "Oem102" };
    static_assert(sizeof(names) / sizeof(names[0]) == GuiKey_Oem102 - GuiKey_Tab + 1);
    return key >= GuiKey_Tab && key <= GuiKey_Oem102 ? names[key - GuiKey_Tab] : "None";
}

// ---- Frame ----
void Context::ClearOutside()
{
    if (!m_outside.ownList) m_outside.ownList = std::make_unique<DrawList>();
    m_outside.id = Hash("##Outside", 0);
    m_outside.draw = m_outside.ownList.get();
    m_outside.draw->Clear({});
    m_outside.hidden = true;
    m_outside.layout = {};
    m_outside.ids.assign(1, m_outside.id);
    m_current = &m_outside;
}

void Context::BeginFrame(const Frame& frame)
{
    ++m_frame;
    m_delta = std::clamp(frame.deltaTime, .0001f, .1f);
    m_time += std::max(frame.deltaTime, .0001f);        // the editor draws on demand: a gap counts in full for double clicks
    m_surface = frame.size;
    m_windowsLeave = frame.windowsLeave && !frame.screens.empty();
    m_screens = frame.screens;
    m_scales = frame.scales;
    // The main window moved: what is beside it stays where it is on the screen.
    if (frame.moved.x != 0.f || frame.moved.y != 0.f)
        for (auto& [id, window] : m_windows)
            if (window->apart && !window->dock && window->role != Window::Role::Child) window->position = window->position - frame.moved;
    m_mouseBefore = m_mouse;
    ReadEvents();
    for (int button = 0; button < 3; ++button)
    {
        if (!m_mouseDown[button] || m_mouseClicked[button]) continue;
        m_mouseHeld[button] += m_delta;
        float& distance = m_io.MouseDragMaxDistanceSqr[button];
        distance = std::max(distance, Squared(m_mouse - ToVec(m_io.MouseClickedPos[button])));
    }
    const bool known = m_mouse.x > -9000.f && m_mouseBefore.x > -9000.f;
    m_io.MousePos = ToGui(m_mouse);
    m_io.MouseDelta = known ? ToGui(m_mouse - m_mouseBefore) : GuiVec2{};
    m_io.MouseWheel = m_wheel.y;
    m_io.DeltaTime = m_delta;
    m_io.MouseDragThreshold = DragThreshold * m_scale;
    m_io.Framerate = m_io.Framerate <= 0.f ? 1.f / m_delta : Lerp(m_io.Framerate, 1.f / m_delta, .1f);
    m_io.KeyCtrl = IsKeyDown(GuiKey_LeftCtrl) || IsKeyDown(GuiKey_RightCtrl);
    m_io.KeyShift = IsKeyDown(GuiKey_LeftShift) || IsKeyDown(GuiKey_RightShift);
    m_io.KeyAlt = IsKeyDown(GuiKey_LeftAlt) || IsKeyDown(GuiKey_RightAlt);
    m_io.WantTextInput = WantsText();
    m_viewport = { {}, ToGui(m_surface), {}, ToGui(m_surface), frame.nativeWindow };

    m_scaleStack.clear();
    if (m_pendingTheme) { SetTheme(*m_pendingTheme, m_baseScale); m_pendingTheme.reset(); }
    m_fonts.BeginFrame();
    m_background.Clear({ 0.f, 0.f, m_surface.x, m_surface.y });
    m_foreground.Clear(Everywhere);
    m_background.Box({ 0.f, 0.f, m_surface.x, m_surface.y }, m_colors[GuiCol_DockingEmptyBg]);
    m_cursor = GuiMouseCursor_Arrow;
    m_wantFrame = m_animating = false;
    m_barTop = 0.f;
    m_tooltips = 0;
    m_next = {};
    m_alpha = 1.f;
    m_disabled = m_mixed = 0;
    m_disabledStack.clear();
    m_hasNextWidth = m_nextOverlap = false;
    m_nextOpen = -1;
    m_dockUsed = false;
    m_showAxes = true;

    // The item that was held is gone.
    if (m_activeId && !m_activeSeen && m_activatedFrame < m_frame - 1 && !m_moving) SetActive(0);
    if (m_edit.id && m_edit.seenFrame < m_frame - 1) { m_edit = {}; }
    m_activeSeen = false;
    m_hoveredBefore = m_hoveredId;
    m_hoveredId = 0;

    if (m_closeAllPopups) { ClosePopupsTo(0); m_closeAllPopups = false; }
    if (m_closeMenus)
    {
        size_t keep = m_popups.size();
        while (keep && !m_popups[keep - 1].modal) --keep;
        ClosePopupsTo(keep);
        m_closeMenus = false;
    }
    FindHoveredWindow();
    if (m_mouseClicked[0] || m_mouseClicked[1] || m_mouseClicked[2])
    {
        m_closedPopups.clear();
        size_t keep = 0;
        for (size_t index = 0; index < m_popups.size(); ++index)
            if (m_popups[index].modal || (m_hoveredWindow && m_popups[index].window &&
                    m_hoveredWindow->root == m_popups[index].window))
                keep = index + 1;
        for (size_t index = keep; index < m_popups.size(); ++index) m_closedPopups.push_back(m_popups[index].id);
        const bool closed = keep < m_popups.size();
        ClosePopupsTo(keep);
        if (closed) FindHoveredWindow();
        const bool inPopup = m_hoveredWindow && m_hoveredWindow->root->role != Window::Role::Window;
        if (!inPopup && !m_popups.empty() && m_popups.back().modal) {}
        else if (!inPopup) Focus(m_hoveredWindow);
    }
    if (IsKeyPressed(GuiKey_Escape, false) && !m_edit.id && !m_drag.active && !m_popups.empty() && !m_popups.back().modal)
        ClosePopupsTo(m_popups.size() - 1);
    UpdateMouseWheel();

    if (m_activeId || m_drag.active) m_wantFrame = m_wantFrame || m_drag.active;
    if (m_edit.id) m_edit.blink += m_delta;
    if (m_frame % 256 == 0)
    {
        for (auto entry = m_animations.begin(); entry != m_animations.end();)
            entry = entry->second.frame + 256 < m_frame ? m_animations.erase(entry) : std::next(entry);
    }
    m_recording = m_recordNext;
    if (m_recording) { m_recorded.clear(); m_recordNext = false; }
    m_lastBegunOrder.swap(m_begunOrder);
    m_begunOrder.clear();
    m_stack.clear();
    ClearOutside();
    m_popupStack.clear();
    m_groups.clear();
    m_tableStack.clear();
    m_tabStack.clear();
    m_last = {};
}

void Context::EndFrame()
{
    while (!m_stack.empty()) End();
    // What was open but not drawn any more.
    for (size_t index = 0; index < m_popups.size(); ++index)
        if (m_popups[index].begunFrame < m_frame && m_popups[index].openFrame < m_frame) { ClosePopupsTo(index); break; }
    UpdateDockDrag();
    if (m_drag.active)
    {
        if (!m_mouseDown[0]) m_drag = {};
        else if (IsKeyPressed(GuiKey_Escape, false)) { m_drag = {}; SetActive(0); }
    }
    if (m_moving && !m_mouseDown[0]) m_moving = nullptr;

    // Back to front: bars and docked windows with what belongs to them, floating windows, popups, tooltips.
    std::vector<Window*> drawn;
    const auto isOverlay = [](const Window& window)
    { return window.role == Window::Role::Window && window.owner && (window.flags & GuiWindowFlags_NoMove); };
    const auto add = [&](Window* window)
    {
        if (window->hidden) return;
        drawn.push_back(window);
    };
    const auto inMain = [](const Window& window) { return window.dock && !window.host; };
    for (Window* window : m_begunOrder)
        if (window->root == window && (window->role == Window::Role::Bar || (window->role == Window::Role::Window && (inMain(*window) ||
            (isOverlay(*window) && inMain(*window->owner->root)))))) add(window);
    for (int late = 0; late < 2; ++late)
        for (Window* window : m_order)
        {
            const bool notice = !window->owner && (window->flags & GuiWindowFlags_NoMove);
            if (window->lastFrame != m_frame || window->dock || isOverlay(*window) || notice != (late == 1)) continue;
            add(window);
            // A dock frame's panels, each with its overlays.
            for (Window* inside : m_begunOrder)
                if ((isOverlay(*inside) && inside->owner->root == window) || (inside->root == inside && inside->dock && inside->host == window))
                {
                    add(inside);
                    if (inside->dock)
                        for (Window* overlay : m_begunOrder)
                            if (isOverlay(*overlay) && overlay->owner->root == inside) add(overlay);
                }
        }
    for (const Popup& popup : m_popups)
        if (popup.window && popup.window->lastFrame == m_frame) add(popup.window);
    for (Window* window : m_begunOrder)
        if (window->role == Window::Role::Tooltip) add(window);
    // Windows of the system lie above the main one. What overlaps them and belongs above them is one itself.
    std::stable_partition(drawn.begin(), drawn.end(), [](const Window* window) { return !window->apart; });
    m_drawn = std::move(drawn);
    CollectOutput();
    if (m_recording) ++m_recordSerial;
    if (m_activeId) m_wantFrame = true;
}

void Context::CollectOutput()
{
    m_output.clear();
    m_surfaces.clear();
    m_output.push_back(&m_background);
    std::vector<const DrawList*> dims;      // of modal windows in the main surface, which come before all others here
    for (const Window* window : m_drawn)
    {
        if (window->role == Window::Role::Modal && window->dim)
        {
            m_output.push_back(window->dim.get());
            for (Surface& surface : m_surfaces) surface.lists.push_back(window->dim.get());
            if (!window->apart) dims.push_back(window->dim.get());
        }
        if (!window->apart) { m_output.push_back(window->draw); continue; }
        const Window& on = OnSurfaceOf(*window);
        const auto host = &on == window ? m_surfaces.end()
            : std::find_if(m_surfaces.begin(), m_surfaces.end(), [&](const Surface& surface) { return surface.id == on.id; });
        if (host != m_surfaces.end()) { host->lists.push_back(window->draw); continue; }
        Surface surface;
        surface.kind = window->role == Window::Role::Tooltip ? Surface::Kind::Tooltip : window->role == Window::Role::Window
            ? Surface::Kind::Window : Surface::Kind::Popup;
        surface.id = window->id;
        surface.rect = window->rect;
        surface.title = std::string(Visible(window->name.c_str()));
        surface.lists.push_back(window->draw);
        if (surface.kind == Surface::Kind::Window) surface.lists.insert(surface.lists.end(), dims.begin(), dims.end());
        m_surfaces.push_back(std::move(surface));
    }
    m_output.push_back(&m_foreground);
    for (Surface& surface : m_surfaces) surface.lists.push_back(&m_foreground);
}

// An overlay lies on its owner's surface, a docked panel on its frame's.
const Context::Window& Context::OnSurfaceOf(const Window& window) const
{
    const Window* on = &window;
    if (window.role == Window::Role::Window && window.owner && (window.flags & GuiWindowFlags_NoMove)) on = window.owner->root;
    return on->dock && on->host ? *on->host : *on;
}

Rect Context::RoomAt(bool apart, Vec2 point) const
{
    const Rect surface{ 0.f, 0.f, m_surface.x, m_surface.y };
    if (!apart) return surface;
    const Rect* nearest = nullptr;
    float least = FLT_MAX;
    for (const Rect& screen : m_screens)
    {
        const Vec2 beside{ point.x - std::clamp(point.x, screen.x0, screen.x1), point.y - std::clamp(point.y, screen.y0, screen.y1) };
        if (const float distance = Squared(beside); distance < least) { least = distance; nearest = &screen; }
    }
    return nearest ? *nearest : surface;
}

// Enough of its title bar shows on a screen to take hold of it.
bool Context::CanBeReached(const Window& window) const
{
    const Rect title = Rect::FromSize(window.position, { window.size.x, m_theme.titleHeight });
    return std::any_of(m_screens.begin(), m_screens.end(), [&](const Rect& screen)
    {
        const Rect visible = title.Intersected(screen);
        return visible.Width() >= std::min(40.f * m_scale, title.Width()) && visible.Height() >= title.Height() * .5f;
    });
}

// The main surface or one of its own. Once apart, a window goes back only when the user moves or resizes it.
void Context::ChooseSurface(Window& window, const Window* opener)
{
    using Role = Window::Role;
    const bool before = window.apart;
    window.apart = false;
    if (m_windowsLeave && window.dock) { window.apart = window.host && window.host->apart; return; }
    if (!m_windowsLeave || window.role == Role::Child || window.role == Role::Bar) return;
    if (window.role == Role::Window && (window.flags & GuiWindowFlags_NoMove))
    {
        window.apart = window.owner && window.owner->root->apart;
        return;
    }
    if (window.hidden || (window.role == Role::Window && before && !window.handled)) { window.apart = before; return; }
    const Rect& rect = window.rect;
    window.apart = rect.x0 < 0.f || rect.y0 < 0.f || rect.x1 > m_surface.x || rect.y1 > m_surface.y ||
        (window.role != Role::Modal && window.role != Role::Window && opener && opener->root->apart);
    for (const Window* below : m_order)
    {
        if (window.apart || below == &window) break;
        window.apart = below->apart && !below->dock && below->lastFrame >= m_frame - 1 && below->rect.Expanded(ResizeBorder).Overlaps(rect);
    }
}

float Context::ScaleFor(const Window& window, const Window* opener) const
{
    using Role = Window::Role;
    if (m_scales.empty() || window.role == Role::Bar || window.role == Role::Modal) return 1.f;
    if (window.role != Role::Window || (window.flags & GuiWindowFlags_NoMove)) return opener ? opener->root->scale : 1.f;
    if (window.dock) return window.host ? window.host->scale : 1.f;
    // It changes once the window is let go: under the mouse it would jump back and forth between two screens.
    if (m_moving == &window || window.handled) return window.scale;
    if (!window.apart) return 1.f;
    const Vec2 center = window.rect.Center();
    for (size_t index = 0; index < std::min(m_scales.size(), m_screens.size()); ++index)
        if (m_screens[index].Contains(center)) return m_scales[index];
    return window.scale;
}

Rect Context::AtMainScale(const Window& window)
{
    const Rect rect = Rect::FromSize(window.position, window.size);
    const Vec2 half{ rect.Width() * .5f / window.scale, rect.Height() * .5f / window.scale }, center = rect.Center();
    return { center.x - half.x, center.y - half.y, center.x + half.x, center.y + half.y };
}

bool Context::NeedsFrame() const
{
    // A held key moves the camera between the system's key repeats.
    return m_wantFrame || m_animating || m_edit.id || !m_events.empty() || m_recordNext || IsAnyMouseDown() ||
        std::any_of(m_keys.begin(), m_keys.end(), [](const KeyState& key) { return key.down; });
}

void Context::FindHoveredWindow()
{
    m_hoveredWindow = nullptr;
    if (m_moving) return;
    Window* root = nullptr;
    for (auto entry = m_drawn.rbegin(); entry != m_drawn.rend() && !root; ++entry)
    {
        Window& window = **entry;
        if ((window.flags & 0x200) || window.role == Window::Role::Tooltip) continue;      // no mouse input
        const bool resizes = window.role == Window::Role::Window && !window.dock &&
            !(window.flags & (GuiWindowFlags_NoResize | GuiWindowFlags_AlwaysAutoResize));
        if ((resizes ? window.rect.Expanded(ResizeBorder) : window.rect).Contains(m_mouse)) root = &window;
    }
    if (!root) return;
    m_hoveredWindow = root;
    const std::vector<Window*>& regions = m_begunOrder.empty() ? m_lastBegunOrder : m_begunOrder;
    for (Window* window : regions)
        if (window->role == Window::Role::Child && window->root == root && !window->skip &&
            window->rect.Intersected(window->outerClip).Contains(m_mouse) && !(window->flags & 0x200))
            m_hoveredWindow = window;
}

void Context::UpdateMouseWheel()
{
    if (m_wheel.x == 0.f && m_wheel.y == 0.f) return;
    Vec2 wheel = m_wheel;
    if (m_io.KeyShift && wheel.x == 0.f) wheel = { wheel.y, 0.f };
    if (m_io.KeyCtrl || (m_hoveredWindow && PopupBlocks(m_hoveredWindow))) return;
    for (Window* window = m_hoveredWindow; window; window = window->role == Window::Role::Child ? window->parent : nullptr)
    {
        const Vec2 limit = window->ScrollLimit();
        if ((window->flags & GuiWindowFlags_NoScrollWithMouse) ||
            !((wheel.y != 0.f && limit.y > 0.f) || (wheel.x != 0.f && limit.x > 0.f)))
        {
            if (window->flags & GuiWindowFlags_NoScrollWithMouse && window->role != Window::Role::Child) return;
            continue;
        }
        const float step = std::min(m_lineHeight * 4.f, window->inner.Height() * .67f);
        if (limit.y > 0.f) window->scrollGoal.y = std::clamp(window->scrollGoal.y - wheel.y * step, 0.f, limit.y);
        if (limit.x > 0.f) window->scrollGoal.x = std::clamp(window->scrollGoal.x - wheel.x * step, 0.f, limit.x);
        return;
    }
}

void Context::ClearFocus()
{
    SetActive(0);
    m_edit = {};
    m_focused = nullptr;
    m_closeMenus = m_wantFrame = true;
}

// ---- Windows ----
Id Context::Hash(std::string_view label, Id seed)
{
    // "Text###id" is the same as "id", so the text may change.
    if (const size_t mark = label.rfind("###"); mark != std::string_view::npos) label = label.substr(mark + 3);
    uint32_t hash = 2166136261u ^ (seed * 16777619u);
    for (const char character : label) hash = (hash ^ static_cast<uint8_t>(character)) * 16777619u;
    hash ^= hash >> 15;
    hash *= 0x2c1b3c6du;
    hash ^= hash >> 13;
    return hash ? hash : 1u;
}

Id Context::HashPointer(const void* pointer, Id seed)
{
    return Hash(std::string_view(reinterpret_cast<const char*>(&pointer), sizeof(pointer)), seed ^ 0x9E3779B9u);
}

Context::Window* Context::FindById(Id id) const
{
    const auto found = m_windows.find(id);
    return found == m_windows.end() ? nullptr : found->second.get();
}

Context::Window& Context::GetOrCreate(const char* name, Id id)
{
    std::unique_ptr<Window>& window = m_windows[id];
    if (!window)
    {
        window = std::make_unique<Window>();
        window->name = name;
        window->id = id;
        window->bornFrame = m_frame;
        if (const auto saved = m_savedWindows.find(id); saved != m_savedWindows.end())
        {
            window->saved = true;
            window->placed = window->byUser = saved->second.size.x > 0.f;
            window->position = saved->second.position;
            window->size = saved->second.size;
            if (!window->placed) window->fitX = window->fitY = 2;
            window->dock = saved->second.dock && Node(saved->second.dock) ? saved->second.dock : 0;
        }
    }
    return *window;
}

bool Context::FindWindow(const char* title, GuiWindowInfo& info)
{
    const Id id = Hash(title, 0);
    const Window* window = FindById(id);
    const auto saved = m_savedWindows.find(id);
    info = {};
    info.saved = saved != m_savedWindows.end();
    if (window) { info.docked = window->dock != 0; info.size = ToGui(window->size); }
    else if (info.saved) { info.docked = saved->second.dock != 0; info.size = ToGui(saved->second.size); }
    return window || info.saved;
}

void Context::BringToFront(Window* window)
{
    if (!window) return;
    const auto found = std::find(m_order.begin(), m_order.end(), window);
    if (found != m_order.end()) m_order.erase(found);
    m_order.push_back(window);
}

void Context::Focus(Window* window)
{
    m_focused = window;
    if (!window || window->root->role != Window::Role::Window) return;
    if (!window->root->dock) BringToFront(window->root);
    else if (window->root->host) BringToFront(window->root->host);
}

void Context::SetWindowFocus(const char* title)
{
    if (!title) { m_focused = nullptr; return; }
    const Id id = Hash(title, 0);
    Window* window = FindById(id);
    const Id nodeId = window ? window->dock : (m_savedWindows.count(id) ? m_savedWindows[id].dock : 0);
    if (DockNode* node = Node(nodeId)) node->selected = id;
    if (window) Focus(window);
    else m_focusWindow = id;
    m_wantFrame = true;
}

bool Context::IsWindowFocused(const char* title)
{
    const Window* window = FindById(Hash(title, 0));
    return window && m_focused && m_focused->root == window;
}

bool Context::IsWithin(const Window* window, const Window* ancestor) const
{
    for (; window; window = window->role == Window::Role::Child ? window->parent : nullptr)
        if (window == ancestor) return true;
    return false;
}

bool Context::IsWindowFocused(GuiFocusedFlags flags)
{
    if (IsOutside()) return false;
    const Window::Role role = m_current->root->role;
    if (role == Window::Role::Popup || role == Window::Role::Menu || role == Window::Role::Modal)
        return !m_popups.empty() && m_popups.back().window == m_current->root;
    if (!m_focused) return false;
    const Window* from = flags & GuiFocusedFlags_RootWindow ? m_current->root : m_current;
    return flags & GuiFocusedFlags_ChildWindows ? IsWithin(m_focused, from) : m_focused == from;
}

bool Context::IsWindowHovered(GuiHoveredFlags flags)
{
    if (IsOutside() || !m_hoveredWindow) return false;
    const Window* from = flags & 2 ? m_current->root : m_current;       // GuiHoveredFlags_RootAndChildWindows has it
    if (!(flags & GuiHoveredFlags_ChildWindows ? IsWithin(m_hoveredWindow, from) : m_hoveredWindow == from)) return false;
    if (!(flags & GuiHoveredFlags_AllowWhenBlockedByPopup) && PopupBlocks(m_hoveredWindow)) return false;
    return !m_activeId || (flags & GuiHoveredFlags_AllowWhenBlockedByActiveItem);
}

bool Context::IsWindowAppearing() { return m_current && m_current->appearing; }
GuiVec2 Context::GetWindowPos() { return ToGui(m_current->rect.Min()); }
GuiVec2 Context::GetWindowSize()
{ return { m_current->rect.Width(), m_current->rect.Height() }; }
const char* Context::GetWindowTitle() { return m_current->name.c_str(); }

void Context::SetNextWindowPos(const GuiVec2& position, GuiCond condition, const GuiVec2& pivot)
{
    m_next.position = ToVec(position);
    m_next.pivot = ToVec(pivot);
    m_next.positionCondition = condition ? condition : GuiCond_Always;
}
void Context::SetNextWindowSize(const GuiVec2& size, GuiCond condition)
{
    m_next.size = ToVec(size);
    m_next.sizeCondition = condition ? condition : GuiCond_Always;
}
void Context::SetNextWindowSizeConstraints(const GuiVec2& minimum, const GuiVec2& maximum)
{
    m_next.minimum = ToVec(minimum);
    m_next.maximum = ToVec(maximum);
    m_next.constrained = true;
}

bool Context::Begin(const char* name, bool* open, GuiWindowFlags flags)
{
    return BeginWindow(name, Hash(name, 0), Window::Role::Window, nullptr, open, flags);
}

bool Context::BeginWindow(const char* name, Id id, Window::Role role, Window* parent, bool* open, GuiWindowFlags flags)
{
    using Role = Window::Role;
    Window& window = GetOrCreate(name, id);
    NextWindow next = m_next;
    m_next = {};
    m_stack.push_back(&window);
    Window* outer = IsOutside() ? nullptr : m_current;
    m_current = &window;
    if (window.lastFrame == m_frame)
    {
        // More content for a window of this frame.
        EnterScale(window.root->scale);
        if (!window.skip) window.draw->PushClip(window.clip, false);
        return !window.skip;
    }

    window.appearing = window.lastFrame < m_frame - 1;
    window.lastFrame = m_frame;
    window.role = role;
    window.flags = flags;
    window.parent = parent;
    window.root = role == Role::Child ? parent->root : &window;
    window.owner = role == Role::Window ? outer : nullptr;
    if (role == Role::Window)
    {
        const DockFrame* frame = window.dock ? FrameAt(window.dock) : nullptr;
        window.host = frame ? FindById(frame->window) : nullptr;
    }
    if (role != Role::Child)
    {
        const float scale = ScaleFor(window, role == Role::Window ? window.owner : parent ? parent : outer);
        if (scale != window.scale && !window.dock && role == Role::Window)
        {
            // It keeps its middle, which is what chose the screen.
            const Vec2 center = Rect::FromSize(window.position, window.size).Center();
            window.size = window.size * (scale / window.scale);
            window.position = center - window.size * .5f;
            window.rect = Rect::FromSize(window.position, window.size);
            m_wantFrame = true;
        }
        window.scale = scale;
    }
    const float scaleBefore = m_scale;
    EnterScale(window.root->scale);
    if (const float change = m_scale / scaleBefore; change != 1.f)
    {
        next.size = next.size * change;
        next.minimum = next.minimum * change;
        if (next.maximum.x < 1e6f) next.maximum = next.maximum * change;
    }
    window.skip = window.hidden = false;
    window.alpha = next.alpha;
    window.name = name;
    window.begunOpen = open;
    m_begunOrder.push_back(&window);
    if (role == Role::Window && !window.dock && std::find(m_order.begin(), m_order.end(), &window) == m_order.end())
        m_order.push_back(&window);

    const auto applies = [&](GuiCond condition)
    {
        if (condition & GuiCond_Always) return true;
        if (condition & GuiCond_Appearing) return window.appearing;
        if (condition & GuiCond_Once) return window.bornFrame == m_frame;
        return (condition & GuiCond_FirstUseEver) && window.bornFrame == m_frame && !window.saved;
    };
    const bool everyFrame = (flags & GuiWindowFlags_AlwaysAutoResize) != 0 || role == Role::Tooltip || role == Role::Menu ||
        role == Role::Popup;
    if (role != Role::Child && role != Role::Bar)
    {
        if (window.bornFrame == m_frame && !window.saved) window.fitX = window.fitY = 2;
        if (window.appearing && everyFrame) window.fitX = window.fitY = 2;
        if (applies(next.sizeCondition))
        {
            if (next.size.x > 0.f) { window.size.x = next.size.x; window.fitX = 0; } else window.fitX = 2;
            if (next.size.y > 0.f) { window.size.y = next.size.y; window.fitY = 0; } else window.fitY = 2;
        }
    }
    const bool frameless = role == Role::Bar || role == Role::Child;
    const bool titleBar = !window.dock && !(flags & GuiWindowFlags_NoTitleBar) && (role == Role::Window || role == Role::Modal);
    const float titleHeight = titleBar ? m_theme.titleHeight : 0.f;

    if (role == Role::Child)
    {
        const bool padded = window.childFlags & (GuiChildFlags_Borders | GuiChildFlags_AlwaysUseWindowPadding | GuiChildFlags_FrameStyle);
        window.padding = padded ? ToVec(window.childFlags & GuiChildFlags_FrameStyle ? m_style.FramePadding : m_style.WindowPadding) : Vec2{};
    }
    else if (role == Role::Popup || role == Role::Menu)
        window.padding = { std::round(m_theme.padding * .75f), std::round(m_theme.padding * .75f) };
    else window.padding = ToVec(m_style.WindowPadding);

    // ---- Size ----
    if (role != Role::Child && role != Role::Bar && !window.dock)
    {
        const bool fitX = everyFrame || window.fitX > 0, fitY = everyFrame || window.fitY > 0;
        if (fitX) window.size.x = std::ceil(window.content.x + window.padding.x * 2.f);
        if (fitY) window.size.y = std::ceil(window.content.y + window.padding.y * 2.f + titleHeight);
        window.hidden = window.appearing && (fitX || fitY);
        if (window.hidden) m_wantFrame = true;
        window.fitX = std::max(window.fitX - 1, 0);
        window.fitY = std::max(window.fitY - 1, 0);
        if (titleBar && fitX)
            window.size.x = std::max(window.size.x, TextWidth(Visible(name), FontFace::Semibold) + m_theme.titleHeight * 2.f);
        const Popup* popup = m_popupStack.empty() || role == Role::Window || role == Role::Tooltip ? nullptr : &m_popups[m_popupStack.back()];
        const bool beside = m_windowsLeave && (role == Role::Window ? window.apart : role != Role::Modal && parent && parent->root->apart);
        const Rect room = RoomAt(beside, role == Role::Tooltip ? m_mouse : !popup ? window.rect.Center()
            : popup->place == Popup::Place::Mouse ? popup->position : popup->anchor.Center());
        if (popup) window.size.x = std::max(window.size.x, popup->minimumWidth);
        if (next.constrained)
        {
            window.size.x = std::clamp(window.size.x, next.minimum.x, std::max(next.maximum.x, next.minimum.x));
            window.size.y = std::clamp(window.size.y, next.minimum.y, std::max(next.maximum.y, next.minimum.y));
        }
        else if (role == Role::Window && !everyFrame && !(flags & GuiWindowFlags_NoResize))
        {
            window.size.x = std::max(window.size.x, 60.f * m_scale);
            window.size.y = std::max(window.size.y, 40.f * m_scale);
        }
        if (everyFrame || role == Role::Modal)
        {
            // Room for the scrollbar when the content is higher than the screen.
            const float highest = room.Height() - 16.f;
            if (window.size.y > highest) { window.size.y = highest; window.size.x += fitX ? m_theme.scrollbar : 0.f; }
            window.size.x = std::min(window.size.x, room.Width() - 16.f);
        }

        // ---- Place ----
        const auto keepInside = [&]
        {
            window.position.x = std::clamp(window.position.x, room.x0 + 4.f, std::max(room.x0 + 4.f, room.x1 - window.size.x - 4.f));
            window.position.y = std::clamp(window.position.y, room.y0 + 4.f, std::max(room.y0 + 4.f, room.y1 - window.size.y - 4.f));
        };
        const Vec2 size = window.size;
        if (applies(next.positionCondition))
        {
            window.position = { next.position.x - size.x * next.pivot.x, next.position.y - size.y * next.pivot.y };
            window.placed = true;
        }
        else if (popup)
        {
            if (popup->place == Popup::Place::Center || role == Role::Modal)
            {
                if (window.appearing || window.lastSize.x != size.x || window.lastSize.y != size.y)
                    window.position = { std::round((m_surface.x - size.x) * .5f), std::round((m_surface.y - size.y) * .42f) };
            }
            else if (popup->place == Popup::Place::Mouse) { window.position = popup->position; keepInside(); }
            else if (popup->place == Popup::Place::Below)
            {
                const float below = room.y1 - popup->anchor.y1 - 4.f, above = popup->anchor.y0 - room.y0 - 4.f;
                const bool up = size.y > below && above > below;
                window.size.y = std::min(window.size.y, std::max(up ? above : below, 60.f));
                window.position = { popup->anchor.x0, up ? popup->anchor.y0 - window.size.y - 3.f : popup->anchor.y1 + 3.f };
                keepInside();
            }
            else
            {
                window.position = { popup->anchor.x1 + 2.f, popup->anchor.y0 - window.padding.y };
                if (window.position.x + size.x > room.x1 - 4.f) window.position.x = popup->anchor.x0 - size.x - 2.f;
                keepInside();
            }
        }
        else if (role == Role::Tooltip)
        {
            window.position = m_mouse + Vec2{ 14.f, 18.f } * m_scale;
            if (window.position.y + size.y > room.y1 - 4.f) window.position.y = m_mouse.y - size.y - 8.f;
            keepInside();
        }
        else if (!window.placed)
        {
            // In the middle, each a little lower than the one before.
            const float shift = static_cast<float>(m_order.size() % 6) * 22.f * m_scale;
            window.position = { std::round((m_surface.x - size.x) * .5f + shift - 44.f), std::round((m_surface.y - size.y) * .4f + shift - 44.f) };
            if (!window.hidden) window.placed = true;
        }
        // What opens fits the main window, unless the user had placed it elsewhere; a place on a screen that is gone does
        // not count.
        const bool elsewhere = m_windowsLeave && window.byUser && CanBeReached(window);
        if (role == Role::Window && !(flags & GuiWindowFlags_NoMove) && !elsewhere &&
            (window.appearing || window.bornFrame > m_frame - 4 || (window.apart && !m_moving && !CanBeReached(window))))
        {
            window.apart = false;
            if (!(flags & (GuiWindowFlags_NoResize | GuiWindowFlags_AlwaysAutoResize)))
                window.size = { std::min(window.size.x, m_surface.x - 8.f), std::min(window.size.y, m_surface.y - 8.f) };
            window.position.x = std::clamp(window.position.x, 4.f, std::max(4.f, m_surface.x - window.size.x - 4.f));
            window.position.y = std::clamp(window.position.y, 4.f, std::max(4.f, m_surface.y - window.size.y - 4.f));
        }
        window.lastSize = window.size;
        if (role == Role::Window && !(flags & GuiWindowFlags_NoMove) && !m_windowsLeave)
        {
            window.position.x = std::clamp(window.position.x, 40.f - window.size.x, std::max(0.f, m_surface.x - 40.f));
            window.position.y = std::clamp(window.position.y, 0.f, std::max(0.f, m_surface.y - 24.f));
        }
    }
    else if (window.dock)
    {
        DockNode* node = Node(window.dock);
        if (!node) window.dock = 0;
        else
        {
            const float tabs = m_theme.titleHeight;
            window.fitX = window.fitY = 0;
            window.position = { node->rect.x0, node->rect.y0 + tabs };
            window.size = { node->rect.Width(), std::max(node->rect.Height() - tabs, 0.f) };
            if (window.appearing && window.bornFrame != m_frame && !(flags & GuiWindowFlags_NoFocusOnAppearing)) node->selected = id;
            if (!node->visible) m_wantFrame = true;      // it gets its room in the next frame
            window.hidden = window.skip = node->selected != id || !m_dockUsed || !node->visible;
        }
    }
    window.position = { std::round(window.position.x), std::round(window.position.y) };
    window.rect = Rect::FromSize(window.position, window.size);
    window.title = { window.rect.x0, window.rect.y0, window.rect.x1, window.rect.y0 + titleHeight };

    if (window.closing)
    {
        window.closing = false;
        if (open) *open = false;
    }
    window.handled = false;
    if (!frameless && !window.dock) MoveAndResize(window, titleBar);
    ChooseSurface(window, parent);
    if (role == Role::Child)
    {
        window.draw = window.root->draw;
        window.outerClip = parent->clip;
    }
    else
    {
        if (!window.ownList) window.ownList = std::make_unique<DrawList>();
        window.draw = window.ownList.get();
        const bool overlay = window.apart && window.owner && (flags & GuiWindowFlags_NoMove);
        window.outerClip = overlay ? window.owner->root->rect : window.apart ? window.rect : Rect{ 0.f, 0.f, m_surface.x, m_surface.y };
        window.draw->Clear(window.outerClip);
    }
    if (window.appearing && role == Role::Window && !(flags & GuiWindowFlags_NoFocusOnAppearing) &&
        ((!window.dock && m_frame > 2 && !(flags & GuiWindowFlags_NoMove)) || m_focusWindow == id))
    {
        Focus(&window);
        m_focusWindow = 0;
    }
    if (window.skip)
    {
        BeginContent(window);
        return false;
    }
    DrawWindowFrame(window, open, titleBar);
    if (next.hasScroll) window.scroll = window.scrollGoal = next.scroll;
    BeginContent(window);
    return !window.skip;
}

void Context::MoveAndResize(Window& window, bool titleBar)
{
    if (window.role != Window::Role::Window && window.role != Window::Role::Modal) return;
    const bool resizes = !(window.flags & (GuiWindowFlags_NoResize | GuiWindowFlags_AlwaysAutoResize));
    const bool hovered = m_hoveredWindow && m_hoveredWindow->root == &window && !m_activeId && !PopupBlocks(&window);
    int edges = 0;      // 1 left, 2 right, 4 top, 8 bottom
    const Id moveId = Hash("##move", window.id);
    if (resizes && hovered)
    {
        const Rect rect = window.rect;
        const float reach = 3.f * m_scale, corner = 14.f * m_scale;
        if (m_mouse.x < rect.x0 + reach) edges |= 1;
        else if (m_mouse.x >= rect.x1 - reach) edges |= 2;
        if (m_mouse.y < rect.y0 + reach) edges |= 4;
        else if (m_mouse.y >= rect.y1 - reach) edges |= 8;
        if (m_mouse.x > rect.x1 - corner && m_mouse.y > rect.y1 - corner && (m_mouse.x + m_mouse.y) > rect.x1 + rect.y1 - corner)
            edges = 10;
        else if (edges & 3 && m_mouse.y > rect.y1 - corner) edges |= 8;
        else if (edges & 12 && m_mouse.x > rect.x1 - corner) edges |= 2;
    }
    if (edges && m_mouseClicked[0])
    {
        SetActive(Hash("##resize", window.id) + static_cast<Id>(edges));
        window.grab = { edges & 1 ? m_mouse.x - window.rect.x0 : window.rect.x1 - m_mouse.x,
            edges & 4 ? m_mouse.y - window.rect.y0 : window.rect.y1 - m_mouse.y };
    }
    for (int held = 1; held < 16; ++held)
        if (m_activeId == Hash("##resize", window.id) + static_cast<Id>(held))
        {
            m_activeSeen = true;
            window.handled = window.byUser = true;
            edges = held;
            if (!m_mouseDown[0]) { SetActive(0); m_layoutDirty = true; break; }
            const Vec2 least{ 90.f * m_scale, 60.f * m_scale };
            Rect rect = window.rect;
            if (edges & 1) rect.x0 = std::min(m_mouse.x - window.grab.x, rect.x1 - least.x);
            if (edges & 2) rect.x1 = std::max(m_mouse.x + window.grab.x, rect.x0 + least.x);
            if (edges & 4) rect.y0 = std::clamp(m_mouse.y - window.grab.y, m_windowsLeave ? -FLT_MAX : 0.f, rect.y1 - least.y);
            if (edges & 8) rect.y1 = std::max(m_mouse.y + window.grab.y, rect.y0 + least.y);
            window.position = { std::round(rect.x0), std::round(rect.y0) };
            window.size = { std::round(rect.Width()), std::round(rect.Height()) };
        }
    if (edges)
        m_cursor = edges == 10 || edges == 5 ? GuiMouseCursor_ResizeNWSE : edges == 6 || edges == 9 ? GuiMouseCursor_ResizeNESW
            : edges & 3 ? GuiMouseCursor_ResizeEW : GuiMouseCursor_ResizeNS;

    if (titleBar && !(window.flags & GuiWindowFlags_NoMove))
    {
        const bool onClose = window.begunOpen && m_mouse.x > window.title.x1 - m_theme.titleHeight;
        if (!edges && hovered && m_mouseClicked[0] && window.title.Contains(m_mouse) && !onClose)
        {
            SetActive(moveId);
            m_moving = &window;
            window.grab = m_mouse - window.position;
        }
    }
    if (m_activeId == moveId)
    {
        m_activeSeen = true;
        if (!m_mouseDown[0]) { SetActive(0); m_layoutDirty = true; }
        else
        {
            window.handled = window.byUser = true;
            window.position = m_mouse - window.grab;
            if (!m_windowsLeave) window.position.y = std::clamp(window.position.y, 0.f, m_surface.y - 24.f);
            window.position = { std::round(window.position.x), std::round(window.position.y) };
        }
    }
    window.rect = Rect::FromSize(window.position, window.size);
    window.title = { window.rect.x0, window.rect.y0, window.rect.x1, window.rect.y0 + window.title.Height() };
}

void Context::DrawWindowFrame(Window& window, bool* open, bool titleBar)
{
    using Role = Window::Role;
    DrawList& draw = *window.draw;
    const Rect& rect = window.rect;
    const bool background = !(window.flags & GuiWindowFlags_NoBackground);
    if (window.role == Role::Child)
    {
        draw.PushClip(window.outerClip, false);
        const float radius = m_childRounding;
        if (window.childFlags & GuiChildFlags_FrameStyle) draw.Box(rect, Style(GuiCol_FrameBg), m_theme.radius);
        else if (background) draw.Box(rect, Style(GuiCol_ChildBg), radius);
        if (window.childFlags & GuiChildFlags_Borders) draw.BoxStroke(rect, Style(GuiCol_Border), radius);
        draw.PopClip();
        return;
    }
    if (window.role == Role::Bar)
    {
        if (background) draw.Box(rect, m_colors[GuiCol_MenuBarBg]);
        return;
    }
    if (window.dock)
    {
        // The dock space drew the panel's corners and tabs.
        if (background) draw.Box(rect, m_colors[GuiCol_WindowBg], m_theme.panelRadius, CornersBottom);
        return;
    }
    if (window.role == Role::Modal)
    {
        if (!window.dim) window.dim = std::make_unique<DrawList>();
        window.dim->Clear(Everywhere);
        window.dim->Box(Everywhere, m_colors[GuiCol_ModalWindowDimBg].Faded(Animate(window.id, true, 14.f)));
    }
    const bool popup = window.role != Role::Window && window.role != Role::Modal;
    // A window of the system has its round corners, border and shadow from there, and is never translucent.
    const float radius = window.apart ? 0.f : m_theme.panelRadius;
    if (window.apart && background) draw.Box(rect, m_colors[popup ? GuiCol_PopupBg : GuiCol_WindowBg].WithAlpha(1.f));
    else if (background)
    {
        if (window.alpha > .3f)
            draw.Shadow(rect, m_theme.shadow.Faded(window.alpha), radius, (popup ? 12.f : 20.f) * m_scale, { 0.f, 5.f * m_scale });
        draw.Box(rect, m_colors[popup ? GuiCol_PopupBg : GuiCol_WindowBg].Faded(window.alpha), radius);
    }
    if (titleBar)
    {
        const bool focused = m_focused && (m_focused->root == &window || (m_focused->root->dock && m_focused->root->host == &window));
        draw.Box(window.title, m_colors[focused ? GuiCol_TitleBgActive : GuiCol_TitleBg], radius, CornersTop);
        draw.Line({ rect.x0, window.title.y1 - .5f }, { rect.x1, window.title.y1 - .5f }, m_colors[GuiCol_Border]);
        const Rect text{ rect.x0 + m_theme.padding + 2.f, window.title.y0, window.title.x1 - (open ? m_theme.titleHeight : m_theme.padding), window.title.y1 };
        DrawTextIn(text, m_colors[focused ? GuiCol_Text : GuiCol_TextDisabled], Visible(window.name.c_str()), 0.f, FontFace::Semibold);
        if (open)
        {
            const float side = m_theme.titleHeight;
            const Rect button = Rect{ window.title.x1 - side, window.title.y0, window.title.x1, window.title.y1 }.Expanded(-4.f * m_scale);
            const Id id = Hash("##close", window.id);
            window.clip = window.outerClip;     // the hit test needs one
            const ButtonState state = ButtonBehavior(button, id);
            const float glow = Animate(id, state.hovered);
            draw.Box(button, m_theme.danger.Faded(glow * .85f), m_theme.radius);
            const Vec2 center = button.Center();
            const float arm = 3.6f * m_scale;
            const Color color = Lerp(m_colors[GuiCol_TextDisabled], m_theme.textOnAccent, glow);
            draw.Line({ center.x - arm, center.y - arm }, { center.x + arm, center.y + arm }, color, 1.3f * m_scale);
            draw.Line({ center.x - arm, center.y + arm }, { center.x + arm, center.y - arm }, color, 1.3f * m_scale);
            if (state.pressed) *open = false;
        }
    }
    if (background && !window.apart) draw.BoxStroke(rect, m_colors[GuiCol_BorderShadow].Faded(window.alpha), radius);
}

void Context::BeginContent(Window& window)
{
    Rect inner = window.rect;
    inner.y0 += window.title.Height();
    const bool scrolls = !(window.flags & GuiWindowFlags_NoScrollbar);
    const Vec2 needed = window.content + window.padding * 2.f;
    const bool fits = window.role != Window::Role::Child && window.hidden;
    window.barY = scrolls && !fits && window.role != Window::Role::Bar && needed.y > inner.Height() + .5f;
    window.barX = scrolls && !fits && (window.flags & GuiWindowFlags_HorizontalScrollbar) &&
        needed.x > inner.Width() - (window.barY ? m_theme.scrollbar : 0.f) + .5f;
    if (window.barY) inner.x1 -= m_theme.scrollbar;
    if (window.barX) inner.y1 -= m_theme.scrollbar;
    window.inner = inner;
    const Vec2 limit = window.ScrollLimit();
    if (window.scrollPending && !window.hidden)
    {
        window.scrollGoal.y = window.scrollTo.x - inner.Height() * window.scrollTo.y;
        if (window.scrollAtOnce) window.scroll.y = std::clamp(window.scrollGoal.y, 0.f, limit.y);
        window.scrollPending = false;
    }
    window.scroll = { std::min(window.scroll.x, limit.x), std::min(window.scroll.y, limit.y) };
    window.scrollGoal = { std::clamp(window.scrollGoal.x, 0.f, limit.x), std::clamp(window.scrollGoal.y, 0.f, limit.y) };
    const float blend = 1.f - std::exp(-m_delta * 26.f);
    for (float Vec2::* axis : { &Vec2::x, &Vec2::y })
    {
        float& scroll = window.scroll.*axis;
        const float goal = window.scrollGoal.*axis;
        if (scroll == goal) continue;
        scroll = std::abs(goal - scroll) < .75f ? goal : Lerp(scroll, goal, blend);
        m_animating = true;
    }
    const Vec2 scroll{ std::round(window.scroll.x), std::round(window.scroll.y) };
    window.shownScroll = scroll;
    Layout& layout = window.layout;
    layout.itemWidths.clear();
    layout.wraps.clear();
    layout = {};
    layout.start = Vec2{ inner.x0, inner.y0 } + window.padding - scroll;
    layout.cursor = layout.maximum = layout.previousEnd = layout.start;
    layout.work = { layout.start.x, layout.start.y, layout.start.x + inner.Width() - window.padding.x * 2.f,
        layout.start.y + inner.Height() - window.padding.y * 2.f };
    window.ids.assign(1, window.id);
    window.clip = inner.Intersected(window.outerClip);
    if (window.role == Window::Role::Child && window.clip.IsEmpty() && !m_recording) window.skip = true;
    if (!window.skip) window.draw->PushClip(window.clip, false);
}

void Context::End()
{
    if (m_stack.empty()) return;
    Window& window = *m_stack.back();
    if (!window.skip)
    {
        window.draw->PopClip();
        window.content = window.layout.maximum - window.layout.start;
        // Again when the same window goes on later; the last one shows.
        if (window.barX || window.barY) DrawScrollbars(window);
    }
    if (!m_scaleStack.empty() && m_scaleStack.back().depth == m_stack.size())
    {
        ScaleBackup& before = m_scaleStack.back();
        m_scale = before.scale;
        m_lineHeight = before.lineHeight;
        m_childRounding = before.childRounding;
        m_theme = std::move(before.theme);
        m_style = before.style;
        m_scaleStack.pop_back();
    }
    m_stack.pop_back();
    m_current = m_stack.empty() ? &m_outside : m_stack.back();
}

void Context::DrawScrollbars(Window& window)
{
    DrawList& draw = *window.draw;
    draw.PushClip(window.outerClip, false);
    const Vec2 limit = window.ScrollLimit();
    for (const bool vertical : { true, false })
    {
        if (!(vertical ? window.barY : window.barX)) continue;
        const float thickness = m_theme.scrollbar;
        const Rect track = vertical ? Rect{ window.inner.x1, window.inner.y0, window.inner.x1 + thickness, window.inner.y1 }
            : Rect{ window.inner.x0, window.inner.y1, window.inner.x1, window.inner.y1 + thickness };
        const float length = vertical ? track.Height() : track.Width();
        const float range = vertical ? limit.y : limit.x;
        const float visible = vertical ? window.inner.Height() : window.inner.Width();
        const float grab = std::clamp(length * visible / std::max(visible + range, 1.f), std::min(24.f * m_scale, length), length);
        float& goal = vertical ? window.scrollGoal.y : window.scrollGoal.x;
        float& scroll = vertical ? window.scroll.y : window.scroll.x;
        const Id id = Hash(vertical ? "##scrollY" : "##scrollX", window.id);
        const float mouse = vertical ? m_mouse.y - track.y0 : m_mouse.x - track.x0;
        float at = range > 0.f ? scroll / range * (length - grab) : 0.f;
        // The bar is outside the content's clip.
        const Rect kept = window.clip;
        window.clip = window.outerClip;
        const ButtonState state = ButtonBehavior(track, id, 1, true);
        window.clip = kept;
        if (state.pressed) m_activeOffset.x = mouse >= at && mouse < at + grab ? mouse - at : grab * .5f;
        if (state.held && length > grab)
        {
            goal = scroll = std::clamp((mouse - m_activeOffset.x) / (length - grab), 0.f, 1.f) * range;
            at = range > 0.f ? scroll / range * (length - grab) : 0.f;
        }
        const float glow = Animate(id, state.hovered || state.held);
        const float inset = Lerp(3.f, 2.f, glow) * m_scale;
        const Rect bar = vertical ? Rect{ track.x0 + inset, track.y0 + at + 2.f, track.x1 - inset, track.y0 + at + grab - 2.f }
            : Rect{ track.x0 + at + 2.f, track.y0 + inset, track.x0 + at + grab - 2.f, track.y1 - inset };
        draw.Box(bar, Lerp(m_colors[GuiCol_ScrollbarGrab], m_colors[state.held ? GuiCol_ScrollbarGrabActive : GuiCol_ScrollbarGrabHovered], glow),
            thickness);
    }
    draw.PopClip();
}

bool Context::BeginChild(const char* id, const GuiVec2& size, GuiChildFlags childFlags, GuiWindowFlags flags)
{
    Window& parent = Current();
    const Id child = MakeId(id);
    Window& window = GetOrCreate(id, child);
    if (window.lastFrame != m_frame)
    {
        window.childFlags = childFlags;
        const GuiVec2 available = GetContentRegionAvail();
        const auto resolve = [](float wanted, float room) { return wanted > 0.f ? wanted : std::max(room + wanted, 4.f); };
        window.position = { parent.layout.cursor.x, parent.layout.cursor.y };
        window.size = { resolve(size.x, available.x), resolve(size.y, available.y) };
        const bool padded = childFlags & (GuiChildFlags_Borders | GuiChildFlags_AlwaysUseWindowPadding | GuiChildFlags_FrameStyle);
        if (childFlags & GuiChildFlags_AutoResizeY)
        {
            const float padding = padded ? (childFlags & GuiChildFlags_FrameStyle ? m_style.FramePadding.y : m_style.WindowPadding.y) : 0.f;
            window.size.y = window.content.y + padding * 2.f;
            if (window.lastFrame < m_frame - 1) m_wantFrame = true;
        }
        if (childFlags & GuiChildFlags_ResizeY)
        {
            // Dragged at its lower edge; the size it was given is only the first one.
            const Id sizeId = Hash("##height", child);
            if (const auto kept = window.state.find(sizeId); kept != window.state.end())
                window.size.y = std::max(static_cast<float>(kept->second), 30.f * m_scale);
            const Rect edge{ window.position.x, window.position.y + window.size.y - 3.f, window.position.x + window.size.x,
                window.position.y + window.size.y + 4.f };
            const ButtonState state = ButtonBehavior(edge, sizeId, 1, true);
            if (state.pressed) m_activeOffset.y = window.position.y + window.size.y - m_mouse.y;
            if (state.held)
            {
                window.size.y = std::max(m_mouse.y + m_activeOffset.y - window.position.y, 30.f * m_scale);
                window.state[sizeId] = static_cast<int>(window.size.y);
            }
            if (state.hovered || state.held) m_cursor = GuiMouseCursor_ResizeNS;
        }
    }
    return BeginWindow(id, child, Window::Role::Child, &parent, nullptr, flags);
}

void Context::EndChild()
{
    if (m_stack.empty() || m_stack.back()->role != Window::Role::Child) return;
    const Window& child = *m_stack.back();
    const Rect rect = child.rect;
    const Id id = child.id;
    End();
    ItemSize({ rect.Width(), rect.Height() });
    ItemAdd(rect, 0);
    m_last.id = m_activeWindow && IsWithin(m_activeWindow, &child) ? m_activeId : id;
}

// ---- Bars across the top ----
bool Context::BeginToolbar(const char* id, float height, GuiWindowFlags flags)
{
    Window& window = GetOrCreate(id, Hash(id, 0));
    if (window.lastFrame != m_frame)
    {
        window.position = { 0.f, m_barTop };
        window.size = { m_surface.x, height };
        m_barTop += height;
        m_viewport.WorkPos = { 0.f, m_barTop };
        m_viewport.WorkSize = { m_surface.x, std::max(m_surface.y - m_barTop, 0.f) };
    }
    return BeginWindow(id, window.id, Window::Role::Bar, nullptr, nullptr, flags);
}

bool Context::BeginMainMenuBar()
{
    const Vec2 padding = ToVec(m_style.WindowPadding);
    const float height = std::round(m_lineHeight + 11.f * m_scale);
    m_style.WindowPadding = { m_theme.padding, std::round((height - m_lineHeight) * .5f) };
    BeginToolbar("##MainMenuBar", height, GuiWindowFlags_NoScrollbar | GuiWindowFlags_NoScrollWithMouse);
    m_style.WindowPadding = ToGui(padding);
    m_current->layout.menuBar = true;
    return true;
}

void Context::EndMainMenuBar() { End(); }

// ---- Popups ----
void Context::ClosePopupsTo(size_t count)
{
    if (m_popups.size() > count) { m_popups.resize(count); m_wantFrame = true; }
}

bool Context::PopupBlocks(const Window* window) const
{
    int inside = -1, modal = -1;
    for (size_t index = 0; index < m_popups.size(); ++index)
    {
        const Popup& popup = m_popups[index];
        if (!popup.window || popup.begunFrame < m_frame - 1) continue;
        if (popup.modal) modal = static_cast<int>(index);
        if (window && window->root == popup.window) inside = static_cast<int>(index);
        else if (inside < 0 && !popup.modal && modal < 0 && !window) inside = -1;
    }
    if (modal >= 0) return inside < modal;
    return !m_popups.empty() && inside < 0 && window && window->root->role != Window::Role::Tooltip &&
        m_popups.front().window && m_popups.front().begunFrame >= m_frame - 1;
}

void Context::OpenPopupId(Id id, Popup::Place place, const Rect& anchor, float minimumWidth, bool menu)
{
    const size_t level = m_popupStack.size();
    if (m_popups.size() > level && m_popups[level].id == id)
    {
        m_popups[level].anchor = anchor;
        return;
    }
    ClosePopupsTo(level);
    Popup popup;
    popup.id = id;
    popup.opener = IsOutside() ? nullptr : m_current;
    popup.position = m_mouse.x > -9000.f ? m_mouse + Vec2{ 1.f, 1.f } : Vec2{ 60.f, 60.f };
    popup.anchor = anchor;
    popup.place = place;
    popup.minimumWidth = minimumWidth;
    popup.menu = menu;
    popup.openFrame = popup.begunFrame = m_frame;
    m_popups.push_back(popup);
    m_wantFrame = true;
}

void Context::OpenPopup(const char* id, GuiPopupFlags) { OpenPopupId(MakeId(id), Popup::Place::Mouse, {}, 0.f, false); }

void Context::OpenPopupOnItemClick(const char* id, GuiPopupFlags flags)
{
    const int button = (flags & 12) == 4 ? 0 : 1;
    if (m_mouseReleased[button] && IsItemHovered(GuiHoveredFlags_AllowWhenBlockedByPopup))
        OpenPopupId(id ? MakeId(id) : m_last.id, Popup::Place::Mouse, {}, 0.f, false);
}

bool Context::BeginPopupId(Id id, const char* title, bool* open, GuiWindowFlags flags, bool modal, bool menu)
{
    const size_t level = m_popupStack.size();
    if (m_popups.size() <= level || m_popups[level].id != id) { m_next = {}; return false; }
    Popup& popup = m_popups[level];
    popup.begunFrame = m_frame;
    popup.modal = modal;
    popup.menu = menu;
    // Its own window each time it opens somewhere, by level: submenus of one place replace each other.
    const std::string name = title ? std::string(title) : (menu ? "##menu_" : "##popup_") + std::to_string(id);
    const Id windowId = title ? Hash(title, id) : Hash(name, 0);
    m_popupStack.push_back(level);
    Window* opener = popup.opener;
    if (open && !*open) { m_popupStack.pop_back(); ClosePopupsTo(level); return false; }
    const Vec2 spacing = ToVec(m_style.ItemSpacing);
    BeginWindow(name.c_str(), windowId, modal ? Window::Role::Modal : menu ? Window::Role::Menu : Window::Role::Popup, opener, open,
        flags | (modal ? 0 : GuiWindowFlags_NoTitleBar));
    m_style.ItemSpacing = ToGui(spacing);
    m_popups[level].window = m_current;
    if (open && !*open) { EndPopup(); ClosePopupsTo(level); return false; }
    return true;
}

bool Context::BeginPopup(const char* id, GuiWindowFlags flags) { return BeginPopupId(MakeId(id), nullptr, nullptr, flags, false, false); }

bool Context::BeginPopupModal(const char* name, bool* open, GuiWindowFlags flags)
{ return BeginPopupId(MakeId(name), name, open, flags, true, false); }

bool Context::BeginPopupContextItem(const char* id, GuiPopupFlags flags)
{
    const Id popup = id ? MakeId(id) : m_last.id;
    const int button = (flags & 12) == 4 ? 0 : 1;
    if (m_mouseReleased[button] && IsItemHovered(GuiHoveredFlags_AllowWhenBlockedByPopup))
        OpenPopupId(popup, Popup::Place::Mouse, {}, 0.f, false);
    return BeginPopupId(popup, nullptr, nullptr, 0, false, false);
}

bool Context::BeginPopupContextWindow(const char* id, GuiPopupFlags flags)
{
    const Id popup = MakeId(id ? id : "window_context");
    const int button = (flags & 12) == 4 ? 0 : 1;
    if (m_mouseReleased[button] && IsWindowHovered(GuiHoveredFlags_AllowWhenBlockedByPopup) &&
        !((flags & GuiPopupFlags_NoOpenOverItems) && IsAnyItemHovered()))
        OpenPopupId(popup, Popup::Place::Mouse, {}, 0.f, false);
    return BeginPopupId(popup, nullptr, nullptr, 0, false, false);
}

void Context::EndPopup()
{
    if (m_popupStack.empty()) return;
    End();
    m_popupStack.pop_back();
}

void Context::CloseCurrentPopup()
{
    if (m_popupStack.empty()) return;
    size_t level = m_popupStack.back();
    // A choice in a submenu closes the whole menu.
    while (level > 0 && level < m_popups.size() && m_popups[level].menu) --level;
    ClosePopupsTo(level);
}

bool Context::IsPopupOpen(const char* id, GuiPopupFlags flags)
{
    if (flags & GuiPopupFlags_AnyPopupId)
        return flags & GuiPopupFlags_AnyPopupLevel ? !m_popups.empty() : m_popups.size() > m_popupStack.size();
    const Id wanted = MakeId(id);
    if (flags & GuiPopupFlags_AnyPopupLevel)
        return std::any_of(m_popups.begin(), m_popups.end(), [&](const Popup& popup) { return popup.id == wanted; });
    return m_popups.size() > m_popupStack.size() && m_popups[m_popupStack.size()].id == wanted;
}

bool Context::BeginTooltip()
{
    const std::string name = "##tooltip_" + std::to_string(m_tooltips++);
    BeginWindow(name.c_str(), Hash(name, 0), Window::Role::Tooltip, m_current, nullptr,
        GuiWindowFlags_NoTitleBar | GuiWindowFlags_NoInputs | GuiWindowFlags_NoScrollbar | GuiWindowFlags_AlwaysAutoResize);
    return true;
}

void Context::EndTooltip() { End(); }

void Context::SetTooltip(const char* text)
{
    // The last one of a frame wins.
    if (m_tooltips > 0)
        if (Window* before = FindById(Hash("##tooltip_" + std::to_string(m_tooltips - 1), 0)); before && before->lastFrame == m_frame)
            before->hidden = true;
    BeginTooltip();
    const float widest = 420.f * m_scale;
    const float width = WrapLines(text, widest, [&](std::string_view line, float)
        { Text(TextKind::Normal, {}, line.data(), line.data() + line.size()); });
    (void)width;
    EndTooltip();
}

void Context::SetItemTooltip(const char* text)
{
    DescribeItem(text);
    if (IsItemHovered(GuiHoveredFlags_DelayShort | GuiHoveredFlags_AllowWhenDisabled)) SetTooltip(text);
}

// ---- Drag and drop ----
bool Context::BeginDragDropSource(GuiDragDropFlags flags)
{
    Id source = m_last.id;
    if (!source || m_activeId != source)
    {
        if (!(flags & GuiDragDropFlags_SourceAllowNullID)) { if (!source || m_drag.source != source) return false; }
        else
        {
            // An item without an ID, or a group: its place tells it apart.
            char place[48];
            std::snprintf(place, sizeof(place), "##drag%.0f,%.0f", m_last.rect.x0, m_last.rect.y0);
            const Id own = Hash(place, m_current->id);
            if (m_drag.active && (m_drag.source == own || m_drag.source == source)) source = m_drag.source;
            else
            {
                if (m_mouseClicked[0] && !m_activeId && IsItemHovered(0)) m_dragCandidate = own;
                if (m_dragCandidate != own || !m_mouseDown[0]) return false;
                source = own;
            }
        }
    }
    if (!m_mouseDown[0] && !(m_drag.active && m_drag.source == source)) return false;
    if (!m_drag.active)
    {
        if (!IsMouseDragging(0, -1.f)) return false;
        m_drag = {};
        m_drag.active = true;
        m_drag.source = source;
    }
    else if (m_drag.source != source) return false;
    m_drag.tooltip = !(flags & GuiDragDropFlags_SourceNoPreviewTooltip);
    if (m_drag.tooltip) BeginTooltip();
    m_drag.sourceOpen = true;
    return true;
}

void Context::SetDragDropPayload(const char* type, const void* data, size_t size)
{
    m_drag.type = type;
    const auto* bytes = static_cast<const uint8_t*>(data);
    m_drag.data.assign(bytes, bytes + size);
}

void Context::EndDragDropSource()
{
    if (m_drag.tooltip) EndTooltip();
    m_drag.sourceOpen = false;
}

bool Context::BeginDragDropTarget()
{
    if (!m_drag.active || m_drag.sourceOpen || !m_hoveredWindow || m_hoveredWindow->root != m_current->root) return false;
    const Rect visible = m_last.rect.Intersected(m_last.clip);
    if (!visible.Contains(m_mouse) || (m_last.id && m_last.id == m_drag.source) || PopupBlocks(m_current)) return false;
    m_drag.target = m_last.rect;
    m_drag.targetIsWindow = false;
    return true;
}

bool Context::BeginWindowDropTarget(const char*)
{
    // Where an item of the window took the payload, the window does not.
    if (!m_drag.active || !m_hoveredWindow || m_hoveredWindow->root != m_current->root || m_drag.acceptedFrame == m_frame) return false;
    if (!m_current->rect.Contains(m_mouse) || PopupBlocks(m_current)) return false;
    m_drag.target = m_current->rect;
    m_drag.targetIsWindow = true;
    return true;
}

const GuiPayload* Context::AcceptDragDropPayload(const char* type, GuiDragDropFlags flags)
{
    if (!m_drag.active || (type && m_drag.type != type)) return nullptr;
    m_drag.acceptedFrame = m_frame;
    const bool delivery = !m_mouseDown[0];
    if (!(flags & GuiDragDropFlags_AcceptNoDrawDefaultRect))
        m_foreground.BoxStroke(m_drag.target.Expanded(2.f), m_colors[GuiCol_DragDropTarget], m_theme.radius, 2.f);
    if (!delivery && !(flags & GuiDragDropFlags_AcceptBeforeDelivery)) return nullptr;
    m_payload = { m_drag.data.data(), static_cast<int>(m_drag.data.size()), delivery };
    return &m_payload;
}

void Context::EndDragDropTarget() {}

// ---- Automation ----
std::vector<WindowInfo> Context::Windows() const
{
    std::vector<WindowInfo> result;
    const auto describe = [&](const Window& window, bool front)
    {
        using Role = Window::Role;
        WindowInfo info;
        info.name = window.name;
        info.id = window.id;
        info.dock = window.dock;
        info.host = window.dock && window.host ? window.host->id : 0;
        info.rect = window.rect;
        info.front = front;
        info.focused = m_focused && m_focused->root == &window;
        if (window.apart) info.surface = OnSurfaceOf(window).id;
        if (window.role == Role::Bar)
            info.kind = window.name == "##MainMenuBar" ? WindowInfo::Kind::MenuBar : window.name == "##DockHost" ? WindowInfo::Kind::DockHost
                : WindowInfo::Kind::Window;
        else info.kind = window.role == Role::Tooltip
            ? WindowInfo::Kind::Tooltip : window.role == Role::Menu ? WindowInfo::Kind::Menu : window.role == Role::Popup ||
            window.role == Role::Modal ? WindowInfo::Kind::Popup : IsFrame(window.id) ? WindowInfo::Kind::DockHost : WindowInfo::Kind::Window;
        result.push_back(std::move(info));
    };
    for (const Window* window : m_begunOrder)
        if (window->root == window && window->hidden && window->dock) describe(*window, false);
    for (const Window* window : m_drawn) describe(*window, true);
    return result;
}

std::string Context::WindowUnderMouse() const { return m_hoveredWindow ? m_hoveredWindow->root->name : std::string(); }

void Context::ScrollTo(Id owner, const Rect& rect)
{
    const auto scrollTabs = [&](TabStrip& strip, const Rect& tabs)
    {
        if (strip.hidden > 0.f && rect.Center().y > tabs.y0 && rect.Center().y < tabs.y1)
            strip.scroll = std::clamp(strip.scroll + rect.Center().x - tabs.Center().x, 0.f, strip.hidden);
    };
    for (auto& [id, bar] : m_tabBars) if (bar->window == owner && bar->lastFrame == m_frame) scrollTabs(bar->strip, bar->rect);
    if (owner == Hash("##DockHost", 0) || IsFrame(owner))
        for (auto& [id, node] : m_nodes)
            if (rect.Center().x > node.rect.x0 && rect.Center().x < node.rect.x1 + node.strip.hidden) scrollTabs(node.strip, node.tabs);
    for (Window* window = FindById(owner); window; window = window->role == Window::Role::Child ? window->parent : nullptr)
    {
        // `rect` was recorded at the scroll position shown now.
        const Vec2 limit = window->ScrollLimit();
        const Vec2 middle = window->inner.Center();
        if (rect.y0 < window->inner.y0 || rect.y1 > window->inner.y1)
            window->scrollGoal.y = std::clamp(window->shownScroll.y + rect.Center().y - middle.y, 0.f, limit.y);
        if (rect.x0 < window->inner.x0 || rect.x1 > window->inner.x1)
            window->scrollGoal.x = std::clamp(window->shownScroll.x + rect.Center().x - middle.x, 0.f, limit.x);
        window->scroll = window->scrollGoal;
    }
    m_wantFrame = true;
}

bool Context::ScrollBy(Id owner, float lines)
{
    Window* window = FindById(owner);
    if (!window) return false;
    const float limit = window->ScrollLimit().y;
    if (limit <= 0.f) return false;
    window->scrollGoal.y = window->scroll.y = std::clamp(window->scrollGoal.y + lines * m_lineHeight, 0.f, limit);
    m_wantFrame = true;
    return true;
}

void Context::StopTyping()
{
    if (m_activeId == m_edit.id) SetActive(0);
    m_edit = {};
}

void Context::PlaceWindow(const std::string& name, Vec2 position, Vec2 size)
{
    Window* window = FindById(Hash(name, 0));
    if (!window) return;
    window->position = position;
    window->placed = window->byUser = true;
    window->apart = false;
    if (size.x > 0.f && size.y > 0.f) { window->size = size; window->fitX = window->fitY = 0; }
    m_layoutDirty = m_wantFrame = true;
}
}
