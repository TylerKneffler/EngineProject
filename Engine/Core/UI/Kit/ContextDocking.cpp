#include "Core/UI/Kit/Context.h"

#include <cstdio>
#include <algorithm>
#include <cstdlib>
#include <sstream>
#include <utility>

// Docked panels and the layout file. The dock tree is a binary tree: a node is split in two, or it is a leaf with
// tabs. A leaf keeps its ID when it is split, so the windows in it need no change. The part beside the central
// leaf keeps its size in pixels when the main window changes size. A dock frame is a floating window with a tree of its own.
namespace Engine::UiKit
{
namespace
{
constexpr float SmallestPart = 60.f;

std::vector<std::string> Lines(const std::string& text)
{
    std::vector<std::string> lines;
    std::istringstream stream(text);
    for (std::string line; std::getline(stream, line);)
    {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(std::move(line));
    }
    return lines;
}

// "[Type][Name]"; the name may hold brackets itself.
bool SectionHeader(const std::string& line, std::string& type, std::string& name)
{
    if (line.size() < 4 || line.front() != '[' || line.back() != ']') return false;
    const size_t middle = line.find("][");
    if (middle == std::string::npos) return false;
    type = line.substr(1, middle - 1);
    name = line.substr(middle + 2, line.size() - middle - 3);
    return true;
}
}

// ---- The tree ----
Context::DockNode* Context::Node(Id id)
{
    const auto found = m_nodes.find(id);
    return id && found != m_nodes.end() ? &found->second : nullptr;
}

Context::DockNode& Context::NewNode()
{
    while (m_nodes.count(m_nextNode)) ++m_nextNode;
    DockNode& node = m_nodes[m_nextNode];
    node.id = m_nextNode++;
    return node;
}

Id Context::SplitNode(Id id, DockSide side, float ratio)
{
    DockNode* kept = Node(id);
    if (!kept) return 0;
    DockNode& parent = NewNode();
    DockNode& fresh = NewNode();
    kept = Node(id);
    const bool before = side == DockSide::Left || side == DockSide::Top;
    parent.horizontal = side == DockSide::Left || side == DockSide::Right;
    parent.parent = kept->parent;
    parent.first = before ? fresh.id : kept->id;
    parent.second = before ? kept->id : fresh.id;
    parent.ratio = before ? ratio : 1.f - ratio;
    parent.rect = kept->rect;
    if (DockNode* above = Node(kept->parent)) (above->first == id ? above->first : above->second) = parent.id;
    else ReplaceRoot(id, parent.id);
    kept->parent = fresh.parent = parent.id;
    return fresh.id;
}

// An empty leaf disappears; the other part takes the place of both.
void Context::CollapseNode(Id id)
{
    DockNode* node = Node(id);
    if (!node || !node->IsLeaf() || !node->windows.empty() || node->central || !node->parent) return;
    DockNode* parent = Node(node->parent);
    DockNode* other = Node(parent->first == id ? parent->second : parent->first);
    const Id parentId = parent->id;
    other->parent = parent->parent;
    if (DockNode* above = Node(parent->parent)) (above->first == parentId ? above->first : above->second) = other->id;
    else ReplaceRoot(parentId, other->id);
    m_nodes.erase(id);
    m_nodes.erase(parentId);
}

void Context::ReplaceRoot(Id before, Id after)
{
    if (m_dockRoot == before) { m_dockRoot = after; return; }
    for (DockFrame& frame : m_frames) if (frame.root == before) frame.root = after;
}

Id Context::RootOf(Id id)
{
    const DockNode* node = Node(id);
    while (node && node->parent) node = Node(node->parent);
    return node ? node->id : 0;
}

void Context::SetDock(Id windowId, Id node)
{
    if (Window* window = FindById(windowId))
    {
        window->dock = node;
        const DockFrame* frame = node ? FrameAt(node) : nullptr;
        window->host = frame ? FindById(frame->window) : nullptr;
    }
    if (const auto saved = m_savedWindows.find(windowId); saved != m_savedWindows.end()) saved->second.dock = node;
}

void Context::RemoveFromDock(Id windowId)
{
    for (auto& [id, node] : m_nodes)
    {
        const auto found = std::find(node.windows.begin(), node.windows.end(), windowId);
        if (found == node.windows.end()) continue;
        const size_t index = static_cast<size_t>(found - node.windows.begin());
        node.windows.erase(found);
        if (node.selected == windowId) node.selected = node.windows.empty() ? 0 : node.windows[std::min(index, node.windows.size() - 1)];
        SetDock(windowId, 0);
        CollapseNode(id);
        break;
    }
    SetDock(windowId, 0);
    m_layoutDirty = m_wantFrame = true;
}

void Context::DockTo(Id windowId, const std::string& name, Id target, DockSide side, float ratio)
{
    DockNode* node = Node(target);
    if (!node) return;
    const bool here = std::find(node->windows.begin(), node->windows.end(), windowId) != node->windows.end();
    if (here && (side == DockSide::Tab || node->windows.size() == 1)) { node->selected = windowId; return; }
    // Taking the window out may remove its old leaf, but never the target: that one holds another window or is split.
    RemoveFromDock(windowId);
    if (!Node(target)) target = m_dockRoot;
    if (side != DockSide::Tab) target = SplitNode(target, side, ratio);
    else while (Node(target) && !Node(target)->IsLeaf()) target = Node(target)->first;
    node = Node(target);
    if (!node) return;
    node->windows.push_back(windowId);
    node->selected = windowId;
    if (!FindById(windowId) && !m_savedWindows.count(windowId)) m_savedWindows[windowId] = {};
    if (const auto saved = m_savedWindows.find(windowId); saved != m_savedWindows.end()) saved->second.name = name;
    SetDock(windowId, target);
    m_layoutDirty = m_wantFrame = true;
}

// ---- Dock frames ----
Context::DockFrame* Context::FrameAt(Id node)
{
    const Id root = RootOf(node);
    const auto found = std::find_if(m_frames.begin(), m_frames.end(), [root](const DockFrame& frame) { return frame.root == root; });
    return root && found != m_frames.end() ? &*found : nullptr;
}

bool Context::IsFrame(Id window) const
{
    return std::any_of(m_frames.begin(), m_frames.end(), [window](const DockFrame& frame) { return frame.window == window; });
}

Context::DockFrame& Context::NewFrame(int number)
{
    const auto taken = [&](int wanted) { return std::any_of(m_frames.begin(), m_frames.end(), [wanted](const DockFrame& frame) { return frame.number == wanted; }); };
    while (number <= 0 || taken(number)) number = std::max(number, 0) + 1;
    DockFrame& frame = m_frames.emplace_back();
    frame.number = number;
    frame.window = Hash("DockFrame" + std::to_string(number), 0);
    return frame;
}

void Context::PlaceFrameWindow(DockFrame& frame, Vec2 position, Vec2 size)
{
    Window& window = GetOrCreate(("###DockFrame" + std::to_string(frame.number)).c_str(), frame.window);
    window.position = position;
    window.size = size;
    window.dock = 0;
    window.fitX = window.fitY = 0;
    window.saved = window.placed = window.byUser = true;
    frame.sized = true;
}

Id Context::MakeFrame(Window& window)
{
    DockNode& leaf = NewNode();
    leaf.windows = { window.id };
    leaf.selected = window.id;
    const Id id = leaf.id;
    DockFrame& frame = NewFrame();
    frame.root = id;
    PlaceFrameWindow(frame, window.position, window.size);
    Window* host = FindById(frame.window);
    host->apart = window.apart;
    host->scale = window.scale;
    host->lastFrame = window.lastFrame;
    // It takes the window's place among the floating ones.
    if (const auto place = std::find(m_order.begin(), m_order.end(), &window); place != m_order.end()) *place = host;
    else m_order.push_back(host);
    if (!m_savedWindows.count(window.id)) m_savedWindows[window.id] = { window.position, window.size, 0, window.name };
    SetDock(window.id, id);
    return id;
}

std::vector<Id> Context::WindowsIn(Id id)
{
    const DockNode* node = Node(id);
    if (!node) return {};
    if (node->IsLeaf()) return node->windows;
    const Id second = node->second;
    std::vector<Id> windows = WindowsIn(node->first);
    const std::vector<Id> others = WindowsIn(second);
    windows.insert(windows.end(), others.begin(), others.end());
    return windows;
}

void Context::UpdateFrames()
{
    for (size_t index = m_frames.size(); index-- > 0;)
    {
        const DockFrame frame = m_frames[index];
        const std::vector<Id> windows = WindowsIn(frame.root);
        if (windows.size() > 1) continue;
        Window* host = FindById(frame.window);
        if (!windows.empty())
        {
            // The last panel floats by itself where the frame was.
            const Id last = windows.front();
            const Vec2 position = host ? host->position : frame.position, size = host ? host->size : frame.size;
            SetDock(last, 0);
            if (Window* window = FindById(last))
            {
                window->position = position;
                window->size = size;
                window->fitX = window->fitY = 0;
                window->placed = window->byUser = true;
                window->apart = host && host->apart;
                m_order.erase(std::remove(m_order.begin(), m_order.end(), window), m_order.end());
                if (const auto place = std::find(m_order.begin(), m_order.end(), host); host && place != m_order.end()) *place = window;
            }
            if (const auto saved = m_savedWindows.find(last); saved != m_savedWindows.end())
            {
                saved->second.position = position;
                saved->second.size = size;
            }
        }
        // An empty tree is one leaf; with one panel left all other leaves have collapsed.
        m_nodes.erase(frame.root);
        if (host)
        {
            if (m_moving == host) { m_moving = nullptr; SetActive(0); }
            m_order.erase(std::remove(m_order.begin(), m_order.end(), host), m_order.end());
            m_drawn.erase(std::remove(m_drawn.begin(), m_drawn.end(), host), m_drawn.end());
        }
        m_frames.erase(m_frames.begin() + static_cast<ptrdiff_t>(index));
        m_layoutDirty = m_wantFrame = true;
    }
}

void Context::DrawFrames()
{
    for (size_t index = 0; index < m_frames.size(); ++index)
    {
        const Id root = m_frames[index].root, id = m_frames[index].window;
        if (!UpdateNodeVisibility(root)) continue;
        if (!m_frames[index].sized)
        {
            PlaceFrameWindow(m_frames[index], m_frames[index].position, m_frames[index].size);
            FindById(id)->scale = 1.f;          // the file's sizes are without scaling
        }
        std::string title;
        bool closable = false;
        for (const Id panel : WindowsIn(root))
            if (const Window* window = FindById(panel); window && window->lastFrame >= m_frame - 1)
            {
                title += (title.empty() ? "" : ", ") + std::string(Visible(window->name.c_str()));
                closable = closable || window->begunOpen;
            }
        title += "###DockFrame" + std::to_string(m_frames[index].number);
        bool open = true;
        const NextWindow next = std::exchange(m_next, {});
        BeginWindow(title.c_str(), id, Window::Role::Window, nullptr, closable ? &open : nullptr,
            GuiWindowFlags_NoScrollbar | GuiWindowFlags_NoScrollWithMouse | GuiWindowFlags_NoDocking | GuiWindowFlags_NoFocusOnAppearing);
        Window& host = *FindById(id);
        host.begunOpen = nullptr;
        const float gap = m_theme.dockGap;
        const Rect area{ host.rect.x0 + gap, host.title.y1 + gap, host.rect.x1 - gap, host.rect.y1 - gap };
        if (area.Width() > 8.f && area.Height() > 8.f) LayoutNode(root, area);
        // The panels' corners show what is between them.
        Draw().Box({ host.rect.x0, host.title.y1, host.rect.x1, host.rect.y1 }, m_colors[GuiCol_DockingEmptyBg],
            host.apart ? 0.f : m_theme.panelRadius, CornersBottom);
        DrawNode(root);
        End();
        m_next = next;
        if (open) continue;
        for (const Id panel : WindowsIn(root))
            if (Window* window = FindById(panel); window && window->begunOpen) window->closing = true;
        m_wantFrame = true;
    }
}

// A whole frame goes into another place: its tree beside the target, or all its panels as tabs.
void Context::DockFrameTo(Id frameRoot, Id target, DockSide side, float ratio)
{
    DockFrame* frame = FrameAt(frameRoot);
    if (!frame || !Node(target) || RootOf(target) == frame->root) return;
    if (side == DockSide::Tab)
    {
        const std::vector<Id> windows = WindowsIn(frame->root);
        for (const Id id : windows)
        {
            const Window* window = FindById(id);
            const auto saved = m_savedWindows.find(id);
            DockTo(id, window ? window->name : saved != m_savedWindows.end() ? saved->second.name : std::string(), target, side, ratio);
        }
        return;
    }
    const Id root = frame->root, windowId = frame->window;
    const Id place = SplitNode(target, side, ratio);
    DockNode* fresh = Node(place);
    if (!fresh) return;
    DockNode* parent = Node(fresh->parent);
    (parent->first == place ? parent->first : parent->second) = root;
    Node(root)->parent = parent->id;
    m_nodes.erase(place);
    m_frames.erase(std::find_if(m_frames.begin(), m_frames.end(), [windowId](const DockFrame& candidate) { return candidate.window == windowId; }));
    if (Window* host = FindById(windowId))
    {
        if (m_moving == host) { m_moving = nullptr; SetActive(0); }
        m_order.erase(std::remove(m_order.begin(), m_order.end(), host), m_order.end());
        m_drawn.erase(std::remove(m_drawn.begin(), m_drawn.end(), host), m_drawn.end());
    }
    std::vector<std::pair<Id, Id>> leaves;
    for (const auto& [id, node] : m_nodes)
        if (RootOf(id) == RootOf(root)) for (const Id window : node.windows) leaves.push_back({ window, id });
    for (const auto& [window, leaf] : leaves) SetDock(window, leaf);
    m_layoutDirty = m_wantFrame = true;
}

Id Context::FindNodeOf(const std::string& name)
{
    const Id window = Hash(name, 0);
    for (const auto& [id, node] : m_nodes)
        if (std::find(node.windows.begin(), node.windows.end(), window) != node.windows.end()) return id;
    return 0;
}

Id Context::CentralNode()
{
    for (const auto& [id, node] : m_nodes) if (node.central) return id;
    return 0;
}

bool Context::HoldsCentral(Id id)
{
    const DockNode* node = Node(id);
    return node && (node->IsLeaf() ? node->central : HoldsCentral(node->first) || HoldsCentral(node->second));
}

// Leaves whose windows are all closed take no room.
bool Context::UpdateNodeVisibility(Id id)
{
    DockNode* node = Node(id);
    if (!node) return false;
    if (!node->IsLeaf())
    {
        const bool first = UpdateNodeVisibility(node->first), second = UpdateNodeVisibility(node->second);
        return node->visible = first || second;
    }
    Id shown = 0;
    bool selected = false;
    for (const Id window : node->windows)
    {
        const Window* found = FindById(window);
        if (!found || found->lastFrame < m_frame - 1) continue;
        if (!shown) shown = window;
        selected = selected || window == node->selected;
    }
    // Before the panels exist, at startup, the saved choice is kept.
    if (!selected && shown && m_frame > 10) node->selected = shown;
    return node->visible = shown || node->central;
}

void Context::LayoutNode(Id id, const Rect& rect)
{
    DockNode& node = *Node(id);
    node.rect = rect;
    if (node.IsLeaf()) return;
    DockNode& first = *Node(node.first);
    DockNode& second = *Node(node.second);
    if (!first.visible || !second.visible)
    {
        LayoutNode((first.visible ? first : second).id, rect);
        return;
    }
    const float gap = m_theme.dockGap, whole = std::max((node.horizontal ? rect.Width() : rect.Height()) - gap, 2.f);
    const bool keepFirst = HoldsCentral(node.second), keepSecond = !keepFirst && HoldsCentral(node.first);
    float part = whole * node.ratio;
    if (keepFirst || keepSecond)
    {
        if (node.pixels <= 0.f) node.pixels = (keepFirst ? part : whole - part) / m_scale;
        const float side = std::min(node.pixels * m_scale, whole * .8f);
        part = keepFirst ? side : whole - side;
    }
    const float least = std::min(SmallestPart * m_scale, whole * .5f);
    part = std::round(std::clamp(part, least, whole - least));
    if (node.horizontal)
    {
        LayoutNode(first.id, { rect.x0, rect.y0, rect.x0 + part, rect.y1 });
        LayoutNode(second.id, { rect.x0 + part + gap, rect.y0, rect.x1, rect.y1 });
    }
    else
    {
        LayoutNode(first.id, { rect.x0, rect.y0, rect.x1, rect.y0 + part });
        LayoutNode(second.id, { rect.x0, rect.y0 + part + gap, rect.x1, rect.y1 });
    }
}

void Context::DrawNode(Id id)
{
    DockNode& node = *Node(id);
    if (!node.visible) return;
    if (!node.IsLeaf())
    {
        const Id first = node.first, second = node.second;
        if (Node(first)->visible && Node(second)->visible) DrawSplitter(node);
        DrawNode(first);
        DrawNode(second);
        return;
    }
    const Rect& rect = node.rect;
    const float radius = m_theme.panelRadius, height = m_theme.titleHeight;
    std::vector<Window*> tabs;
    for (const Id window : node.windows)
        if (Window* found = FindById(window); found && found->lastFrame >= m_frame - 1) tabs.push_back(found);
    if (tabs.empty())
    {
        Draw().Box(rect, Lerp(m_colors[GuiCol_DockingEmptyBg], m_colors[GuiCol_WindowBg], .4f), radius);
        return;
    }
    Draw().Box(rect, m_colors[GuiCol_WindowBg], radius);
    const Rect strip{ rect.x0, rect.y0, rect.x1, rect.y0 + height };
    Draw().Box(strip, m_colors[GuiCol_TitleBg], radius, CornersTop);
    Draw().Box({ strip.x0, strip.y1 - 1.f, strip.x1, strip.y1 }, m_colors[GuiCol_Border]);

    std::vector<std::pair<Id, float>> widths;
    for (const Window* tab : tabs) widths.push_back({ tab->id, TabWidth(Visible(tab->name.c_str()), tab->begunOpen != nullptr) });
    node.tabs = { strip.x0 + radius, strip.y0, strip.x1 - radius, strip.y1 };
    FitTabs(node.strip, widths, node.selected, node.tabs);
    float x = node.tabs.x0 - node.strip.scroll;
    Draw().PushClip(node.tabs);
    Window* undock = nullptr;
    size_t moveFrom = 0, moveTo = 0;
    for (size_t index = 0; index < tabs.size(); ++index)
    {
        Window& window = *tabs[index];
        const std::string_view text = Visible(window.name.c_str());
        const bool selected = node.selected == window.id;
        const float width = std::min(widths[index].second, node.strip.cap);
        const Rect tab{ x, strip.y0 + 3.f * m_scale, x + width, strip.y1 };
        x += width + 2.f;
        const Id tabId = Hash("##tab", window.id);
        bool pressed = false;
        const bool focused = m_focused && m_focused->root == &window;
        const bool closed = DrawTab(tab, tabId, text, selected, focused, window.begunOpen != nullptr, pressed);
        Record(WidgetKind::Tab, window.name.c_str(), {}, selected);
        if (closed) { window.closing = true; m_wantFrame = true; }
        if (pressed)
        {
            node.selected = window.id;
            Focus(&window);
            window.grab = { m_mouse.x - tab.x0, m_mouse.y - tab.y0 };
            m_layoutDirty = m_wantFrame = true;
        }
        if (m_activeId != tabId || pressed) continue;
        // Along the strip a tab changes places with its neighbours; pulled away from it, the window floats.
        if (m_mouse.y < strip.y0 - 14.f * m_scale || m_mouse.y > strip.y1 + 14.f * m_scale || m_mouse.x < strip.x0 - 30.f * m_scale ||
            m_mouse.x > strip.x1 + 30.f * m_scale)
            undock = &window;
        else if (index + 1 < tabs.size() && m_mouse.x > tab.x1 + 4.f) { moveFrom = index; moveTo = index + 1; }
        else if (index > 0 && m_mouse.x < tab.x0 - 4.f) { moveFrom = index; moveTo = index - 1; }
    }
    FadeTabs(node.strip, node.tabs, m_colors[GuiCol_TitleBg]);
    Draw().PopClip();
    if (moveFrom != moveTo)
    {
        const auto a = std::find(node.windows.begin(), node.windows.end(), tabs[moveFrom]->id);
        const auto b = std::find(node.windows.begin(), node.windows.end(), tabs[moveTo]->id);
        std::iter_swap(a, b);
        m_layoutDirty = m_wantFrame = true;
    }
    if (undock)
    {
        Window& window = *undock;
        const Vec2 size{ std::max(rect.Width() * .9f, 220.f * m_scale), std::max(rect.Height() * .9f, 160.f * m_scale) };
        m_undock = { window.id, { std::min(size.x, m_surface.x * .7f), std::min(size.y, m_surface.y * .7f) } };
    }
}

void Context::DrawSplitter(DockNode& node)
{
    const Rect& a = Node(node.first)->rect;
    const Rect& b = Node(node.second)->rect;
    const float grow = 1.5f * m_scale;
    const Rect gap = node.horizontal ? Rect{ a.x1, node.rect.y0, b.x0, node.rect.y1 } : Rect{ node.rect.x0, a.y1, node.rect.x1, b.y0 };
    const Rect grip = node.horizontal ? Rect{ gap.x0 - grow, gap.y0, gap.x1 + grow, gap.y1 } : Rect{ gap.x0, gap.y0 - grow, gap.x1, gap.y1 + grow };
    const Id id = Hash("##splitter" + std::to_string(node.id), 0);
    const ButtonState state = ButtonBehavior(grip, id, 1, true);
    if (const float glow = Animate(id, state.hovered || state.held, 14.f); glow > 0.f)
        Draw().Box(gap.Expanded(-1.f), m_colors[GuiCol_SeparatorActive].Faded(glow), 2.f);
    if (state.hovered || state.held) m_cursor = node.horizontal ? GuiMouseCursor_ResizeEW : GuiMouseCursor_ResizeNS;
    const float start = node.horizontal ? node.rect.x0 : node.rect.y0;
    const float whole = (node.horizontal ? node.rect.Width() : node.rect.Height()) - m_theme.dockGap;
    const float mouse = node.horizontal ? m_mouse.x : m_mouse.y;
    if (state.pressed) m_activeOffset.x = (node.horizontal ? gap.x0 : gap.y0) - mouse;
    if (!state.held || state.pressed || whole < 2.f) return;
    const float least = std::min(SmallestPart * m_scale, whole * .5f);
    const float part = std::clamp(mouse + m_activeOffset.x - start, least, whole - least);
    node.ratio = part / whole;
    if (HoldsCentral(node.second)) node.pixels = part / m_scale;
    else if (HoldsCentral(node.first)) node.pixels = (whole - part) / m_scale;
    m_layoutDirty = true;
}

void Context::DockSpace()
{
    if (m_dockUsed) return;
    m_dockUsed = true;
    if (!Node(m_dockRoot))
    {
        m_nodes.clear();
        if (!defaultLayout.empty()) ReadLayout(defaultLayout, false);
        // Open documents go to the middle, behind what the default shows there.
        const Id center = CentralNode();
        const Id front = center ? Node(center)->selected : 0;
        for (const std::string& name : std::exchange(m_homeless, {}))
            if (center && !FindNodeOf(name)) DockTo(Hash(name, 0), name, center, DockSide::Tab, .5f);
        if (front) Node(center)->selected = front;
        if (!Node(m_dockRoot))
        {
            DockNode& root = NewNode();
            root.central = true;
            m_dockRoot = root.id;
        }
    }
    UpdateFrames();
    const float gap = m_theme.dockGap;
    m_dockArea = { gap, m_barTop, m_surface.x - gap, m_surface.y - gap };
    UpdateNodeVisibility(m_dockRoot);
    if (m_dockArea.Width() > 8.f && m_dockArea.Height() > 8.f) LayoutNode(m_dockRoot, m_dockArea);

    // One region below all panels, for the tabs and the gaps between the panels.
    Window& host = GetOrCreate("##DockHost", Hash("##DockHost", 0));
    host.position = { 0.f, m_barTop };
    host.size = { m_surface.x, std::max(m_surface.y - m_barTop, 0.f) };
    const NextWindow next = m_next;
    BeginWindow("##DockHost", host.id, Window::Role::Bar, nullptr, nullptr,
        GuiWindowFlags_NoBackground | GuiWindowFlags_NoScrollbar | GuiWindowFlags_NoScrollWithMouse);
    DrawNode(m_dockRoot);
    End();
    m_next = next;
    DrawFrames();
    if (m_undock.first)
    {
        // The window keeps its place under the mouse and is dragged on by its title bar.
        Window* window = FindById(m_undock.first);
        SetActive(0);
        RemoveFromDock(m_undock.first);
        window->size = m_undock.second;
        window->grab = { std::min(window->grab.x + 8.f, window->size.x * .8f), m_theme.titleHeight * .5f };
        window->position = m_mouse - window->grab;
        window->placed = window->byUser = true;
        window->fitX = window->fitY = 0;
        BringToFront(window);
        m_moving = window;
        SetActive(Hash("##move", window->id));
        m_undock = {};
    }
}

// Where a dragged window would go: a cross in the panel under the mouse, and one arrow at each edge of the whole area. The
// panel is one of the main dock space, or of the floating window that lies above it there.
void Context::UpdateDockDrag()
{
    const bool frameMoves = m_moving && IsFrame(m_moving->id);
    if (!m_moving || !m_dockUsed || (m_moving->flags & GuiWindowFlags_NoMove) || m_moving->dock || m_moving->role != Window::Role::Window ||
        (!frameMoves && (m_moving->flags & GuiWindowFlags_NoDocking))) return;
    if (m_io.MouseDragMaxDistanceSqr[0] < 100.f) return;
    Window* over = nullptr;
    for (auto entry = m_drawn.rbegin(); entry != m_drawn.rend() && !over; ++entry)
    {
        const Window& below = OnSurfaceOf(**entry);
        if (below.role != Window::Role::Window || below.dock || &below == m_moving || !below.rect.Contains(m_mouse) ||
            (below.flags & GuiWindowFlags_NoMove)) continue;
        over = FindById(below.id);
    }
    DockFrame* frame = nullptr;
    for (DockFrame& candidate : m_frames) if (over && candidate.window == over->id) frame = &candidate;
    if (over && !frame && (over->flags & (GuiWindowFlags_NoDocking | GuiWindowFlags_NoResize | GuiWindowFlags_AlwaysAutoResize))) return;
    if (!over && !m_dockArea.Contains(m_mouse)) return;
    const Id tree = frame ? frame->root : over ? 0 : m_dockRoot;
    const Rect whole = over ? Rect{ over->rect.x0, over->title.y1, over->rect.x1, over->rect.y1 } : m_dockArea;
    Id target = 0;
    DockSide side = DockSide::Tab;
    bool chosen = false;
    Rect preview;
    const float cell = 34.f * m_scale, step = cell + 4.f * m_scale;
    const auto part = [](const Rect& rect, DockSide where, float share)
    {
        Rect result = rect;
        if (where == DockSide::Left) result.x1 = Lerp(rect.x0, rect.x1, share);
        if (where == DockSide::Right) result.x0 = Lerp(rect.x1, rect.x0, share);
        if (where == DockSide::Top) result.y1 = Lerp(rect.y0, rect.y1, share);
        if (where == DockSide::Bottom) result.y0 = Lerp(rect.y1, rect.y0, share);
        return result;
    };
    struct Guide { Rect rect; Id node; DockSide side; Rect panel; float share; };
    std::vector<Guide> guides;
    const auto around = [&](Vec2 center) { return Rect{ center.x - cell * .5f, center.y - cell * .5f, center.x + cell * .5f, center.y + cell * .5f }; };
    const auto cross = [&](Id id, const Rect& rect)
    {
        const Vec2 center = rect.Center();
        guides.push_back({ around(center), id, DockSide::Tab, rect, 1.f });
        guides.push_back({ around(center + Vec2{ -step, 0.f }), id, DockSide::Left, rect, .5f });
        guides.push_back({ around(center + Vec2{ step, 0.f }), id, DockSide::Right, rect, .5f });
        guides.push_back({ around(center + Vec2{ 0.f, -step }), id, DockSide::Top, rect, .5f });
        guides.push_back({ around(center + Vec2{ 0.f, step }), id, DockSide::Bottom, rect, .5f });
        // Its tab strip takes the window as well.
        if (m_mouse.y < rect.y0 + m_theme.titleHeight) { target = id; chosen = true; preview = rect; }
    };
    if (over && !frame) cross(0, over->rect);
    for (const auto& [id, node] : m_nodes)
        if (node.IsLeaf() && node.visible && node.rect.Contains(m_mouse) && tree && RootOf(id) == tree) cross(id, node.rect);
    if (DockNode* root = Node(tree); root && !root->IsLeaf())
    {
        const Vec2 center = whole.Center();
        const float inset = cell * .5f + 10.f * m_scale;
        guides.push_back({ around({ whole.x0 + inset, center.y }), tree, DockSide::Left, whole, .22f });
        guides.push_back({ around({ whole.x1 - inset, center.y }), tree, DockSide::Right, whole, .22f });
        guides.push_back({ around({ center.x, whole.y0 + inset }), tree, DockSide::Top, whole, .22f });
        guides.push_back({ around({ center.x, whole.y1 - inset }), tree, DockSide::Bottom, whole, .22f });
    }
    float share = .5f;
    size_t lit = guides.size();
    for (size_t index = 0; index < guides.size(); ++index)
        if (guides[index].rect.Contains(m_mouse))
        {
            target = guides[index].node;
            side = guides[index].side;
            share = guides[index].share;
            preview = part(guides[index].panel, side, share);
            chosen = true;
            lit = index;
        }
    if (chosen)
    {
        m_foreground.Box(preview, m_colors[GuiCol_DockingPreview], m_theme.panelRadius);
        m_foreground.BoxStroke(preview, m_theme.accent, m_theme.panelRadius, 2.f);
    }
    for (size_t index = 0; index < guides.size(); ++index)
    {
        const Guide& guide = guides[index];
        const bool chosenOne = index == lit;
        m_foreground.Shadow(guide.rect, m_theme.shadow, m_theme.radius, 8.f * m_scale, { 0.f, 2.f });
        m_foreground.Box(guide.rect, chosenOne ? m_theme.accent : m_theme.panelRaised, m_theme.radius);
        m_foreground.BoxStroke(guide.rect, chosenOne ? m_theme.accentHover : m_theme.borderStrong, m_theme.radius);
        // A little panel with the part that the window would fill.
        const Rect icon = guide.rect.Expanded(-8.f * m_scale);
        const Color ink = chosenOne ? m_theme.textOnAccent : m_theme.textDim;
        m_foreground.BoxStroke(icon, ink, 2.f * m_scale, 1.2f * m_scale);
        m_foreground.Box(part(icon, guide.side, .45f), ink.Faded(guide.side == DockSide::Tab ? .45f : 1.f), 2.f * m_scale);
    }
    if (!chosen || m_mouseDown[0]) return;
    Window& moved = *m_moving;
    if (!target) target = MakeFrame(*over);
    if (!frameMoves) DockTo(moved.id, moved.name, target, side, share);
    else
    {
        const auto own = std::find_if(m_frames.begin(), m_frames.end(), [&](const DockFrame& candidate) { return candidate.window == moved.id; });
        if (own != m_frames.end()) DockFrameTo(own->root, target, side, share);
    }
}

void Context::DockWindowToArea(const char* title, int area)
{
    // Only for a window without a place of its own: a floating one stays where its user left it.
    const Id id = Hash(title, 0);
    if (area <= 0 || area > 4 || m_savedWindows.count(id) || FindNodeOf(title)) return;
    Id target = 0;
    for (const std::string& anchor : areaAnchors[static_cast<size_t>(area)])
        if ((target = FindNodeOf(anchor)) != 0) break;
    if (!Node(m_dockRoot)) return;
    static constexpr DockSide sides[] = { DockSide::Tab, DockSide::Tab, DockSide::Left, DockSide::Right, DockSide::Bottom };
    if (target) DockTo(id, title, target, DockSide::Tab, .5f);
    else if (area == 1) DockTo(id, title, CentralNode() ? CentralNode() : m_dockRoot, DockSide::Tab, .5f);
    else DockTo(id, title, area == 4 && CentralNode() ? CentralNode() : m_dockRoot, sides[area], area == 4 ? .3f : .22f);
    if (m_frame > 10) SetWindowFocus(title);
}

// ---- For automation ----
bool Context::Dock(const std::string& name, const std::string& target, DockSide side, float ratio, std::string& error)
{
    const Id id = Hash(name, 0);
    if (!FindById(id) && !m_savedWindows.count(id)) { error = "There is no window '" + name + "'."; return false; }
    Id node = m_dockRoot;
    if (!target.empty())
    {
        node = FindNodeOf(target);
        Window* floating = node ? nullptr : FindById(Hash(target, 0));
        if (floating && floating->role == Window::Role::Window && floating->lastFrame >= m_frame - 1 &&
            !(floating->flags & (GuiWindowFlags_NoDocking | GuiWindowFlags_NoMove))) node = MakeFrame(*floating);
        if (!node) { error = "The window '" + target + "' is not open, or takes no panels."; return false; }
    }
    else if (side == DockSide::Tab) node = CentralNode();
    if (!Node(node)) { error = "The dock area has not been drawn yet."; return false; }
    DockTo(id, name, node, side, ratio > 0.f && ratio < 1.f ? ratio : .3f);
    return true;
}

void Context::Undock(const std::string& name)
{
    Window* window = FindById(Hash(name, 0));
    if (!window || !window->dock) return;
    const Rect rect = window->rect;
    RemoveFromDock(window->id);
    window->position = { rect.x0 + 30.f, rect.y0 + 30.f };
    window->size = { std::max(rect.Width() * .8f, 200.f), std::max(rect.Height() * .8f, 140.f) };
    window->placed = true;
    window->byUser = window->byUser || window->apart;       // it stays on the other screen
    window->fitX = window->fitY = 0;
    BringToFront(window);
}

// ---- The layout file ----
void Context::WriteNode(std::string& text, Id id) const
{
    const DockNode& node = m_nodes.at(id);
    char line[160];
    if (!node.IsLeaf())
    {
        std::snprintf(line, sizeof(line), "split %u %u %s %.4f %.1f\n", node.id, node.parent, node.horizontal ? "h" : "v", node.ratio, node.pixels);
        text += line;
        WriteNode(text, node.first);
        WriteNode(text, node.second);
        return;
    }
    std::snprintf(line, sizeof(line), "leaf %u %u%s\n", node.id, node.parent, node.central ? " central" : "");
    text += line;
    for (const Id window : node.windows)
    {
        const auto found = m_windows.find(window);
        const auto saved = m_savedWindows.find(window);
        const std::string& name = found != m_windows.end() ? found->second->name : saved != m_savedWindows.end() ? saved->second.name : std::string();
        if (!name.empty()) text += (window == node.selected ? "selected " : "tab ") + name + "\n";
    }
}

std::string Context::SaveLayout() const
{
    std::string text = "; Window layout of the engine's own UI\n";
    if (m_nodes.count(m_dockRoot))
    {
        text += "\n[Dock][Main]\n";
        WriteNode(text, m_dockRoot);
    }
    for (const DockFrame& frame : m_frames)
    {
        const auto host = m_windows.find(frame.window);
        const Rect place = host != m_windows.end() ? AtMainScale(*host->second) : Rect::FromSize(frame.position, frame.size);
        const Vec2 position = place.Min(), size{ place.Width(), place.Height() };
        char line[128];
        std::snprintf(line, sizeof(line), "\n[Dock][Frame %d]\nat %.0f %.0f %.0f %.0f\n", frame.number, position.x, position.y, size.x, size.y);
        text += line;
        WriteNode(text, frame.root);
    }
    const auto write = [&](const std::string& name, Vec2 position, Vec2 size)
    {
        if (name.empty() || name.rfind("##", 0) == 0 || size.x <= 0.f) return;
        char line[128];
        std::snprintf(line, sizeof(line), "pos=%.0f,%.0f\nsize=%.0f,%.0f\n", position.x, position.y, size.x, size.y);
        text += "\n[Window][" + name + "]\n" + line;
    };
    std::vector<std::pair<std::string, Id>> names;
    for (const auto& [id, window] : m_windows)
        if (window->role == Window::Role::Window && !window->owner && !(window->flags & (GuiWindowFlags_NoSavedSettings | GuiWindowFlags_NoMove)) && !IsFrame(id))
            names.push_back({ window->name, id });
    for (const auto& [id, saved] : m_savedWindows)
        if (!m_windows.count(id) && !IsFrame(id)) names.push_back({ saved.name, id });
    std::sort(names.begin(), names.end());
    for (const auto& [name, id] : names)
    {
        const auto window = m_windows.find(id);
        if (window != m_windows.end())
        {
            const Rect place = AtMainScale(*window->second);
            write(name, place.Min(), { place.Width(), place.Height() });
        }
        else write(name, m_savedWindows.at(id).position, m_savedWindows.at(id).size);
    }
    std::vector<std::pair<Id, std::string>> tables;
    for (const auto& [id, table] : m_tables)
    {
        if (table->columns.empty() || !table->columns.front().sized) continue;
        std::string widths;
        for (const Column& column : table->columns) widths += (widths.empty() ? "" : " ") + std::to_string(static_cast<int>(column.width));
        tables.push_back({ id, widths });
    }
    for (const auto& [id, saved] : m_savedTables)
    {
        if (m_tables.count(id)) continue;
        std::string widths;
        for (const float width : saved) widths += (widths.empty() ? "" : " ") + std::to_string(static_cast<int>(width));
        tables.push_back({ id, widths });
    }
    std::sort(tables.begin(), tables.end());
    if (!tables.empty()) text += "\n[Tables][Widths]\n";
    for (const auto& [id, widths] : tables) text += std::to_string(id) + " " + widths + "\n";
    for (const GuiSettingsSection& section : m_sections)
    {
        text += "\n[" + section.type + "][" + section.name + "]\n";
        if (section.write) section.write(text);
        if (text.back() != '\n') text += '\n';
    }
    // Of parts of the program that did not run this time.
    bool keep = false;
    for (const std::string& line : Lines(m_loadedLayout))
    {
        std::string type, name;
        if (SectionHeader(line, type, name))
        {
            keep = type != "Dock" && type != "Window" && type != "Tables" && std::none_of(m_sections.begin(), m_sections.end(),
                [&](const GuiSettingsSection& section) { return section.type == type && section.name == name; });
            if (keep) text += '\n';
        }
        if (keep && !line.empty()) text += line + '\n';
    }
    return text;
}

void Context::ReadSection(const GuiSettingsSection& section)
{
    if (section.clear) section.clear();
    bool inside = false;
    for (const std::string& line : Lines(m_loadedLayout))
    {
        std::string type, name;
        if (SectionHeader(line, type, name)) inside = type == section.type && name == section.name;
        else if (inside && !line.empty() && section.read) section.read(line.c_str());
    }
}

void Context::ReadLayout(const std::string& text, bool windows)
{
    std::string type, name;
    Id leaf = 0;
    DockFrame* frame = nullptr;             // the one that is read; null: the main dock space
    bool broken = false;
    for (const std::string& line : Lines(text))
    {
        if (line.empty() || line.front() == ';') continue;
        if (SectionHeader(line, type, name))
        {
            leaf = 0;
            frame = nullptr;
            if (type == "Dock" && name.rfind("Frame ", 0) == 0) frame = &NewFrame(std::atoi(name.c_str() + 6));
            continue;
        }
        if (type == "Dock")
        {
            std::istringstream words(line);
            std::string kind;
            words >> kind;
            Id& root = frame ? frame->root : m_dockRoot;
            if (kind == "at" && frame) words >> frame->position.x >> frame->position.y >> frame->size.x >> frame->size.y;
            if (kind == "split" || kind == "leaf")
            {
                DockNode node;
                words >> node.id >> node.parent;
                DockNode* parent = Node(node.parent);
                if (!node.id || Node(node.id) || (node.parent ? !parent || parent->second || parent->visible : root != 0)) { broken = true; break; }
                if (kind == "split")
                {
                    std::string direction;
                    words >> direction >> node.ratio >> node.pixels;
                    node.horizontal = direction != "v";
                    node.ratio = std::clamp(node.ratio, .02f, .98f);
                }
                else
                {
                    std::string word;
                    node.central = (words >> word) && word == "central" && !frame && !CentralNode();
                    node.visible = true;        // marks a leaf while the file is read: it takes no children
                    leaf = node.id;
                }
                if (parent) (parent->first ? parent->second : parent->first) = node.id;
                else root = node.id;
                m_nextNode = std::max(m_nextNode, node.id + 1);
                m_nodes[node.id] = node;
            }
            else if ((kind == "tab" || kind == "selected") && Node(leaf) && line.size() > kind.size() + 1)
            {
                const std::string window = line.substr(kind.size() + 1);
                const Id id = Hash(window, 0);
                if (FindNodeOf(window)) continue;
                Node(leaf)->windows.push_back(id);
                if (kind == "selected" || !Node(leaf)->selected) Node(leaf)->selected = id;
                m_savedWindows[id].name = window;
                SetDock(id, leaf);
            }
        }
        else if (type == "Window" && windows)
        {
            WindowSettings& saved = m_savedWindows[Hash(name, 0)];
            saved.name = name;
            float a = 0.f, b = 0.f;
            if (std::sscanf(line.c_str(), "pos=%f,%f", &a, &b) == 2) saved.position = { a, b };
            else if (std::sscanf(line.c_str(), "size=%f,%f", &a, &b) == 2) saved.size = { a, b };
        }
        else if (type == "Tables" && windows)
        {
            std::istringstream words(line);
            Id id = 0;
            words >> id;
            std::vector<float> widths;
            for (float width = 0.f; words >> width;) widths.push_back(std::max(width, 1.f));
            if (id && !widths.empty()) m_savedTables[id] = std::move(widths);
        }
    }
    for (const auto& [id, node] : m_nodes)
        if (!node.visible && (!node.first || !node.second)) broken = true;
    for (const DockFrame& read : m_frames) broken = broken || !read.root || read.size.x < 1.f || read.size.y < 1.f;
    if (broken || (m_dockRoot && !CentralNode()))
    {
        // A file that was cut off or edited by hand: the default layout instead.
        m_nodes.clear();
        m_frames.clear();
        m_dockRoot = 0;
        for (auto& [id, saved] : m_savedWindows) SetDock(id, 0);
    }
}

void Context::LoadLayout(const std::string& text)
{
    m_loadedLayout = text;
    m_nodes.clear();
    m_frames.clear();
    m_dockRoot = 0;
    m_nextNode = 1;
    m_savedWindows.clear();
    m_savedTables.clear();
    for (auto& [id, window] : m_windows) { window->dock = 0; window->host = nullptr; }
    ReadLayout(text, true);
    for (auto& [id, window] : m_windows)
        if (const auto saved = m_savedWindows.find(id); saved != m_savedWindows.end())
        {
            SetDock(id, saved->second.dock);
            if (saved->second.size.x <= 0.f) continue;
            window->position = saved->second.position;
            window->size = saved->second.size;
            window->scale = 1.f;                // the file's sizes are without scaling
            window->saved = window->placed = window->byUser = true;
            window->apart = false;
        }
    for (const GuiSettingsSection& section : m_sections) ReadSection(section);
    m_layoutDirty = false;
    m_wantFrame = true;
}

void Context::ResetLayout()
{
    m_homeless.clear();
    for (auto& [id, window] : m_windows)
    {
        if (window->dock && window->lastFrame >= m_frame - 1) m_homeless.push_back(window->name);
        window->dock = 0;
        window->host = nullptr;
        window->placed = window->saved = window->byUser = window->apart = false;
    }
    m_savedWindows.clear();
    m_nodes.clear();
    m_frames.clear();
    m_dockRoot = 0;
    m_layoutDirty = m_wantFrame = true;
}

bool Context::ConsumeLayoutDirty()
{
    const bool dirty = m_layoutDirty;
    m_layoutDirty = false;
    return dirty;
}

void Context::AddSettings(GuiSettingsSection section)
{
    m_sections.push_back(std::move(section));
    ReadSection(m_sections.back());
}
}
