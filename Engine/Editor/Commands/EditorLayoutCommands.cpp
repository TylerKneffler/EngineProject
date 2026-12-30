#include "pch.h"
#include "Editor/Commands/UiTask.h"

#include "Editor/Core/View/EditorPanels.h"
#include "Editor/Core/View/IEditorPanel.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/Core/View/Views/PreferencesView.h"
#include "Editor/State/EditorState.h"
#include "Core/UI/Gui/Gui.h"
#include "Core/UI/Kit/ThemeFile.h"

#include <algorithm>

namespace Engine::Editor
{
using namespace Engine::Commands;
namespace fs = std::filesystem;

namespace
{
constexpr const char* PreferencesTitle = "Project Preferences";

struct ToolbarPart { const char* name; const char* help; bool EditorState::ToolbarVisibility::* shown; };
// The entries of Tools > Settings.
constexpr ToolbarPart ToolbarParts[]{
    { "play", "Play Controls", &EditorState::ToolbarVisibility::playControls },
    { "mode", "Edit Mode", &EditorState::ToolbarVisibility::editMode },
    { "save", "Save", &EditorState::ToolbarVisibility::save },
    { "undo", "Undo / Redo", &EditorState::ToolbarVisibility::undoRedo },
    { "mode-tools", "Mode Tools", &EditorState::ToolbarVisibility::modeTools },
    { "transform", "Transform Tools", &EditorState::ToolbarVisibility::transformTools },
    { "display", "Scene Display", &EditorState::ToolbarVisibility::sceneDisplay },
    { "prefab", "Prefab Actions", &EditorState::ToolbarVisibility::prefabActions },
    { "edit", "Edit Tools", &EditorState::ToolbarVisibility::toolDetails },
    { "paint", "Paint Tools", &EditorState::ToolbarVisibility::paintTools } };

std::vector<std::string> PanelTypes()
{
    std::vector<std::string> types = EditorPanelTypes();
    types.push_back("Animation Editor");
    types.push_back("Preferences");
    return types;
}

bool IsPreferences(const std::string& name)
{
    return Lower(name) == "preferences" || Lower(name) == Lower(PreferencesTitle);
}

IEditorPanel* FindPanel(EditorState& state, const std::string& name)
{
    for (const auto& panel : state.GetPanels())
    {
        if (!panel || !panel->IsOpen()) continue;
        const std::string title = Lower(VisibleLabel(panel->GetTitle()));
        // With or without the mark of unsaved changes.
        if (panel->GetTitle() == name || title == Lower(name) || title == Lower(name) + " *") return panel.get();
    }
    return nullptr;
}

std::string OpenTitles(EditorState& state)
{
    std::vector<std::string> titles;
    for (const auto& panel : state.GetPanels())
        if (panel && panel->IsOpen()) titles.push_back(VisibleLabel(panel->GetTitle()));
    return Joined(titles);
}

void Log(UiTask& task, const std::string& text)
{
    if (auto* console = task.context.state.GetConsole()) console->AddLog("[Layout] " + text);
}

// "bottom, with Console and Assets", from the last look.
std::string Place(const UiSnapshot& snapshot, const UiWindow& window)
{
    if (!window.dock) return "floating";
    std::string text, beside;
    if (window.host)
    {
        // With others in a floating window: those that share its tabs, and the rest of that window.
        std::string others;
        for (const UiWindow& other : snapshot.windows)
            if (other.host == window.host && other.dock != window.dock && other.kind == UiWindowKind::Window)
                others += (others.empty() ? "" : ", ") + UiWindowTitle(other);
        text = others.empty() ? "in a floating window" : "in a floating window with " + others;
    }
    else text = UiArea(window.rect, window.viewport);
    for (const UiWindow& other : snapshot.windows)
        if (other.dock == window.dock && &other != &window && other.kind == UiWindowKind::Window)
            beside += (beside.empty() ? ", tab beside " : ", ") + UiWindowTitle(other);
    return text + beside;
}

// Looks again and answers with where the panel is now.
void ReportPlace(UiTask& task, const std::string& name)
{
    task.Frames(2);
    task.Look();
    task.Then([&task, name]
    {
        const UiWindow& window = task.Window(name);
        const std::string place = Place(task.ui.Snapshot(), window);
        JsonValue data = JsonValue::MakeObject();
        data.Set("title", JsonValue(UiWindowTitle(window)));
        data.Set("place", JsonValue(place));
        data.Set("front", JsonValue(window.front));
        data.Set("rect", ToJson(window.rect));
        task.result = CommandResult::Success(UiWindowTitle(window) + "  " + place, std::move(data));
        return true;
    });
}

void Get(UiTask& task, const CommandArguments&)
{
    task.Look();
    task.Then([&task]
    {
        EditorState& state = task.context.state;
        const UiSnapshot& snapshot = task.ui.Snapshot();
        JsonValue panels = JsonValue::MakeArray(), toolbar = JsonValue::MakeObject();
        std::string text, hidden;
        const auto add = [&](const std::string& title)
        {
            std::string ignored;
            const UiWindow* window = FindUiWindow(snapshot, title, ignored);
            const std::string place = window ? Place(snapshot, *window) : "not drawn yet";
            text += (text.empty() ? "" : "\n") + VisibleLabel(title) + "  " + place +
                (window && !window->front ? "  (behind)" : window && window->focused ? "  (focused)" : "");
            JsonValue panel = JsonValue::MakeObject();
            panel.Set("title", JsonValue(VisibleLabel(title)));
            panel.Set("place", JsonValue(place));
            panel.Set("front", JsonValue(window && window->front));
            panel.Set("focused", JsonValue(window && window->focused));
            if (window) panel.Set("rect", ToJson(window->rect));
            panels.Push(std::move(panel));
        };
        for (const auto& panel : state.GetPanels()) if (panel && panel->IsOpen()) add(panel->GetTitle());
        if (state.IsShowingPreferences()) add(PreferencesTitle);
        for (const auto& part : ToolbarParts)
        {
            const bool shown = state.GetToolbarVisibility().*part.shown;
            toolbar.Set(part.name, JsonValue(shown));
            if (!shown) hidden += (hidden.empty() ? "" : ", ") + std::string(part.name);
        }
        JsonValue data = JsonValue::MakeObject();
        if (const auto* preferences = state.GetPreferences())
        {
            data.Set("theme", JsonValue(preferences->GetSettings().editorTheme));
            text += "\nTheme: " + preferences->GetSettings().editorTheme;
        }
        text += "\nToolbar: " + (hidden.empty() ? std::string("all sections shown") : "hidden " + hidden);
        data.Set("panels", std::move(panels));
        data.Set("toolbar", std::move(toolbar));
        task.result = CommandResult::Success(text, std::move(data));
        return true;
    });
}

void Open(UiTask& task, const CommandArguments& arguments)
{
    const std::string typed = arguments.String("type");
    const auto types = PanelTypes();
    const auto type = std::find_if(types.begin(), types.end(), [&](const std::string& name) { return Lower(name) == Lower(typed); });
    if (type == types.end()) throw UiFailure{ "There is no panel type '" + typed + "'. Types: " + Joined(types) + ".", UsageError };
    EditorState& state = task.context.state;
    std::string title;
    if (*type == "Animation Editor")
    {
        // Its window is titled after the animation it opens.
        task.Look();
        task.RememberWindows();
        task.Then([&task] { task.context.state.OpenAnimationEditor(); task.Frames(3); return true; });
        task.ReportWindows("Opened the Animation Editor.");
        return;
    }
    if (*type == "Preferences")
    {
        state.SetShowPreferences(true);
        title = PreferencesTitle;
    }
    else
    {
        bool existing = false;
        std::string error;
        const IEditorPanel* panel = OpenEditorPanel(state, *type, existing, error);
        if (!panel) throw UiFailure{ error };
        title = panel->GetTitle();
        if (!existing) Log(task, "Opened " + VisibleLabel(title) + ".");
    }
    task.Frames(2);
    task.Then([&task, title] { task.ui.FocusWindow(title); return true; });
    ReportPlace(task, title);
}

void Close(UiTask& task, const CommandArguments& arguments)
{
    const std::string name = arguments.String("panel");
    EditorState& state = task.context.state;
    if (IsPreferences(name))
    {
        if (!state.IsShowingPreferences()) throw UiFailure{ "The Preferences are not open." };
    }
    else if (!FindPanel(state, name))
        throw UiFailure{ "No panel '" + name + "' is open. Open: " + OpenTitles(state) +
            ". Tool windows close with 'engine ui click <window> \"#CLOSE\"'." };
    task.Look();
    task.RememberWindows();
    task.Then([&task, name]
    {
        EditorState& editor = task.context.state;
        if (IsPreferences(name)) editor.SetShowPreferences(false);
        else if (IEditorPanel* panel = FindPanel(editor, name)) panel->SetOpen(false);
        task.Frames(3);
        return true;
    });
    // A document with unsaved changes asks first; that popup is in the answer.
    task.ReportWindows("Closing " + name + ".");
}

// The name the UI knows a panel or tool window by.
std::string WindowName(UiTask& task, const std::string& typed)
{
    return task.Window(IsPreferences(typed) ? PreferencesTitle : typed).name;
}

void Focus(UiTask& task, const CommandArguments& arguments)
{
    const std::string name = arguments.String("panel");
    task.Look();
    task.Then([&task, name]
    {
        const std::string window = WindowName(task, name);
        task.ui.FocusWindow(window);
        ReportPlace(task, window);
        return true;
    });
}

void Dock(UiTask& task, const CommandArguments& arguments)
{
    const std::string name = arguments.String("panel"), target = arguments.String("target");
    const std::string typed = arguments.String("side", "tab");
    const UiDockSide side = typed == "left" ? UiDockSide::Left : typed == "right" ? UiDockSide::Right
        : typed == "top" ? UiDockSide::Top : typed == "bottom" ? UiDockSide::Bottom : UiDockSide::Tab;
    const double ratio = arguments.Number("ratio", .3);
    if (ratio < .05 || ratio > .95) throw UiFailure{ "--ratio must be 0.05 to 0.95.", UsageError };
    task.Look();
    task.Then([&task, name, target, side, ratio]
    {
        const std::string window = WindowName(task, name);
        std::string error;
        if (!task.ui.Dock(window, WindowName(task, target), side, static_cast<float>(ratio), error)) throw UiFailure{ error };
        ReportPlace(task, window);
        return true;
    });
}

void Float(UiTask& task, const CommandArguments& arguments)
{
    const std::string name = arguments.String("panel");
    const int width = arguments.Integer("width"), height = arguments.Integer("height");
    if (arguments.Has("width") != arguments.Has("height") || arguments.Has("x") != arguments.Has("y"))
        throw UiFailure{ "Give --width with --height, and --x with --y.", UsageError };
    if (arguments.Has("width") && (width < 50 || height < 50)) throw UiFailure{ "The size must be at least 50x50.", UsageError };
    const bool placed = arguments.Has("x");
    const int x = arguments.Integer("x"), y = arguments.Integer("y");
    task.Look();
    task.Then([&task, name, width, height, placed, x, y]
    {
        const UiWindow& window = task.Window(IsPreferences(name) ? PreferencesTitle : name);
        const std::string known = window.name;
        // --x and --y count from the main window, also for a panel that has a window of its own now.
        UiRect main = window.viewport;
        for (const UiWindow& other : task.ui.Snapshot().windows)
            if (other.nativeWindow == static_cast<void*>(task.context.window.GetHWND())) { main = other.viewport; break; }
        const float left = placed ? main.left + x : window.rect.left + 40.f;
        const float top = placed ? main.top + y : window.rect.top + 40.f;
        const bool move = placed || window.dock;
        if (window.dock) task.ui.Undock(known);
        // It leaves its place in the next frame, and can be moved after that.
        task.Frames(2);
        task.Then([&task, known, move, left, top, width, height, rect = window.rect]
        {
            task.ui.PlaceWindow(known, move ? left : rect.left, move ? top : rect.top,
                static_cast<float>(width), static_cast<float>(height));
            return true;
        });
        ReportPlace(task, known);
        return true;
    });
}

void Toolbar(UiTask& task, const CommandArguments& arguments)
{
    const std::string section = Lower(arguments.String("section")), state = arguments.String("state");
    auto& visible = task.context.state.GetToolbarVisibility();
    JsonValue data = JsonValue::MakeObject();
    std::string text;
    for (const auto& part : ToolbarParts)
    {
        if (!section.empty() && section != part.name && section != Lower(part.help)) continue;
        bool& shown = visible.*part.shown;
        if (!state.empty()) shown = state == "on";
        data.Set(part.name, JsonValue(shown));
        text += (text.empty() ? "" : "\n") + std::string(part.name) + "  " + (shown ? "on" : "off") + "  (" + part.help + ")";
    }
    if (text.empty())
    {
        std::vector<std::string> names;
        for (const auto& part : ToolbarParts) names.push_back(part.name);
        throw UiFailure{ "The toolbar has no section '" + section + "'. Sections: " + Joined(names) + ".", UsageError };
    }
    if (!state.empty()) Log(task, "Toolbar " + section + " " + state + ".");
    task.result = CommandResult::Success(text, std::move(data));
}

void Theme(UiTask& task, const CommandArguments& arguments)
{
    auto* preferences = task.context.state.GetPreferences();
    if (!preferences) throw UiFailure{ "The preferences are not loaded yet." };
    const std::string typed = arguments.String("name");
    auto settings = preferences->GetSettings();
    const auto& themes = Gui::Themes();
    if (!typed.empty())
    {
        const auto theme = std::find_if(themes.begin(), themes.end(), [&](const std::string& name) { return Lower(name) == Lower(typed); });
        if (theme == themes.end()) throw UiFailure{ "There is no theme '" + typed + "'. Themes: " + Joined(themes) + ".", UsageError };
        settings.editorTheme = *theme;
        std::string error;
        if (!preferences->ApplySettings(settings, error)) throw UiFailure{ error };
        Log(task, "Theme " + *theme + ".");
    }
    JsonValue names = JsonValue::MakeArray(), data = JsonValue::MakeObject();
    std::string text;
    for (const std::string& name : themes)
    {
        names.Push(JsonValue(name));
        text += (text.empty() ? "" : "\n") + name + (name == settings.editorTheme ? "  (current)" : "");
    }
    data.Set("theme", JsonValue(settings.editorTheme));
    data.Set("themes", std::move(names));
    if (!typed.empty()) text = "Theme: " + settings.editorTheme + ". 'engine settings save' keeps it for the project.";
    task.result = CommandResult::Success(text, std::move(data));
}

// "#3D7EF0" or "24".
std::string ThemeValueText(const GuiThemeValue& value)
{
    if (value.isColor) return UiKit::FormatColor({ value.value.x, value.value.y, value.value.z, value.value.w });
    char text[32];
    std::snprintf(text, sizeof(text), "%.4g", value.value.x);
    return text;
}

void ThemeValue(UiTask& task, const CommandArguments& arguments)
{
    const std::string name = arguments.String("name"), typed = arguments.String("value");
    std::vector<GuiThemeValue> values = Gui::ThemeValues();
    if (values.empty()) throw UiFailure{ "The themes of this UI are edited in their files: " + Gui::ThemeDirectory() + "." };
    if (!typed.empty())
    {
        const auto value = std::find_if(values.begin(), values.end(), [&](const GuiThemeValue& candidate) { return Lower(candidate.name) == Lower(name); });
        if (value == values.end()) throw UiFailure{ "A theme has no value '" + name + "'. 'engine layout theme-value' lists them.", UsageError };
        if (value->isColor)
        {
            UiKit::Color color;
            if (!UiKit::ParseColor(typed, color)) throw UiFailure{ value->name + " is a colour: #3D7EF0, or #3D7EF04D with its opacity.", UsageError };
            value->value = { color.r, color.g, color.b, color.a };
        }
        else
        {
            char* end = nullptr;
            value->value.x = std::strtof(typed.c_str(), &end);
            if (*end || !(value->value.x >= value->minimum && value->value.x <= value->maximum))
            {
                char range[96];
                std::snprintf(range, sizeof(range), " is a number from %g to %g.", value->minimum, value->maximum);
                throw UiFailure{ value->name + range, UsageError };
            }
        }
        Gui::SetThemeValue(value->name, value->value);
        Log(task, "Theme value " + value->name + " = " + ThemeValueText(*value) + ".");
        values = { *value };
    }
    JsonValue data = JsonValue::MakeObject();
    std::string text, group;
    for (const GuiThemeValue& value : values)
    {
        if (!name.empty() && Lower(value.name) != Lower(name)) continue;
        if (name.empty() && value.group != group) { group = value.group; text += (text.empty() ? "" : "\n") + group + ":"; }
        text += (text.empty() ? "" : "\n") + std::string(name.empty() ? "  " : "") + value.name + " = " + ThemeValueText(value);
        data.Set(value.name, JsonValue(ThemeValueText(value)));
    }
    if (text.empty()) throw UiFailure{ "A theme has no value '" + name + "'. 'engine layout theme-value' lists them.", UsageError };
    if (!typed.empty()) text += "\n'engine layout theme-save' writes the theme.";
    task.result = CommandResult::Success(text, std::move(data));
}

void ThemeSave(UiTask& task, const CommandArguments& arguments)
{
    auto* preferences = task.context.state.GetPreferences();
    if (!preferences) throw UiFailure{ "The preferences are not loaded yet." };
    auto settings = preferences->GetSettings();
    const std::string name = arguments.String("name").empty() ? settings.editorTheme : arguments.String("name");
    std::string error;
    if (!Gui::SaveTheme(name, &error)) throw UiFailure{ error };
    settings.editorTheme = name;
    if (!preferences->ApplySettings(settings, error)) throw UiFailure{ error };
    Log(task, "Theme " + name + " saved.");
    task.result = CommandResult::Success("Saved the theme " + name + " in " + Gui::ThemeDirectory() + ".");
}

void ThemeDelete(UiTask& task, const CommandArguments& arguments)
{
    auto* preferences = task.context.state.GetPreferences();
    if (!preferences) throw UiFailure{ "The preferences are not loaded yet." };
    const std::string name = arguments.String("name");
    if (!arguments.Flag("yes")) throw UiFailure{ "This deletes the file of the theme " + name + ". Add --yes.", UsageError };
    std::string error;
    if (!Gui::DeleteTheme(name, &error)) throw UiFailure{ error };
    auto settings = preferences->GetSettings();
    const auto& themes = Gui::Themes();
    if (settings.editorTheme == name && std::find(themes.begin(), themes.end(), name) == themes.end())
    {
        settings.editorTheme = themes.front();
        if (!preferences->ApplySettings(settings, error)) throw UiFailure{ error };
    }
    Log(task, "The file of the theme " + name + " deleted.");
    task.result = CommandResult::Success("Deleted the file of " + name + ". Theme: " + settings.editorTheme + ".");
}

void Save(UiTask& task, const CommandArguments& arguments)
{
    fs::path path = fs::u8path(task.context.ResolvePath(arguments.String("file"), arguments.callerDirectory));
    if (path.extension().empty()) path += ".ini";
    std::error_code ignored;
    if (fs::exists(path, ignored) && !arguments.Flag("yes"))
        throw UiFailure{ path.generic_string() + " already exists. Add --yes to replace it.", UsageError };
    if (path.has_parent_path()) fs::create_directories(path.parent_path(), ignored);
    std::string error;
    if (!task.ui.SaveLayout(path.u8string(), error)) throw UiFailure{ error };
    const std::string file = fs::absolute(path, ignored).lexically_normal().string();
    Log(task, "Saved " + file);
    JsonValue data = JsonValue::MakeObject();
    data.Set("path", JsonValue(file));
    task.result = CommandResult::Success("Saved " + file, std::move(data));
}

void Load(UiTask& task, const CommandArguments& arguments)
{
    const std::string file = task.context.ResolvePath(arguments.String("file"), arguments.callerDirectory);
    std::string error;
    if (!task.ui.LoadLayout(file, error)) throw UiFailure{ error };
    Log(task, "Loaded " + file);
    task.Frames(3);
    Get(task, arguments);
}

void Reset(UiTask& task, const CommandArguments& arguments)
{
    task.ui.ResetLayout();
    task.context.state.GetToolbarVisibility() = {};
    Log(task, "Back to the default layout.");
    task.Frames(3);
    Get(task, arguments);
}
}

void RegisterLayoutCommands()
{
    const CommandArgument panel{ "panel", ArgumentType::String, "its title; 'engine layout get' lists them", true, true };

    Command command;
    command.name = "layout.get";
    command.help = "Lists the open panels and where they are, hidden toolbar sections and the theme.";
    command.aliases = { "layout", "layout.list" };
    command.examples = { "layout get" };
    RegisterUiCommand(command, Get);

    command = {};
    command.name = "layout.open";
    command.help = "Opens a panel of the Views menu, or brings it to the front. Scene and Game open another one each time.";
    command.arguments = { { "type", ArgumentType::String, Joined(PanelTypes()), true, true } };
    command.examples = { "layout open Problems", "layout open Preferences" };
    command.changesData = true;
    RegisterUiCommand(command, Open);

    command = {};
    command.name = "layout.close";
    command.help = "Closes a panel as its X does: a document with unsaved changes asks first.";
    command.arguments = { panel };
    command.examples = { "layout close Performance" };
    command.changesData = true;
    RegisterUiCommand(command, Close);

    command = {};
    command.name = "layout.focus";
    command.help = "Brings a panel or tool window to the front and gives it the keyboard.";
    command.arguments = { panel };
    command.examples = { "layout focus Game" };
    RegisterUiCommand(command, Focus);

    command = {};
    command.name = "layout.dock";
    command.help = "Docks a panel with another one, as a tab or at a side of it. The layout is kept for the next start.";
    command.arguments = { panel, { "target", ArgumentType::String, "the docked panel to put it at", true, true },
        { "side", ArgumentType::String, "where (default tab)", false, false, false, { "tab", "left", "right", "top", "bottom" } },
        { "ratio", ArgumentType::Number, "its share of the space at a side (default 0.3)" } };
    command.examples = { "layout dock Console Assets", "layout dock Game Scene --side right --ratio 0.5" };
    command.changesData = true;
    RegisterUiCommand(command, Dock);

    command = {};
    command.name = "layout.float";
    command.help = "Takes a panel out of the dock, or moves a floating one.";
    command.arguments = { panel, { "x", ArgumentType::Integer, "pixels from the left of the window it is in" },
        { "y", ArgumentType::Integer, "pixels from the top" },
        { "width", ArgumentType::Integer, "its width" }, { "height", ArgumentType::Integer, "its height" } };
    command.examples = { "layout float Properties --x 200 --y 100 --width 400 --height 700" };
    command.changesData = true;
    RegisterUiCommand(command, Float);

    command = {};
    command.name = "layout.toolbar";
    command.help = "Lists the toolbar's sections, or shows or hides one until the editor closes.";
    command.arguments = { { "section", ArgumentType::String, "play, save, transform...; all without one", false, true },
        { "state", ArgumentType::String, "shown or not", false, true, false, { "on", "off" } } };
    command.examples = { "layout toolbar", "layout toolbar paint off" };
    command.changesData = true;
    RegisterUiCommand(command, Toolbar);

    command = {};
    command.name = "layout.theme";
    command.help = "Lists the editor's themes, or applies one.";
    command.arguments = { { "name", ArgumentType::String, "the theme", false, true } };
    command.examples = { "layout theme", "layout theme Graphite" };
    command.changesData = true;
    RegisterUiCommand(command, Theme);

    command = {};
    command.name = "layout.theme-value";
    command.help = "Lists the values of the theme in use, reads one, or sets it until another theme is applied. Only the engine's own UI has them.";
    command.arguments = { { "name", ArgumentType::String, "accent, rowHeight...; all without one", false, true },
        { "value", ArgumentType::String, "a colour, #3D7EF0 or #3D7EF04D, or a number", false, true } };
    command.examples = { "layout theme-value", "layout theme-value accent #2FA4C7", "layout theme-value rowHeight 26" };
    command.changesData = true;
    RegisterUiCommand(command, ThemeValue);

    command = {};
    command.name = "layout.theme-save";
    command.help = "Writes the theme in use, with its changed values, to its file, or makes a new one and applies it.";
    command.arguments = { { "name", ArgumentType::String, "the new theme's name; without it the current theme", false, true } };
    command.examples = { "layout theme-save", "layout theme-save Harbour" };
    command.changesData = true;
    RegisterUiCommand(command, ThemeSave);

    command = {};
    command.name = "layout.theme-delete";
    command.help = "Deletes a theme's file. A built-in theme that was changed gets its own values back.";
    command.arguments = { { "name", ArgumentType::String, "the theme", true, true }, { "yes", ArgumentType::Boolean, "delete it" } };
    command.examples = { "layout theme-delete Harbour --yes" };
    command.changesData = true;
    RegisterUiCommand(command, ThemeDelete);

    command = {};
    command.name = "layout.save";
    command.help = "Writes where panels are, and the toolbar's order, to a file.";
    command.arguments = { { "file", ArgumentType::Path, "the .ini to write", true, true },
        { "yes", ArgumentType::Boolean, "replace an existing file" } };
    command.examples = { "layout save .local/layouts/wide.ini" };
    RegisterUiCommand(command, Save);

    command = {};
    command.name = "layout.load";
    command.help = "Arranges the panels as a saved layout has them. Closed panels stay closed and take their place when opened. Replaces the current layout: save it first to keep it.";
    command.arguments = { { "file", ArgumentType::Path, "from 'layout save'", true, true } };
    command.examples = { "layout load .local/layouts/wide.ini --yes" };
    command.changesData = command.needsConfirmation = true;
    RegisterUiCommand(command, Load);

    command = {};
    command.name = "layout.reset";
    command.help = "Docks the standard panels where a new project has them and shows the whole toolbar.";
    command.examples = { "layout reset --yes" };
    command.changesData = command.needsConfirmation = true;
    RegisterUiCommand(command, Reset);
}
}
