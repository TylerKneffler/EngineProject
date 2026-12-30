// The Base UI's window side: real window messages through UiWindowInput and UiWindows into the toolkit. The main
// window is never shown and the others lie far off every screen, so nothing appears and nothing takes the focus.
#include "pch.h"
#include "Editor/UI/Base/Editor/BaseUiAutomation.h"
#include "Editor/UI/Base/Editor/UiWindowInput.h"
#include "Editor/UI/Base/Editor/UiWindows.h"
#include "Editor/UI/Shell/PanelHost.h"

#include <cstdio>
#include <imm.h>

using namespace Engine;
using namespace Engine::Editor;
using namespace Engine::UiKit;

// Of the editor's shell, which this test does not need.
void Engine::Editor::PanelHost::ResetToolbarLayout() {}

static int failures = 0;
#define CHECK(condition) \
    do { if (!(condition)) { ++failures; std::printf("FAILED line %d  %s\n", __LINE__, #condition); } } while (false)

namespace
{
struct NoRenderer final : IUiRenderer
{
    std::vector<void*> drawn;
    int forgotten = 0;
    void Render(const std::vector<const DrawList*>&, const FontAtlas&, Vec2, void*) override {}
    void RenderWindows(const std::vector<UiWindowTarget>& targets, const FontAtlas&) override
    {
        drawn.clear();
        for (const UiWindowTarget& target : targets)
        {
            RECT client{};
            GetClientRect(static_cast<HWND>(target.window), &client);
            CHECK(client.right == std::lround(target.rect.Width()) && client.bottom == std::lround(target.rect.Height()));
            drawn.push_back(target.window);
        }
    }
    void ForgetWindow(void*) override { ++forgotten; }
};

struct Bench
{
    FontAtlas& fonts;
    HWND main;
    UiKit::Context ui;
    BaseUiAutomation automation;
    UiWindowInput input;
    NoRenderer renderer;
    std::unique_ptr<UiWindows> windows;
    int pressed = 0, chosen = 0;
    char text[64] = "";
    bool menuOpen = false;

    explicit Bench(FontAtlas& atlas)
        : fonts(atlas), main(CreateWindowExW(0, L"STATIC", L"main", WS_POPUP, -20000, -20000, 1000, 700, nullptr, nullptr, nullptr, nullptr)),
          ui(atlas), automation(ui, main), input(ui, automation, main)
    {
        windows = std::make_unique<UiWindows>(main, renderer, [this](HWND from, UINT message, WPARAM wParam, LPARAM lParam) -> LRESULT
        {
            input.SetSource(from);
            input.HandleMessage(message, wParam, lParam);
            input.SetSource(nullptr);
            return 0;
        });
        Gui::SetBackend(&ui);
    }
    ~Bench()
    {
        windows.reset();
        Gui::SetBackend(nullptr);
        DestroyWindow(main);
    }
    void Panel(const char* name, Vec2 at)
    {
        Gui::SetNextWindowPos(ToGui(at), GuiCond_FirstUseEver);
        Gui::SetNextWindowSize({ 300.f, 200.f }, GuiCond_FirstUseEver);
        if (Gui::Begin(name))
        {
            if (Gui::Button("Press")) ++pressed;
            Gui::InputText("Name", text, sizeof(text));
            if (Gui::Button("Menu")) Gui::OpenPopup("menu");
            menuOpen = Gui::BeginPopup("menu");
            if (menuOpen) { if (Gui::MenuItem("Choose")) ++chosen; Gui::EndPopup(); }
        }
        Gui::End();
    }
    void Frames(int count, bool pump = true)
    {
        for (; count > 0; --count)
        {
            if (pump) Pump();
            UiKit::Context::Frame frame;
            frame.size = { 1000.f, 700.f };
            windows->DescribeScreens(frame);
            // Two screens far off the real ones.
            frame.screens = { { 0.f, 0.f, 1920.f, 1040.f }, { 1920.f, 0.f, 3840.f, 1040.f } };
            ui.BeginFrame(frame);
            Panel("Tools", { 100.f, 100.f });
            ui.EndFrame();
            automation.FrameEnded();
            windows->Present(ui.Surfaces(), fonts, {});
            automation.FindWindows([this](Id surface) -> void* { return windows->Find(surface); });
        }
    }
    static void Pump() { for (MSG message; PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE);) DispatchMessageW(&message); }
    HWND Tools() const { return windows->Find(UiKit::Context::Hash("Tools", 0)); }
    // The user's mouse over `window` at a point of the main window's client area.
    void Mouse(HWND window, UINT message, WPARAM buttons, Vec2 at)
    {
        POINT point{ std::lround(at.x), std::lround(at.y) };
        MapWindowPoints(main, window, &point, 1);
        const LPARAM where = MAKELPARAM(point.x, point.y);
        if (window == main) input.HandleMessage(message, buttons, where);
        else SendMessageW(window, message, buttons, where);
    }
    Vec2 Center(const char* label)
    {
        ui.StartRecording();
        Frames(1);
        for (const RecordedWidget& widget : ui.Recorded()) if (widget.label == label) return widget.rect.Center();
        std::printf("no widget %s\n", label);
        ++failures;
        return {};
    }
    void Click(HWND window, Vec2 at)
    {
        Mouse(window, WM_MOUSEMOVE, 0, at);
        Frames(1);
        Mouse(window, WM_LBUTTONDOWN, MK_LBUTTON, at);
        Frames(1);
        CHECK(GetCapture() == main);
        Mouse(main, WM_LBUTTONUP, 0, at);
        CHECK(GetCapture() == nullptr);
        Frames(2);
    }
    void Drag(HWND window, Vec2 from, Vec2 to)
    {
        Mouse(window, WM_MOUSEMOVE, 0, from);
        Mouse(window, WM_LBUTTONDOWN, MK_LBUTTON, from);
        Frames(1);
        for (int step = 1; step <= 10; ++step)
        {
            Mouse(main, WM_MOUSEMOVE, MK_LBUTTON, from + (to - from) * (static_cast<float>(step) * .1f));
            Frames(1);
        }
        Mouse(main, WM_LBUTTONUP, 0, to);
        Frames(2);
    }
};

void DragOutAndUse(Bench& bench)
{
    bench.Frames(6);
    CHECK(!bench.Tools());
    bench.Click(bench.main, bench.Center("Press"));
    CHECK(bench.pressed == 1);
    // Out of the main window by its title bar, with the main window's capture all along.
    bench.Drag(bench.main, { 160.f, 110.f }, { 1500.f, 300.f });
    const HWND tools = bench.Tools();
    CHECK(tools && IsWindowVisible(tools));
    CHECK(GetWindow(tools, GW_OWNER) == bench.main);
    RECT place{};
    GetWindowRect(tools, &place);
    CHECK(place.left == -20000 + 1440 && place.top == -20000 + 290);
    CHECK(SendMessageW(tools, WM_MOUSEACTIVATE, 0, 0) == MA_NOACTIVATE);
    bench.Click(tools, bench.Center("Press"));
    CHECK(bench.pressed == 2);
    // Its menu is a window above it, and what commands see names the right windows.
    bench.Click(tools, bench.Center("Menu"));
    CHECK(bench.menuOpen && bench.renderer.drawn.size() == 2 && bench.renderer.drawn.front() == tools);
    const Vec2 choose = bench.Center("Choose");
    HWND menu = nullptr;
    for (const UiWindow& window : bench.automation.Snapshot().windows)
    {
        if (window.kind == UiWindowKind::Popup) menu = static_cast<HWND>(window.nativeWindow);
        if (window.name == "Tools") CHECK(window.nativeWindow == tools && window.viewport.left == window.rect.left);
    }
    CHECK(menu && menu != tools && menu != bench.main);
    bench.Click(menu, choose);
    CHECK(bench.chosen == 1 && !bench.menuOpen && !IsWindowVisible(menu));
    // The same window serves the next menu.
    bench.Click(tools, bench.Center("Menu"));
    CHECK(bench.renderer.drawn.size() == 2 && bench.renderer.drawn.back() == menu);
    bench.ui.ClosePopups();
    bench.Frames(2);
    // The pointer goes from one window to the next: a late "left" of the old one changes nothing.
    const Vec2 over = bench.Center("Press");
    bench.Mouse(bench.main, WM_MOUSEMOVE, 0, { 500.f, 500.f });
    bench.Mouse(tools, WM_MOUSEMOVE, 0, over);
    bench.input.HandleMessage(WM_MOUSELEAVE, 0, 0);
    // Without the messages that wait: the real pointer is not there, so Windows says that it left `tools` too.
    bench.Frames(1, false);
    CHECK(bench.ui.WindowUnderMouse() == "Tools");
}

void MainWindowMoves(Bench& bench)
{
    RECT before{}, after{};
    GetWindowRect(bench.Tools(), &before);
    SetWindowPos(bench.main, nullptr, -19900, -19950, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    bench.Frames(2);
    GetWindowRect(bench.Tools(), &after);
    CHECK(EqualRect(&before, &after));
}

void TypingAndComposition(Bench& bench)
{
    const HWND tools = bench.Tools();
    bench.ui.StartRecording();
    bench.Frames(1);
    Vec2 field;
    for (const RecordedWidget& widget : bench.ui.Recorded()) if (widget.kind == WidgetKind::Field) field = widget.rect.Center();
    bench.Click(tools, field);
    CHECK(bench.ui.WantsText());
    // What an input method delivers: characters, some of them two halves.
    for (const wchar_t* unit = L"a\x3042\x6F22\xD83D\xDE00z"; *unit; ++unit) bench.input.HandleMessage(WM_CHAR, *unit, 1);
    bench.Frames(3);
    CHECK(std::string(bench.text) == "a\xE3\x81\x82\xE6\xBC\xA2\xF0\x9F\x98\x80z");
    // The composition window opens at the caret.
    const HIMC own = ImmCreateContext(), previous = ImmAssociateContext(bench.main, own);
    bench.input.HandleMessage(WM_IME_STARTCOMPOSITION, 0, 0);
    if (const HIMC context = ImmGetContext(bench.main))
    {
        COMPOSITIONFORM form{};
        CHECK(ImmGetCompositionWindow(context, &form));
        CHECK(std::abs(form.ptCurrentPos.x - std::lround(bench.ui.TextCaret().x)) <= 1 && form.ptCurrentPos.x > 1400);
        ImmReleaseContext(bench.main, context);
    }
    else std::puts("no input method context on this computer: composition place not checked");
    ImmAssociateContext(bench.main, previous);
    ImmDestroyContext(own);
    bench.ui.ClearFocus();
    bench.Frames(2);
}

void DragBack(Bench& bench)
{
    const HWND tools = bench.Tools();
    const Rect rect = bench.ui.Surfaces().front().rect;
    bench.Drag(tools, rect.Min() + Vec2{ 60.f, 10.f }, { 200.f, 200.f });
    CHECK(!bench.Tools() && !IsWindowVisible(tools));
    bench.Click(bench.main, bench.Center("Press"));
    CHECK(bench.pressed == 3);
}
}

int main()
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    FontAtlas fonts;
    if (!fonts.LoadSystemFonts()) { std::puts("no fonts"); return 1; }
    const HWND foreground = GetForegroundWindow();
    {
        Bench bench(fonts);
        DragOutAndUse(bench);
        MainWindowMoves(bench);
        TypingAndComposition(bench);
        DragBack(bench);
        DWORD process = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &process);
        CHECK(process != GetCurrentProcessId() || foreground == GetForegroundWindow());
    }
    std::printf(failures ? "%d checks failed\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
