#ifndef _WIN32
#include "Core/Input/InputDevices.h"

namespace Engine::Core::InputDevices
{
int16_t KeyState(int) { return 0; }
bool Cursor(NativePoint&) { return false; }
void SetCursor(NativePoint) {}
void ShowCursor(bool) {}
bool HasFocus() { return false; }
bool ProcessInForeground() { return false; }
bool ForegroundWindowCenter(NativePoint&) { return false; }
NativeGamepad Gamepad(int) { return {}; }
}
#endif
