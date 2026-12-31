#pragma once

#include "Core/Model/Settings/StartupSplashSettings.h"
#include "Core/Startup/WindowPlacementStore.h"

#ifdef _WIN32
#include "Core/Platform/WinApi.h"
#endif
#include <atomic>
#include <condition_variable>
#include <optional>
#include <mutex>
#include <string>
#include <thread>

namespace Engine::Core
{
#ifdef _WIN32
// A small native window shown while the renderer and scene initialize on the
// main thread. It runs its own message loop on a separate thread, so it stays
// responsive and can be dragged (anywhere on it) during long startup stages;
// the main window then opens where the splash was left (PlaceWindow).
// With a placement key it opens centred on where that main window was last
// left (WindowPlacementStore), otherwise on the monitor under the mouse.
// The settings can make it fill the place of the game's window instead (StartupSplashSettings).
// Background launches
// (LaunchActivation) show it without focus and never topmost, hidden ones not at all.
class StartupSplash
{
public:
    // instance: the HINSTANCE on Windows. windowWidth, windowHeight: the main window's picture, for a
    // splash that fills it.
    StartupSplash(void* instance, std::wstring title,
        const std::wstring& backgroundPath = {}, std::wstring placementKey = {},
        const Engine::Model::StartupSplashSettings& look = {}, int windowWidth = 0, int windowHeight = 0);
    ~StartupSplash();
    StartupSplash(const StartupSplash&) = delete;
    StartupSplash& operator=(const StartupSplash&) = delete;

    void SetProgress(float fraction, std::wstring status);
    // Positions the hidden main window before it is shown and returns the
    // show command to use. It goes back to its saved placement (size too
    // when restoreSize, and maximized), unless the user dragged the splash:
    // then it is centred on the splash, on the splash's monitor.
    int PlaceWindow(void* window, bool restoreSize) const;
    void HoldAboveMainWindow();
    // Closes the splash, or, while shaders are compiling (ShaderCompileProgress),
    // leaves it up showing them until they have been quiet for a moment; the
    // main window behind it would only show a frozen frame meanwhile.
    void Close();

private:
    static LRESULT CALLBACK WindowProc(HWND window, UINT message,
        WPARAM wParam, LPARAM lParam);
    void ThreadMain(HINSTANCE instance);
    void Paint(HDC dc);
    void OnTimer(HWND window);
    void OnFadeTimer(HWND window);
    void PlaceOverMainWindow(HWND window, POINT center);

    std::thread m_thread;
    std::mutex m_mutex;
    std::condition_variable m_created;
    bool m_ready = false;
    HWND m_window = nullptr;
    std::wstring m_title;
    std::wstring m_status = L"Starting...";
    std::wstring m_backgroundPath;
    std::optional<SavedWindowPlacement> m_saved;
    Engine::Model::StartupSplashSettings m_look;
    int m_width = 640, m_height = 360;
    ULONGLONG m_fadeStart = 0;      // splash thread only; 0: not fading
    std::atomic<bool> m_userMoved{ false };
    bool m_closeWhenIdle = false;   // splash thread only
    bool m_showedCompile = false;   // splash thread only
    float m_progress = 0.0f;
    ULONG_PTR m_gdiplusToken = 0;
    void* m_background = nullptr;
};
#else
// Other systems have no window of their own for it yet: the game's window opens
// when its first frame is there.
class StartupSplash
{
public:
    StartupSplash(void*, std::wstring, const std::wstring& = {}, std::wstring placementKey = {},
        const Engine::Model::StartupSplashSettings& = {}, int = 0, int = 0)
        : m_saved(placementKey.empty() ? std::nullopt : LoadWindowPlacement(placementKey)) {}
    // In a browser the page shows it; elsewhere there is no splash.
    void SetProgress(float fraction, std::wstring status);
    // window: the SDL_Window. The show command is as on Windows (IGameWindow::Show).
    int PlaceWindow(void* window, bool restoreSize) const;
    void HoldAboveMainWindow() {}
    void Close() { SetProgress(1.f, {}); }

private:
    std::optional<SavedWindowPlacement> m_saved;
};
#endif
}
