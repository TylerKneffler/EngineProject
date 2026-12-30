#include "Editor/Core/Importers/ControlRigImport.h"
#include "Core/AssetRecord.h"
#include "Core/Components/Animation/AnimationManager.h"
#include "Core/Components/Animation/ControlRig.h"
#include "Core/Components/Animation/ControlRigBake.h"
#include "Core/Components/Animation/ControlRigBones.h"
#include "Core/Components/Animation/ControlRigBuilder.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Model/Animation/AnimationKeyReduction.h"
#include "Core/Scene/Object.h"
#include "Core/Serialization/Json.h"
#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <string>

namespace Engine::Editor
{
namespace fs = std::filesystem;

std::optional<fs::path> ControlRigImport::Beside(const fs::path& model)
{
    fs::path file = model;
    file.replace_extension(".controlrig");
    std::error_code ignored;
    return fs::is_regular_file(file, ignored) ? std::optional(file) : std::nullopt;
}

fs::path ControlRigImport::Copy(const fs::path& file, const fs::path& folder)
{
    const fs::path copy = folder / file.filename();
    std::error_code error;
    if (!fs::equivalent(file, copy, error))
    {
        error.clear();
        fs::copy_file(file, copy, fs::copy_options::overwrite_existing, error);
        if (error) throw std::runtime_error("Could not copy " + file.string() + ": " + error.message());
    }
    Engine::Core::AssetRecord::Ensure(copy, file, { { "importer", std::string("control-rig") } });
    return copy;
}

std::vector<Engine::Model::AnimationClip> ControlRigImport::Clips(const Engine::Components::ControlRig& rig, const fs::path& path)
{
    using Channel = Engine::Model::AnimationChannel;
    using Engine::Components::ControlRigBones;
    std::vector<Engine::Model::AnimationClip> clips;
    const auto* own = rig.OwnRig();
    const auto* model = rig.Owner ? rig.Owner->GetComponent<Engine::Components::Model>() : nullptr;
    if (!own || !model) return clips;
    const auto& nodes = model->ResolveNodes();
    const Engine::Model::AnimationKeyReduction reduction;
    const auto positions = reduction.Positions(Engine::Model::AnimationKeyReduction::RestNodes(*model));
    const auto file = Engine::Serialization::JsonParseFile(path.string());
    const auto numbers = [](const Engine::Serialization::JsonValue& list)
    {
        std::vector<float> values(list.ArraySize());
        for (size_t i = 0; i < values.size(); ++i) values[i] = static_cast<float>(list.ArrayAt(i).AsDouble());
        return values;
    };
    const auto& list = file["clips"];
    for (size_t i = 0; i < list.ArraySize(); ++i)
    {
        const auto& from = list.ArrayAt(i);
        Engine::Model::AnimationClip clip;
        clip.clipName = from["name"].AsString() + Suffix;
        clip.movesRigControls = true;
        const auto times = numbers(from["times"]);
        auto authored = numbers(from["authored"]);
        std::sort(authored.begin(), authored.end());
        clip.duration = static_cast<float>(from["length"].AsDouble());
        for (size_t b = 0; b < from["bones"].ArraySize(); ++b)
        {
            const auto& moved = from["bones"].ArrayAt(b);
            const int bone = moved["bone"].AsInt();
            if (bone < 0 || bone >= static_cast<int>(own->Rig().bones.size())) continue;
            const auto node = std::find(nodes.begin(), nodes.end(), own->BoneObject(bone));
            if (!own->BoneObject(bone) || node == nodes.end()) continue;
            const auto location = numbers(moved["location"]), rotation = numbers(moved["rotation"]), scale = numbers(moved["scale"]);
            Channel channels[3];
            for (int part = 0; part < 3; ++part)
            {
                channels[part].nodeIndex = static_cast<unsigned>(node - nodes.begin());
                channels[part].path = static_cast<Channel::Path>(part);
                channels[part].valueWidth = part == 1 ? 4 : 3;
                channels[part].times = times;
            }
            glm::quat last(1.f, 0.f, 0.f, 0.f);
            for (size_t at = 0; at < times.size(); ++at)
            {
                ControlRigBones::BoneRigPose::Moved here;
                if (location.size() >= (at + 1) * 3) here.location = { location[at * 3], location[at * 3 + 1], location[at * 3 + 2] };
                if (rotation.size() >= (at + 1) * 4) here.rotation = glm::normalize(glm::dquat(rotation[at * 4 + 3], rotation[at * 4], rotation[at * 4 + 1], rotation[at * 4 + 2]));
                if (scale.size() >= (at + 1) * 3) here.scale = { scale[at * 3], scale[at * 3 + 1], scale[at * 3 + 2] };
                const auto local = own->LocalOf(bone, here);
                glm::quat turn = glm::normalize(glm::quat(local.rotation));
                if (glm::dot(turn, last) < 0.f) turn = -turn;
                last = turn;
                for (int axis = 0; axis < 3; ++axis)
                {
                    channels[0].values.push_back(static_cast<float>(local.position[axis]));
                    channels[2].values.push_back(local.scale[axis]);
                }
                channels[1].values.insert(channels[1].values.end(), { turn.x, turn.y, turn.z, turn.w });
            }
            if (!location.empty()) clip.channels.push_back(std::move(channels[0]));
            if (!rotation.empty()) clip.channels.push_back(std::move(channels[1]));
            if (!scale.empty()) clip.channels.push_back(std::move(channels[2]));
        }
        reduction.Reduce(clip, positions, &authored);
        for (size_t p = 0; p < from["properties"].ArraySize(); ++p)
        {
            const auto& property = from["properties"].ArrayAt(p);
            const auto parameter = std::find_if(rig.parameters.begin(), rig.parameters.end(), [&](const auto& item)
                { return item.rigProperty == property["name"].AsString() && item.rigBone == property["bone"].AsString(); });
            if (parameter == rig.parameters.end()) continue;
            // As a channel of one number, for the same reduction. A switch keeps the frames where it changes.
            Channel channel;
            channel.path = Channel::Path::Weights;
            channel.valueWidth = 1;
            channel.times = times;
            channel.values = numbers(property["values"]);
            if (channel.values.size() != times.size()) continue;
            Engine::Model::AnimationClip::ComponentMorphTrack track;
            track.name = parameter->name;
            if (parameter->kind == Engine::Components::ControlRig::ParameterKind::Slider)
            {
                reduction.Reduce(channel, 0.f, &authored);
                track.times = channel.times;
                track.weights = channel.values;
            }
            else
                for (size_t at = 0; at < times.size(); ++at)
                    if (!at || std::abs(channel.values[at] - track.weights.back()) > 1e-4f) { track.times.push_back(times[at]); track.weights.push_back(channel.values[at]); }
            clip.rigParameters.push_back(std::move(track));
        }
        if (!clip.channels.empty() || !clip.rigParameters.empty()) clips.push_back(std::move(clip));
    }
    return clips;
}

namespace
{
// The model's own clip of an action, or null. FBX names have the armature before it.
Engine::Model::AnimationClip* ClipOf(std::vector<Engine::Model::AnimationClip>& clips, const std::string& action)
{
    const auto named = [&](const auto& clip)
    {
        const std::string& name = clip.clipName;
        return name == action || (name.size() > action.size() && name[name.size() - action.size() - 1] == '|' && name.compare(name.size() - action.size(), action.size(), action) == 0);
    };
    const auto found = std::find_if(clips.begin(), clips.end(), named);
    return found == clips.end() ? nullptr : &*found;
}

std::string Millimetres(float metres)
{
    char text[32];
    std::snprintf(text, sizeof(text), "%.1f mm", metres * 1000.f);
    return text;
}

// Puts back into the model's own clips what the file could not hold. What it did, a line for each clip.
std::string Restore(const Engine::Components::ControlRig& rig, std::vector<Engine::Model::AnimationClip>& clips, const std::vector<Engine::Model::AnimationClip>& controls)
{
    namespace Bake = Engine::Components::ControlRigBake;
    std::string message;
    for (const auto& clip : controls)
    {
        const std::string action = clip.clipName.substr(0, clip.clipName.size() - std::string(ControlRigImport::Suffix).size());
        auto* own = ClipOf(clips, action);
        if (!own) continue;
        const auto found = Bake::Compare(rig, clip, *own);
        if (found.lost <= 1e-4f) continue;
        const std::string off = "\n'" + own->clipName + "': bones skew, which the model's file cannot hold. '" + found.bone + "' was up to " + Millimetres(found.lost) + " off";
        if (!found.IsWorse())
        {
            message += off + ". It was left as it is: the engine's rig differs from it by up to " + Millimetres(found.differs) + ", at '" + found.differing + "'.";
            continue;
        }
        auto baked = clip;
        const auto result = Bake::BakeOwnRig(rig, baked, 60.f);
        if (!result.done) { message += off + ". It could not be baked again: " + result.message; continue; }
        Bake::TakeBones(rig, baked, *own);
        message += off + ", so its bones were baked again from the rig.";
    }
    return message;
}
}

std::string ControlRigImport::Add(Engine::Core::Object& root, const fs::path& model, const fs::path& folder)
{
    const auto file = Beside(model);
    if (!file) return {};
    const fs::path copy = Copy(*file, folder);
    auto* rig = root.GetComponent<Engine::Components::ControlRig>();
    if (!rig) rig = root.AddComponent<Engine::Components::ControlRig>();
    const auto built = Engine::Components::ControlRigBuilder::BuildFromFile(*rig, copy.generic_string());
    // The file stays named, so that the inspector says what is wrong and it can be tried again.
    if (!built.found) rig->rigFile = copy.generic_string();
    // The rig's shapes, or its bones drawn as ones, take the place of the bones, as in Blender.
    if (built.found)
    {
        const auto hide = [](const auto& self, Engine::Core::Object& object) -> void
        {
            if (auto* skeleton = object.GetComponent<Engine::Components::Skeleton>()) skeleton->showBones = false;
            for (auto* child : object.Children) self(self, *child);
        };
        hide(hide, root);
    }
    size_t added = 0;
    std::string restored;
    if (built.found)
        if (auto clips = Clips(*rig, copy); !clips.empty())
        {
            auto* manager = root.GetComponent<Engine::Components::AnimationManager>();
            if (!manager) manager = root.AddComponent<Engine::Components::AnimationManager>();
            restored = Restore(*rig, manager->clips, clips);
            for (auto& clip : clips) { manager->clips.push_back(std::move(clip)); ++added; }
            if (manager->clip.empty()) manager->clip = manager->clips.front().clipName;
        }
    if (added)
        return built.message + "\n" + std::to_string(added) + (added == 1 ? " clip" : " clips") + " of the controls, named \"... (controls)\", beside the baked ones." + restored;
    return (built.found ? "" : "The control rig was not used: ") + built.message;
}
}
