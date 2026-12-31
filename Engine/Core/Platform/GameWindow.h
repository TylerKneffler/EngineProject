#pragma once

#include "Core/Input/NativeInputSnapshot.h"
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Engine::Core
{
// The standalone game's window and the input that arrives at it. One class per
// way to get a window: Win32 (Core/Window.h) and SDL3, which every other system
// uses. The editor's window stays Core/Window.h.
class IGameWindow
{
public:
    virtual ~IGameWindow() = default;

    // Once per turn of the loop, after the window's messages.
    std::function<void()> OnUpdate;
    // Between frames, when the size in pixels has changed.
    std::function<void(uint32_t width, uint32_t height)> OnResize;
    // A phone puts the game aside (true) or shows it again (false): no frames in between.
    std::function<void(bool paused)> OnPause;

    virtual const char* GetSystemName() const = 0;
    // What the renderers draw to: the HWND on Windows.
    virtual void* GetNativeHandle() const = 0;
    virtual uint32_t GetWidth() const = 0;
    virtual uint32_t GetHeight() const = 0;

    // Created hidden. showCommand: ShowNormally, ShowMaximized or another of
    // Windows' SW_* commands (StartupSplash::PlaceWindow gives it).
    static constexpr int ShowNormally = 10, ShowMaximized = 3;
    virtual void Show(int showCommand) = 0;
    virtual void Hide() = 0;
    virtual bool IsVisible() const = 0;
    virtual bool IsFocused() const = 0;
    // The window's monitor without a border, or back to where it was.
    virtual void SetFullscreen(bool on) = 0;
    // The top left corner of the window, on the desktop.
    virtual void SetPosition(int x, int y) = 0;
    // Where the window is when it closes is saved under this key (WindowPlacementStore).
    virtual void SetPlacementKey(std::wstring key) = 0;

    // The input since the last call; once a frame.
    virtual NativeInputSnapshot CaptureInput() = 0;
    // What the game asked of the cursor during the tick that used this snapshot.
    virtual void ApplyCursorRequests(const NativeInputSnapshot& snapshot) = 0;
    // The devices now, whatever the snapshots say: only while the window has the
    // focus. For the application's own keys (overlay, benchmark viewer).
    virtual bool IsKeyDown(int key) const = 0;
    virtual bool GetClientCursor(NativePoint& cursor) const = 0;

    // Runs until the window is closed or Quit; returns the exit code.
    virtual int Run() = 0;
    virtual void Quit(int exitCode) = 0;
    // As if the user had closed it.
    virtual void RequestClose() = 0;
};

struct GameWindowOptions
{
    std::string system;         // one of GameWindowSystems(); unknown: the first
    void* instance = nullptr;   // Windows: the HINSTANCE
    std::wstring title;
    uint32_t width = 1280, height = 720;
};

// The systems this build has, the default first ("Win32", "SDL3").
const std::vector<std::string>& GameWindowSystems();
// Throws std::runtime_error when there is no window to be had.
std::unique_ptr<IGameWindow> CreateGameWindow(const GameWindowOptions& options);
}
