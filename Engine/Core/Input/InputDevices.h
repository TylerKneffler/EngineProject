#pragma once
#include "Core/Input/NativeInputSnapshot.h"

// What the devices say right now, for code that runs without a snapshot (the
// editor's own tools). Only Windows can be asked this way; elsewhere input
// comes through the window's snapshots alone and these say that nothing is there.
namespace Engine::Core::InputDevices
{
int16_t KeyState(int key);
bool Cursor(NativePoint& cursor);
void SetCursor(NativePoint cursor);
void ShowCursor(bool visible);
bool HasFocus();
bool ProcessInForeground();
bool ForegroundWindowCenter(NativePoint& center);
NativeGamepad Gamepad(int index);
}
