#include "pch.h"
#include "Editor/Commands/EditorCommandContext.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Editor/Core/View/Views/PreferencesView.h"
#include "Editor/GameBuildManager.h"
#include "Editor/State/EditorState.h"

#include <algorithm>
#include <cctype>

#ifndef ENGINE_ASSETS_PATH
#define ENGINE_ASSETS_PATH "Engine/Core/Assets/"
#endif

namespace Engine::Editor
{
using namespace Engine::Commands;
namespace fs = std::filesystem;

namespace
{
std::vector<std::string> FindScenes(const EditorCommandContext& context)
{
    std::vector<std::string> scenes;
    if (!context.state.GetPreferences()) return scenes;
    const auto settings = context.state.GetPreferences()->GetSettings();
    std::error_code error;
    for (fs::recursive_directory_iterator entry(settings.sceneDirectory, fs::directory_options::skip_permission_denied, error), end;
        !error && entry != end; entry.increment(error))
        if (entry->path().extension() == ".scene") scenes.push_back(entry->path().generic_string());
    for (const auto& scene : settings.includedScenes)
        if (std::none_of(scenes.begin(), scenes.end(), [&](const std::string& known)
            { std::error_code ignored; return fs::equivalent(known, scene, ignored); })) scenes.push_back(scene);
    std::sort(scenes.begin(), scenes.end());
    return scenes;
}

bool SameName(const std::string& left, const std::string& right)
{
    return left.size() == right.size() && std::equal(left.begin(), left.end(), right.begin(),
        [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); });
}

// A path, or the name of a scene in the project's scene folder.
std::string ResolveScene(const EditorCommandContext& context, const CommandArguments& arguments, std::string& error)
{
    const std::string typed = arguments.String("path");
    const std::string path = context.ResolvePath(typed, arguments.callerDirectory);
    std::error_code ignored;
    if (fs::is_regular_file(path, ignored)) return path;
    std::string notFound;
    const std::string asset = ResolveAsset(context, typed, arguments.callerDirectory, notFound);
    if (fs::is_regular_file(asset, ignored)) return asset;
    const std::string name = fs::path(typed).stem().string();
    std::vector<std::string> matches;
    std::string similar;
    for (const auto& scene : FindScenes(context))
    {
        const std::string stem = fs::path(scene).stem().string();
        // A typed folder must not be ignored.
        if (SameName(stem, name) && !fs::path(typed).has_parent_path()) matches.push_back(scene);
        else if (similar.size() < 400 && !name.empty() && stem.find(name) != std::string::npos) similar += "\n  " + scene;
    }
    if (matches.size() == 1) return matches.front();
    if (matches.empty())
        error = "Scene file not found: " + typed + (similar.empty() ? ". 'engine scene list' shows the project's scenes."
            : "\nSimilar:" + similar);
    else
    {
        error = "Several scenes are named '" + name + "':";
        for (const auto& match : matches) error += "\n  " + match;
    }
    return {};
}

CommandResult SceneResult(const EditorCommandContext& context, const std::string& text)
{
    JsonValue data = JsonValue::MakeObject();
    data.Set("scene", JsonValue(context.state.GetCurrentScenePath()));
    data.Set("unsaved", JsonValue(context.state.HasMainSceneUnsavedChanges()));
    return CommandResult::Success(text, std::move(data));
}

// Empty when the scene may be replaced or saved now.
std::string Blocked(const EditorCommandContext& context, bool saving)
{
    const PlayState play = context.build.GetPlayState();
    if (play == PlayState::Building) return "The game is building. 'engine wait' waits for it.";
    if (saving && (play == PlayState::Playing || play == PlayState::Paused))
        return "Scenes cannot be saved in Play mode. Run 'engine play stop' first.";
    if (context.state.IsSceneLoadPending()) return "Another scene is still loading. 'engine wait' waits for it.";
    return {};
}

// Loads a scene with the caller's decision on unsaved changes, and waits for it.
CommandOutcome LoadScene(EditorCommandContext& context, const CommandArguments& arguments, const std::string& path)
{
    EditorState& state = context.state;
    if (const std::string blocked = Blocked(context, arguments.Flag("save")); !blocked.empty())
        return CommandResult::Failure(blocked);
    if (arguments.Flag("save") && arguments.Flag("discard"))
        return CommandResult::Failure("Give --save or --discard, not both.", UsageError);
    const bool unsaved = state.HasMainSceneUnsavedChanges();
    if (unsaved && !arguments.Flag("save") && !arguments.Flag("discard"))
        return CommandResult::Failure((state.GetCurrentScenePath().empty() ? "The open scene" : state.GetCurrentScenePath()) +
            " has unsaved changes. Add --save to save them or --discard to lose them.");
    if (unsaved && arguments.Flag("save") && state.GetCurrentScenePath().empty())
        return CommandResult::Failure("The open scene has no file yet. Use 'engine scene save-as <path>' first.");

    // A question that is still open is about another scene; this answers for it.
    if (state.HasPendingSceneLoadWarning()) state.CancelSceneLoad();
    const uint64_t load = state.GetLastSceneLoad().serial, save = state.GetLastSceneSave().serial;
    state.RequestSceneLoad(path);
    if (state.HasPendingSceneLoadWarning() && !state.ConfirmSceneLoad(unsaved && arguments.Flag("save")))
    {
        state.CancelSceneLoad();
        return CommandResult::Failure("The open scene could not be saved, so it stays open.");
    }
    return CommandOutcome::Poll([&context, load, save]() -> std::optional<CommandResult>
    {
        EditorState& current = context.state;
        if (current.GetLastSceneLoad().serial != load)
        {
            if (!current.GetLastSceneLoad().succeeded) return CommandResult::Failure(current.GetLastSceneLoad().message);
            return SceneResult(context, "Opened " + current.GetCurrentScenePath());
        }
        // The save before it failed: the editor now shows its question again.
        if (current.GetLastSceneSave().serial != save && !current.GetLastSceneSave().succeeded)
        {
            current.CancelSceneLoad();
            return CommandResult::Failure(current.GetLastSceneSave().message);
        }
        return std::nullopt;
    });
}

CommandOutcome WaitForSave(EditorCommandContext& context, uint64_t before)
{
    return CommandOutcome::Poll([&context, before]() -> std::optional<CommandResult>
    {
        const auto& result = context.state.GetLastSceneSave();
        if (result.serial == before || context.state.IsSceneSaveRunning()) return std::nullopt;
        if (!result.succeeded) return CommandResult::Failure(result.message);
        return SceneResult(context, "Saved " + result.path);
    });
}

CommandOutcome NewScene(EditorCommandContext& context, const CommandArguments& arguments)
{
    fs::path path = context.ResolvePath(arguments.String("path"), arguments.callerDirectory);
    if (path.extension() != ".scene") path += ".scene";
    std::error_code error;
    if (fs::exists(path, error) && !arguments.Flag("yes"))
        return CommandResult::Failure(path.generic_string() + " already exists. Add --yes to replace it.", UsageError);
    // Checked before anything is written.
    if (const std::string blocked = Blocked(context, arguments.Flag("save")); !blocked.empty())
        return CommandResult::Failure(blocked);
    if (context.state.HasMainSceneUnsavedChanges() && !arguments.Flag("save") && !arguments.Flag("discard"))
        return CommandResult::Failure("The open scene has unsaved changes. Add --save to save them or --discard to lose them.");
    const fs::path basics = fs::path(ENGINE_ASSETS_PATH) / "Scenes" / "Basics";
    const fs::path source = basics / (arguments.String("template", "3d") == "2d" ? "default_2d.scene" : "default.scene");
    if (path.has_parent_path()) fs::create_directories(path.parent_path(), error);
    if (!fs::copy_file(source, path, fs::copy_options::overwrite_existing, error))
        return CommandResult::Failure("Could not write " + path.generic_string() + ": " + error.message());
    return LoadScene(context, arguments, path.generic_string());
}

CommandOutcome SaveSceneAs(EditorCommandContext& context, const CommandArguments& arguments)
{
    if (const std::string blocked = Blocked(context, true); !blocked.empty()) return CommandResult::Failure(blocked);
    fs::path path = context.ResolvePath(arguments.String("path"), arguments.callerDirectory);
    if (path.extension().empty()) path += ".scene";
    std::error_code error;
    if (fs::exists(path, error) && !arguments.Flag("yes"))
        return CommandResult::Failure(path.generic_string() + " already exists. Add --yes to replace it.", UsageError);
    if (path.has_parent_path()) fs::create_directories(path.parent_path(), error);
    const uint64_t before = context.state.GetLastSceneSave().serial;
    if (!context.state.SaveMainSceneAs(path.generic_string()))
        return CommandResult::Failure("The scene could not be saved.");
    return WaitForSave(context, before);
}
}

void RegisterSceneCommands()
{
    const CommandArgument save{ "save", ArgumentType::Boolean, "save the open scene's changes first" };
    const CommandArgument discard{ "discard", ArgumentType::Boolean, "lose the open scene's unsaved changes" };

    Command command;
    command.name = "scene.open";
    command.help = "Opens a scene and waits until it has loaded. Stops Play mode.";
    command.arguments = {
        { "path", ArgumentType::Path, "a scene file, or the name of one in the scene folder", true, true }, save, discard };
    command.examples = { "scene open landscape_demo", "scene open Assets/Scenes/level.scene --save" };
    command.changesData = true;
    RegisterEditorCommand(command, [](EditorCommandContext& context, const CommandArguments& arguments) -> CommandOutcome
    {
        std::string error;
        const std::string path = ResolveScene(context, arguments, error);
        return path.empty() ? CommandOutcome(CommandResult::Failure(error)) : LoadScene(context, arguments, path);
    });

    command = {};
    command.name = "scene.reload";
    command.help = "Opens the current scene again from its file.";
    command.arguments = { discard };
    command.changesData = true;
    RegisterEditorCommand(command, [](EditorCommandContext& context, const CommandArguments& arguments) -> CommandOutcome
    {
        if (context.state.GetCurrentScenePath().empty()) return CommandResult::Failure("The open scene has no file.");
        return LoadScene(context, arguments, context.state.GetCurrentScenePath());
    });

    command = {};
    command.name = "scene.new";
    command.help = "Creates a scene file with a camera and a light, and opens it.";
    command.arguments = {
        { "path", ArgumentType::Path, "the new scene file; an existing one needs --yes", true, true },
        { "template", ArgumentType::String, "what it starts with (default 3d)", false, false, false, { "3d", "2d" } },
        save, discard };
    command.examples = { "scene new Assets/Scenes/test.scene" };
    command.changesData = true;
    RegisterEditorCommand(command, NewScene);

    command = {};
    command.name = "scene.save";
    command.help = "Saves the open scene.";
    command.changesData = true;
    RegisterEditorCommand(command, [](EditorCommandContext& context, const CommandArguments&) -> CommandOutcome
    {
        if (const std::string blocked = Blocked(context, true); !blocked.empty()) return CommandResult::Failure(blocked);
        if (context.state.GetCurrentScenePath().empty())
            return CommandResult::Failure("The scene has no file yet. Use 'engine scene save-as <path>'.");
        const uint64_t before = context.state.GetLastSceneSave().serial;
        if (!context.state.SaveMainSceneNow()) return CommandResult::Failure("The scene could not be saved.");
        return WaitForSave(context, before);
    });

    command = {};
    command.name = "scene.save_as";
    command.help = "Saves the open scene to another file, which becomes the open one.";
    command.arguments = { { "path", ArgumentType::Path, "the scene file; an existing one needs --yes", true, true } };
    command.changesData = true;
    RegisterEditorCommand(command, SaveSceneAs);

    command = {};
    command.name = "scene.save_all";
    command.help = "Saves the scene, all open documents and the project settings, as Ctrl+Shift+S does.";
    command.aliases = { "file.save_all" };
    command.changesData = true;
    RegisterEditorCommand(command, [](EditorCommandContext& context, const CommandArguments&) -> CommandOutcome
    {
        if (const std::string blocked = Blocked(context, true); !blocked.empty()) return CommandResult::Failure(blocked);
        if (context.state.GetCurrentScenePath().empty())
            return CommandResult::Failure("The scene has no file yet. Use 'engine scene save-as <path>' first.");
        context.state.SaveAll();
        return CommandOutcome::Poll([&context]() -> std::optional<CommandResult>
        {
            if (context.state.IsSceneSaveRunning()) return std::nullopt;
            if (context.state.HasUnsavedChanges()) return CommandResult::Failure("Not everything could be saved.");
            return SceneResult(context, "Saved all open documents.");
        });
    });

    command = {};
    command.name = "scene.current";
    command.help = "The open scene's file, and whether it has unsaved changes.";
    RegisterEditorCommand(command, [](EditorCommandContext& context, const CommandArguments&) -> CommandOutcome
    {
        const std::string path = context.state.GetCurrentScenePath();
        return SceneResult(context, (path.empty() ? "(no file)" : path) +
            (context.state.HasMainSceneUnsavedChanges() ? "  [unsaved changes]" : ""));
    });

    command = {};
    command.name = "scene.list";
    command.help = "The scenes in the project's scene folder.";
    command.arguments = { { "filter", ArgumentType::String, "only paths containing this text", false, true } };
    RegisterEditorCommand(command, [](EditorCommandContext& context, const CommandArguments& arguments) -> CommandOutcome
    {
        JsonValue scenes = JsonValue::MakeArray();
        std::string text;
        const std::string filter = arguments.String("filter");
        for (const auto& scene : FindScenes(context))
            if (filter.empty() || scene.find(filter) != std::string::npos)
            {
                scenes.Push(JsonValue(scene));
                text += scene + "\n";
            }
        JsonValue data = JsonValue::MakeObject();
        data.Set("scenes", std::move(scenes));
        return CommandResult::Success(text.empty() ? "No scenes found." : text, std::move(data));
    });
}
}
