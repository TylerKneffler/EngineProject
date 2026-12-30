#include "Core/Components/Animation/ControlRig.h"
#include "Core/Components/Animation/ControlRigBake.h"
#include "Core/Components/Animation/ControlRigBones.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Model/Animation/AnimationCurve.h"
#include "Core/Model/Animation/BoneRigMath.h"
#include "Core/Scene/Object.h"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <glm/gtc/matrix_transform.hpp>

namespace Engine::Components::ControlRigBake
{
namespace
{
using Channel = Engine::Model::AnimationChannel;
using Clip = Engine::Model::AnimationClip;
using Engine::Model::AnimationCurve::Sample;
constexpr int Parts = 4;                // place, rotation, size, skew

bool MovesBones(const Channel& channel) { return channel.targetMesh.empty() && channel.path != Channel::Path::Weights; }

// Plays a clip on the character's own rig, without its objects.
struct Player
{
    struct Bone { int node = -1; bool wanted = false; ControlRigBones::Local rest; const Channel* sources[3] {}; };
    const ControlRig& rig;
    const ControlRigBones* bound;
    const Model* model;
    std::vector<Bone> bones;
    std::vector<std::pair<size_t, const Clip::ComponentMorphTrack*>> properties;
    std::vector<double> atRest;
    std::vector<float> times;           // of all keys
    float duration = 0.f;
    std::optional<ControlRigBones> solver;
    std::vector<float> values;

    explicit Player(const ControlRig& of) : rig(of), bound(of.OwnRig()), model(of.Owner ? of.Owner->GetComponent<Model>() : nullptr) {}
    bool Ok() const { return bound && model; }

    void Load(const Clip& clip)
    {
        const auto& file = bound->Rig();
        const auto& nodes = model->ResolveNodes();
        const size_t count = file.bones.size();
        bones.resize(count);
        std::unordered_map<const Engine::Core::Object*, int> indices;
        for (size_t node = 0; node < nodes.size(); ++node) if (nodes[node]) indices.emplace(nodes[node], static_cast<int>(node));
        std::unordered_map<int, size_t> boneOf;
        for (size_t bone = 0; bone < count; ++bone)
        {
            const auto* object = bound->BoneObject(static_cast<int>(bone));
            const auto node = object ? indices.find(object) : indices.end();
            if (node == indices.end()) continue;
            bones[bone].node = node->second;
            bones[bone].rest = ControlRigBones::Read(*object);
            boneOf.emplace(node->second, bone);
        }
        for (const auto& channel : clip.channels) // the last one is played
            if (const auto bone = boneOf.find(static_cast<int>(channel.nodeIndex)); bone != boneOf.end() && channel.targetMesh.empty() && !channel.times.empty() && static_cast<int>(channel.path) < 3)
                bones[bone->second].sources[static_cast<int>(channel.path)] = &channel;
        const bool deforms = std::any_of(file.bones.begin(), file.bones.end(), [](const auto& bone) { return bone.deform; });
        for (size_t bone = 0; bone < count; ++bone)
            if (file.bones[bone].deform || !deforms)
                for (int at = static_cast<int>(bone); at >= 0 && !bones[at].wanted; at = file.bones[at].parent) bones[at].wanted = true;

        duration = clip.duration;
        const auto add = [&](const std::vector<float>& more) { if (!more.empty()) { times.insert(times.end(), more.begin(), more.end()); duration = std::max(duration, more.back()); } };
        atRest = bound->Pose().properties;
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
        solver.emplace(bound->Pose().SharedRig(), ControlRigBones::Space { glm::dvec3(rig.rigPosition), glm::dquat(glm::quat(glm::radians(rig.rigRotation))), rig.rigScale > 0.f ? rig.rigScale : 1.f });
    }

    // A bone's own numbers in a clip.
    ControlRigBones::Local Local(const Bone& bone, const Channel* const (&sources)[3], float time)
    {
        auto local = bone.rest;
        if (sources[0]) { Sample(*sources[0], time, values); if (values.size() >= 3) local.position = { values[0], values[1], values[2] }; }
        if (sources[1]) { Sample(*sources[1], time, values); if (values.size() >= 4) local.rotation = glm::eulerAngles(glm::normalize(glm::quat(values[3], values[0], values[1], values[2]))); }
        if (sources[2]) { Sample(*sources[2], time, values); if (values.size() >= 3) local.scale = { values[0], values[1], values[2] }; }
        return local;
    }

    void At(float time)
    {
        const auto& file = bound->Rig();
        for (size_t bone = 0; bone < bones.size(); ++bone)
            if (bones[bone].node >= 0) solver->SetInput(static_cast<int>(bone), Local(bones[bone], bones[bone].sources, time));
        solver->Properties() = atRest;
        for (const auto& [property, track] : properties)
        {
            const auto* parameter = rig.FindParameter(track->name);
            const float value = ControlRig::Sample(*parameter, *track, time);
            solver->Properties()[property] = file.properties[property].kind == Engine::Model::BoneRig::PropertyKind::Float ? value : std::round(value);
        }
        solver->Evaluate();
    }
};
}

Result BakeOwnRig(const ControlRig& rig, Clip& clip, float framesPerSecond, const Engine::Model::AnimationKeyReduction& reduction)
{
    Result result;
    Player player(rig);
    if (!player.Ok()) { result.message = "The character has no rig of its own to bake."; return result; }
    player.Load(clip);
    const auto& bones = player.bones;
    const auto* bound = player.bound;
    const auto* model = player.model;
    const size_t count = bones.size();
    auto times = player.times;
    const float duration = player.duration;
    if (times.empty()) { result.message = clip.clipName + " has no keys of the rig's controls."; return result; }
    const int frames = std::max(1, static_cast<int>(std::ceil(duration * std::clamp(framesPerSecond, 1.f, 240.f) - 1e-3f)));
    for (int frame = 0; frame <= frames; ++frame) times.push_back(duration * static_cast<float>(frame) / static_cast<float>(frames));
    std::sort(times.begin(), times.end());
    times.erase(std::unique(times.begin(), times.end(), [](float a, float b) { return b - a < 1e-5f; }), times.end());

    // ---- The rig at each time ----
    std::vector<Channel> channels(count * Parts);
    for (const float time : times)
    {
        player.At(time);
        for (size_t bone = 0; bone < count; ++bone)
        {
            if (!bones[bone].wanted || bones[bone].node < 0) continue;
            const auto& local = player.solver->Output(static_cast<int>(bone));
            glm::quat turn = glm::normalize(glm::quat(local.rotation));
            auto& turns = channels[bone * Parts + 1].values;
            if (const size_t size = turns.size(); size >= 4 && turns[size - 4] * turn.x + turns[size - 3] * turn.y + turns[size - 2] * turn.z + turns[size - 1] * turn.w < 0.f) turn = -turn;
            turns.insert(turns.end(), { turn.x, turn.y, turn.z, turn.w });
            for (int axis = 0; axis < 3; ++axis)
            {
                channels[bone * Parts].values.push_back(static_cast<float>(local.position[axis]));
                channels[bone * Parts + 2].values.push_back(local.scale[axis]);
            }
            const auto& skew = player.solver->Skew(static_cast<int>(bone));
            for (int column = 0; column < 3; ++column) for (int row = 0; row < 3; ++row) channels[bone * Parts + 3].values.push_back(skew[column][row]);
        }
    }

    // ---- Into the clip: what the rig's bones had goes ----
    const bool deforms = std::any_of(bound->Rig().bones.begin(), bound->Rig().bones.end(), [](const auto& bone) { return bone.deform; });
    std::unordered_set<unsigned> rigNodes;
    for (const auto& bone : bones) if (bone.node >= 0) rigNodes.insert(static_cast<unsigned>(bone.node));
    Clip baked;
    for (size_t bone = 0; bone < count; ++bone)
    {
        if (!bones[bone].wanted || bones[bone].node < 0) continue;
        const auto& rest = bones[bone].rest;
        const glm::quat turn = glm::normalize(glm::quat(rest.rotation));
        std::string path;
        for (const auto* object = bound->BoneObject(static_cast<int>(bone)); object && object != rig.Owner; object = object->Parent)
            path = object->name + (path.empty() ? "" : "/" + path);
        bool any = false;
        // Only skin follows a skew.
        for (int part = 0; part < (deforms && !bound->Rig().bones[bone].deform ? 3 : Parts); ++part)
        {
            auto& channel = channels[bone * Parts + part];
            channel.nodeIndex = static_cast<unsigned>(bones[bone].node);
            channel.targetPath = path;
            channel.path = part == 3 ? Channel::Path::Skew : static_cast<Channel::Path>(part);
            channel.valueWidth = part == 1 ? 4 : part == 3 ? 9 : 3;
            channel.times = times;
            const float whole[9]{ 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f };
            const float own[4]{ part == 0 ? static_cast<float>(rest.position.x) : part == 1 ? turn.x : rest.scale.x, part == 0 ? static_cast<float>(rest.position.y) : part == 1 ? turn.y : rest.scale.y,
                part == 0 ? static_cast<float>(rest.position.z) : part == 1 ? turn.z : rest.scale.z, turn.w };
            const float* still = part == 3 ? whole : own;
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
    clip.channels.erase(std::remove_if(clip.channels.begin(), clip.channels.end(), [&](const Channel& old) { return MovesBones(old) && rigNodes.count(old.nodeIndex); }), clip.channels.end());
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

BakedElsewhere Compare(const ControlRig& rig, const Clip& controls, const Clip& baked)
{
    using glm::dmat4;
    using glm::dvec3;
    Player player(rig), other(rig);
    if (!player.Ok()) return {};
    player.Load(controls);
    other.Load(baked);
    const auto& file = player.bound->Rig();
    std::vector<int> order;             // parents first
    std::vector<char> done(file.bones.size());
    const auto add = [&](auto&& self, int bone) -> void
    {
        if (done[bone]) return;
        done[bone] = 1;
        if (file.bones[bone].parent >= 0) self(self, file.bones[bone].parent);
        order.push_back(bone);
    };
    for (size_t bone = 0; bone < file.bones.size(); ++bone) if (player.bones[bone].wanted) add(add, static_cast<int>(bone));
    const auto matrix = [](const ControlRigBones::Local& local)
    { return glm::translate(dmat4(1.), local.position) * glm::mat4_cast(glm::dquat(glm::quat(local.rotation))) * glm::scale(dmat4(1.), dvec3(local.scale)); };
    // Blender's exporters split a skewed bone like this, FBX as it lies below its parent, glTF as it was moved from its
    // rest. For a skewed one that is not the same. The engine's own bake keeps the bone's direction instead.
    const auto unskewed = [](const dmat4& local, const glm::dquat& rest)
    {
        const glm::dmat3 axes(local);
        return glm::translate(dmat4(1.), dvec3(local[3])) * glm::mat4_cast(rest * Engine::Model::BoneRigMath::Quat(glm::mat3_cast(glm::conjugate(rest)) * axes)) *
            glm::scale(dmat4(1.), dvec3(glm::length(axes[0]), glm::length(axes[1]), glm::length(axes[2])));
    };
    constexpr int Ways = 2;
    BakedElsewhere results[Ways];
    std::vector<glm::dquat> rests[Ways];
    for (const auto& bone : player.bones)
    {
        rests[0].push_back({ 1., 0., 0., 0. });
        rests[1].push_back(glm::normalize(glm::dquat(glm::quat(bone.rest.rotation))));
    }
    // Enough poses to find where it is worst, however long the clip is.
    constexpr int Poses = 60;
    const int last = std::clamp(static_cast<int>(player.duration * 30.f), 1, Poses);
    std::vector<dmat4> splits[Ways] { std::vector<dmat4>(file.bones.size()), std::vector<dmat4>(file.bones.size()) }, theirs(file.bones.size());
    for (int at = 0; at <= last; ++at)
    {
        const float time = player.duration * static_cast<float>(at) / static_cast<float>(last);
        player.At(time);
        for (const int bone : order)
        {
            const int parent = file.bones[bone].parent;
            const dmat4 wanted = player.solver->Wanted(bone);
            const dmat4 above = parent < 0 ? dmat4(1.) : player.solver->Wanted(parent);
            const dmat4 local = glm::affineInverse(above) * wanted;
            for (int way = 0; way < Ways; ++way)
                splits[way][bone] = (parent < 0 ? dmat4(1.) : splits[way][parent]) * unskewed(local, rests[way][bone]);
            const auto& own = other.bones[bone];
            theirs[bone] = (parent < 0 ? dmat4(1.) : theirs[parent]) * matrix(other.Local(own, own.sources, time));
            if (player.bones[bone].node < 0 || !file.bones[bone].deform) continue;
            // Its ends, and about where the skin around it is.
            const double length = file.bones[bone].length, around = length * .25;
            for (int way = 0; way < Ways; ++way)
                for (const dvec3& end : { dvec3(0.), dvec3(0., length, 0.), dvec3(around, 0., 0.), dvec3(0., 0., around) })
                {
                    auto& result = results[way];
                    const dvec3 place(splits[way][bone] * glm::dvec4(end, 1.));
                    const float lost = static_cast<float>(glm::distance(place, dvec3(wanted * glm::dvec4(end, 1.))));
                    if (lost > result.lost) { result.lost = lost; result.bone = file.bones[bone].name; }
                    const float differs = static_cast<float>(glm::distance(place, dvec3(theirs[bone] * glm::dvec4(end, 1.))));
                    if (differs > result.differs) { result.differs = differs; result.differing = file.bones[bone].name; }
                }
        }
    }
    return results[1].differs < results[0].differs ? results[1] : results[0]; // the way this clip was made
}

void TakeBones(const ControlRig& rig, const Clip& from, Clip& clip)
{
    Player player(rig);
    if (!player.Ok()) return;
    player.Load(from);
    std::unordered_set<unsigned> nodes;
    for (const auto& bone : player.bones) if (bone.node >= 0) nodes.insert(static_cast<unsigned>(bone.node));
    const auto ofRig = [&](const Channel& channel) { return MovesBones(channel) && nodes.count(channel.nodeIndex); };
    clip.channels.erase(std::remove_if(clip.channels.begin(), clip.channels.end(), ofRig), clip.channels.end());
    std::copy_if(from.channels.begin(), from.channels.end(), std::back_inserter(clip.channels), ofRig);
    clip.duration = std::max(clip.duration, from.duration);
}
}
