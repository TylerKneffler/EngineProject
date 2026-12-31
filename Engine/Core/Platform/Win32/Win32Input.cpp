#ifdef _WIN32
#include "Core/Platform/Win32/Win32Input.h"
#include "Core/Input/InputDevices.h"
#include <Xinput.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <vector>

namespace Engine::Core
{
namespace
{
// Raw mouse motion gathered by the window procedure between captures.
std::atomic<long> rawMouseX{0}, rawMouseY{0};
std::atomic<bool> rawMouseSeen{false};
HWND rawMouseWindow = nullptr;
std::atomic<long> wheelUnits{0};   // WHEEL_DELTA (120) a notch

// Touch contacts from WM_POINTER between captures.
std::mutex touchMutex;
std::vector<NativeTouch> touchContacts;

// XInputGetState on an empty slot is slow: ask again only after a second.
std::chrono::steady_clock::time_point gamepadRetry[XUSER_MAX_COUNT]{};

NativeGamepad PollGamepad(int index)
{
    NativeGamepad pad;
    if (index < 0 || index >= XUSER_MAX_COUNT) return pad;
    const auto now = std::chrono::steady_clock::now();
    if (now < gamepadRetry[index]) return pad;
    XINPUT_STATE state{};
    if (XInputGetState(static_cast<DWORD>(index), &state) != ERROR_SUCCESS)
    {
        gamepadRetry[index] = now + std::chrono::seconds(1);
        return pad;
    }
    const XINPUT_GAMEPAD& g = state.Gamepad;
    pad.connected = true;
    pad.buttons = g.wButtons;
    pad.leftX = NativeStickValue(g.sThumbLX, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
    pad.leftY = NativeStickValue(g.sThumbLY, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
    pad.rightX = NativeStickValue(g.sThumbRX, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE);
    pad.rightY = NativeStickValue(g.sThumbRY, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE);
    pad.leftTrigger = g.bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD ? g.bLeftTrigger / 255.f : 0.f;
    pad.rightTrigger = g.bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD ? g.bRightTrigger / 255.f : 0.f;
    return pad;
}

// Relative mouse motion arrives as WM_INPUT for `window` (only while it is
// in the foreground: no RIDEV_INPUTSINK). Normal mouse messages continue.
void RegisterRawMouse(HWND window)
{
    if (!window || rawMouseWindow == window) return;
    RAWINPUTDEVICE device{};
    device.usUsagePage = 0x01; // generic desktop
    device.usUsage = 0x02;     // mouse
    device.dwFlags = 0;
    device.hwndTarget = window;
    if (RegisterRawInputDevices(&device, 1, sizeof(device))) rawMouseWindow = window;
}

void SetSystemCursorVisible(bool visible)
{
    CURSORINFO info{ sizeof(CURSORINFO) };
    if (GetCursorInfo(&info) && ((info.flags & CURSOR_SHOWING) != 0) == visible)
        return;
    if (visible)
        while (ShowCursor(TRUE) < 0) {}
    else
        while (ShowCursor(FALSE) >= 0) {}
}

NativePoint ToNative(POINT point) { return { point.x, point.y }; }
}

NativeInputSnapshot CaptureNativeInput(HWND window)
{
    NativeInputSnapshot snapshot;
    RegisterRawMouse(window);
    snapshot.rawMouseX = rawMouseX.exchange(0);
    snapshot.rawMouseY = rawMouseY.exchange(0);
    snapshot.hasRawMouse = rawMouseSeen.load();
    const long wheel = wheelUnits.exchange(0);
    const HWND foreground = GetForegroundWindow();
    snapshot.focused = window && foreground &&
        GetAncestor(foreground, GA_ROOT) == GetAncestor(window, GA_ROOT);
    if (snapshot.focused)
    {
        for (int key = 0; key < 256; ++key)
            snapshot.keys[static_cast<size_t>(key)] = GetAsyncKeyState(key);
        for (int pad = 0; pad < static_cast<int>(snapshot.gamepads.size()); ++pad)
            snapshot.gamepads[static_cast<size_t>(pad)] = PollGamepad(pad);
        snapshot.wheel = static_cast<float>(wheel) / WHEEL_DELTA;
    }
    {
        // Contacts in this window's client area; lifted ones are reported once, then forgotten.
        std::lock_guard lock(touchMutex);
        RECT area{};
        const bool sized = window && GetClientRect(window, &area) && area.right > 0 && area.bottom > 0;
        for (NativeTouch& contact : touchContacts)
        {
            if (snapshot.touchCount >= snapshot.touches.size()) break;
            NativeTouch copy = contact;
            if (sized)
            {
                POINT point { static_cast<LONG>(contact.x), static_cast<LONG>(contact.y) };
                ScreenToClient(window, &point);
                copy.x = static_cast<float>(point.x) / static_cast<float>(area.right);
                copy.y = static_cast<float>(point.y) / static_cast<float>(area.bottom);
            }
            if (snapshot.focused) snapshot.touches[snapshot.touchCount++] = copy;
            contact.began = false;
        }
        touchContacts.erase(std::remove_if(touchContacts.begin(), touchContacts.end(),
            [](const NativeTouch& contact) { return contact.ended; }), touchContacts.end());
    }
    POINT cursor{};
    GetCursorPos(&cursor);
    snapshot.cursor = ToNative(cursor);
    RECT client{};
    if (window && GetClientRect(window, &client))
    {
        snapshot.clientWidth = static_cast<uint32_t>(
            std::max(0L, client.right - client.left));
        snapshot.clientHeight = static_cast<uint32_t>(
            std::max(0L, client.bottom - client.top));
        const bool inClient = ScreenToClient(window, &cursor) != FALSE;
        snapshot.clientCursor = ToNative(cursor);
        if (inClient)
            snapshot.cursorInWindow = snapshot.focused &&
                snapshot.clientCursor.x >= client.left &&
                snapshot.clientCursor.y >= client.top &&
                snapshot.clientCursor.x < client.right &&
                snapshot.clientCursor.y < client.bottom;
        POINT center{ (client.left + client.right) / 2,
            (client.top + client.bottom) / 2 };
        snapshot.hasCenter = ClientToScreen(window, &center) != FALSE;
        snapshot.center = ToNative(center);
    }
    return snapshot;
}

bool AccumulateRawMouseInput(LPARAM rawInput)
{
    RAWINPUT input{};
    UINT size = sizeof(input);
    if (GetRawInputData(reinterpret_cast<HRAWINPUT>(rawInput), RID_INPUT, &input, &size,
            sizeof(RAWINPUTHEADER)) == static_cast<UINT>(-1) ||
        input.header.dwType != RIM_TYPEMOUSE)
        return false;
    // Absolute devices (tablets, remote desktop) keep the cursor path.
    if ((input.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) != 0) return false;
    if ((input.data.mouse.usButtonFlags & RI_MOUSE_WHEEL) != 0)
        wheelUnits += static_cast<SHORT>(input.data.mouse.usButtonData);
    rawMouseX += input.data.mouse.lLastX;
    rawMouseY += input.data.mouse.lLastY;
    rawMouseSeen = true;
    return true;
}

void ApplyNativeCursorRequests(const NativeInputSnapshot& snapshot)
{
    if (snapshot.synthetic) return;
    if (snapshot.cursorPositionRequested)
        SetCursorPos(snapshot.requestedCursorPosition.x,
            snapshot.requestedCursorPosition.y);
    if (snapshot.cursorVisible)
        SetSystemCursorVisible(*snapshot.cursorVisible);
}

void AccumulatePointerMessage(HWND window, UINT message, WPARAM wParam)
{
    (void)window;
    const UINT32 id = GET_POINTERID_WPARAM(wParam);
    POINTER_INPUT_TYPE type = PT_POINTER;
    if (!GetPointerType(id, &type) || type != PT_TOUCH) return;
    POINTER_INFO info{};
    if (!GetPointerInfo(id, &info)) return;
    std::lock_guard lock(touchMutex);
    auto found = std::find_if(touchContacts.begin(), touchContacts.end(), [&](const NativeTouch& contact) { return contact.id == id; });
    if (found == touchContacts.end())
    {
        if (message != WM_POINTERDOWN) return;
        if (touchContacts.size() >= 10) return;
        touchContacts.push_back({});
        found = touchContacts.end() - 1;
        found->id = id;
        found->began = true;
    }
    // Screen pixels here; the capture makes them 0..1 of the client area.
    found->x = static_cast<float>(info.ptPixelLocation.x);
    found->y = static_cast<float>(info.ptPixelLocation.y);
    found->down = message != WM_POINTERUP;
    if (message == WM_POINTERUP) found->ended = true;
}

namespace InputDevices
{
int16_t KeyState(int key) { return GetAsyncKeyState(key); }
bool Cursor(NativePoint& cursor)
{
    POINT position{};
    if (!GetCursorPos(&position)) return false;
    cursor = ToNative(position);
    return true;
}
void SetCursor(NativePoint cursor) { SetCursorPos(cursor.x, cursor.y); }
void ShowCursor(bool visible) { SetSystemCursorVisible(visible); }
bool HasFocus() { return GetFocus() != nullptr; }
bool ProcessInForeground()
{
    const HWND foreground = GetForegroundWindow();
    if (!foreground) return false;
    DWORD process = 0;
    GetWindowThreadProcessId(foreground, &process);
    return process == GetCurrentProcessId();
}

bool ForegroundWindowCenter(NativePoint& center)
{
    const HWND foreground = GetForegroundWindow();
    RECT client{};
    if (!foreground || !GetClientRect(foreground, &client)) return false;
    POINT point{ (client.left + client.right) / 2, (client.top + client.bottom) / 2 };
    if (!ClientToScreen(foreground, &point)) return false;
    center = ToNative(point);
    return true;
}

NativeGamepad Gamepad(int index) { return PollGamepad(index); }
}
}
#endif
