#include "pch.h"
#include "Editor/Commands/EditorCommandContext.h"

#include "Core/Runtime/Game.h"
#include "Core/Scene/Scene.h"
#include "Editor/Core/View/Views/GameView.h"
#include "Editor/GameBuildManager.h"
#include "Editor/State/EditorState.h"

#include <algorithm>

namespace Engine::Editor
{
using namespace Engine::Commands;

namespace
{
constexpr int MaximumTicks = 100000;

bool IsRunning(const EditorCommandContext& context)
{
    const PlayState play = context.build.GetPlayState();
    return play == PlayState::Playing || play == PlayState::Paused;
}

// Scripts and physics hold still while the world loads
// (SceneSettings::waitForWorldBeforePlay), by the clock, not by frames.
bool IsWorldLoading(const EditorCommandContext& context)
{
    auto* game = context.game ? context.game() : nullptr;
    return game && game->GetScene().ScriptsHeld();
}

CommandResult PlayResult(EditorCommandContext& context, const std::string& text)
{
    JsonValue data = JsonValue::MakeObject();
    Engine::Runtime::Game* game = context.game ? context.game() : nullptr;
    data.Set("playing", JsonValue(context.build.GetPlayState() == PlayState::Playing));
    data.Set("paused", JsonValue(context.build.GetPlayState() == PlayState::Paused));
    data.Set("gameFrame", JsonValue(game ? static_cast<double>(game->GetFrameIndex()) : 0.));
    return CommandResult::Success(text, std::move(data));
}

CommandOutcome Start(EditorCommandContext& context, const CommandArguments&)
{
    if (context.build.IsBuilding()) return CommandResult::Failure("The game is building. 'engine wait' waits for it.");
    if (context.state.IsSceneLoadPending()) return CommandResult::Failure("A scene is still loading. 'engine wait' waits for it.");
    if (context.build.GetPlayState() == PlayState::Playing) return PlayResult(context, "Already playing.");
    if (context.build.GetPlayState() == PlayState::Paused)
    {
        context.build.Resume();
        return PlayResult(context, "Resumed.");
    }
    context.build.PlayInEditor();
    return CommandOutcome::Poll([&context]() -> std::optional<CommandResult>
    {
        if (!IsRunning(context)) return CommandResult::Failure("Play mode did not start.");
        auto* game = context.game ? context.game() : nullptr;
        // One simulated frame, so "playing" means the scene's Start has run
        // and its scripts and physics are no longer held.
        if (!game || !game->HasStarted() || !game->GetFrameIndex()) return std::nullopt;
        if (IsWorldLoading(context) && context.build.GetPlayState() == PlayState::Playing) return std::nullopt;
        return PlayResult(context, "Playing.");
    });
}

CommandOutcome Stop(EditorCommandContext& context, const CommandArguments&)
{
    if (!IsRunning(context)) return PlayResult(context, "Not playing.");
    context.input.Cancel();
    context.stepFrames = 0;
    context.build.Stop();
    return CommandOutcome::Poll([&context]() -> std::optional<CommandResult>
    {
        // The edited scene is back once the game is gone.
        if (context.game && context.game()) return std::nullopt;
        return PlayResult(context, "Stopped.");
    });
}

// The held keys, mouse movement and pointer of play.input and play.step.
bool ReadInput(EditorCommandContext& context, const CommandArguments& arguments, EditorGameInput::Press& press,
    bool& given, std::string& error)
{
    for (const auto& text : arguments.Strings("keys"))
        for (size_t begin = 0; begin <= text.size();)
        {
            const size_t end = std::min(text.find(',', begin), text.size());
            const std::string name = text.substr(begin, end - begin);
            begin = end + 1;
            if (name.empty()) continue;
            const int key = FindVirtualKey(name);
            if (!key) { error = "Unknown key '" + name + "'. Examples: W, Space, Shift, Up, F5, MouseLeft."; return false; }
            press.keys.push_back(key);
        }
    press.mouseX = arguments.Integer("mouse-x");
    press.mouseY = arguments.Integer("mouse-y");
    for (const auto& panel : context.state.GetPanels())
        if (auto* view = dynamic_cast<GameView*>(panel.get()))
        { press.viewWidth = view->GetWidth(); press.viewHeight = view->GetHeight(); break; }
    if (arguments.Has("pointer"))
    {
        const std::string pointer = arguments.String("pointer");
        char extra = 0;
        if (sscanf_s(pointer.c_str(), "%f,%f%c", &press.pointerX, &press.pointerY, &extra, 1u) != 2)
        { error = "--pointer needs two numbers from 0 to 1, such as 0.5,0.25."; return false; }
        if (!press.viewWidth || !press.viewHeight)
        { error = "--pointer needs the Game view to be open."; return false; }
        press.hasPointer = true;
    }
    if (arguments.Flag("click")) press.keys.push_back(VK_LBUTTON);
    given = !press.keys.empty() || press.mouseX || press.mouseY || press.hasPointer;
    return true;
}

CommandOutcome Step(EditorCommandContext& context, const CommandArguments& arguments)
{
    if (!IsRunning(context)) return CommandResult::Failure("Not playing. Run 'engine play start' first.");
    const int frames = arguments.Integer("frames", 1);
    const double seconds = arguments.Number("seconds", 1. / 60.);
    if (frames < 1 || frames > MaximumTicks) return CommandResult::Failure("--frames must be 1 to 100000.", UsageError);
    if (seconds <= 0. || seconds > 1.) return CommandResult::Failure("--seconds must be above 0 and at most 1.", UsageError);
    EditorGameInput::Press press;
    bool given = false;
    std::string error;
    if (!ReadInput(context, arguments, press, given, error)) return CommandResult::Failure(error, UsageError);
    press.ticks = static_cast<unsigned>(frames);
    // A frame in which the scene is held simulates nothing: let the world
    // finish loading, then count.
    if (IsWorldLoading(context) && context.build.GetPlayState() == PlayState::Paused) context.build.Resume();
    return CommandOutcome::Poll([&context, frames, seconds, given, press = std::move(press), begun = false]() mutable
        -> std::optional<CommandResult>
    {
        if (!IsRunning(context)) return CommandResult::Failure("Play mode stopped during the step.");
        if (!begun)
        {
            if (IsWorldLoading(context)) return std::nullopt;
            begun = true;
            context.build.Pause();
            context.stepSeconds = static_cast<float>(seconds);
            context.stepFrames = static_cast<unsigned>(frames);
            if (given) context.input.Start(std::move(press));
            return std::nullopt;
        }
        if (context.stepFrames) return std::nullopt;
        return PlayResult(context, "Stepped " + std::to_string(frames) + (frames == 1 ? " frame." : " frames.") + " Paused.");
    });
}

CommandOutcome Input(EditorCommandContext& context, const CommandArguments& arguments)
{
    if (context.build.GetPlayState() != PlayState::Playing)
        return CommandResult::Failure(context.build.GetPlayState() == PlayState::Paused
            ? "The game is paused. Use 'engine play step --keys ...' or 'engine play resume'."
            : "Not playing. Run 'engine play start' first.");
    if (context.input.IsActive()) return CommandResult::Failure("Other input is still being sent.");
    const int frames = arguments.Integer("frames", 1);
    if (frames < 1 || frames > MaximumTicks) return CommandResult::Failure("--frames must be 1 to 100000.", UsageError);
    EditorGameInput::Press press;
    bool given = false;
    std::string error;
    if (!ReadInput(context, arguments, press, given, error)) return CommandResult::Failure(error, UsageError);
    if (!given) return CommandResult::Failure("Name keys, --mouse-x, --mouse-y or --pointer.", UsageError);
    press.ticks = static_cast<unsigned>(frames);
    context.input.Start(std::move(press));
    return CommandOutcome::Poll([&context, frames]() -> std::optional<CommandResult>
    {
        if (context.build.GetPlayState() != PlayState::Playing)
        {
            context.input.Cancel();
            return CommandResult::Failure("The game stopped or paused before the input ended.");
        }
        if (context.input.IsActive()) return std::nullopt;
        return PlayResult(context, "Sent for " + std::to_string(frames) + (frames == 1 ? " frame." : " frames."));
    });
}
}

void RegisterPlayCommands()
{
    Command command;
    command.name = "play.start";
    command.help = "Plays the scene in the editor; resumes when paused.";
    command.aliases = { "play" };
    command.changesData = command.needsWindow = true;
    RegisterEditorCommand(command, Start);

    command = {};
    command.name = "play.pause";
    command.help = "Pauses the game.";
    command.changesData = command.needsWindow = true;
    RegisterEditorCommand(command, [](EditorCommandContext& context, const CommandArguments&) -> CommandOutcome
    {
        if (!IsRunning(context)) return CommandResult::Failure("Not playing.");
        context.build.Pause();
        return PlayResult(context, "Paused.");
    });

    command = {};
    command.name = "play.resume";
    command.help = "Continues a paused game.";
    command.changesData = command.needsWindow = true;
    RegisterEditorCommand(command, [](EditorCommandContext& context, const CommandArguments&) -> CommandOutcome
    {
        if (!IsRunning(context)) return CommandResult::Failure("Not playing.");
        context.build.Resume();
        return PlayResult(context, "Playing.");
    });

    command = {};
    command.name = "play.stop";
    command.help = "Stops the game and restores the edited scene.";
    command.changesData = command.needsWindow = true;
    RegisterEditorCommand(command, Stop);

    command = {};
    command.name = "play.toggle";
    command.help = "Play, pause or resume, as F5 does.";
    command.changesData = command.needsWindow = true;
    RegisterEditorCommand(command, [](EditorCommandContext& context, const CommandArguments& arguments) -> CommandOutcome
    {
        if (context.build.GetPlayState() != PlayState::Playing) return Start(context, arguments);
        context.build.Pause();
        return PlayResult(context, "Paused.");
    });

    const CommandArgument mouseX{ "mouse-x", ArgumentType::Integer, "mouse-look movement to the right, in mouse counts per frame" };
    const CommandArgument mouseY{ "mouse-y", ArgumentType::Integer, "mouse-look movement down, in mouse counts per frame" };
    const CommandArgument pointer{ "pointer", ArgumentType::String, "a position on the game's UI, 0..1 from the top left: 0.5,0.25" };
    const CommandArgument click{ "click", ArgumentType::Boolean, "hold the left mouse button" };

    command = {};
    command.name = "play.step";
    command.help = "Pauses the game and simulates an exact number of frames, optionally with input. Waits first while the world loads.";
    command.arguments = {
        { "frames", ArgumentType::Integer, "how many (default 1)" },
        { "seconds", ArgumentType::Number, "the length of one frame (default 1/60)" },
        { "keys", ArgumentType::String, "keys held meanwhile: W,Shift" }, mouseX, mouseY, pointer, click };
    command.examples = { "play step", "play step --frames 60 --keys W" };
    command.changesData = command.needsWindow = true;
    RegisterEditorCommand(command, Step);

    command = {};
    command.name = "play.input";
    command.help = "Holds keys or moves the mouse in the running game, whatever window has focus.";
    command.arguments = {
        { "keys", ArgumentType::String, "W, Space, Shift, Up, F5, MouseLeft, ...", false, true, true },
        { "frames", ArgumentType::Integer, "how many game frames (default 1)" }, mouseX, mouseY, pointer, click };
    command.examples = { "play input W Shift --frames 120", "play input --mouse-x 20 --frames 30",
        "play input --pointer 0.5,0.6 --click" };
    command.changesData = command.needsWindow = true;
    RegisterEditorCommand(command, Input);
}
}
