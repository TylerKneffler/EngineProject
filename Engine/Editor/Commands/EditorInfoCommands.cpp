#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Core/Commands/CommandPipe.h"
#include "Core/Scene/Scene.h"
#include "Core/Window.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/Core/View/Views/PreferencesView.h"
#include "Editor/GameBuildManager.h"
#include "Editor/HotReload/EditorHotReload.h"
#include "Editor/ProjectHub.h"
#include "Editor/State/EditorState.h"
#include "Core/Renderers/IEditorRenderer.h"

#include <algorithm>
#include <cctype>
#include <ctime>

#ifndef ENGINE_EDITOR_BUILD_CONFIG
#define ENGINE_EDITOR_BUILD_CONFIG "Debug"
#endif

namespace Engine::Editor
{
using namespace Engine::Commands;

namespace
{
std::string FormatTime(std::chrono::system_clock::time_point time)
{
    const std::time_t seconds = std::chrono::system_clock::to_time_t(time);
    std::tm local{};
    localtime_s(&local, &seconds);
    char text[32]{};
    std::strftime(text, sizeof(text), "%H:%M:%S", &local);
    return text;
}

bool ContainsText(const std::string& text, const std::string& part)
{
    return std::search(text.begin(), text.end(), part.begin(), part.end(), [](unsigned char a, unsigned char b)
    { return std::tolower(a) == std::tolower(b); }) != text.end();
}

const char* PlayStateName(PlayState state)
{
    switch (state)
    {
    case PlayState::Building: return "building";
    case PlayState::BuildFailed: return "stopped (last build failed)";
    case PlayState::Playing: return "playing";
    case PlayState::Paused: return "paused";
    default: return "stopped";
    }
}

// What the editor is in the middle of; empty when idle.
std::string CurrentActivity(const EditorCommandContext& context)
{
    const EditorState& state = context.state;
    if (state.IsSceneLoadPending()) return state.GetLoadingOverlayMessage();
    if (state.IsSceneSaveRunning()) return "Saving the scene";
    if (context.build.IsBuilding()) return "Building the game";
    if (context.hotReload.IsBusy()) return "Compiling scripts";
    if (state.IsBakeJobRunning()) return "Baking lighting";
    if (state.IsBakingReflectionProbes()) return "Baking reflection probes";
    if (state.IsImportJobRunning() || state.IsStageImportRunning()) return "Importing";
    if (const Job* job = context.jobs.Running()) return job->label;
    return {};
}

CommandOutcome Status(EditorCommandContext& context, const CommandArguments&)
{
    const EditorState& state = context.state;
    const auto* console = state.GetConsole();
    const auto* problems = console ? console->GetProblemStore().get() : nullptr;
    const std::string activity = CurrentActivity(context);
    const std::string scene = state.GetCurrentScenePath();
    const char* play = PlayStateName(context.build.GetPlayState());

    JsonValue data = JsonValue::MakeObject();
    data.Set("processId", JsonValue(static_cast<double>(GetCurrentProcessId())));
    data.Set("project", JsonValue(context.projectName));
    data.Set("projectFile", JsonValue(context.projectFile));
    data.Set("directory", JsonValue(std::filesystem::current_path().u8string()));
    data.Set("renderer", JsonValue(context.rendererName));
    data.Set("ui", JsonValue(context.uiName));
    data.Set("uiOption", JsonValue(context.uiOption));
    const std::string device = state.GetRenderer() ? state.GetRenderer()->GetGraphicsDeviceName() : std::string();
    data.Set("device", JsonValue(device));
    data.Set("deviceOption", JsonValue(context.deviceOption));
    data.Set("scene", JsonValue(scene));
    data.Set("sceneUnsaved", JsonValue(state.HasMainSceneUnsavedChanges()));
    data.Set("anyUnsaved", JsonValue(state.HasUnsavedChanges()));
    data.Set("projectSettingsUnsaved", JsonValue(state.GetPreferences() && state.GetPreferences()->HasUnsavedSettings()));
    data.Set("objects", JsonValue(state.GetScene() ? static_cast<int>(state.GetScene()->GetObjects().size()) : 0));
    data.Set("play", JsonValue(play));
    data.Set("busy", JsonValue(!activity.empty()));
    data.Set("activity", JsonValue(activity));
    data.Set("warnings", JsonValue(problems ? static_cast<int>(problems->WarningCount()) : 0));
    data.Set("errors", JsonValue(problems ? static_cast<int>(problems->ErrorCount()) : 0));
    data.Set("logCursor", JsonValue(static_cast<double>(console ? console->GetLastSequence() : 0)));

    std::string text = context.projectName + "  (process " + std::to_string(GetCurrentProcessId()) + ", " +
        context.rendererName + (device.empty() ? "" : " on " + device) + ")\n  scene     " + (scene.empty() ? "(none)" : scene) +
        (state.HasMainSceneUnsavedChanges() ? "  [unsaved changes]" : "") +
        "\n  play      " + play + "\n  problems  " +
        std::to_string(problems ? problems->ErrorCount() : 0) + " errors, " +
        std::to_string(problems ? problems->WarningCount() : 0) + " warnings";
    if (!activity.empty()) text += "\n  busy      " + activity;
    const std::string loading = LoadingStatus(context);
    data.Set("loading", JsonValue(loading));
    if (!loading.empty()) text += "\n  loading   " + loading;
    return CommandResult::Success(text, std::move(data));
}

CommandOutcome Version(EditorCommandContext& context, const CommandArguments&)
{
    wchar_t executable[MAX_PATH]{};
    GetModuleFileNameW(nullptr, executable, MAX_PATH);
    WIN32_FILE_ATTRIBUTE_DATA file{};
    std::string built;
    if (GetFileAttributesExW(executable, GetFileExInfoStandard, &file))
    {
        SYSTEMTIME utc{}, local{};
        FileTimeToSystemTime(&file.ftLastWriteTime, &utc);
        SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local);
        char text[32]{};
        sprintf_s(text, "%04u-%02u-%02u %02u:%02u", local.wYear, local.wMonth, local.wDay, local.wHour, local.wMinute);
        built = text;
    }
    const std::string path = std::filesystem::path(executable).u8string();
    const std::string projectVersion = context.state.GetPreferences()
        ? context.state.GetPreferences()->GetSettings().version : std::string();
    JsonValue data = JsonValue::MakeObject();
    data.Set("executable", JsonValue(path));
    data.Set("built", JsonValue(built));
    data.Set("configuration", JsonValue(ENGINE_EDITOR_BUILD_CONFIG));
    data.Set("renderer", JsonValue(context.rendererName));
    data.Set("projectVersion", JsonValue(projectVersion));
    data.Set("protocol", JsonValue(CommandProtocolVersion));
    return CommandResult::Success("Editor " ENGINE_EDITOR_BUILD_CONFIG ", built " + built + "\n  " + path +
        "\n  project version " + projectVersion + ", command protocol " + std::to_string(CommandProtocolVersion),
        std::move(data));
}

CommandOutcome Log(EditorCommandContext& context, const CommandArguments& arguments)
{
    const auto* console = context.state.GetConsole();
    if (!console) return CommandResult::Failure("This editor has no Console.");
    const uint64_t since = static_cast<uint64_t>(std::max(0., arguments.Number("since")));
    const std::string level = arguments.String("level");
    const std::string grep = arguments.String("grep");
    const size_t limit = static_cast<size_t>(std::max(0, arguments.Integer("limit", 100)));

    std::vector<const ConsoleView::Entry*> found;
    for (const auto& entry : console->GetEntries())
        if (entry.sequence > since && (level.empty() || level == ConsoleView::LevelName(entry.level)) &&
            (grep.empty() || ContainsText(entry.message, grep))) found.push_back(&entry);
    const size_t omitted = limit && found.size() > limit ? found.size() - limit : 0;

    JsonValue entries = JsonValue::MakeArray();
    std::string text;
    if (omitted) text = "(" + std::to_string(omitted) + " earlier entries left out; --limit 0 shows all)\n";
    for (size_t index = omitted; index < found.size(); ++index)
    {
        const auto& entry = *found[index];
        JsonValue item = JsonValue::MakeObject();
        item.Set("sequence", JsonValue(static_cast<double>(entry.sequence)));
        item.Set("time", JsonValue(FormatTime(entry.time)));
        item.Set("level", JsonValue(ConsoleView::LevelName(entry.level)));
        item.Set("message", JsonValue(entry.message));
        entries.Push(std::move(item));
        text += FormatTime(entry.time) + " [" + ConsoleView::LevelName(entry.level) + "] " + entry.message + "\n";
    }
    const std::string cursor = std::to_string(console->GetLastSequence());
    JsonValue data = JsonValue::MakeObject();
    data.Set("entries", std::move(entries));
    data.Set("omitted", JsonValue(static_cast<double>(omitted)));
    data.Set("cursor", JsonValue(static_cast<double>(console->GetLastSequence())));
    return CommandResult::Success(text + "(next: engine log --since " + cursor + ")", std::move(data));
}

CommandOutcome Problems(EditorCommandContext& context, const CommandArguments& arguments)
{
    const auto* console = context.state.GetConsole();
    const auto* store = console ? console->GetProblemStore().get() : nullptr;
    if (!store) return CommandResult::Failure("This editor has no problem list.");
    const uint64_t since = static_cast<uint64_t>(std::max(0., arguments.Number("since")));
    JsonValue entries = JsonValue::MakeArray();
    std::string text;
    int errors = 0, warnings = 0;
    for (const auto& problem : store->GetProblems())
    {
        const bool error = problem.severity == EditorProblemSeverity::Error;
        if (problem.sequence <= since || (arguments.Flag("errors") && !error)) continue;
        ++(error ? errors : warnings);
        JsonValue item = JsonValue::MakeObject();
        item.Set("sequence", JsonValue(static_cast<double>(problem.sequence)));
        item.Set("severity", JsonValue(error ? "Error" : "Warning"));
        item.Set("message", JsonValue(problem.message));
        entries.Push(std::move(item));
        text += std::string(error ? "[Error] " : "[Warning] ") + problem.message + "\n";
    }
    JsonValue data = JsonValue::MakeObject();
    data.Set("entries", std::move(entries));
    data.Set("errors", JsonValue(errors));
    data.Set("warnings", JsonValue(warnings));
    data.Set("cursor", JsonValue(static_cast<double>(store->Revision())));
    text += std::to_string(errors) + " errors, " + std::to_string(warnings) + " warnings";
    CommandResult result = CommandResult::Success(text, std::move(data));
    if (arguments.Flag("fail") && errors)
    {
        result.exitCode = Failed;
        result.error = std::to_string(errors) + " errors.";
    }
    return result;
}

CommandOutcome Wait(EditorCommandContext& context, const CommandArguments& arguments)
{
    const uint64_t until = context.frame + static_cast<uint64_t>(std::max(0, arguments.Integer("frames", 2)));
    const bool loaded = arguments.Flag("loaded");
    return CommandOutcome::Poll([&context, until, loaded, load = std::optional<LoadingWait>()]() mutable -> std::optional<CommandResult>
    {
        if (context.frame < until || !CurrentActivity(context).empty()) return std::nullopt;
        if (loaded)
        {
            if (!load) load.emplace();
            if (!load->IsDone(context)) return std::nullopt;
        }
        return CommandResult::Success(loaded ? "Idle, and everything around the camera has loaded." : "Idle.");
    });
}

CommandOutcome History(EditorCommandContext& context, const CommandArguments& arguments)
{
    const size_t limit = static_cast<size_t>(std::max(1, arguments.Integer("limit", 30)));
    JsonValue entries = JsonValue::MakeArray();
    std::string text;
    for (size_t index = context.history.size() > limit ? context.history.size() - limit : 0;
        index < context.history.size(); ++index)
    {
        const auto& entry = context.history[index];
        JsonValue item = JsonValue::MakeObject();
        item.Set("time", JsonValue(FormatTime(entry.time)));
        item.Set("command", JsonValue(entry.line));
        item.Set("exitCode", JsonValue(entry.exitCode));
        item.Set("error", JsonValue(entry.error));
        item.Set("milliseconds", JsonValue(std::round(entry.milliseconds)));
        entries.Push(std::move(item));
        text += FormatTime(entry.time) + "  " + entry.line + "  (" +
            std::to_string(static_cast<int>(entry.milliseconds)) + " ms)" +
            (entry.exitCode ? "  failed: " + entry.error : "") + "\n";
    }
    JsonValue data = JsonValue::MakeObject();
    data.Set("commands", std::move(entries));
    return CommandResult::Success(text.empty() ? "No commands yet." : text, std::move(data));
}
}

void RegisterInfoCommands()
{
    Command command;
    command.name = "help";
    command.help = "Lists the commands, or explains one.";
    command.arguments = { { "topic", ArgumentType::String, "a group (scene) or a command (scene open)", false, true, true } };
    command.examples = { "help scene", "help scene open", "help --json" };
    RegisterProjectCommand(command, [](ProjectCommandContext&, const CommandArguments& arguments) -> CommandOutcome
    {
        std::string topic;
        for (const auto& word : arguments.Strings("topic")) topic += (topic.empty() ? "" : ".") + word;
        const auto& registry = CommandRegistry::Get();
        if (!topic.empty() && !registry.HasTopic(topic))
            return CommandResult::Failure("No command or group '" + topic + "'.", UsageError);
        return CommandResult::Success(registry.HelpText(topic), registry.HelpJson(topic));
    });

    command = {};
    command.name = "status";
    command.help = "The project, scene, play state, problems and current activity.";
    RegisterEditorCommand(command, Status);

    command = {};
    command.name = "version";
    command.help = "Which editor build is running.";
    RegisterEditorCommand(command, Version);

    command = {};
    command.name = "log";
    command.help = "Reads the Console.";
    command.arguments = {
        { "since", ArgumentType::Number, "only entries after this cursor (every reply carries the current one)" },
        { "level", ArgumentType::String, "only this level", false, false, false, { "Info", "Warning", "Error", "Build" } },
        { "grep", ArgumentType::String, "only messages containing this text" },
        { "limit", ArgumentType::Integer, "the last N entries, 0 for all (default 100)" } };
    command.examples = { "log --level Error", "log --since 120", "log --follow" };
    RegisterEditorCommand(command, Log);

    command = {};
    command.name = "log.write";
    command.help = "Writes a line to the Console, to mark a place in the log.";
    command.arguments = { { "message", ArgumentType::String, "the text", true, true, true } };
    RegisterEditorCommand(command, [](EditorCommandContext& context, const CommandArguments& arguments) -> CommandOutcome
    {
        auto* console = context.state.GetConsole();
        if (!console) return CommandResult::Failure("This editor has no Console.");
        std::string text;
        for (const auto& word : arguments.Strings("message")) text += (text.empty() ? "" : " ") + word;
        console->AddLog(text);
        JsonValue data = JsonValue::MakeObject();
        data.Set("cursor", JsonValue(static_cast<double>(console->GetLastSequence())));
        return CommandResult::Success("Cursor " + std::to_string(console->GetLastSequence()), std::move(data));
    });

    command = {};
    command.name = "problems";
    command.help = "The warnings and errors of the Problems panel.";
    command.arguments = {
        { "errors", ArgumentType::Boolean, "errors only" },
        { "since", ArgumentType::Number, "only problems after this cursor" },
        { "fail", ArgumentType::Boolean, "exit code 1 when there are errors" } };
    command.examples = { "problems --errors --fail" };
    RegisterEditorCommand(command, Problems);

    command = {};
    command.name = "problems.clear";
    command.help = "Empties the Problems panel (the Console keeps its text).";
    RegisterEditorCommand(command, [](EditorCommandContext& context, const CommandArguments&) -> CommandOutcome
    {
        auto* console = context.state.GetConsole();
        if (!console || !console->GetProblemStore()) return CommandResult::Failure("This editor has no problem list.");
        console->GetProblemStore()->Clear();
        return CommandResult::Success("Cleared.");
    });

    command = {};
    command.name = "wait";
    command.help = "Waits until nothing is loading, saving, building, baking or importing.";
    command.arguments = { { "frames", ArgumentType::Integer, "also let this many editor frames pass (default 2)" },
        { "loaded", ArgumentType::Boolean, "also wait for terrain, trees and textures around the Scene View's camera ('status' shows what is left)" } };
    command.examples = { "wait", "wait --loaded", "wait --frames 60 --timeout 30" };
    RegisterEditorCommand(command, Wait);

    command = {};
    command.name = "history";
    command.help = "The last commands this editor ran, with their outcome and time.";
    command.arguments = { { "limit", ArgumentType::Integer, "how many (default 30)" } };
    RegisterEditorCommand(command, History);

    command = {};
    command.name = "editor.hub";
    command.help = "Opens the Project Hub window, as File > Project Hub does. 'hub list' and 'hub open' work without it.";
    RegisterEditorCommand(command, [](EditorCommandContext&, const CommandArguments&) -> CommandOutcome
    {
        std::string error;
        if (!StartProjectHub(error)) return CommandResult::Failure(error);
        return CommandResult::Success("Opened the Project Hub in its own window; this editor stays open.");
    });

    command = {};
    command.name = "editor.close";
    command.help = "Closes the editor.";
    command.arguments = {
        { "save", ArgumentType::Boolean, "save all open documents first" },
        { "discard", ArgumentType::Boolean, "close without saving the changes" } };
    RegisterEditorCommand(command, [](EditorCommandContext& context, const CommandArguments& arguments) -> CommandOutcome
    {
        const auto close = [&context]
        {
            PostMessageW(context.window.GetHWND(), WM_CLOSE, 0, 0);
            return CommandResult::Success("Closing.");
        };
        const auto unsaved = [&context]
        {
            return context.state.HasUnsavedChanges() || (!context.projectFile.empty() &&
                context.state.GetPreferences() && context.state.GetPreferences()->HasUnsavedSettings());
        };
        if (arguments.Flag("discard") || !unsaved()) return close();
        if (!arguments.Flag("save"))
            return CommandResult::Failure("There are unsaved changes. Add --save or --discard.");
        if (context.state.GetCurrentScenePath().empty())
            return CommandResult::Failure("The scene has no file yet. Use 'engine scene save-as <path>' first.");
        context.state.SaveAll();
        return CommandOutcome::Poll([&context, close, unsaved]() -> std::optional<CommandResult>
        {
            if (context.state.IsSceneSaveRunning()) return std::nullopt;
            if (unsaved()) return CommandResult::Failure("Not everything could be saved; the editor stays open.");
            return close();
        });
    });
}
}
