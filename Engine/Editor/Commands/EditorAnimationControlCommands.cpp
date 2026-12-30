#include "pch.h"
#include "Editor/Commands/EditorCommandAnimation.h"

#include "Core/Components/Animation/ControlRig.h"
#include "Core/Components/Animation/ControlRigBones.h"
#include "Core/Components/Animation/ControlSet.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Scene/Object.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Core/Animation/AnimationClipEditing.h"
#include "Editor/Core/Animation/AnimationTimelineVisuals.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <tuple>

// A character's ControlRig in the Animation Editor: its parameters, boards and
// shapes, and their keys.
namespace Engine::Editor
{
using namespace Engine::Commands;
using Engine::Components::ControlRig;

namespace
{
constexpr const char* NoControls = "The model has no control rig. 'engine animation controls-build' makes one.";

const ControlRig::Parameter* Find(const ControlRig& rig, const std::string& name, std::string& error)
{
    if (const auto* exact = rig.FindParameter(name)) return exact;
    std::vector<std::string> names;
    for (const auto& parameter : rig.parameters)
    {
        if (Lower(parameter.name) == Lower(name)) return &parameter;
        names.push_back(parameter.name);
    }
    const std::string similar = Similar(names, name);
    error = "No parameter '" + name + "'." + (similar.empty() ? " 'engine animation controls' lists them." : similar);
    return nullptr;
}

// Goes to --clip and --time, when given.
bool GoTo(AnimationEditing& target, const CommandArguments& arguments, int& clip)
{
    if (!target.Ok()) return false;
    clip = -1;
    if (arguments.Has("clip") || arguments.Has("time") || arguments.Flag("key"))
    {
        clip = target.FindClip(arguments.String("clip"));
        if (clip < 0) return false;
    }
    target.Begin(clip);
    if (!arguments.Has("time")) return true;
    const double time = arguments.Number("time");
    if (!(time >= 0.) || time > 3600.) { target.error = "--time is from 0 to 3600 seconds."; return false; }
    return target.SetTime(clip, static_cast<float>(time));
}

CommandOutcome List(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    int clip = -1;
    if (!GoTo(target, arguments, clip)) return CommandResult::Failure(target.error);
    const auto* rig = target.Controls();
    if (!rig) return CommandResult::Failure(NoControls);
    const std::string filter = Lower(arguments.String("filter"));
    const auto& clips = target.Clips();
    const int shown = target.document->clipIndex;
    const auto* edited = shown >= 0 && shown < static_cast<int>(clips.size()) ? &clips[static_cast<size_t>(shown)] : nullptr;
    std::string text;
    JsonValue data = JsonValue::MakeObject(), parameters = JsonValue::MakeArray(), controls = JsonValue::MakeArray(), problems = JsonValue::MakeArray();
    for (const auto& panel : rig->panels)
        text += (text.empty() ? "" : "\n") + std::string("panel ") + panel.name + (panel.floating ? ", board" : "") + (panel.visible ? "" : ", hidden");
    for (const auto& parameter : rig->parameters)
    {
        if (Lower(parameter.name + " " + parameter.panel).find(filter) == std::string::npos) continue;
        size_t keys = 0;
        if (edited) for (const auto& track : edited->rigParameters) if (track.name == parameter.name) keys = track.times.size();
        const float value = rig->GetValue(parameter.name);
        size_t drives = 0;
        for (const auto& driver : rig->drivers) drives += driver.parameter == parameter.name;
        text += "\n" + parameter.name + " = " + NumberText(std::round(value * 1e4) / 1e4) + "  (" + NumberText(parameter.minimum) + " to " + NumberText(parameter.maximum) +
            (parameter.panel.empty() ? "" : ", " + parameter.panel) + ", drives " + std::to_string(drives) + (keys ? ", " + Counted(keys, "key") : "") +
            (rig->IsSet(parameter.name) ? ", changed" : "") + ")";
        JsonValue item = JsonValue::MakeObject();
        item.Set("name", JsonValue(parameter.name)).Set("value", Tidy(JsonValue(value))).Set("minimum", Tidy(JsonValue(parameter.minimum)))
            .Set("maximum", Tidy(JsonValue(parameter.maximum))).Set("panel", JsonValue(parameter.panel)).Set("mirror", JsonValue(parameter.mirror))
            .Set("drives", JsonValue(static_cast<int>(drives))).Set("keys", JsonValue(static_cast<int>(keys))).Set("changed", JsonValue(rig->IsSet(parameter.name)));
        parameters.Push(std::move(item));
    }
    for (const auto& control : rig->controls)
    {
        const glm::vec3 place(rig->ControlMatrix(control)[3]);
        JsonValue item = JsonValue::MakeObject();
        item.Set("name", JsonValue(control.name)).Set("panel", JsonValue(control.panel)).Set("shape", JsonValue(Engine::Components::ControlShapeName(control.shape)))
            .Set("x", JsonValue(control.xParameter)).Set("y", JsonValue(control.yParameter)).Set("bone", JsonValue(control.anchor.bone)).Set("shown", JsonValue(rig->IsShown(control)))
            .Set("place", JsonValue::MakeArray().Push(Tidy(JsonValue(place.x))).Push(Tidy(JsonValue(place.y))).Push(Tidy(JsonValue(place.z))));
        controls.Push(std::move(item));
    }
    JsonValue own = JsonValue::MakeArray();
    size_t shownOwn = 0, ownCount = 0;
    if (const auto* bones = rig->OwnRig())
        for (size_t i = 0; i < bones->Rig().bones.size(); ++i)
        {
            const auto& bone = bones->Rig().bones[i];
            if (!bone.isControl) continue;
            ++ownCount;
            const bool shownNow = rig->IsOwnControlShown(static_cast<int>(i));
            shownOwn += shownNow;
            JsonValue item = JsonValue::MakeObject(), collections = JsonValue::MakeArray();
            for (const auto& collection : bone.control.collections) collections.Push(JsonValue(collection));
            item.Set("bone", JsonValue(bone.name)).Set("collections", std::move(collections)).Set("shown", JsonValue(shownNow));
            if (!filter.empty() && Lower(bone.name).find(filter) != std::string::npos) text += "\nrig control " + bone.name + (shownNow ? "" : ", hidden");
            own.Push(std::move(item));
        }
    if (ownCount) text += "\nThe character's own rig " + rig->rigFile + ": " + Counted(ownCount, "control") + ", " + std::to_string(shownOwn) + " shown; the bones keep the names they have in Blender. " +
        (rig->RigWeight() > 0.f ? "It poses the character now." : "The clip moves the bones itself.");
    data.Set("rigControls", std::move(own));
    text += "\n" + Counted(rig->controls.size(), "control") + " and " + Counted(rig->drivers.size(), "driver") + ".";
    for (const auto& problem : rig->Problems()) { problems.Push(JsonValue(problem)); text += "\nProblem: " + problem; }
    data.Set("parameters", std::move(parameters)).Set("controls", std::move(controls)).Set("problems", std::move(problems));
    return CommandResult::Success(text, std::move(data));
}

CommandOutcome Build(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    auto sets = arguments.Strings("sets");
    const std::string file = arguments.Has("file") ? context.ResolvePath(arguments.String("file"), arguments.callerDirectory) : std::string();
    if (sets.empty() && file.empty())
    {
        const auto fitting = target.FittingSets();
        std::string fits, others;
        JsonValue data = JsonValue::MakeArray();
        for (const auto& set : Engine::Components::ControlSets::All())
        {
            const bool fit = std::find(fitting.begin(), fitting.end(), set) != fitting.end();
            (fit ? fits : others) += "\n  " + set->name + ": " + set->help;
            JsonValue entry = JsonValue::MakeObject();
            entry.Set("name", JsonValue(set->name)).Set("path", JsonValue(set->path)).Set("fits", JsonValue(fit));
            data.Push(std::move(entry));
        }
        return CommandResult::Success((fits.empty() ? std::string("No control set fits this model.") : "Control sets that fit this model:" + fits) +
            (others.empty() ? "" : "\nThat find nothing in it:" + others), std::move(data));
    }
    for (auto& set : sets)
        if (std::filesystem::path(set).extension() == Engine::Components::ControlSets::Extension) set = context.ResolvePath(set, arguments.callerDirectory);
    target.Begin();
    std::string message;
    if (!target.BuildControls(sets, message, file)) return CommandResult::Failure(message);
    return target.Finish(message);
}

CommandOutcome RigType(EditorCommandContext& context, const CommandArguments& arguments)
{
    namespace Types = Engine::Model::RigTypes;
    AnimationEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const bool change = arguments.Has("type");
    if (change)
    {
        const std::string wanted = arguments.String("type"), known = Types::Known(wanted);
        const bool automatic = wanted == "automatic" || wanted == "Automatic";
        if (known.empty() && !automatic)
        {
            std::string names = "automatic";
            for (const auto& name : Types::Names()) names += ", " + name;
            return CommandResult::Failure("There is no rig type '" + wanted + "'. There are: " + names + ".");
        }
        target.SetRigType(known);
    }
    const std::string type = target.track->humanoid.type;
    const auto* body = target.Body();
    JsonValue data = JsonValue::MakeObject(), parts = JsonValue::MakeObject();
    data.Set("type", JsonValue(type.empty() ? "automatic" : type)).Set("found", JsonValue(body ? body->type : std::string()))
        .Set("humanoid", JsonValue(target.IsHumanoid()));
    std::string text = "Rig type of " + target.track->name + ": " + (type.empty() ? "automatic" : type) +
        (!type.empty() ? Types::Known(type).empty() ? ", which no file describes." : "." : !body || body->type.empty() ? ", its bones are of no known type." : ", its bones say " + body->type + ".");
    if (body && !body->human)
    {
        const auto* model = target.track->sourceSkeleton ? target.track->sourceSkeleton->ResolveModel() : nullptr;
        data.Set("feet", JsonValue(body->feet));
        if (body->parts.empty() && body->feet && type != Types::Other) text += " It stands on " + std::to_string(body->feet) + " legs that come in pairs.";
        for (const auto& [part, node] : body->parts)
            if (const auto* bone = model ? model->ResolveNode(static_cast<unsigned>(node)) : nullptr)
            {
                parts.Set(part, JsonValue(bone->name));
                text += "\n  " + part + ": " + bone->name;
            }
    }
    data.Set("parts", std::move(parts));
    return change ? target.Finish(text, std::move(data)) : CommandResult::Success(text, std::move(data));
}

CommandOutcome SaveSet(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const auto* rig = target.Controls();
    if (!rig) return CommandResult::Failure(NoControls);
    std::string path, error;
    if (!Engine::Components::ControlSets::Save(*rig, arguments.String("name"), path, error)) return CommandResult::Failure(error);
    return CommandResult::Success("Saved " + path + ". 'engine animation controls-build \"" + arguments.String("name") + "\"' adds it to another model.");
}

CommandOutcome Bake(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    const int clip = target.Ok() ? target.FindClip(arguments.String("clip")) : -1;
    if (clip < 0) return CommandResult::Failure(target.error);
    const double rate = arguments.Number("rate", target.document->controlBakeRate);
    if (!(rate >= 1.) || rate > 240.) return CommandResult::Failure("--rate is from 1 to 240 samples per second.", UsageError);
    target.Begin(clip);
    target.document->controlBakeRate = static_cast<float>(rate);
    std::string message;
    return target.BakeControls(message) ? target.Finish(message) : CommandResult::Failure(message);
}

// A file of the project or the disk, as the user typed it.
std::string InputPath(const std::string& text)
{
    std::error_code error;
    const auto path = std::filesystem::absolute(std::filesystem::u8path(text), error);
    return error ? text : path.u8string();
}

CommandOutcome LipSync(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    int clip = target.Ok() ? target.FindClip(arguments.String("clip")) : -1;
    if (clip < 0 || !GoTo(target, arguments, clip)) return CommandResult::Failure(target.error);
    auto& settings = target.document->lipSync;
    const double strength = arguments.Number("strength", settings.strength), smoothing = arguments.Number("smoothing", settings.smoothing);
    if (!(strength >= 0.) || strength > 3.) return CommandResult::Failure("--strength is from 0 to 3.", UsageError);
    if (!(smoothing >= 0.) || smoothing > .3) return CommandResult::Failure("--smoothing is from 0 to 0.3 seconds.", UsageError);
    settings.strength = static_cast<float>(strength);
    settings.smoothing = static_cast<float>(smoothing);
    std::string message;
    return target.LipSync(InputPath(arguments.String("file")), message) ? target.Finish(message) : CommandResult::Failure(message);
}

CommandOutcome Face(EditorCommandContext& context, const CommandArguments& arguments)
{
    namespace FaceCapture = Engine::Components::FaceCapture;
    AnimationEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    auto& capture = target.document->faceCapture;
    const std::string action = Lower(arguments.String("action"));
    if (!action.empty() && action != "listen" && action != "record" && action != "stop" && action != "neutral" && action != "import")
        return CommandResult::Failure("'" + action + "' is none of listen, record, stop, neutral and import.", UsageError);
    const double strength = arguments.Number("strength", capture.settings.strength), smoothing = arguments.Number("smoothing", capture.smoothing);
    if (!(strength >= 0.) || strength > 3.) return CommandResult::Failure("--strength is from 0 to 3.", UsageError);
    if (!(smoothing >= 0.) || smoothing > .5) return CommandResult::Failure("--smoothing is from 0 to 0.5 seconds.", UsageError);
    capture.settings.strength = static_cast<float>(strength);
    capture.smoothing = static_cast<float>(smoothing);
    std::string message;
    if (action == "import" || action == "record" || (action == "listen" && (arguments.Has("clip") || arguments.Has("time"))))
    {
        int clip = target.FindClip(arguments.String("clip"));
        if (clip < 0 || !GoTo(target, arguments, clip)) return CommandResult::Failure(target.error);
    }
    if (action == "import")
    {
        if (!arguments.Has("file")) return CommandResult::Failure("Which recording? Give --file <recording.csv>.", UsageError);
        return target.ImportFace(InputPath(arguments.String("file")), message) ? target.Finish(message) : CommandResult::Failure(message);
    }
    if (action == "listen" || (action == "record" && !capture.receiver.Listening()))
    {
        const std::string app = Lower(arguments.String("app"));
        if (!app.empty())
        {
            const auto found = std::find_if(FaceCapture::Apps.begin(), FaceCapture::Apps.end(), [&](const auto& item) { return Lower(item.name).find(app) != std::string::npos; });
            if (found == FaceCapture::Apps.end()) return CommandResult::Failure("--app is 'Live Link Face', iFacialMocap or VMC; another one needs only --port.", UsageError);
            capture.port = found->port;
        }
        capture.port = static_cast<int>(std::clamp(arguments.Number("port", capture.port), 0., 1e6));
        for (const auto& [name, buffer, size] : { std::tuple{ "phone", capture.phone, sizeof(capture.phone) }, std::tuple{ "address", capture.address, sizeof(capture.address) } })
            if (arguments.Has(name)) std::snprintf(buffer, size, "%s", arguments.String(name).c_str());
        if (!target.StartFace(message)) return CommandResult::Failure(message);
        target.Finish(message);
        if (action == "listen") return CommandResult::Success(message + " 'engine animation face-capture' shows what comes, 'face-capture record' keys it.");
    }
    if (action == "record") return target.RecordFace(message) ? CommandResult::Success(message + " 'engine animation face-capture stop' keys it.") : CommandResult::Failure(message);
    if (action == "stop")
    {
        const bool recorded = capture.recording;
        if (!target.StopFace(message)) return CommandResult::Failure(message);
        return target.Finish(recorded ? message + " Still listening; stop again to end that." : message);
    }
    if (action == "neutral")
    {
        if (!capture.receiver.FrameCount()) return CommandResult::Failure("No face has come yet, so there is none to take as neutral.");
        capture.settings.neutral = capture.frame.shapes;
        return CommandResult::Success("The face as it is now is the one at rest.");
    }
    const auto* rig = target.Controls();
    if (!rig) return CommandResult::Failure(NoControls);
    const auto links = FaceCapture::Map(*rig);
    JsonValue data = JsonValue::MakeObject(), driven = JsonValue::MakeArray();
    data.Set("listening", JsonValue(capture.receiver.Listening())).Set("recording", JsonValue(capture.recording)).Set("port", JsonValue(capture.port))
        .Set("frames", JsonValue(static_cast<int>(capture.receiver.FrameCount()))).Set("sender", JsonValue(capture.receiver.Sender()));
    std::string text = !capture.receiver.Listening() ? "Not listening." : "Listening on port " + std::to_string(capture.port) + ", " + Counted(capture.receiver.FrameCount(), "frame") +
        (capture.receiver.FrameCount() ? " from " + capture.receiver.Sender() : "") + (capture.receiver.Unknown() ? ", " + Counted(capture.receiver.Unknown(), "unknown packet") : "") + (capture.recording ? ", recording." : ".");
    for (const auto& link : links)
    {
        std::vector<std::string> shapes;
        for (const auto& [shape, amount] : link.shapes) if (amount != 0.f) shapes.push_back(FaceCapture::ShapeNames[shape]);
        text += "\n" + link.parameter + " = " + NumberText(std::round(rig->GetValue(link.parameter) * 1e3) / 1e3) + "  from " + Joined(shapes);
        driven.Push(JsonValue(link.parameter));
    }
    if (links.empty()) text += "\nNo control of the rig is one that a face moves.";
    data.Set("parameters", std::move(driven));
    return CommandResult::Success(text, std::move(data));
}

CommandOutcome Corrective(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    int clip = -1;
    if (!GoTo(target, arguments, clip)) return CommandResult::Failure(target.error);
    const auto bone = target.FindBone(arguments.String("bone"));
    if (!bone.joint) return CommandResult::Failure(target.error);
    std::optional<int> axis;
    if (arguments.Has("axis"))
    {
        const std::string text = Lower(arguments.String("axis"));
        axis = text == "x" ? 0 : text == "y" ? 1 : text == "z" ? 2 : text == "bend" ? 3 : -1;
        if (*axis < 0) return CommandResult::Failure("--axis is X, Y, Z or Bend.", UsageError);
    }
    std::string morph = arguments.String("morph");
    if (const auto* rig = target.Controls())
    {
        const auto names = rig->MorphNames();
        const auto found = std::find_if(names.begin(), names.end(), [&](const auto& name) { return Lower(name) == Lower(morph); });
        if (found == names.end()) return CommandResult::Failure("The model has no morph '" + morph + "'." + (names.empty() ? "" : Similar(names, morph)));
        morph = *found;
    }
    std::string message;
    if (!target.AddCorrective(bone.joint->name, morph, axis, arguments.Has("angle") ? std::optional<float>(static_cast<float>(arguments.Number("angle"))) : std::nullopt, message))
        return CommandResult::Failure(message);
    return target.Finish(message);
}

CommandOutcome Set(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    int clip = -1;
    if (!GoTo(target, arguments, clip)) return CommandResult::Failure(target.error);
    auto* rig = target.Controls();
    if (!rig) return CommandResult::Failure(NoControls);
    std::vector<std::pair<std::string, float>> values;
    std::vector<std::string> names;
    for (const auto& change : arguments.Strings("changes"))
    {
        const size_t equals = change.rfind('=');
        if (equals == std::string::npos || equals == 0) return CommandResult::Failure("'" + change + "' is not parameter=value.", UsageError);
        std::string error;
        const auto* parameter = Find(*rig, change.substr(0, equals), error);
        if (!parameter) return CommandResult::Failure(error);
        const std::string text = change.substr(equals + 1);
        char* end = nullptr;
        float value = std::strtof(text.c_str(), &end);
        if (text == "rest") value = parameter->value;
        else if (text.empty() || *end || !std::isfinite(value)) return CommandResult::Failure("'" + text + "' is not a number or 'rest'.", UsageError);
        values.emplace_back(parameter->name, value);
        names.push_back(parameter->name);
    }
    const bool mirrored = target.document->controlsMirrored;
    target.document->controlsMirrored = arguments.Flag("mirror");
    target.SetControls(values);
    target.document->controlsMirrored = mirrored;
    if (arguments.Flag("mirror"))
        for (const auto& [name, value] : values)
            if (const auto* parameter = rig->FindParameter(name); parameter && !parameter->mirror.empty()) names.push_back(parameter->mirror);
    std::string text;
    for (const auto& name : names) text += (text.empty() ? "" : ", ") + name + " = " + NumberText(std::round(rig->GetValue(name) * 1e4) / 1e4);
    if (!arguments.Flag("key")) return CommandResult::Success(text + ". Not keyed: it goes when the playhead moves (--key keeps it).");
    if (!target.KeyControls(names)) return CommandResult::Failure(target.Reason("The controls could not be keyed."));
    return target.Finish("Keyed " + text + ".");
}

CommandOutcome Unkey(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    int clip = -1;
    if (!GoTo(target, arguments, clip)) return CommandResult::Failure(target.error);
    const auto* rig = target.Controls();
    if (!rig) return CommandResult::Failure(NoControls);
    std::vector<std::string> names;
    for (const auto& name : arguments.Strings("parameters"))
    {
        std::string error;
        const auto* parameter = Find(*rig, name, error);
        names.push_back(parameter ? parameter->name : name); // a clip may keep keys of one that is gone
    }
    if (names.empty()) for (const auto& parameter : rig->parameters) names.push_back(parameter.name);
    if (!target.DeleteControlKeys(names)) return CommandResult::Failure("None of them has a key at " + NumberText(target.document->playheadSeconds) + " s.");
    return target.Finish("Deleted the keys at " + NumberText(target.document->playheadSeconds) + " s.");
}

CommandOutcome Expressions(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    int clip = -1;
    if (!GoTo(target, arguments, clip)) return CommandResult::Failure(target.error);
    auto* rig = target.Controls();
    if (!rig) return CommandResult::Failure(NoControls);
    std::string name = arguments.String("name");
    std::vector<std::string> names;
    bool exists = false;
    for (const auto& expression : rig->expressions)
    {
        names.push_back(expression.name);
        if (!exists && Lower(expression.name) == Lower(name)) { exists = true; name = expression.name; }
    }
    const int actions = arguments.Flag("save") + arguments.Flag("remove") + arguments.Has("mirror") + arguments.Has("rename") + (arguments.Has("amount") || arguments.Flag("key"));
    if (actions > 1) return CommandResult::Failure("Give one of --save, --remove, --mirror, --rename and --amount.", UsageError);
    if (name.empty() && actions) return CommandResult::Failure("Which expression?", UsageError);
    if (!actions)
    {
        if (!name.empty() && !exists) return CommandResult::Failure("No expression '" + name + "'." + (names.empty() ? " The rig has none." : " The rig has " + Joined(names) + "."));
        std::string text;
        JsonValue list = JsonValue::MakeArray();
        for (const auto& expression : rig->expressions)
        {
            if (exists && expression.name != name) continue;
            JsonValue item = JsonValue::MakeObject(), values = JsonValue::MakeObject();
            text += (text.empty() ? "" : "\n") + expression.name + "  " + Counted(expression.values.size(), "value") + ", at " + NumberText(std::round(rig->GetExpression(expression.name) * 1e4) / 1e4);
            for (const auto& [parameter, value] : expression.values)
            {
                values.Set(parameter, Tidy(JsonValue(value)));
                if (exists) text += "\n  " + parameter + " = " + NumberText(std::round(value * 1e4) / 1e4);
            }
            item.Set("name", JsonValue(expression.name)).Set("amount", Tidy(JsonValue(rig->GetExpression(expression.name)))).Set("values", std::move(values));
            list.Push(std::move(item));
        }
        JsonValue data = JsonValue::MakeObject();
        data.Set("expressions", std::move(list));
        return CommandResult::Success(text.empty() ? "The control rig has no expressions. Set controls, then 'engine animation expression <name> --save'." : text, std::move(data));
    }
    if (arguments.Flag("save"))
        return target.SaveExpression(name) ? target.Finish((exists ? "Replaced '" : "Saved '") + name + "' with " + Counted(rig->FindExpression(name)->values.size(), "value") + ".")
            : CommandResult::Failure(target.Reason("The expression could not be saved."));
    if (!exists) return CommandResult::Failure("No expression '" + name + "'." + (names.empty() ? " The rig has none." : " The rig has " + Joined(names) + "."));
    if (arguments.Flag("remove")) { target.RemoveExpression(name); return target.Finish("Removed '" + name + "'."); }
    for (const char* change : { "mirror", "rename" })
        if (arguments.Has(change))
        {
            const std::string other = arguments.String(change);
            if (!(std::string(change) == "mirror" ? target.MirrorExpression(name, other) : target.RenameExpression(name, other)))
                return CommandResult::Failure("The name '" + other + "' is " + (other.empty() ? "empty." : "taken."));
            return target.Finish(std::string(change) == "mirror" ? "Saved '" + name + "' for the other side as '" + other + "'." : "Renamed '" + name + "' to '" + other + "'.");
        }
    const float amount = static_cast<float>(arguments.Number("amount", 1.));
    if (!target.SetExpression(name, amount)) return CommandResult::Failure("--amount is a number.", UsageError);
    std::string text = name + " at " + NumberText(std::round(amount * 1e4) / 1e4);
    if (!arguments.Flag("key")) return CommandResult::Success(text + ". Not keyed: it goes when the playhead moves (--key keeps it).");
    if (!target.KeyExpression(name)) return CommandResult::Failure(target.Reason("The expression could not be keyed."));
    return target.Finish("Keyed " + text + ".");
}

CommandOutcome Panel(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    auto* rig = target.Controls();
    if (!rig) return CommandResult::Failure(NoControls);
    const std::string name = arguments.String("panel");
    std::vector<std::string> names;
    ControlRig::Panel* found = nullptr;
    for (auto& panel : rig->panels) { names.push_back(panel.name); if (Lower(panel.name) == Lower(name)) found = &panel; }
    if (!found) return CommandResult::Failure("No panel '" + name + "'. The rig has " + (names.empty() ? "none" : Joined(names)) + ".");
    if (arguments.Flag("view"))
    {
        if (!target.FocusControls(found->name))
            return CommandResult::Failure(found->name + " has no controls to look at, only sliders in the panel.");
        return CommandResult::Success("Looking at " + found->name + ".");
    }
    const bool show = !arguments.Flag("hide");
    if (found->visible == show) return CommandResult::Success(found->name + " is already " + (show ? "shown." : "hidden."));
    target.Begin();
    found->visible = show;
    const std::string shown = found->name;
    target.ControlsChanged();
    return target.Finish((show ? "Showed " : "Hid ") + shown + ".");
}

CommandOutcome Setup(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    auto* rig = target.Controls();
    if (!rig) return CommandResult::Failure(NoControls);
    const auto changes = arguments.Strings("changes");
    if (changes.empty())
    {
        std::vector<std::pair<std::string, JsonValue>> leaves;
        const JsonValue data = rig->Serialize();
        FlattenJson(data, "", leaves);
        const std::string filter = Lower(arguments.String("filter"));
        std::string text;
        for (const auto& [path, value] : leaves)
            if (path != "type" && Lower(path + " " + ValueText(value)).find(filter) != std::string::npos) text += path + " = " + ValueText(value) + "\n";
        return CommandResult::Success(text.empty() ? "Nothing has '" + filter + "' in it." : text, data);
    }
    target.Begin();
    const JsonValue before = rig->Serialize();
    std::string text, error;
    for (const auto& change : changes)
    {
        const size_t equals = change.find('=');
        if (equals == std::string::npos || equals == 0) error = "'" + change + "' is not field=value.";
        else text += (text.empty() ? "" : "\n") + SetComponentField(context, *rig, change.substr(0, equals), change.substr(equals + 1), error);
        if (error.empty()) continue;
        rig->Deserialize(before); // all of them or none
        return CommandResult::Failure(error, UsageError);
    }
    target.ControlsChanged();
    return target.Finish(text);
}
}

void RegisterAnimationControlCommands()
{
    const CommandArgument rig = RigArgument(), clip = ClipArgument();
    const CommandArgument time{ "time", ArgumentType::Number, "seconds into the clip (the playhead)" };

    Command command;
    command.name = "animation.controls";
    command.help = "Lists the control rig: its panels, parameters with their values and keys, controls and what is wrong with it.";
    command.arguments = { { "filter", ArgumentType::String, "part of a parameter's or panel's name", false, true }, clip, time, rig };
    command.examples = { "animation controls", "animation controls brow --time 1.5" };
    RegisterEditorCommand(command, List);

    command = {};
    command.name = "animation.controls-build";
    command.help = "Adds the controls of control sets, such as Face or Tail, for the bones and morphs they find. Without a set: lists those that fit the model. Keeps what is there.";
    command.arguments = { { "sets", ArgumentType::String, "names of control sets, or .controlset files", false, true, true },
        { "file", ArgumentType::Path, "the character's own rig from Blender: a .controlrig of tools/blender/export_control_rig.py" }, rig };
    command.examples = { "animation controls-build", "animation controls-build Face \"Human Hands\"", "animation controls-build --file C:/Work/Hero.controlrig" };
    command.changesData = true;
    RegisterEditorCommand(command, Build);

    command = {};
    command.name = "animation.rig-type";
    command.help = "Shows or sets what kind of body a rig is: automatic (by its bones), Humanoid, a type of a .rigtype file such as Quadruped, or Other. Shows the parts that were found. Decides which control sets are offered; only humanoids take motions of other rigs by body part.";
    command.arguments = { { "type", ArgumentType::String, "automatic, Humanoid, Other or the name of a rig type; without it the type is shown", false, true }, rig };
    command.examples = { "animation rig-type", "animation rig-type Quadruped", "animation rig-type automatic" };
    command.changesData = true;
    RegisterEditorCommand(command, RigType);

    command = {};
    command.name = "animation.controls-save";
    command.help = "Saves the control rig's own parameters, panels, controls, drivers and expressions as a control set, for other models with the same bone and morph names.";
    command.arguments = { { "name", ArgumentType::String, "the set's name", true, true }, rig };
    command.examples = { "animation controls-save \"Dragon Wings\"" };
    command.changesData = true;
    RegisterEditorCommand(command, SaveSet);

    command = {};
    command.name = "animation.control-bake";
    command.help = "Turns a clip's control keys into bone, morph and IK switch keys, which play without the control rig.";
    command.arguments = { clip, { "rate", ArgumentType::Number, "samples per second (30), before keys that are not needed are left out" }, rig };
    command.examples = { "animation control-bake", "animation control-bake --clip Talk --rate 60" };
    command.changesData = true;
    RegisterEditorCommand(command, Bake);

    const CommandArgument strength{ "strength", ArgumentType::Number, "how far the controls go (1)" };
    command = {};
    command.name = "animation.lip-sync";
    command.help = "Keys the control rig's mouth from recorded speech, at the playhead: vowels, hissing and closed lips by their sound.";
    command.arguments = { { "file", ArgumentType::String, "a .wav, .mp3, .flac or .ogg", true, true }, strength,
        { "smoothing", ArgumentType::Number, "seconds (0.05)" }, clip, time, rig };
    command.examples = { "animation lip-sync Audio/hello.wav", "animation lip-sync Audio/hello.wav --time 1.5 --strength 0.8" };
    command.changesData = true;
    RegisterEditorCommand(command, LipSync);

    command = {};
    command.name = "animation.face-capture";
    command.help = "A phone's face on the control rig: listens for Live Link Face, iFacialMocap or VMC packets, records them into the clip, or keys a Live Link Face .csv.";
    command.arguments = { { "action", ArgumentType::String, "listen, record, stop (a recording first, then the listening), neutral or import; without one: what comes and what it moves", false, true },
        { "app", ArgumentType::String, "Live Link Face, iFacialMocap or VMC: its usual port" }, { "port", ArgumentType::Number, "the port to listen on (11111)" },
        { "phone", ArgumentType::String, "the phone's address, for iFacialMocap" }, { "address", ArgumentType::String, "listen on this address of this computer only" },
        { "file", ArgumentType::String, "the recording to import" }, strength, { "smoothing", ArgumentType::Number, "seconds (0.03)" }, clip, time, rig };
    command.examples = { "animation face-capture listen", "animation face-capture record --time 0", "animation face-capture stop", "animation face-capture import --file take.csv" };
    command.changesData = true;
    RegisterEditorCommand(command, Face);

    command = {};
    command.name = "animation.corrective";
    command.help = "Brings a morph in as a bone turns, fully at an angle: a shape that repairs a bent elbow or shoulder.";
    command.arguments = { { "bone", ArgumentType::String, "the bone to watch", true, true }, { "morph", ArgumentType::String, "the morph it brings in", true, true },
        { "angle", ArgumentType::Number, "degrees from the bind pose for the full morph (as the bone is now)" }, { "axis", ArgumentType::String, "X, Y, Z or Bend: any way (what turned most)" }, clip, time, rig };
    command.examples = { "animation corrective \"Left Elbow\" ElbowFix --angle 110", "animation corrective LeftArm ShoulderFix --time 1.2" };
    command.changesData = true;
    RegisterEditorCommand(command, Corrective);

    const CommandArgument changes{ "changes", ArgumentType::String, "parameter=value, or =rest", true, true, true };
    command = {};
    command.name = "animation.control-set";
    command.help = "Moves controls: sets parameters of the control rig, and keys them with --key.";
    command.arguments = { changes, { "key", ArgumentType::Boolean, "key them at the playhead" }, { "mirror", ArgumentType::Boolean, "the other side too" }, clip, time, rig };
    command.examples = { "animation control-set \"Smile L=0.8\" --mirror", "animation control-set \"Blink L=1\" \"Blink R=1\" --key --time 2" };
    command.changesData = true;
    RegisterEditorCommand(command, Set);

    const CommandArgument parameters{ "parameters", ArgumentType::String, "the parameters (all)", false, true, true };
    command = {};
    command.name = "animation.control-unkey";
    command.help = "Deletes the keys of control rig parameters at the playhead.";
    command.arguments = { parameters, clip, time, rig };
    command.examples = { "animation control-unkey \"Blink L\" --time 2" };
    command.changesData = true;
    RegisterEditorCommand(command, Unkey);

    command = {};
    command.name = "animation.expression";
    command.help = "Named sets of control rig values: lists them, saves the values of now, or blends one in by an amount. Amounts add up.";
    command.arguments = { { "name", ArgumentType::String, "the expression; without one: lists them", false, true },
        { "amount", ArgumentType::Number, "blend it in: 0 to 1, or more" }, { "key", ArgumentType::Boolean, "key its parameters at the playhead" },
        { "save", ArgumentType::Boolean, "save every value that is not at rest" }, { "mirror", ArgumentType::String, "save it for the other side under this name" },
        { "rename", ArgumentType::String, "its new name" }, { "remove", ArgumentType::Boolean, "delete it" }, clip, time, rig };
    command.examples = { "animation expression", "animation expression Smile --save", "animation expression Smile --amount 0.6 --key --time 1", "animation expression \"Wink L\" --mirror \"Wink R\"" };
    command.changesData = true;
    RegisterEditorCommand(command, Expressions);

    command = {};
    command.name = "animation.control-panel";
    command.help = "Shows or hides a panel's controls in the view, or looks at them.";
    command.arguments = { { "panel", ArgumentType::String, "the panel's name", true, true }, { "hide", ArgumentType::Boolean, "hide it instead" },
        { "view", ArgumentType::Boolean, "only turn the view to it, from the front" }, rig };
    command.examples = { "animation control-panel Body --hide", "animation control-panel Face --view" };
    command.changesData = true;
    RegisterEditorCommand(command, Panel);

    const CommandArgument fields{ "changes", ArgumentType::String, "field=value; without one: lists the fields", false, true, true };
    command = {};
    command.name = "animation.control-rig";
    command.help = "Lists or changes the control rig's setup: parameters, panels, controls (shape, place, color) and drivers.";
    command.arguments = { fields, { "filter", ArgumentType::String, "only fields with this in the name or value" }, rig };
    command.examples = { "animation control-rig --filter controls.0", "animation control-rig controls.0.shape=Diamond controls.0.size=0.2" };
    command.changesData = true;
    RegisterEditorCommand(command, Setup);
}
}
