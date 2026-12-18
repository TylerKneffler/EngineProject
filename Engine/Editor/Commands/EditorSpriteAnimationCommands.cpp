#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Core/Components/Sprite/SpriteAnimationManager.h"
#include "Core/Components/Sprite/SpriteAnimator.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/State/EditorState.h"

#include <cstdio>
#include <cstdlib>

// `sprite status|play|stop`: an object's sprite animation (SpriteAnimationManager) in play.
namespace Engine::Editor
{
using namespace Engine::Commands;
using Engine::Components::SpriteAnimationManager;
using Engine::Core::Object;

namespace
{
SpriteAnimationManager* Animation(EditorCommandContext& context, const CommandArguments& arguments, Object*& object,
    std::string& error)
{
    Engine::Scene::Scene* scene = CommandScene(context, error);
    object = scene ? FindObject(*scene, arguments.String("object"), error) : nullptr;
    if (!object) return nullptr;
    auto* animation = object->GetComponent<SpriteAnimationManager>();
    if (!animation) error = ObjectPath(*object) + " has no SpriteAnimationManager.";
    return animation;
}

CommandOutcome Status(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::string error;
    Object* object = nullptr;
    SpriteAnimationManager* animation = Animation(context, arguments, object, error);
    if (!animation) return CommandResult::Failure(error);
    char speed[32];
    std::snprintf(speed, sizeof(speed), "%g", animation->speed);
    std::string text = ObjectPath(*object) + ": " + (animation->GetClipName().empty() ? "(no clip)" : animation->GetClipName()) +
        ", frame " + std::to_string(animation->frame) + " of " + std::to_string(animation->GetFrameCount()) + ", " +
        (animation->playing ? "playing" : animation->IsFinished() ? "finished" : "stopped") + ", " +
        (animation->Loops() ? "loops" : "plays once") + " (" + animation->loopMode + "), speed " + speed + "\n";
    std::string clips;
    for (const std::string& name : animation->GetClipNames()) clips += (clips.empty() ? "" : ", ") + name;
    text += "  clips: " + (clips.empty() ? std::string("(none loaded)") : clips) + "\n";
    JsonValue data = JsonValue::MakeObject();
    data.Set("clip", JsonValue(animation->GetClipName()));
    data.Set("frame", JsonValue(animation->frame));
    data.Set("frames", JsonValue(animation->GetFrameCount()));
    data.Set("playing", JsonValue(animation->playing));
    data.Set("finished", JsonValue(animation->IsFinished()));
    data.Set("loops", JsonValue(animation->Loops()));
    JsonValue events = JsonValue::MakeArray();
    if (!animation->RecentEvents().empty()) text += "  recent events:\n";
    for (const std::string& event : animation->RecentEvents())
    {
        text += "    " + event + "\n";
        events.Push(JsonValue(event));
    }
    data.Set("events", std::move(events));
    return CommandResult::Success(text, std::move(data));
}

CommandOutcome PlayClip(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::string error;
    Object* object = nullptr;
    SpriteAnimationManager* animation = Animation(context, arguments, object, error);
    if (!animation) return CommandResult::Failure(error);
    const std::string clip = arguments.String("clip");
    if (!animation->Play(clip))
    {
        std::string clips;
        for (const std::string& name : animation->GetClipNames()) clips += (clips.empty() ? "" : ", ") + name;
        return CommandResult::Failure(ObjectPath(*object) + ": no animation '" + clip + "' in its sheet. It has: " +
            (clips.empty() ? std::string("(none loaded)") : clips) + ".");
    }
    const std::string text = ObjectPath(*object) + " plays " + animation->GetClipName() + " from frame 0";
    if (ConsoleView* console = context.state.GetConsole()) console->AddLog(ConsoleView::Level::Info, "[Sprite] " + text);
    return CommandResult::Success(text);
}

CommandOutcome StopClip(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::string error;
    Object* object = nullptr;
    SpriteAnimationManager* animation = Animation(context, arguments, object, error);
    if (!animation) return CommandResult::Failure(error);
    animation->Stop();
    return CommandResult::Success(ObjectPath(*object) + " stopped at frame " + std::to_string(animation->frame));
}

Engine::Components::SpriteAnimator* Animator(EditorCommandContext& context, const CommandArguments& arguments, Object*& object,
    std::string& error)
{
    Engine::Scene::Scene* scene = CommandScene(context, error);
    object = scene ? FindObject(*scene, arguments.String("object"), error) : nullptr;
    if (!object) return nullptr;
    auto* animator = object->GetComponent<Engine::Components::SpriteAnimator>();
    if (!animator) error = ObjectPath(*object) + " has no SpriteAnimator.";
    return animator;
}

CommandOutcome AnimatorStatus(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::string error;
    Object* object = nullptr;
    auto* animator = Animator(context, arguments, object, error);
    if (!animator) return CommandResult::Failure(error);
    const auto& problems = animator->GetProblems();
    std::string text = ObjectPath(*object) + ": state " + (animator->GetState().empty() ? "(none until play)" : animator->GetState()) +
        ", " + std::to_string(animator->GetTransitionCount()) + " transitions\n";
    const std::string parameters = animator->DescribeParameters();
    if (!parameters.empty()) text += "  parameters: " + parameters + "\n";
    for (const std::string& problem : problems) text += "  problem: " + problem + "\n";
    JsonValue data = JsonValue::MakeObject();
    data.Set("state", JsonValue(animator->GetState()));
    JsonValue recent = JsonValue::MakeArray();
    if (!animator->RecentTransitions().empty()) text += "  recent:\n";
    for (const std::string& entry : animator->RecentTransitions())
    {
        text += "    " + entry + "\n";
        recent.Push(JsonValue(entry));
    }
    data.Set("recent", std::move(recent));
    data.Set("problems", JsonValue(static_cast<int>(problems.size())));
    return CommandResult::Success(text, std::move(data));
}

CommandOutcome SetParameter(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::string error;
    Object* object = nullptr;
    auto* animator = Animator(context, arguments, object, error);
    if (!animator) return CommandResult::Failure(error);
    const std::string name = arguments.String("parameter");
    if (arguments.Flag("trigger"))
    {
        animator->SetTrigger(name);
        return CommandResult::Success(ObjectPath(*object) + ": trigger " + name + " set");
    }
    if (!arguments.Has("value")) return CommandResult::Failure("Give a value (a number, true or false) or --trigger.", UsageError);
    const std::string value = arguments.String("value");
    float number = 0.f;
    if (value == "true" || value == "false") number = value == "true" ? 1.f : 0.f;
    else
    {
        char* end = nullptr;
        number = std::strtof(value.c_str(), &end);
        if (value.empty() || *end) return CommandResult::Failure("'" + value + "' is not a number, true or false.", UsageError);
    }
    animator->SetFloat(name, number);
    return CommandResult::Success(ObjectPath(*object) + ": " + name + " = " + value);
}
}

void RegisterSpriteAnimationCommands()
{
    Command command;
    command.name = "sprite.status";
    command.help = "An object's sprite animation: clip, frame, playing or finished, looping, speed, its sheet's clips, and "
        "the last frame events and finishes sent to its scripts.";
    command.arguments = { { "object", ArgumentType::String, "the object", true, true } };
    command.examples = { "sprite status Hero" };
    RegisterEditorCommand(command, Status);

    command = {};
    command.name = "sprite.play";
    command.help = "Plays a sheet animation on the object from its first frame (as SpriteAnimationManager::Play); without "
        "a clip, the current one again. In play this is live; outside play it sets the object's clip.";
    command.arguments = { { "object", ArgumentType::String, "the object", true, true },
        { "clip", ArgumentType::String, "the sheet animation", false, true } };
    command.examples = { "sprite play Hero Run", "sprite play Hero" };
    RegisterEditorCommand(command, PlayClip);

    command = {};
    command.name = "sprite.stop";
    command.help = "Stops the object's sprite animation where it is.";
    command.arguments = { { "object", ArgumentType::String, "the object", true, true } };
    command.examples = { "sprite stop Hero" };
    RegisterEditorCommand(command, StopClip);

    command = {};
    command.name = "sprite.animator";
    command.help = "An object's SpriteAnimator: its state, parameters (scripts' and the object's: vx, vy, speed, grounded, "
        "facing), what in States and Transitions could not be read, and the last transitions with their reasons.";
    command.arguments = { { "object", ArgumentType::String, "the object", true, true } };
    command.examples = { "sprite animator Hero" };
    RegisterEditorCommand(command, AnimatorStatus);

    command = {};
    command.name = "sprite.param";
    command.help = "Sets a SpriteAnimator parameter as a script would (SetFloat, SetBool) or fires a trigger (SetTrigger).";
    command.arguments = { { "object", ArgumentType::String, "the object", true, true },
        { "parameter", ArgumentType::String, "the parameter", true, true },
        { "value", ArgumentType::String, "a number, true or false", false, true },
        { "trigger", ArgumentType::Boolean, "fire it as a trigger, used up by the transition it starts" } };
    command.examples = { "sprite param Hero hurt --trigger", "sprite param Hero armed true" };
    RegisterEditorCommand(command, SetParameter);
}
}
