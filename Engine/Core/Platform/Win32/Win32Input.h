#pragma once

#include "Core/Input/NativeInputSnapshot.h"
#include "Core/Platform/WinApi.h"

namespace Engine::Core
{
// Input of a Win32 window (Core/Window.h, the editor's windows).
NativeInputSnapshot CaptureNativeInput(HWND window);
// Window procedures pass WM_INPUT here (Window::WndProc); returns true when
// it was relative mouse motion and was taken into the next capture.
bool AccumulateRawMouseInput(LPARAM rawInput);
// Window procedures pass WM_POINTERDOWN/UPDATE/UP here; touch contacts go into the next capture.
void AccumulatePointerMessage(HWND window, UINT message, WPARAM wParam);
void ApplyNativeCursorRequests(const NativeInputSnapshot& snapshot);
}
