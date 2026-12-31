#ifdef _WIN32
#include "Core/Platform/GameWindowSystems.h"
#include "Core/Platform/Win32/Win32Input.h"
#include "Core/Window.h"

namespace Engine::Core
{
namespace
{
// Core/Window.h as the game's window.
class Win32GameWindow final : public IGameWindow
{
public:
    explicit Win32GameWindow(const GameWindowOptions& options)
        : m_window(static_cast<HINSTANCE>(options.instance), options.title.c_str(), options.width, options.height)
    {
        m_window.OnUpdate = [this] { if (OnUpdate) OnUpdate(); };
        m_window.OnResize = [this](uint32_t width, uint32_t height) { if (OnResize) OnResize(width, height); };
    }

    const char* GetSystemName() const override { return "Win32"; }
    void* GetNativeHandle() const override { return m_window.GetHWND(); }
    uint32_t GetWidth() const override { return m_window.GetWidth(); }
    uint32_t GetHeight() const override { return m_window.GetHeight(); }

    void Show(int showCommand) override { m_window.Show(showCommand); }
    void Hide() override { ShowWindow(m_window.GetHWND(), SW_HIDE); }
    bool IsVisible() const override { return IsWindowVisible(m_window.GetHWND()) != FALSE; }
    bool IsFocused() const override { return GetForegroundWindow() == m_window.GetHWND(); }
    void SetFullscreen(bool on) override { m_window.SetFullscreen(on); }
    void SetPosition(int x, int y) override { SetWindowPos(m_window.GetHWND(), nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE); }
    void SetPlacementKey(std::wstring key) override { m_window.SetPlacementKey(std::move(key)); }

    NativeInputSnapshot CaptureInput() override { return CaptureNativeInput(m_window.GetHWND()); }
    void ApplyCursorRequests(const NativeInputSnapshot& snapshot) override { ApplyNativeCursorRequests(snapshot); }
    bool IsKeyDown(int key) const override { return IsFocused() && (GetAsyncKeyState(key) & 0x8000) != 0; }
    bool GetClientCursor(NativePoint& cursor) const override
    {
        POINT point{};
        if (!GetCursorPos(&point) || !ScreenToClient(m_window.GetHWND(), &point)) return false;
        cursor = { point.x, point.y };
        return true;
    }

    int Run() override { return m_window.Run(); }
    void Quit(int exitCode) override { PostQuitMessage(exitCode); }
    void RequestClose() override { PostMessageW(m_window.GetHWND(), WM_CLOSE, 0, 0); }

private:
    Window m_window;
};
}

std::unique_ptr<IGameWindow> CreateWin32GameWindow(const GameWindowOptions& options)
{
    return std::make_unique<Win32GameWindow>(options);
}
}
#endif
