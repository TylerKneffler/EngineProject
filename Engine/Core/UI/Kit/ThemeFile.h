#pragma once

#include "Core/UI/Kit/Theme.h"

namespace Engine::UiKit
{
// Themes as text files, "<name>.uitheme". A file names the built-in theme it is based on and what differs from it:
//     name = Harbour
//     base = Midnight
//     accent = #2FA4C7
//     selection = #2FA4C752        the last two digits: how opaque
//     rowHeight = 26
constexpr const char* ThemeFileExtension = ".uitheme";

// A value of a theme by the name it has in a file and in the editor.
struct ThemeValue
{
    const char* name;
    const char* group;
    Color* color = nullptr;             // or
    float* size = nullptr;
    float minimum = 0.f, maximum = 0.f;
};
// Into `theme`, which must live as long as they are used.
std::vector<ThemeValue> ThemeValues(Theme& theme);

// "#RRGGBB" or "#RRGGBBAA".
bool ParseColor(const std::string& text, Color& color);
std::string FormatColor(const Color& color);

bool ParseTheme(const std::string& text, Theme& theme, std::string& error);
std::string FormatTheme(const Theme& theme);

// Adds the folder's themes to `themes`; one with the name of another replaces it. `problems`: files that could not be read.
void ReadThemeFolder(const std::string& folder, std::vector<Theme>& themes, std::string& problems);
bool WriteThemeFile(const std::string& folder, const Theme& theme, std::string& error);
bool DeleteThemeFile(const std::string& folder, const std::string& name, std::string& error);
}
