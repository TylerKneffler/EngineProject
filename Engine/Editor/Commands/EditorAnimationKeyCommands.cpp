#include "pch.h"
#include "Editor/Commands/EditorCommandAnimation.h"

#include "Core/Components/Animation/AnimationManager.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Scene/Object.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Core/Animation/AnimationClipEditing.h"
#include "Editor/Core/Animation/AnimationClipMapping.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <tuple>

// Keys, poses, limb IK and bone mappings of the open animation. Keys are data:
// 'animation keys <bone>' prints what 'animation key-set --keys' reads.
namespace Engine::Editor
{
using namespace Engine::Commands;
using Engine::Core::Object;
using Channel = Engine::Model::AnimationChannel;
using Clip = Engine::Model::AnimationClip;

namespace
{
JsonValue Rounded(const glm::dvec3& value) { return Vector(glm::round(value * 1e4) / 1e4); }
double RoundTime(float time) { return std::round(static_cast<double>(time) * 1e4) / 1e4; }
std::string Seconds(float time) { return NumberText(RoundTime(time)) + " s"; }

// A channel's value at a key of its own.
std::optional<glm::vec4> KeyValue(const Clip& clip, unsigned node, Channel::Path path, float time)
{
    for (const auto& channel : clip.channels)
    {
        if (channel.nodeIndex != node || channel.path != path || channel.valueWidth > 4) continue;
        const bool cubic = channel.interpolation == Channel::Interpolation::CubicSpline;
        const size_t stride = channel.valueWidth * (cubic ? 3u : 1u), offset = cubic ? channel.valueWidth : 0u;
        for (size_t key = 0; key < channel.times.size() && (key + 1) * stride <= channel.values.size(); ++key)
            if (std::abs(channel.times[key] - time) <= 1e-4f)
            {
                glm::vec4 value(0.f);
                for (unsigned component = 0; component < channel.valueWidth; ++component)
                    value[static_cast<int>(component)] = channel.values[key * stride + offset + component];
                return value;
            }
    }
    return std::nullopt;
}

// A bone, or the control whose keys these are.
std::string KeyedName(const AnimationEditing& target, const Clip& clip, unsigned node)
{
    const auto* track = AnimationClipEditing::ParameterTrack(clip, node);
    return track ? track->name : target.BoneName(node);
}

JsonValue DescribeKey(const AnimationEditing& target, const Clip& clip, unsigned node, float time)
{
    namespace Curve = Engine::Model::AnimationCurve;
    JsonValue key = JsonValue::MakeObject();
    const auto* track = AnimationClipEditing::ParameterTrack(clip, node);
    key.Set(track ? "control" : "bone", JsonValue(KeyedName(target, clip, node)));
    key.Set("time", JsonValue(RoundTime(time)));
    const auto ease = [&](const std::vector<float>& times, const auto& of)
    {
        for (size_t i = 0; i < times.size(); ++i)
            if (std::abs(times[i] - time) <= 1e-4f && of(i) != Engine::Model::KeyEase::Linear) key.Set("ease", JsonValue(Curve::EaseName(of(i))));
    };
    if (track)
    {
        for (size_t i = 0; i < std::min(track->times.size(), track->weights.size()); ++i)
            if (std::abs(track->times[i] - time) <= 1e-4f)
            {
                key.Set("value", Tidy(JsonValue(track->weights[i])));
                if (Curve::EaseOf(*track, i) == Engine::Model::KeyEase::Free)
                    key.Set("in", Tidy(JsonValue(track->eases[i].in))).Set("out", Tidy(JsonValue(track->eases[i].out)));
            }
        ease(track->times, [&](size_t i) { return Curve::EaseOf(*track, i); });
        return key;
    }
    for (const auto& channel : clip.channels)
        if (channel.nodeIndex == node && channel.path != Channel::Path::Weights) ease(channel.times, [&](size_t i) { return Curve::EaseOf(channel, i); });
    if (const auto value = KeyValue(clip, node, Channel::Path::Translation, time)) key.Set("position", Rounded(glm::dvec3(*value)));
    if (const auto value = KeyValue(clip, node, Channel::Path::Rotation, time))
        key.Set("rotation", Degrees(glm::eulerAngles(glm::normalize(glm::quat(value->w, value->x, value->y, value->z)))));
    if (const auto value = KeyValue(clip, node, Channel::Path::Scale, time)) key.Set("scale", Rounded(glm::dvec3(*value)));
    for (const auto& channel : clip.channels)
        if (channel.nodeIndex == node && channel.path == Channel::Path::Skew)
            if (std::any_of(channel.times.begin(), channel.times.end(), [&](float at) { return std::abs(at - time) <= 1e-4f; })) key.Set("skew", JsonValue(true));
    return key;
}

// ---- Choosing keys --------------------------------------------------------------

std::vector<CommandArgument> RangeArguments()
{
    return { { "bones", ArgumentType::String, "only these bones", false, true, true },
        { "controls", ArgumentType::String, "only these parameters of the control rig", false, false, true }, ClipArgument(), RigArgument(),
        { "time", ArgumentType::Number, "the keys at this time of the clip, in seconds" },
        { "from", ArgumentType::Number, "the keys from this time" }, { "to", ArgumentType::Number, "the keys up to this time" } };
}

// The keys RangeArguments name, as the timeline's selection. False with the
// reason in target.error.
bool SelectKeys(AnimationEditing& target, const CommandArguments& arguments, int& clip, bool needRange)
{
    clip = target.Ok() ? target.FindClip(arguments.String("clip")) : -1;
    if (clip < 0) return false;
    if (needRange && !arguments.Has("time") && !arguments.Has("from") && !arguments.Has("to") && !arguments.Has("bones") && !arguments.Has("controls"))
    {
        target.error = "Say which keys: bones, --controls, --time, or --from and --to.";
        return false;
    }
    const Clip& stored = target.Clips()[static_cast<size_t>(clip)];
    std::vector<unsigned> nodes;
    for (const auto& name : arguments.Strings("bones"))
    {
        const auto bone = target.FindBone(name);
        if (!bone.joint) return false;
        nodes.push_back(bone.node);
    }
    for (const auto& name : arguments.Strings("controls"))
    {
        std::vector<std::string> names;
        const size_t before = nodes.size();
        for (size_t index = 0; index < stored.rigParameters.size(); ++index)
        {
            if (Lower(stored.rigParameters[index].name) == Lower(name)) nodes.push_back(AnimationClipEditing::ParameterNode(index));
            if (!stored.rigParameters[index].times.empty()) names.push_back(stored.rigParameters[index].name);
        }
        if (nodes.size() > before) continue;
        target.error = stored.clipName + " has no keys of a control '" + name + "'." + (names.empty() ? " No control is keyed in it." : Similar(names, name));
        return false;
    }
    if (nodes.empty())
    {
        for (size_t index = 0; index < stored.rigParameters.size(); ++index) nodes.push_back(AnimationClipEditing::ParameterNode(index));
        for (const auto& channel : stored.channels) if (channel.path != Channel::Path::Weights) nodes.push_back(channel.nodeIndex);
        for (const auto& controller : stored.controllers) nodes.push_back(controller.node);
    }
    std::sort(nodes.begin(), nodes.end());
    nodes.erase(std::unique(nodes.begin(), nodes.end()), nodes.end());
    const float from = static_cast<float>(arguments.Has("time") ? arguments.Number("time") : arguments.Number("from", 0.)) - 6e-4f;
    const float to = static_cast<float>(arguments.Has("time") ? arguments.Number("time") : arguments.Number("to", 1e9)) + 6e-4f;
    auto& selected = target.document->selectedKeys;
    selected.clear();
    for (const unsigned node : nodes)
        for (const float time : AnimationClipEditing::KeyTimes(stored, node))
            if (time >= from && time <= to) selected.push_back({ target.track->index, clip, node, time });
    if (!selected.empty()) return true;
    target.error = stored.clipName + " has no such keys. 'engine animation keys' lists them.";
    return false;
}

CommandOutcome List(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    int clip = -1;
    // Reading leaves the editor's selection alone.
    const auto selection = target.document->selectedKeys;
    const bool found = SelectKeys(target, arguments, clip, false);
    const auto keys = target.document->selectedKeys;
    target.document->selectedKeys = selection;
    if (!found) return clip < 0 || arguments.Has("bones") || arguments.Has("controls") ? CommandResult::Failure(target.error) : CommandResult::Success(target.error);
    const Clip& stored = target.Clips()[static_cast<size_t>(clip)];
    JsonValue data = JsonValue::MakeObject();
    data.Set("clip", JsonValue(stored.clipName));
    std::string text = stored.clipName + ", " + Seconds(stored.duration);
    JsonValue list = JsonValue::MakeArray();
    if (arguments.Has("bones") || arguments.Has("controls") || arguments.Has("time"))
    {
        for (const auto& key : keys)
        {
            JsonValue item = DescribeKey(target, stored, key.nodeIndex, key.time);
            text += "\n" + KeyedName(target, stored, key.nodeIndex) + "  " + Seconds(key.time);
            for (const char* part : { "position", "rotation", "scale", "value", "ease", "in", "out" })
                if (item.Has(part)) text += "  " + std::string(part) + " " + ValueText(item[part]);
            list.Push(std::move(item));
        }
        data.Set("keys", std::move(list));
        return CommandResult::Success(text, std::move(data));
    }
    // Every bone: its number of keys and their span.
    std::map<unsigned, std::vector<float>> byNode;
    for (const auto& key : keys) byNode[key.nodeIndex].push_back(key.time);
    for (const auto& [node, times] : byNode)
    {
        JsonValue item = JsonValue::MakeObject();
        item.Set(AnimationClipEditing::ParameterTrack(stored, node) ? "control" : "bone", JsonValue(KeyedName(target, stored, node)));
        item.Set("keys", JsonValue(static_cast<int>(times.size())));
        item.Set("first", JsonValue(RoundTime(times.front())));
        item.Set("last", JsonValue(RoundTime(times.back())));
        text += "\n" + KeyedName(target, stored, node) + "  " + Counted(times.size(), "key") + ", " + Seconds(times.front()) + " to " + Seconds(times.back());
        list.Push(std::move(item));
    }
    data.Set("bones", std::move(list));
    return CommandResult::Success(text + "\nName bones or a --time for the values.", std::move(data));
}

// ---- Setting keys -----------------------------------------------------------------

struct NewKey
{
    unsigned node = 0;
    float time = 0.f;
    std::optional<glm::vec3> position, rotation, scale;     // rotation in degrees
};

bool ReadKey(AnimationEditing& target, const JsonValue& item, NewKey& key)
{
    const auto fail = [&](const std::string& reason)
    {
        target.error = "Key " + Engine::Serialization::JsonWriteCompact(item) + ": " + reason;
        return false;
    };
    if (!item.IsObject() || !item.Has("bone") || !item["bone"].IsString() || !item.Has("time") || !item["time"].IsNumber())
        return fail("needs a bone and a time, like {\"bone\": \"Head\", \"time\": 0.5, \"rotation\": [0, 30, 0]}.");
    const auto bone = target.FindBone(item["bone"].AsString());
    if (!bone.joint) return false;
    key.node = bone.node;
    key.time = item["time"].AsFloat();
    if (!std::isfinite(key.time) || key.time < 0.f || key.time > 3600.f) return fail("the time is from 0 to 3600 seconds.");
    for (const auto& [name, value] : { std::pair{ "position", &key.position }, std::pair{ "rotation", &key.rotation }, std::pair{ "scale", &key.scale } })
    {
        if (!item.Has(name)) continue;
        glm::dvec3 read;
        const JsonValue& given = item[name];
        if (!ParseVector(given.IsString() ? given.AsString() : Engine::Serialization::JsonWriteCompact(given), read))
            return fail("its " + std::string(name) + " needs three numbers.");
        *value = glm::vec3(read);
    }
    if (!key.position && !key.rotation && !key.scale) return fail("has no position, rotation or scale.");
    return true;
}

CommandOutcome SetKeys(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    const int clip = target.Ok() ? target.FindClip(arguments.String("clip")) : -1;
    if (clip < 0 || !target.CanKey(clip)) return CommandResult::Failure(target.error);
    const bool listed = arguments.Has("keys") || arguments.Has("file");
    if (listed ? arguments.Has("bone") || (arguments.Has("keys") && arguments.Has("file")) : !arguments.Has("bone") || !arguments.Has("time"))
        return CommandResult::Failure("Give --keys, --file, or --bone with --time.", UsageError);

    // Without values: the pose shown at that time, as the editor's key button.
    if (!listed && !arguments.Has("position") && !arguments.Has("rotation") && !arguments.Has("scale"))
    {
        const auto bone = target.FindBone(arguments.String("bone"));
        if (!bone.joint) return CommandResult::Failure(target.error, UsageError);
        const float time = static_cast<float>(arguments.Number("time"));
        if (!(time >= 0.f) || time > 3600.f) return CommandResult::Failure("--time is from 0 to 3600 seconds.", UsageError);
        target.Begin(clip);
        if (!target.SetTime(clip, time)) return CommandResult::Failure(target.error);
        if (!target.KeyPose({ bone.joint })) return CommandResult::Failure(target.Reason("The pose could not be keyed."));
        return target.Finish("Keyed " + bone.joint->name + " as it is at " + Seconds(time) + ".");
    }

    JsonValue items;
    if (arguments.Has("file"))
    {
        try { items = Engine::Serialization::JsonParseFile(context.ResolvePath(arguments.String("file"), arguments.callerDirectory)); }
        catch (const std::exception& error) { return CommandResult::Failure("Could not read the keys: " + std::string(error.what())); }
    }
    else if (listed) items = arguments.Values()["keys"];
    else
    {
        items = JsonValue::MakeObject();
        for (const char* name : { "bone", "time", "position", "rotation", "scale" })
            if (arguments.Has(name)) items.Set(name, arguments.Values()[name]);
    }
    // What 'animation keys --json' gives has them under "keys".
    if (items.IsObject() && items.Has("keys")) { const JsonValue inner = items["keys"]; items = inner; }
    if (items.IsObject())
    {
        JsonValue one = JsonValue::MakeArray();
        one.Push(items);
        items = std::move(one);
    }
    if (!items.IsArray() || !items.ArraySize())
        return CommandResult::Failure("The keys are a JSON array of {bone, time, position, rotation, scale}.", UsageError);
    std::vector<NewKey> keys(items.ArraySize());
    for (size_t index = 0; index < keys.size(); ++index)
        if (!ReadKey(target, items.ArrayAt(index), keys[index])) return CommandResult::Failure(target.error, UsageError);

    target.Begin(clip);
    auto before = target.Clips();
    auto& stored = target.track->sourceManager->clips[static_cast<size_t>(clip)];
    const auto* model = target.track->poseSkeleton->ResolveModel();
    for (const NewKey& key : keys)
    {
        // Only what was given: a rotation key leaves the bone's other channels alone.
        if (key.position) AnimationClipEditing::UpsertChannel(stored, key.node, Channel::Path::Translation, key.time, &key.position->x, 3);
        if (key.rotation)
        {
            const glm::quat rotation = glm::normalize(glm::quat(glm::radians(*key.rotation)));
            const float values[]{ rotation.x, rotation.y, rotation.z, rotation.w };
            AnimationClipEditing::UpsertChannel(stored, key.node, Channel::Path::Rotation, key.time, values, 4);
        }
        if (key.scale) AnimationClipEditing::UpsertChannel(stored, key.node, Channel::Path::Scale, key.time, &key.scale->x, 3);
        stored.duration = std::max(stored.duration, key.time);
        for (auto& channel : stored.channels)
            if (channel.nodeIndex == key.node && channel.targetPath.empty())
                channel.targetPath = AnimationClipMapping::NodePath(*model, key.node);
    }
    const std::string name = stored.clipName;
    target.Record(std::move(before));
    return target.Finish("Set " + Counted(keys.size(), "key") + " in " + name + ".");
}

CommandOutcome RemoveKeys(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    int clip = -1;
    if (!SelectKeys(target, arguments, clip, true)) return CommandResult::Failure(target.error);
    const size_t count = target.document->selectedKeys.size();
    target.Begin(clip);
    if (!target.DeleteKeys()) return CommandResult::Failure(target.Reason("The keys could not be removed."));
    return target.Finish("Removed " + Counted(count, "key") + ".");
}

CommandOutcome MoveKeys(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    int clip = -1;
    if (!SelectKeys(target, arguments, clip, true)) return CommandResult::Failure(target.error);
    const size_t count = target.document->selectedKeys.size();
    const float by = static_cast<float>(arguments.Number("by"));
    target.Begin(clip);
    if (!target.MoveKeys(by))
        return CommandResult::Failure("The keys cannot move by " + Seconds(by) + ": one would land before 0 or on another key.");
    return target.Finish("Moved " + Counted(count, "key") + " by " + Seconds(by) + ".");
}

CommandOutcome CopyKeys(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    int clip = -1;
    if (!SelectKeys(target, arguments, clip, true)) return CommandResult::Failure(target.error);
    const int to = arguments.Has("to-clip") ? target.FindClip(arguments.String("to-clip")) : clip;
    if (to < 0) return CommandResult::Failure(target.error);
    const double at = arguments.Number("at");
    if (!(at >= 0.) || at > 3600.) return CommandResult::Failure("--at is from 0 to 3600 seconds.", UsageError);
    const size_t count = target.document->selectedKeys.size();
    target.Begin(clip);
    if (!target.CopyKeys()) return CommandResult::Failure("Only keys of bones and controls can be copied, not controller keys.");
    target.document->pasteClipIndex = to;
    if (!target.SetTime(to, static_cast<float>(at))) return CommandResult::Failure(target.error);
    if (!target.PasteKeys(arguments.Flag("mirror"))) return CommandResult::Failure(target.Reason("The keys could not be pasted."));
    return target.Finish("Copied " + Counted(count, "key") + " to " + target.Clips()[static_cast<size_t>(to)].clipName + " from " +
        Seconds(static_cast<float>(at)) + ".");
}

CommandOutcome EaseKeys(EditorCommandContext& context, const CommandArguments& arguments)
{
    const auto ease = Engine::Model::AnimationCurve::EaseFromName(arguments.String("ease"));
    if (!ease) return CommandResult::Failure("The ease is Linear, Smooth, Flat, Hold or Free.", UsageError);
    std::optional<glm::vec2> slopes;
    if (arguments.Has("in") || arguments.Has("out"))
    {
        if (*ease != Engine::Model::KeyEase::Free) return CommandResult::Failure("--in and --out are the slopes of Free keys.", UsageError);
        // One slope alone goes straight through the key.
        const double in = arguments.Number(arguments.Has("in") ? "in" : "out"), out = arguments.Number(arguments.Has("out") ? "out" : "in");
        slopes = glm::vec2(static_cast<float>(in), static_cast<float>(out));
        if (!std::isfinite(slopes->x) || !std::isfinite(slopes->y)) return CommandResult::Failure("--in and --out are numbers, in value per second.", UsageError);
    }
    AnimationEditing target(context, arguments);
    int clip = -1;
    if (!SelectKeys(target, arguments, clip, true)) return CommandResult::Failure(target.error);
    const size_t count = target.document->selectedKeys.size();
    target.Begin(clip);
    const std::string name = Engine::Model::AnimationCurve::EaseName(*ease);
    if (!target.EaseKeys(*ease, slopes)) return CommandResult::Success("The " + std::string(count == 1 ? "key is " : "keys are ") + name + " already.");
    return target.Finish("Made " + Counted(count, "key") + " " + name + ".");
}

// ---- Poses --------------------------------------------------------------------------

// --clip and --time: where the pose is read or keyed. Without them the playhead stays.
bool GoTo(AnimationEditing& target, const CommandArguments& arguments, int& clip)
{
    clip = -1;
    if (!target.Ok()) return false;
    if (arguments.Has("clip") || arguments.Has("time"))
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

// The preview plays the timeline: a clip that is not on it has no pose there.
bool Shows(AnimationEditing& target, int clip)
{
    if (clip < 0 || target.PlacementOf(clip).onTimeline) return true;
    const auto& name = target.Clips()[static_cast<size_t>(clip)].clipName;
    target.error = name + " is not on the timeline, so its pose is not shown. 'engine animation layer \"" + name + "\" --primary' puts it there.";
    return false;
}

CommandOutcome ShowPose(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    int clip = -1;
    if (!GoTo(target, arguments, clip)) return CommandResult::Failure(target.error);
    if (!Shows(target, clip)) return CommandResult::Failure(target.error);
    std::vector<AnimationEditing::Bone> bones;
    for (const auto& name : arguments.Strings("bones"))
    {
        bones.push_back(target.FindBone(name));
        if (!bones.back().joint) return CommandResult::Failure(target.error, UsageError);
    }
    const auto& joints = target.track->poseSkeleton->ResolveJoints();
    const auto& nodes = target.track->poseSkeleton->jointNodes;
    if (bones.empty())
        for (size_t index = 0; index < joints.size() && index < nodes.size(); ++index)
            if (joints[index]) bones.push_back({ index, nodes[index], joints[index] });
    std::string text = "At " + Seconds(target.document->playheadSeconds) + " of the timeline, relative to the parent:";
    JsonValue list = JsonValue::MakeArray();
    for (const auto& bone : bones)
    {
        const auto& transform = bone.joint->transform;
        JsonValue item = JsonValue::MakeObject();
        item.Set("bone", JsonValue(bone.joint->name));
        item.Set("node", JsonValue(static_cast<int>(bone.node)));
        item.Set("position", Rounded(transform.position));
        item.Set("rotation", Degrees(transform.rotation));
        item.Set("scale", Rounded(glm::dvec3(transform.scale)));
        item.Set("world", Rounded(transform.GetWorldPositionD()));
        // What the character's own control rig gives the skin besides: the three axes, in the bone's own space.
        if (const auto& skews = target.track->poseSkeleton->jointSkews; bone.index < skews.size() && skews[bone.index] != glm::mat4(1.f))
        {
            JsonValue axes = JsonValue::MakeArray();
            for (int axis = 0; axis < 3; ++axis) axes.Push(Rounded(glm::dvec3(skews[bone.index][axis])));
            item.Set("skew", std::move(axes));
        }
        text += "\n" + bone.joint->name + "  position " + ValueText(item["position"]) + "  rotation " + ValueText(item["rotation"]) +
            "  in the world " + ValueText(item["world"]);
        list.Push(std::move(item));
    }
    JsonValue data = JsonValue::MakeObject();
    data.Set("time", JsonValue(RoundTime(target.document->playheadSeconds)));
    data.Set("bones", std::move(list));
    return CommandResult::Success(text, std::move(data));
}

// A saved pose by name or by number from 1; -1 with the reason in error.
int FindPose(AnimationEditing& target, const std::string& text)
{
    const auto& poses = target.track->poses;
    std::vector<std::string> names;
    for (size_t index = 0; index < poses.size(); ++index)
    {
        names.push_back(poses[index].name);
        if (Lower(poses[index].name) == Lower(text) || std::to_string(index + 1) == text) return static_cast<int>(index);
    }
    target.error = names.empty() ? "The rig has no saved pose. 'engine animation pose-capture <name>' saves one."
        : "No pose '" + text + "'. The rig has " + Joined(names) + ".";
    return -1;
}

CommandOutcome ListPoses(EditorCommandContext& context, const CommandArguments& arguments)
{
    const AnimationEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    std::string text;
    JsonValue list = JsonValue::MakeArray();
    for (const auto& pose : target.track->poses)
    {
        JsonValue item = JsonValue::MakeObject();
        item.Set("name", JsonValue(pose.name));
        item.Set("bones", JsonValue(static_cast<int>(pose.joints.size())));
        list.Push(std::move(item));
        text += std::to_string(list.ArraySize()) + "  " + pose.name + "  " + Counted(pose.joints.size(), "bone") + "\n";
    }
    JsonValue data = JsonValue::MakeObject();
    data.Set("poses", std::move(list));
    data.Set("mirrorPairs", JsonValue(static_cast<int>(target.track->symmetryPairs.size())));
    return CommandResult::Success(text.empty() ? "The rig has no saved pose." : text, std::move(data));
}

CommandOutcome CapturePose(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    int clip = -1;
    if (!GoTo(target, arguments, clip)) return CommandResult::Failure(target.error);
    if (!Shows(target, clip)) return CommandResult::Failure(target.error);
    const std::string name = arguments.String("name");
    for (const auto& pose : target.track->poses)
        if (Lower(pose.name) == Lower(name)) return CommandResult::Failure("The rig has a pose '" + pose.name + "' already.");
    std::unordered_set<unsigned> nodes;
    for (const auto& text : arguments.Strings("bones"))
    {
        const auto bone = target.FindBone(text);
        if (!bone.joint) return CommandResult::Failure(target.error, UsageError);
        nodes.insert(bone.node);
    }
    auto pose = target.CapturePose(name, nodes.empty() ? nullptr : &nodes);
    if (pose.joints.empty()) return CommandResult::Failure("The rig has no bones to save.");
    const size_t count = pose.joints.size();
    target.track->poses.push_back(std::move(pose));
    target.RigChanged();
    return target.Finish("Saved the pose " + name + " of " + Counted(count, "bone") + " in the rig.");
}

CommandOutcome ApplyPose(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    const int index = target.Ok() ? FindPose(target, arguments.String("pose")) : -1;
    if (index < 0) return CommandResult::Failure(target.error);
    const double blend = arguments.Number("blend", 1.);
    if (!(blend >= 0.) || blend > 1.) return CommandResult::Failure("--blend is 0 to 1.", UsageError);
    if (arguments.Flag("mirror") && target.track->symmetryPairs.empty())
        return CommandResult::Failure("The rig has no left/right bone pairs to mirror with. Add them in the Animation Editor's Left/right bone map.");
    int clip = -1;
    if (!GoTo(target, arguments, clip)) return CommandResult::Failure(target.error);
    // The panel's own choices come back afterwards.
    auto& document = *target.document;
    const auto panel = std::make_tuple(document.poseBlend, document.poseMirror, document.poseKeyResult);
    document.poseBlend = static_cast<float>(blend);
    document.poseMirror = arguments.Flag("mirror");
    document.poseKeyResult = !arguments.Flag("preview");
    const auto pose = target.track->poses[static_cast<size_t>(index)];
    const bool applied = target.ApplyPose(pose);
    std::tie(document.poseBlend, document.poseMirror, document.poseKeyResult) = panel;
    if (!applied) return CommandResult::Failure(target.Reason("None of the pose's bones are in this rig."));
    if (arguments.Flag("preview"))
        return CommandResult::Success("Showing " + pose.name + "; nothing is keyed, and moving the playhead drops it.");
    return target.Finish("Keyed the pose " + pose.name + " at " + Seconds(document.playheadSeconds) + " of the timeline.");
}

CommandOutcome RemovePose(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    const int index = target.Ok() ? FindPose(target, arguments.String("pose")) : -1;
    if (index < 0) return CommandResult::Failure(target.error);
    target.Begin();
    const std::string name = target.track->poses[static_cast<size_t>(index)].name;
    target.track->poses.erase(target.track->poses.begin() + index);
    target.document->selectedPose = -1;
    target.RigChanged();
    return target.Finish("Removed the pose " + name + ".");
}

// ---- Limb IK ------------------------------------------------------------------------

CommandOutcome KeyLimb(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    const auto bone = target.Ok() ? target.FindBone(arguments.String("tip")) : AnimationEditing::Bone{};
    if (!bone.joint) return CommandResult::Failure(target.error);
    const auto& joints = target.track->poseSkeleton->ResolveJoints();
    const auto isJoint = [&](const Object* object)
    { return object && std::find(joints.begin(), joints.end(), object) != joints.end(); };
    Object* lower = bone.joint->Parent;
    Object* upper = lower ? lower->Parent : nullptr;
    if (!isJoint(lower) || !isJoint(upper))
        return CommandResult::Failure(bone.joint->name + " needs two bones above it, like a hand or a foot.", UsageError);
    glm::dvec3 goal(0.), pole(0.), rotation(0.);
    for (const auto& [name, value] : { std::pair{ "target", &goal }, std::pair{ "pole", &pole }, std::pair{ "rotation", &rotation } })
        if (arguments.Has(name) && !ParseVector(arguments.String(name), *value))
            return CommandResult::Failure("--" + std::string(name) + " needs three numbers: 0,1,0.", UsageError);
    const double blend = arguments.Number("blend", 1.);
    if (!(blend >= 0.) || blend > 1.) return CommandResult::Failure("--blend is 0 (the bone keys) to 1 (the target).", UsageError);
    int clip = -1;
    if (!GoTo(target, arguments, clip)) return CommandResult::Failure(target.error);
    auto& document = *target.document;
    clip = target.FindClip(arguments.String("clip"));
    if (clip < 0 || !target.CanKey(clip)) return CommandResult::Failure(target.error);
    document.selectedBone = static_cast<int>(bone.index);
    target.ReadLimb(*upper, *lower, *bone.joint, bone.node);
    const std::string change = arguments.String("switch");
    if (!change.empty()) document.ikBlend = change == "ik" ? 1.f : 0.f;
    else if (arguments.Has("blend") || document.ikBlend == 0.f) document.ikBlend = static_cast<float>(blend);
    if (arguments.Has("target")) document.ikTarget = glm::vec3(goal);
    if (arguments.Has("pole")) document.ikPole = glm::vec3(pole);
    if (arguments.Has("rotation")) document.ikTargetRotation = glm::radians(glm::vec3(rotation));
    using Space = Clip::LimbKey::Space;
    const std::string space = arguments.String("space");
    if (!space.empty())
    {
        document.ikSpace = space == "local" ? Space::Local : space == "world" ? Space::World : Space::Body;
        document.ikSpaceNode = -1;
    }
    if (!target.KeyLimb(*upper, *lower, *bone.joint, !change.empty()))
        return CommandResult::Failure(target.Reason("The limb could not be keyed."));
    return target.Finish("Keyed " + upper->name + ", " + lower->name + ", " + bone.joint->name +
        (change.empty() ? " to its target." : change == "ik" ? " to follow a target from here." : " to follow its bone keys from here.") +
        " 'engine animation bake' turns targets into bone keys.");
}

CommandOutcome Bake(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    const int clip = target.Ok() ? target.FindClip(arguments.String("clip")) : -1;
    if (clip < 0) return CommandResult::Failure(target.error);
    const std::string name = target.Clips()[static_cast<size_t>(clip)].clipName;
    const Clip& stored = target.Clips()[static_cast<size_t>(clip)];
    if (stored.limbs.empty() && stored.controllers.empty()) return CommandResult::Failure(name + " has no limb or controller keys to bake.");
    // The bake samples the primary animation alone.
    if (!target.PlacementOf(clip).primary)
        return CommandResult::Failure(name + " must be the primary animation to bake: 'engine animation layer " +
            std::to_string(clip + 1) + " --primary'.");
    if (!target.CanKey(clip)) return CommandResult::Failure(target.error);
    target.Begin(clip);
    if (!target.Bake()) return CommandResult::Failure(target.Reason("The clip could not be baked."));
    return target.Finish("Baked the targets of " + name + " into bone keys, 30 per second.");
}

CommandOutcome ReduceKeys(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    const int clip = target.Ok() ? target.FindClip(arguments.String("clip")) : -1;
    if (clip < 0) return CommandResult::Failure(target.error);
    // The errors shown in the editor, unless given here.
    auto reduction = target.document->keyReduction;
    reduction.rotationDegrees = static_cast<float>(arguments.Number("rotation-error", reduction.rotationDegrees));
    reduction.positionPercent = static_cast<float>(arguments.Number("position-error", reduction.positionPercent));
    reduction.valuePercent = static_cast<float>(arguments.Number("value-error", reduction.valuePercent));
    const bool preview = arguments.Flag("preview");
    target.Begin(clip);
    Engine::Model::AnimationKeyReduction::Count count;
    if (!target.ReduceKeys(reduction, !preview, count)) return CommandResult::Failure(target.Reason("The keys could not be reduced."));
    JsonValue data = JsonValue::MakeObject();
    data.Set("before", JsonValue(static_cast<double>(count.before)));
    data.Set("after", JsonValue(static_cast<double>(count.after)));
    const std::string text = target.Clips()[static_cast<size_t>(clip)].clipName + (preview ? ": would keep " : ": kept ") +
        std::to_string(count.after) + " of " + std::to_string(count.before) + " keys.";
    return preview || count.before == count.after ? CommandResult::Success(text, std::move(data)) : target.Finish(text, std::move(data));
}

// ---- Bone mappings --------------------------------------------------------------------

CommandOutcome Mapping(EditorCommandContext& context, const CommandArguments& arguments)
{
    AnimationEditing target(context, arguments);
    const int clip = target.Ok() ? target.FindClip(arguments.String("clip")) : -1;
    if (clip < 0) return CommandResult::Failure(target.error);
    const auto* model = target.track->poseSkeleton->ResolveModel();
    if (!model) return CommandResult::Failure("The rig has no model.");
    const auto bones = AnimationClipMapping::RigNodes(*target.track->poseSkeleton);
    const bool assign = arguments.Has("channel") || arguments.Has("bone"), confirm = arguments.Flag("confirm");
    if (assign && (confirm || !arguments.Has("channel") || !arguments.Has("bone")))
        return CommandResult::Failure("Give --confirm, or --channel and --bone together.", UsageError);
    if (confirm)
    {
        target.Begin(clip);
        if (!target.ConfirmMappings())
            return CommandResult::Failure("No channel has only its bone path missing. Assign them with --channel and --bone.");
    }
    else if (assign)
    {
        const auto bone = target.FindBone(arguments.String("bone"));
        if (!bone.joint) return CommandResult::Failure(target.error, UsageError);
        const auto found = std::find_if(bones.begin(), bones.end(), [&](const auto& item) { return item.nodeIndex == bone.node; });
        const int channel = arguments.Integer("channel");
        target.Begin(clip);
        if (found == bones.end() || channel < 1 ||
            !target.AssignChannel(clip, static_cast<size_t>(channel - 1), static_cast<size_t>(found - bones.begin())))
            return CommandResult::Failure("Channel " + std::to_string(channel) +
                " could not be assigned: there is no such channel, or it has that bone already.");
    }
    const Clip& stored = target.Clips()[static_cast<size_t>(clip)];
    const auto mapping = AnimationClipMapping::Inspect(stored, bones, AnimationClipMapping::ModelBones(*model));
    using Kind = AnimationClipMapping::IssueKind;
    std::string text;
    JsonValue list = JsonValue::MakeArray();
    for (const auto& issue : mapping.issues)
    {
        const std::string reason = issue.kind == Kind::Unidentified ? "no bone path; --confirm accepts its index"
            : issue.kind == Kind::Ambiguous ? "several bones fit" : issue.kind == Kind::IndexMismatch ? "its index is another bone" : "no such bone";
        const std::string path = issue.targetPath.empty() ? "#" + std::to_string(issue.nodeIndex) : issue.targetPath;
        JsonValue item = JsonValue::MakeObject();
        item.Set("channel", JsonValue(static_cast<int>(issue.channelIndex) + 1));
        item.Set("bone", JsonValue(path));
        item.Set("reason", JsonValue(reason));
        list.Push(std::move(item));
        text += "\n" + std::to_string(issue.channelIndex + 1) + "  " + path + "  " + reason;
    }
    JsonValue data = JsonValue::MakeObject();
    data.Set("issues", std::move(list));
    const std::string summary = stored.clipName + (mapping.issues.empty() ? std::string(": every channel has its bone.")
        : ": " + Counted(mapping.issues.size(), "channel") + " without a bone." + text);
    return confirm || assign ? target.Finish(summary, std::move(data)) : CommandResult::Success(summary, std::move(data));
}

void Add(const char* name, const char* help, std::vector<CommandArgument> arguments, EditorCommandHandler handler,
    std::vector<std::string> examples = {}, bool changes = true, bool confirm = false)
{
    Command command;
    command.name = name;
    command.help = help;
    command.arguments = std::move(arguments);
    command.examples = std::move(examples);
    command.changesData = changes;
    command.needsConfirmation = confirm;
    RegisterEditorCommand(std::move(command), std::move(handler));
}
}

void RegisterAnimationKeyCommands()
{
    const CommandArgument rig = RigArgument(), clip = ClipArgument();
    const CommandArgument time{ "time", ArgumentType::Number, "where in the clip, in seconds (the playhead)" };
    const CommandArgument bones{ "bones", ArgumentType::String, "only these bones", false, true, true };
    const CommandArgument pose{ "pose", ArgumentType::String, "its name or number in 'animation poses'", true, true };

    Add("animation.keys", "Lists a clip's keys; with bones or a time, their values.", RangeArguments(), List,
        { "animation keys", "animation keys Head --json" }, false);
    Add("animation.key-set", "Sets keys from data: position, rotation (degrees) and scale relative to the parent bone.",
        { { "bone", ArgumentType::String, "the bone, by name or path" }, { "time", ArgumentType::Number, "seconds in the clip" },
            { "position", ArgumentType::String, "x,y,z" }, { "rotation", ArgumentType::String, "x,y,z in degrees" },
            { "scale", ArgumentType::String, "x,y,z" },
            { "keys", ArgumentType::Json, "many: [{\"bone\": .., \"time\": .., \"rotation\": [..]}, ..]" },
            { "file", ArgumentType::Path, "a file with that JSON" }, clip, rig }, SetKeys,
        { "animation key-set --bone Head --time 0.5 --rotation 0,30,0", "animation key-set --clip Wave --file wave_keys.json",
            "animation key-set --bone Head --time 1" });
    Add("animation.key-remove", "Removes keys.", RangeArguments(), RemoveKeys, { "animation key-remove Head --from 1 --to 2" });
    auto move = RangeArguments();
    move.push_back({ "by", ArgumentType::Number, "seconds, below 0 for earlier", true });
    Add("animation.key-move", "Moves keys in time.", std::move(move), MoveKeys, { "animation key-move --from 1 --by 0.25" });
    auto copy = RangeArguments();
    copy.push_back({ "at", ArgumentType::Number, "where the first one goes, in seconds of that clip", true });
    copy.push_back({ "to-clip", ArgumentType::String, "the clip that gets them (the same)" });
    copy.push_back({ "mirror", ArgumentType::Boolean, "keys of controls only, onto the control of the other side" });
    Add("animation.key-copy", "Copies keys to another time or clip.", std::move(copy), CopyKeys,
        { "animation key-copy --from 0 --to 1 --at 1", "animation key-copy Head Neck --at 0 --to-clip Idle",
            "animation key-copy --controls \"Smile L\" --at 0 --mirror" });
    auto ease = RangeArguments();
    ease.insert(ease.begin(), { "ease", ArgumentType::String, "Linear, Smooth, Flat, Hold or Free", true, true });
    ease.push_back({ "in", ArgumentType::Number, "Free keys of controls: value per second before the key" });
    ease.push_back({ "out", ArgumentType::Number, "Free keys of controls: value per second after the key" });
    Add("animation.key-ease", "Sets how keys meet their neighbours: straight, a smooth curve, level, held until the next key, or slopes of their own.",
        std::move(ease), EaseKeys, { "animation key-ease Smooth Head --from 0 --to 2", "animation key-ease Free --controls Jaw --time 1 --in 0 --out 2" });

    Add("animation.pose", "Shows the bones' transforms at the playhead, or at a clip's time.", { bones, clip, time, rig }, ShowPose,
        { "animation pose Head LeftHand --time 0.5" }, false);
    Add("animation.poses", "Lists the rig's saved poses.", { rig }, ListPoses, {}, false);
    Add("animation.pose-capture", "Saves the pose shown now in the rig.",
        { { "name", ArgumentType::String, "its name", true, true }, bones, clip, time, rig }, CapturePose);
    Add("animation.pose-apply", "Keys a saved pose at the playhead, or at a clip's time.",
        { pose, { "blend", ArgumentType::Number, "how much of it, 0 to 1 (1)" }, { "mirror", ArgumentType::Boolean, "swap left and right" },
            { "preview", ArgumentType::Boolean, "only show it" }, clip, time, rig }, ApplyPose,
        { "animation pose-apply Fist --time 0.4 --blend 0.5" });
    Add("animation.pose-remove", "Removes a saved pose. Undo does not bring it back.", { pose, rig }, RemovePose, {}, true, true);

    Add("animation.ik", "Keys a limb (a hand or foot and the two bones above it) to a target, or switches it between target and bone keys.",
        { { "tip", ArgumentType::String, "the hand or foot", true, true },
            { "target", ArgumentType::String, "x,y,z in the preview's world (where it is)" },
            { "pole", ArgumentType::String, "x,y,z the elbow or knee points at" },
            { "rotation", ArgumentType::String, "the tip's, x,y,z in degrees" },
            { "blend", ArgumentType::Number, "0 (bone keys) to 1 (the target)" },
            { "space", ArgumentType::String, "what the target moves with", false, false, false, { "body", "local", "world" } },
            { "switch", ArgumentType::String, "change over here, without a jump", false, false, false, { "ik", "fk" } }, clip, time, rig }, KeyLimb,
        { "animation ik LeftHand --time 0.5 --target 0.3,1.2,0.4", "animation ik LeftFoot --time 1 --switch fk" });
    CommandArgument baked = clip;
    baked.positional = true;
    Add("animation.bake", "Turns a clip's limb and controller targets into bone keys.", { baked, rig }, Bake);
    Add("animation.reduce-keys", "Removes the keys of a clip that lie between their neighbours, such as the samples of an import.",
        { baked, { "rotation-error", ArgumentType::Number, "how far a bone may turn from the motion, in degrees" },
            { "position-error", ArgumentType::Number, "how far it may move, in percent of the model's size" },
            { "value-error", ArgumentType::Number, "how far a scale or a morph may be off, in percent" },
            { "preview", ArgumentType::Boolean, "only count" }, rig }, ReduceKeys,
        { "animation reduce-keys --preview", "animation reduce-keys Walk --rotation-error 0.1" });
    Add("animation.mapping", "Shows the channels of a clip that miss their bone, and repairs them.",
        { clip, { "confirm", ArgumentType::Boolean, "accept the bone indices of channels without a path" },
            { "channel", ArgumentType::Integer, "a channel by its number here" }, { "bone", ArgumentType::String, "the bone it gets" }, rig }, Mapping);
}
}
