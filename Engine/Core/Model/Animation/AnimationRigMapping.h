#pragma once

#include "Core/Model/Animation/AnimationClipAsset.h"
#include "Core/Model/Animation/RigAsset.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Scene/Object.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <limits>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include <cmath>
#include <functional>
#include <glm/gtc/quaternion.hpp>

namespace Engine::Model::AnimationRigMapping
{
struct Result
{
    AnimationClip clip;
    size_t unmatchedChannels = 0;
    size_t inferredChannels = 0;
    std::vector<std::string> unmatchedPaths;
};

inline std::string Leaf(const std::string& path)
{
    return path.substr(path.find_last_of('/') == std::string::npos
        ? 0 : path.find_last_of('/') + 1);
}

inline std::string Parent(const std::string& path)
{
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? std::string() : path.substr(0, slash);
}

inline std::string NormalizedName(std::string name)
{
    if (const size_t helper = name.find("$AssimpFbx$");
        helper != std::string::npos)
        name.resize(helper);
    std::string result;
    for (unsigned char ch : name)
        if (std::isalnum(ch))
            result += static_cast<char>(std::tolower(ch));
    if (result.rfind("mixamorig", 0) == 0)
        result.erase(0, 9);
    return result;
}

inline std::u32string Utf8Name(const std::string& name)
{
    std::u32string result;
    for (size_t index = 0; index < name.size();)
    {
        const unsigned char first = static_cast<unsigned char>(name[index]);
        const size_t width = first < 0x80 ? 1 : first < 0xe0 ? 2 :
            first < 0xf0 ? 3 : 4;
        if (index + width > name.size()) return {};
        char32_t value = first & (width == 1 ? 0x7f : width == 2 ? 0x1f :
            width == 3 ? 0x0f : 0x07);
        for (size_t byte = 1; byte < width; ++byte)
        {
            const unsigned char next = static_cast<unsigned char>(name[index + byte]);
            if ((next & 0xc0) != 0x80) return {};
            value = (value << 6) | (next & 0x3f);
        }
        result += value;
        index += width;
    }
    return result;
}

inline std::string MmdRole(const std::string& name)
{
    std::u32string value = Utf8Name(name);
    std::string side;
    if (!value.empty() && value.front() == U'\u5de6')
    { side = "l"; value.erase(0, 1); }
    else if (!value.empty() && value.front() == U'\u53f3')
    { side = "r"; value.erase(0, 1); }
    if (value == U"\u4e0b\u534a\u8eab") return "pelvis";
    if (value == U"\u4e0a\u534a\u8eab") return "spine1";
    if (value == U"\u4e0a\u534a\u8eab2") return "spine2";
    if (value == U"\u9996") return "neck";
    if (value == U"\u982d") return "head";
    if (side.empty()) return {};
    if (value == U"\u80a9") return side + "clavicle";
    if (value == U"\u8155") return side + "upperarm";
    if (value == U"\u3072\u3058") return side + "lowerarm";
    if (value == U"\u624b\u9996") return side + "hand";
    if (value == U"\u8db3") return side + "thigh";
    if (value == U"\u3072\u3056") return side + "calf";
    if (value == U"\u8db3\u9996") return side + "foot";
    if (value == U"\u3064\u307e\u5148") return side + "toe";
    if (value == U"\u89aa\u6307\uff10") return side + "thumb1";
    if (value == U"\u89aa\u6307\uff11") return side + "thumb2";
    if (value == U"\u89aa\u6307\uff12") return side + "thumb3";
    if (value == U"\u85ac\u6307\uff13l" && side == "l")
        value = U"\u85ac\u6307\uff13";
    for (const auto& finger : {
            std::pair<std::u32string, const char*>{ U"\u4eba\u6307", "index" },
            { U"\u4e2d\u6307", "middle" },
            { U"\u85ac\u6307", "ring" },
            { U"\u5c0f\u6307", "pinky" } })
        if (value.rfind(finger.first, 0) == 0 &&
            value.size() == finger.first.size() + 1)
        {
            const char32_t digit = value.back();
            if (digit >= U'\uff11' && digit <= U'\uff13')
                return side + finger.second +
                    std::to_string(static_cast<int>(digit - U'\uff10'));
        }
    return {};
}

// Standard Mixamo and UE humanoid joints. A role is intentionally absent for
// unfamiliar names: topology alone must not attach motion to an arbitrary bone.
inline std::string Role(const std::string& name)
{
    if (const std::string translated = MmdRole(name); !translated.empty())
        return translated;
    std::string value = NormalizedName(name);
    const bool numberedSpine = name.find("spine_") != std::string::npos;
    const bool arpCenter = name.size() > 2 && name.compare(name.size() - 2, 2, ".x") == 0;
    if (arpCenter && !value.empty()) value.pop_back();
    std::string side;
    if (value.rfind("left", 0) == 0)
    { side = "l"; value.erase(0, 4); }
    else if (value.rfind("right", 0) == 0)
    { side = "r"; value.erase(0, 5); }
    else if (value.size() > 1 && (value.back() == 'l' || value.back() == 'r'))
    {
        if ((name.size() > 2 && (name[name.size() - 2] == '.' || name[name.size() - 2] == '_')) ||
            name.find('_') != std::string::npos)
        { side = value.back(); value.pop_back(); }
    }
    // Auto-Rig Pro deform names used by the original Mococo FBX.
    if (value == "carmtwistoffset") value = "upperarm";
    else if (value == "thightwist") value = "thigh";
    else if (value == "legstretch") value = "calf";
    else if (value == "forearmstretch") value = "lowerarm";
    if (name.rfind("c_", 0) == 0 && value.size() > 1 && value.front() == 'c' && value.find("base") == std::string::npos)
        value.erase(0, 1);
    if (value == "hips" || value == "pelvis" || value == "lowerbody" || (arpCenter && value == "root")) value = "pelvis";
    else if (value == "upperbody") value = "spine1";
    else if (value == "upperbody2") value = "spine2";
    else if (value == "spine") value = "spine1";
    else if (value == "spine1" || value == "spine01") value = numberedSpine ? "spine1" : "spine2";
    else if (value == "spine2" || value == "spine02") value = numberedSpine ? "spine2" : "spine3";
    else if (value == "spine03") value = "spine3";
    else if (value == "neck01") value = "neck";
    else if (value == "shoulder" || value == "clavicle") value = "clavicle";
    else if (value == "arm" || value == "upperarm") value = "upperarm";
    else if (value == "forearm" || value == "lowerarm") value = "lowerarm";
    else if (value == "elbow") value = "lowerarm";
    else if (value == "wrist") value = "hand";
    else if (value == "upleg" || value == "thigh") value = "thigh";
    else if (value == "leg" || value == "calf") value = "calf";
    else if (value == "knee") value = "calf";
    else if (value == "ankle") value = "foot";
    else if (value == "toebase" || value == "ball") value = "toe";
    else if (value != "hand" && value.rfind("hand", 0) == 0) value.erase(0, 4);
    for (const std::string finger : { "thumb", "index", "middle", "ring", "pinky" })
        if (value.rfind(finger, 0) == 0)
        {
            if (value.compare(finger.size(), 6, "finger") == 0)
                value.erase(finger.size(), 6);
            if (finger == "thumb" && name.find("Thumb ") != std::string::npos &&
                value.size() == 6 && value.back() >= '0' && value.back() <= '2')
                ++value.back();
            const int digit = value.size() > finger.size()
                ? std::atoi(value.c_str() + finger.size()) : 0;
            if (digit > 0) value = finger + std::to_string(digit);
            break;
        }
    if (value == "pelvis" || value == "neck" || value == "head" ||
        value == "spine1" || value == "spine2" || value == "spine3" ||
        value == "clavicle" || value == "upperarm" || value == "lowerarm" ||
        value == "hand" || value == "thigh" || value == "calf" ||
        value == "foot" || value == "toe" ||
        value.rfind("thumb", 0) == 0 || value.rfind("index", 0) == 0 ||
        value.rfind("middle", 0) == 0 || value.rfind("ring", 0) == 0 ||
        value.rfind("pinky", 0) == 0)
        return side + value;
    return {};
}

inline std::string AncestorRole(std::string path)
{
    while (!(path = Parent(path)).empty())
        if (const std::string role = Role(Leaf(path)); !role.empty())
            return role;
    return {};
}

inline std::string NodePath(const Engine::Components::Model& model,
    unsigned index)
{
    const auto* object = model.ResolveNode(index);
    if (!object || !model.Owner) return {};
    if (object == model.Owner) return ".";
    std::vector<std::string> names;
    for (auto* current = object; current && current != model.Owner;
        current = current->Parent)
        names.push_back(current->name);
    std::string path;
    for (auto it = names.rbegin(); it != names.rend(); ++it)
    { if (!path.empty()) path += '/'; path += *it; }
    return path;
}

inline glm::quat LocalRotation(const glm::vec3& euler)
{
    return glm::normalize(glm::angleAxis(euler.z, glm::vec3(0.f, 0.f, 1.f)) *
        glm::angleAxis(euler.y, glm::vec3(0.f, 1.f, 0.f)) *
        glm::angleAxis(euler.x, glm::vec3(1.f, 0.f, 0.f)));
}

inline glm::quat ObjectWorldRotation(const Engine::Core::Object* object)
{
    glm::quat rotation(1.f, 0.f, 0.f, 0.f);
    std::vector<const Engine::Core::Object*> parents;
    for (auto* current = object; current; current = current->Parent)
        parents.push_back(current);
    for (auto it = parents.rbegin(); it != parents.rend(); ++it)
        rotation = glm::normalize(rotation * LocalRotation((*it)->transform.rotation));
    return rotation;
}

inline bool SameBindPose(const std::string& path,
    const Engine::Core::Object* target,
    const std::unordered_map<std::string,
        const AnimationClipAsset::BaseNode*>& sourceNodes)
{
    const auto closeVectors = [](const glm::vec3& a, const glm::vec3& b)
    { return glm::length(a - b) < 1e-3f; };
    const auto same = [&](const AnimationClipAsset::BaseNode& source,
        const Engine::Core::Object* object)
    {
        return object && closeVectors(source.position, object->transform.position) &&
            closeVectors(source.scale, object->transform.scale) &&
            std::abs(glm::dot(LocalRotation(source.rotation),
                LocalRotation(object->transform.rotation))) >= .9999f;
    };
    std::string currentPath = path;
    while (!currentPath.empty() && target)
    {
        const auto found = sourceNodes.find(currentPath);
        if (found == sourceNodes.end()) return false;
        const auto& source = *found->second;
        if (!same(source, target)) return false;
        currentPath = source.parent;
        target = target->Parent;
    }
    if (!currentPath.empty()) return false;
    if (const auto root = sourceNodes.find("."); root != sourceNodes.end())
        return same(*root->second, target);
    return true;
}

inline Result Map(const AnimationClipAsset& source,
    const Engine::Components::Model& model, const RigAsset& rig,
    bool preserveLocalKeys = false)
{
    std::unordered_map<std::string, const AnimationClipAsset::BaseNode*> bindNodes;
    for (const auto& node : source.bindSkeleton)
        bindNodes.emplace(node.path, &node);
    std::unordered_map<std::string, const AnimationClipAsset::BaseNode*> poseNodes;
    for (const auto& node : source.baseSkeleton)
        poseNodes.emplace(node.path, &node);
    const auto& sourceRestNodes = source.bindSkeleton.empty() ? source.baseSkeleton : source.bindSkeleton;
    auto sourceHumanoid = source.humanoid;
    auto targetHumanoid = rig.humanoid;
    std::unordered_map<std::string, size_t> sourceRoles;
    bool humanoidReady = false;
    const auto prepareHumanoid = [&]()
    {
        if (humanoidReady) return;
        humanoidReady = true;
        const auto conservative = [](const HumanoidRig::Detection& detection)
        {
            auto mapping = detection.mapping;
            if (mapping.bones[HumanoidRig::Pelvis]<0 || mapping.bones[HumanoidRig::Spine]<0 ||
                mapping.bones[HumanoidRig::LeftThigh]<0 || mapping.bones[HumanoidRig::RightThigh]<0)
                return HumanoidRig::Mapping();
            for (size_t role=0;role<HumanoidRig::Count;++role)
                if (detection.confidence[role]<.75f) mapping.bones[role]=-1;
            return mapping;
        };
        const auto fillMissing = [&](HumanoidRig::Mapping& mapping,
            const std::vector<HumanoidRig::Node>& nodes)
        {
            if (!mapping.type.empty() && mapping.type != HumanoidRig::Humanoid) { mapping.bones.fill(-1); return; }
            if (std::all_of(mapping.bones.begin(), mapping.bones.end(),
                    [](int node) { return node >= 0; })) return;
            const auto inferred = conservative(HumanoidRig::DetectHuman(nodes, mapping));
            for (size_t role = 0; role < HumanoidRig::Count; ++role)
                if (mapping.bones[role] < 0) mapping.bones[role] = inferred.bones[role];
        };
        fillMissing(sourceHumanoid, HumanoidRig::Nodes(sourceRestNodes));
        std::vector<unsigned> jointIndices;
        for (const auto& joint : rig.joints) jointIndices.push_back(joint.nodeIndex);
        const auto rest = rig.bindNodes.empty() ? AnimationClipAsset::CaptureBaseSkeleton(model) : rig.bindNodes;
        fillMissing(targetHumanoid, HumanoidRig::Nodes(rest, jointIndices));
        for (size_t role = 0; role < HumanoidRig::Count; ++role)
            if (const int node = sourceHumanoid.bones[role]; node >= 0 && size_t(node) < sourceRestNodes.size())
                sourceRoles.emplace(sourceRestNodes[node].path, role);
    };
    std::unordered_map<std::string, glm::quat> sourceWorldRotations;
    const auto sourceWorldRotation = [&](auto&& self,
        const std::string& path) -> glm::quat
    {
        if (path.empty())
        {
            const auto root = bindNodes.find(".");
            return root != bindNodes.end()
                ? LocalRotation(root->second->rotation)
                : glm::quat(1.f, 0.f, 0.f, 0.f);
        }
        if (const auto found = sourceWorldRotations.find(path);
            found != sourceWorldRotations.end()) return found->second;
        const auto node = bindNodes.find(path);
        if (node == bindNodes.end()) return glm::quat(1.f, 0.f, 0.f, 0.f);
        const glm::quat value = glm::normalize(
            self(self, node->second->parent) *
            LocalRotation(node->second->rotation));
        sourceWorldRotations.emplace(path, value);
        return value;
    };
    struct Target { unsigned index; std::string path, role, parentRole; bool joint; };
    std::vector<Target> targets;
    std::unordered_set<unsigned> joints;
    for (const auto& joint : rig.joints) joints.insert(joint.nodeIndex);
    for (unsigned index = 0; index < model.GetNodeCount(); ++index)
    {
        const std::string path = NodePath(model, index);
        if (!path.empty()) targets.push_back({ index, path, Role(Leaf(path)),
            AncestorRole(path), joints.count(index) != 0 });
    }
    Result result;
    result.clip = source.clip;
    std::unordered_set<std::string> transformRows;
    for (const auto& channel : source.clip.channels)
        if (channel.path == AnimationChannel::Path::Translation || channel.path == AnimationChannel::Path::Rotation)
        {
            auto path = channel.targetPath;
            if (path.empty() && channel.nodeIndex < sourceRestNodes.size()) path = sourceRestNodes[channel.nodeIndex].path;
            transformRows.insert(std::move(path));
        }
    std::unordered_map<unsigned, std::string> owner;
    for (size_t channelIndex = 0; channelIndex < source.clip.channels.size(); ++channelIndex)
    {
        const auto& channel = source.clip.channels[channelIndex];
        auto& mapped = result.clip.channels[channelIndex];
        std::string path = channel.targetPath;
        if (path.empty() && channel.nodeIndex < sourceRestNodes.size()) path = sourceRestNodes[channel.nodeIndex].path;
        // Legacy FBX packs contain mesh-object scale tracks (often 100 for
        // centimeters). Without a source rest transform or other transform
        // keys, a matching leaf name is insufficient to identify a target bone.
        const bool inferJoint = channel.path != AnimationChannel::Path::Scale ||
            bindNodes.count(path) || poseNodes.count(path) || transformRows.count(path);
        const Target* match = nullptr;
        const auto humanoidTarget = [&]() -> const Target*
        {
            if (!inferJoint) return nullptr;
            prepareHumanoid();
            const auto role = sourceRoles.find(path);
            size_t roleIndex = HumanoidRig::Count;
            if (role != sourceRoles.end()) roleIndex = role->second;
            else
            {
                const auto key = Role(Leaf(path));
                for (size_t i=0;i<HumanoidRig::Count;++i)
                    if (!key.empty() && key == HumanoidRig::Keys[i]) {roleIndex=i;break;}
            }
            if (roleIndex == HumanoidRig::Count) return nullptr;
            const int node = targetHumanoid.bones[roleIndex];
            if (node < 0) return nullptr;
            for (const auto& target : targets)
                if (target.joint && int(target.index) == node) return &target;
            return nullptr;
        };
        // Saved semantic assignments take precedence across avatars. Exact
        // identity and legacy name matching remain available for other tracks.
        if (!preserveLocalKeys && (source.previewPrefab.empty() || rig.prefabPath.empty() ||
                source.previewPrefab != rig.prefabPath)) match = humanoidTarget();
        if (path.empty())
            for (const auto& target : targets)
                if (target.index == channel.nodeIndex)
                { match = &target; break; }
        for (const auto& target : targets)
            if (!match && target.path == path)
            { match = &target; break; }
        if (!match && !path.empty())
        {
            const std::string role = Role(Leaf(path));
            const std::string name = NormalizedName(Leaf(path));
            const std::string parentRole = AncestorRole(path);
            std::vector<const Target*> candidates;
            for (const auto& target : targets)
                if (inferJoint && target.joint && ((!role.empty() && target.role == role) ||
                    (role.empty() && !name.empty() &&
                        NormalizedName(Leaf(target.path)) == name)))
                    candidates.push_back(&target);
            if (candidates.size() > 1 && !parentRole.empty())
            {
                candidates.erase(std::remove_if(candidates.begin(), candidates.end(),
                    [&](const Target* candidate)
                    { return candidate->parentRole != parentRole; }), candidates.end());
            }
            if (candidates.size() == 1) match = candidates.front();
        }
        if (!match) match = humanoidTarget();
        if (match && owner.count(match->index) && owner[match->index] != path &&
            owner[match->index] != match->path && AncestorRole(owner[match->index]).empty() &&
            !AncestorRole(path).empty())
        {
            // FBX exports can give a mesh and a bone the same leaf name.
            // Prefer the channel under a recognized skeletal parent chain.
            const auto previousPath = owner[match->index];
            for (size_t previous = 0; previous < channelIndex; ++previous)
                if (result.clip.channels[previous].nodeIndex == match->index)
                {
                    result.clip.channels[previous].nodeIndex = std::numeric_limits<unsigned>::max();
                    result.clip.channels[previous].targetPath = previousPath;
                    ++result.unmatchedChannels;
                }
            if (std::find(result.unmatchedPaths.begin(), result.unmatchedPaths.end(), previousPath) == result.unmatchedPaths.end())
                result.unmatchedPaths.push_back(previousPath);
            owner.erase(match->index);
        }
        if (!match || (owner.count(match->index) && owner[match->index] != path))
        {
            ++result.unmatchedChannels;
            if (std::find(result.unmatchedPaths.begin(), result.unmatchedPaths.end(),
                    path) == result.unmatchedPaths.end())
                result.unmatchedPaths.push_back(path);
            mapped.nodeIndex = std::numeric_limits<unsigned>::max();
            // Keep distinct legacy numeric rows assignable even when the file
            // has no saved skeleton or node paths. Never reuse source indices
            // as target indices on an unrelated avatar.
            mapped.targetPath = path.empty()
                ? "@source-node/" + std::to_string(channel.nodeIndex) : path;
            continue;
        }
        owner[match->index] = path;
        mapped.nodeIndex = match->index;
        mapped.targetPath = match->path;
        // FBX helper nodes bake axis corrections into the source bone's parent.
        // Copying its local quaternion or centimeters directly onto a different
        // rig destroys that rig's bind pose even when the bone names agree.
        if (!preserveLocalKeys &&
            channel.interpolation != AnimationChannel::Interpolation::CubicSpline &&
            (source.previewPrefab.empty() ||
                source.previewPrefab != rig.prefabPath ||
                !SameBindPose(path, model.ResolveNode(match->index), bindNodes)))
            if (const auto sourceNode = bindNodes.find(path);
                sourceNode != bindNodes.end())
            {
                const auto* targetNode = model.ResolveNode(match->index);
                if (targetNode)
                {
                    const glm::quat sourceParent = sourceWorldRotation(
                        sourceWorldRotation, sourceNode->second->parent);
                    const glm::quat targetParent = ObjectWorldRotation(
                        targetNode->Parent);
                    const glm::quat conversion = glm::normalize(
                        glm::inverse(targetParent) * sourceParent);
                    if (channel.path == AnimationChannel::Path::Rotation &&
                        channel.valueWidth == 4)
                    {
                        const glm::quat sourceRest = LocalRotation(sourceNode->second->rotation);
                        const glm::quat targetRest = LocalRotation(
                            targetNode->transform.rotation);
                        for (size_t key = 0; key + 3 < mapped.values.size(); key += 4)
                        {
                            const glm::quat animated = glm::normalize(glm::quat(
                                mapped.values[key + 3], mapped.values[key],
                                mapped.values[key + 1], mapped.values[key + 2]));
                            const glm::quat retargeted = glm::normalize(conversion *
                                animated * glm::inverse(sourceRest) *
                                glm::inverse(conversion) * targetRest);
                            mapped.values[key] = retargeted.x;
                            mapped.values[key + 1] = retargeted.y;
                            mapped.values[key + 2] = retargeted.z;
                            mapped.values[key + 3] = retargeted.w;
                        }
                    }
                    else if (channel.path == AnimationChannel::Path::Translation &&
                        channel.valueWidth == 3 && mapped.values.size() >= 3)
                    {
                        const glm::vec3 rest = targetNode->transform.position;
                        for (size_t key = 0; key + 2 < mapped.values.size(); key += 3)
                        {
                            mapped.values[key] = rest.x;
                            mapped.values[key + 1] = rest.y;
                            mapped.values[key + 2] = rest.z;
                        }
                    }
                    else if (channel.path == AnimationChannel::Path::Scale &&
                        channel.valueWidth == 3)
                    {
                        const glm::vec3 sourceRest = sourceNode->second->scale;
                        const glm::vec3 targetRest = targetNode->transform.scale;
                        for (size_t key = 0; key + 2 < mapped.values.size(); key += 3)
                            for (glm::length_t axis = 0; axis < 3; ++axis)
                                mapped.values[key + axis] = targetRest[axis] *
                                    (std::abs(sourceRest[axis]) > 1e-6f
                                        ? mapped.values[key + axis] /
                                            sourceRest[axis] : 1.f);
                    }
                }
            }
        if (match->path != path) ++result.inferredChannels;
    }
    return result;
}
}
