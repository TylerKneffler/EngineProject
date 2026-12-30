#include "pch.h"
#include "Editor/Core/View/Views/PreferencesView.h"

#include "Core/UI/Gui/Gui.h"
#include "Editor/UI/IEditorUi.h"
#include <cctype>

namespace Engine::Editor
{
namespace
{
// "panelRaised": "Panel Raised".
std::string ThemeLabel(const std::string& name)
{
    std::string label;
    for (const char character : name)
    {
        if (label.empty()) { label += static_cast<char>(std::toupper(static_cast<unsigned char>(character))); continue; }
        if (std::isupper(static_cast<unsigned char>(character))) label += ' ';
        label += character;
    }
    return label;
}
}

// The colours and sizes of the theme in use. Only a UI package whose themes can be edited has values; changes show at once.
void PreferencesView::DrawThemeEditor(IEditorUi& ui)
{
    std::vector<GuiThemeValue> values = Gui::ThemeValues();
    if (values.empty()) return;
    if (m_themeNameShown != m_settings.editorTheme)
    {
        m_themeNameShown = m_settings.editorTheme;
        strncpy_s(m_themeNameBuf, m_themeNameShown.c_str(), _TRUNCATE);
    }
    if (!ui.CollapsingHeader("Edit Theme", false)) return;
    ui.PushId("theme editor");
    const auto report = [&](bool succeeded, const std::string& done, const std::string& error)
    {
        m_themeStatusSucceeded = succeeded;
        m_themeStatus = succeeded ? done : error;
    };
    ui.InputText("Theme Name", m_themeNameBuf, sizeof(m_themeNameBuf));
    ui.Tooltip("Saving under another name makes a new theme.");
    std::string error;
    if (ui.Button("Save Theme"))
    {
        const std::string name = m_themeNameBuf;
        const bool saved = Gui::SaveTheme(name, &error);
        report(saved, "Saved " + name + ".", error);
        if (saved && m_settings.editorTheme != name)
        {
            m_settings.editorTheme = m_themeNameShown = name;
            NotifyChanged();
        }
    }
    ui.Tooltip("Writes the theme's file.");
    ui.SameLine();
    ui.BeginDisabled(!Gui::IsThemeEdited());
    if (ui.Button("Discard Changes"))
    {
        const bool applied = Gui::ApplyTheme(m_settings.editorTheme, &error);
        report(applied, "Changes discarded.", error);
    }
    ui.EndDisabled();
    ui.Tooltip("Back to the theme as it was saved.");
    ui.SameLine();
    if (ui.Button("Delete Theme"))
    {
        const bool deleted = Gui::DeleteTheme(m_settings.editorTheme, &error);
        report(deleted, "Deleted the file of " + m_settings.editorTheme + ".", error);
        const auto& themes = Gui::Themes();
        if (deleted && !themes.empty() && std::find(themes.begin(), themes.end(), m_settings.editorTheme) == themes.end())
        {
            m_settings.editorTheme = themes.front();
            NotifyChanged();
        }
    }
    ui.Tooltip("Deletes the theme's file. A built-in theme that was changed gets its own values back.");

    std::string group;
    for (GuiThemeValue& value : values)
    {
        if (value.group != group)
        {
            group = value.group;
            ui.Spacing();
            ui.Label(group.c_str());
            ui.Separator();
        }
        const std::string label = ThemeLabel(value.name);
        const bool changed = value.isColor ? ui.ColorEdit4(label.c_str(), &value.value.x)
            : ui.SliderFloat(label.c_str(), &value.value.x, value.minimum, value.maximum);
        // Whole pixels, but for the one share.
        if (changed && !value.isColor && value.maximum > 1.f) value.value.x = std::round(value.value.x);
        if (changed) Gui::SetThemeValue(value.name, value.value);
    }
    ui.PopId();
}
}
