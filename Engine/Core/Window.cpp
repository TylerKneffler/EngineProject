#ifdef _WIN32
#include "Core/Window.h"
#include "Core/Platform/Win32/Win32Input.h"
#include <shellapi.h>
#include "Core/Startup/LaunchActivation.h"
#include "Core/Startup/WindowPlacementStore.h"

namespace Engine::Core
{
namespace
{
bool IsClientMouseButtonDown(UINT message)
{
    return message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK ||
        message == WM_RBUTTONDOWN || message == WM_RBUTTONDBLCLK ||
        message == WM_MBUTTONDOWN || message == WM_MBUTTONDBLCLK ||
        message == WM_XBUTTONDOWN || message == WM_XBUTTONDBLCLK;
}

void ReleaseInputFocus(bool clearKeyboardFocus)
{
    ReleaseCapture();
    ClipCursor(nullptr);
    CURSORINFO cursorInfo { sizeof(CURSORINFO) };
    if (!GetCursorInfo(&cursorInfo) ||
        (cursorInfo.flags & CURSOR_SHOWING) == 0)
    {
        while (ShowCursor(TRUE) < 0)
        {
        }
    }
    if (clearKeyboardFocus)
    {
        // Clear keyboard focus without activating another application. A click
        // in the engine window restores focus and lets gameplay recapture.
        SetFocus(nullptr);
    }
}
}

// ---------------------------------------------------------------------------
// Instance forwarding via GWLP_USERDATA
//
// Win32 requires WndProc to be a free/static function, but we want access to
// the Window instance from inside it. The trick:
//   1. Pass 'this' as the lpCreateParams argument to CreateWindowExW.
//   2. In WM_NCCREATE (the very first message, delivered synchronously during
//      CreateWindowExW before the call returns), cast lParam to CREATESTRUCTW*
//      and read lpCreateParams to get the Window*.
//   3. Store that pointer in GWLP_USERDATA — a 64-bit user-data slot that
//      Win32 reserves on every HWND for exactly this purpose.
//   4. On every subsequent message, retrieve the pointer with
//      GetWindowLongPtrW and cast back to Window*.
// ---------------------------------------------------------------------------

Window::Window(HINSTANCE hInstance, const wchar_t* title, uint32_t width, uint32_t height)
    : m_width(width), m_height(height)
{
    const wchar_t* className = L"EngineWindowClass";

    // ---- Register window class ----
    // A WNDCLASSEXW describes shared properties for all windows created from
    // this class. Key fields:
    //   cbSize        — must be sizeof(WNDCLASSEXW); Win32 uses it for
    //                   versioning (it won't accept a wrong size).
    //   style         — CS_HREDRAW | CS_VREDRAW force a full repaint when
    //                   the window is resized horizontally or vertically.
    //   lpfnWndProc   — pointer to our static WndProc callback.
    //   hInstance     — the EXE module that owns this class.
    //   hCursor       — default cursor shape (IDC_ARROW = standard pointer).
    //   lpszClassName — unique string that names the class; CreateWindowExW
    //                   references it by this name.
    //
    // RegisterClassExW only needs to be called once per class name per process.
    // In a real engine you would check the return value or guard against
    // double-registration, but for a single-window app this is fine.
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInstance;
    wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    // If Windows paints before the swap chain is visible, use the same dark
    // fallback as the renderer instead of flashing an empty white client area.
    wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    // Resource 1 is supplied by the executable when an .ico is configured.
    // Use the standard application icon for builds without one.
    wc.hIcon         = LoadIconW(hInstance, MAKEINTRESOURCEW(1));
    if (!wc.hIcon)
        wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    // The title bar's: the size drawn for it, else Windows shrinks the large one.
    wc.hIconSm = static_cast<HICON>(LoadImageW(hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    if (!wc.hIconSm)
        wc.hIconSm = wc.hIcon;
    wc.lpszClassName = className;
    RegisterClassExW(&wc);

    // ---- Compute client-area-accurate window size ----
    // WS_OVERLAPPEDWINDOW windows have a title bar, resize borders, and system
    // menu — all of which eat into the total window rectangle. AdjustWindowRect
    // inflates a desired client rect to the full window rect, so that after the
    // OS subtracts the non-client decoration, the remaining client area is
    // exactly width x height pixels.
    RECT rc = { 0, 0, static_cast<LONG>(width), static_cast<LONG>(height) };
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);

    // ---- Create the window ----
    // CreateWindowExW allocates the kernel HWND object, registers the class,
    // and sends WM_NCCREATE / WM_CREATE to WndProc before returning. Passing
    // 'this' as the last argument (lpCreateParams) lets WndProc retrieve the
    // Window* during WM_NCCREATE via CREATESTRUCTW::lpCreateParams.
    //
    // CW_USEDEFAULT lets Windows choose the initial position automatically,
    // tiling new windows across the screen in a staircase pattern.
    m_hwnd = CreateWindowExW(
        0, className, title,
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT,
        rc.right - rc.left, rc.bottom - rc.top,
        nullptr, nullptr, hInstance, this   // pass 'this' as lpCreateParams
    );

    if (!m_hwnd)
        throw std::runtime_error("Failed to create window.");

    DragAcceptFiles(m_hwnd, TRUE);

    // Note: We do NOT call ShowWindow here. The window will be shown after
    // the caller has wired up all callbacks (OnUpdate, OnResize, WndProcHook).
    // This prevents Windows from sending messages before the callbacks are ready.
}

Window::~Window()
{
    if (m_hwnd)
        DestroyWindow(m_hwnd);
}

void Window::SetFullscreen(bool on)
{
    if (!m_hwnd || on == m_fullscreen)
        return;
    const LONG_PTR style = GetWindowLongPtrW(m_hwnd, GWL_STYLE);
    if (on)
    {
        m_windowedPlacement.length = sizeof(m_windowedPlacement);
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        if (!GetWindowPlacement(m_hwnd, &m_windowedPlacement) ||
            !GetMonitorInfoW(MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONEAREST), &monitor))
            return;
        m_fullscreen = true;
        SetWindowLongPtrW(m_hwnd, GWL_STYLE, style & ~static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW));
        const RECT& area = monitor.rcMonitor;
        SetWindowPos(m_hwnd, nullptr, area.left, area.top, area.right - area.left, area.bottom - area.top,
            SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        return;
    }
    m_fullscreen = false;
    SetWindowLongPtrW(m_hwnd, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
    SetWindowPlacement(m_hwnd, &m_windowedPlacement);
    SetWindowPos(m_hwnd, nullptr, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
}

void Window::ReleaseGameplayInput()
{
    ReleaseInputFocus(false);
}

void Window::Show(int showCommand)
{
    if (!m_hwnd)
        return;

    // SW_SHOWDEFAULT honours any show-state flags passed on the command line
    // (e.g. minimised or maximised start). Background launches show the
    // window without focus, behind the app the user is working in
    // (LaunchActivation). UpdateWindow sends WM_PAINT immediately so the
    // window appears painted before the first frame runs.
    ShowStartupWindow(m_hwnd, showCommand);
    UpdateWindow(m_hwnd);
}

int Window::Run()
{
    OutputDebugStringA("[Window::Run] Entering message loop\n");
    // ---- Game-style message loop ----
    // A traditional Win32 loop uses GetMessage(), which blocks the thread when
    // the queue is empty. That is fine for event-driven apps (text editors,
    // dialogs) but wrong for a renderer that must produce frames continuously.
    //
    // PeekMessage(PM_REMOVE) is non-blocking: it dequeues and removes one
    // message if one is available, or returns FALSE immediately if the queue
    // is empty. We drain the entire queue in an inner loop, then fall through
    // to OnUpdate() for the frame work.
    //
    // WM_QUIT is special — it is never sent to WndProc. GetMessage/PeekMessage
    // return it directly. We check for it here and exit the loop, returning
    // the embedded exit code (wParam) to the caller (typically WinMain).
    //
    // TranslateMessage   — converts WM_KEYDOWN + VK_* into WM_CHAR messages
    //                      for text input. Harmless to call for non-key msgs.
    // DispatchMessageW   — routes the message to WndProc for the target HWND.
    MSG msg{};
    while (true)
    {
        if (OnInputBegin)
            OnInputBegin();

        // Drain all pending messages without blocking.
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_QUIT)
                return static_cast<int>(msg.wParam);

            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        if (OnInputEnd)
            OnInputEnd();

        // ---- Deferred resize ----
        // WM_SIZE is processed above inside DispatchMessageW, which writes
        // m_pendingWidth/Height and sets m_resizePending. We apply the resize
        // here, after the queue is empty and outside any WndProc call stack,
        // so there is no risk of re-entrant Present() / FlushGPU() calls.
        if (m_resizePending)
        {
            m_resizePending = false;
            m_width  = m_pendingWidth;
            m_height = m_pendingHeight;
            if (OnResize)
            {
                OnResize(m_width, m_height);
            }
        }

        // No pending messages — run one frame.
        if (OnUpdate)
        {
            OnUpdate();
        }
    }
}

bool Window::MessageRequestsRedraw(UINT message)
{
    if ((message >= WM_MOUSEFIRST && message <= WM_MOUSELAST) ||
        (message >= WM_KEYFIRST && message <= WM_KEYLAST) ||
        (message >= WM_POINTERUPDATE && message <= WM_POINTERLEAVE))
    {
        return true;
    }

    switch (message)
    {
        case WM_INPUT:
        case WM_INPUT_DEVICE_CHANGE:
        case WM_TOUCH:
        case WM_GESTURE:
        case WM_GESTURENOTIFY:
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
        case WM_ACTIVATE:
        case WM_ACTIVATEAPP:
        case WM_CAPTURECHANGED:
        case WM_CANCELMODE:
        case WM_SIZE:
        case WM_MOVE:
        case WM_PAINT:
        case WM_DISPLAYCHANGE:
        case WM_DPICHANGED:
        case WM_THEMECHANGED:
        case WM_SETTINGCHANGE:
            return true;
        default:
            return false;
    }
}

LRESULT CALLBACK Window::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    // ---- Instance pointer setup (WM_NCCREATE) ----
    // WM_NCCREATE is the first message dispatched to a new window, sent
    // synchronously during CreateWindowExW before that call returns. lParam
    // points to a CREATESTRUCTW whose lpCreateParams field holds whatever was
    // passed as the last argument to CreateWindowExW — our Window*.
    //
    // We store it in GWLP_USERDATA immediately so it is available for every
    // subsequent message, including WM_CREATE which follows right after.
    if (msg == WM_NCCREATE)
    {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }

    // Retrieve the instance pointer. May be nullptr for very early messages
    // (before WM_NCCREATE), but those fall through to DefWindowProcW anyway.
    auto* self = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    // Trackpads do not always expose a reliable two-finger right click. Treat
    // Alt+left-click as a right-button gesture before forwarding input to the
    // UI backend. Keeping the gesture active through mouse-up also preserves
    // right-button dragging if Alt is released before the trackpad click.
    if (self)
    {
        const bool altDown = (GetKeyState(VK_MENU) & 0x8000) != 0;
        if ((msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK) && altDown)
        {
            self->m_altLeftClickActive = true;
            msg = (msg == WM_LBUTTONDBLCLK) ? WM_RBUTTONDBLCLK : WM_RBUTTONDOWN;
            wParam = (wParam & ~static_cast<WPARAM>(MK_LBUTTON)) | MK_RBUTTON;
        }
        else if (msg == WM_MOUSEMOVE && self->m_altLeftClickActive)
        {
            wParam = (wParam & ~static_cast<WPARAM>(MK_LBUTTON)) | MK_RBUTTON;
        }
        else if (msg == WM_LBUTTONUP && self->m_altLeftClickActive)
        {
            self->m_altLeftClickActive = false;
            msg = WM_RBUTTONUP;
            wParam &= ~(static_cast<WPARAM>(MK_LBUTTON) | MK_RBUTTON);
        }
        else if (msg == WM_CANCELMODE || msg == WM_KILLFOCUS || msg == WM_CAPTURECHANGED)
        {
            self->m_altLeftClickActive = false;
        }
    }

    // Escape deliberately clears native keyboard focus so gameplay releases
    // its input lock. The UI consumes client clicks before DefWindowProc gets a
    // chance to restore that focus, which can leave a visually focused Game
    // panel with GetFocus() still null. Restore the HWND first so the same
    // click that refocuses the Game view can resume controller input.
    if (self && IsClientMouseButtonDown(msg) && GetFocus() != hwnd)
        SetFocus(hwnd);
    
    if (self && msg == WM_DROPFILES)
    {
        HDROP drop = reinterpret_cast<HDROP>(wParam);
        POINT dropPoint{};
        if (DragQueryPoint(drop, &dropPoint))
            ClientToScreen(hwnd, &dropPoint);
        else
            GetCursorPos(&dropPoint);
        const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        std::vector<std::string> paths;
        paths.reserve(count);
        for (UINT i = 0; i < count; ++i)
        {
            const UINT length = DragQueryFileW(drop, i, nullptr, 0);
            std::wstring path(length + 1, L'\0');
            DragQueryFileW(drop, i, path.data(), length + 1);
            path.resize(length);
            paths.push_back(std::filesystem::path(path).string());
        }
        DragFinish(drop);
        if (self->OnFilesDropped)
            self->OnFilesDropped(paths, dropPoint.x, dropPoint.y);
        return 0;
    }

    if (self && msg == WM_ACTIVATEAPP)
    {
        const bool wasFocused = self->m_focused;
        self->m_focused = wParam != FALSE;
        if (!self->m_focused)
        {
            self->m_escapeHeld = false;
            ReleaseInputFocus(false);
            if (self->OnApplicationFocusLost)
                self->OnApplicationFocusLost();
        }
        else if (!wasFocused && self->OnApplicationFocusGained)
            self->OnApplicationFocusGained();
    }

    // Escape always releases gameplay input before the UI hook so a focused
    // editor widget cannot consume it and leave the Game view capturing input.
    if (self && (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) &&
        wParam == VK_ESCAPE)
    {
        if (!self->m_escapeHeld)
        {
            self->m_escapeHeld = true;
            if (self->OnEscapePressed)
                self->OnEscapePressed();
            ReleaseInputFocus(false);
        }
        return 0;
    }
    if (self && (msg == WM_KEYUP || msg == WM_SYSKEYUP) &&
        wParam == VK_ESCAPE)
    {
        self->m_escapeHeld = false;
        ReleaseInputFocus(true);
        return 0;
    }

    // Raw mouse motion for mouse-look (NativeInputSnapshot); the message
    // still goes on to the hook and DefWindowProc, which frees it.
    if (msg == WM_INPUT) Engine::Core::AccumulateRawMouseInput(lParam);
    if (msg == WM_POINTERDOWN || msg == WM_POINTERUPDATE || msg == WM_POINTERUP)
        Engine::Core::AccumulatePointerMessage(hwnd, msg, wParam);

    if (self && self->WndProcHook)
        if (self->WndProcHook(hwnd, msg, wParam, lParam))
            return true;

    switch (msg)
    {

        case WM_SIZE:
            // ---- Deferred resize ----
            // Record the new client dimensions; Run() will apply the resize between
            // frames. We skip SIZE_MINIMIZED because the client area is 0x0 when
            // minimised — passing that to the renderer would create zero-sized
            // swap-chain buffers, which is invalid.
            //
            // LOWORD(lParam) = new client width,  HIWORD(lParam) = new client height.
            if (self && wParam != SIZE_MINIMIZED)
            {
                self->m_pendingWidth  = LOWORD(lParam);
                self->m_pendingHeight = HIWORD(lParam);
                self->m_resizePending = true;
            }
            return 0;

        case WM_SYSCOMMAND:
            // Alt pressed and let go on its own asks for the window menu (SC_KEYMENU with no key): the window has
            // none, and Windows would sit in menu mode, eating the next keys and the hover until a click. Games
            // use Alt as a key (hold to inspect), so it is ignored; Alt+Space still opens the system menu.
            if ((wParam & 0xFFF0) == SC_KEYMENU && lParam == 0)
                return 0;
            break;

        case WM_MENUCHAR:
            // Alt with another key that no menu takes: close quietly instead of beeping.
            return MAKELRESULT(0, MNC_CLOSE);

        case WM_DESTROY:
            // WM_DESTROY is sent when the window is being destroyed (after the user
            // clicks the X button or DestroyWindow is called). PostQuitMessage(0)
            // places WM_QUIT in the thread message queue with wParam = 0. Run()
            // detects that and returns, ending the application cleanly.
            ReleaseInputFocus(false);
            if (self && !self->m_placementKey.empty())
            {
                self->SetFullscreen(false); // the placement to save is the window's own
                SaveWindowPlacement(self->m_placementKey, hwnd);
            }
            PostQuitMessage(0);
            return 0;

    }

    // DefWindowProcW provides default handling for all messages we do not
    // process (e.g. WM_PAINT, WM_NCHITTEST, WM_SETCURSOR, …). Always call it
    // for unhandled messages or the window will behave incorrectly (no
    // resizing, no system menu, broken hit-testing, etc.).
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}
}
#endif
