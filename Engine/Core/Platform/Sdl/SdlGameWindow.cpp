#ifdef ENGINE_SDL3_ENABLED
#include "Core/Platform/GameWindowSystems.h"
#include "Core/Platform/WindowThread.h"
#include "Core/Platform/Sdl/SdlInput.h"
#define SDL_MAIN_HANDLED    // the engine has its own entry point
#include <SDL3/SDL_main.h>
#include "Core/Startup/LaunchActivation.h"
#include "Core/Startup/WindowPlacementStore.h"

#include "Core/Startup/StartupSplash.h"
#include "Core/UI/SafeArea.h"
#include <cmath>
#include <condition_variable>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <stdexcept>
#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#endif

namespace Engine::Core
{
namespace
{
std::runtime_error SdlError(const char* what)
{
    return std::runtime_error(std::string(what) + ": " + SDL_GetError());
}

class SdlGameWindow final : public IGameWindow
{
public:
    explicit SdlGameWindow(const GameWindowOptions& options)
    {
        SDL_SetMainReady();
        // As the Win32 window: the click that gives the window the focus counts,
        // and a game does not keep the screen saver away by itself.
        SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
        SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "1");
        // Android's back button is Escape (SdlInput), not the end of the game.
        SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) throw SdlError("SDL_Init");
        // A game without controllers is still a game.
        m_hasGamepads = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
        if (!m_hasGamepads) std::cerr << "[Window] No controllers: " << SDL_GetError() << '\n';
        m_window = SDL_CreateWindow(std::filesystem::path(options.title).u8string().c_str(),
            static_cast<int>(options.width), static_cast<int>(options.height),
            SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SurfaceFlag);
        if (!m_window)
        {
            const std::runtime_error error = SdlError("SDL_CreateWindow");
            QuitSystems();
            throw error;
        }
        // These come while SDL waits for the game to be shown again, before any later event.
        SDL_AddEventWatch(OnAppEvent, this);
        ReadSize(m_width, m_height);
        ReadSafeArea();
        const int version = SDL_GetVersion();
        std::cout << "[Window] SDL " << SDL_VERSIONNUM_MAJOR(version) << '.' << SDL_VERSIONNUM_MINOR(version) << '.'
            << SDL_VERSIONNUM_MICRO(version) << ", " << SDL_GetCurrentVideoDriver() << ", " << m_width << 'x' << m_height << '\n';
    }

    ~SdlGameWindow() override
    {
        SDL_RemoveEventWatch(OnAppEvent, this);
        SavePlacement();
        SetLook(false);
        m_input.reset();    // closes the controllers
        SDL_DestroyWindow(m_window);
        QuitSystems();
    }

    const char* GetSystemName() const override { return "SDL3"; }
    void* GetNativeHandle() const override
    {
#ifdef _WIN32
        return SDL_GetPointerProperty(SDL_GetWindowProperties(m_window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
#else
        return m_window;
#endif
    }
    uint32_t GetWidth() const override { return m_width; }
    uint32_t GetHeight() const override { return m_height; }

    void Show(int showCommand) override
    {
#ifdef _WIN32
        // Without taking the focus in a background launch.
        ShowStartupWindow(static_cast<HWND>(GetNativeHandle()), showCommand);
#else
        if (IsHiddenLaunch()) return;
        SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, IsBackgroundLaunch() ? "0" : "1");
        SDL_ShowWindow(m_window);
        if (showCommand == ShowMaximized) SDL_MaximizeWindow(m_window);
#endif
    }
    void Hide() override { SDL_HideWindow(m_window); }
    bool IsVisible() const override { return (SDL_GetWindowFlags(m_window) & SDL_WINDOW_HIDDEN) == 0; }
    bool IsFocused() const override { return (SDL_GetWindowFlags(m_window) & SDL_WINDOW_INPUT_FOCUS) != 0; }

    void SetFullscreen(bool on) override
    {
#ifdef __EMSCRIPTEN__
        // SDL would resize the page's canvas, which is this thread's here. The canvas fills the
        // page, so the page goes; only after a click or a key, else the browser refuses.
        MAIN_THREAD_ASYNC_EM_ASM({
            const change = !!$0 === !!document.fullscreenElement ? null
                : $0 ? document.documentElement.requestFullscreen() : document.exitFullscreen();
            if (change) change.catch(error => console.warn('[Window] Fullscreen: ' + error.message));
        }, on);
        return;
#elif defined(__ANDROID__)
        on = true;      // a phone's game has the whole screen
#endif
        if (on == ((SDL_GetWindowFlags(m_window) & SDL_WINDOW_FULLSCREEN) != 0)) return;
        if (!SDL_SetWindowFullscreen(m_window, on)) std::cerr << "[Window] Fullscreen: " << SDL_GetError() << '\n';
        else SDL_SyncWindow(m_window);
    }
    void SetPosition(int x, int y) override
    {
        int top = 0, left = 0;  // SDL places the picture, not the frame around it
        SDL_GetWindowBordersSize(m_window, &top, &left, nullptr, nullptr);
        SDL_SetWindowPosition(m_window, x + left, y + top);
    }
    void SetPlacementKey(std::wstring key) override { m_placementKey = std::move(key); }

    NativeInputSnapshot CaptureInput() override
    {
        NativeInputSnapshot snapshot;
        snapshot.focused = IsFocused();
        if (const bool typing = IsTextInputWanted(); typing != m_typing)
        {
            m_typing = typing;
            typing ? SDL_StartTextInput(m_window) : SDL_StopTextInput(m_window);
        }
        snapshot.hasTypedText = m_typing;
        m_input->Fill(snapshot, snapshot.focused);
        snapshot.clientWidth = m_width;
        snapshot.clientHeight = m_height;
        int left = 0, top = 0, width = 0, height = 0;
        if (!SDL_GetWindowPosition(m_window, &left, &top) || !SDL_GetWindowSize(m_window, &width, &height)) return snapshot;
        snapshot.center = { left + width / 2, top + height / 2 };
        snapshot.hasCenter = width > 0 && height > 0;
        if (m_look)
            snapshot.cursor = snapshot.center;  // the motion is in the raw counts
        else
        {
            snapshot.cursor = ScreenCursor(left, top);
        }
        snapshot.clientCursor = ToClient(snapshot.cursor, left, top);
        snapshot.cursorInWindow = snapshot.focused && snapshot.clientCursor.x >= 0 && snapshot.clientCursor.y >= 0 &&
            snapshot.clientCursor.x < static_cast<int32_t>(m_width) && snapshot.clientCursor.y < static_cast<int32_t>(m_height);
        return snapshot;
    }

    void ApplyCursorRequests(const NativeInputSnapshot& snapshot) override
    {
        if (snapshot.synthetic) return;
        if (snapshot.cursorVisible) m_cursorWanted = *snapshot.cursorVisible;
        // Mouse look hides the cursor and puts it back in the middle every tick:
        // here that is SDL's relative mode, which gives the mouse's own counts and
        // is all that Wayland and the web allow. A few ticks may pass without the
        // request (a frame without an update).
        m_ticksWithoutLook = snapshot.cursorPositionRequested ? 0 : m_ticksWithoutLook + 1;
        SetLook(!m_cursorWanted && m_ticksWithoutLook < TicksToKeepLook && (m_look || snapshot.cursorPositionRequested));
        if (m_look) return;
        if (snapshot.cursorPositionRequested)
            SDL_WarpMouseGlobal(static_cast<float>(snapshot.requestedCursorPosition.x),
                static_cast<float>(snapshot.requestedCursorPosition.y));
        ShowCursor(m_cursorWanted);
    }

    bool IsKeyDown(int key) const override { return IsFocused() && m_input->IsKeyDown(key); }
    bool GetClientCursor(NativePoint& cursor) const override
    {
        int left = 0, top = 0;
        if (!SDL_GetWindowPosition(m_window, &left, &top)) return false;
        cursor = ToClient(ScreenCursor(left, top), left, top);
        return true;
    }

    int Run() override
    {
#ifdef __EMSCRIPTEN__
        // The browser calls for each picture, on the window's thread; the game's own waits here.
        RunOnWindowThread([this]
            { emscripten_set_main_loop_arg([](void* window) { static_cast<SdlGameWindow*>(window)->TurnInPage(); }, this, 0, false); });
        std::unique_lock lock(m_endMutex);
        m_end.wait(lock, [this] { return m_ended; });
        if (m_failure) std::rethrow_exception(m_failure);
#else
        while (Turn()) {}
#endif
        SavePlacement();
        return m_exitCode;
    }

    void Quit(int exitCode) override
    {
        m_quit = true;
        m_exitCode = exitCode;
    }
    void RequestClose() override { Quit(0); }

private:
    // One round of messages and one frame; false once the window is to close.
    bool Turn()
    {
        SDL_Event event;
        while (SDL_PollEvent(&event)) Handle(event);
        if (m_quit) return false;
        // Between frames, where no GPU work is under way.
        uint32_t width = 0, height = 0;
        ReadSize(width, height);
        if (width && height && (width != m_width || height != m_height))
        {
            m_width = width;
            m_height = height;
            if (OnResize) OnResize(width, height);
            ReadSafeArea();
        }
        if (OnUpdate) OnUpdate();
        return true;
    }

#ifdef __EMSCRIPTEN__
    void TurnInPage()
    {
        std::exception_ptr failure;
        try { if (Turn()) return; }
        catch (...) { failure = std::current_exception(); }
        emscripten_cancel_main_loop();
        std::lock_guard lock(m_endMutex);
        m_failure = failure;
        m_ended = true;
        m_end.notify_one();
    }
    std::mutex m_endMutex;
    std::condition_variable m_end;
    std::exception_ptr m_failure;
    bool m_ended = false;
#endif

    // left, top: the window's place, which the cursor's in the window is added to in a browser.
    // The one on the screen is a question to the page there, a wait in every frame.
    static NativePoint ScreenCursor([[maybe_unused]] int left, [[maybe_unused]] int top)
    {
        float x = 0.f, y = 0.f;
#ifdef __EMSCRIPTEN__
        SDL_GetMouseState(&x, &y);
        x += left;
        y += top;
#else
        SDL_GetGlobalMouseState(&x, &y);
#endif
        return { static_cast<int32_t>(std::floor(x)), static_cast<int32_t>(std::floor(y)) };
    }

    static bool SDLCALL OnAppEvent(void* window, SDL_Event* event)
    {
        const bool paused = event->type == SDL_EVENT_DID_ENTER_BACKGROUND;
        const auto& onPause = static_cast<SdlGameWindow*>(window)->OnPause;
        if (onPause && (paused || event->type == SDL_EVENT_DID_ENTER_FOREGROUND)) onPause(paused);
        return true;
    }

    static constexpr int TicksToKeepLook = 30;
#ifdef _WIN32
    static constexpr SDL_WindowFlags SurfaceFlag = 0;   // the renderers take the HWND
#elif defined(__EMSCRIPTEN__)
    static constexpr SDL_WindowFlags SurfaceFlag = SDL_WINDOW_FILL_DOCUMENT;   // the canvas is the page
#elif defined(__ANDROID__)
    static constexpr SDL_WindowFlags SurfaceFlag = SDL_WINDOW_VULKAN | SDL_WINDOW_FULLSCREEN;   // without the system's bars
#else
    static constexpr SDL_WindowFlags SurfaceFlag = SDL_WINDOW_VULKAN;
#endif

    void Handle(const SDL_Event& event)
    {
        m_input->Handle(event);
        switch (event.type)
        {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            Quit(0);
            break;
        case SDL_EVENT_KEY_DOWN:
            // Escape always gives the cursor back, whatever the game does with it.
            if (event.key.scancode == SDL_SCANCODE_ESCAPE && !event.key.repeat) ReleaseCursor();
            break;
        case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED:
            ReadSafeArea();
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            ReleaseCursor();
            break;
        default: break;
        }
    }

    void ReleaseCursor()
    {
        m_cursorWanted = true;
        SetLook(false);
        ShowCursor(true);
    }

    void SetLook(bool on)
    {
        if (on == m_look) return;
        if (!SDL_SetWindowRelativeMouseMode(m_window, on) && on)
        {
            if (!m_saidNoLook) std::cerr << "[Window] No raw mouse motion: " << SDL_GetError() << '\n';
            m_saidNoLook = true;
            return;     // the cursor's offset from the middle still works
        }
        m_look = on;
        m_input->SetRawMouse(on);
    }

    static void ShowCursor(bool visible)
    {
        if (SDL_CursorVisible() == visible) return;
        if (visible) SDL_ShowCursor();
        else SDL_HideCursor();
    }

    NativePoint ToClient(NativePoint desktop, int left, int top) const
    {
        const float density = SDL_GetWindowPixelDensity(m_window);
        const float scale = density > 0.f ? density : 1.f;
        return { static_cast<int32_t>(static_cast<float>(desktop.x - left) * scale),
            static_cast<int32_t>(static_cast<float>(desktop.y - top) * scale) };
    }

    // Not while minimized: a size of nothing is no size for a swap chain.
    void ReadSize(uint32_t& width, uint32_t& height) const
    {
        int w = 0, h = 0;
        if ((SDL_GetWindowFlags(m_window) & SDL_WINDOW_MINIMIZED) != 0 || !SDL_GetWindowSizeInPixels(m_window, &w, &h)) return;
        width = static_cast<uint32_t>(w > 0 ? w : 0);
        height = static_cast<uint32_t>(h > 0 ? h : 0);
    }

    void ReadSafeArea() const
    {
        SDL_Rect area{};
        int width = 0, height = 0;
        if (!SDL_GetWindowSafeArea(m_window, &area) || !SDL_GetWindowSize(m_window, &width, &height) || width <= 0 || height <= 0) return;
        const float w = static_cast<float>(width), h = static_cast<float>(height);
        Engine::UI::SetSafeAreaInsets({ area.x / w, area.y / h, (width - area.x - area.w) / w, (height - area.y - area.h) / h });
    }

    void SavePlacement()
    {
        if (m_placementKey.empty()) return;
        SetFullscreen(false);   // the placement to save is the window's own
#ifdef _WIN32
        SaveWindowPlacement(m_placementKey, static_cast<HWND>(GetNativeHandle()));
#elif !defined(__EMSCRIPTEN__) && !defined(__ANDROID__)
        SavedWindowPlacement placement;
        placement.maximized = (SDL_GetWindowFlags(m_window) & SDL_WINDOW_MAXIMIZED) != 0;
        if (placement.maximized) SDL_RestoreWindow(m_window), SDL_SyncWindow(m_window);
        int x = 0, y = 0, width = 0, height = 0;
        if (SDL_GetWindowPosition(m_window, &x, &y) && SDL_GetWindowSize(m_window, &width, &height))
        {
            placement.bounds = { x, y, x + width, y + height };
            SaveWindowPlacement(m_placementKey, placement);
        }
#endif
        m_placementKey.clear();
    }

    void QuitSystems()
    {
        if (m_hasGamepads) SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }

    SDL_Window* m_window = nullptr;
    std::unique_ptr<SdlInput> m_input = std::make_unique<SdlInput>();
    std::wstring m_placementKey;
    uint32_t m_width = 0, m_height = 0;
    int m_exitCode = 0;
    int m_ticksWithoutLook = 0;
    bool m_quit = false;
    bool m_hasGamepads = false;
    bool m_cursorWanted = true;     // what the game last asked for
    bool m_look = false;            // relative mode
    bool m_saidNoLook = false;
    bool m_typing = false;          // the system gives typed text
};
}

#ifndef _WIN32
void StartupSplash::SetProgress(float fraction, std::wstring status)
{
#ifdef __EMSCRIPTEN__
    const std::string text = std::filesystem::path(status).u8string();
    MAIN_THREAD_EM_ASM({ if (Module['onGameProgress']) Module['onGameProgress']($0, UTF8ToString($1)); }, fraction, text.c_str());
#else
    (void)fraction, (void)status;
#endif
}

int StartupSplash::PlaceWindow(void* window, bool restoreSize) const
{
    if (!m_saved || !window) return IGameWindow::ShowNormally;
    auto* sdl = static_cast<SDL_Window*>(window);
    const SDL_Rect wanted{ static_cast<int>(m_saved->bounds.left), static_cast<int>(m_saved->bounds.top),
        static_cast<int>(m_saved->bounds.right - m_saved->bounds.left), static_cast<int>(m_saved->bounds.bottom - m_saved->bounds.top) };
    // Not where no monitor is any more. Wayland decides on its own and ignores this.
    if (SDL_GetDisplayForRect(&wanted))
    {
        SDL_Rect area{};
        if (SDL_GetDisplayUsableBounds(SDL_GetDisplayForRect(&wanted), &area) && SDL_HasRectIntersection(&wanted, &area))
            SDL_SetWindowPosition(sdl, wanted.x, wanted.y);
        if (restoreSize) SDL_SetWindowSize(sdl, wanted.w, wanted.h);
    }
    return m_saved->maximized ? IGameWindow::ShowMaximized : IGameWindow::ShowNormally;
}
#endif

std::unique_ptr<IGameWindow> CreateSdlGameWindow(const GameWindowOptions& options)
{
    return std::make_unique<SdlGameWindow>(options);
}
}
#endif
