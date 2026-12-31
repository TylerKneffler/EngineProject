#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Editor/Core/View/Views/PreferencesView.h"
#include "Editor/Export/GameExporter.h"
#include "Editor/GameBuildManager.h"
#include "Editor/State/EditorState.h"

#include <algorithm>

namespace Engine::Editor
{
using namespace Engine::Commands;
namespace fs = std::filesystem;
using Export = PreferencesView::Export;

namespace
{
// Empty when an export can start.
std::string WhyNot(const EditorCommandContext& context, Export kind)
{
    const auto* preferences = context.state.GetPreferences();
    if (!preferences || preferences->GetProjectFile().empty())
        return "Exports need a project file; the Engine Sandbox has none.";
    if (preferences->IsExporting(kind)) return "That export is already running. 'engine job wait' waits for it, 'engine job cancel' stops it.";
    return {};
}

// `target`: the build target of a game export.
CommandOutcome Start(EditorCommandContext& context, Export kind, const char* job, const std::string& target = {})
{
    auto& preferences = *context.state.GetPreferences();
    if (target.empty()) preferences.StartExport(kind);
    else preferences.StartGameExport(target);
    if (!preferences.IsExporting(kind)) return CommandResult::Failure(preferences.GetExportStatus(kind).message);
    return context.jobs.Follow(job);
}

CommandOutcome RunGameExport(EditorCommandContext& context, const CommandArguments& arguments)
{
    if (const std::string problem = WhyNot(context, Export::Game); !problem.empty()) return CommandResult::Failure(problem);
    const std::string target = arguments.String("target", "Windows");
    if (const auto* info = Engine::Model::FindBuildTargetInfo(target); info && !info->notReady.empty())
        return CommandResult::Failure(info->notReady + " 'engine target list' shows what can be exported.");
    const fs::path folder = GameExportFolder(context.projectFile, target);
    std::error_code ignored;
    if (fs::exists(folder, ignored) && !arguments.Flag("yes"))
        return CommandResult::Failure(folder.string() + " is deleted and written again. Add --yes to export.", UsageError);
    return Start(context, Export::Game, "export.game", target);
}

// The Export tab's fields by name, as `settings get export` shows them. The
// first is an option under another name.
struct VideoOption { const char* option; const char* field; ArgumentType type; const char* help; };
constexpr VideoOption VideoOptions[]{
    { "width", "width", ArgumentType::Integer, "in pixels" },
    { "height", "height", ArgumentType::Integer, "in pixels" },
    { "fps", "framesPerSecond", ArgumentType::Integer, "frames per second" },
    { "duration", "duration", ArgumentType::Number, "in seconds; 0 follows the scene's camera track" },
    { "time-limit", "timeout", ArgumentType::Number, "stops menus and looping scenes after this many seconds" },
    { "quality", "encoderQuality", ArgumentType::Integer, "the encoder's, 0 to 100" },
    { "render-scale", "renderScale", ArgumentType::Integer, "1 to 4" },
    { "msaa", "msaaSamples", ArgumentType::Integer, "1, 2, 4 or 8" },
    { "samples", "samplesPerFrame", ArgumentType::Integer, "temporal samples per frame, 1 to 64" },
    { "codec", "codec", ArgumentType::String, "instead of the format's own" },
    { "ffmpeg", "ffmpeg", ArgumentType::Path, "the ffmpeg program" } };
const std::vector<std::string> Formats{ "mp4", "webm", "mov", "png", "exr" };

CommandOutcome ExportVideo(EditorCommandContext& context, const CommandArguments& arguments)
{
    if (const std::string problem = WhyNot(context, Export::Video); !problem.empty()) return CommandResult::Failure(problem);
    auto& preferences = *context.state.GetPreferences();
    const JsonValue before = preferences.GetExportSettings();
    JsonValue settings = before;
    std::string scene = arguments.Has("scene") ? context.ResolvePath(arguments.String("scene"), arguments.callerDirectory)
        : settings["scene"].AsString();
    if (scene.empty()) scene = context.state.GetCurrentScenePath();
    std::error_code ignored;
    if (!fs::is_regular_file(scene, ignored)) return CommandResult::Failure("Scene file not found: " + scene);
    settings.Set("scene", JsonValue(scene));
    if (arguments.Has("output")) settings.Set("output", JsonValue(arguments.String("output")));
    if (arguments.Has("format"))
        settings.Set("format", JsonValue(static_cast<int>(std::find(Formats.begin(), Formats.end(), arguments.String("format")) - Formats.begin())));
    const JsonValue& given = arguments.Values();
    for (const auto& option : VideoOptions) if (given.Has(option.option)) settings.Set(option.field, given[option.option]);

    // Where BuildAndRunVideoExport puts it.
    const JsonValue& chosen = settings;
    const std::string format = Formats[static_cast<size_t>(std::clamp(chosen["format"].AsInt(), 0, 4))];
    fs::path output = chosen["output"].AsString();
    if (output.is_relative()) output = fs::path(context.projectFile).parent_path() / output;
    output.replace_extension(format == "png" || format == "exr" ? "" : format);
    if (fs::exists(output, ignored) && !arguments.Flag("yes"))
        return CommandResult::Failure(output.string() + " already exists. Add --yes to replace it.", UsageError);

    preferences.SetExportSettings(settings);
    CommandOutcome outcome = Start(context, Export::Video, "export.video");
    // It has its copy: the Export tab keeps what the user chose there.
    preferences.SetExportSettings(before);
    return Then(std::move(outcome), [output](CommandResult& result)
    { if (result.Ok()) result.data.Set("output", JsonValue(output.generic_string())); });
}

JobSource Source(EditorCommandContext& context, Export kind, const char* name, const char* label)
{
    EditorState& state = context.state;
    return { name, label,
        [&state, kind] { auto* preferences = state.GetPreferences(); return preferences && preferences->IsExporting(kind); },
        [&state, kind]
        {
            const auto status = state.GetPreferences()->GetExportStatus(kind);
            return status.succeeded ? CommandResult::Success(status.message) : CommandResult::Failure(status.message);
        },
        [&state, kind] { return state.GetPreferences()->GetExportStatus(kind).fraction; },
        [&state, kind] { return state.GetPreferences()->GetExportStatus(kind).message; },
        [&state, kind] { state.GetPreferences()->CancelExport(kind); } };
}
}

void WatchExportJobs(EditorCommandContext& context)
{
    context.jobs.Watch(Source(context, Export::Game, "export.game", "Export the game"));
    context.jobs.Watch(Source(context, Export::Video, "export.video", "Export a video"));
}

void RegisterExportCommands()
{
    Command command;
    command.name = "export.game";
    command.help = "Builds the Release game for a build target and packages it into Export/<target> of the project; takes minutes. Log: export-build.log.";
    command.arguments = { { "target", ArgumentType::String, "the build target, see 'target list' (default: Windows)", false, false, false, BuildTargetNames() } };
    command.examples = { "export game --yes", "--headless export game --target Windows --yes" };
    command.changesData = true;
    RegisterEditorCommand(command, RunGameExport);

    command = {};
    command.name = "export.video";
    command.help = "Renders a scene to a video or image sequence. Settings not given are the Export tab's. Log: video-export.log.";
    command.arguments = {
        { "scene", ArgumentType::Path, "the scene to start with (default: the Export tab's, then the open one, as saved)", false, true },
        { "output", ArgumentType::Path, "the file, or the folder of a sequence, from the project folder", false, true },
        { "format", ArgumentType::String, "the kind of output", false, false, false, Formats } };
    for (const auto& option : VideoOptions) command.arguments.push_back({ option.option, option.type, option.help });
    command.examples = { "export video Assets/Scenes/intro.scene VideoExports/intro --format mp4 --duration 10" };
    command.changesData = true;
    RegisterEditorCommand(command, ExportVideo);
}
}
