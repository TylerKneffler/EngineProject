#include "pch.h"
#include "Editor/Commands/EditorCommandAnimation.h"

#include "Core/Components/Animation/AnimationManager.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Components/Animation/RigConstraints.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Core/Animation/AnimationDocumentAccess.h"
#include "Editor/Core/Animation/AnimationTimelineVisuals.h"
#include "Editor/Core/View/Views/AnimationView.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/GameBuildManager.h"

#include <algorithm>
#include <cmath>
#include <filesystem>

// The Animation Editor's documents, clips, timeline layers, masks and rig
// constraints. Keys and poses: EditorAnimationKeyCommands.cpp.
namespace Engine::Editor
{
using namespace Engine::Commands;
using Engine::Core::Object;
namespace fs = std::filesystem;

namespace
{
constexpr uint64_t OpenLimit = 1200;    // frames

// "2.5 s"
std::string Seconds(double value) { return NumberText(std::round(value * 1e4) / 1e4) + " s"; }

std::string Summary(const AnimationEditing& target)
{
    const JsonValue data = target.Describe();
    std::string text = AnimationEditing::Title(*target.document) + (target.document->dirty ? " (unsaved)" : "") + "\nrig " + target.track->name;
    if (target.document->tracks.size() > 1)
    {
        std::vector<std::string> rigs;
        for (size_t index = 0; index < target.document->tracks.size(); ++index)
            rigs.push_back(std::to_string(index + 1) + " " + target.document->tracks[index].name);
        text += " (of " + Joined(rigs) + ")";
    }
    text += ", playhead " + Seconds(target.document->playheadSeconds) + (target.document->playing ? ", playing" : "");
    const JsonValue& clips = data["clips"];
    for (size_t index = 0; index < clips.ArraySize(); ++index)
    {
        const JsonValue& clip = clips.ArrayAt(index);
        const std::string timeline = clip["timeline"].AsString();
        text += "\n" + std::to_string(index + 1) + "  " + clip["name"].AsString() + "  " + ValueText(clip["length"]) + " s, " +
            Counted(static_cast<size_t>(clip["channels"].AsInt()), "channel") + (clip["loop"].AsBool() ? ", loops" : "");
        if (timeline != "no")
            text += ", " + timeline + " from " + ValueText(clip["start"]) + " s, weight " + ValueText(clip["weight"]) +
                (clip["enabled"].AsBool() ? "" : ", off") + (clip["additive"].AsBool() ? ", additive" : "") +
                (clip["mask"].ArraySize() ? ", " + Counted(clip["mask"].ArraySize(), "bone") + " only" : "");
        if (clip["editing"].AsBool()) text += "  (editing)";
    }
    if (!clips.ArraySize()) text += "\nNo clips. 'engine animation clip-create' makes one, 'engine animation clip-add <file>' adds one.";
    if (!target.document->error.empty()) text += "\n" + target.document->error;
    return text;
}

// ---- Documents -----------------------------------------------------------------

// What 'animation open' was asked for, recognised again once it is open.
struct Wanted
{
    std::string path;               // a prefab or animation asset
    const Object* object = nullptr; // or an object; compared, never read, after the first frame
    std::vector<const Object*> chain;   // the object and its parents

    bool ShownBy(const AnimationEditing::Document& document) const
    {
        if (object) return std::find(chain.begin(), chain.end(), document.sourceObject) != chain.end();
        const std::string shown = document.standaloneAssetPath.empty() ? document.path : document.standaloneAssetPath;
        return !document.sourceObject && AnimationDocumentAccess::AnimationIdentity(shown) == AnimationDocumentAccess::AnimationIdentity(path);
    }
};

CommandOutcome Open(EditorCommandContext& context, const CommandArguments& arguments)
{
    const PlayState play = context.build.GetPlayState();
    if (play != PlayState::Stopped && play != PlayState::BuildFailed) return CommandResult::Failure("Stop Play mode first.");
    EditorState& state = context.state;
    const std::string what = arguments.String("what");
    const std::string ending = Lower(fs::path(what).extension().string());
    const bool animation = ending == ".anim" || ending == ".animation" || ending == ".animpack";
    std::string error;
    Wanted wanted;
    if (animation || ending == ".prefab")
    {
        wanted.path = ResolveAsset(context, what, arguments.callerDirectory, error);
        if (wanted.path.empty()) return CommandResult::Failure(error);
    }
    else
    {
        // While an animation editor has focus, the active scene is its preview.
        Engine::Scene::Scene* scene = CommandScene(context, error);
        if (const auto* focused = AnimationEditing::Focused(state); scene && focused && focused->poseScene.get() == scene)
            scene = state.GetScene();
        Object* object = scene ? FindObject(*scene, what, error) : nullptr;
        if (!object) return CommandResult::Failure(scene ? error + "\nA prefab, .anim or .animpack is named with its ending." : error);
        wanted.object = object;
        for (const Object* parent = object; parent; parent = parent->Parent) wanted.chain.push_back(parent);
    }
    AnimationEditing::OpenError(state).clear();
    if (wanted.object) state.QueueAnimationObjectOpen(const_cast<Object*>(wanted.object));
    else if (animation) state.QueueAnimationAssetOpen(wanted.path);
    else state.QueueAnimationDocumentOpen(wanted.path, static_cast<size_t>(-1));
    const uint64_t start = context.frame;
    return CommandOutcome::Poll([&context, arguments, wanted, start]() -> std::optional<CommandResult>
    {
        if (AnimationEditing::IsOpening(context.state) && context.frame - start < OpenLimit) return std::nullopt;
        const std::string reason = AnimationEditing::OpenError(context.state);
        if (!reason.empty()) return CommandResult::Failure(reason);
        const auto* shown = AnimationEditing::Focused(context.state);
        if (!shown || !wanted.ShownBy(*shown))
            return CommandResult::Failure("The animation did not open" + std::string(wanted.object
                ? ": the object needs a skeleton with a model." : ". 'engine problems' may say why."));
        AnimationEditing target(context, arguments);
        const int clip = target.Ok() ? arguments.Has("clip") ? target.FindClip(arguments.String("clip")) : -1 : -1;
        if (!target.Ok()) return CommandResult::Failure("Opened, but: " + target.error);
        target.Begin(clip);
        return CommandResult::Success(Summary(target), target.Describe());
    });
}

CommandOutcome Get(EditorCommandContext& context, const CommandArguments& arguments)
{
    const AnimationEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    return CommandResult::Success(Summary(target), target.Describe());
}

CommandOutcome List(EditorCommandContext& context, const CommandArguments&)
{
    std::string text;
    JsonValue list = JsonValue::MakeArray();
    int number = 0;
    for (const auto& document : AnimationEditing::Documents(context.state))
    {
        if (!document || !document->sourceManager) continue;
        const bool focused = document.get() == AnimationEditing::Focused(context.state);
        JsonValue item = JsonValue::MakeObject();
        item.Set("document", JsonValue(AnimationEditing::Title(*document)));
        item.Set("focused", JsonValue(focused));
        item.Set("unsaved", JsonValue(document->dirty));
        list.Push(std::move(item));
        text += std::to_string(++number) + "  " + AnimationEditing::Title(*document) + (document->dirty ? "  (unsaved)" : "") + (focused ? "  (focused)" : "") + "\n";
    }
    JsonValue data = JsonValue::MakeObject();
    data.Set("documents", std::move(list));
    return CommandResult::Success(text.empty() ? "No animation is open." : text, std::move(data));
}

CommandOutcome Save(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    if (!arguments.Has("pack"))
    {
        if (!target.Save()) return CommandResult::Failure(target.Reason("The animation could not be saved. 'engine problems' may say why."));
        return target.Finish(target.document->sourceObject
            ? "Applied the animations to " + target.document->sourceRoot->name + ". The scene is not saved yet: 'engine scene save'."
            : "Saved the animations.");
    }
    std::string path = arguments.String("pack");
    if (Lower(fs::path(path).extension().string()) != ".animpack") return CommandResult::Failure("--pack needs an .animpack path.", UsageError);
    path = context.ResolvePath(path, arguments.callerDirectory);
    std::error_code ignored;
    if (fs::exists(path, ignored) && !arguments.Flag("replace")) return CommandResult::Failure(path + " exists. Add --replace to overwrite it.");
    target.Begin();
    if (!target.SavePack(path)) return CommandResult::Failure(target.Reason("The pack could not be saved."));
    return target.Finish("Saved " + path + ".");
}

CommandOutcome Close(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    if (arguments.Flag("save") && !target.Save()) return CommandResult::Failure(target.Reason("The animation could not be saved."));
    if (target.document->dirty && !arguments.Flag("discard"))
        return CommandResult::Failure(AnimationEditing::Title(*target.document) + " has unsaved changes. Add --save or --discard.");
    target.document->dirty = false;
    target.document->view->SetOpen(false);
    return CommandResult::Success("Closed " + AnimationEditing::Title(*target.document) + ".");
}

CommandOutcome Select(EditorCommandContext& context, const CommandArguments& arguments)
{
    if (arguments.Has("document"))
    {
        int number = 0;
        AnimationEditing::Document* chosen = nullptr;
        for (const auto& document : AnimationEditing::Documents(context.state))
            if (document && document->sourceManager && ++number == arguments.Integer("document")) chosen = document.get();
        if (!chosen) return CommandResult::Failure("No such document. 'engine animation list' numbers them.", UsageError);
        AnimationEditing::Focus(context.state, *chosen);
    }
    AnimationEditing target(context, arguments);
    const int clip = target.Ok() && arguments.Has("clip") ? target.FindClip(arguments.String("clip")) : -1;
    if (!target.Ok()) return CommandResult::Failure(target.error);
    target.Begin(clip);
    if (arguments.Has("time")) target.SetPlayhead(static_cast<float>(arguments.Number("time")));
    return CommandResult::Success(Summary(target), target.Describe());
}

CommandOutcome Play(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const bool playing = target.document->playing;
    AnimationEditing::Focus(context.state, *target.document);
    if (arguments.String("action") == "stop") { context.state.StopAnimationPlayback(); return CommandResult::Success("Stopped, at 0 s."); }
    const bool play = arguments.String("action") != "pause";
    if (play == playing) return CommandResult::Success(play ? "Playing already." : "Not playing.");
    if (!context.state.CanToggleAnimationPlayback()) return CommandResult::Failure("No clip is being edited. 'engine animation select --clip <name>' picks one.");
    context.state.ToggleAnimationPlayback();
    return CommandResult::Success(play ? "Playing from " + Seconds(target.document->playheadSeconds) + "."
        : "Paused at " + Seconds(target.document->playheadSeconds) + ".");
}

// ---- Clips ---------------------------------------------------------------------

CommandOutcome CreateClip(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    target.Begin();
    if (!target.Create(arguments.String("name"))) return CommandResult::Failure(target.Reason("The clip could not be made."));
    const std::string name = target.Clips().back().clipName;
    return target.Finish("Made the clip " + name + ", 2 s long.", target.Describe());
}

CommandOutcome AddClip(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    std::string error;
    const std::string path = ResolveAsset(context, arguments.String("file"), arguments.callerDirectory, error);
    if (path.empty()) return CommandResult::Failure(error);
    target.Begin();
    const size_t before = target.Clips().size();
    if (!target.AddFile(path)) return CommandResult::Failure(target.Reason("Could not add " + path + "."));
    return target.Finish("Added " + Counted(target.Clips().size() - before, "clip") + " from " + path + ".", target.Describe());
}

CommandOutcome RemoveClip(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    const int clip = target.Ok() ? target.FindClip(arguments.String("clip")) : -1;
    if (clip < 0) return CommandResult::Failure(target.error);
    const std::string name = target.Clips()[static_cast<size_t>(clip)].clipName;
    target.Begin();
    target.RemoveClip(clip);
    return target.Finish("Removed " + name + " from the model. Its .anim file stays; 'engine edit undo' brings the clip back.");
}

CommandOutcome SetClip(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    const int index = target.Ok() ? target.FindClip(arguments.String("clip")) : -1;
    if (index < 0) return CommandResult::Failure(target.error);
    if (!arguments.Has("length") && !arguments.Has("loop") && !arguments.Has("rig-controls")) return CommandResult::Failure("Give --length, --loop or --rig-controls.", UsageError);
    const auto& stored = target.Clips()[static_cast<size_t>(index)];
    const double length = arguments.Number("length", stored.duration);
    const float last = AnimationTimelineVisuals::LastKeyTime(stored);
    if (!(length >= .01) || length > 3600.) return CommandResult::Failure("--length is from 0.01 to 3600 seconds.", UsageError);
    if (length < last) return CommandResult::Failure("The last key is at " + Seconds(last) + ". Move or remove the keys after --length first.");
    target.Begin(index);
    auto before = target.Clips();
    auto& clip = target.track->sourceManager->clips[static_cast<size_t>(index)];
    clip.duration = static_cast<float>(length);
    if (arguments.Has("loop")) clip.looping = arguments.Flag("loop");
    if (arguments.Has("rig-controls")) clip.movesRigControls = arguments.Flag("rig-controls");
    const std::string text = clip.clipName + " is " + Seconds(clip.duration) + (clip.looping ? " long and loops." : " long.") +
        (arguments.Has("rig-controls") ? clip.movesRigControls ? " It moves the controls of the character's own rig." : " It moves the bones themselves." : "");
    target.Record(std::move(before));
    return target.Finish(text, target.Describe());
}

// ---- The timeline's layers -------------------------------------------------------

// Named bones and everything below them, as model nodes. Empty for "all".
bool ReadMask(AnimationEditing& target, const std::vector<std::string>& names, std::vector<unsigned>& mask)
{
    mask.clear();
    if (names.size() == 1 && Lower(names.front()) == "all") return true;
    const auto& joints = target.track->poseSkeleton->ResolveJoints();
    const auto& nodes = target.track->poseSkeleton->jointNodes;
    for (const auto& name : names)
    {
        const auto bone = target.FindBone(name);
        if (!bone.joint) return false;
        for (size_t index = 0; index < joints.size() && index < nodes.size(); ++index)
            for (const Object* parent = joints[index]; parent; parent = parent->Parent)
                if (parent == bone.joint) { mask.push_back(nodes[index]); break; }
    }
    std::sort(mask.begin(), mask.end());
    mask.erase(std::unique(mask.begin(), mask.end()), mask.end());
    return true;
}

CommandOutcome SetLayer(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    if (Lower(arguments.String("clip")) == "none")
    {
        target.Begin();
        target.SetPrimary(-1);
        return target.Finish("No primary animation: the rest pose shows below the layers.", target.Describe());
    }
    const int clip = target.FindClip(arguments.String("clip"));
    if (clip < 0) return CommandResult::Failure(target.error);
    const std::string name = target.Clips()[static_cast<size_t>(clip)].clipName;
    if (arguments.Flag("remove"))
    {
        if (!target.PlacementOf(clip).onTimeline) return CommandResult::Failure(name + " is not on the timeline.");
        target.Begin();
        target.SetOnTimeline(clip, false);
        return target.Finish("Took " + name + " off the timeline.", target.Describe());
    }
    const double weight = arguments.Number("weight", 1.), start = arguments.Number("start"), speed = arguments.Number("speed", 1.);
    const int plays = arguments.Integer("plays");
    if (weight < 0. || weight > 1. || start < 0. || start > 3600. || plays < 0 || !std::isfinite(speed) || speed == 0.)
        return CommandResult::Failure("--weight is 0 to 1, --start 0 to 3600, --plays 0 or more and --speed not 0.", UsageError);
    std::vector<unsigned> mask;
    if (arguments.Has("mask") && !ReadMask(target, arguments.Strings("mask"), mask)) return CommandResult::Failure(target.error, UsageError);

    // One undo step for all of it: the undo state is read from the manager,
    // which keeps the old timeline until PlaybackChanged writes the new one.
    target.Begin();
    auto& track = *target.track;
    const bool added = !target.PlacementOf(clip).onTimeline;
    if (arguments.Flag("primary") && track.clipIndex != clip)
    {
        AnimationTimelineEditing::Remove(track, clip);
        track.clipIndex = clip;
        track.startSeconds = 0.f;
    }
    else if (added)
    {
        if (track.clipIndex < 0) track.clipIndex = clip;
        else track.stackedClips.push_back({ clip, 1.f });
    }
    const bool primary = track.clipIndex == clip;
    const auto layer = std::find_if(track.stackedClips.begin(), track.stackedClips.end(), [&](const auto& item) { return item.clipIndex == clip; });
    auto& settings = primary ? track.baseSettings : layer->settings;
    float& layerWeight = primary ? track.weight : layer->weight;
    float& layerStart = primary ? track.startSeconds : layer->startSeconds;
    bool& repeat = primary ? track.repeat : layer->repeat;
    int& count = primary ? track.repeatCount : layer->repeatCount;
    if (arguments.Has("weight")) layerWeight = static_cast<float>(weight);
    if (arguments.Has("start")) layerStart = static_cast<float>(start);
    if (arguments.Has("repeat")) repeat = arguments.Flag("repeat");
    if (arguments.Has("plays")) { repeat = plays != 1; count = plays; }
    if (arguments.Has("speed")) settings.speed = static_cast<float>(speed);
    if (arguments.Has("enabled")) settings.enabled = arguments.Flag("enabled");
    if (arguments.Has("additive")) settings.additive = arguments.Flag("additive");
    if (arguments.Has("mask")) settings.nodeMask = std::move(mask);
    target.document->clipIndex = clip;
    target.PlaybackChanged();
    return target.Finish((added ? "Put " + name + " on the timeline as " : "Changed " + name + ", ") +
        (primary ? "the primary animation." : "a layer."), target.Describe());
}

// ---- Rig constraints ---------------------------------------------------------------

CommandOutcome Constraints(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const auto* model = target.track->poseSkeleton->ResolveModel();
    auto* constraints = model && model->Owner ? model->Owner->GetComponent<Engine::Components::RigConstraints>() : nullptr;
    if (!constraints) return CommandResult::Failure("The model has no RigConstraints.");
    const auto changes = arguments.Strings("changes");
    if (changes.empty())
    {
        std::vector<std::pair<std::string, JsonValue>> leaves;
        const JsonValue data = constraints->Serialize();
        FlattenJson(data, "", leaves);
        const std::string filter = Lower(arguments.String("filter"));
        std::string text;
        for (const auto& [path, value] : leaves)
            if (path != "type" && Lower(path).find(filter) != std::string::npos) text += path + " = " + ValueText(value) + "\n";
        return CommandResult::Success(text.empty() ? "No field has '" + filter + "' in its name." : text, data);
    }
    std::vector<std::pair<std::string, std::string>> fields;
    for (const auto& change : changes)
    {
        const size_t equals = change.find('=');
        if (equals == std::string::npos || equals == 0) return CommandResult::Failure("'" + change + "' is not field=value.", UsageError);
        fields.emplace_back(change.substr(0, equals), change.substr(equals + 1));
    }
    target.Begin();
    const JsonValue before = constraints->Serialize();
    std::string text, error;
    for (const auto& [field, value] : fields)
    {
        const std::string changed = SetComponentField(context, *constraints, field, value, error);
        if (!error.empty())
        {
            // All of them or none.
            constraints->Deserialize(before);
            target.ConstraintsChanged();
            return CommandResult::Failure(error, UsageError);
        }
        text += (text.empty() ? "" : "\n") + changed;
    }
    target.ConstraintsChanged();
    return target.Finish(text);
}
}

void RegisterAnimationCommands()
{
    const CommandArgument rig = RigArgument(), clip = ClipArgument();
    CommandArgument namedClip = clip;
    namedClip.help = "the clip by name or number";
    namedClip.required = namedClip.positional = true;

    Command command;
    command.name = "animation.open";
    command.help = "Opens a prefab, .anim, .animpack or an object's animations in the Animation Editor; the animation commands act on it.";
    command.arguments = { { "what", ArgumentType::String, "the file or object", true, true }, clip, rig };
    command.examples = { "animation open Characters/guard.prefab --clip Walk", "animation open Assets/Animations/wave.anim" };
    RegisterEditorCommand(command, Open);

    command = {};
    command.name = "animation.list";
    command.help = "Lists the open animation editors.";
    RegisterEditorCommand(command, List);

    command = {};
    command.name = "animation.get";
    command.help = "Shows the open animation: its rigs, clips, timeline, playhead and whether it is saved.";
    command.arguments = { rig };
    RegisterEditorCommand(command, Get);

    command = {};
    command.name = "animation.select";
    command.help = "Picks the document, rig, clip and time that the next animation commands use.";
    command.arguments = { { "document", ArgumentType::Integer, "its number in 'animation list'" }, rig, clip,
        { "time", ArgumentType::Number, "the playhead in seconds of the timeline" } };
    command.examples = { "animation select --clip Walk --time 0.5" };
    RegisterEditorCommand(command, Select);

    command = {};
    command.name = "animation.play";
    command.help = "Plays, pauses or stops the preview.";
    command.arguments = { { "action", ArgumentType::String, "play (the default), pause, or stop and go to 0", false, true, false, { "play", "pause", "stop" } } };
    RegisterEditorCommand(command, Play);

    command = {};
    command.name = "animation.save";
    command.help = "Saves the open animation as its Save button does: to its prefab and .anim files, or onto its object.";
    command.arguments = { { "pack", ArgumentType::String, "write an .animpack there instead" }, { "replace", ArgumentType::Boolean, "overwrite that pack" } };
    command.changesData = true;
    RegisterEditorCommand(command, Save);

    command = {};
    command.name = "animation.close";
    command.help = "Closes the open animation.";
    command.arguments = { { "save", ArgumentType::Boolean, "save it first" }, { "discard", ArgumentType::Boolean, "drop its unsaved changes" } };
    RegisterEditorCommand(command, Close);

    command = {};
    command.name = "animation.clip-create";
    command.help = "Makes an empty clip.";
    command.arguments = { { "name", ArgumentType::String, "its name (Animation 1, 2, ...)", false, true }, rig };
    command.changesData = true;
    RegisterEditorCommand(command, CreateClip);

    command = {};
    command.name = "animation.clip-add";
    command.help = "Adds the clips of a .anim or .animpack to the model and the timeline.";
    command.arguments = { { "file", ArgumentType::String, "the asset", true, true }, rig };
    command.changesData = true;
    RegisterEditorCommand(command, AddClip);

    command = {};
    command.name = "animation.clip-remove";
    command.help = "Takes a clip out of the model; its file stays.";
    command.arguments = { namedClip, rig };
    command.changesData = true;
    RegisterEditorCommand(command, RemoveClip);

    command = {};
    command.name = "animation.clip-set";
    command.help = "Sets a clip's length, whether it loops, and whether it moves the controls of the character's own rig.";
    command.arguments = { namedClip, { "length", ArgumentType::Number, "seconds; not before its last key" },
        { "loop", ArgumentType::Boolean, "loop it (--no-loop: play once)" },
        { "rig-controls", ArgumentType::Boolean, "its keys are the rig's controls, which pose the bones (--no-rig-controls: they are the bones)" }, rig };
    command.changesData = true;
    RegisterEditorCommand(command, SetClip);

    command = {};
    command.name = "animation.layer";
    command.help = "Puts a clip on the timeline or changes how it plays there: start, weight, repeats, bone mask.";
    namedClip.help = "the clip; 'none' clears the primary animation";
    command.arguments = { namedClip, { "primary", ArgumentType::Boolean, "make it the primary animation; the one there now leaves the timeline" },
        { "remove", ArgumentType::Boolean, "take it off the timeline" },
        { "weight", ArgumentType::Number, "0 to 1" }, { "start", ArgumentType::Number, "seconds on the timeline" },
        { "repeat", ArgumentType::Boolean, "repeat it (--no-repeat: play once)" },
        { "plays", ArgumentType::Integer, "how often it plays; 0 repeats without end" },
        { "speed", ArgumentType::Number, "times its own speed" },
        { "enabled", ArgumentType::Boolean, "use it (--no-enabled: skip it)" },
        { "additive", ArgumentType::Boolean, "add it to what is below (--no-additive: blend over it)" }, rig,
        { "mask", ArgumentType::String, "only these bones and the ones below them; 'all' clears it", false, true, true } };
    command.examples = { "animation layer Wave --start 0.5 --weight 0.8 --mask Spine2", "animation layer Walk --primary --repeat" };
    command.changesData = true;
    RegisterEditorCommand(command, SetLayer);

    command = {};
    command.name = "animation.constraints";
    command.help = "Shows the model's rig constraints (IK chains, append rules), or changes fields of them. Undo does not take that back; the answer shows what each was.";
    command.arguments = { { "changes", ArgumentType::String, "field=value", false, true, true },
        { "filter", ArgumentType::String, "show only fields with this in their name" }, rig };
    command.examples = { "animation constraints --filter enabled", "animation constraints ikChains.0.enabled=false" };
    command.changesData = true;
    RegisterEditorCommand(command, Constraints);
}
}
