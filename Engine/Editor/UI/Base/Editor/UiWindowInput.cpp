#include "pch.h"
#include "Editor/UI/Base/Editor/UiWindowInput.h"

#include "Editor/UI/Base/Editor/BaseUiAutomation.h"
#include <imm.h>
#include <windowsx.h>

#pragma comment(lib, "imm32")

namespace Engine::Editor
{
namespace
{
std::string ReadClipboard(HWND window)
{
    std::string text;
    if (!OpenClipboard(window)) return text;
    if (const HANDLE data = GetClipboardData(CF_UNICODETEXT))
        if (const auto* wide = static_cast<const wchar_t*>(GlobalLock(data)))
        {
            const int length = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
            if (length > 1)
            {
                text.resize(static_cast<size_t>(length));
                WideCharToMultiByte(CP_UTF8, 0, wide, -1, text.data(), length, nullptr, nullptr);
                text.pop_back();
            }
            GlobalUnlock(data);
        }
    CloseClipboard();
    return text;
}

void WriteClipboard(HWND window, const std::string& text)
{
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    if (length <= 0 || !OpenClipboard(window)) return;
    if (const HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, static_cast<size_t>(length) * sizeof(wchar_t)))
    {
        bool taken = false;
        if (auto* wide = static_cast<wchar_t*>(GlobalLock(memory)))
        {
            MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, wide, length);
            GlobalUnlock(memory);
            EmptyClipboard();
            taken = SetClipboardData(CF_UNICODETEXT, memory) != nullptr;
        }
        if (!taken) GlobalFree(memory);
    }
    CloseClipboard();
}

GuiKey ToKey(WPARAM virtualKey, LPARAM details)
{
    const bool extended = (HIWORD(details) & KF_EXTENDED) != 0;
    if (virtualKey >= '0' && virtualKey <= '9') return static_cast<GuiKey>(GuiKey_0 + (virtualKey - '0'));
    if (virtualKey >= 'A' && virtualKey <= 'Z') return static_cast<GuiKey>(GuiKey_A + (virtualKey - 'A'));
    if (virtualKey >= VK_F1 && virtualKey <= VK_F24) return static_cast<GuiKey>(GuiKey_F1 + (virtualKey - VK_F1));
    if (virtualKey >= VK_NUMPAD0 && virtualKey <= VK_NUMPAD9) return static_cast<GuiKey>(GuiKey_Keypad0 + (virtualKey - VK_NUMPAD0));
    switch (virtualKey)
    {
    case VK_CONTROL: return extended ? GuiKey_RightCtrl : GuiKey_LeftCtrl;
    case VK_MENU: return extended ? GuiKey_RightAlt : GuiKey_LeftAlt;
    case VK_SHIFT: return MapVirtualKeyW(LOBYTE(HIWORD(details)), MAPVK_VSC_TO_VK_EX) == VK_RSHIFT ? GuiKey_RightShift : GuiKey_LeftShift;
    case VK_RETURN: return extended ? GuiKey_KeypadEnter : GuiKey_Enter;
    case VK_TAB: return GuiKey_Tab;
    case VK_LEFT: return GuiKey_LeftArrow;
    case VK_RIGHT: return GuiKey_RightArrow;
    case VK_UP: return GuiKey_UpArrow;
    case VK_DOWN: return GuiKey_DownArrow;
    case VK_PRIOR: return GuiKey_PageUp;
    case VK_NEXT: return GuiKey_PageDown;
    case VK_HOME: return GuiKey_Home;
    case VK_END: return GuiKey_End;
    case VK_INSERT: return GuiKey_Insert;
    case VK_DELETE: return GuiKey_Delete;
    case VK_BACK: return GuiKey_Backspace;
    case VK_SPACE: return GuiKey_Space;
    case VK_ESCAPE: return GuiKey_Escape;
    case VK_LWIN: return GuiKey_LeftSuper;
    case VK_RWIN: return GuiKey_RightSuper;
    case VK_APPS: return GuiKey_Menu;
    case VK_OEM_7: return GuiKey_Apostrophe;
    case VK_OEM_COMMA: return GuiKey_Comma;
    case VK_OEM_MINUS: return GuiKey_Minus;
    case VK_OEM_PERIOD: return GuiKey_Period;
    case VK_OEM_2: return GuiKey_Slash;
    case VK_OEM_1: return GuiKey_Semicolon;
    case VK_OEM_PLUS: return GuiKey_Equal;
    case VK_OEM_4: return GuiKey_LeftBracket;
    case VK_OEM_5: return GuiKey_Backslash;
    case VK_OEM_6: return GuiKey_RightBracket;
    case VK_OEM_3: return GuiKey_GraveAccent;
    case VK_OEM_102: return GuiKey_Oem102;
    case VK_CAPITAL: return GuiKey_CapsLock;
    case VK_SCROLL: return GuiKey_ScrollLock;
    case VK_NUMLOCK: return GuiKey_NumLock;
    case VK_SNAPSHOT: return GuiKey_PrintScreen;
    case VK_PAUSE: return GuiKey_Pause;
    case VK_DECIMAL: return GuiKey_KeypadDecimal;
    case VK_DIVIDE: return GuiKey_KeypadDivide;
    case VK_MULTIPLY: return GuiKey_KeypadMultiply;
    case VK_SUBTRACT: return GuiKey_KeypadSubtract;
    case VK_ADD: return GuiKey_KeypadAdd;
    case VK_BROWSER_BACK: return GuiKey_AppBack;
    case VK_BROWSER_FORWARD: return GuiKey_AppForward;
    default: return GuiKey_None;
    }
}

HCURSOR SystemCursor(GuiMouseCursor cursor)
{
    LPCWSTR name = IDC_ARROW;
    switch (cursor)
    {
    case GuiMouseCursor_None: return nullptr;
    case GuiMouseCursor_TextInput: name = IDC_IBEAM; break;
    case GuiMouseCursor_ResizeAll: name = IDC_SIZEALL; break;
    case GuiMouseCursor_ResizeNS: name = IDC_SIZENS; break;
    case GuiMouseCursor_ResizeEW: name = IDC_SIZEWE; break;
    case GuiMouseCursor_ResizeNESW: name = IDC_SIZENESW; break;
    case GuiMouseCursor_ResizeNWSE: name = IDC_SIZENWSE; break;
    case GuiMouseCursor_Hand: name = IDC_HAND; break;
    case GuiMouseCursor_NotAllowed: name = IDC_NO; break;
    default: break;
    }
    return LoadCursorW(nullptr, name);
}
}

UiWindowInput::UiWindowInput(UiKit::Context& ui, BaseUiAutomation& automation, HWND window)
    : m_ui(ui), m_automation(automation), m_window(window), m_source(window)
{
    m_ui.readClipboard = [window] { return ReadClipboard(window); };
    m_ui.writeClipboard = [window](const std::string& text) { WriteClipboard(window, text); };
}

float UiWindowInput::Scale() const
{
    const UINT dpi = GetDpiForWindow(m_window);
    return dpi ? static_cast<float>(dpi) / USER_DEFAULT_SCREEN_DPI : 1.f;
}

void UiWindowInput::MovedTo(LPARAM lParam)
{
    const UiKit::Vec2 position{ static_cast<float>(GET_X_LPARAM(lParam)), static_cast<float>(GET_Y_LPARAM(lParam)) };
    if (m_automation.UserMoves(position)) m_ui.AddMouseMove(position);
}

void UiWindowInput::Button(int button, bool down)
{
    // The main window keeps the mouse while a button is held, so a drag may leave it, and may move, show and hide the
    // windows beside it.
    if (down && !m_held[0] && !m_held[1] && !m_held[2] && !GetCapture()) SetCapture(m_window);
    m_held[button] = down;
    if (!down && !m_held[0] && !m_held[1] && !m_held[2] && GetCapture() == m_window) ReleaseCapture();
    if (m_automation.UserActs()) m_ui.AddMouseButton(button, down);
}

void UiWindowInput::Key(WPARAM virtualKey, LPARAM details, bool down)
{
    const GuiKey key = ToKey(virtualKey, details);
    if (key != GuiKey_None && m_automation.UserActs()) m_ui.AddKey(key, down);
}

void UiWindowInput::Character(wchar_t unit)
{
    if (IS_HIGH_SURROGATE(unit)) { m_firstHalf = unit; return; }
    uint32_t character = unit;
    if (IS_LOW_SURROGATE(unit))
    {
        if (!m_firstHalf) return;
        character = 0x10000u + ((static_cast<uint32_t>(m_firstHalf) - 0xD800u) << 10) + (static_cast<uint32_t>(unit) - 0xDC00u);
    }
    m_firstHalf = 0;
    if (character >= 32 && character != 127 && m_automation.UserActs()) m_ui.AddText(character);
}

bool UiWindowInput::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_MOUSEMOVE:
    {
        if (m_inside != m_source)
        {
            TRACKMOUSEEVENT track{ sizeof(track), TME_LEAVE, m_source, 0 };
            m_inside = TrackMouseEvent(&track) ? m_source : nullptr;
        }
        // A button released where this window did not hear of it.
        static constexpr WPARAM flags[] = { MK_LBUTTON, MK_RBUTTON, MK_MBUTTON };
        for (int button = 0; button < 3; ++button)
            if (m_held[button] && !(wParam & flags[button])) Button(button, false);
        MovedTo(lParam);
        return false;
    }
    case WM_MOUSELEAVE:
        if (m_inside && m_inside != m_source) return false;     // it is over another one already
        m_inside = nullptr;
        if (m_automation.UserLeaves()) m_ui.AddMouseLeave();
        return false;
    // A pen or a finger presses without a move before it.
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: MovedTo(lParam); Button(0, true); return false;
    case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: MovedTo(lParam); Button(1, true); return false;
    case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: MovedTo(lParam); Button(2, true); return false;
    case WM_LBUTTONUP: Button(0, false); return false;
    case WM_RBUTTONUP: Button(1, false); return false;
    case WM_MBUTTONUP: Button(2, false); return false;
    case WM_MOUSEWHEEL:
        if (m_automation.UserActs()) m_ui.AddMouseWheel(0.f, static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) / WHEEL_DELTA);
        return false;
    case WM_MOUSEHWHEEL:
        if (m_automation.UserActs()) m_ui.AddMouseWheel(-static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) / WHEEL_DELTA, 0.f);
        return false;
    case WM_KEYDOWN: case WM_SYSKEYDOWN: Key(wParam, lParam, true); return false;
    case WM_KEYUP: case WM_SYSKEYUP: Key(wParam, lParam, false); return false;
    case WM_CHAR: Character(static_cast<wchar_t>(wParam)); return false;
    case WM_KILLFOCUS:
        for (bool& held : m_held) held = false;
        if (m_automation.UserPasses()) m_ui.AddFocusLost();
        return false;
    case WM_SETCURSOR:
        if (LOWORD(lParam) != HTCLIENT) return false;
        SetCursor(SystemCursor(m_cursor));
        return true;
    case WM_IME_STARTCOMPOSITION:
        // The composition window at the text caret; Windows does the rest.
        if (const HIMC context = ImmGetContext(m_window))
        {
            const UiKit::Vec2 caret = m_ui.TextCaret();
            COMPOSITIONFORM form{};
            form.dwStyle = CFS_FORCE_POSITION;
            form.ptCurrentPos = { static_cast<LONG>(caret.x), static_cast<LONG>(caret.y) };
            ImmSetCompositionWindow(context, &form);
            ImmReleaseContext(m_window, context);
        }
        return false;
    default: return false;
    }
}

void UiWindowInput::UpdateCursor()
{
    if (m_cursor == m_ui.Cursor()) return;
    m_cursor = m_ui.Cursor();
    if (m_inside || m_held[0] || m_held[1] || m_held[2]) SetCursor(SystemCursor(m_cursor));
}
}
