#pragma once

#include "Core/UI/Kit/Context.h"
#include "Core/Platform/WinApi.h"

namespace Engine::Editor
{
class BaseUiAutomation;

// Mouse, keyboard, text, cursor and clipboard of the editor's window for the toolkit.
class UiWindowInput
{
public:
    UiWindowInput(UiKit::Context& ui, BaseUiAutomation& automation, HWND window);
    // Where the messages that follow come from: the main window, or one of UiWindows.
    void SetSource(HWND window) { m_source = window ? window : m_window; }
    // True when the message needs nothing more.
    bool HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    // After a frame: the cursor the UI asks for.
    void UpdateCursor();
    float Scale() const;

private:
    void MovedTo(LPARAM lParam);
    void Button(int button, bool down);
    void Key(WPARAM virtualKey, LPARAM details, bool down);
    void Character(wchar_t unit);

    UiKit::Context& m_ui;
    BaseUiAutomation& m_automation;
    HWND m_window, m_source;
    HWND m_inside = nullptr;            // the window the user's pointer is over
    bool m_held[3] = {};
    wchar_t m_firstHalf = 0;            // of a character that takes two UTF-16 units
    GuiMouseCursor m_cursor = GuiMouseCursor_Arrow;
};
}
