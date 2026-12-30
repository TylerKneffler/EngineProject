#include "Core/Components/Animation/ControlRig.h"
#include "Core/Components/Animation/ControlRigBake.h"
#include "Core/Components/Animation/ControlRigBones.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Model/Animation/AnimationCurve.h"
#include "Core/Scene/Object.h"
#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace Engine::Components::ControlRigBake
{
Result BakeOwnRig(const ControlRig& rig, Engine::Model::AnimationClip& clip, float framesPerSecond, const Engine::Model::AnimationKeyReduction& reduction)
{
    using Channel = Engine::Model::AnimationChannel;
    using Engine::Model::AnimationCurve::Sample;
    Result result;
    const auto* bound = rig.OwnRig();
    const auto* model = rig.Owner ? rig.Owner->GetComponent<Model>() : nullptr;
    if (!bound || !model) { result.message = "The character has no rig of its own to bake."; return result; }
    const auto& file = bound->Rig();
    const auto& nodes = model->ResolveNodes();
    const size_t count = file.bones.size();

    struct Bone { int node = -1; bool wanted = false; ControlRigBones::Local rest; const Channel* sources[3] {}; };
    std::vector<Bone> bones(count);
    for (size_t bone = 0; bone < count; ++bone)
    {
        const auto* object = bound->BoneObject(static_cast<int>(bone));
        const auto node = object ? std::find(nodes.begin(), nodes.end(), object) : nodes.end();
        if (node == nodes.end()) continue;
        bones[bone].node = static_cast<int>(node - nodes.begin());
        bones[bone].rest = ControlRigBones::Read(*object);
        for (const auto& channel : clip.channels) // the last one is played
            if (static_cast<int>(channel.nodeIndex) == bones[bone].node && channel.targetMesh.empty() && !channel.times.empty() && static_cast<int>(channel.path) < 3)
                bones[bone].sources[static_cast<int>(channel.path)] = &channel;
    }
    const bool deforms = std::any_of(file.bones.begin(), file.bones.end(), [](const auto& bone) { return bone.deform; });
    for (size_t bone = 0; bone < count; ++bone)
        if (file.bones[bone].deform || !deforms)
            for (int at = static_cast<int>(bone); at >= 0 && !bones[at].wanted; at = file.bones[at].parent) bones[at].wanted = true;

    // ---- When ----
    std::vector<float> times;
    float duration = clip.duration;
    const auto add = [&](const std::vector<float>& more) { if (!more.empty()) { times.insert(times.end(), more.begin(), more.end()); duration = std::max(duration, more.back()); } };
    std::vector<std::pair<size_t, const Engine::Model::AnimationClip::ComponentMorphTrack*>> properties;
    std::vector<double> atRest = bound->Pose().properties;
    for (const auto& parameter : rig.parameters)
    {
        if (parameter.rigProperty.empty()) continue;
        const int property = file.FindProperty(file.FindBone(parameter.rigBone), parameter.rigProperty);
        if (property < 0) continue;
        atRest[property] = parameter.value;
        for (const auto& track : clip.rigParameters)
            if (track.name == parameter.name && !track.times.empty() && track.times.size() == track.weights.size())
            { properties.emplace_back(static_cast<size_t>(property), &track); add(track.times); }
    }
    for (size_t bone = 0; bone < count; ++bone)
        if (bound->TakesInput(static_cast<int>(bone))) for (const auto* source : bones[bone].sources) if (source) add(source->times);
    if (times.empty()) { result.message = clip.clipName + " has no keys of the rig's controls."; return result; }
    const int frames = std::max(1, static_cast<int>(std::ceil(duration * std::clamp(framesPerSecond, 1.f, 240.f) - 1e-3f)));
    for (int frame = 0; frame <= frames; ++frame) times.push_back(duration * static_cast<float>(frame) / static_cast<float>(frames));
    std::sort(times.begin(), times.end());
    times.erase(std::unique(times.begin(), times.end(), [](float a, float b) { return b - a < 1e-5f; }), times.end());

    // ---- The rig at each time ----
    std::vector<Channel> channels(count * 3);
    ControlRigBones solver(bound->Pose().SharedRig(), { glm::dvec3(rig.rigPosition), glm::dquat(glm::quat(glm::radians(rig.rigRotation))), rig.rigScale > 0.f ? rig.rigScale : 1.f });
    std::vector<float> values;
    for (const float time : times)
    {
        for (size_t bone = 0; bone < count; ++bone)
        {
            auto local = bones[bone].rest;
            if (bones[bone].node < 0) continue;
            const auto& sources = bones[bone].sources;
            if (sources[0]) { Sample(*sources[0], time, values); if (values.size() >= 3) local.position = { values[0], values[1], values[2] }; }
            if (sources[1]) { Sample(*sources[1], time, values); if (values.size() >= 4) local.rotation = glm::eulerAngles(glm::normalize(glm::quat(values[3], values[0], values[1], values[2]))); }
            if (sources[2]) { Sample(*sources[2], time, values); if (values.size() >= 3) local.scale = { values[0], values[1], values[2] }; }
            solver.SetInput(static_cast<int>(bone), local);
        }
        solver.Properties() = atRest;
        for (const auto& [property, track] : properties)
        {
            const auto* parameter = rig.FindParameter(track->name);
            const float value = ControlRig::Sample(*parameter, *track, time);
            solver.Properties()[property] = file.properties[property].kind == Engine::Model::BoneRig::PropertyKind::Float ? value : std::round(value);
        }
        solver.Evaluate();
        for (size_t bone = 0; bone < count; ++bone)
        {
            if (!bones[bone].wanted || bones[bone].node < 0) continue;
            const auto& local = solver.Output(static_cast<int>(bone));
            glm::quat turn = glm::normalize(glm::quat(local.rotation));
            auto& turns = channels[bone * 3 + 1].values;
            if (const size_t size = turns.size(); size >= 4 && turns[size - 4] * turn.x + turns[size - 3] * turn.y + turns[size - 2] * turn.z + turns[size - 1] * turn.w < 0.f) turn = -turn;
            turns.insert(turns.end(), { turn.x, turn.y, turn.z, turn.w });
            for (int axis = 0; axis < 3; ++axis)
            {
                channels[bone * 3].values.push_back(static_cast<float>(local.position[axis]));
                channels[bone * 3 + 2].values.push_back(local.scale[axis]);
            }
        }
    }

    // ---- Into the clip: what the rig's bones had goes ----
    std::unordered_set<unsigned> rigNodes;
    for (const auto& bone : bones) if (bone.node >= 0) rigNodes.insert(static_cast<unsigned>(bone.node));
    Engine::Model::AnimationClip baked;
    for (size_t bone = 0; bone < count; ++bone)
    {
        if (!bones[bone].wanted || bones[bone].node < 0) continue;
        const auto& rest = bones[bone].rest;
        const glm::quat turn = glm::normalize(glm::quat(rest.rotation));
        std::string path;
        for (const auto* object = bound->BoneObject(static_cast<int>(bone)); object && object != rig.Owner; object = object->Parent)
            path = object->name + (path.empty() ? "" : "/" + path);
        bool any = false;
        for (int part = 0; part < 3; ++part)
        {
            auto& channel = channels[bone * 3 + part];
            channel.nodeIndex = static_cast<unsigned>(bones[bone].node);
            channel.targetPath = path;
            channel.path = static_cast<Channel::Path>(part);
            channel.valueWidth = part == 1 ? 4 : 3;
            channel.times = times;
            const float still[4]{ part == 0 ? static_cast<float>(rest.position.x) : part == 1 ? turn.x : rest.scale.x, part == 0 ? static_cast<float>(rest.position.y) : part == 1 ? turn.y : rest.scale.y,
                part == 0 ? static_cast<float>(rest.position.z) : part == 1 ? turn.z : rest.scale.z, turn.w };
            bool moves = false;
            for (size_t key = 0; key < times.size() && !moves; ++key)
            {
                float same = 0.f, other = 0.f;
                for (unsigned i = 0; i < channel.valueWidth; ++i)
                {
                    same = std::max(same, std::abs(channel.values[key * channel.valueWidth + i] - still[i]));
                    other = std::max(other, std::abs(channel.values[key * channel.valueWidth + i] + still[i]));
                }
                moves = (part == 1 ? std::min(same, other) : same) > 1e-6f;
            }
            if (!moves) continue;
            any = true;
            baked.channels.push_back(std::move(channel));
        }
        result.bones += any;
    }
    reduction.Reduce(baked, reduction.Positions(Engine::Model::AnimationKeyReduction::RestNodes(*model)));
    clip.channels.erase(std::remove_if(clip.channels.begin(), clip.channels.end(), [&](const Channel& old) { return old.targetMesh.empty() && static_cast<int>(old.path) < 3 && rigNodes.count(old.nodeIndex); }), clip.channels.end());
    for (auto& channel : baked.channels) { result.keys += channel.times.size(); clip.channels.push_back(std::move(channel)); }
    clip.rigParameters.erase(std::remove_if(clip.rigParameters.begin(), clip.rigParameters.end(), [&](const auto& track)
    {
        const auto* parameter = rig.FindParameter(track.name);
        if (!parameter || parameter->rigProperty.empty()) return false;
        ++result.parameters;
        return true;
    }), clip.rigParameters.end());
    clip.duration = duration;
    clip.movesRigControls = false;
    result.done = true;
    result.message = "Baked the rig into " + std::to_string(result.keys) + " keys of " + std::to_string(result.bones) + " bones. The clip now moves the bones itself.";
    return result;
}
}
