#include "pch.h"
#include "Editor/Commands/EditorCommandContext.h"
#include "Editor/Commands/EditorCommandText.h"

#include "Core/Model/Settings/ProjectLayers.h"
#include "Core/ProjectLoader.h"
#include "Core/Renderers/RendererFactory.h"
#include "Core/Scene/Scene.h"
#include "Core/Scene/Settings/SceneSettingsSerialization.h"
#include "Editor/CodeEditorLink.h"
#include "Editor/Core/View/Views/PreferencesView.h"
#include "Editor/GameBuildManager.h"
#include "Editor/Input/EditorKeyBindings.h"
#include "Editor/State/EditorState.h"
#include "Editor/UI/EditorUiPackages.h"
#include "Core/UI/Gui/Gui.h"

#include <pugixml.hpp>
#include <algorithm>
#include <cctype>
#include <cstdlib>

// Settings by name, in four groups:
//   scene.<field>         the open scene's settings, as its file stores them
//   project.<element>     Project Preferences, as the .proj file stores them
//   keybinds.<action>     the editor's shortcuts
//   export.<field>        Preferences > Export > video; not saved
// Project settings go through the project file's own writer and reader, so
// ranges and fallbacks are the same as when a project opens.
namespace Engine::Editor
{
using namespace Engine::Commands;

namespace
{
constexpr size_t MaximumLightingBands = 8;      // as in Preferences > Rendering

struct Setting
{
    std::string path, tab;      // tab: where the editor shows it
    JsonValue value;
};

// ---- project.* -------------------------------------------------------------
// The project settings as the project file stores them.
class ProjectDocument
{
public:
    struct Leaf
    {
        std::string path, tab, text;
        pugi::xml_node node;
        pugi::xml_attribute attribute;      // without one, the node's text
        bool isString = false;
    };

    explicit ProjectDocument(const PreferencesView& preferences)
    {
        m_project = m_document.append_child("Project");
        // The file's writer leaves out elements a project file does not have.
        auto group = m_project.append_child("PropertyGroup");
        for (const char* name : { "ProjectName", "AssetsDirectory", "DefaultScene", "Libraries", "EditorRenderingAPI",
            "GameRenderingAPI", "ClearColorR", "ClearColorG", "ClearColorB", "TargetFramerate", "AspectRatioMode",
            "GameAspectRatio", "GameWindowWidth", "GameWindowHeight", "LetterboxColorR", "LetterboxColorG",
            "LetterboxColorB", "LetterboxColorA", "CodeEditor" }) group.append_child(name);
        preferences.WriteSettings(m_project);
    }

    std::vector<Leaf> Leaves() const
    {
        std::vector<Leaf> leaves;
        for (const auto element : Group().children())
        {
            if (element.type() != pugi::node_element) continue;
            const std::string name = element.name(), path = "project." + name, tab = Tab(name);
            if (!element.first_attribute() && !HasElements(element))
                leaves.push_back({ path, tab, element.child_value(), element, {}, IsString(name) });
            else
                AddElement(element, path, tab, leaves);
        }
        return leaves;
    }

    static JsonValue Value(const Leaf& leaf)
    {
        if (leaf.isString) return JsonValue(leaf.text);
        if (leaf.text == "true" || leaf.text == "false") return JsonValue(leaf.text == "true");
        char* end = nullptr;
        const double number = std::strtod(leaf.text.c_str(), &end);
        if (!leaf.text.empty() && !*end) return Tidy(JsonValue(number));
        return JsonValue(leaf.text);
    }

    static void Assign(Leaf& leaf, const std::string& text)
    {
        if (leaf.attribute) leaf.attribute.set_value(text.c_str());
        else leaf.node.text().set(text.c_str());
    }

    pugi::xml_node Group() const { return m_project.child("PropertyGroup"); }
    pugi::xml_node Project() const { return m_project; }

private:
    static bool HasElements(const pugi::xml_node& node)
    {
        for (const auto child : node.children()) if (child.type() == pugi::node_element) return true;
        return false;
    }
    static bool IsString(const std::string& name)
    {
        static const char* const Names[] = { "ProjectName", "AssetsDirectory", "DefaultScene", "Libraries", "EditorRenderingAPI",
            "GameRenderingAPI", "GraphicsDevice", "EditorTheme", "EditorUi", "CodeEditor", "AspectRatioMode", "Name", "Active", "Renderers", "GraphicsProfile", "Window",
            "AppId", "Orientation", "Icon" };
        return std::any_of(std::begin(Names), std::end(Names), [&](const char* known) { return name == known; });
    }
    static std::string Tab(const std::string& name)
    {
        static const std::pair<const char*, const char*> Tabs[] = {
            { "ProjectName", "General" }, { "AssetsDirectory", "Paths" }, { "DefaultScene", "Paths" },
            { "Libraries", "Paths" },
            { "RenderingEffects", "Effects" }, { "Layers", "Layers" }, { "DetailBudget", "Layers" },
            { "VideoProfiles", "Video Profiles" }, { "AspectRatioMode", "Game" }, { "GameAspectRatio", "Game" },
            { "GameWindowWidth", "Game" }, { "GameWindowHeight", "Game" }, { "LetterboxColorR", "Game" },
            { "LetterboxColorG", "Game" }, { "LetterboxColorB", "Game" }, { "LetterboxColorA", "Game" },
            { "CodeEditor", "Editor" }, { "EditorMaxFPS", "Editor" }, { "EditorTheme", "Editor" }, { "EditorUi", "Editor" }, { "EditorUiScale", "Editor" },
            { "EditorHistoryLimit", "Editor" }, { "CommandAccess", "Editor" },
            { "DebugHierarchyInteractions", "Debug" }, { "EditorCountGpuWork", "Performance panel" },
            { "BuildTargets", "Build Targets" } };
        for (const auto& [element, tab] : Tabs) if (name == element) return tab;
        return "Rendering";
    }
    // Attributes, then list entries by their Name ("project.Layers.Trees.BudgetWeight").
    static void AddElement(const pugi::xml_node& element, const std::string& path, const std::string& tab,
        std::vector<Leaf>& leaves)
    {
        for (const auto attribute : element.attributes())
            leaves.push_back({ path + "." + attribute.name(), tab, attribute.value(), element, attribute,
                IsString(attribute.name()) });
        size_t index = 0;
        for (const auto child : element.children())
        {
            if (child.type() != pugi::node_element) continue;
            std::string name = child.attribute("Name").value();
            size_t same = 0;
            for (const auto sibling : element.children()) same += name == sibling.attribute("Name").value();
            if (name.empty() || name.find('.') != std::string::npos || same > 1) name = std::to_string(index);
            AddElement(child, path + "." + name, tab, leaves);
            ++index;
        }
    }

    pugi::xml_document m_document;
    pugi::xml_node m_project;
};

// Applies an edited document as Preferences would. Empty, or what went wrong.
std::string ApplyProject(EditorCommandContext& context, const ProjectDocument& document)
{
    PreferencesView& preferences = *context.state.GetPreferences();
    Engine::Model::ProjectSettings settings = preferences.GetSettings();
    try { Engine::Core::ProjectLoader().ReadPreferences(document.Project(), settings); }
    catch (const std::exception&) { return "The value is out of range."; }
    std::string error;
    return preferences.ApplySettings(std::move(settings), error) ? std::string() : error;
}

// ---- All groups ------------------------------------------------------------
std::vector<Setting> CollectSettings(const EditorCommandContext& context)
{
    std::vector<Setting> settings;
    const auto addJson = [&](const JsonValue& values, const std::string& prefix, const char* tab)
    {
        std::vector<std::pair<std::string, JsonValue>> leaves;
        FlattenJson(values, prefix, leaves);
        for (auto& [path, value] : leaves) settings.push_back({ path, tab, Tidy(value) });
    };
    if (const auto* scene = context.state.GetScene())
        addJson(Engine::Scene::SerializeSceneSettings(scene->settings), "scene", "Scene Settings");
    if (auto* preferences = context.state.GetPreferences())
    {
        const ProjectDocument document(*preferences);
        for (const auto& leaf : document.Leaves())
            settings.push_back({ leaf.path, leaf.tab, ProjectDocument::Value(leaf) });
        for (const auto& entry : EditorKeyBindings::Get().Entries())
            settings.push_back({ std::string("keybinds.") + entry.id, "Keybinds",
                JsonValue(EditorKeyBindings::Get().ShortcutLabel(entry.command)) });
        addJson(preferences->GetExportSettings(), "export", "Export");
    }
    return settings;
}

// A full name, or the end of one when only one setting ends like that ("Fxaa").
const Setting* FindSetting(const std::vector<Setting>& settings, const std::string& name, std::string& error)
{
    const std::string wanted = Lower(name);
    std::vector<const Setting*> matches;
    std::string similar;
    size_t similarCount = 0;
    for (const auto& setting : settings)
    {
        const std::string path = Lower(setting.path);
        if (path == wanted) return &setting;
        if (path.size() > wanted.size() && path[path.size() - wanted.size() - 1] == '.' &&
            path.compare(path.size() - wanted.size(), wanted.size(), wanted) == 0) matches.push_back(&setting);
        if (!wanted.empty() && path.find(wanted) != std::string::npos && ++similarCount <= 12)
            similar += "\n  " + setting.path;
    }
    if (matches.size() == 1) return matches.front();
    error = matches.empty() ? "No setting '" + name + "'." : "'" + name + "' could be several settings.";
    error += similar.empty() ? " 'engine settings list' shows them." : " Similar:" + similar;
    return nullptr;
}

// The values a setting can have; empty when anything of its type goes.
std::vector<std::string> Choices(const EditorCommandContext& context, const std::string& path)
{
    std::vector<std::string> choices;
    if (path == "project.EditorRenderingAPI" || path == "project.GameRenderingAPI")
    {
        for (const auto& option : Engine::Renderers::RendererFactory::GetRendererOptions())
            if (option.available) choices.push_back(option.name);
    }
    else if (path == "project.GraphicsDevice") choices = Engine::Renderers::RendererFactory::GetGraphicsDevices();
    else if (path == "project.AspectRatioMode") choices = { "Free", "Locked", "Hardcoded" };
    else if (path == "project.EditorTheme") choices = Gui::Themes();
    else if (path == "project.EditorUi")
        for (const auto& package : EditorUiPackages()) choices.push_back(package.name);
    else if (path == "project.CodeEditor")
    {
        choices.push_back("None");
        for (const auto& editor : DetectCodeEditors()) choices.push_back(editor.id);
    }
    else if (path.rfind("project.BuildTargets.", 0) == 0 && path.size() > 16 &&
        path.compare(path.size() - 16, 16, ".GraphicsProfile") == 0)
        for (const auto& [value, name] : Engine::Model::BuildTargetProfiles()) choices.push_back(name);
    else if (path.rfind("project.BuildTargets.", 0) == 0 && path.size() > 28 && path.compare(path.size() - 7, 7, ".Window") == 0)
    {
        if (const auto* target = Engine::Model::FindBuildTargetInfo(path.substr(21, path.size() - 28))) choices = target->windows;
    }
    else if (path.rfind("project.BuildTargets.", 0) == 0 && path.size() > 12 && path.compare(path.size() - 12, 12, ".Orientation") == 0)
        choices = Engine::Model::BuildTargetOrientations();
    else if (path == "project.VideoProfiles.Active")
    {
        choices.push_back("");      // none
        for (const auto& profile : context.state.GetPreferences()->GetSettings().videoProfiles)
            choices.push_back(profile.name);
    }
    return choices;
}

JsonValue Describe(const Setting& setting)
{
    JsonValue item = JsonValue::MakeObject();
    item.Set("name", JsonValue(setting.path));
    item.Set("value", setting.value);
    item.Set("tab", JsonValue(setting.tab));
    return item;
}

bool keybindsChanged = false;       // by a command, and not saved yet

std::string SaveKeybinds()
{
    if (!EditorKeyBindings::Get().Save()) return EditorKeyBindings::Get().LastError();
    keybindsChanged = false;
    return {};
}

std::string SetKeybind(const std::string& id, const std::string& text)
{
    auto& keybinds = EditorKeyBindings::Get();
    std::vector<EditorKeyBinding> bindings;
    for (size_t begin = 0; begin <= text.size();)
    {
        const size_t end = std::min(text.find('/', begin), text.size());
        EditorKeyBinding binding;
        std::string error;
        if (!EditorKeyBindings::ParseBinding(text.substr(begin, end - begin), binding, error)) return error;
        if (!binding.Empty()) bindings.push_back(std::move(binding));
        begin = end + 1;
    }
    while (keybinds.BindingColumnCount() < bindings.size()) keybinds.AddBindingColumn();
    bindings.resize(keybinds.BindingColumnCount());
    for (auto& entry : keybinds.Entries())
        if (id == entry.id) { entry.bindings = std::move(bindings); keybindsChanged = true; return {}; }
    return "No shortcut '" + id + "'.";
}

std::string SaveProject(EditorCommandContext& context)
{
    auto* preferences = context.state.GetPreferences();
    if (preferences->GetProjectFile().empty())
        return "Engine Sandbox has no project file, so project settings last until the editor closes.";
    return preferences->SaveSettings() ? std::string() : "Could not write " + preferences->GetProjectFile() + ".";
}

CommandResult ChangedResult(const Setting& before, const JsonValue& now, const std::string& note)
{
    JsonValue data = JsonValue::MakeObject();
    data.Set("name", JsonValue(before.path));
    data.Set("value", now);
    data.Set("previous", before.value);
    return CommandResult::Success(before.path + " = " + ValueText(now) + "  (was " + ValueText(before.value) + ")" +
        (note.empty() ? "" : "\n" + note), std::move(data));
}

// ---- Commands --------------------------------------------------------------
CommandOutcome List(EditorCommandContext& context, const CommandArguments& arguments)
{
    const std::string filter = Lower(arguments.String("filter")), tab = Lower(arguments.String("tab"));
    JsonValue list = JsonValue::MakeArray();
    std::string text;
    for (const auto& setting : CollectSettings(context))
    {
        if (!filter.empty() && Lower(setting.path).find(filter) == std::string::npos) continue;
        if (!tab.empty() && Lower(setting.tab) != tab) continue;
        list.Push(Describe(setting));
        text += setting.path + " = " + ValueText(setting.value) + "\n";
    }
    JsonValue data = JsonValue::MakeObject();
    data.Set("settings", std::move(list));
    return CommandResult::Success(text.empty() ? "No settings match." : text, std::move(data));
}

CommandOutcome Get(EditorCommandContext& context, const CommandArguments& arguments)
{
    const auto settings = CollectSettings(context);
    std::string error;
    const Setting* setting = FindSetting(settings, arguments.String("name"), error);
    if (!setting) return CommandResult::Failure(error);
    JsonValue data = Describe(*setting);
    const auto choices = Choices(context, setting->path);
    std::string text = ValueText(setting->value);
    if (!choices.empty())
    {
        JsonValue list = JsonValue::MakeArray();
        for (const auto& choice : choices) list.Push(JsonValue(choice));
        data.Set("choices", std::move(list));
        text += "\n(one of: " + Joined(choices) + ")";
    }
    return CommandResult::Success(text, std::move(data));
}

CommandOutcome Set(EditorCommandContext& context, const CommandArguments& arguments)
{
    const auto settings = CollectSettings(context);
    std::string error;
    const Setting* found = FindSetting(settings, arguments.String("name"), error);
    if (!found) return CommandResult::Failure(error);
    const Setting before = *found;
    const bool save = arguments.Flag("save");

    JsonValue value;
    if (!ConvertToTypeOf(before.value, arguments.String("value"), value, error))
        return CommandResult::Failure(before.path + " " + error + ".", UsageError);
    if (const auto choices = Choices(context, before.path); !choices.empty())
    {
        const auto choice = std::find_if(choices.begin(), choices.end(),
            [&](const std::string& known) { return Lower(known) == Lower(value.AsString()); });
        if (choice == choices.end())
            return CommandResult::Failure(before.path + " must be one of: " + Joined(choices) + ".", UsageError);
        value = JsonValue(*choice);
    }

    const std::string group = before.path.substr(0, before.path.find('.'));
    const std::string path = before.path.substr(group.size() + 1);
    const auto readBack = [&context, name = before.path]
    {
        for (const auto& setting : CollectSettings(context)) if (setting.path == name) return setting.value;
        return JsonValue();
    };
    if (group == "scene")
    {
        if (save) return CommandResult::Failure("Scene settings are saved with the scene: 'engine scene save'.", UsageError);
        if (context.state.IsSceneLoadPending()) return CommandResult::Failure("A scene is still loading. 'engine wait' waits for it.");
        auto& target = context.state.GetScene()->settings;
        JsonValue values = Engine::Scene::SerializeSceneSettings(target);
        if (!SetJsonPath(values, path, value)) return CommandResult::Failure("Could not set " + before.path + ".");
        Engine::Scene::DeserializeSceneSettings(target, values);
        const PlayState play = context.build.GetPlayState();
        const bool playing = play == PlayState::Playing || play == PlayState::Paused;
        // As an edit in the panel: it can be undone and marks the scene unsaved.
        if (!playing) context.state.ReportSceneEditInProgress(true);
        const uint64_t limit = context.frame + 180;
        return CommandOutcome::Poll([&context, before, readBack, playing, limit, start = context.frame]() -> std::optional<CommandResult>
        {
            // Until the undo history has it, "unsaved" can still say no.
            if (!playing && (context.frame < start + 2 || !context.state.IsSceneEditSettled()) && context.frame < limit)
                return std::nullopt;
            return ChangedResult(before, readBack(), playing ? "Play mode: Stop restores the old value." : "");
        });
    }
    std::string note;
    if (group == "project")
    {
        ProjectDocument document(*context.state.GetPreferences());
        auto leaves = document.Leaves();
        const auto leaf = std::find_if(leaves.begin(), leaves.end(), [&](const auto& entry) { return entry.path == before.path; });
        if (leaf == leaves.end()) return CommandResult::Failure("Could not set " + before.path + ".");
        ProjectDocument::Assign(*leaf, ValueText(value));
        error = ApplyProject(context, document);
        if (error.empty() && save) error = SaveProject(context);
        if (path == "EditorRenderingAPI") note = "The editor uses it after a restart.";
        if (!save) note += std::string(note.empty() ? "" : " ") + "Not saved; add --save or run 'engine settings save'.";
    }
    else if (group == "keybinds")
    {
        error = SetKeybind(path, value.AsString());
        if (error.empty() && save) error = SaveKeybinds();
        if (!save) note = "Not saved; add --save or run 'engine settings save'.";
    }
    else
    {
        JsonValue values = JsonValue::MakeObject();
        values.Set(path, value);
        context.state.GetPreferences()->SetExportSettings(values);
        if (save) error = "Export settings last until the editor closes; they are not saved.";
    }
    if (!error.empty()) return CommandResult::Failure(error);
    JsonValue now = readBack();
    if (now.IsNull()) now = value;      // renamed itself: a list entry's Name
    if (ValueText(now) != ValueText(value)) note = "Limited to the allowed range. " + note;
    return ChangedResult(before, now, note);
}

CommandOutcome Save(EditorCommandContext& context, const CommandArguments&)
{
    if (keybindsChanged)
        if (const std::string error = SaveKeybinds(); !error.empty()) return CommandResult::Failure(error);
    if (context.state.GetPreferences()->HasUnsavedSettings())
        if (const std::string error = SaveProject(context); !error.empty()) return CommandResult::Failure(error);
    return CommandResult::Success("Project settings and shortcuts are saved.");
}

// Entries of the lists in Preferences: their XML element, its container, limit.
struct SettingList
{
    const char* name;
    const char* container;
    const char* element;
    size_t minimum, maximum;
};
const SettingList* FindList(const std::string& name)
{
    static const SettingList Lists[] = {
        { "layers", "Layers", "Layer", 1, Engine::Model::MaxProjectLayers },
        { "sorting-layers", "SortingLayers", "SortingLayer", 0, Engine::Model::MaxSortingLayers },
        { "video-profiles", "VideoProfiles", "Profile", 0, 64 },
        { "lighting-bands", "DistanceLighting", "Band", 1, MaximumLightingBands } };
    for (const auto& list : Lists) if (name == list.name) return &list;
    return nullptr;
}

CommandOutcome ChangeList(EditorCommandContext& context, const CommandArguments& arguments, bool add)
{
    const SettingList& list = *FindList(arguments.String("list"));
    const std::string name = arguments.String("name");
    ProjectDocument document(*context.state.GetPreferences());
    auto container = document.Group().child(list.container);
    size_t count = 0;
    pugi::xml_node existing, last;
    for (const auto entry : container.children(list.element))
    {
        ++count;
        last = entry;
        if (!existing && Lower(entry.attribute("Name").value()) == Lower(name)) existing = entry;
    }
    if (name.empty()) return CommandResult::Failure("It needs a name.", UsageError);
    std::string note;
    if (add)
    {
        if (existing) return CommandResult::Failure("There already is '" + std::string(existing.attribute("Name").value()) + "'.");
        if (count >= list.maximum) return CommandResult::Failure("There can be no more than " + std::to_string(list.maximum) + ".");
        auto entry = last ? container.append_copy(last) : container.append_child(list.element);
        if (!entry.attribute("Name")) entry.append_attribute("Name");
        entry.attribute("Name").set_value(name.c_str());
        if (last) note = "It starts with the values of '" + std::string(last.attribute("Name").value()) + "'.";
    }
    else
    {
        if (!existing) return CommandResult::Failure("There is no '" + name + "'.");
        const bool first = existing == container.child(list.element);
        if (count <= list.minimum) return CommandResult::Failure("The last one cannot be removed.");
        if (first && std::string(list.name) == "layers") return CommandResult::Failure("The first layer is fixed.");
        container.remove_child(existing);
        if (std::string(list.name) == "layers") note = "Objects keep their layer number, so the layers after it moved down one.";
    }
    std::string error = ApplyProject(context, document);
    if (error.empty() && arguments.Flag("save")) error = SaveProject(context);
    if (!error.empty()) return CommandResult::Failure(error);
    if (!arguments.Flag("save")) note += std::string(note.empty() ? "" : "\n") + "Not saved; add --save or run 'engine settings save'.";
    JsonValue data = JsonValue::MakeObject();
    data.Set("list", JsonValue(std::string("project.") + list.container));
    data.Set("name", JsonValue(name));
    return CommandResult::Success((add ? "Added " : "Removed ") + name + ".\n" + note, std::move(data));
}
}

void RegisterSettingsCommands()
{
    const CommandArgument save{ "save", ArgumentType::Boolean, "also write it to the project file" };

    Command command;
    command.name = "settings.list";
    command.help = "Scene, project, shortcut and export settings with their values.";
    command.arguments = {
        { "filter", ArgumentType::String, "only names containing this text", false, true },
        { "tab", ArgumentType::String, "only one Preferences tab: Rendering, Effects, Editor, ..." } };
    command.examples = { "settings list scene.", "settings list shadow", "settings list --tab Effects" };
    RegisterEditorCommand(command, List);

    command = {};
    command.name = "settings.get";
    command.help = "One setting's value, and what it can be.";
    command.arguments = { { "name", ArgumentType::String, "its name, or the end of it when that is unique", true, true } };
    command.examples = { "settings get project.EditorTheme", "settings get Fxaa" };
    RegisterEditorCommand(command, Get);

    command = {};
    command.name = "settings.set";
    command.help = "Changes a setting. Scene settings can be undone; project settings apply at once.";
    command.arguments = {
        { "name", ArgumentType::String, "as in settings list", true, true },
        { "value", ArgumentType::String, "the new value; a colour or vector as 1,0.5,0", true, true }, save };
    command.examples = { "settings set scene.ambientColor 0.1,0.1,0.15", "settings set project.RenderingEffects.Bloom false --save",
        "settings set keybinds.build.build \"Ctrl+B / F7\"" };
    command.changesData = true;
    RegisterEditorCommand(command, Set);

    command = {};
    command.name = "settings.save";
    command.help = "Saves the project settings and shortcuts that changed.";
    command.changesData = true;
    RegisterEditorCommand(command, Save);

    const std::vector<CommandArgument> listArguments = {
        { "list", ArgumentType::String, "which list", true, true, false, { "layers", "sorting-layers", "video-profiles", "lighting-bands" } },
        { "name", ArgumentType::String, "the entry's name", true, true }, save };
    command = {};
    command.name = "settings.add";
    command.help = "Adds a layer, video profile or distance lighting band.";
    command.arguments = listArguments;
    command.examples = { "settings add layers Trees" };
    command.changesData = true;
    RegisterEditorCommand(command, [](EditorCommandContext& context, const CommandArguments& arguments)
    { return ChangeList(context, arguments, true); });

    command = {};
    command.name = "settings.remove";
    command.help = "Removes a layer, video profile or distance lighting band.";
    command.arguments = listArguments;
    command.changesData = true;
    RegisterEditorCommand(command, [](EditorCommandContext& context, const CommandArguments& arguments)
    { return ChangeList(context, arguments, false); });

    command = {};
    command.name = "settings.reset_keybinds";
    command.help = "Restores and saves the default shortcuts.";
    command.changesData = command.needsConfirmation = true;
    RegisterEditorCommand(command, [](EditorCommandContext&, const CommandArguments&) -> CommandOutcome
    {
        auto& keybinds = EditorKeyBindings::Get();
        if (!keybinds.ResetToDefaults() || !keybinds.Save()) return CommandResult::Failure(keybinds.LastError());
        keybindsChanged = false;
        return CommandResult::Success("Default shortcuts restored.");
    });
}
}
