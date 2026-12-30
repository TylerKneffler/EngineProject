#include "Core/Components/Animation/ControlRigBake.h"
#include "Core/Components/Animation/ControlRig.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Components/Animation/RigMorphControls.h"
#include "Core/Components/Materials/MaterialPropertyMorph.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Sprite/SpriteWarp.h"
#include "Core/Model/Animation/AnimationCurve.h"
#include "Core/Scene/Object.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <unordered_map>
#include <unordered_set>

namespace Engine::Components::ControlRigBake
{
namespace
{
using Engine::Core::Object;
using Channel = Engine::Model::AnimationChannel;
using Clip = Engine::Model::AnimationClip;
using Target = ControlRig::DriverTarget;
constexpr float BeforeStep = .001f; // seconds; a value that jumps keeps its old one until here

std::vector<float> Merged(std::vector<float> times, const std::vector<float>& more)
{
    times.insert(times.end(), more.begin(), more.end());
    std::sort(times.begin(), times.end());
    times.erase(std::unique(times.begin(), times.end(), [](float a, float b) { return b - a < 1e-5f; }), times.end());
    return times;
}
// A channel's own keys, and the moment before each jump.
std::vector<float> KeysOf(const Channel& channel)
{
    std::vector<float> times = channel.times;
    for (size_t i = 0; i + 1 < channel.times.size(); ++i)
        if (Engine::Model::AnimationCurve::EaseOf(channel, i) == Engine::Model::KeyEase::Hold) times.push_back(std::max(channel.times[i], channel.times[i + 1] - BeforeStep));
    return times;
}
std::string Counted(size_t count, const char* what) { return std::to_string(count) + " " + what + (count == 1 ? "" : "s"); }
}

Result Bake(const ControlRig& rig, Clip& clip, float framesPerSecond, const Engine::Model::AnimationKeyReduction& reduction)
{
    Result result;
    const auto* model = rig.Owner ? rig.Owner->GetComponent<Model>() : nullptr;
    if (!model) { result.message = "Baking needs an object with a Model component."; return result; }
    if (clip.movesRigControls && rig.OwnRig())
    {
        // Its other parameters drive morphs and bones on top.
        result = BakeOwnRig(rig, clip, framesPerSecond, reduction);
        if (!result.done || std::none_of(clip.rigParameters.begin(), clip.rigParameters.end(), [&](const auto& track) { return rig.FindParameter(track.name) && !track.times.empty(); }))
            return result;
        auto more = Bake(rig, clip, framesPerSecond, reduction);
        more.message = result.message + (more.message.empty() ? "" : " " + more.message);
        more.done = true;
        return more;
    }
    std::unordered_map<std::string, const Clip::ComponentMorphTrack*> tracks;
    for (const auto& track : clip.rigParameters)
        if (rig.FindParameter(track.name) && !track.times.empty() && track.times.size() == track.weights.size()) tracks.emplace(track.name, &track);
    if (tracks.empty()) { result.message = clip.clipName + " has no keys of this rig's controls."; return result; }

    const auto valueAt = [&](const ControlRig::Parameter& parameter, float time)
    {
        const auto track = tracks.find(parameter.name);
        return track == tracks.end() ? parameter.value : ControlRig::Sample(parameter, *track->second, time);
    };
    const auto amounts = [&](const ControlRig::Driver& driver, std::optional<float> time)
    {
        const auto* parameter = rig.FindParameter(driver.parameter);
        const auto* gate = driver.gate.empty() ? nullptr : rig.FindParameter(driver.gate);
        if (!parameter || (!driver.gate.empty() && !gate)) return 0.f;
        return rig.Amount(driver, time ? valueAt(*parameter, *time) : parameter->value, gate, !gate ? 0.f : time ? valueAt(*gate, *time) : gate->value);
    };
    // What the clip changes, with every driver of it: they work together.
    std::map<std::pair<Target, std::string>, std::vector<const ControlRig::Driver*>> targets;
    std::unordered_set<std::string> correctiveGates;
    for (const auto& driver : rig.drivers)
        if (driver.source == ControlRig::DriverSource::Parameter) targets[{ driver.kind, driver.target }].push_back(&driver);
        else if (tracks.count(driver.gate)) correctiveGates.insert(driver.gate);
    for (auto it = targets.begin(); it != targets.end();)
        it = std::any_of(it->second.begin(), it->second.end(), [&](const auto* driver) { return tracks.count(driver->parameter) || tracks.count(driver->gate); })
            ? std::next(it) : targets.erase(it);

    // ---- When ----
    std::vector<float> times;
    float duration = clip.duration;
    for (const auto& [name, track] : tracks)
    {
        const bool steps = rig.FindParameter(name)->kind != ControlRig::ParameterKind::Slider;
        for (size_t i = 0; i < track->times.size(); ++i)
        {
            times.push_back(track->times[i]);
            if (i && (steps || Engine::Model::AnimationCurve::EaseOf(*track, i - 1) == Engine::Model::KeyEase::Hold))
                times.push_back(std::max(track->times[i - 1], track->times[i] - BeforeStep));
        }
        duration = std::max(duration, track->times.back());
    }
    const int frames = std::max(1, static_cast<int>(std::ceil(duration * std::clamp(framesPerSecond, 1.f, 240.f) - 1e-3f)));
    for (int frame = 0; frame <= frames; ++frame) times.push_back(duration * static_cast<float>(frame) / static_cast<float>(frames));
    times = Merged(std::move(times), {});

    Clip baked;
    const auto& nodes = model->ResolveNodes();
    const auto channelOf = [&](unsigned node, Channel::Path path) -> const Channel*
    {
        // The last one is played.
        for (auto it = clip.channels.rbegin(); it != clip.channels.rend(); ++it)
            if (it->nodeIndex == node && it->path == path && it->targetMesh.empty() && !it->times.empty()) return &*it;
        return nullptr;
    };

    // ---- Bones ----
    for (const auto& [target, drivers] : targets)
    {
        if (target.first != Target::Bone) continue;
        const auto* bone = rig.FindBone(target.second);
        if (!bone) continue;
        const auto found = std::find(nodes.begin(), nodes.end(), bone);
        if (found == nodes.end())
        { result.message = "'" + target.second + "' is no bone of the model, so clips cannot key it. Nothing was baked."; return result; }
        const unsigned node = static_cast<unsigned>(found - nodes.begin());
        const auto offsetAt = [&](std::optional<float> time)
        {
            ControlRig::Offset offset;
            for (const auto* driver : drivers) offset.Add(*driver, amounts(*driver, time));
            return offset;
        };
        const ControlRig::Offset rest = offsetAt(std::nullopt);
        bool uses[3] {};
        for (const auto* driver : drivers)
        {
            uses[0] = uses[0] || glm::length(driver->position) > 1e-7f;
            uses[1] = uses[1] || glm::length(driver->rotation) > 1e-6f;
            uses[2] = uses[2] || glm::distance(driver->scale, glm::vec3(1.f)) > 1e-6f;
        }
        const Channel* sources[3];
        std::vector<float> boneTimes = times;
        std::string path;
        for (int part = 0; part < 3; ++part)
        {
            sources[part] = channelOf(node, static_cast<Channel::Path>(part));
            if (!sources[part]) continue;
            if (path.empty()) path = sources[part]->targetPath;
            if (uses[part] || (part == 1 && uses[0])) boneTimes = Merged(std::move(boneTimes), KeysOf(*sources[part]));
        }
        if (path.empty())
            for (const auto* object = bone; object && object != rig.Owner; object = object->Parent) path = object->name + (path.empty() ? "" : "/" + path);
        std::vector<float> values;
        const auto vector = [&](int part, float time, const glm::vec3& missing)
        {
            if (!sources[part]) return missing;
            Engine::Model::AnimationCurve::Sample(*sources[part], time, values);
            return values.size() < 3 ? missing : glm::vec3(values[0], values[1], values[2]);
        };
        Channel out[3];
        for (int part = 0; part < 3; ++part)
        {
            out[part].nodeIndex = node;
            out[part].targetPath = path;
            out[part].path = static_cast<Channel::Path>(part);
            out[part].valueWidth = part == 1 ? 4 : 3;
            out[part].times = boneTimes;
        }
        glm::quat last(1.f, 0.f, 0.f, 0.f);
        for (const float time : boneTimes)
        {
            const ControlRig::Offset offset = offsetAt(time);
            glm::quat rotation(bone->transform.rotation);
            if (sources[1])
            {
                Engine::Model::AnimationCurve::Sample(*sources[1], time, values);
                if (values.size() >= 4) rotation = glm::normalize(glm::quat(values[3], values[0], values[1], values[2]));
            }
            // The rig adds its rest offset to what is keyed here.
            glm::quat turned = glm::normalize(rotation * offset.rotation * glm::inverse(rest.rotation));
            if (glm::dot(turned, last) < 0.f) turned = -turned;
            last = turned;
            const glm::vec3 position = vector(0, time, glm::vec3(bone->transform.position)) + rotation * offset.position - turned * rest.position;
            const glm::vec3 scale = vector(2, time, bone->transform.scale) * offset.scale / glm::max(glm::abs(rest.scale), glm::vec3(1e-5f)) * glm::sign(rest.scale);
            for (int axis = 0; axis < 3; ++axis) { out[0].values.push_back(position[axis]); out[2].values.push_back(scale[axis]); }
            for (const float value : { turned.x, turned.y, turned.z, turned.w }) out[1].values.push_back(value);
        }
        for (int part = 0; part < 3; ++part) if (uses[part] || (part == 0 && uses[1] && glm::length(rest.position) > 1e-7f)) baked.channels.push_back(std::move(out[part]));
        ++result.bones;
    }

    // ---- Morphs of meshes ----
    const auto driven = [&](const std::string& morph, std::optional<float> time)
    {
        float sum = 0.f;
        if (const auto found = targets.find({ Target::Morph, morph }); found != targets.end())
            for (const auto* driver : found->second) sum += amounts(*driver, time);
        return sum;
    };
    const auto weight = [&](const std::string& morph, float own, float time)
    {
        const float sum = own + driven(morph, time);
        return (rig.clampMorphs ? std::clamp(sum, 0.f, 1.f) : sum) - driven(morph, std::nullopt);
    };
    std::unordered_set<std::string> meshPaths, bakedMorphs;
    std::map<std::string, float> componentMorphs; // and what they weigh on the model
    const std::function<void(const Object&, const std::string&)> visit = [&](const Object& object, const std::string& path)
    {
        if (const auto* mesh = object.GetComponent<Mesh>(); mesh && mesh->HasMorphTargets() && meshPaths.insert(path).second)
        {
            const auto& morphs = mesh->GetMorphTargets();
            const bool any = std::any_of(morphs.begin(), morphs.end(), [&](const auto& morph) { return targets.count({ Target::Morph, morph.name }) != 0; });
            if (any)
            {
                const Channel* source = nullptr;
                for (const auto& channel : clip.channels)
                    if (channel.path == Channel::Path::Weights && channel.valueWidth == morphs.size() && !channel.times.empty() &&
                        (channel.targetMesh.empty() ? !source && channel.nodeIndex == mesh->GetMorphNodeIndex() : channel.targetMesh == path)) source = &channel;
                Channel channel;
                if (source) { channel.nodeIndex = source->nodeIndex; channel.targetPath = source->targetPath; }
                channel.path = Channel::Path::Weights;
                channel.targetMesh = path;
                channel.valueWidth = static_cast<unsigned>(morphs.size());
                channel.times = source ? Merged(times, KeysOf(*source)) : times;
                std::vector<float> values = mesh->GetMorphWeights();
                values.resize(morphs.size(), 0.f);
                for (const float time : channel.times)
                {
                    if (source) Engine::Model::AnimationCurve::Sample(*source, time, values);
                    for (size_t i = 0; i < morphs.size(); ++i)
                        channel.values.push_back(targets.count({ Target::Morph, morphs[i].name }) ? weight(morphs[i].name, values[i], time) : values[i]);
                }
                for (const auto& morph : morphs) if (targets.count({ Target::Morph, morph.name })) bakedMorphs.insert(morph.name);
                baked.channels.push_back(std::move(channel));
            }
        }
        const auto add = [&](const std::string& name, float own) { if (targets.count({ Target::Morph, name })) componentMorphs.emplace(name, own); };
        if (const auto* material = object.GetComponent<MaterialPropertyMorph>()) for (const auto& morph : material->morphs) add(morph.name, morph.weight);
        if (const auto* warp = object.GetComponent<SpriteWarp>()) for (const auto& shape : warp->shapes) add(shape.name, shape.weight);
        if (const auto* morphs = object.GetComponent<RigMorphControls>())
        {
            for (const auto& morph : morphs->boneMorphs) add(morph.name, morph.weight);
            for (const auto& morph : morphs->impulseMorphs) add(morph.name, morph.weight);
        }
        for (const auto* child : object.Children) if (child) visit(*child, path.empty() ? child->name : path + "/" + child->name);
    };
    visit(*rig.Owner, "");

    // ---- Material and bone morphs ----
    for (const auto& [name, own] : componentMorphs)
    {
        const Clip::ComponentMorphTrack* source = nullptr;
        for (const auto& track : clip.componentMorphs) if (track.name == name && !track.times.empty()) source = &track;
        Clip::ComponentMorphTrack track;
        track.name = name;
        track.times = source ? Merged(times, source->times) : times;
        for (const float time : track.times) track.weights.push_back(weight(name, source ? Engine::Model::AnimationCurve::Sample(*source, time) : own, time));
        baked.componentMorphs.push_back(std::move(track));
        bakedMorphs.insert(name);
    }
    result.morphs = bakedMorphs.size();

    // ---- IK switches ----
    for (const auto& [target, drivers] : targets)
    {
        if (target.first != Target::IkSwitch) continue;
        std::optional<bool> last;
        for (const float time : times)
        {
            bool on = false;
            // The rig lets its last driver decide, too.
            for (const auto* driver : drivers) on = amounts(*driver, time) >= .5f;
            if (last && *last == on) continue;
            last = on;
            baked.ikSwitches.push_back({ time, target.second, on });
        }
        ++result.switches;
    }

    // ---- Into the clip ----
    reduction.Reduce(baked, reduction.Positions(Engine::Model::AnimationKeyReduction::RestNodes(*model)));
    for (auto& channel : baked.channels)
    {
        result.keys += channel.times.size();
        clip.channels.erase(std::remove_if(clip.channels.begin(), clip.channels.end(), [&](const Channel& old)
            { return old.path == channel.path && old.targetMesh == channel.targetMesh && (!channel.targetMesh.empty() || old.nodeIndex == channel.nodeIndex); }), clip.channels.end());
        clip.channels.push_back(std::move(channel));
    }
    for (auto& track : baked.componentMorphs)
    {
        result.keys += track.times.size();
        clip.componentMorphs.erase(std::remove_if(clip.componentMorphs.begin(), clip.componentMorphs.end(), [&](const auto& old) { return old.name == track.name; }), clip.componentMorphs.end());
        clip.componentMorphs.push_back(std::move(track));
    }
    for (const auto& [target, drivers] : targets)
        if (target.first == Target::IkSwitch)
            clip.ikSwitches.erase(std::remove_if(clip.ikSwitches.begin(), clip.ikSwitches.end(), [&, name = target.second](const auto& old) { return old.name == name; }), clip.ikSwitches.end());
    result.keys += baked.ikSwitches.size();
    clip.ikSwitches.insert(clip.ikSwitches.end(), baked.ikSwitches.begin(), baked.ikSwitches.end());
    std::stable_sort(clip.ikSwitches.begin(), clip.ikSwitches.end(), [](const auto& a, const auto& b) { return a.time < b.time; });
    clip.duration = duration;
    // A control that only scales correctives is still needed: those are not baked.
    std::string kept;
    clip.rigParameters.erase(std::remove_if(clip.rigParameters.begin(), clip.rigParameters.end(), [&](const auto& track)
    {
        if (!tracks.count(track.name)) return false;
        const bool drives = std::any_of(targets.begin(), targets.end(), [&](const auto& target)
            { return std::any_of(target.second.begin(), target.second.end(), [&](const auto* driver) { return driver->parameter == track.name || driver->gate == track.name; }); });
        if (correctiveGates.count(track.name)) { if (drives) kept += (kept.empty() ? "" : ", ") + track.name; else return false; }
        ++result.parameters;
        return true;
    }), clip.rigParameters.end());
    result.done = true;
    result.message = "Baked " + Counted(result.parameters, "control") + " into " + Counted(result.keys, "key") + " of " + Counted(result.bones, "bone") + ", " +
        Counted(result.morphs, "morph") + " and " + std::to_string(result.switches) + (result.switches == 1 ? " IK switch." : " IK switches.");
    if (!kept.empty()) result.message += " Correctives that " + kept + " scaled now stay at its value at rest.";
    return result;
}
}
