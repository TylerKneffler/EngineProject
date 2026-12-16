#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Core/Components/Animation/AnimationManager.h"
#include "Core/Components/Audio/AudioSource.h"
#include "Core/Components/Particles/ParticleEmitter.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/GameBuildManager.h"
#include "Editor/State/EditorState.h"
#include "Editor/State/EditorViewState.h"

#include <algorithm>

// Particles, animation and audio play in Edit mode by their inspector buttons
// (Component::GetActions); these commands press them, for one object or the scene.
namespace Engine::Editor
{
using namespace Engine::Commands;
using Engine::Components::AnimationManager;
using Engine::Components::AudioSource;
using Engine::Components::ParticleEmitter;
using Engine::Core::Component;
using Engine::Core::Object;

namespace
{
enum class Verb { Play, Pause, Restart, Stop };

bool CanPreview(const Component& component)
{
    return dynamic_cast<const ParticleEmitter*>(&component) || dynamic_cast<const AnimationManager*>(&component) ||
        dynamic_cast<const AudioSource*>(&component);
}

std::string State(const Component& component)
{
    if (const auto* emitter = dynamic_cast<const ParticleEmitter*>(&component))
        return std::string(emitter->IsEditorPreviewRunning() ? "playing" : "stopped") + ", " +
            Counted(emitter->GetParticles().size(), "particle");
    if (const auto* animation = dynamic_cast<const AnimationManager*>(&component))
        return std::string(animation->IsEditorPreviewRunning() ? "playing" : "stopped") + ", clip " +
            (animation->clip.empty() ? "(first)" : animation->clip) + " at " + NumberText(animation->time) + " s";
    const auto* audio = dynamic_cast<const AudioSource*>(&component);
    return audio && audio->IsPlaying() ? "playing" : "stopped";
}

// The components of the named object and its children. Without a name: of the
// selected object, or of the scene.
std::vector<Component*> FindPreviews(const EditorCommandContext& context, const CommandArguments& arguments,
    bool wholeScene, std::string& error)
{
    std::vector<Component*> found;
    Engine::Scene::Scene* scene = CommandScene(context, error);
    if (!scene) return found;
    const PlayState play = context.build.GetPlayState();
    if (play == PlayState::Playing || play == PlayState::Paused)
    {
        error = "Previews are for Edit mode. In Play mode use 'engine play pause' and 'engine play step'.";
        return found;
    }
    const std::function<void(Object&)> add = [&](Object& object)
    {
        for (auto* component : object.Components) if (component && CanPreview(*component)) found.push_back(component);
        for (Object* child : object.Children) add(*child);
    };
    if (arguments.Has("object"))
    {
        Object* object = FindObject(*scene, arguments.String("object"), error);
        if (object) add(*object);
        if (object && found.empty()) error = ObjectPath(*object) + " has no particles, animation or audio.";
    }
    else if (wholeScene || arguments.Flag("all"))
    {
        for (const auto& object : scene->GetObjects()) if (object && !object->Parent) add(*object);
    }
    else if (Object* selected = EditorViewState::For(*scene).selectedObject)
    {
        add(*selected);
        if (found.empty()) error = "The selected " + ObjectPath(*selected) + " has no particles, animation or audio.";
    }
    else error = "Nothing is selected. Name an object or add --all.";
    return found;
}

CommandResult Report(const std::vector<Component*>& components)
{
    std::string text;
    JsonValue previews = JsonValue::MakeArray();
    for (const Component* component : components)
    {
        const std::string object = ObjectPath(*component->Owner), name = ComponentName(*component->Owner, *component);
        JsonValue item = JsonValue::MakeObject();
        item.Set("object", JsonValue(object));
        item.Set("component", JsonValue(name));
        item.Set("state", JsonValue(State(*component)));
        previews.Push(std::move(item));
        text += object + ", " + name + ": " + State(*component) + "\n";
    }
    JsonValue data = JsonValue::MakeObject();
    data.Set("previews", std::move(previews));
    return CommandResult::Success(text.empty() ? "The scene has no particles, animation or audio." : text, std::move(data));
}

void Press(Component& component, Verb verb, std::vector<std::string>& failures)
{
    std::vector<const char*> buttons;
    if (auto* animation = dynamic_cast<AnimationManager*>(&component))
    {
        if (verb == Verb::Restart) animation->time = 0.f;
        buttons = { verb == Verb::Play || verb == Verb::Restart ? "Play Editor Preview" : "Stop Editor Preview" };
    }
    else if (dynamic_cast<ParticleEmitter*>(&component) && verb == Verb::Stop) buttons = { "Pause", "Clear" };
    else buttons = { verb == Verb::Play ? "Play" : verb == Verb::Pause ? "Pause" : verb == Verb::Restart ? "Restart" : "Stop" };
    for (const char* button : buttons)
        if (const auto result = component.RunAction(button); result.failed)
            failures.push_back(ObjectPath(*component.Owner) + ", " + component.GetTypeName() + ": " + result.message);
}

EditorCommandHandler Handler(Verb verb)
{
    return [verb](EditorCommandContext& context, const CommandArguments& arguments) -> CommandOutcome
    {
        std::string error;
        const auto components = FindPreviews(context, arguments, false, error);
        if (!error.empty()) return CommandResult::Failure(error);
        std::vector<std::string> failures;
        for (Component* component : components) Press(*component, verb, failures);
        if (!failures.empty()) return CommandResult::Failure(Joined(failures));
        return Report(components);
    };
}

CommandOutcome Step(EditorCommandContext& context, const CommandArguments& arguments)
{
    const int frames = arguments.Integer("frames", 1);
    const double seconds = arguments.Number("seconds", 1. / 60.);
    if (frames < 1 || frames > 100000) return CommandResult::Failure("--frames must be 1 to 100000.", UsageError);
    if (seconds <= 0. || seconds > 1.) return CommandResult::Failure("--seconds must be above 0 and at most 1.", UsageError);
    std::string error;
    auto components = FindPreviews(context, arguments, false, error);
    if (!error.empty()) return CommandResult::Failure(error);
    components.erase(std::remove_if(components.begin(), components.end(),
        [](const Component* component) { return dynamic_cast<const AudioSource*>(component) != nullptr; }), components.end());
    if (components.empty()) return CommandResult::Failure("Only particles and animation can be stepped.");
    const float delta = static_cast<float>(seconds);
    std::vector<std::string> failures;
    for (Component* component : components)
    {
        auto* emitter = dynamic_cast<ParticleEmitter*>(component);
        auto* animation = dynamic_cast<AnimationManager*>(component);
        // Started, then held, so that only these frames move it.
        Press(*component, Verb::Play, failures);
        for (int frame = 0; frame < frames; ++frame)
            if (emitter) emitter->Advance(delta, emitter->Owner->transform.GetWorldMatrix());
            else if (animation) animation->Tick(delta);
        Press(*component, Verb::Pause, failures);
    }
    if (!failures.empty()) return CommandResult::Failure(Joined(failures));
    return Report(components);
}
}

void RegisterPreviewCommands()
{
    const CommandArgument object{ "object", ArgumentType::String,
        "an object, with its children (default: the selected one)", false, true };
    const CommandArgument all{ "all", ArgumentType::Boolean, "every one in the scene" };

    Command command;
    command.name = "preview.list";
    command.help = "Shows which particles, animation and audio play in Edit mode.";
    command.arguments = { object };
    RegisterEditorCommand(command, [](EditorCommandContext& context, const CommandArguments& arguments) -> CommandOutcome
    {
        std::string error;
        const auto components = FindPreviews(context, arguments, true, error);
        return error.empty() ? Report(components) : CommandResult::Failure(error);
    });

    const struct { const char* name; const char* help; Verb verb; } verbs[]{
        { "preview.play", "Plays particles, animation and audio in Edit mode.", Verb::Play },
        { "preview.pause", "Holds them where they are.", Verb::Pause },
        { "preview.restart", "Plays them from the start.", Verb::Restart },
        { "preview.stop", "Stops them and removes the particles.", Verb::Stop } };
    for (const auto& verb : verbs)
    {
        command = {};
        command.name = verb.name;
        command.help = verb.help;
        command.arguments = { object, all };
        command.changesData = true;
        RegisterEditorCommand(command, Handler(verb.verb));
    }

    command = {};
    command.name = "preview.step";
    command.help = "Advances particles and animation an exact number of frames and holds them there.";
    command.arguments = { object, all,
        { "frames", ArgumentType::Integer, "how many (default 1)" },
        { "seconds", ArgumentType::Number, "the length of one frame (default 1/60)" } };
    command.examples = { "preview step Campfire --frames 120", "preview step --all --frames 30" };
    command.changesData = true;
    RegisterEditorCommand(command, Step);
}
}
