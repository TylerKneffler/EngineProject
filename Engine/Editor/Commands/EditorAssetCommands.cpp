#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Core/AssetRecord.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/SceneSerializer.h"
#include "Core/Threading/JobScheduler.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Core/AssetReferences.h"
#include "Editor/Core/View/Views/AssetsExplorerView.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/Export/AssetPaths.h"
#include "Editor/State/EditorState.h"

#include <algorithm>

#ifndef ENGINE_ASSETS_PATH
#define ENGINE_ASSETS_PATH "Engine/Core/Assets/"
#endif

namespace Engine::Editor
{
using namespace Engine::Commands;
using Engine::Core::AssetRecord;
namespace fs = std::filesystem;

namespace
{
// The Assets panel, whose operations the commands run, and the asset a command
// names with `argument`; or the error to answer with.
struct Target
{
    AssetsExplorerView* panel = nullptr;
    std::string path, error;

    Target(const EditorCommandContext& context, const CommandArguments& arguments, const char* argument = nullptr)
    {
        panel = context.state.GetAssets();
        if (!panel || panel->GetAssetsPath().empty()) { error = "This editor has no assets folder."; return; }
        if (argument && arguments.Has(argument))
            path = ResolveAsset(context, arguments.String(argument), arguments.callerDirectory, error);
    }
    bool Ok() const { return error.empty(); }
    bool IsFolder() const { std::error_code ignored; return fs::is_directory(path, ignored); }
    bool IsRoot() const { std::error_code ignored; return fs::equivalent(path, panel->GetAssetsPath(), ignored); }
};

// As scenes and other assets write it: "Assets/Materials/Brick.material".
std::string ShownPath(const AssetsExplorerView& panel, const fs::path& path)
{
    const fs::path relative = path.lexically_normal().lexically_relative(fs::path(panel.GetAssetsPath()).lexically_normal());
    if (relative.empty() || *relative.begin() == "..") return path.generic_string();
    return relative == "." ? "Assets" : (fs::path("Assets") / relative).generic_string();
}

CommandResult Done(const EditorCommandContext& context, const std::string& text, const std::string& path)
{
    if (auto* console = context.state.GetConsole()) console->AddLog(ConsoleView::Level::Info, "[Assets] " + text);
    JsonValue data = JsonValue::MakeObject();
    data.Set("path", JsonValue(path));
    return CommandResult::Success(text, std::move(data));
}

// What people do not look for: .meta records and folders such as .temp.
bool IsHidden(const fs::path& path)
{
    const std::string name = path.filename().string();
    return name.empty() || name.front() == '.' || path.extension() == ".meta";
}

bool HasType(const fs::path& path, const std::string& type)
{
    if (type.empty()) return true;
    const std::string extension = Lower(path.extension().string());
    return extension == type || extension == "." + type;
}

CommandOutcome List(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context, arguments, "folder");
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const fs::path folder = target.path.empty() ? fs::path(target.panel->GetAssetsPath()) : fs::path(target.path);
    std::error_code error;
    if (!fs::is_directory(folder, error)) return CommandResult::Failure(ShownPath(*target.panel, folder) + " is not a folder.");
    std::vector<fs::directory_entry> entries;
    for (fs::directory_iterator entry(folder, error), end; !error && entry != end; entry.increment(error))
        if (!IsHidden(entry->path())) entries.push_back(*entry);
    std::sort(entries.begin(), entries.end(), [](const auto& left, const auto& right)
    {
        std::error_code ignored;
        const bool first = left.is_directory(ignored), second = right.is_directory(ignored);
        return first != second ? first : Lower(left.path().filename().string()) < Lower(right.path().filename().string());
    });
    JsonValue folders = JsonValue::MakeArray(), files = JsonValue::MakeArray();
    std::string text = ShownPath(*target.panel, folder) + "\n";
    for (const auto& entry : entries)
    {
        const bool directory = entry.is_directory(error);
        text += "  " + entry.path().filename().string() + (directory ? "/" : "") + "\n";
        (directory ? folders : files).Push(JsonValue(ShownPath(*target.panel, entry.path())));
    }
    JsonValue data = JsonValue::MakeObject();
    data.Set("folders", std::move(folders));
    data.Set("files", std::move(files));
    return CommandResult::Success(entries.empty() ? text + "  (empty)" : text, std::move(data));
}

CommandOutcome Search(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context, arguments, "folder");
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const std::string name = Lower(arguments.String("name")), type = Lower(arguments.String("type"));
    if (name.empty() && type.empty()) return CommandResult::Failure("Give part of a name, or --type.", UsageError);
    const size_t limit = static_cast<size_t>(std::max(1, arguments.Integer("limit", 100)));
    const fs::path root = target.path.empty() ? fs::path(target.panel->GetAssetsPath()) : fs::path(target.path);
    std::vector<std::string> found;
    std::error_code error;
    for (fs::recursive_directory_iterator entry(root, fs::directory_options::skip_permission_denied, error), end;
        !error && entry != end; entry.increment(error))
    {
        std::error_code ignored;
        const bool directory = entry->is_directory(ignored);
        if (IsHidden(entry->path())) { if (directory) entry.disable_recursion_pending(); continue; }
        if (Lower(entry->path().filename().string()).find(name) == std::string::npos) continue;
        if (type.empty() || (!directory && HasType(entry->path(), type))) found.push_back(ShownPath(*target.panel, entry->path()));
    }
    std::sort(found.begin(), found.end());
    const size_t total = found.size();
    if (total > limit) found.resize(limit);
    std::string text;
    JsonValue assets = JsonValue::MakeArray();
    for (const auto& path : found) { text += path + "\n"; assets.Push(JsonValue(path)); }
    if (total > limit) text += std::to_string(total - limit) + " more; raise --limit.";
    JsonValue data = JsonValue::MakeObject();
    data.Set("assets", std::move(assets));
    data.Set("total", JsonValue(static_cast<int>(total)));
    return CommandResult::Success(text.empty() ? "No asset matches." : text, std::move(data));
}

JsonValue SettingValue(const Engine::Model::AssetImportSetting& setting)
{
    return std::visit([](const auto& value) { return JsonValue(value); }, setting);
}

CommandOutcome Info(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context, arguments, "asset");
    if (!target.Ok()) return CommandResult::Failure(target.error);
    std::error_code error;
    JsonValue data = JsonValue::MakeObject();
    data.Set("path", JsonValue(ShownPath(*target.panel, target.path)));
    data.Set("file", JsonValue(fs::absolute(target.path, error).lexically_normal().string()));
    if (!target.IsFolder()) data.Set("bytes", JsonValue(static_cast<double>(fs::file_size(target.path, error))));
    try
    {
        if (const auto record = AssetRecord::Load(target.path))
        {
            data.Set("id", JsonValue(record->id));
            data.Set("source", JsonValue(record->sourcePath));
            for (const auto& [name, setting] : record->importSettings) data.Set("import." + name, SettingValue(setting));
        }
    }
    catch (const std::exception& exception) { return CommandResult::Failure(exception.what()); }
    std::string text;
    for (size_t index = 0; index < data.ObjectSize(); ++index)
        text += data.ObjectKey(index) + " = " + ValueText(data.ObjectValue(index)) + "\n";
    return CommandResult::Success(text, std::move(data));
}

CommandOutcome SetImportSetting(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context, arguments, "asset");
    if (!target.Ok()) return CommandResult::Failure(target.error);
    std::string name = arguments.String("setting");
    if (name.compare(0, 7, "import.") == 0) name.erase(0, 7);
    try
    {
        auto record = AssetRecord::Load(target.path);
        if (!record) return CommandResult::Failure(ShownPath(*target.panel, target.path) + " has no .meta record.");
        const auto setting = record->importSettings.find(name);
        if (setting == record->importSettings.end())
        {
            std::vector<std::string> names;
            for (const auto& [known, value] : record->importSettings) names.push_back(known);
            return CommandResult::Failure("It has no import setting '" + name + "'." +
                (names.empty() ? std::string(" It has none.") : " It has " + Joined(names) + "."), UsageError);
        }
        const JsonValue before = SettingValue(setting->second);
        JsonValue value;
        std::string error;
        if (!ConvertToTypeOf(before, arguments.String("value"), value, error)) return CommandResult::Failure(error, UsageError);
        if (value.IsBool()) setting->second = value.AsBool();
        else if (value.IsNumber()) setting->second = value.AsDouble();
        else setting->second = value.AsString();
        if (!record->Save(target.path)) return CommandResult::Failure("Could not write " + target.path + ".meta.");
        return Done(context, ShownPath(*target.panel, target.path) + ": " + name + " = " + ValueText(value) + "  (was " +
            ValueText(before) + "). It applies at the next import.", ShownPath(*target.panel, target.path));
    }
    catch (const std::exception& exception) { return CommandResult::Failure(exception.what()); }
}

CommandOutcome FindUses(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context, arguments, "asset");
    if (!target.Ok()) return CommandResult::Failure(target.error);
    std::error_code error;
    const std::string path = fs::weakly_canonical(target.path, error).generic_string();
    const fs::path assets = fs::weakly_canonical(target.panel->GetAssetsPath(), error);
    // The open scene as it is now; its file may be older.
    bool inScene = false;
    if (auto* scene = context.state.GetActiveDocumentScene())
    {
        const std::string text = Engine::Serialization::JsonWriteCompact(
            Engine::Serialization::SceneSerializer::CaptureSceneDocument(*scene));
        for (const auto& spelling : AssetReferences::Spellings(path, assets))
        {
            // Backslashes are doubled in the written text.
            std::string written;
            for (const char character : spelling) written += character == '\\' ? std::string("\\\\") : std::string(1, character);
            inScene = inScene || AssetReferences::FindPath(text, written) != std::string::npos;
        }
    }
    auto search = std::make_shared<std::future<std::vector<std::string>>>(
        Engine::Threading::JobScheduler::Get().Submit([path, assets] { return AssetReferences::Find(path, assets); }));
    AssetsExplorerView* panel = target.panel;
    const std::string shown = ShownPath(*panel, target.path);
    return CommandOutcome::Poll([search, panel, shown, inScene, assets]() -> std::optional<CommandResult>
    {
        if (search->wait_for(std::chrono::seconds(0)) != std::future_status::ready) return std::nullopt;
        std::string text;
        JsonValue files = JsonValue::MakeArray();
        for (const auto& file : search->get())
        {
            const std::string name = (fs::path("Assets") / fs::path(file).lexically_relative(assets)).generic_string();
            text += "\n  " + name;
            files.Push(JsonValue(name));
        }
        JsonValue data = JsonValue::MakeObject();
        data.Set("files", std::move(files));
        data.Set("openScene", JsonValue(inScene));
        if (inScene) text += "\n  the open scene";
        return CommandResult::Success(text.empty() ? "No scene or asset names " + shown + ". Scripts and shaders are not searched."
            : shown + " is named by:" + text, std::move(data));
    });
}

// The folder something new goes into: the argument, else the folder the panel shows.
std::string NewFolderFor(const Target& target)
{
    return target.path.empty() ? target.panel->GetCurrentDirectory() : target.path;
}

CommandOutcome CreateKind(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context, arguments, "folder");
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const std::string folder = NewFolderFor(target), name = arguments.String("name"), kind = arguments.String("kind");
    std::error_code ignored;
    if (!fs::is_directory(folder, ignored)) return CommandResult::Failure(ShownPath(*target.panel, folder) + " is not a folder.");
    const fs::path wanted = fs::path(folder) / name;
    if (name.find_first_of("<>:\"/\\|?*") != std::string::npos)
        return CommandResult::Failure("The name must not contain a path; use --folder.", UsageError);
    const std::string taken = kind == "script" ? wanted.string() + ".cpp" : kind == "brush" ? wanted.string() + ".brush" : wanted.string();
    if (fs::exists(taken, ignored)) return CommandResult::Failure(ShownPath(*target.panel, taken) + " already exists.");
    const std::string created = kind == "folder" ? target.panel->CreateFolder(folder, name)
        : kind == "brush" ? target.panel->CreateBrush(folder, name) : target.panel->CreateScript(folder, name);
    if (created.empty()) return CommandResult::Failure(target.panel->GetError());
    const std::string shown = ShownPath(*target.panel, created);
    if (kind == "script")
        return Done(context, "Created " + shown + ".h and .cpp. 'engine build scripts' compiles them.", shown + ".cpp");
    return Done(context, "Created " + shown, shown);
}

CommandOutcome CreateAnimation(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target track(context, arguments, "track"), character(context, arguments, "character");
    if (!track.Ok()) return CommandResult::Failure(track.error);
    if (!character.Ok()) return CommandResult::Failure(character.error);
    fs::path output = arguments.Has("output") ? fs::path(context.ResolvePath(arguments.String("output"), arguments.callerDirectory))
        : fs::path(track.path).replace_extension(".anim");
    if (output.extension().empty()) output += ".anim";
    std::error_code ignored;
    if (fs::exists(output, ignored) && !arguments.Flag("yes"))
        return CommandResult::Failure(output.generic_string() + " already exists. Add --yes to replace it.", UsageError);
    std::string error;
    if (!track.panel->CreateTrackAnimation(track.path, character.path, output.string(), error)) return CommandResult::Failure(error);
    const std::string shown = ShownPath(*track.panel, output);
    return Done(context, "Created " + shown, shown);
}

// Where a move or copy goes: into an existing folder, or to a new name in one.
struct Destination { std::string folder, name, error; };
Destination ReadDestination(const EditorCommandContext& context, const Target& target, const CommandArguments& arguments)
{
    Destination result;
    const std::string typed = arguments.String("to");
    std::error_code ignored;
    std::string error;
    const std::string existing = ResolveAsset(context, typed, arguments.callerDirectory, error);
    if (!existing.empty() && fs::is_directory(existing, ignored)) { result.folder = existing; return result; }
    if (!existing.empty()) { result.error = ShownPath(*target.panel, existing) + " already exists."; return result; }
    const fs::path path = fs::u8path(typed);
    result.name = path.filename().string();
    // Only a name: beside the asset.
    result.folder = path.has_parent_path()
        ? ResolveAsset(context, path.parent_path().string(), arguments.callerDirectory, result.error)
        : fs::path(target.path).parent_path().string();
    if (result.error.empty() && !fs::is_directory(result.folder, ignored))
        result.error = ShownPath(*target.panel, result.folder) + " is not a folder.";
    return result;
}

CommandOutcome Move(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context, arguments, "asset");
    if (!target.Ok()) return CommandResult::Failure(target.error);
    if (target.IsRoot()) return CommandResult::Failure("The assets folder itself cannot be moved.");
    const Destination destination = ReadDestination(context, target, arguments);
    if (!destination.error.empty()) return CommandResult::Failure(destination.error);
    std::error_code ignored;
    std::string path = target.path;
    const fs::path name = destination.name.empty() ? fs::path(path).filename() : fs::path(destination.name);
    if (fs::exists(fs::path(destination.folder) / name, ignored))
        return CommandResult::Failure(ShownPath(*target.panel, fs::path(destination.folder) / name) + " already exists.");
    if (!fs::equivalent(fs::path(path).parent_path(), destination.folder, ignored) &&
        !target.panel->MoveAssetPath(path, destination.folder, &path))
        return CommandResult::Failure(target.panel->GetError().empty() ? "Could not move " + target.path : target.panel->GetError());
    if (!destination.name.empty())
    {
        path = target.panel->RenameAsset(path, destination.name);
        if (path.empty()) return CommandResult::Failure(target.panel->GetError());
    }
    const std::string shown = ShownPath(*target.panel, fs::path(destination.folder) / fs::path(path).filename());
    return Done(context, "Moved " + ShownPath(*target.panel, target.path) + " to " + shown +
        ". Scenes and assets that name it are updated.", shown);
}

CommandOutcome Rename(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context, arguments, "asset");
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const std::string name = arguments.String("name");
    if (name.find_first_of("<>:\"/\\|?*") != std::string::npos)
        return CommandResult::Failure("Give a file name; 'engine asset move' changes the folder.", UsageError);
    fs::path wanted(name);
    // The ending stays unless another one is given.
    if (!target.IsFolder() && wanted.extension().empty()) wanted += fs::path(target.path).extension();
    std::error_code ignored;
    const fs::path destination = fs::path(target.path).parent_path() / wanted;
    if (fs::exists(destination, ignored) && !fs::equivalent(destination, target.path, ignored))
        return CommandResult::Failure(ShownPath(*target.panel, destination) + " already exists.");
    if (target.panel->RenameAsset(target.path, wanted.string()).empty()) return CommandResult::Failure(target.panel->GetError());
    const std::string shown = ShownPath(*target.panel, destination);
    return Done(context, "Renamed " + ShownPath(*target.panel, target.path) + " to " + shown +
        ". Scenes and assets that name it are updated.", shown);
}

CommandOutcome Copy(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    Target source = target;
    // Files from outside the project can be copied in.
    source.path = context.ResolvePath(arguments.String("asset"), arguments.callerDirectory);
    std::error_code ignored;
    if (!fs::exists(source.path, ignored))
    {
        std::string error;
        source.path = ResolveAsset(context, arguments.String("asset"), arguments.callerDirectory, error);
        if (source.path.empty()) return CommandResult::Failure(error);
    }
    const Destination destination = ReadDestination(context, source, arguments);
    if (!destination.error.empty()) return CommandResult::Failure(destination.error);
    AssetsExplorerView* panel = target.panel;
    if (panel->IsCopying()) return CommandResult::Failure("Another copy is running. Try again when it is done.");
    if (!panel->CopyExternalPath(source.path, destination.folder)) return CommandResult::Failure(panel->GetError());
    const std::string from = ShownPath(*panel, source.path), name = destination.name;
    return CommandOutcome::Poll([&context, panel, from, name]() -> std::optional<CommandResult>
    {
        if (panel->IsCopying()) { panel->PollDirectoryCache(); return std::nullopt; }
        std::string copied = panel->GetCopiedPath();
        if (copied.empty()) return CommandResult::Failure(panel->GetError().empty() ? "The copy was cancelled." : panel->GetError());
        if (!name.empty())
        {
            copied = panel->RenameAsset(copied, name);
            if (copied.empty()) return CommandResult::Failure(panel->GetError());
        }
        std::error_code error;
        const fs::path root = fs::weakly_canonical(panel->GetAssetsPath(), error);
        const std::string shown = (fs::path("Assets") / fs::path(copied).lexically_relative(root)).generic_string();
        return Done(context, "Copied " + from + " to " + shown, shown);
    });
}

CommandOutcome Delete(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context, arguments, "asset");
    if (!target.Ok()) return CommandResult::Failure(target.error);
    if (target.IsRoot()) return CommandResult::Failure("The assets folder itself cannot be deleted.");
    const std::string shown = ShownPath(*target.panel, target.path);
    if (!target.panel->DeleteAssetPath(target.path))
        return CommandResult::Failure(target.panel->GetError().empty() ? shown + " is outside the assets folder." : target.panel->GetError());
    return Done(context, "Deleted " + shown, shown);
}

CommandOutcome CheckPaths(EditorCommandContext& context, const CommandArguments& arguments)
{
    const fs::path engineAssets = fs::absolute(ENGINE_ASSETS_PATH).lexically_normal();
    const fs::path projectAssets = context.projectFile.empty() ? fs::path() : fs::path(context.projectFile).parent_path() / "Assets";
    std::vector<fs::path> folders;
    if (!projectAssets.empty()) folders.push_back(projectAssets);
    if (projectAssets.empty() || arguments.Flag("engine")) folders.push_back(engineAssets);
    const auto problems = FindAssetCaseProblems(folders, projectAssets, engineAssets);
    JsonValue list = JsonValue::MakeArray();
    std::string text;
    for (const auto& problem : problems)
    {
        JsonValue item = JsonValue::MakeObject();
        item.Set("file", JsonValue(problem.file.generic_string()));
        item.Set("line", JsonValue(static_cast<double>(problem.line)));
        item.Set("written", JsonValue(problem.written));
        item.Set("actual", JsonValue(problem.actual));
        list.Push(std::move(item));
        if (list.ArraySize() <= 50) text += problem.file.generic_string() + ":" + std::to_string(problem.line) + "  " + problem.written + "  ->  " + problem.actual + "\n";
    }
    JsonValue data = JsonValue::MakeObject();
    data.Set("problems", std::move(list));
    if (problems.empty()) return CommandResult::Success("Every asset is written as its file is.", std::move(data));
    if (!arguments.Flag("fix"))
    {
        CommandResult result = CommandResult::Failure(text + std::to_string(problems.size()) +
            " paths differ from their files in upper or lower case. Linux, Android and the web do not find those. '--fix' writes the files' spelling.");
        result.data = std::move(data);
        return result;
    }
    std::string error;
    const size_t fixed = FixAssetCaseProblems(problems, error);
    if (!error.empty()) return CommandResult::Failure(error);
    return Done(context, text + "Corrected " + std::to_string(fixed) + " paths. Open the scene again if it was one of these files.", {});
}

CommandOutcome Split(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context, arguments, "asset");
    if (!target.Ok()) return CommandResult::Failure(target.error);
    AssetsExplorerView* panel = target.panel;
    if (panel->IsExtracting()) return CommandResult::Failure("Another asset is being split. Try again when it is done.");
    panel->ExtractModelAssets(target.path);
    if (!panel->IsExtracting()) return CommandResult::Failure(panel->GetError());
    const std::string from = ShownPath(*panel, target.path);
    return CommandOutcome::Poll([&context, panel, from]() -> std::optional<CommandResult>
    {
        if (panel->IsExtracting()) { panel->PollDirectoryCache(); return std::nullopt; }
        if (panel->GetExtractedPath().empty())
            return CommandResult::Failure(panel->GetError().empty() ? "The split was cancelled." : panel->GetError());
        const std::string shown = ShownPath(*panel, panel->GetExtractedPath());
        return Done(context, "Split " + from + " into " + shown, shown);
    });
}

EditorCommandHandler RigMeshes(bool pack)
{
    return [pack](EditorCommandContext& context, const CommandArguments& arguments) -> CommandOutcome
    {
        const Target target(context, arguments, "asset");
        if (!target.Ok()) return CommandResult::Failure(target.error);
        const std::string shown = ShownPath(*target.panel, target.path);
        if (!HasType(target.path, ".rig")) return CommandResult::Failure(shown + " is not a .rig file.", UsageError);
        if (!target.panel->PackRigMeshes(target.path, pack)) return CommandResult::Failure(target.panel->GetError());
        return Done(context, (pack ? "Packed the meshes of " : "Unpacked the meshes of ") + shown, shown);
    };
}
}

void RegisterAssetCommands()
{
    const CommandArgument asset{ "asset", ArgumentType::Path, "a file or folder: Assets/Materials/Brick.material", true, true };
    const CommandArgument folder{ "folder", ArgumentType::Path, "the folder (default: the one the Assets panel shows)" };

    Command command;
    command.name = "asset.list";
    command.help = "Lists a folder of the project's assets.";
    command.arguments = { { "folder", ArgumentType::Path, "which one (default: all of Assets)", false, true } };
    RegisterEditorCommand(command, List);

    command = {};
    command.name = "asset.find";
    command.help = "Finds assets by a part of their name or by type.";
    command.arguments = { { "name", ArgumentType::String, "part of the file name", false, true },
        { "type", ArgumentType::String, "the file's ending: material, prefab, png" },
        { "folder", ArgumentType::Path, "only in this folder" },
        { "limit", ArgumentType::Integer, "how many (default 100)" } };
    command.examples = { "asset find brick", "asset find --type prefab" };
    RegisterEditorCommand(command, Search);

    command = {};
    command.name = "asset.info";
    command.help = "An asset's file, id, source and import settings (its .meta record).";
    command.arguments = { asset };
    RegisterEditorCommand(command, Info);

    command = {};
    command.name = "asset.import-setting";
    command.help = "Changes an import setting in the .meta record; the next import uses it.";
    command.arguments = { asset, { "setting", ArgumentType::String, "its name, as 'asset info' shows it", true, true },
        { "value", ArgumentType::String, "the new value", true, true } };
    command.changesData = true;
    RegisterEditorCommand(command, SetImportSetting);

    command = {};
    command.name = "asset.references";
    command.help = "Finds the scenes, prefabs, materials and animations that name an asset.";
    command.arguments = { asset };
    RegisterEditorCommand(command, FindUses);

    command = {};
    command.name = "asset.create";
    command.help = "Creates a folder, a script component (.h and .cpp) or a brush.";
    command.arguments = { { "kind", ArgumentType::String, "what", true, true, false, { "folder", "script", "brush" } },
        { "name", ArgumentType::String, "its name, without an ending", true, true }, folder };
    command.examples = { "asset create script DoorOpener --folder Assets/Scripts" };
    command.changesData = true;
    RegisterEditorCommand(command, CreateKind);

    command = {};
    command.name = "asset.create-animation";
    command.help = "Makes a .anim from a motion track (.vmd) for one character.";
    command.arguments = { { "track", ArgumentType::Path, "the motion file", true, true },
        { "character", ArgumentType::Path, "the character's prefab", true },
        { "output", ArgumentType::Path, "the .anim to write (default: beside the track)" },
        { "yes", ArgumentType::Boolean, "replace an existing file" } };
    command.changesData = true;
    RegisterEditorCommand(command, CreateAnimation);

    command = {};
    command.name = "asset.move";
    command.help = "Moves an asset and updates what names it.";
    command.arguments = { asset, { "to", ArgumentType::Path, "a folder, or a folder and a new name", true, true } };
    command.examples = { "asset move Assets/Brick.material Assets/Materials" };
    command.changesData = true;
    RegisterEditorCommand(command, Move);

    command = {};
    command.name = "asset.rename";
    command.help = "Renames an asset and updates what names it.";
    command.arguments = { asset, { "name", ArgumentType::String, "the new name; the ending may be left out", true, true } };
    command.changesData = true;
    RegisterEditorCommand(command, Rename);

    command = {};
    command.name = "asset.copy";
    command.help = "Copies an asset, or a file from outside the project, into a folder.";
    command.arguments = { { "asset", ArgumentType::Path, "the file or folder", true, true },
        { "to", ArgumentType::Path, "a folder, or a new name", true, true } };
    command.examples = { "asset copy Assets/Materials/Brick.material BrickWet.material" };
    command.changesData = true;
    RegisterEditorCommand(command, Copy);

    command = {};
    command.name = "asset.check-paths";
    command.help = "Finds assets that scenes, prefabs, materials and scripts write with other upper or lower case than the file has. "
        "Windows does not mind; Linux, Android and the web do not find them.";
    command.arguments = { { "fix", ArgumentType::Boolean, "write the files' own spelling" },
        { "engine", ArgumentType::Boolean, "look through the engine's assets too" } };
    command.examples = { "asset check-paths", "asset check-paths --fix" };
    RegisterEditorCommand(command, CheckPaths);

    command = {};
    command.name = "asset.delete";
    command.help = "Deletes an asset or folder from the disk. 'asset references' shows what uses it.";
    command.arguments = { asset };
    command.changesData = command.needsConfirmation = true;
    RegisterEditorCommand(command, Delete);

    command = {};
    command.name = "asset.split";
    command.help = "Splits a model, rig or pack into separate engine assets beside it.";
    command.arguments = { asset };
    command.changesData = true;
    RegisterEditorCommand(command, Split);

    command = {};
    command.name = "asset.pack-rig";
    command.help = "Puts a rig's meshes into one file beside it.";
    command.arguments = { asset };
    command.changesData = true;
    RegisterEditorCommand(command, RigMeshes(true));

    command = {};
    command.name = "asset.unpack-rig";
    command.help = "Puts a rig's packed meshes back into separate files.";
    command.arguments = { asset };
    command.changesData = true;
    RegisterEditorCommand(command, RigMeshes(false));
}
}
