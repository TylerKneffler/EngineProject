#pragma once

#include "Core/UI/Kit/Types.h"
#include <string>
#include <vector>

namespace Engine::UiKit
{
struct Theme
{
    std::string name, base;     // `base`: the built-in theme that one from a file starts from

    // ---- Colours ----
    Color backdrop;         // behind and between the panels
    Color panel;            // a window's body
    Color panelRaised;      // cards, popups
    Color header;           // title bars, tab strips, table headers
    Color field;            // text fields, tracks
    Color fieldHover;
    Color button;
    Color buttonHover;
    Color buttonHeld;
    Color border;
    Color borderStrong;     // floating windows and popups
    Color text;
    Color textDim;
    Color textOnAccent;
    Color accent;
    Color accentHover;
    Color selection;        // selected rows and text
    Color hover;            // rows under the pointer
    Color stripe;           // every other table row
    Color shadow;
    Color success, warning, danger;
    Color axis[4];          // X, Y, Z, W

    // ---- Sizes, pixels at 100 % ----
    float textSize = 14.f;
    float smallSize = 12.f;
    float headingSize = 18.f;
    float rowHeight = 24.f;     // buttons and fields
    float listRowHeight = 22.f; // tree and list rows, menu items
    float titleHeight = 28.f;   // tab strips and title bars
    float padding = 8.f;        // inside a window
    float fieldPadding = 7.f;   // inside a field
    float spacing = 5.f;        // between rows
    float itemSpacing = 6.f;    // between items of a row
    float indent = 16.f;
    float radius = 4.f;         // fields and buttons
    float panelRadius = 7.f;    // windows, cards, popups
    float scrollbar = 9.f;
    float dockGap = 4.f;        // between docked panels; also what is dragged to resize them
    float labelShare = .38f;    // a property row's label column
    float labelMaximum = 190.f;

    Theme Scaled(float scale) const;
};

// Graphite (the default), Midnight and Paper (light). Others come from files (ThemeFile.h).
const std::vector<Theme>& BuiltInThemes();
// The first of BuiltInThemes when there is none with the name.
const Theme& FindTheme(const std::string& name);
}
