#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Core/Prefab/PrefabAsset.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/SceneSerializer.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Core/View/Views/AssetsExplorerView.h"
#include "Editor/Core/View/Views/HierarchyView.h"
#include "Editor/Core/View/Views/PropertiesView.h"
#include "Editor/GameBuildManager.h"
#include "Editor/State/EditorState.h"

#include <algorithm>

namespace Engine::Editor
{
using namespace Engine::Commands;
using Engine::Core::Object;
using Engine::Serialization::SceneSerializer;
namespace fs = std::filesystem;

namespace
{
constexpr uint64_t OpenLimit = 600;     // frames

bool IsPlaying(const EditorCommandContext& context)
{
    const PlayState play = context.build.GetPlayState();
    return play != PlayState::Stopped && play != PlayState::BuildFailed;
}

bool SameFile(const std::string& left, const std::string& right)
{
    std::error_code error;
    return !left.empty() && !right.empty() && fs::equivalent(left, right, error) && !error;
}

// An existing asset with one of the endings; the assets folder is searched too.
std::string FindAssetFile(const EditorCommandContext& context, const CommandArguments& arguments,
    const std::vector<std::string>& endings, std::string& error)
{
    const std::string path = ResolveAsset(context, arguments.String("path"), arguments.callerDirectory, error);
    if (path.empty()) return {};
    if (std::find(endings.begin(), endings.end(), Lower(fs::path(path).extension().string())) == endings.end())
    {
        error = path + " is not a " + Joined(endings) + " file.";
        return {};
    }
    return path;
}

// The instance an object belongs to, by the command's object argument.
Object* FindInstance(const EditorCommandContext& context, const CommandArguments& arguments, std::string& error)
{
    Engine::Scene::Scene* scene = CommandScene(context, error);
    Object* object = scene ? FindObject(*scene, arguments.String("object"), error) : nullptr;
    if (!object) return nullptr;
    Object* root = object->GetPrefabInstanceRoot();
    if (!root || !root->Prefab) { error = ObjectPath(*object) + " is not part of a prefab instance."; return nullptr; }
    return root;
}

CommandOutcome Open(EditorCommandContext& context, const CommandArguments& arguments)
{
    if (IsPlaying(context)) return CommandResult::Failure("Stop Play mode first.");
    std::string error;
    const std::string path = FindAssetFile(context, arguments, { ".prefab" }, error);
    if (path.empty()) return CommandResult::Failure(error);
    context.state.QueueSceneAssetDocumentOpen(path);
    const uint64_t start = context.frame;
    return CommandOutcome::Poll([&context, path, start]() -> std::optional<CommandResult>
    {
        if (!SameFile(context.state.GetActiveDocumentPath(), path))
        {
            if (context.frame - start < OpenLimit) return std::nullopt;
            return CommandResult::Failure("The prefab did not open. 'engine problems' may say why.");
        }
        JsonValue data = JsonValue::MakeObject();
        data.Set("prefab", JsonValue(path));
        std::string text = "Editing " + path + ".";
        if (const auto* scene = context.state.GetActiveDocumentScene())
            for (const auto& object : scene->GetObjects())
                if (object && !object->Parent)
                {
                    data.Set("root", JsonValue(object->name));
                    text += " Its root is " + object->name + ".";
                    break;
                }
        return CommandResult::Success(text + " Object commands act on it until 'engine prefab close'.", std::move(data));
    });
}

// Saves the focused prefab; the reason it could not in error.
bool SaveStage(EditorCommandContext& context, std::string& error)
{
    context.state.SaveScene();
    if (!context.state.HasActiveDocumentUnsavedChanges()) return true;
    error = "The prefab could not be saved. 'engine problems' may say why.";
    return false;
}

CommandOutcome Save(EditorCommandContext& context, const CommandArguments&)
{
    if (!context.state.IsEditingPrefab()) return CommandResult::Failure("No prefab is being edited.");
    const std::string path = context.state.GetActiveDocumentPath();
    std::string error;
    if (!SaveStage(context, error)) return CommandResult::Failure(error);
    return CommandResult::Success("Saved " + path + ". Its instances in open scenes are updated.");
}

CommandOutcome Close(EditorCommandContext& context, const CommandArguments& arguments)
{
    if (!context.state.IsEditingPrefab()) return CommandResult::Success("No prefab is being edited.");
    const std::string path = context.state.GetActiveDocumentPath();
    std::string error;
    if (arguments.Flag("save") && !SaveStage(context, error)) return CommandResult::Failure(error);
    if (context.state.HasActiveDocumentUnsavedChanges())
        return CommandResult::Failure(path + " has unsaved changes. Add --save, or undo them with 'engine edit undo'.");
    context.state.ClosePrefabStage();
    if (context.state.IsEditingPrefab() && SameFile(context.state.GetActiveDocumentPath(), path))
        return CommandResult::Failure("The prefab could not be closed. 'engine problems' may say why.");
    return CommandResult::Success("Closed " + path + ".");
}

CommandOutcome Place(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::string error;
    Engine::Scene::Scene* scene = CommandScene(context, error);
    if (!scene) return CommandResult::Failure(error);
    const std::string path = FindAssetFile(context, arguments, { ".prefab", ".obj", ".spriteanim", ".spritesheet",
        ".png", ".jpg", ".jpeg", ".bmp", ".tga", ".dds", ".ktx2" }, error);
    if (path.empty()) return CommandResult::Failure(error);
    glm::dvec3 position(0.), rotation(0.), scale(1.);
    for (const auto& [name, value] : { std::pair{ "position", &position }, std::pair{ "rotation", &rotation }, std::pair{ "scale", &scale } })
        if (arguments.Has(name) && !ParseVector(arguments.String(name), *value))
            return CommandResult::Failure("--" + std::string(name) + " needs three numbers: 0,1,0.", UsageError);
    Object* parent = nullptr;
    if (arguments.Has("parent"))
    {
        parent = FindObject(*scene, arguments.String("parent"), error);
        if (!parent) return CommandResult::Failure(error);
    }
    Object* object = context.state.InstantiateAsset(path, true, false);
    if (!object) return CommandResult::Failure("Could not place " + path + ". 'engine problems' may say why.");
    HierarchyView* hierarchy = context.state.GetHierarchy();
    if (parent && hierarchy && !hierarchy->MoveObjects({ object }, parent, HierarchyView::Placement::AsChild, error))
        return CommandResult::Failure("Placed " + ObjectPath(*object) + ", but not under " + ObjectPath(*parent) + ": " + error);
    if (arguments.Has("name") && hierarchy) hierarchy->RenameObject(*object, arguments.String("name"));
    uint8_t channels = 0;
    using Engine::Components::Transform;
    if (arguments.Has("position") || parent) { object->transform.position = position; channels |= Transform::EditorPosition; }
    if (arguments.Has("rotation")) { object->transform.rotation = glm::radians(rotation); channels |= Transform::EditorRotation; }
    if (arguments.Has("scale")) { object->transform.scale = scale; channels |= Transform::EditorScale; }
    if (channels)
    {
        object->transform.MarkDirty();
        if (auto* properties = context.state.GetProperties()) properties->NotifyTransformEdited(*object, channels);
    }
    context.state.SelectObject(object);
    return FinishEdit(context, "Placed " + ObjectPath(*object) + " from " + path, ObjectPaths({ object }));
}

CommandOutcome Create(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::string error;
    Engine::Scene::Scene* scene = CommandScene(context, error);
    Object* object = scene ? FindObject(*scene, arguments.String("object"), error) : nullptr;
    if (!object) return CommandResult::Failure(error);
    AssetsExplorerView* assets = context.state.GetAssets();
    if (!assets) return CommandResult::Failure("The Assets panel is not available.");
    if (const Object* root = object->GetPrefabInstanceRoot(); root && root->Prefab)
        return CommandResult::Failure(ObjectPath(*object) + " already is part of " + root->Prefab->GetPath() +
            ". 'engine prefab unpack' separates it first.");
    const std::string folder = arguments.Has("folder")
        ? ResolveAsset(context, arguments.String("folder"), arguments.callerDirectory, error) : assets->GetCurrentDirectory();
    if (!error.empty()) return CommandResult::Failure(error);
    if (!fs::is_directory(folder)) return CommandResult::Failure(folder + " is not a folder.", UsageError);
    const std::string prefab = assets->CreatePrefab(*object, folder);
    if (prefab.empty()) return CommandResult::Failure(assets->GetError());
    JsonValue data = ObjectPaths({ object });
    data.Set("prefab", JsonValue(prefab));
    return FinishEdit(context, "Created " + prefab + "; " + ObjectPath(*object) + " is now an instance of it.", std::move(data));
}

CommandOutcome Status(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::string error;
    const Object* root = FindInstance(context, arguments, error);
    if (!root) return CommandResult::Failure(error);
    const bool changed = SceneSerializer::HasPrefabOverrides(*root, false), moved = SceneSerializer::HasPrefabOverrides(*root, true);
    JsonValue data = JsonValue::MakeObject();
    data.Set("root", JsonValue(ObjectPath(*root)));
    data.Set("prefab", JsonValue(root->Prefab->GetPath()));
    data.Set("overrides", JsonValue(changed));
    data.Set("rootMoved", JsonValue(moved && !changed));
    return CommandResult::Success(ObjectPath(*root) + " is an instance of " + root->Prefab->GetPath() +
        (changed ? ". It has overrides." : moved ? ". Only its own place differs from the prefab." : ". It has no overrides."), std::move(data));
}

EditorCommandHandler Handler(HierarchyView::PrefabAction action, const char* done, const char* nothing)
{
    return [action, done, nothing](EditorCommandContext& context, const CommandArguments& arguments) -> CommandOutcome
    {
        using Action = HierarchyView::PrefabAction;
        std::string error;
        Object* root = FindInstance(context, arguments, error);
        if (!root) return CommandResult::Failure(error);
        HierarchyView* hierarchy = context.state.GetHierarchy();
        if (!hierarchy) return CommandResult::Failure("The Hierarchy panel is not available.");
        const std::string name = ObjectPath(*root), prefab = root->Prefab->GetPath();
        const Action chosen = action == Action::Apply && arguments.Flag("placement") ? Action::ApplyAll : action;
        if (chosen != Action::Unpack && !SceneSerializer::HasPrefabOverrides(*root, chosen != Action::Apply))
            return CommandResult::Success(name + ": " + nothing);
        if (!hierarchy->RunPrefabAction(*root, chosen))
            return CommandResult::Failure(name + ": nothing was changed. 'engine problems' may say why.");
        return FinishEdit(context, name + ": " + done + " " + prefab + ".");
    };
}
}

void RegisterPrefabCommands()
{
    using Action = HierarchyView::PrefabAction;
    const CommandArgument prefab{ "path", ArgumentType::Path, "the .prefab file", true, true };

    Command command;
    command.name = "prefab.open";
    command.help = "Opens a prefab for editing; object and component commands then act on it.";
    command.arguments = { prefab };
    command.examples = { "prefab open Assets/Prefabs/Lamp.prefab" };
    command.changesData = command.needsWindow = true;
    RegisterEditorCommand(command, Open);

    command = {};
    command.name = "prefab.save";
    command.help = "Saves the prefab being edited and updates its instances in open scenes.";
    command.changesData = command.needsWindow = true;
    RegisterEditorCommand(command, Save);

    command = {};
    command.name = "prefab.close";
    command.help = "Closes the prefab being edited.";
    command.arguments = { { "save", ArgumentType::Boolean, "save it first" } };
    command.changesData = command.needsWindow = true;
    RegisterEditorCommand(command, Close);

    command = {};
    command.name = "prefab.place";
    command.help = "Adds a prefab, .obj, .spriteanim, or an image or .spritesheet (as a Sprite) to the scene, as dropping it there does.";
    command.arguments = { { "path", ArgumentType::Path, "the asset", true, true },
        { "parent", ArgumentType::String, "the object to put it under" },
        { "name", ArgumentType::String, "its name in the scene" },
        { "position", ArgumentType::String, "0,1,0; from the parent when there is one" },
        { "rotation", ArgumentType::String, "degrees: 0,90,0" },
        { "scale", ArgumentType::String, "1,1,1" } };
    command.examples = { "prefab place Assets/Prefabs/Lamp.prefab --position 0,1,0" };
    command.changesData = true;
    RegisterEditorCommand(command, Place);

    command = {};
    command.name = "prefab.create";
    command.help = "Saves an object as a new prefab and makes it an instance of it.";
    command.arguments = { ObjectArgument(), { "folder", ArgumentType::Path, "where (default: the Assets panel's folder)" } };
    command.examples = { "prefab create Lamp --folder Assets/Prefabs" };
    command.changesData = true;
    RegisterEditorCommand(command, Create);

    command = {};
    command.name = "prefab.status";
    command.help = "Which prefab an object comes from and whether it differs from it.";
    command.arguments = { ObjectArgument() };
    RegisterEditorCommand(command, Status);

    command = {};
    command.name = "prefab.apply";
    command.help = "Writes an instance's overrides into its prefab file.";
    command.arguments = { ObjectArgument(), { "placement", ArgumentType::Boolean, "also the instance's own position, rotation and scale" } };
    command.changesData = command.needsConfirmation = true;
    RegisterEditorCommand(command, Handler(Action::Apply, "applied its overrides to", "It has no overrides to apply."));

    command = {};
    command.name = "prefab.revert";
    command.help = "Drops an instance's overrides.";
    command.arguments = { ObjectArgument() };
    command.changesData = true;
    RegisterEditorCommand(command, Handler(Action::Revert, "reverted to", "It has no overrides to revert."));

    command = {};
    command.name = "prefab.unpack";
    command.help = "Makes an instance ordinary objects, without a link to its prefab.";
    command.arguments = { ObjectArgument() };
    command.changesData = true;
    RegisterEditorCommand(command, Handler(Action::Unpack, "no longer linked to", ""));
}
}
