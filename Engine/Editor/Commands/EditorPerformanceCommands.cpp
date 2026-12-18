#include "pch.h"
#include "Editor/Commands/EditorCommandContext.h"

#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Core/View/ViewFactory.h"
#include "Editor/Core/View/Views/PerformanceView.h"
#include "Editor/GameBuildManager.h"
#include "Editor/State/EditorState.h"

#include <algorithm>

namespace Engine::Editor
{
using namespace Engine::Commands;

namespace
{
// The panel holds the recorder and the statistics; one that is not there is
// added closed and stays while it measures or records (KeepWhenClosed).
PerformanceView* FindView(const EditorCommandContext& context, bool create = true)
{
    auto& panels = context.state.GetPanels();
    for (const auto& panel : panels)
        if (auto* view = dynamic_cast<PerformanceView*>(panel.get())) return view;
    if (!create) return nullptr;
    ViewFactory* factory = context.state.GetViewFactory();
    auto panel = factory ? factory->Create("Performance") : nullptr;
    auto* view = dynamic_cast<PerformanceView*>(panel.get());
    if (!view) return nullptr;
    view->SetOpen(false);
    panels.push_back(std::move(panel));
    return view;
}
const char* const NoView = "The Performance panel could not be created.";

bool IsPlaying(const EditorCommandContext& context)
{
    return context.build.GetPlayState() == PlayState::Playing;
}

std::string Number(const JsonValue& value, int decimals = 1)
{
    char text[48];
    std::snprintf(text, sizeof(text), "%.*f", decimals, value.AsDouble());
    return text;
}

std::string Describe(const JsonValue& figures)
{
    const JsonValue &frame = figures["frame"], &cpu = figures["cpu"], &gpu = figures["gpu"], &memory = figures["memory"];
    const double megabyte = 1024. * 1024.;
    const auto size = [&](const JsonValue& bytes) { return Number(JsonValue(bytes.AsDouble() / megabyte), 0) + " MB"; };
    return "frame   " + Number(frame["fps"]) + " fps, mean " + Number(frame["meanMs"], 2) + " ms, 95 % " + Number(frame["p95Ms"], 2) +
            " ms, 99 % " + Number(frame["p99Ms"], 2) + " ms  (" + std::to_string(frame["count"].AsInt()) + " frames)" +
        "\ncpu     main thread " + Number(cpu["mainThreadMs"], 2) + " ms a frame, process " + Number(cpu["processPercent"]) +
            " %, system " + Number(cpu["systemPercent"]) + " %" +
        "\ngpu     " + (gpu["frameMs"].IsNumber() ? Number(gpu["frameMs"], 2) + " ms a frame" : std::string("no timings")) + ", " +
            size(gpu["memoryUsedBytes"]) + " used" +
        "\nmemory  editor " + size(memory["processBytes"]) + ", system " + size(memory["usedBytes"]) + " of " + size(memory["totalBytes"]) +
        "\ndraws   " + Number(figures["render"]["draws"], 0) + " in the last frame, " + Number(figures["render"]["spriteBatches"], 0) +
            " sprite batches of " + Number(figures["render"]["spritesInBatches"], 0) + " sprites" +
            (figures["render"]["particlesBetweenSprites"].AsDouble() > 0
                ? ", particles drawn between sprites " + Number(figures["render"]["particlesBetweenSprites"], 0) + " times" : "");
}

CommandOutcome StartRecording(EditorCommandContext& context, const CommandArguments&)
{
    auto* view = FindView(context);
    if (!view) return CommandResult::Failure(NoView);
    if (view->IsRecording()) return CommandResult::Failure("Already recording to " + view->GetRecordingPath() + ".");
    view->StartRecording();
    if (!view->IsRecording()) return CommandResult::Failure(view->GetRecordingError());
    JsonValue data = JsonValue::MakeObject();
    data.Set("path", JsonValue(view->GetRecordingPath()));
    context.Log(ProjectCommandContext::LogLevel::Info, "[Performance] Recording to " + view->GetRecordingPath());
    return CommandResult::Success("Recording to " + view->GetRecordingPath(), std::move(data));
}

CommandOutcome StopRecording(EditorCommandContext& context, const CommandArguments&)
{
    auto* view = FindView(context);
    if (!view) return CommandResult::Failure(NoView);
    if (!view->IsRecording()) return CommandResult::Failure("Nothing is being recorded.");
    view->StopRecording();
    JsonValue data = JsonValue::MakeObject();
    data.Set("path", JsonValue(view->GetRecordingPath()));
    context.Log(ProjectCommandContext::LogLevel::Info, "[Performance] Saved " + view->GetRecordingPath());
    return CommandResult::Success("Saved " + view->GetRecordingPath(), std::move(data));
}

CommandOutcome Status(EditorCommandContext& context, const CommandArguments&)
{
    const auto* view = FindView(context, false);
    const bool recording = view && view->IsRecording();
    const std::string path = view ? view->GetRecordingPath() : std::string();
    JsonValue data = JsonValue::MakeObject();
    data.Set("recording", JsonValue(recording));
    data.Set("path", JsonValue(path));
    return CommandResult::Success(recording ? "Recording to " + path
        : path.empty() ? "Not recording." : "Not recording. Last: " + path, std::move(data));
}

// Measures for a while: the panel's counters run meanwhile, as if it were open.
struct Measurement
{
    EditorCommandContext& context;
    std::chrono::steady_clock::time_point begin;
    double seconds, warmup;
    bool counting = false, needsPlay = false, stopAfter = false;

    Measurement(EditorCommandContext& owner, double duration, double before)
        : context(owner), begin(std::chrono::steady_clock::now()), seconds(duration), warmup(before)
    { if (auto* view = FindView(context)) view->SetSampling(true); }
    Measurement(const Measurement&) = delete;
    Measurement& operator=(const Measurement&) = delete;
    ~Measurement()
    {
        if (auto* view = FindView(context)) view->SetSampling(false);
        if (stopAfter) context.build.Stop();
    }

    std::optional<CommandResult> Poll()
    {
        auto* view = FindView(context);
        if (!view) return CommandResult::Failure("The Performance panel was closed.");
        if (needsPlay && !IsPlaying(context)) return CommandResult::Failure("Play mode ended before the measurement did.");
        // An idle editor draws nothing; measure it drawing.
        context.CommandsActive();
        const double passed = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
        if (passed < warmup) return std::nullopt;
        if (!counting) { counting = true; view->ResetFrameStatistics(); return std::nullopt; }
        if (passed < warmup + seconds) return std::nullopt;
        JsonValue figures = view->GetFigures();
        figures.Set("scene", JsonValue(context.state.GetCurrentScenePath()));
        figures.Set("renderer", JsonValue(context.rendererName));
        figures.Set("playing", JsonValue(IsPlaying(context)));
        const JsonValue& result = figures;
        if (!result["frame"]["count"].AsInt()) return CommandResult::Failure("No frame was drawn in that time.");
        std::string text = Describe(result);
        return CommandResult::Success(std::move(text), std::move(figures));
    }
};

CommandOutcome Measure(std::shared_ptr<Measurement> measurement)
{
    return CommandOutcome::Poll([measurement = std::move(measurement)] { return measurement->Poll(); });
}

CommandOutcome Stats(EditorCommandContext& context, const CommandArguments& arguments)
{
    if (!FindView(context)) return CommandResult::Failure(NoView);
    // The system counters are read every half second, twice for a difference.
    return Measure(std::make_shared<Measurement>(context, std::clamp(arguments.Number("seconds", 2.), 1., 600.), 0.));
}

CommandOutcome Benchmark(EditorCommandContext& context, const CommandArguments& arguments)
{
    if (!FindView(context)) return CommandResult::Failure(NoView);
    if (context.state.IsSceneLoadPending()) return CommandResult::Failure("A scene is still loading. 'engine wait' waits for it.");
    if (!context.state.GetScene()) return CommandResult::Failure("No scene is open.");
    if (context.build.IsBuilding()) return CommandResult::Failure("The game is building. 'engine wait' waits for it.");
    const double seconds = std::clamp(arguments.Number("seconds", 10.), 1., 600.);
    const double warmup = std::clamp(arguments.Number("warmup", 5.), 0., 600.);
    if (arguments.Flag("edit-mode")) return Measure(std::make_shared<Measurement>(context, seconds, warmup));
    const bool started = !IsPlaying(context);
    if (started) context.build.PlayInEditor();
    auto measurement = std::make_shared<std::shared_ptr<Measurement>>();
    return CommandOutcome::Poll([&context, measurement, seconds, warmup, started]() -> std::optional<CommandResult>
    {
        if (!*measurement)
        {
            const PlayState play = context.build.GetPlayState();
            if (play != PlayState::Playing) return CommandResult::Failure("Play mode did not start.");
            if (!context.game || !context.game()) return std::nullopt;
            *measurement = std::make_shared<Measurement>(context, seconds, warmup);
            (*measurement)->needsPlay = true;
            (*measurement)->stopAfter = started;
        }
        return (*measurement)->Poll();
    });
}
}

void RegisterPerformanceCommands()
{
    Command command;
    command.name = "perf.start";
    command.help = "Starts a performance recording (the Performance panel's), a .jsonl file in .local/performance-logs.";
    command.changesData = true;
    RegisterEditorCommand(command, StartRecording);

    command = {};
    command.name = "perf.stop";
    command.help = "Ends the performance recording and says where it is.";
    command.changesData = true;
    RegisterEditorCommand(command, StopRecording);

    command = {};
    command.name = "perf.status";
    command.help = "Whether a performance recording runs, and its file.";
    RegisterEditorCommand(command, Status);

    command = {};
    command.name = "perf.stats";
    command.help = "Measures frame time, CPU, GPU and memory for a moment, as the editor is now.";
    command.arguments = { { "seconds", ArgumentType::Number, "how long (default 2)" } };
    command.examples = { "perf stats --json" };
    command.needsWindow = true;
    RegisterEditorCommand(command, Stats);

    command = {};
    command.name = "perf.benchmark";
    command.help = "Plays the open scene and measures it, then stops Play mode if it started it.";
    command.arguments = {
        { "seconds", ArgumentType::Number, "how long to measure (default 10)" },
        { "warmup", ArgumentType::Number, "seconds before that (default 5); a streamed world needs more" },
        { "edit-mode", ArgumentType::Boolean, "without Play mode" } };
    command.examples = { "perf benchmark --seconds 20 --json", "--headless=Assets/Scenes/Showcases/lighting_showcase.scene perf benchmark" };
    command.changesData = command.needsWindow = true;
    RegisterEditorCommand(command, Benchmark);
}
}
