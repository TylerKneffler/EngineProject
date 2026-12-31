#include "Core/Input/NativeInputSnapshot.h"
#include "Core/Input/InputDevices.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <utility>

namespace Engine::Core
{
namespace
{
thread_local NativeInputSnapshot* currentSnapshot = nullptr;
std::atomic<bool> textInputWanted{false};
}

float NativeStickValue(int value, int deadZone)
{
    const float magnitude = std::abs(static_cast<float>(value));
    if (magnitude <= static_cast<float>(deadZone)) return 0.f;
    const float scaled = (magnitude - static_cast<float>(deadZone)) / (32767.f - static_cast<float>(deadZone));
    return std::copysign(std::min(scaled, 1.f), static_cast<float>(value));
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

int16_t ReadNativeKeyState(int virtualKey)
{
    if (currentSnapshot && virtualKey >= 0 && virtualKey < 256)
        return currentSnapshot->keys[static_cast<size_t>(virtualKey)];
    return InputDevices::KeyState(virtualKey);
}

bool ReadNativeCursorPosition(NativePoint& cursor)
{
    if (currentSnapshot)
    {
        cursor = currentSnapshot->cursor;
        return true;
    }
    return InputDevices::Cursor(cursor);
}

bool IsNativeInputFocused()
{
    return currentSnapshot ? currentSnapshot->focused : InputDevices::HasFocus();
}

bool IsNativeProcessInForeground() { return InputDevices::ProcessInForeground(); }
bool ReadForegroundWindowCenter(NativePoint& center) { return InputDevices::ForegroundWindowCenter(center); }

void SetTextInputWanted(bool wanted) { textInputWanted = wanted; }
bool IsTextInputWanted() { return textInputWanted; }

void RequestNativeCursorPosition(NativePoint cursor)
{
    if (currentSnapshot)
    {
        currentSnapshot->cursorPositionRequested = true;
        currentSnapshot->requestedCursorPosition = cursor;
        currentSnapshot->cursor = cursor;
    }
    else
        InputDevices::SetCursor(cursor);
}

void RequestNativeCursorVisible(bool visible)
{
    if (currentSnapshot) currentSnapshot->cursorVisible = visible;
    else InputDevices::ShowCursor(visible);
}

NativeGamepad ReadNativeGamepad(int index)
{
    if (currentSnapshot)
        return index >= 0 && index < static_cast<int>(currentSnapshot->gamepads.size())
            ? currentSnapshot->gamepads[static_cast<size_t>(index)] : NativeGamepad{};
    return InputDevices::Gamepad(index);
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
