#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Core/AssetRecord.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/SceneSerializer.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Core/Importers/AnimationPrefabBinder.h"
#include "Editor/Core/Importers/AssetJobControl.h"
#include "Editor/Core/Importers/ImportExtensions.h"
#include "Editor/Core/Importers/ModelImporter.h"
#include "Editor/Core/Importers/PortableAssetCopy.h"
#include "Editor/Core/View/ViewFactory.h"
#include "Editor/State/EditorState.h"

#include <objbase.h>

namespace Engine::Editor
{
using namespace Engine::Commands;
namespace fs = std::filesystem;
using LogLevel = ProjectCommandContext::LogLevel;

namespace
{
// Runs an importer on the job's thread with the progress and cancellation the
// importers report through (AssetJobControl.h).
template<typename Work>
CommandResult RunImporter(JobProgress& progress, Work&& work)
{
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const auto control = std::make_shared<AssetJobControl>();
    progress.Attach([control] { return control->progress.load(); }, [control] { control->cancelled = true; });
    CommandResult result;
    {
        AssetJobScope scope(control.get());
        try { result = work(*control); }
        catch (const std::exception& error) { result = CommandResult::Failure(error.what()); }
    }
    if (SUCCEEDED(com)) CoUninitialize();
    return result;
}

CommandResult Imported(const std::string& path, const std::string& message)
{
    JsonValue data = JsonValue::MakeObject();
    data.Set("path", JsonValue(fs::path(path).generic_string()));
    data.Set("message", JsonValue(message));
    return CommandResult::Success("Imported " + fs::path(path).generic_string() + (message.empty() ? "" : "\n" + message), std::move(data));
}

std::string ExtensionOf(const std::string& path)
{
    return Lower(fs::path(path).extension().string());
}

// The format's defaults changed by its own options ("--pmx-physics-high").
bool ReadSettings(const ImportFormat* format, const std::string& options,
    Engine::Model::AssetImportSettings& settings, std::string& error)
{
    if (format && format->defaultSettings) settings = format->defaultSettings();
    for (const auto& option : SplitCommandLine(options))
        if (!format || !format->parseArgument || !format->parseArgument(fs::u8path(option).wstring(), settings))
        { error = "This format has no option '" + option + "'. 'engine import formats' lists the formats."; return false; }
    if (format && format->validateSettings) error = format->validateSettings(settings);
    return error.empty();
}

// A file that needs no conversion, as the import dialog copies it.
std::string CopyInto(const fs::path& source, const fs::path& folder)
{
    const std::string extension = ExtensionOf(source.string());
    const bool portable = extension == ".obj" || extension == ".spriteanim";
    fs::path output = folder / source.filename();
    for (unsigned index = 2; fs::exists(output) ||
        (portable && fs::exists(folder / (output.stem().string() + "_dependencies"))); ++index)
        output = folder / (source.stem().string() + " " + std::to_string(index) + source.extension().string());
    if (portable) CopyPortableAsset(source, output);
    else AssetJobCopyFile(source, output);
    Engine::Core::AssetRecord::Ensure(output, source, { { "importer", std::string("copy") } });
    return output.string();
}

// Without an editor: the importer alone, into a folder.
CommandOutcome ImportFile(ProjectCommandContext& context, const CommandArguments& arguments, const std::string& source)
{
    if (arguments.Flag("into-scene") || arguments.Has("parent"))
        return CommandResult::Failure("Adding to a scene needs an editor: 'engine editor open --headless', then the same without --headless.", UsageError);
    const std::string assets = context.Settings().assetsDirectory;
    const std::string folder = arguments.Has("folder")
        ? context.ResolvePath(arguments.String("folder"), arguments.callerDirectory) : assets.empty() ? std::string("Assets") : assets;
    std::error_code ignored;
    if (!fs::is_directory(folder, ignored)) return CommandResult::Failure("There is no folder " + folder + ".");
    Engine::Model::AssetImportSettings settings;
    std::string error;
    if (!ReadSettings(ImportExtensions::FindFormat(ExtensionOf(source)), arguments.String("options"), settings, error))
        return CommandResult::Failure(error, UsageError);
    const bool asPrefab = arguments.Flag("prefab");
    if (asPrefab && !ModelImporter::SupportsExtension(ExtensionOf(source)))
        return CommandResult::Failure("Only models become a prefab without an editor. 'engine editor open --headless' starts one.", UsageError);
    context.Log(LogLevel::Info, "[Import] " + source + " into " + folder);
    return context.jobs.Start("import.asset", "Import " + fs::path(source).filename().string(),
        [source, folder, settings, asPrefab](JobProgress& progress)
        {
            return RunImporter(progress, [&](AssetJobControl&) -> CommandResult
            {
                if (!ModelImporter::SupportsExtension(ExtensionOf(source))) return Imported(CopyInto(source, folder), {});
                const auto result = ModelImporter::Import(source, folder, settings, asPrefab);
                if (!result.success) return CommandResult::Failure(result.message);
                return Imported(result.primaryAssetPath.empty() || asPrefab ? result.prefabPath : result.primaryAssetPath,
                    result.message + (result.message.empty() || result.note.empty() ? "" : "\n") + result.note);
            });
        });
}

// In an editor: what the import dialog does when its button is pressed.
CommandOutcome ImportInEditor(EditorCommandContext& context, const CommandArguments& arguments, const std::string& source)
{
    auto& state = context.state;
    if (state.IsImportJobRunning()) return CommandResult::Failure("An import is already running. 'engine job wait' waits for it.");
    if (state.HasPendingImportAsset()) return CommandResult::Failure("The import dialog is open for " + state.GetPendingImportAssetPath() + ".");
    std::string error, folder;
    if (arguments.Has("folder"))
        if (folder = ResolveAsset(context, arguments.String("folder"), arguments.callerDirectory, error); !error.empty())
            return CommandResult::Failure(error);
    Engine::Model::AssetImportSettings settings;
    if (!ReadSettings(ImportExtensions::FindFormat(ExtensionOf(source)), arguments.String("options"), settings, error))
        return CommandResult::Failure(error, UsageError);
    const bool intoScene = arguments.Flag("into-scene") || arguments.Has("parent");
    if (intoScene && arguments.Flag("prefab")) return CommandResult::Failure("Choose --prefab or --into-scene.", UsageError);
    if (intoScene)
    {
        auto* scene = CommandScene(context, error);
        if (!scene) return CommandResult::Failure(error);
        // The dialog takes the selected object as the parent or, for a motion, the character.
        if (arguments.Has("parent"))
        {
            auto* parent = FindObject(*scene, arguments.String("parent"), error);
            if (!parent) return CommandResult::Failure(error);
            state.SelectObject(parent);
        }
    }
    state.StartObjectImport(source, intoScene, folder);
    if (!arguments.Has("parent")) state.ClearImportReference();
    state.SetPendingImportAsPrefab(arguments.Flag("prefab"));
    state.GetPendingImportSettings() = settings;
    state.ConfirmPendingImportAsset();
    if (!state.IsImportJobRunning())
    {
        error = state.GetPendingImportError();
        state.CancelPendingImportAsset();
        return CommandResult::Failure(error.empty() ? "The import did not start." : error);
    }
    return Then(context.jobs.Follow("import.asset"), [&context](CommandResult& result)
    {
        // A failed import leaves the dialog open for another try.
        if (!result.Ok()) context.state.CancelPendingImportAsset();
    });
}

CommandOutcome Import(ProjectCommandContext& context, const CommandArguments& arguments)
{
    const std::string source = context.ResolvePath(arguments.String("source"), arguments.callerDirectory);
    std::error_code ignored;
    if (!fs::is_regular_file(source, ignored)) return CommandResult::Failure("There is no file " + source + ".");
    auto* editor = dynamic_cast<EditorCommandContext*>(&context);
    return editor ? ImportInEditor(*editor, arguments, fs::absolute(source, ignored).string())
        : ImportFile(context, arguments, source);
}

CommandOutcome ImportAgain(ProjectCommandContext& context, const CommandArguments& arguments)
{
    const std::string prefab = context.ResolvePath(arguments.String("prefab"), arguments.callerDirectory);
    const std::string source = arguments.Has("source") ? context.ResolvePath(arguments.String("source"), arguments.callerDirectory) : std::string();
    std::error_code ignored;
    for (const auto& path : { prefab, source })
        if (!path.empty() && !fs::is_regular_file(path, ignored)) return CommandResult::Failure("There is no file " + path + ".");
    std::string error;
    if (auto* editor = dynamic_cast<EditorCommandContext*>(&context))
        return editor->state.ImportAgain(prefab, source, error) ? context.jobs.Follow("import.asset") : CommandOutcome(CommandResult::Failure(error));
    const auto record = Engine::Core::AssetRecord::Load(prefab);
    const auto* format = record ? ImportExtensions::FindFormat(ExtensionOf(source.empty() ? record->sourcePath : source)) : nullptr;
    if (!format || !format->update) return CommandResult::Failure(prefab + " was not imported from a file whose changes can be taken over.");
    return context.jobs.Start("import.again", "Import " + fs::path(prefab).filename().string() + " again", [update = format->update, prefab, source](JobProgress& progress)
    {
        return RunImporter(progress, [&](AssetJobControl&) -> CommandResult
        {
            const auto result = update({ source }, prefab);
            return result.success ? Imported(result.prefabPath, result.message + (result.note.empty() ? "" : "\n") + result.note) : CommandResult::Failure(result.message);
        });
    });
}

CommandOutcome BindMotion(ProjectCommandContext& context, const CommandArguments& arguments)
{
    const std::string prefab = context.ResolvePath(arguments.String("prefab"), arguments.callerDirectory);
    const std::string motion = context.ResolvePath(arguments.String("motion"), arguments.callerDirectory);
    std::error_code ignored;
    for (const auto& path : { prefab, motion })
        if (!fs::is_regular_file(path, ignored)) return CommandResult::Failure("There is no file " + path + ".");
    const auto* format = ImportExtensions::FindFormat(ExtensionOf(motion));
    if (!format || !format->bindToPrefab)
        return CommandResult::Failure(ExtensionOf(motion) + " is no motion format. 'engine import formats' lists them;"
            " 'engine import retarget' makes an animation from an imported motion.");
    MotionBindRequest request { prefab, motion };
    std::string error;
    if (!ReadSettings(format, arguments.String("options"), request.settings, error)) return CommandResult::Failure(error, UsageError);
    const auto bind = format->bindToPrefab;
    context.Log(LogLevel::Info, "[Import] Binding " + motion + " to " + prefab);
    auto outcome = context.jobs.Start("import.bind-motion", "Bind " + fs::path(motion).filename().string(),
        [bind, request](JobProgress& progress)
        {
            return RunImporter(progress, [&](AssetJobControl&) -> CommandResult
            {
                std::string message;
                if (!bind(request, message)) return CommandResult::Failure(message);
                return CommandResult::Success("Bound " + request.motionPath + " to " + request.prefabPath + (message.empty() ? "" : "\n" + message));
            });
        });
    auto* editor = dynamic_cast<EditorCommandContext*>(&context);
    return Then(std::move(outcome), [editor, prefab](CommandResult& result)
    {
        auto* scene = editor && result.Ok() ? editor->state.GetScene() : nullptr;
        if (scene) Engine::Serialization::SceneSerializer::RefreshPrefabInstances(*scene, prefab, scene->GetGraphicsProvider());
    });
}

CommandOutcome Retarget(ProjectCommandContext& context, const CommandArguments& arguments)
{
    const std::string motion = context.ResolvePath(arguments.String("motion"), arguments.callerDirectory);
    const std::string prefab = context.ResolvePath(arguments.String("prefab"), arguments.callerDirectory);
    const std::string output = context.ResolvePath(arguments.String("output"), arguments.callerDirectory);
    // A motion's own options also hold for the pack and the tracks an import made of it.
    Engine::Model::AssetImportSettings settings;
    std::string error;
    if (!ReadSettings(ImportExtensions::FindFormat(".vmd"), arguments.String("options"), settings, error))
        return CommandResult::Failure(error, UsageError);
    context.Log(LogLevel::Info, "[Import] Retargeting " + motion + " to " + prefab);
    auto outcome = context.jobs.Start("import.retarget", "Retarget " + fs::path(motion).filename().string(),
        [motion, prefab, output, settings](JobProgress& progress)
        {
            return RunImporter(progress, [&](AssetJobControl&) -> CommandResult
            {
                std::string problem;
                return AnimationPrefabBinder::ExportTrackAnimation(motion, prefab, output, problem, settings)
                    ? Imported(output, {}) : CommandResult::Failure(problem);
            });
        });
    auto* editor = dynamic_cast<EditorCommandContext*>(&context);
    return Then(std::move(outcome), [editor, output](CommandResult& result)
    {
        auto* views = editor && result.Ok() ? editor->state.GetViewFactory() : nullptr;
        if (views && views->OnAssetContentsChanged) views->OnAssetContentsChanged(output);
    });
}

CommandOutcome Formats(ProjectCommandContext&, const CommandArguments&)
{
    JsonValue list = JsonValue::MakeArray();
    std::string text;
    const auto add = [&](const std::string& extension, const std::string& description, bool model, bool motion, const std::string& options = {})
    {
        JsonValue item = JsonValue::MakeObject();
        item.Set("extension", JsonValue(extension));
        item.Set("description", JsonValue(description));
        item.Set("model", JsonValue(model));
        item.Set("motion", JsonValue(motion));
        item.Set("options", JsonValue(options));
        list.Push(std::move(item));
        text += extension + "  " + description + (options.empty() ? "" : "  (--options: " + options + ")") + "\n";
    };
    for (const char* extension : { ".gltf", ".glb" }) add(extension, "3D model", true, false);
    for (const auto& format : ImportExtensions::Formats()) add(format.extension, format.description, format.model, format.motion, format.options);
    for (const char* extension : { ".obj", ".spriteanim" }) add(extension, "copied with the files it uses", false, false);
    JsonValue data = JsonValue::MakeObject();
    data.Set("formats", std::move(list));
    return CommandResult::Success(text + "Any other file (textures, sounds, fonts) is copied as it is.", std::move(data));
}
}

void WatchImportJobs(EditorCommandContext& context)
{
    EditorState& state = context.state;
    context.jobs.Watch({ "import.asset", "Import asset", [&state] { return state.IsImportJobRunning(); },
        [&state]
        {
            const auto& last = state.GetLastImport();
            return last.succeeded ? Imported(last.path, last.message) : CommandResult::Failure(last.message);
        },
        [&state] { return state.GetImportJobProgress(); }, {}, [&state] { state.CancelPendingImportAsset(); } });
}

void RegisterImportCommands()
{
    Command command;
    command.name = "import.asset";
    command.help = "Imports a model, motion, texture, sound or any other file into the project.";
    command.arguments = {
        { "source", ArgumentType::Path, "the file", true, true },
        { "folder", ArgumentType::Path, "the folder in Assets (default: the one the Assets panel shows, headless Assets)", false, true },
        { "prefab", ArgumentType::Boolean, "also as a prefab, ready to place" },
        { "into-scene", ArgumentType::Boolean, "also place it in the open scene" },
        { "parent", ArgumentType::String, "place it below this object; for a motion the character that gets it" },
        { "options", ArgumentType::String, "the format's own options, in quotes (\"--pmx-physics-high\", \"--keep-all-keys\"); 'import formats' lists them" } };
    command.examples = { "import asset C:/Downloads/chair.glb Assets/Models", "--headless import asset chair.fbx" };
    command.changesData = true;
    RegisterProjectCommand(command, Import);

    command = {};
    command.name = "import.again";
    command.help = "Takes changes of a layered drawing over into the prefab an earlier import made of it. Its rig, clips and own settings stay.";
    command.arguments = { { "prefab", ArgumentType::Path, "the imported prefab", true, true }, { "source", ArgumentType::Path, "the changed file (default: the one it came from)", false, true } };
    command.examples = { "import again Assets/Hero/Hero.prefab", "import again Assets/Hero/Hero.prefab C:/Art/Hero_v2.psd" };
    command.changesData = true;
    RegisterProjectCommand(command, ImportAgain);

    command = {};
    command.name = "import.bind-motion";
    command.help = "Retargets a motion file to a character prefab and adds it to the prefab.";
    command.arguments = { { "prefab", ArgumentType::Path, "the character", true, true }, { "motion", ArgumentType::Path, "the motion file", true, true },
        { "options", ArgumentType::String, "the format's own options, in quotes (\"--keep-all-keys\", \"--rotation-error=0.1\")" } };
    command.changesData = true;
    RegisterProjectCommand(command, BindMotion);

    command = {};
    command.name = "import.retarget";
    command.help = "Retargets an imported motion track to a character prefab, as a new .anim file.";
    command.arguments = {
        { "motion", ArgumentType::Path, "the motion track", true, true },
        { "prefab", ArgumentType::Path, "the character", true, true },
        { "output", ArgumentType::Path, "the .anim file to write; must not exist", true, true },
        { "options", ArgumentType::String, "the motion format's own options, in quotes (\"--keep-all-keys\", \"--rotation-error=0.1\")" } };
    command.changesData = true;
    RegisterProjectCommand(command, Retarget);

    command = {};
    command.name = "import.formats";
    command.help = "The file formats that can be imported, the project's own included.";
    RegisterProjectCommand(command, Formats);
}
}
