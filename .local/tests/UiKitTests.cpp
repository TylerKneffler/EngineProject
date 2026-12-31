// The editor's own UI toolkit (Core/UI/Kit), driven with made-up input: no window, no GPU.
#include "Core/UI/Kit/Context.h"
#include "Core/UI/Kit/SoftwareRenderer.h"
#include "Core/UI/Kit/ThemeFile.h"
#include "Core/UI/UITextFlow.h"

#include <cfloat>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <utility>

using namespace Engine;
using namespace Engine::UiKit;

static int failures = 0;
#define CHECK(condition) \
    do { if (!(condition)) { ++failures; std::printf("FAILED line %d  %s\n", __LINE__, #condition); } } while (false)

namespace
{
FontAtlas fonts;

struct Bench
{
    Context ui{ fonts };
    std::function<void()> draw;
    std::string clipboard;
    float delta = 1.f / 60.f;
    bool leave = false;                             // floating windows may leave the main one
    std::vector<Rect> screens{ { -100.f, -50.f, 1820.f, 990.f }, { 1820.f, -50.f, 3740.f, 990.f } };
    std::vector<float> scales;
    Vec2 moved;

    explicit Bench(std::function<void()> content = {}) : draw(std::move(content))
    {
        ui.readClipboard = [this] { return clipboard; };
        ui.writeClipboard = [this](const std::string& text) { clipboard = text; };
        Gui::SetBackend(&ui);
    }
    ~Bench() { Gui::SetBackend(nullptr); }

    void Frames(int count)
    {
        for (; count > 0; --count)
        {
            Context::Frame frame;
            frame.size = { 1000.f, 700.f };
            frame.deltaTime = delta;
            frame.windowsLeave = leave;
            frame.screens = screens;
            frame.scales = scales;
            frame.moved = std::exchange(moved, {});
            ui.BeginFrame(frame);
            if (draw) draw();
            ui.EndFrame();
        }
    }
    const RecordedWidget* Find(const std::string& label)
    {
        ui.StartRecording();
        Frames(1);
        for (const RecordedWidget& widget : ui.Recorded()) if (widget.label == label) return &widget;
        std::printf("no widget '%s'\n", label.c_str());
        ++failures;
        return nullptr;
    }
    Vec2 Center(const std::string& label)
    {
        const RecordedWidget* widget = Find(label);
        return widget ? widget->rect.Intersected(widget->clip).Center() : Vec2{};
    }
    void Move(Vec2 to) { ui.AddMouseMove(to); Frames(2); }
    void Press(Vec2 at) { Move(at); ui.AddMouseButton(0, true); Frames(2); }
    void Release() { ui.AddMouseButton(0, false); Frames(3); }
    void Click(const std::string& label) { Press(Center(label)); Release(); }
    void Drag(Vec2 from, Vec2 to)
    {
        Press(from);
        for (int step = 1; step <= 8; ++step) Move(from + (to - from) * (static_cast<float>(step) / 8.f));
        Release();
    }
    void Key(GuiKey key, std::vector<GuiKey> with = {})
    {
        for (const GuiKey held : with) ui.AddKey(held, true);
        ui.AddKey(key, true);
        Frames(1);
        ui.AddKey(key, false);
        for (const GuiKey held : with) ui.AddKey(held, false);
        Frames(1);
    }
    void Type(const char* text) { for (; *text; ++text) ui.AddText(static_cast<uint32_t>(*text)); Frames(2); }
    const WindowInfo Window(const std::string& name)
    {
        for (const WindowInfo& window : ui.Windows()) if (window.name == name) return window;
        std::printf("no window '%s'\n", name.c_str());
        ++failures;
        return {};
    }
};

void Panel(const char* name, const std::function<void()>& content)
{
    Gui::SetNextWindowPos({ 100.f, 80.f }, GuiCond_FirstUseEver);
    Gui::SetNextWindowSize({ 420.f, 400.f }, GuiCond_FirstUseEver);
    if (Gui::Begin(name)) content();
    Gui::End();
}

void Buttons()
{
    int pressed = 0, disabled = 0, doubles = 0;
    bool checked = false;
    Bench bench([&] { Panel("Panel", [&]
    {
        if (Gui::Button("Apply")) ++pressed;
        if (Gui::IsItemHovered() && Gui::IsMouseDoubleClicked(0)) ++doubles;
        Gui::BeginDisabled(true);
        if (Gui::Button("Locked")) ++disabled;
        Gui::EndDisabled();
        Gui::Checkbox("Visible", &checked);
    }); });
    bench.Frames(5);
    bench.Click("Apply");
    CHECK(pressed == 1);
    bench.Click("Locked");
    CHECK(disabled == 0);
    bench.Click("Visible");
    CHECK(checked);
    // Released outside: not pressed.
    bench.Press(bench.Center("Apply"));
    bench.Move({ 700.f, 600.f });
    bench.Release();
    CHECK(pressed == 1);
    // The editor draws on demand: two clicks a second apart may be only a few frames apart.
    const auto pause = [&] { bench.delta = 1.f; bench.Frames(1); bench.delta = 1.f / 60.f; };
    pause();
    bench.Click("Apply");
    pause();
    bench.Click("Apply");
    CHECK(pressed == 3 && doubles == 0);
    bench.Click("Apply");
    CHECK(doubles == 1);
}

void TextFields()
{
    char text[64] = "Lamp";
    Bench bench([&] { Panel("Panel", [&] { Gui::InputText("Name", text, sizeof(text)); }); });
    bench.Frames(5);
    bench.Click("Name");
    CHECK(bench.ui.WantsText());
    bench.Key(GuiKey_A, { GuiKey_LeftCtrl });
    bench.Type("Desk Lamp");
    CHECK(std::strcmp(text, "Desk Lamp") == 0);
    bench.Key(GuiKey_LeftArrow, { GuiKey_LeftCtrl, GuiKey_LeftShift });
    bench.Key(GuiKey_X, { GuiKey_LeftCtrl });
    CHECK(bench.clipboard == "Lamp");
    CHECK(std::strcmp(text, "Desk ") == 0);
    bench.Key(GuiKey_Home);
    bench.Key(GuiKey_V, { GuiKey_LeftCtrl });
    CHECK(std::strcmp(text, "LampDesk ") == 0);
    bench.Key(GuiKey_Z, { GuiKey_LeftCtrl });
    CHECK(std::strcmp(text, "Desk ") == 0);
    bench.Key(GuiKey_Y, { GuiKey_LeftCtrl });
    CHECK(std::strcmp(text, "LampDesk ") == 0);
    bench.Key(GuiKey_End);
    bench.Key(GuiKey_Backspace);
    CHECK(std::strcmp(text, "LampDesk") == 0);
    bench.Key(GuiKey_Enter);
    CHECK(!bench.ui.WantsText());
}

// A field that fills its row makes room for the button after it.
void FullRows()
{
    char text[16] = "";
    float value = 0.f;
    Bench bench([&] { Panel("Panel", [&]
    {
        Gui::SetNextItemWidth(-FLT_MIN);
        Gui::InputText("##search", text, sizeof(text));
        Gui::SameLine();
        Gui::Button("Refresh");
        Gui::DragFloat("Range", &value);
        Gui::SameLine();
        Gui::Button("Reset");
    }); });
    bench.Frames(5);
    const Rect panel = bench.Window("Panel").rect;
    for (const char* label : { "Refresh", "Reset" })
        if (const RecordedWidget* button = bench.Find(label)) CHECK(button->rect.x1 <= panel.x1 && button->rect.x1 > panel.x1 - 30.f);
    const RecordedWidget* field = bench.Find("##search");
    CHECK(field && field->rect.x1 < bench.Center("Refresh").x);
}

// A label with line breaks, as in the project launcher, is as high as its lines and as wide as the widest one.
void LabelsOfSeveralLines()
{
    Bench bench([&] { Panel("Panel", [&]
    {
        Gui::Button("Longest line");
        Gui::Button("Longest line\nb");
        Gui::Selectable("one");
        Gui::Selectable("one\ntwo\nthree");
    }); });
    bench.Frames(5);
    const auto size = [&](const char* label)
    {
        const RecordedWidget* widget = bench.Find(label);
        return widget ? Vec2{ widget->rect.Width(), widget->rect.Height() } : Vec2{};
    };
    const float line = Gui::GetTextLineHeight();
    CHECK(size("Longest line\nb").x == size("Longest line").x);
    CHECK(size("Longest line\nb").y == size("Longest line").y + line);
    CHECK(size("one\ntwo\nthree").y == size("one").y + line * 2.f);
}

// A hierarchy row: a tree row that allows others over it, and its name over it. Both start the same drag.
void DragFromAnItemOverARow()
{
    int dropped = 0;
    Bench bench([&] { Panel("Panel", [&]
    {
        for (int row = 1; row <= 2; ++row)
        {
            Gui::PushID(row);
            Gui::SetNextItemAllowOverlap();
            Gui::TreeNodeEx("##row", GuiTreeNodeFlags_SpanAvailWidth | GuiTreeNodeFlags_AllowOverlap | GuiTreeNodeFlags_Leaf | GuiTreeNodeFlags_NoTreePushOnOpen);
            if (Gui::BeginDragDropTarget())
            {
                if (const GuiPayload* payload = Gui::AcceptDragDropPayload("ROW")) dropped = *static_cast<const int*>(payload->Data) * 10 + row;
                Gui::EndDragDropTarget();
            }
            const auto source = [&]
            {
                if (!Gui::BeginDragDropSource(GuiDragDropFlags_SourceNoPreviewTooltip)) return;
                Gui::SetDragDropPayload("ROW", &row, sizeof(row));
                Gui::EndDragDropSource();
            };
            source();
            Gui::SameLine(40.f);
            Gui::InvisibleButton(row == 1 ? "first" : "second", { 100.f, Gui::GetFrameHeight() });
            source();
            Gui::PopID();
        }
    }); });
    bench.Frames(5);
    const Vec2 first = bench.Center("first"), second = bench.Center("second");
    bench.Drag(first, second);
    CHECK(dropped == 12);
    bench.Drag(second, first);
    CHECK(dropped == 21);
}

// Tabs that do not fit stay readable: the strip scrolls, and shows the chosen one.
void ManyTabs()
{
    std::string shown;
    Bench bench([&] { Panel("Panel", [&]
    {
        if (!Gui::BeginTabBar("tabs")) return;
        for (const char* name : { "General", "Rendering", "Effects", "Layers", "Video Presets", "Gameplay", "Editor", "Keybindings" })
            if (Gui::BeginTabItem(name)) { shown = name; Gui::EndTabItem(); }
        Gui::EndTabBar();
    }); });
    bench.Frames(5);
    CHECK(shown == "General");
    const RecordedWidget* last = bench.Find("Keybindings");
    CHECK(last && last->rect.Width() > 80.f && last->rect.Intersected(last->clip).IsEmpty());
    if (last) bench.ui.ScrollTo(last->owner, last->rect);
    bench.Frames(2);
    bench.Click("Keybindings");
    CHECK(shown == "Keybindings");
    bench.Move(bench.Center("Keybindings"));
    bench.ui.AddMouseWheel(0.f, 20.f);
    bench.Frames(2);
    bench.Click("General");
    CHECK(shown == "General");
}

// A window never opens past the edges of the only system window.
void TallWindow()
{
    Bench bench([]
    {
        Gui::SetNextWindowPos({ 300.f, 200.f }, GuiCond_FirstUseEver);
        Gui::SetNextWindowSize({ 500.f, 2000.f }, GuiCond_FirstUseEver);
        Gui::Begin("Tall");
        Gui::End();
    });
    bench.Frames(5);
    const Rect rect = bench.Window("Tall").rect;
    CHECK(rect.y0 >= 0.f && rect.y1 <= 700.f && rect.Height() > 600.f);
}

void Numbers()
{
    float value = 1.f;
    int finished = 0;
    Bench bench([&] { Panel("Panel", [&]
    {
        Gui::DragFloat("Range", &value, .1f, 0.f, 100.f, "%.2f");
        if (Gui::IsItemDeactivatedAfterEdit()) ++finished;
    }); });
    bench.Frames(5);
    const Vec2 field = bench.Center("Range");
    bench.Drag(field, field + Vec2{ 60.f, 0.f });
    CHECK(value > 3.f && value < 9.f);
    CHECK(finished == 1);
    bench.delta = 1.f; bench.Frames(1); bench.delta = 1.f / 60.f;
    bench.Click("Range");
    bench.Click("Range");
    CHECK(bench.ui.IsTypingNumber());
    bench.Key(GuiKey_A, { GuiKey_LeftCtrl });
    bench.Type("10*2.5+1");
    bench.Key(GuiKey_Enter);
    CHECK(value == 26.f);
    CHECK(finished == 2);
}

void Popups()
{
    int chosen = 0;
    bool open = false, modalOpen = false, askModal = false;
    Bench bench([&] { Panel("Panel", [&]
    {
        if (Gui::Button("More")) Gui::OpenPopup("##more");
        open = Gui::BeginPopup("##more");
        if (open)
        {
            if (Gui::MenuItem("Rename")) ++chosen;
            Gui::EndPopup();
        }
        if (askModal) { Gui::OpenPopup("Sure?"); askModal = false; }
        modalOpen = Gui::BeginPopupModal("Sure?");
        if (modalOpen)
        {
            if (Gui::Button("Yes")) Gui::CloseCurrentPopup();
            Gui::EndPopup();
        }
    }); });
    bench.Frames(5);
    bench.Click("More");
    CHECK(open);
    bench.Click("Rename");
    CHECK(chosen == 1 && !open);
    bench.Click("More");
    bench.Press({ 900.f, 650.f });
    bench.Release();
    CHECK(!open);
    bench.Click("More");
    bench.Key(GuiKey_Escape);
    CHECK(!open);
    bench.Click("More");
    CHECK(open);
    bench.ui.ClearFocus();      // the window's Escape
    bench.Frames(2);
    CHECK(!open);
    // A modal stays until it is answered.
    askModal = true;
    bench.Frames(3);
    CHECK(modalOpen);
    bench.ui.ClearFocus();
    bench.Press({ 900.f, 650.f });
    bench.Release();
    CHECK(modalOpen);
    bench.Click("Yes");
    CHECK(!modalOpen);
}

const char* const Layout = "[Dock][Main]\nsplit 1 0 h 0.25 0\nleaf 2 1\nselected Tree\nleaf 3 1 central\nselected Scene\ntab Game\n"
    "\n[Other][Program]\nkept=1\n";

void DrawPanels()
{
    Gui::DockSpace();
    for (const char* name : { "Tree", "Scene", "Game" })
    {
        if (Gui::Begin(name)) Gui::TextUnformatted((std::string("in ") + name).c_str());
        Gui::End();
    }
}

void Docking()
{
    Bench bench(DrawPanels);
    bench.ui.defaultLayout = Layout;
    bench.Frames(5);
    const WindowInfo tree = bench.Window("Tree"), scene = bench.Window("Scene"), game = bench.Window("Game");
    CHECK(tree.dock && scene.dock && tree.dock != scene.dock && game.dock == scene.dock);
    CHECK(scene.front && !game.front);
    CHECK(tree.rect.x1 <= scene.rect.x0);
    CHECK(tree.rect.Width() > 200.f && tree.rect.Width() < 300.f);

    // Tabs: a click shows the other panel; dragged along the strip they change places.
    bench.Click("Game");
    CHECK(bench.Window("Game").front && !bench.Window("Scene").front);
    const Vec2 first = bench.Center("Scene"), second = bench.Center("Game");
    CHECK(first.x < second.x);
    bench.Drag(second, first - Vec2{ 14.f, 0.f });
    CHECK(bench.Window("Game").dock == bench.Window("Scene").dock);
    CHECK(bench.Center("Game").x < bench.Center("Scene").x);

    // Pulled out of the strip it floats; the guides are asked only while it is held.
    bench.Drag(bench.Center("Game"), { 620.f, 330.f });
    CHECK(bench.Window("Game").dock == 0);
    CHECK(bench.Window("Game").rect.Width() > 50.f);

    std::string error;
    CHECK(bench.ui.Dock("Game", "Tree", DockSide::Bottom, .4f, error));
    bench.Frames(3);
    const WindowInfo below = bench.Window("Game"), above = bench.Window("Tree");
    CHECK(below.dock && below.rect.y0 >= above.rect.y1);
    CHECK(below.rect.Height() < above.rect.Height());
    CHECK(!bench.ui.Dock("Game", "Nothing", DockSide::Tab, .5f, error) && !error.empty());

    // The layout file brings all of it back.
    const std::string saved = bench.ui.SaveLayout();
    Bench again(DrawPanels);
    again.ui.defaultLayout = Layout;
    again.ui.LoadLayout(saved);
    again.Frames(5);
    CHECK(again.Window("Game").rect.y0 == below.rect.y0 && again.Window("Game").rect.x1 == below.rect.x1);
    CHECK(again.ui.SaveLayout() == saved);

    again.ui.LoadLayout(Layout);
    again.Frames(2);
    CHECK(again.ui.SaveLayout().find("[Other][Program]\nkept=1") != std::string::npos);

    // Cut off in the middle: the default instead.
    again.ui.LoadLayout("[Dock][Main]\nsplit 1 0 h 0.25 0\nleaf 2 1\nselected Tree\n");
    again.Frames(3);
    CHECK(again.Window("Tree").dock && again.Window("Scene").dock);
    CHECK(again.Window("Tree").rect.x1 <= again.Window("Scene").rect.x0);
}

// Floating windows that hold several panels.
void DockFrames()
{
    int pressed = 0;
    bool open[2] = { true, true };
    const auto draw = [&]
    {
        DrawPanels();
        for (int index = 0; index < 2; ++index)
        {
            if (!open[index]) continue;
            const char* name = index ? "Second" : "First";
            Gui::SetNextWindowPos({ index ? 640.f : 300.f, 330.f }, GuiCond_FirstUseEver);
            Gui::SetNextWindowSize({ 280.f, 260.f }, GuiCond_FirstUseEver);
            if (Gui::Begin(name, &open[index]) && Gui::Button(index ? "Two" : "One")) ++pressed;
            Gui::End();
        }
    };
    const auto count = [](Bench& bench)
    {
        int frames = 0;
        for (const WindowInfo& window : bench.ui.Windows())
            if (window.kind == WindowInfo::Kind::DockHost && window.name.find("DockFrame") != std::string::npos) ++frames;
        return frames;
    };
    Bench bench(draw);
    bench.leave = true;
    bench.ui.defaultLayout = Layout;
    bench.Frames(6);
    CHECK(!bench.Window("First").dock && !bench.Window("Second").dock && count(bench) == 0);

    // Dropped on the middle of the other window: two tabs in one floating window at that window's place.
    const Rect before = bench.Window("First").rect;
    const auto title = [&](const char* name) { return bench.Window(name).rect.Min() + Vec2{ 90.f, 10.f }; };
    const Vec2 middle{ before.Center().x, (before.y0 + bench.ui.CurrentTheme().titleHeight + before.y1) * .5f };
    bench.Drag(title("Second"), middle);
    CHECK(count(bench) == 1);
    CHECK(bench.Window("Second").dock && bench.Window("First").dock == bench.Window("Second").dock);
    CHECK(bench.Window("Second").front && !bench.Window("First").front);
    CHECK(bench.Window("First, Second###DockFrame1").rect == before);
    bench.Click("Two");
    CHECK(pressed == 1);
    bench.Click("First");
    bench.Click("One");
    CHECK(pressed == 2 && bench.Window("First").front);
    CHECK(bench.Window("Tree").dock && bench.Window("Scene").dock != bench.Window("First").dock);

    // Beside each other; the frame moves with both, and to the other screen.
    std::string error;
    CHECK(bench.ui.Dock("Second", "First", DockSide::Right, .5f, error));
    bench.Frames(3);
    CHECK(count(bench) == 1 && bench.Window("First").rect.x1 <= bench.Window("Second").rect.x0);
    const auto frame = [&] { return bench.Window("First, Second###DockFrame1"); };
    const Vec2 apart = bench.Window("First").rect.Min() - frame().rect.Min();
    bench.Drag(frame().rect.Min() + Vec2{ 200.f, 8.f }, { 2400.f, 200.f });
    CHECK(frame().rect.x0 > 1900.f && std::abs(bench.Window("First").rect.x0 - frame().rect.x0 - apart.x) < .6f);
    CHECK(bench.ui.Surfaces().size() == 1 && bench.Window("Second").surface == frame().id);
    bench.Click("Two");
    CHECK(pressed == 3);

    // The layout file keeps it.
    const std::string saved = bench.ui.SaveLayout();
    CHECK(saved.find("[Dock][Frame 1]\nat ") != std::string::npos);
    const Rect first = bench.Window("First").rect, second = bench.Window("Second").rect;
    {
        Bench again(draw);
        again.leave = true;
        again.ui.defaultLayout = Layout;
        again.ui.LoadLayout(saved);
        again.Frames(6);
        CHECK(again.Window("First").rect == first && again.Window("Second").rect == second);
        CHECK(again.ui.SaveLayout() == saved);
        again.ui.ResetLayout();
        again.Frames(4);
        CHECK(count(again) == 0);
    }
    Gui::SetBackend(&bench.ui);

    // One panel is pulled into the main window: the other floats alone where the frame was.
    const Rect place = frame().rect;
    CHECK(bench.ui.Dock("Second", "Tree", DockSide::Bottom, .5f, error));
    bench.Frames(4);
    CHECK(count(bench) == 0 && !bench.Window("First").dock && bench.Window("First").rect == place);
    CHECK(bench.Window("Second").rect.y0 >= bench.Window("Tree").rect.y1);
    bench.Click("One");
    CHECK(pressed == 4);

    // A whole frame goes into the main window, its split with it.
    CHECK(bench.ui.Dock("Game", "First", DockSide::Bottom, .5f, error));
    bench.Frames(4);
    CHECK(count(bench) == 1);
    const Rect scene = bench.Window("Scene").rect;
    const Vec2 grip = bench.Window("First, Game###DockFrame1").rect.Min() + Vec2{ 200.f, 8.f };
    bench.Drag(grip, scene.Center());
    CHECK(count(bench) == 0 && bench.Window("First").dock == bench.Window("Scene").dock && bench.Window("Game").dock == bench.Window("Scene").dock);

    // Its close button closes the panels that can be closed.
    bench.ui.Undock("First");
    bench.ui.Undock("Second");
    bench.Frames(4);
    CHECK(bench.ui.Dock("Second", "First", DockSide::Tab, .5f, error));
    bench.Frames(4);
    const Rect last = bench.Window("First, Second###DockFrame1").rect;
    bench.Press({ last.x1 - bench.ui.CurrentTheme().titleHeight * .5f, last.y0 + bench.ui.CurrentTheme().titleHeight * .5f });
    bench.Release();
    bench.Frames(3);
    CHECK(!open[0] && !open[1] && count(bench) == 0);
}

// Panels of a floating window are closed one after the other, as with "layout close"; opened again they are back in it.
void ClosingInFrames()
{
    bool open[3] = { true, true, true };
    const char* const names[] = { "A", "B", "C" };
    Bench bench([&]
    {
        DrawPanels();
        for (int index = 0; index < 3; ++index)
        {
            if (!open[index]) continue;
            Gui::SetNextWindowPos({ 300.f + 30.f * index, 300.f }, GuiCond_FirstUseEver);
            Gui::SetNextWindowSize({ 400.f, 300.f }, GuiCond_FirstUseEver);
            Gui::Begin(names[index], &open[index]);
            Gui::End();
        }
    });
    bench.ui.defaultLayout = Layout;
    bench.Frames(6);
    std::string error;
    CHECK(bench.ui.Dock("A", "B", DockSide::Tab, .5f, error));
    bench.Frames(3);
    CHECK(bench.ui.Dock("C", "B", DockSide::Right, .4f, error));
    bench.Frames(3);
    const Rect whole = bench.Window("A").rect;
    for (const int closed : { 2, 0, 1 })
    {
        open[closed] = false;
        bench.Frames(4);
        if (closed != 1) CHECK(bench.Window(closed ? "A" : "B").rect.Width() > whole.Width() && bench.Window(closed ? "A" : "B").front);
    }
    bench.Frames(4);
    for (bool& value : open) value = true;
    bench.Frames(4);
    CHECK(bench.Window("A").dock == bench.Window("B").dock && bench.Window("C").dock != bench.Window("B").dock && bench.Window("A").rect == whole);
}

// A window's text may change ("room.scene *###Scene"); a reset keeps open documents docked.
void Renaming()
{
    std::string title = "Scene";
    Bench bench([&]
    {
        Gui::DockSpace();
        for (const std::string& name : { title, std::string("Tree"), std::string("Game"), std::string("lamp.prefab###Document:1") })
        {
            Gui::Begin(name.c_str());
            Gui::End();
        }
    });
    bench.ui.defaultLayout = Layout;
    bench.Frames(3);
    const Id dock = bench.Window("Scene").dock;
    CHECK(dock);
    title = "room.scene *###Scene";
    bench.Frames(3);
    CHECK(bench.Window(title).dock == dock);
    std::string error;
    CHECK(bench.ui.Dock("lamp.prefab###Document:1", "Tree", DockSide::Bottom, .5f, error));
    bench.Frames(3);
    bench.ui.ResetLayout();
    bench.Frames(3);
    CHECK(bench.Window("Tree").rect.x1 <= bench.Window(title).rect.x0);
    CHECK(bench.Window("lamp.prefab###Document:1").dock == bench.Window(title).dock);
    CHECK(bench.Window(title).front);
}

void Tables()
{
    int chosen = -1;
    Bench bench([&] { Panel("Panel", [&]
    {
        if (!Gui::BeginTable("files", 2, GuiTableFlags_Resizable | GuiTableFlags_Borders)) return;
        Gui::TableSetupColumn("Name", GuiTableColumnFlags_WidthFixed, 90.f);
        Gui::TableSetupColumn("Kind");
        Gui::TableHeadersRow();
        for (int row = 0; row < 3; ++row)
        {
            Gui::TableNextRow();
            Gui::TableNextColumn();
            const std::string name = "a very long file name " + std::to_string(row);
            if (Gui::Selectable(name.c_str(), chosen == row, GuiSelectableFlags_SpanAllColumns)) chosen = row;
            Gui::TableNextColumn();
            Gui::TextUnformatted(("kind " + std::to_string(row)).c_str());
        }
        Gui::EndTable();
    }); });
    bench.Frames(5);
    // The row reacts below its other column too.
    bench.Click("kind 1");
    CHECK(chosen == 1);
    const float before = bench.Center("kind 0").x;
    const RecordedWidget* kind = bench.Find("Kind");
    if (kind)
    {
        const Vec2 edge{ kind->rect.x0, kind->rect.Center().y };
        const RecordedWidget* cell = bench.Find("kind 0");
        const float border = cell ? cell->rect.x0 - 6.f : edge.x;
        bench.Drag({ border, edge.y }, { border + 50.f, edge.y });
        const float after = bench.Center("kind 0").x;
        CHECK(after > before + 40.f && after < before + 60.f);
    }
    CHECK(bench.ui.SaveLayout().find("[Tables][Widths]") != std::string::npos);
}

void DragAndDrop()
{
    int dropped = 0;
    Bench bench([&] { Panel("Panel", [&]
    {
        Gui::Button("Source");
        if (Gui::BeginDragDropSource())
        {
            const int value = 42;
            Gui::SetDragDropPayload("NUMBER", &value, sizeof(value));
            Gui::TextUnformatted("42");
            Gui::EndDragDropSource();
        }
        Gui::Button("Target");
        if (Gui::BeginDragDropTarget())
        {
            if (const GuiPayload* payload = Gui::AcceptDragDropPayload("OTHER")) dropped = -1;
            if (const GuiPayload* payload = Gui::AcceptDragDropPayload("NUMBER")) dropped = *static_cast<const int*>(payload->Data);
            Gui::EndDragDropTarget();
        }
    }); });
    bench.Frames(5);
    const Vec2 source = bench.Center("Source"), target = bench.Center("Target");
    bench.Drag(source, { 600.f, 600.f });
    CHECK(dropped == 0);
    bench.Drag(source, target);
    CHECK(dropped == 42);
}

// The editor asks for popups, IDs and sizes where no window is open.
void OutsideWindows()
{
    bool ask = false, open = false;
    Bench bench([&]
    {
        Gui::PushID("shell");
        if (ask) Gui::OpenPopup("Unsaved Changes");
        ask = false;
        Gui::TextUnformatted("nowhere");
        CHECK(!Gui::IsWindowFocused() && !Gui::IsWindowHovered());
        open = Gui::BeginPopupModal("Unsaved Changes");
        if (open)
        {
            if (Gui::Button("Save")) Gui::CloseCurrentPopup();
            Gui::EndPopup();
        }
        Gui::PopID();
    });
    CHECK(Gui::GetWindowTitle() != nullptr);    // before the first frame
    bench.Frames(3);
    ask = true;
    bench.Frames(3);
    CHECK(open);
    bench.Click("Save");
    CHECK(!open);
    bench.ui.StartRecording();
    bench.Frames(1);
    CHECK(bench.ui.Recorded().empty());
}

void WindowsThatLeave()
{
    bool open = false, modal = false;
    int chosen = 0;
    const auto other = [](const char* name, Vec2 at)
    {
        Gui::SetNextWindowPos(ToGui(at), GuiCond_FirstUseEver);
        Gui::SetNextWindowSize({ 300.f, 200.f }, GuiCond_FirstUseEver);
        if (Gui::Begin(name)) Gui::Button((std::string("In ") + name).c_str());
        Gui::End();
    };
    Bench bench([&]
    {
        Panel("Panel", [&]
        {
            if (Gui::Button("Open")) Gui::OpenPopup("menu");
            if (Gui::BeginPopup("menu")) { open = true; if (Gui::MenuItem("Choose")) ++chosen; Gui::EndPopup(); } else open = false;
            if (Gui::Button("Ask")) Gui::OpenPopup("Question");
            if (Gui::BeginPopupModal("Question")) { modal = true; Gui::TextUnformatted("Sure?"); Gui::EndPopup(); } else modal = false;
        });
        other("Second", { 600.f, 420.f });
    });
    bench.leave = true;
    bench.Frames(10);
    CHECK(bench.ui.Surfaces().empty());
    const auto title = [&](const char* name) { return bench.Window(name).rect.Min() + Vec2{ 60.f, 10.f }; };
    // Dragged to the second screen it gets a surface of its own, and its buttons work there.
    bench.Drag(title("Panel"), { 2300.f, 200.f });
    CHECK(bench.ui.Surfaces().size() == 1 && bench.ui.Surfaces().front().title == "Panel");
    CHECK(bench.ui.Surfaces().front().rect == bench.Window("Panel").rect && bench.Window("Panel").rect.x0 > 1900.f);
    CHECK(bench.Window("Panel").surface == bench.Window("Panel").id && bench.Window("Second").surface == 0);
    bench.Click("Open");
    CHECK(open && bench.ui.Surfaces().size() == 2 && bench.ui.Surfaces().back().kind == Surface::Kind::Popup);
    CHECK(bench.ui.Surfaces().back().rect.x0 > 1820.f);
    bench.Click("Choose");
    CHECK(chosen == 1 && !open && bench.ui.Surfaces().size() == 1);
    // A dialog stays in the main window and darkens all others.
    const size_t lists = bench.ui.Surfaces().front().lists.size();
    bench.Click("Ask");
    CHECK(modal && bench.ui.Surfaces().size() == 1 && bench.ui.Surfaces().front().lists.size() == lists + 1);
    bench.ui.ClosePopups();
    bench.Frames(3);
    CHECK(!modal);
    // The main window moves: the one beside it keeps its place on the screen, the others go along.
    const Rect panel = bench.Window("Panel").rect, second = bench.Window("Second").rect;
    bench.moved = { 25.f, 15.f };
    bench.Frames(2);
    CHECK(bench.Window("Panel").rect == panel.Offset({ -25.f, -15.f }) && bench.Window("Second").rect == second);
    // Half outside, above the other window: the lower one stays in the main window; raised, it must follow.
    bench.Drag(title("Panel"), { 760.f, 440.f });
    CHECK(bench.ui.Surfaces().size() == 1);
    bench.Press(second.Min() + Vec2{ 20.f, 10.f });
    bench.Release();
    CHECK(bench.ui.Surfaces().size() == 2 && bench.ui.Surfaces().back().title == "Second");
    // The layout keeps it; without its screen it comes back.
    bench.Drag(title("Panel") + Vec2{ 250.f, 0.f }, { 2300.f, 200.f });     // where the other does not cover it
    const std::string layout = bench.ui.SaveLayout();
    const Rect away = bench.Window("Panel").rect;
    bench.ui.LoadLayout(layout);
    bench.Frames(4);
    CHECK(bench.Window("Panel").rect == away && away.x0 > 1900.f);
    bench.Drag(title("Second"), { 300.f, 100.f });
    CHECK(bench.ui.Surfaces().size() == 1 && bench.Window("Second").surface == 0);
    bench.screens.pop_back();
    bench.Frames(4);
    CHECK(bench.Window("Panel").rect.x1 <= 1000.f && bench.Window("Panel").surface == 0);
    CHECK(bench.ui.Surfaces().empty());
}

// The second screen is scaled to 150 %.
void ScreenScaling()
{
    float inside = 0.f, outside = 0.f, menu = 0.f;
    Bench bench([&]
    {
        Panel("Panel", [&]
        {
            inside = Gui::Scale();
            if (Gui::Button("Open")) Gui::OpenPopup("menu");
            if (Gui::BeginPopup("menu")) { menu = Gui::Scale(); Gui::MenuItem("Choose"); Gui::EndPopup(); }
        });
        outside = Gui::Scale();
    });
    bench.leave = true;
    bench.scales = { 1.f, 1.5f };
    bench.Frames(6);
    const Rect before = bench.Window("Panel").rect;
    const float height = bench.Find("Open")->rect.Height();
    CHECK(inside == 1.f && outside == 1.f);
    bench.Drag(before.Min() + Vec2{ 60.f, 10.f }, { 2300.f, 300.f });
    bench.Frames(3);
    const Rect there = bench.Window("Panel").rect;
    CHECK(inside == 1.5f && outside == 1.f);
    CHECK(std::abs(there.Width() - before.Width() * 1.5f) < 1.5f && std::abs(there.Height() - before.Height() * 1.5f) < 1.5f);
    CHECK(bench.Find("Open")->rect.Height() == std::round(height * 1.5f));
    bench.Click("Open");
    CHECK(menu == 1.5f);
    bench.ui.ClosePopups();
    bench.Frames(2);
    // The file has its size without the scaling, so that it comes back the same.
    const std::string saved = bench.ui.SaveLayout();
    bench.ui.LoadLayout(saved);
    bench.Frames(6);
    const Rect again = bench.Window("Panel").rect;
    CHECK(std::abs(again.x0 - there.x0) <= 1.5f && std::abs(again.Width() - there.Width()) <= 1.5f && inside == 1.5f);
    CHECK(bench.ui.SaveLayout() == saved);
    bench.Drag(again.Min() + Vec2{ 60.f, 10.f }, { 300.f, 200.f });
    bench.Frames(3);
    CHECK(inside == 1.f && std::abs(bench.Window("Panel").rect.Width() - before.Width()) <= 1.5f);
    CHECK(bench.Find("Open")->rect.Height() == height);
}

void ThemeFiles()
{
    namespace fs = std::filesystem;
    Theme theme;
    std::string error;
    CHECK(ParseTheme("name = Harbour\nbase = Midnight\n// words\naccent = #2FA4C7\nselection = #2FA4C780\nrowHeight = 26\n", theme, error));
    CHECK(theme.name == "Harbour" && theme.base == "Midnight" && theme.rowHeight == 26.f && FormatColor(theme.accent) == "#2FA4C7");
    CHECK(FormatColor(theme.selection) == "#2FA4C780" && FormatColor(theme.panel) == FormatColor(FindTheme("Midnight").panel));
    Theme second;
    CHECK(ParseTheme(FormatTheme(theme), second, error) && FormatTheme(second) == FormatTheme(theme));
    for (const char* wrong : { "accent = #123456", "name = A\nbase = Nothing", "name = A\naccent = blue", "name = A\nglow = 3", "name = A\nrowHeight = tall",
        "name = ../up", "name = A\nrowHeight" })
    {
        error.clear();
        CHECK(!ParseTheme(wrong, second, error) && !error.empty());
    }

    const fs::path folder = fs::temp_directory_path() / "engine_ui_theme_test";
    std::error_code ignored;
    fs::remove_all(folder, ignored);
    {
        Bench bench([] { Panel("Panel", [] { Gui::Button("Fill"); }); });
        bench.ui.themeFolder = folder.u8string();
        CHECK(bench.ui.RefreshThemes(&error) && bench.ui.Themes().size() == 3);
        bench.Frames(2);
        const Color accent = bench.ui.CurrentTheme().accent;
        CHECK(bench.ui.SetThemeValue("accent", { 1.f, 0.f, 0.f, 1.f }) && bench.ui.SetThemeValue("rowHeight", { 30.f, 0.f, 0.f, 0.f }));
        CHECK(!bench.ui.SetThemeValue("glow", {}) && bench.ui.IsThemeEdited());
        CHECK(std::abs(bench.Find("Fill")->rect.Height() - 30.f) <= 1.f && bench.ui.CurrentTheme().accent.r == 1.f);
        CHECK(!bench.ui.SaveTheme("a/b", &error) && !error.empty());
        CHECK(bench.ui.SaveTheme("Red", &error) && !bench.ui.IsThemeEdited());
        bench.Frames(2);
        CHECK(bench.ui.CurrentThemeName() == "Red" && bench.ui.Themes().size() == 4 && fs::exists(folder / "Red.uitheme"));
        // A built-in theme can be changed, and has its values back without the file.
        CHECK(bench.ui.ApplyTheme("Graphite", &error));
        bench.ui.SetThemeValue("accent", { 0.f, 1.f, 0.f, 1.f });
        CHECK(bench.ui.SaveTheme("Graphite", &error));
        bench.Frames(1);
        CHECK(bench.ui.Themes().size() == 4 && bench.ui.CurrentTheme().accent.g == 1.f);
        CHECK(bench.ui.DeleteTheme("Graphite", &error));
        bench.Frames(1);
        CHECK(bench.ui.CurrentThemeName() == "Graphite" && bench.ui.CurrentTheme().accent.g == accent.g);
        CHECK(!bench.ui.DeleteTheme("Graphite", &error));
        CHECK(bench.ui.ApplyTheme("Red", &error) && bench.ui.DeleteTheme("Red", &error));
        bench.Frames(1);
        CHECK(bench.ui.CurrentThemeName() == "Graphite" && bench.ui.Themes().size() == 3);
        // One that cannot be read is named, the others count.
        std::ofstream(folder / "Broken.uitheme") << "nonsense";
        CHECK(bench.ui.RefreshThemes(&error) && error.find("Broken.uitheme") != std::string::npos && bench.ui.Themes().size() == 3);
    }
    fs::remove_all(folder, ignored);
}

void Scrolling()
{
    Bench bench([&] { Panel("Panel", [&] { for (int row = 0; row < 60; ++row) Gui::TextUnformatted(("row " + std::to_string(row)).c_str()); }); });
    bench.Frames(5);
    const float before = bench.Center("row 0").y;
    bench.Move({ 200.f, 300.f });
    bench.ui.AddMouseWheel(0.f, -2.f);
    bench.Frames(40);
    bench.ui.StartRecording();
    bench.Frames(1);
    float top = before;
    for (const RecordedWidget& widget : bench.ui.Recorded()) if (widget.label == "row 0") top = widget.rect.Center().y;
    CHECK(top < before - 40.f);
    // Nothing to do any more: the editor can rest.
    bench.Move({ 900.f, 680.f });
    bench.Frames(60);
    CHECK(!bench.ui.NeedsFrame());
}

void Picture()
{
    Bench bench([] { Panel("Panel", [] { Gui::Button("Fill", { 200.f, 100.f }); }); });
    bench.Frames(40);
    const Vec2 center = bench.Center("Fill");
    SoftwareImage image;
    image.Resize(1000, 700, {});
    RenderSoftware(image, bench.ui.DrawLists(), fonts);
    const auto at = [&](float x, float y) { return image.pixels.data() + (static_cast<size_t>(y) * image.width + static_cast<size_t>(x)) * 4; };
    const Color expected = bench.ui.CurrentTheme().button;
    const uint8_t* fill = at(center.x - 80.f, center.y - 30.f);
    CHECK(std::abs(fill[0] - expected.r * 255.f) < 3.f && std::abs(fill[2] - expected.b * 255.f) < 3.f);
    bool lettered = false;      // the label is brighter than the button
    for (float x = -20.f; x < 20.f; ++x) lettered = lettered || at(center.x + x, center.y)[1] > fill[1] + 60;
    CHECK(lettered);
}
}

// The game UI's text: ten units a character.
void GameText()
{
    using Lines = std::vector<std::string>;
    const auto measure = [](const std::string& text) { return 10.f * static_cast<float>(UI::CountCharacters(text)); };
    const auto wrap = [&](const char* text, float width, bool on = true) { return UI::WrapText(text, on, width, measure); };
    CHECK(wrap("one two  three", 80.f) == (Lines{ "one two", "three" }));
    CHECK(wrap("one two  three", 10.f, false) == (Lines{ "one two three" }));
    CHECK(wrap("a\n\nb ", 80.f) == (Lines{ "a", "", "b" }));
    CHECK(wrap("", 80.f) == (Lines{ "" }));
    CHECK(wrap("toolongword x", 50.f) == (Lines{ "toolongword", "x" }));
    // Japanese: between any two characters, but no line starts with a full stop or ends with an opening bracket.
    CHECK(wrap("\xE3\x81\x82\xE3\x81\x84\xE3\x81\x86\xE3\x81\x88", 25.f) == (Lines{ "\xE3\x81\x82\xE3\x81\x84", "\xE3\x81\x86\xE3\x81\x88" }));
    CHECK(wrap("\xE3\x81\x82\xE3\x81\x84\xE3\x80\x82", 25.f) == (Lines{ "\xE3\x81\x82", "\xE3\x81\x84\xE3\x80\x82" }));
    CHECK(wrap("\xE3\x81\x82\xE3\x80\x8C\xE3\x81\x84", 25.f) == (Lines{ "\xE3\x81\x82", "\xE3\x80\x8C\xE3\x81\x84" }));
    CHECK(wrap("HP\xE3\x81\x82 b", 25.f) == (Lines{ "HP", "\xE3\x81\x82", "b" }) || wrap("HP\xE3\x81\x82 b", 30.f) == (Lines{ "HP\xE3\x81\x82", "b" }));

    std::string text = "a";
    UI::AppendTyped(text, "\xC3\xA9\x08\x7F\xF0\x9F\x98\x80z", 3);
    CHECK(text == "a\xC3\xA9\xF0\x9F\x98\x80" && UI::CountCharacters(text) == 3);
    UI::RemoveLastCharacter(text);
    CHECK(text == "a\xC3\xA9");
    UI::RemoveLastCharacter(text);
    UI::RemoveLastCharacter(text);
    UI::RemoveLastCharacter(text);
    CHECK(text.empty());
}

int main()
{
    if (!fonts.LoadSystemFonts()) { std::puts("no fonts"); return 1; }
    Buttons();
    TextFields();
    FullRows();
    ManyTabs();
    TallWindow();
    Numbers();
    Popups();
    Docking();
    DockFrames();
    ClosingInFrames();
    Renaming();
    Tables();
    DragAndDrop();
    DragFromAnItemOverARow();
    LabelsOfSeveralLines();
    OutsideWindows();
    WindowsThatLeave();
    ScreenScaling();
    ThemeFiles();
    Scrolling();
    Picture();
    GameText();
    std::printf(failures ? "%d checks failed\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
