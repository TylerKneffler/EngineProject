#pragma once

#include <Windows.h>
#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace Engine::Core
{
// One XInput controller: buttons as XINPUT_GAMEPAD_* bits, sticks -1..1 (up is +y) past a small dead zone,
// triggers 0..1.
struct NativeGamepad
{
    bool connected = false;
    uint16_t buttons = 0;
    float leftX = 0.f, leftY = 0.f, rightX = 0.f, rightY = 0.f, leftTrigger = 0.f, rightTrigger = 0.f;
};

// A finger on the window: where (0..1 of the client area from the top left), whether it is still down, and whether
// it touched or lifted since the last capture (so a tap shorter than a tick is still seen).
struct NativeTouch
{
    uint32_t id = 0;
    float x = 0.f, y = 0.f;
    bool down = false, began = false, ended = false;
};

// Captured by the window owner after pumping messages. A copy belongs to one
// simulation tick; cursor requests return with that tick's render handoff.
struct NativeInputSnapshot
{
    std::array<SHORT, 256> keys{};
    POINT cursor{};
    POINT clientCursor{};
    POINT center{};
    bool focused = false;
    bool cursorInWindow = false;
    bool hasCenter = false;
    uint32_t clientWidth = 0, clientHeight = 0;
    bool cursorPositionRequested = false;
    POINT requestedCursorPosition{};
    std::optional<bool> cursorVisible;
    // Relative mouse motion since the last capture, in raw device counts
    // (WM_INPUT; no pointer acceleration). Mouse-look reads this instead of
    // the cursor's offset from the centre, which loses whatever moves between
    // the capture and the re-centring after the update. False when no raw
    // input has arrived (registration failed) or a benchmark drives the look.
    bool hasRawMouse = false;
    long rawMouseX = 0, rawMouseY = 0;
    // Made by a command, not read from the devices: the game's cursor
    // requests then leave the user's own cursor alone.
    bool synthetic = false;
    // Up to four controllers (only while the window has focus).
    std::array<NativeGamepad, 4> gamepads{};
    // Wheel notches since the last capture, away from the user positive (raw input; fractions on fine wheels).
    float wheel = 0.f;
    std::array<NativeTouch, 10> touches{};
    uint32_t touchCount = 0;
};

NativeInputSnapshot CaptureNativeInput(HWND window);
// Window procedures pass WM_INPUT here (Window::WndProc); returns true when
// it was relative mouse motion and was taken into the next capture.
bool AccumulateRawMouseInput(LPARAM rawInput);
// Window procedures pass WM_POINTERDOWN/UPDATE/UP here; touch contacts go into the next capture.
void AccumulatePointerMessage(HWND window, UINT message, WPARAM wParam);
// A controller now: the snapshot's when there is one, else read from XInput (disconnected slots are asked once a second).
NativeGamepad ReadNativeGamepad(int index);
// "W", "Space", "Shift", "F5", "Up", "MouseLeft"... (case, spaces, '-' and '_' ignored); 0 when unknown.
int FindVirtualKeyByName(const std::string& name);
// Mouse-look's motion this tick: raw counts when the snapshot has them, else
// false (callers fall back to the cursor's offset from their anchor).
bool ReadNativeRawMouseDelta(long& x, long& y);
void SetCurrentNativeInputSnapshot(NativeInputSnapshot* snapshot);
NativeInputSnapshot* CurrentNativeInputSnapshot();
SHORT ReadNativeKeyState(int virtualKey);
bool ReadNativeCursorPosition(POINT& cursor);
bool IsNativeInputFocused();
void RequestNativeCursorPosition(POINT cursor);
void RequestNativeCursorVisible(bool visible);
void ApplyNativeCursorRequests(const NativeInputSnapshot& snapshot);
}
