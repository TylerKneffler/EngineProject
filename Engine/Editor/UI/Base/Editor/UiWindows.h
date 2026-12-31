#pragma once

#include "Core/UI/Kit/Context.h"
#include "Editor/UI/Base/Rendering/UiRenderer.h"
#include "Core/Platform/WinApi.h"
#include <functional>

namespace Engine::Editor
{
// The system's windows for the toolkit's surfaces beside the main one: panels, menus and tooltips that lie outside it.
// They belong to the main window, never take the keyboard from it, and pass every message on to it.
class UiWindows
{
public:
    // Handles a message of such a window: which one, and the message as if it had come to the main window.
    using Receiver = std::function<LRESULT(HWND from, UINT message, WPARAM wParam, LPARAM lParam)>;
    UiWindows(HWND main, IUiRenderer& renderer, Receiver receiver);
    ~UiWindows();
    UiWindows(const UiWindows&) = delete;
    UiWindows& operator=(const UiWindows&) = delete;

    // The screens, and how far the main window moved, for the toolkit's next frame.
    void DescribeScreens(UiKit::Context::Frame& frame);
    // Makes the windows match, draws them, and only then shows new ones and hides old ones.
    void Present(const std::vector<UiKit::Surface>& surfaces, const UiKit::FontAtlas& fonts, const UiKit::Color& border);
    // Null when the surface has none.
    HWND Find(UiKit::Id surface) const;
    bool IsOurs(HWND window) const;

private:
    struct Entry
    {
        HWND window = nullptr;
        UiKit::Id surface = 0;          // 0: hidden, kept for the next one
        UiKit::Surface::Kind kind = UiKit::Surface::Kind::Window;
        RECT place{};
        std::string title;
        bool shown = false;
    };
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT Handle(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    Entry* Create();
    void Destroy(Entry& entry);

    HWND m_main;
    IUiRenderer& m_renderer;
    Receiver m_receiver;
    std::vector<Entry> m_entries;
    std::vector<UiKit::Id> m_order;     // as they lie on the screen, back to front
    POINT m_corner{};                   // the main window's client area on the screen
    bool m_known = false;
    COLORREF m_border = 0;
};
}
