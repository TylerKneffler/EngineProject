#pragma once

#include "Core/Input/KeyCodes.h"
#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace Engine::Core
{
// A place on the desktop or in a window, in pixels.
struct NativePoint { int32_t x = 0, y = 0; };

// One controller: buttons as XINPUT_GAMEPAD_* bits (KeyCodes.h), sticks -1..1 (up is +y) past a small dead zone,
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
    // By key code (KeyCodes.h): 0x8000 while down, 1 when pressed since the last capture.
    std::array<int16_t, 256> keys{};
    NativePoint cursor{};
    NativePoint clientCursor{};
    NativePoint center{};
    bool focused = false;
    bool cursorInWindow = false;
    bool hasCenter = false;
    uint32_t clientWidth = 0, clientHeight = 0;
    bool cursorPositionRequested = false;
    NativePoint requestedCursorPosition{};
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
    // Text typed since the last capture (UTF-8), as the system's keyboard, input
    // method or on-screen keyboard gives it. False: only the keys are known.
    bool hasTypedText = false;
    std::string typedText;
};

// Made by the window: IGameWindow::CaptureInput in the game, Win32Input.h in the editor.

// A stick's -32767..32767 as -1..1, 0 within the dead zone.
float NativeStickValue(int value, int deadZone);
// A controller now: the snapshot's when there is one, else read from XInput (disconnected slots are asked once a second).
NativeGamepad ReadNativeGamepad(int index);
// "W", "Space", "Shift", "F5", "Up", "MouseLeft"... (case, spaces, '-' and '_' ignored); 0 when unknown.
int FindVirtualKeyByName(const std::string& name);
// Mouse-look's motion this tick: raw counts when the snapshot has them, else
// false (callers fall back to the cursor's offset from their anchor).
bool ReadNativeRawMouseDelta(long& x, long& y);
void SetCurrentNativeInputSnapshot(NativeInputSnapshot* snapshot);
NativeInputSnapshot* CurrentNativeInputSnapshot();
int16_t ReadNativeKeyState(int virtualKey);
bool ReadNativeCursorPosition(NativePoint& cursor);
bool IsNativeInputFocused();
// Without a snapshot: whether a window of this process is the one in use, and
// the middle of that window on the desktop.
bool IsNativeProcessInForeground();
bool ReadForegroundWindowCenter(NativePoint& center);
void RequestNativeCursorPosition(NativePoint cursor);
void RequestNativeCursorVisible(bool visible);
// A text field is being edited: the window asks the system for typed text (and
// opens the on-screen keyboard of a phone).
void SetTextInputWanted(bool wanted);
bool IsTextInputWanted();
}
