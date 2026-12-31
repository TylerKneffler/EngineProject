#include "pch.h"
#include "Core/Platform/WinApi.h"
#include <Xinput.h>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include "Editor/Commands/EditorCommandContext.h"
#include "Editor/Commands/EditorCommandScene.h"
#include "Core/Components/Physics2D/CharacterController2D.h"
#include "Core/Components/Physics2D/RigidBody2D.h"
#include "Core/Components/Sprite/SpriteAnimator.h"
#include "Core/Scene/Object.h"
#include "Core/Serialization/Json.h"
#include <cmath>
#include <filesystem>
#include <fstream>
#include <cstring>
#include <memory>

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
    if (arguments.Has("pointer-to"))
    {
        const std::string pointer = arguments.String("pointer-to");
        char extra = 0;
        if (sscanf_s(pointer.c_str(), "%f,%f%c", &press.pointerToX, &press.pointerToY, &extra, 1u) != 2)
        { error = "--pointer-to needs two numbers from 0 to 1, such as 0.5,0.25."; return false; }
        if (!press.hasPointer) { error = "--pointer-to needs --pointer, where the pointer starts."; return false; }
        press.hasPointerTo = true;
    }
    if (arguments.Flag("click")) press.keys.push_back(VK_LBUTTON);
    // --pad A,RT,LeftX=-0.5: controller 1's buttons (held) and axes.
    if (arguments.Has("pad"))
    {
        press.hasPad = true;
        press.pad.connected = true;
        const std::string text = arguments.String("pad");
        static const std::pair<const char*, WORD> Buttons[] = { { "A", XINPUT_GAMEPAD_A }, { "B", XINPUT_GAMEPAD_B },
            { "X", XINPUT_GAMEPAD_X }, { "Y", XINPUT_GAMEPAD_Y }, { "LB", XINPUT_GAMEPAD_LEFT_SHOULDER },
            { "RB", XINPUT_GAMEPAD_RIGHT_SHOULDER }, { "BACK", XINPUT_GAMEPAD_BACK }, { "START", XINPUT_GAMEPAD_START },
            { "LS", XINPUT_GAMEPAD_LEFT_THUMB }, { "RS", XINPUT_GAMEPAD_RIGHT_THUMB }, { "DPADUP", XINPUT_GAMEPAD_DPAD_UP },
            { "DPADDOWN", XINPUT_GAMEPAD_DPAD_DOWN }, { "DPADLEFT", XINPUT_GAMEPAD_DPAD_LEFT },
            { "DPADRIGHT", XINPUT_GAMEPAD_DPAD_RIGHT } };
        for (size_t begin = 0; begin <= text.size();)
        {
            const size_t end = std::min(text.find(',', begin), text.size());
            std::string part = text.substr(begin, end - begin);
            begin = end + 1;
            if (part.empty()) continue;
            const size_t equals = part.find('=');
            std::string name = part.substr(0, equals);
            for (char& c : name) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            const float amount = equals == std::string::npos ? 1.f : std::strtof(part.c_str() + equals + 1, nullptr);
            float* axis = name == "LEFTX" ? &press.pad.leftX : name == "LEFTY" ? &press.pad.leftY : name == "RIGHTX" ? &press.pad.rightX
                : name == "RIGHTY" ? &press.pad.rightY : name == "LT" ? &press.pad.leftTrigger : name == "RT" ? &press.pad.rightTrigger : nullptr;
            if (axis) { *axis = std::clamp(amount, -1.f, 1.f); continue; }
            const auto found = std::find_if(std::begin(Buttons), std::end(Buttons), [&](const auto& button) { return name == button.first; });
            if (found == std::end(Buttons))
            { error = "Unknown controller part '" + part + "'. Examples: A, B, X, Y, LB, RB, Start, DpadUp, LeftX=-1, RT."; return false; }
            press.pad.buttons |= found->second;
        }
    }
    press.wheel = static_cast<float>(arguments.Number("wheel", 0.));
    if (arguments.Has("touch"))
    {
        const std::string touch = arguments.String("touch");
        char extra = 0;
        if (sscanf_s(touch.c_str(), "%f,%f%c", &press.touchX, &press.touchY, &extra, 1u) != 2)
        { error = "--touch needs two numbers from 0 to 1, such as 0.5,0.5."; return false; }
        press.hasTouch = true;
    }
    given = !press.keys.empty() || press.mouseX || press.mouseY || press.hasPointer || press.hasPad || press.wheel != 0.f ||
        press.hasTouch;
    return true;
}

// What `play step --until` and `--trace` read of an object each frame.
struct Watched
{
    std::string name;
    Engine::Core::Object* object = nullptr;
};

bool ReadField(Engine::Core::Object& object, const std::string& field, double& number, std::string& text)
{
    const glm::vec3 position = object.transform.GetWorldPosition();
    text.clear();
    if (field == "x") { number = position.x; return true; }
    if (field == "y") { number = position.y; return true; }
    if (field == "vx" || field == "vy")
    {
        const auto* body = object.GetComponent<Engine::Components::RigidBody2D>();
        if (!body) return false;
        number = field == "vx" ? body->GetVelocity().x : body->GetVelocity().y;
        return true;
    }
    if (field == "grounded")
    {
        const auto* controller = object.GetComponent<Engine::Components::CharacterController2D>();
        if (!controller) return false;
        number = controller->IsGrounded() ? 1. : 0.;
        return true;
    }
    if (field == "state")
    {
        const auto* animator = object.GetComponent<Engine::Components::SpriteAnimator>();
        if (!animator) return false;
        text = animator->GetState();
        return true;
    }
    return false;
}

// "Player.x > 18 & Player.grounded" or "Player.state == Fall": each part object.field op value; a bare part is
// "is above 0". Fields: x y (world position), vx vy (RigidBody2D), grounded (CharacterController2D), state
// (SpriteAnimator, == or != a name).
struct Condition { std::string object, field, op, text; double value = 0.; };

bool ParseUntil(const std::string& source, std::vector<Condition>& conditions, std::string& error)
{
    static const char* const Operators[] = { ">=", "<=", "==", "!=", ">", "<" };
    size_t begin = 0;
    while (begin <= source.size())
    {
        const size_t end = std::min(source.find('&', begin), source.size());
        std::string part = source.substr(begin, end - begin);
        begin = end + 1;
        const auto trim = [](std::string text)
        {
            const size_t first = text.find_first_not_of(' ');
            if (first == std::string::npos) return std::string();
            return text.substr(first, text.find_last_not_of(' ') - first + 1);
        };
        part = trim(part);
        if (part.empty()) continue;
        Condition condition;
        std::string left = part;
        for (const char* op : Operators)
            if (const size_t at = part.find(op); at != std::string::npos)
            {
                left = trim(part.substr(0, at));
                condition.op = op;
                condition.text = trim(part.substr(at + std::strlen(op)));
                char* stop = nullptr;
                condition.value = std::strtod(condition.text.c_str(), &stop);
                break;
            }
        if (condition.op.empty()) condition.op = "is";
        const size_t dot = left.rfind('.');
        if (dot == std::string::npos || dot == 0 || dot + 1 == left.size())
        { error = "--until parts are object.field op value, such as Player.x > 18: '" + part + "'."; return false; }
        condition.object = left.substr(0, dot);
        condition.field = left.substr(dot + 1);
        conditions.push_back(condition);
    }
    if (conditions.empty()) { error = "--until is empty."; return false; }
    return true;
}

bool Holds(const Condition& condition, Engine::Core::Object& object)
{
    double number = 0.;
    std::string text;
    if (!ReadField(object, condition.field, number, text)) return false;
    if (condition.field == "state")
        return condition.op == "!=" ? text != condition.text : text == condition.text;
    if (condition.op == "is") return number > 0.;
    if (condition.op == ">") return number > condition.value;
    if (condition.op == "<") return number < condition.value;
    if (condition.op == ">=") return number >= condition.value;
    if (condition.op == "<=") return number <= condition.value;
    if (condition.op == "==") return std::abs(number - condition.value) < 1e-6;
    return std::abs(number - condition.value) >= 1e-6;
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
    // --until and --trace: checked and written after every frame, inside the editor.
    struct Watch
    {
        std::vector<Condition> until;
        std::vector<Watched> objects;
        std::unique_ptr<std::ofstream> trace;
        std::string tracePath;
        int frame = 0;
        bool held = false;
        std::string heldText;
    };
    auto watch = std::make_shared<Watch>();
    if (arguments.Has("until") && !ParseUntil(arguments.String("until"), watch->until, error))
        return CommandResult::Failure(error, UsageError);
    std::vector<std::string> names;
    for (const Condition& condition : watch->until)
        if (std::find(names.begin(), names.end(), condition.object) == names.end()) names.push_back(condition.object);
    if (arguments.Has("watch"))
    {
        const std::string list = arguments.String("watch");
        for (size_t begin = 0; begin <= list.size();)
        {
            const size_t end = std::min(list.find(',', begin), list.size());
            const std::string name = list.substr(begin, end - begin);
            begin = end + 1;
            if (!name.empty() && std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
        }
    }
    if (arguments.Has("trace"))
    {
        if (names.empty()) return CommandResult::Failure("--trace needs objects: --watch Player,Camera (or the ones --until names).", UsageError);
        watch->tracePath = arguments.String("trace");
        watch->trace = std::make_unique<std::ofstream>(std::filesystem::u8path(watch->tracePath), std::ios::app);
        if (!*watch->trace) return CommandResult::Failure("Cannot write " + watch->tracePath + ".");
    }
    if (!names.empty())
    {
        Engine::Scene::Scene* scene = CommandScene(context, error);
        if (!scene) return CommandResult::Failure(error);
        for (const std::string& name : names)
        {
            Engine::Core::Object* object = FindObject(*scene, name, error);
            if (!object) return CommandResult::Failure(error);
            watch->objects.push_back({ name, object });
        }
        for (const Condition& condition : watch->until)
        {
            double number = 0.;
            std::string text;
            const auto found = std::find_if(watch->objects.begin(), watch->objects.end(), [&](const Watched& entry) { return entry.name == condition.object; });
            if (!ReadField(*found->object, condition.field, number, text))
                return CommandResult::Failure("--until: " + condition.object + " has no " + condition.field +
                    " (x, y; vx, vy with a RigidBody2D; grounded with a CharacterController2D; state with a SpriteAnimator).", UsageError);
        }
        context.afterStepFrame = [watch]()
        {
            ++watch->frame;
            if (watch->trace)
            {
                Engine::Serialization::JsonValue line = Engine::Serialization::JsonValue::MakeObject();
                line.Set("frame", Engine::Serialization::JsonValue(watch->frame));
                for (const Watched& entry : watch->objects)
                {
                    Engine::Serialization::JsonValue fields = Engine::Serialization::JsonValue::MakeObject();
                    for (const char* field : { "x", "y", "vx", "vy", "grounded", "state" })
                    {
                        double number = 0.;
                        std::string text;
                        if (!ReadField(*entry.object, field, number, text)) continue;
                        fields.Set(field, std::string(field) == "state" ? Engine::Serialization::JsonValue(text)
                            : Engine::Serialization::JsonValue(std::round(number * 10000.) / 10000.));
                    }
                    line.Set(entry.name, std::move(fields));
                }
                *watch->trace << Engine::Serialization::JsonWriteCompact(line) << '\n';
            }
            if (watch->until.empty()) return false;
            for (const Condition& condition : watch->until)
            {
                const auto found = std::find_if(watch->objects.begin(), watch->objects.end(),
                    [&](const Watched& entry) { return entry.name == condition.object; });
                if (!Holds(condition, *found->object)) return false;
            }
            watch->held = true;
            return true;
        };
    }
    // A frame in which the scene is held simulates nothing: let the world
    // finish loading, then count.
    if (IsWorldLoading(context) && context.build.GetPlayState() == PlayState::Paused) context.build.Resume();
    const bool realtime = arguments.Flag("realtime");
    return CommandOutcome::Poll([&context, frames, seconds, given, press = std::move(press), begun = false, watch, realtime]() mutable
        -> std::optional<CommandResult>
    {
        if (!IsRunning(context))
        {
            context.afterStepFrame = nullptr;
            return CommandResult::Failure("Play mode stopped during the step.");
        }
        if (!begun)
        {
            if (IsWorldLoading(context)) return std::nullopt;
            begun = true;
            context.build.Pause();
            context.stepSeconds = static_cast<float>(seconds);
            context.stepFrames = static_cast<unsigned>(frames);
            context.stepRealtime = realtime;
            context.stepClockOwed = 0.0;
            if (given) context.input.Start(std::move(press));
            return std::nullopt;
        }
        if (context.stepFrames) return std::nullopt;
        context.afterStepFrame = nullptr;
        if (watch->trace) watch->trace->flush();
        const std::string traced = watch->trace ? " Trace: " + watch->tracePath + "." : std::string();
        if (!watch->until.empty())
        {
            std::string now;
            for (const Watched& entry : watch->objects)
            {
                double x = 0., y = 0.;
                std::string text;
                ReadField(*entry.object, "x", x, text);
                ReadField(*entry.object, "y", y, text);
                char where[96];
                std::snprintf(where, sizeof(where), "%s at %.3f,%.3f", entry.name.c_str(), x, y);
                now += (now.empty() ? "" : ", ") + std::string(where);
            }
            if (!watch->held)
                return CommandResult::Failure("--until did not hold within " + std::to_string(frames) + " frames (" + now + ")." + traced);
            return PlayResult(context, "Held after " + std::to_string(watch->frame) + " frames: " + now + ". Paused." + traced);
        }
        return PlayResult(context, "Stepped " + std::to_string(frames) + (frames == 1 ? " frame." : " frames.") + " Paused." + traced);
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
    const CommandArgument pointerTo{ "pointer-to", ArgumentType::String, "move the pointer from --pointer to here over the frames (with --click or --keys MouseRight: a drag, let go here)" };

    command = {};
    command.name = "play.step";
    command.help = "Pauses the game and simulates an exact number of frames, optionally with input. Waits first while the world loads.";
    command.arguments = {
        { "frames", ArgumentType::Integer, "how many (default 1)" },
        { "seconds", ArgumentType::Number, "the length of one frame (default 1/60)" },
        { "keys", ArgumentType::String, "keys held meanwhile: W,Shift" }, mouseX, mouseY, pointer, pointerTo, click,
        { "pad", ArgumentType::String, "controller 1 meanwhile: buttons and axes, A,RT,LeftX=-0.5" },
        { "wheel", ArgumentType::Number, "mouse wheel notches on the first frame (away from you +)" },
        { "touch", ArgumentType::String, "a finger held at x,y, 0..1 of the view from the top left" },
        { "realtime", ArgumentType::Boolean, "keep to the clock (a frame each --seconds), so it can be watched; default: as fast as it goes" },
        { "until", ArgumentType::String, "stop at the first frame this holds (then --frames is the most): Player.x > 18 & Player.grounded, Player.state == Fall" },
        { "watch", ArgumentType::String, "objects to trace besides those --until names: Player,Camera" },
        { "trace", ArgumentType::String, "append a JSON line a frame to this file: x, y, vx, vy, grounded, state of the watched objects" } };
    command.examples = { "play step", "play step --frames 60 --keys W", "play step --frames 30 --pad A,LeftX=1",
        "play step --wheel 2", "play step --frames 5 --touch 0.5,0.5",
        "play step --frames 600 --keys D --until \"Player.x > 18\" --trace run.jsonl" };
    command.changesData = command.needsWindow = true;
    RegisterEditorCommand(command, Step);

    command = {};
    command.name = "play.input";
    command.help = "Holds keys or moves the mouse in the running game, whatever window has focus.";
    command.arguments = {
        { "keys", ArgumentType::String, "W, Space, Shift, Up, F5, MouseLeft, ...", false, true, true },
        { "frames", ArgumentType::Integer, "how many game frames (default 1)" }, mouseX, mouseY, pointer, pointerTo, click };
    command.examples = { "play input W Shift --frames 120", "play input --mouse-x 20 --frames 30",
        "play input --pointer 0.5,0.6 --click", "play input --pointer 0.3,0.5 --pointer-to 0.7,0.5 --click --frames 20" };
    command.changesData = command.needsWindow = true;
    RegisterEditorCommand(command, Input);
}
}
