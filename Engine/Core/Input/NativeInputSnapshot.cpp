#include "Core/Input/NativeInputSnapshot.h"
#include <Xinput.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <mutex>
#include <vector>

namespace Engine::Core
{
namespace
{
thread_local NativeInputSnapshot* currentSnapshot = nullptr;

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

float Stick(SHORT value, SHORT deadZone)
{
    const float magnitude = std::abs(static_cast<float>(value));
    if (magnitude <= deadZone) return 0.f;
    const float scaled = (magnitude - deadZone) / (32767.f - deadZone);
    return std::copysign(std::min(scaled, 1.f), static_cast<float>(value));
}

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
    pad.leftX = Stick(g.sThumbLX, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
    pad.leftY = Stick(g.sThumbLY, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
    pad.rightX = Stick(g.sThumbRX, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE);
    pad.rightY = Stick(g.sThumbRY, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE);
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
    GetCursorPos(&snapshot.cursor);
    RECT client{};
    if (window && GetClientRect(window, &client))
    {
        snapshot.clientWidth = static_cast<uint32_t>(
            std::max(0L, client.right - client.left));
        snapshot.clientHeight = static_cast<uint32_t>(
            std::max(0L, client.bottom - client.top));
        snapshot.clientCursor = snapshot.cursor;
        if (ScreenToClient(window, &snapshot.clientCursor))
            snapshot.cursorInWindow = snapshot.focused &&
                snapshot.clientCursor.x >= client.left &&
                snapshot.clientCursor.y >= client.top &&
                snapshot.clientCursor.x < client.right &&
                snapshot.clientCursor.y < client.bottom;
        snapshot.center = { (client.left + client.right) / 2,
            (client.top + client.bottom) / 2 };
        snapshot.hasCenter = ClientToScreen(window, &snapshot.center) != FALSE;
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

bool ReadNativeRawMouseDelta(long& x, long& y)
{
    if (!currentSnapshot || !currentSnapshot->hasRawMouse) return false;
    x = currentSnapshot->rawMouseX;
    y = currentSnapshot->rawMouseY;
    return true;
}

void SetCurrentNativeInputSnapshot(NativeInputSnapshot* snapshot)
{
    currentSnapshot = snapshot;
}

NativeInputSnapshot* CurrentNativeInputSnapshot() { return currentSnapshot; }

SHORT ReadNativeKeyState(int virtualKey)
{
    if (currentSnapshot && virtualKey >= 0 && virtualKey < 256)
        return currentSnapshot->keys[static_cast<size_t>(virtualKey)];
    return GetAsyncKeyState(virtualKey);
}

bool ReadNativeCursorPosition(POINT& cursor)
{
    if (currentSnapshot)
    {
        cursor = currentSnapshot->cursor;
        return true;
    }
    return GetCursorPos(&cursor) != FALSE;
}

bool IsNativeInputFocused()
{
    return currentSnapshot ? currentSnapshot->focused : GetFocus() != nullptr;
}

void RequestNativeCursorPosition(POINT cursor)
{
    if (currentSnapshot)
    {
        currentSnapshot->cursorPositionRequested = true;
        currentSnapshot->requestedCursorPosition = cursor;
        currentSnapshot->cursor = cursor;
    }
    else
        SetCursorPos(cursor.x, cursor.y);
}

void RequestNativeCursorVisible(bool visible)
{
    if (currentSnapshot) currentSnapshot->cursorVisible = visible;
    else SetSystemCursorVisible(visible);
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

NativeGamepad ReadNativeGamepad(int index)
{
    if (currentSnapshot)
        return index >= 0 && index < static_cast<int>(currentSnapshot->gamepads.size())
            ? currentSnapshot->gamepads[static_cast<size_t>(index)] : NativeGamepad{};
    return PollGamepad(index);
}

int FindVirtualKeyByName(const std::string& name)
{
    std::string key;
    for (const char character : name)
        if (character != ' ' && character != '_' && character != '-')
            key += static_cast<char>(std::toupper(static_cast<unsigned char>(character)));
    if (key.size() == 1 && std::isalnum(static_cast<unsigned char>(key[0]))) return key[0];
    if (key.size() >= 2 && key.size() <= 3 && key[0] == 'F' &&
        std::all_of(key.begin() + 1, key.end(), [](unsigned char digit) { return std::isdigit(digit) != 0; }))
    {
        const int number = std::stoi(key.substr(1));
        return number >= 1 && number <= 24 ? VK_F1 + number - 1 : 0;
    }
    static const std::pair<const char*, int> Names[] = {
        { "SPACE", VK_SPACE }, { "ENTER", VK_RETURN }, { "RETURN", VK_RETURN }, { "ESCAPE", VK_ESCAPE },
        { "ESC", VK_ESCAPE }, { "TAB", VK_TAB }, { "BACKSPACE", VK_BACK }, { "DELETE", VK_DELETE },
        { "INSERT", VK_INSERT }, { "HOME", VK_HOME }, { "END", VK_END }, { "PAGEUP", VK_PRIOR },
        { "PAGEDOWN", VK_NEXT }, { "SHIFT", VK_SHIFT }, { "CTRL", VK_CONTROL }, { "CONTROL", VK_CONTROL },
        { "ALT", VK_MENU }, { "UP", VK_UP }, { "DOWN", VK_DOWN }, { "LEFT", VK_LEFT }, { "RIGHT", VK_RIGHT },
        { "UPARROW", VK_UP }, { "DOWNARROW", VK_DOWN }, { "LEFTARROW", VK_LEFT }, { "RIGHTARROW", VK_RIGHT },
        { "MOUSELEFT", VK_LBUTTON }, { "MOUSERIGHT", VK_RBUTTON }, { "MOUSEMIDDLE", VK_MBUTTON }
    };
    for (const auto& [label, code] : Names)
        if (key == label) return code;
    return 0;
}
}
