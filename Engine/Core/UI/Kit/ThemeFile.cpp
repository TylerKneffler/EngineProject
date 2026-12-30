#include "Core/UI/Kit/ThemeFile.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>

namespace Engine::UiKit
{
namespace
{
namespace fs = std::filesystem;

std::string Trimmed(const std::string& text)
{
    const size_t first = text.find_first_not_of(" \t\r"), last = text.find_last_not_of(" \t\r");
    return first == std::string::npos ? std::string() : text.substr(first, last - first + 1);
}

// The name is the file's name too.
bool IsUsableName(const std::string& name, std::string& error)
{
    if (name.empty() || name.size() > 60 || name != Trimmed(name)) error = "A theme needs a name of up to 60 characters.";
    else if (name.find_first_of("<>:\"/\\|?*=\n") != std::string::npos || name.back() == '.' ||
        std::any_of(name.begin(), name.end(), [](char character) { return static_cast<unsigned char>(character) < 32; }))
        error = "A theme's name is a file's name: it cannot have < > : \" / \\ | ? * or =, or end with a full stop.";
    return error.empty();
}

// Of the theme with this name, also when somebody gave its file another name.
fs::path FileOf(const std::string& folder, const std::string& name)
{
    std::error_code failure;
    for (const auto& entry : fs::directory_iterator(fs::u8path(folder), failure))
    {
        if (entry.path().extension() != ThemeFileExtension) continue;
        std::ifstream file(entry.path(), std::ios::binary);
        Theme theme;
        std::string ignored;
        if (ParseTheme({ std::istreambuf_iterator<char>(file), {} }, theme, ignored) && theme.name == name) return entry.path();
    }
    return {};
}
}

std::vector<ThemeValue> ThemeValues(Theme& t)
{
    std::vector<ThemeValue> values;
    const auto color = [&](const char* group, const char* name, Color& value) { values.push_back({ name, group, &value }); };
    const auto size = [&](const char* group, const char* name, float& value, float minimum, float maximum)
    { values.push_back({ name, group, nullptr, &value, minimum, maximum }); };
    color("Panels", "backdrop", t.backdrop);
    color("Panels", "panel", t.panel);
    color("Panels", "panelRaised", t.panelRaised);
    color("Panels", "header", t.header);
    color("Panels", "border", t.border);
    color("Panels", "borderStrong", t.borderStrong);
    color("Panels", "shadow", t.shadow);
    color("Text", "text", t.text);
    color("Text", "textDim", t.textDim);
    color("Text", "textOnAccent", t.textOnAccent);
    color("Accent", "accent", t.accent);
    color("Accent", "accentHover", t.accentHover);
    color("Accent", "selection", t.selection);
    color("Fields and buttons", "field", t.field);
    color("Fields and buttons", "fieldHover", t.fieldHover);
    color("Fields and buttons", "button", t.button);
    color("Fields and buttons", "buttonHover", t.buttonHover);
    color("Fields and buttons", "buttonHeld", t.buttonHeld);
    color("Fields and buttons", "hover", t.hover);
    color("Fields and buttons", "stripe", t.stripe);
    color("Signals", "success", t.success);
    color("Signals", "warning", t.warning);
    color("Signals", "danger", t.danger);
    color("Signals", "axisX", t.axis[0]);
    color("Signals", "axisY", t.axis[1]);
    color("Signals", "axisZ", t.axis[2]);
    color("Signals", "axisW", t.axis[3]);
    size("Sizes", "textSize", t.textSize, 9.f, 28.f);
    size("Sizes", "smallSize", t.smallSize, 8.f, 24.f);
    size("Sizes", "headingSize", t.headingSize, 10.f, 40.f);
    size("Sizes", "rowHeight", t.rowHeight, 16.f, 48.f);
    size("Sizes", "listRowHeight", t.listRowHeight, 14.f, 48.f);
    size("Sizes", "titleHeight", t.titleHeight, 18.f, 56.f);
    size("Sizes", "padding", t.padding, 0.f, 24.f);
    size("Sizes", "fieldPadding", t.fieldPadding, 0.f, 20.f);
    size("Sizes", "spacing", t.spacing, 0.f, 20.f);
    size("Sizes", "itemSpacing", t.itemSpacing, 0.f, 20.f);
    size("Sizes", "indent", t.indent, 4.f, 40.f);
    size("Sizes", "radius", t.radius, 0.f, 16.f);
    size("Sizes", "panelRadius", t.panelRadius, 0.f, 20.f);
    size("Sizes", "scrollbar", t.scrollbar, 4.f, 24.f);
    size("Sizes", "dockGap", t.dockGap, 1.f, 16.f);
    size("Sizes", "labelShare", t.labelShare, .15f, .7f);
    size("Sizes", "labelMaximum", t.labelMaximum, 60.f, 500.f);
    return values;
}

bool ParseColor(const std::string& text, Color& color)
{
    if ((text.size() != 7 && text.size() != 9) || text[0] != '#' || text.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos) return false;
    const unsigned long value = std::strtoul(text.c_str() + 1, nullptr, 16);
    color = text.size() == 7 ? Color::Hex(static_cast<uint32_t>(value))
        : Color::Hex(static_cast<uint32_t>(value >> 8), static_cast<float>(value & 255u) / 255.f);
    return true;
}

std::string FormatColor(const Color& color)
{
    const auto part = [](float value) { return static_cast<unsigned>(std::lround(Saturate(value) * 255.f)); };
    char text[16];
    if (part(color.a) == 255u) std::snprintf(text, sizeof(text), "#%02X%02X%02X", part(color.r), part(color.g), part(color.b));
    else std::snprintf(text, sizeof(text), "#%02X%02X%02X%02X", part(color.r), part(color.g), part(color.b), part(color.a));
    return text;
}

bool ParseTheme(const std::string& text, Theme& theme, std::string& error)
{
    std::vector<std::pair<std::string, std::string>> given;
    std::istringstream lines(text.rfind("\xEF\xBB\xBF", 0) == 0 ? text.substr(3) : text);
    std::string name, base;
    int number = 0;
    for (std::string line; std::getline(lines, line);)
    {
        ++number;
        line = Trimmed(line);
        if (line.empty() || line.rfind("//", 0) == 0) continue;
        const size_t equals = line.find('=');
        if (equals == std::string::npos) { error = "line " + std::to_string(number) + " is not 'value = ...'"; return false; }
        const std::string key = Trimmed(line.substr(0, equals)), value = Trimmed(line.substr(equals + 1));
        if (key == "name") name = value;
        else if (key == "base") base = value;
        else given.push_back({ key, value });
    }
    if (!IsUsableName(name, error)) return false;
    theme = BuiltInThemes().front();
    if (!base.empty())
    {
        theme = FindTheme(base);
        if (theme.name != base) { error = "there is no built-in theme '" + base + "' to base it on"; return false; }
    }
    theme.base = theme.name;
    theme.name = name;
    const std::vector<ThemeValue> values = ThemeValues(theme);
    for (const auto& [key, value] : given)
    {
        const auto known = std::find_if(values.begin(), values.end(), [&key = key](const ThemeValue& candidate) { return key == candidate.name; });
        if (known == values.end()) { error = "there is no value '" + key + "'"; return false; }
        if (known->color)
        {
            if (!ParseColor(value, *known->color)) { error = key + " is not a colour like #3D7EF0 or #3D7EF04D"; return false; }
            continue;
        }
        char* end = nullptr;
        const float size = std::strtof(value.c_str(), &end);
        if (value.empty() || *end || !std::isfinite(size)) { error = key + " is not a number"; return false; }
        *known->size = std::clamp(size, known->minimum, known->maximum);
    }
    return true;
}

std::string FormatTheme(const Theme& theme)
{
    Theme shown = theme, before = FindTheme(theme.base.empty() ? theme.name : theme.base);
    std::string text = "// A theme of the engine's own UI. Values that are not here are those of the base.\nname = " + theme.name +
        "\nbase = " + before.name + "\n";
    const std::vector<ThemeValue> values = ThemeValues(shown), base = ThemeValues(before);
    std::string group;
    for (size_t index = 0; index < values.size(); ++index)
    {
        const ThemeValue& value = values[index];
        std::string written;
        if (value.color)
        {
            written = FormatColor(*value.color);
            if (written == FormatColor(*base[index].color)) continue;
        }
        else
        {
            if (std::abs(*value.size - *base[index].size) < .0005f) continue;
            char number[32];
            std::snprintf(number, sizeof(number), "%.4g", *value.size);
            written = number;
        }
        if (group != value.group) { group = value.group; text += "\n// " + group + "\n"; }
        text += std::string(value.name) + " = " + written + "\n";
    }
    return text;
}

void ReadThemeFolder(const std::string& folder, std::vector<Theme>& themes, std::string& problems)
{
    std::error_code failure;
    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(fs::u8path(folder), failure))
        if (entry.path().extension() == ThemeFileExtension) files.push_back(entry.path());
    std::sort(files.begin(), files.end());
    for (const fs::path& path : files)
    {
        std::ifstream file(path, std::ios::binary);
        Theme theme;
        std::string error;
        if (!file) error = "it cannot be opened";
        else ParseTheme({ std::istreambuf_iterator<char>(file), {} }, theme, error);
        if (!error.empty()) { problems += (problems.empty() ? "" : " ") + path.filename().u8string() + ": " + error + "."; continue; }
        const auto same = std::find_if(themes.begin(), themes.end(), [&](const Theme& candidate) { return candidate.name == theme.name; });
        if (same != themes.end()) *same = std::move(theme);
        else themes.push_back(std::move(theme));
    }
}

bool WriteThemeFile(const std::string& folder, const Theme& theme, std::string& error)
{
    if (!IsUsableName(theme.name, error)) return false;
    fs::path target = FileOf(folder, theme.name);
    if (target.empty()) target = fs::u8path(folder) / fs::u8path(theme.name + ThemeFileExtension);
    fs::path written = target;
    written += ".new";
    std::error_code failure;
    fs::create_directories(target.parent_path(), failure);
    bool saved = false;
    {
        std::ofstream file(written, std::ios::binary | std::ios::trunc);
        file << FormatTheme(theme);
        file.flush();
        saved = static_cast<bool>(file);
    }
    failure.clear();
    if (saved) fs::rename(written, target, failure);
    if (saved && !failure) return true;
    std::error_code ignored;
    fs::remove(written, ignored);
    error = "Could not write " + target.u8string() + (failure ? ": " + failure.message() : std::string()) + ".";
    return false;
}

bool DeleteThemeFile(const std::string& folder, const std::string& name, std::string& error)
{
    const fs::path file = folder.empty() ? fs::path() : FileOf(folder, name);
    if (file.empty()) { error = "The theme '" + name + "' has no file: it is built in."; return false; }
    std::error_code failure;
    if (fs::remove(file, failure) && !failure) return true;
    error = "Could not delete " + file.u8string() + ".";
    return false;
}
}
