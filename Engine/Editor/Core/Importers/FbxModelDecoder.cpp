#include "Editor/Core/Importers/FbxModelDecoder.h"
#include "Editor/Core/Importers/AssetJobControl.h"
#include "Editor/Core/Importers/LegacyFbxModelDecoder.h"
#include "Editor/Core/Importers/ControlRigImport.h"
#include "Core/Model/Animation/DeformBones.h"
#include "Core/Serialization/Json.h"

#include <assimp/Importer.hpp>
#include <assimp/config.h>
#include <assimp/material.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>
#include <ufbx.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <limits>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace Engine::Editor
{
namespace
{
glm::vec3 Vec3(const aiVector3D& value) { return { value.x, value.y, value.z }; }
glm::quat Quat(const aiQuaternion& value) { return { value.w, value.x, value.y, value.z }; }
glm::quat Facing(const aiVector3D& direction, const aiVector3D& up)
{
    const glm::vec3 forward = Vec3(direction);
    const glm::vec3 sourceUp = Vec3(up);
    if (glm::dot(forward, forward) < 1e-8f || glm::dot(sourceUp, sourceUp) < 1e-8f)
        return glm::quat(1.f, 0.f, 0.f, 0.f);
    const glm::vec3 z = glm::normalize(forward);
    const glm::vec3 x = glm::cross(sourceUp, z);
    if (glm::dot(x, x) < 1e-8f)
        return glm::quat(1.f, 0.f, 0.f, 0.f);
    const glm::vec3 right = glm::normalize(x);
    const glm::vec3 adjustedUp = glm::cross(z, right);
    return glm::normalize(glm::quat_cast(glm::mat3(right, adjustedUp, z)));
}
glm::mat4 Matrix(const aiMatrix4x4& value)
{
    // aiMatrix4x4 is row-major while GLM indexes column first.
    glm::mat4 result(1.f);
    result[0] = { value.a1, value.b1, value.c1, value.d1 };
    result[1] = { value.a2, value.b2, value.c2, value.d2 };
    result[2] = { value.a3, value.b3, value.c3, value.d3 };
    result[3] = { value.a4, value.b4, value.c4, value.d4 };
    return result;
}

std::string Name(const aiString& value, const std::string& fallback)
{
    const std::string name = value.C_Str();
    return name.empty() ? fallback : name;
}

std::string TexturePath(const aiMaterial* material, aiTextureType type)
{
    aiString path;
    return material && material->GetTexture(type, 0, &path) == AI_SUCCESS
        ? std::string(path.C_Str()) : std::string{};
}

// FBX cannot represent arbitrary Blender node graphs. A companion material
// file can restore baked PBR inputs without changing mesh/rig/animation data.
bool ApplyMaterialCompanion(const std::string& sourcePath,
    Engine::Model::ImportedModel& model, std::string& error)
{
    namespace fs = std::filesystem;
    const fs::path path = sourcePath + ".materials.json";
    if (!fs::exists(path)) return true;
    try
    {
        const auto root = Engine::Serialization::JsonParseFile(path.string());
        if (root["version"].AsInt() != 1 || !root["materials"].IsArray())
            throw std::runtime_error("Expected version 1 and a materials array");
        const auto directory = fs::weakly_canonical(fs::path(sourcePath).parent_path());
        std::unordered_set<std::string> names;
        for (size_t i = 0; i < root["materials"].ArraySize(); ++i)
        {
            const auto& entry = root["materials"].ArrayAt(i);
            const auto& name = entry["name"].AsString();
            auto found = std::find_if(model.materials.begin(), model.materials.end(),
                [&](const auto& material) { return material.name == name; });
            if (name.empty() || found == model.materials.end() || !names.insert(name).second)
                throw std::runtime_error("Unknown or duplicate material: " + name);
            auto& material = *found;
            auto scalar = [&](const char* key, float& value)
            {
                if (!entry.Has(key)) return;
                const auto& input = entry[key];
                if (!input.IsNumber() || !std::isfinite(input.AsFloat()) ||
                    input.AsFloat() < 0.f || input.AsFloat() > 1.f)
                    throw std::runtime_error(std::string("Invalid ") + key + " for " + name);
                value = input.AsFloat();
            };
            scalar("metallic", material.metallic);
            scalar("roughness", material.roughness);
            scalar("alphaCutoff", material.alphaCutoff);
            if (entry.Has("emissiveColor"))
            {
                const auto& color = entry["emissiveColor"];
                if (!color.IsArray() || color.ArraySize() != 3)
                    throw std::runtime_error("Expected RGB emissiveColor for " + name);
                for (size_t component = 0; component < 3; ++component)
                {
                    const auto& value = color.ArrayAt(component);
                    if (!value.IsNumber() || !std::isfinite(value.AsFloat()) || value.AsFloat() < 0.f)
                        throw std::runtime_error("Invalid emissiveColor for " + name);
                    material.emissiveColor[static_cast<int>(component)] = value.AsFloat();
                }
            }
            if (entry.Has("baseColor"))
            {
                const auto& color = entry["baseColor"];
                if (!color.IsArray() || color.ArraySize() != 4)
                    throw std::runtime_error("Expected RGBA baseColor for " + name);
                for (size_t component = 0; component < 4; ++component)
                {
                    const auto& value = color.ArrayAt(component);
                    if (!value.IsNumber() || !std::isfinite(value.AsFloat()) ||
                        value.AsFloat() < 0.f || value.AsFloat() > 1.f)
                        throw std::runtime_error("Invalid baseColor for " + name);
                    material.baseColor[static_cast<int>(component)] = value.AsFloat();
                }
            }
            if (entry.Has("alphaMode"))
            {
                const auto& mode = entry["alphaMode"].AsString();
                if (mode != "Opaque" && mode != "Mask" && mode != "Blend")
                    throw std::runtime_error("Invalid alphaMode for " + name);
                material.alphaMode = mode;
            }
            if (entry.Has("doubleSided"))
            {
                if (!entry["doubleSided"].IsBool())
                    throw std::runtime_error("Expected doubleSided boolean for " + name);
                material.doubleSided = entry["doubleSided"].AsBool();
            }
            auto texture = [&](const char* key, std::string& value)
            {
                if (!entry.Has(key)) return;
                if (!entry[key].IsString())
                    throw std::runtime_error(std::string("Expected texture path: ") + key);
                const fs::path relative(entry[key].AsString());
                if (relative.empty()) { value.clear(); return; }
                const auto resolved = fs::weakly_canonical(directory / relative);
                const auto local = resolved.lexically_relative(directory);
                if (relative.is_absolute() || local.empty() ||
                    *local.begin() == ".." || !fs::is_regular_file(resolved))
                    throw std::runtime_error("Missing texture or path outside source directory: " + relative.string());
                value = relative.generic_string();
            };
            texture("baseColorTexture", material.baseColorTexture);
            texture("metallicRoughnessTexture", material.metallicRoughnessTexture);
            texture("normalTexture", material.normalTexture);
            texture("occlusionTexture", material.occlusionTexture);
            texture("emissiveTexture", material.emissiveTexture);
        }
        return true;
    }
    catch (const std::exception& exception)
    {
        error = "Invalid FBX material companion " + path.string() + ": " + exception.what();
        return false;
    }
}

struct Influence { unsigned joint = 0; float weight = 0.f; };

void StoreInfluences(Engine::Model::AnimationVertex& vertex, std::vector<Influence> influences)
{
    influences.erase(std::remove_if(influences.begin(), influences.end(),
        [](const Influence& value) { return value.weight <= 0.f; }), influences.end());
    std::stable_sort(influences.begin(), influences.end(),
        [](const Influence& left, const Influence& right) { return left.weight > right.weight; });
    if (influences.size() > 8) influences.resize(8);
    float total = 0.f;
    for (const Influence& influence : influences) total += influence.weight;
    if (total <= 0.f) return;
    for (size_t index = 0; index < influences.size(); ++index)
    {
        float* joints = index < 4 ? vertex.joints0 : vertex.joints1;
        float* weights = index < 4 ? vertex.weights0 : vertex.weights1;
        const size_t slot = index & 3u;
        joints[slot] = static_cast<float>(influences[index].joint);
        weights[slot] = influences[index].weight / total;
    }
}

Engine::Model::AnimationChannel VectorChannel(unsigned nodeIndex, Engine::Model::AnimationChannel::Path path,
    const aiVectorKey* keys, unsigned count, double ticksPerSecond)
{
    Engine::Model::AnimationChannel channel;
    channel.nodeIndex = nodeIndex;
    channel.path = path;
    channel.valueWidth = 3;
    channel.times.reserve(count);
    channel.values.reserve(static_cast<size_t>(count) * 3);
    for (unsigned index = 0; index < count; ++index)
    {
        channel.times.push_back(static_cast<float>(keys[index].mTime / ticksPerSecond));
        const aiVector3D& value = keys[index].mValue;
        channel.values.insert(channel.values.end(), { value.x, value.y, value.z });
    }
    return channel;
}

// Assimp splits FBX pivot and pre-rotation properties into helper nodes, but
// its animation channels on those nodes do not reconstruct the authored pose
// for animation-only Mixamo exports. ufbx evaluates those FBX properties as a
// whole, producing a compact local TRS hierarchy with the intended motion.
bool DecodeAnimationOnly(const std::string& sourcePath,
    Engine::Model::ImportedModel& model, std::string& error)
{
    const auto validTransform = [](const ufbx_transform& transform)
    {
        const auto finite3 = [](const ufbx_vec3& value)
        { return std::isfinite(value.x) && std::isfinite(value.y) &&
            std::isfinite(value.z); };
        const auto& rotation = transform.rotation;
        const double lengthSquared = rotation.x * rotation.x +
            rotation.y * rotation.y + rotation.z * rotation.z +
            rotation.w * rotation.w;
        return finite3(transform.translation) && finite3(transform.scale) &&
            std::isfinite(lengthSquared) && lengthSquared > 1e-12;
    };
    ufbx_error loadError{};
    std::unique_ptr<ufbx_scene, decltype(&ufbx_free_scene)> scene(
        ufbx_load_file(sourcePath.c_str(), nullptr, &loadError), ufbx_free_scene);
    if (!scene || scene->meshes.count || !scene->nodes.count)
    {
        char message[1024]{};
        ufbx_format_error(message, sizeof(message), &loadError);
        error = std::string("Could not evaluate animation-only FBX: ") + message;
        return false;
    }
    model = {};
    model.name = std::filesystem::path(sourcePath).stem().string();
    model.sourceFormat = "fbx";
    model.unitScaleToMeters = static_cast<float>(scene->settings.unit_meters);
    if (!(model.unitScaleToMeters > 0.f) ||
        !std::isfinite(model.unitScaleToMeters))
    { error = "Animation-only FBX has invalid units"; return false; }

    std::unordered_map<const ufbx_node*, unsigned> indices;
    for (size_t index = 0; index < scene->nodes.count; ++index)
    {
        const auto* source = scene->nodes.data[index];
        Engine::Model::ImportedNode node;
        node.name = source->name.length
            ? std::string(source->name.data, source->name.length)
            : "Node " + std::to_string(index + 1);
        if (source->parent)
        {
            const auto parent = indices.find(source->parent);
            if (parent == indices.end())
            { error = "Animation-only FBX node order is invalid"; return false; }
            node.parent = static_cast<int>(parent->second);
        }
        const auto& transform = source->local_transform;
        if (!validTransform(transform))
        { error = "Animation-only FBX contains an invalid rest transform"; return false; }
        node.translation = { static_cast<float>(transform.translation.x),
            static_cast<float>(transform.translation.y),
            static_cast<float>(transform.translation.z) };
        node.rotation = glm::normalize(glm::quat(
            static_cast<float>(transform.rotation.w),
            static_cast<float>(transform.rotation.x),
            static_cast<float>(transform.rotation.y),
            static_cast<float>(transform.rotation.z)));
        node.scale = { static_cast<float>(transform.scale.x),
            static_cast<float>(transform.scale.y),
            static_cast<float>(transform.scale.z) };
        indices.emplace(source, static_cast<unsigned>(index));
        model.nodes.push_back(std::move(node));
    }

    const size_t stackCount = scene->anim_stacks.count;
    for (size_t stackIndex = 0; stackIndex < stackCount; ++stackIndex)
    {
        const ufbx_anim_stack* stack = scene->anim_stacks.data[stackIndex];
        const double duration = stack->time_end - stack->time_begin;
        if (!(duration > 0.0) || !std::isfinite(duration)) continue;
        Engine::Model::ImportedAnimation animation;
        animation.name = stack->name.length
            ? std::string(stack->name.data, stack->name.length)
            : "Animation " + std::to_string(stackIndex + 1);
        animation.duration = static_cast<float>(duration);
        std::vector<Engine::Model::AnimationChannel> channels(model.nodes.size() * 3);
        for (unsigned node = 0; node < model.nodes.size(); ++node)
            for (unsigned property = 0; property < 3; ++property)
            {
                auto& channel = channels[static_cast<size_t>(node) * 3 + property];
                channel.nodeIndex = node;
                channel.path = static_cast<Engine::Model::AnimationChannel::Path>(property);
                channel.valueWidth = property == 1 ? 4u : 3u;
            }
        if (duration > 2000.0)
        { error = "Animation-only FBX exceeds the supported 2000-second clip length"; return false; }
        const unsigned intervals = std::max(1u,
            static_cast<unsigned>(std::ceil(duration * 60.0)));
        std::vector<double> sampleTimes;
        sampleTimes.reserve(intervals + 1);
        for (unsigned frame = 0; frame <= intervals; ++frame)
            sampleTimes.push_back(duration * frame / intervals);
        // Include authored times: a short key or step can fall between 60 Hz
        // samples and would otherwise disappear from the exported .anim.
        for (size_t layerIndex = 0; layerIndex < stack->layers.count; ++layerIndex)
        {
            const ufbx_anim_layer* layer = stack->layers.data[layerIndex];
            for (size_t valueIndex = 0; valueIndex < layer->anim_values.count; ++valueIndex)
            {
                const ufbx_anim_value* value = layer->anim_values.data[valueIndex];
                for (const ufbx_anim_curve* curve : value->curves)
                    if (curve)
                        for (size_t keyIndex = 0; keyIndex < curve->keyframes.count;
                            ++keyIndex)
                        {
                            const ufbx_keyframe& key = curve->keyframes.data[keyIndex];
                            if (!std::isfinite(key.time) ||
                                key.time < stack->time_begin ||
                                key.time > stack->time_end) continue;
                            const double time = key.time - stack->time_begin;
                            sampleTimes.push_back(time);
                            if (key.interpolation == UFBX_INTERPOLATION_CONSTANT_PREV &&
                                keyIndex + 1 < curve->keyframes.count)
                            {
                                const double next = curve->keyframes.data[keyIndex + 1].time -
                                    stack->time_begin;
                                sampleTimes.push_back(std::max(0.0,
                                    next - 1.0 / 6000.0));
                            }
                            if (key.interpolation == UFBX_INTERPOLATION_CONSTANT_NEXT)
                                sampleTimes.push_back(std::min(duration,
                                    time + 1.0 / 6000.0));
                        }
            }
        }
        std::vector<std::vector<float>> sourceTimes(channels.size());
        for (const ufbx_anim_layer* layer : stack->layers)
            for (const ufbx_anim_prop& property : layer->anim_props)
            {
                const auto node = property.element->type == UFBX_ELEMENT_NODE
                    ? indices.find(ufbx_as_node(property.element)) : indices.end();
                const std::string name(property.prop_name.data, property.prop_name.length);
                const int path = name == UFBX_Lcl_Translation ? 0 : name == UFBX_Lcl_Rotation ? 1 : name == UFBX_Lcl_Scaling ? 2 : -1;
                if (node == indices.end() || path < 0) continue;
                auto& times = sourceTimes[static_cast<size_t>(node->second) * 3 + path];
                for (const ufbx_anim_curve* curve : property.anim_value->curves)
                    if (curve)
                        for (const ufbx_keyframe& key : curve->keyframes)
                            if (key.time >= stack->time_begin && key.time <= stack->time_end)
                                times.push_back(static_cast<float>(key.time - stack->time_begin));
            }
        std::sort(sampleTimes.begin(), sampleTimes.end());
        sampleTimes.erase(std::unique(sampleTimes.begin(), sampleTimes.end(),
            [](double a, double b) { return std::abs(a - b) < 1e-7; }),
            sampleTimes.end());
        if (sampleTimes.size() > 150000 ||
            (model.nodes.size() && sampleTimes.size() >
                3000000 / model.nodes.size()))
        { error = "Animation-only FBX has too many node samples"; return false; }
        for (double sampleTime : sampleTimes)
        {
            const double time = stack->time_begin + sampleTime;
            std::unique_ptr<ufbx_scene, decltype(&ufbx_free_scene)> pose(
                ufbx_evaluate_scene(scene.get(), stack->anim, time,
                    nullptr, &loadError), ufbx_free_scene);
            if (!pose || pose->nodes.count != model.nodes.size())
            { error = "Could not sample animation-only FBX"; return false; }
            for (unsigned node = 0; node < model.nodes.size(); ++node)
            {
                const auto& transform = pose->nodes.data[node]->local_transform;
                if (!validTransform(transform))
                { error = "Animation-only FBX contains an invalid animated transform"; return false; }
                auto& translation = channels[static_cast<size_t>(node) * 3];
                auto& rotation = channels[static_cast<size_t>(node) * 3 + 1];
                auto& scale = channels[static_cast<size_t>(node) * 3 + 2];
                const float keyTime = static_cast<float>(sampleTime);
                translation.times.push_back(keyTime);
                rotation.times.push_back(keyTime);
                scale.times.push_back(keyTime);
                translation.values.insert(translation.values.end(), {
                    static_cast<float>(transform.translation.x),
                    static_cast<float>(transform.translation.y),
                    static_cast<float>(transform.translation.z) });
                rotation.values.insert(rotation.values.end(), {
                    static_cast<float>(transform.rotation.x),
                    static_cast<float>(transform.rotation.y),
                    static_cast<float>(transform.rotation.z),
                    static_cast<float>(transform.rotation.w) });
                scale.values.insert(scale.values.end(), {
                    static_cast<float>(transform.scale.x),
                    static_cast<float>(transform.scale.y),
                    static_cast<float>(transform.scale.z) });
            }
        }
        for (auto& channel : channels)
        {
            bool differs = false;
            const auto& rest = model.nodes[channel.nodeIndex];
            for (size_t key = 0; key < channel.times.size() && !differs; ++key)
            {
                const size_t offset = key * channel.valueWidth;
                if (channel.path == Engine::Model::AnimationChannel::Path::Rotation)
                {
                    const glm::quat value(channel.values[offset + 3],
                        channel.values[offset], channel.values[offset + 1],
                        channel.values[offset + 2]);
                    differs = std::abs(glm::dot(value, rest.rotation)) < .99999f;
                }
                else
                {
                    const glm::vec3 value(channel.values[offset],
                        channel.values[offset + 1], channel.values[offset + 2]);
                    const glm::vec3 base = channel.path ==
                        Engine::Model::AnimationChannel::Path::Translation
                        ? rest.translation : rest.scale;
                    differs = glm::length(value - base) > 1e-4f;
                }
            }
            if (!differs) continue;
            auto& times = sourceTimes[static_cast<size_t>(&channel - channels.data())];
            std::sort(times.begin(), times.end());
            times.erase(std::unique(times.begin(), times.end()), times.end());
            animation.sourceKeyTimes.push_back(std::move(times));
            animation.channels.push_back(std::move(channel));
        }
        model.animations.push_back(std::move(animation));
    }
    if (model.animations.empty())
    { error = "Animation-only FBX has no playable animation"; return false; }

    Engine::Model::ImportedSkin skin;
    skin.name = model.name + " Skeleton";
    std::vector<bool> jointNodes(model.nodes.size(), false);
    for (const auto& animation : model.animations)
        for (const auto& channel : animation.channels)
            if (channel.nodeIndex < jointNodes.size())
                jointNodes[channel.nodeIndex] = true;
    for (unsigned node = 0; node < model.nodes.size(); ++node)
        jointNodes[node] = jointNodes[node] || scene->nodes.data[node]->bone != nullptr;
    if (std::none_of(jointNodes.begin(), jointNodes.end(),
            [](bool value) { return value; }))
        for (unsigned node = 1; node < model.nodes.size(); ++node)
            jointNodes[node] = true;
    std::vector<glm::mat4> world(model.nodes.size(), glm::mat4(1.f));
    for (unsigned node = 0; node < model.nodes.size(); ++node)
    {
        const auto& value = model.nodes[node];
        const glm::mat4 local = glm::translate(glm::mat4(1.f), value.translation) *
            glm::mat4_cast(value.rotation) *
            glm::scale(glm::mat4(1.f), value.scale);
        world[node] = value.parent < 0 ? local :
            world[static_cast<size_t>(value.parent)] * local;
        if (jointNodes[node])
        {
            skin.jointNodes.push_back(node);
            skin.inverseBindMatrices.push_back(glm::inverse(world[node]));
        }
    }
    if (skin.jointNodes.empty())
    { error = "Animation-only FBX has no skeleton"; return false; }
    model.skins.push_back(std::move(skin));
    return true;
}
}

// Assimp animation channels identify their target by name, losing the FBX
// connection identity when separate armatures reuse a bone name. Recover those
// channels from ufbx and bind them through the complete source hierarchy.
static bool AppendDuplicateNodeAnimations(const ufbx_scene& scene,
    const std::unordered_set<std::string>& names,
    const Engine::Model::ImportedModel& model,
    Engine::Model::ImportedAnimation& animation, std::string& error)
{
    const ufbx_anim_stack* stack = nullptr;
    for (const auto* candidate : scene.anim_stacks)
        if (std::string(candidate->name.data, candidate->name.length) == animation.name)
        {
            if (stack) { error = "FBX animation stack name is ambiguous: " + animation.name; return false; }
            stack = candidate;
        }
    if (!stack) { error = "Could not resolve FBX animation stack: " + animation.name; return false; }
    ufbx_bake_opts options{};
    options.trim_start_time = true;
    options.resample_rate = 60.0;
    ufbx_error bakeError{};
    std::unique_ptr<ufbx_baked_anim, decltype(&ufbx_free_baked_anim)> baked(
        ufbx_bake_anim(&scene, stack->anim, &options, &bakeError), ufbx_free_baked_anim);
    if (!baked)
    {
        char message[1024]{};
        ufbx_format_error(message, sizeof(message), &bakeError);
        error = std::string("Could not bake duplicate-name FBX animation: ") + message;
        return false;
    }
    std::unordered_set<std::string> resolved;
    for (const auto& track : baked->nodes)
    {
        const auto* node = scene.nodes.data[track.typed_id];
        const std::string name(node->name.data, node->name.length);
        if (!names.count(name)) continue;
        unsigned target = static_cast<unsigned>(model.nodes.size());
        for (unsigned index = 0; index < model.nodes.size(); ++index)
        {
            if (model.nodes[index].name != name) continue;
            int imported = static_cast<int>(index);
            const ufbx_node* original = node;
            while (original->parent && imported >= 0 && model.nodes[imported].parent >= 0)
            {
                if (model.nodes[imported].name.find("$AssimpFbx$") != std::string::npos)
                { imported = model.nodes[imported].parent; continue; }
                if (model.nodes[imported].name != std::string(original->name.data, original->name.length)) break;
                imported = model.nodes[imported].parent;
                original = original->parent;
            }
            if (original->parent || imported < 0 || model.nodes[imported].parent >= 0) continue;
            if (target != model.nodes.size())
            { error = "FBX duplicate bone hierarchy is ambiguous: " + name; return false; }
            target = index;
        }
        if (target == model.nodes.size())
        { error = "Could not match FBX duplicate bone hierarchy: " + name; return false; }
        // Baked local TRS must use the same basis as the imported node. Reject
        // split pivot/helper transforms rather than applying curves in a wrong basis.
        const auto& rest = model.nodes[target];
        const auto& transform = node->local_transform;
        const glm::vec3 translation(static_cast<float>(transform.translation.x),
            static_cast<float>(transform.translation.y), static_cast<float>(transform.translation.z));
        const glm::vec3 scale(static_cast<float>(transform.scale.x),
            static_cast<float>(transform.scale.y), static_cast<float>(transform.scale.z));
        const glm::quat rotation(static_cast<float>(transform.rotation.w),
            static_cast<float>(transform.rotation.x), static_cast<float>(transform.rotation.y),
            static_cast<float>(transform.rotation.z));
        if (glm::length(translation - rest.translation) > 1e-3f ||
            glm::length(scale - rest.scale) > 1e-3f ||
            std::abs(glm::dot(glm::normalize(rotation), glm::normalize(rest.rotation))) < .99999f)
        { error = "FBX duplicate bone has incompatible pivot transforms: " + name; return false; }
        const auto vectorChannel = [&](const ufbx_baked_vec3_list& keys,
            Engine::Model::AnimationChannel::Path path)
        {
            if (!keys.count) return;
            Engine::Model::AnimationChannel channel;
            channel.nodeIndex = target;
            channel.path = path;
            channel.valueWidth = 3;
            for (const auto& key : keys)
            {
                channel.times.push_back(static_cast<float>(key.time));
                channel.values.insert(channel.values.end(), { static_cast<float>(key.value.x),
                    static_cast<float>(key.value.y), static_cast<float>(key.value.z) });
            }
            animation.channels.push_back(std::move(channel));
        };
        vectorChannel(track.translation_keys, Engine::Model::AnimationChannel::Path::Translation);
        vectorChannel(track.scale_keys, Engine::Model::AnimationChannel::Path::Scale);
        if (track.rotation_keys.count)
        {
            Engine::Model::AnimationChannel channel;
            channel.nodeIndex = target;
            channel.path = Engine::Model::AnimationChannel::Path::Rotation;
            channel.valueWidth = 4;
            for (const auto& key : track.rotation_keys)
            {
                channel.times.push_back(static_cast<float>(key.time));
                channel.values.insert(channel.values.end(), { static_cast<float>(key.value.x),
                    static_cast<float>(key.value.y), static_cast<float>(key.value.z),
                    static_cast<float>(key.value.w) });
            }
            animation.channels.push_back(std::move(channel));
        }
        resolved.insert(name);
    }
    if (resolved.size() != names.size())
    { error = "Could not recover all duplicate-name FBX animation channels"; return false; }
    return true;
}

static bool DecodeFile(const std::string& sourcePath, Engine::Model::ImportedModel& model,
    std::string& error)
{
    AssetJobCheckpoint(0.03f);
    // Assimp's FBX reader starts at binary FBX 7.1. Report legacy files
    // before the parser produces an opaque FBX-DOM failure.
    std::ifstream sourceFile(sourcePath, std::ios::binary);
    if (!sourceFile)
    {
        error = "Could not open FBX source: " + sourcePath;
        return false;
    }
    std::array<unsigned char, 27> header{};
    sourceFile.read(reinterpret_cast<char*>(header.data()), header.size());
    if (sourceFile.gcount() == static_cast<std::streamsize>(header.size()) &&
        std::memcmp(header.data(), "Kaydara FBX Binary", 18) == 0)
    {
        const unsigned version = static_cast<unsigned>(header[23]) |
            (static_cast<unsigned>(header[24]) << 8) |
            (static_cast<unsigned>(header[25]) << 16) |
            (static_cast<unsigned>(header[26]) << 24);
        if (version < 7100)
            return LegacyFbxModelDecoder::Decode(sourcePath, model, error);
    }
    Assimp::Importer importer;
    importer.SetPropertyInteger(AI_CONFIG_PP_LBW_MAX_WEIGHTS, 8);
    const aiScene* scene = importer.ReadFile(sourcePath,
        aiProcess_Triangulate | aiProcess_JoinIdenticalVertices |
        aiProcess_GenSmoothNormals | aiProcess_CalcTangentSpace |
        aiProcess_SortByPType | aiProcess_ValidateDataStructure |
        aiProcess_LimitBoneWeights);
    AssetJobCheckpoint(0.2f);
    if (!scene || !scene->mRootNode)
    {
        error = importer.GetErrorString();
        // ASCII 6.x files do not carry the binary version header above.
        if (error.find("old format version") != std::string::npos)
            return LegacyFbxModelDecoder::Decode(sourcePath, model, error);
        // Some valid animation-only FBX files are rejected by Assimp before
        // it can report a mesh and animation count. Let ufbx handle those.
        std::string animationError;
        if (DecodeAnimationOnly(sourcePath, model, animationError))
            return true;
        return false;
    }

    if (scene->mNumMeshes == 0 && scene->mNumAnimations > 0)
        return DecodeAnimationOnly(sourcePath, model, error);

    model = {};
    model.name = std::filesystem::path(sourcePath).stem().string();
    model.sourceFormat = "fbx";
    // FBX UnitScaleFactor expresses centimeters per source unit. Assimp
    // exposes it as float in this reader; other readers may use double.
    float sourceUnits = 1.f;
    if (scene->mMetaData && !scene->mMetaData->Get("UnitScaleFactor", sourceUnits))
    {
        double doubleUnits = 1.0;
        if (scene->mMetaData->Get("UnitScaleFactor", doubleUnits))
            sourceUnits = static_cast<float>(doubleUnits);
    }
    model.unitScaleToMeters = sourceUnits * 0.01f;
    if (!std::isfinite(model.unitScaleToMeters) || model.unitScaleToMeters <= 0.f)
    {
        error = "FBX has invalid source units";
        return false;
    }

    for (unsigned index = 0; index < scene->mNumTextures; ++index)
    {
        const aiTexture* source = scene->mTextures[index];
        // FBX normally embeds PNG/JPEG bytes (height == 0). Raw texels need an
        // image encoder and are deliberately left unresolved instead of being
        // written as a misleading image file.
        if (!source || source->mHeight != 0 || source->mWidth == 0) continue;
        Engine::Model::ImportedTexture texture;
        texture.source = "*" + std::to_string(index);
        std::string extension = source->achFormatHint;
        if (extension.empty()) extension = "bin";
        texture.name = "Embedded " + std::to_string(index + 1) + "." + extension;
        const std::byte* begin = reinterpret_cast<const std::byte*>(source->pcData);
        texture.bytes.assign(begin, begin + source->mWidth);
        model.textures.push_back(std::move(texture));
    }

    std::unordered_map<std::string, unsigned> nodeByName;
    std::unordered_map<std::string, std::vector<unsigned>> nodesByName;
    std::vector<unsigned> meshOwnerNode(scene->mNumMeshes, 0);
    std::function<void(const aiNode*, int)> readNode = [&](const aiNode* source, int parent)
    {
        if ((model.nodes.size() & 127u) == 0) AssetJobCheckpoint();
        const unsigned index = static_cast<unsigned>(model.nodes.size());
        Engine::Model::ImportedNode node;
        node.name = Name(source->mName, "Node " + std::to_string(index + 1));
        node.parent = parent;
        aiVector3D scale, translation;
        aiQuaternion rotation;
        source->mTransformation.Decompose(scale, rotation, translation);
        node.translation = Vec3(translation);
        node.rotation = Quat(rotation);
        node.scale = Vec3(scale);
        node.primitives.assign(source->mMeshes, source->mMeshes + source->mNumMeshes);
        for (unsigned mesh = 0; mesh < source->mNumMeshes; ++mesh)
            if (source->mMeshes[mesh] < meshOwnerNode.size())
                meshOwnerNode[source->mMeshes[mesh]] = index;
        model.nodes.push_back(std::move(node));
        nodeByName.emplace(source->mName.C_Str(), index);
        nodesByName[source->mName.C_Str()].push_back(index);
        for (unsigned child = 0; child < source->mNumChildren; ++child)
            readNode(source->mChildren[child], static_cast<int>(index));
    };
    readNode(scene->mRootNode, -1);

    for (unsigned index = 0; index < scene->mNumCameras; ++index)
    {
        const aiCamera* source = scene->mCameras[index];
        const auto node = nodeByName.find(source->mName.C_Str());
        if (node == nodeByName.end()) continue;
        Engine::Model::ImportedCamera camera;
        camera.nodeIndex = node->second;
        camera.position = Vec3(source->mPosition);
        camera.rotation = Facing(source->mLookAt, source->mUp);
        const float aspect = source->mAspect > 0.f ? source->mAspect : 16.f / 9.f;
        camera.verticalFov = glm::degrees(2.f * std::atan(std::tan(source->mHorizontalFOV) / aspect));
        camera.nearPlane = source->mClipPlaneNear;
        camera.farPlane = source->mClipPlaneFar;
        camera.orthographic = source->mOrthographicWidth > 0.f;
        camera.orthographicSize = camera.orthographic ? source->mOrthographicWidth / aspect : 5.f;
        model.cameras.push_back(camera);
    }

    for (unsigned index = 0; index < scene->mNumLights; ++index)
    {
        const aiLight* source = scene->mLights[index];
        const auto node = nodeByName.find(source->mName.C_Str());
        if (node == nodeByName.end()) continue;
        Engine::Model::ImportedLight light;
        light.nodeIndex = node->second;
        light.position = Vec3(source->mPosition);
        light.rotation = Facing(source->mDirection, source->mUp);
        if (source->mType == aiLightSource_DIRECTIONAL)
            light.type = Engine::Model::ImportedLight::Type::Directional;
        else if (source->mType == aiLightSource_SPOT)
            light.type = Engine::Model::ImportedLight::Type::Spot;
        else if (source->mType != aiLightSource_POINT) continue;
        const glm::vec3 diffuse(source->mColorDiffuse.r, source->mColorDiffuse.g, source->mColorDiffuse.b);
        light.intensity = std::max({ diffuse.r, diffuse.g, diffuse.b });
        light.color = light.intensity > 0.f ? diffuse / light.intensity : glm::vec3(0.f);
        // A 1% attenuation cutoff approximates Assimp's distance law in the engine's range model.
        const float constant = source->mAttenuationConstant;
        const float linear = source->mAttenuationLinear;
        const float quadratic = source->mAttenuationQuadratic;
        if (quadratic > 0.f)
            light.range = std::max(0.01f, (-linear + std::sqrt(linear * linear + 4.f * quadratic * std::max(0.f, 100.f - constant))) / (2.f * quadratic));
        else if (linear > 0.f)
            light.range = std::max(0.01f, (100.f - constant) / linear);
        light.innerConeAngle = glm::degrees(source->mAngleInnerCone);
        light.outerConeAngle = glm::degrees(source->mAngleOuterCone);
        model.lights.push_back(light);
    }

    std::vector<glm::mat4> bindWorld(model.nodes.size(), glm::mat4(1.f));
    for (size_t index = 0; index < model.nodes.size(); ++index)
    {
        const auto& node = model.nodes[index];
        const glm::mat4 local = glm::translate(glm::mat4(1.f), node.translation) *
            glm::mat4_cast(node.rotation) * glm::scale(glm::mat4(1.f), node.scale);
        bindWorld[index] = node.parent < 0 ? local :
            bindWorld[static_cast<size_t>(node.parent)] * local;
    }

    model.materials.resize(scene->mNumMaterials);
    for (unsigned index = 0; index < scene->mNumMaterials; ++index)
    {
        AssetJobCheckpoint(0.3f);
        const aiMaterial* source = scene->mMaterials[index];
        Engine::Model::ImportedMaterial& material = model.materials[index];
        // FBX color layers are independent of the surface material. Keep the
        // data for painting, but do not multiply unused exporter color sets
        // (often black) into the material's diffuse color by default.
        material.useVertexColors = false;
        aiString materialName;
        if (source->Get(AI_MATKEY_NAME, materialName) == AI_SUCCESS)
            material.name = Name(materialName, "Material " + std::to_string(index + 1));
        aiColor4D color(1.f, 1.f, 1.f, 1.f);
        if (source->Get(AI_MATKEY_BASE_COLOR, color) != AI_SUCCESS)
            source->Get(AI_MATKEY_COLOR_DIFFUSE, color);
        material.baseColor = { color.r, color.g, color.b, color.a };
        aiColor3D emissive(0.f, 0.f, 0.f);
        if (source->Get(AI_MATKEY_COLOR_EMISSIVE, emissive) == AI_SUCCESS)
            material.emissiveColor = { emissive.r, emissive.g, emissive.b };
        source->Get(AI_MATKEY_METALLIC_FACTOR, material.metallic);
        source->Get(AI_MATKEY_ROUGHNESS_FACTOR, material.roughness);
        int twoSided = 0;
        source->Get(AI_MATKEY_TWOSIDED, twoSided);
        material.doubleSided = twoSided != 0;
        float opacity = material.baseColor.a;
        if (source->Get(AI_MATKEY_OPACITY, opacity) == AI_SUCCESS)
            material.baseColor.a = opacity;
        material.alphaMode = material.baseColor.a < 0.999f ? "Blend" : "Opaque";
        material.baseColorTexture = TexturePath(source, aiTextureType_BASE_COLOR);
        if (material.baseColorTexture.empty()) material.baseColorTexture = TexturePath(source, aiTextureType_DIFFUSE);
        material.metallicRoughnessTexture = TexturePath(source, aiTextureType_METALNESS);
        material.normalTexture = TexturePath(source, aiTextureType_NORMALS);
        if (material.normalTexture.empty()) material.normalTexture = TexturePath(source, aiTextureType_HEIGHT);
        material.occlusionTexture = TexturePath(source, aiTextureType_AMBIENT_OCCLUSION);
        material.emissiveTexture = TexturePath(source, aiTextureType_EMISSIVE);
    }

    // An adjacent sidecar supplies explicit texture paths when an FBX omits
    // its external texture references. Paths remain relative to the FBX so
    // the writer can copy them into the imported asset directory.
    std::filesystem::path materialMapPath(sourcePath);
    materialMapPath += ".materials.tsv";
    if (std::filesystem::exists(materialMapPath))
    {
        std::ifstream materialMap(materialMapPath);
        if (!materialMap)
        {
            error = "Could not open FBX material map: " + materialMapPath.string();
            return false;
        }
        std::string line;
        size_t lineNumber = 0;
        std::unordered_set<std::string> mappedMaterials;
        while (std::getline(materialMap, line))
        {
            ++lineNumber;
            if (line.empty() || line.front() == '#') continue;
            const size_t firstTab = line.find('\t');
            const size_t secondTab = firstTab == std::string::npos ?
                std::string::npos : line.find('\t', firstTab + 1);
            if (secondTab == std::string::npos ||
                line.find('\t', secondTab + 1) != std::string::npos)
            {
                error = "Invalid FBX material map line " + std::to_string(lineNumber);
                return false;
            }
            const std::string name = line.substr(0, firstTab);
            const std::filesystem::path texture =
                line.substr(firstTab + 1, secondTab - firstTab - 1);
            const std::string alpha = line.substr(secondTab + 1);
            const auto material = std::find_if(model.materials.begin(), model.materials.end(),
                [&](const Engine::Model::ImportedMaterial& candidate)
                { return candidate.name == name; });
            if (material == model.materials.end() || texture.empty() ||
                texture.is_absolute() ||
                (alpha != "Opaque" && alpha != "Mask" && alpha != "Blend") ||
                !mappedMaterials.insert(name).second)
            {
                error = "Invalid FBX material mapping on line " +
                    std::to_string(lineNumber);
                return false;
            }
            for (const auto& part : texture)
                if (part == "..")
                {
                    error = "FBX material texture must stay beside the source";
                    return false;
                }
            std::filesystem::path resolved =
                std::filesystem::path(sourcePath).parent_path();
            for (const auto& part : texture)
            {
                const auto matching = std::find_if(
                    std::filesystem::directory_iterator(resolved),
                    std::filesystem::directory_iterator(),
                    [&](const std::filesystem::directory_entry& entry)
                    { return entry.path().filename() == part; });
                if (matching == std::filesystem::directory_iterator())
                {
                    error = "FBX material texture path has missing or incorrect case: " +
                        texture.string();
                    return false;
                }
                resolved /= part;
            }
            if (!std::filesystem::is_regular_file(resolved))
            {
                error = "FBX material texture not found: " + texture.string();
                return false;
            }
            material->baseColorTexture = texture.generic_string();
            material->alphaMode = alpha;
        }
    }

    if (!ApplyMaterialCompanion(sourcePath, model, error)) return false;

    model.primitives.resize(scene->mNumMeshes);
    std::vector<std::vector<unsigned>> morphIndexRemaps(scene->mNumMeshes);
    for (unsigned meshIndex = 0; meshIndex < scene->mNumMeshes; ++meshIndex)
    {
        AssetJobCheckpoint(0.35f + 0.12f * static_cast<float>(meshIndex) /
            (std::max)(1u, scene->mNumMeshes));
        const aiMesh* source = scene->mMeshes[meshIndex];
        Engine::Model::ImportedPrimitive& primitive = model.primitives[meshIndex];
        primitive.name = Name(source->mName, "Mesh " + std::to_string(meshIndex + 1));
        primitive.materialIndex = source->mMaterialIndex < scene->mNumMaterials
            ? static_cast<int>(source->mMaterialIndex) : -1;

        std::vector<std::vector<Influence>> influences(source->mNumVertices);
        if (source->HasBones())
        {
            Engine::Model::ImportedSkin skin;
            skin.name = primitive.name + " Skeleton";
            glm::mat4 referenceBind(1.f);
            for (unsigned boneIndex = 0; boneIndex < source->mNumBones; ++boneIndex)
            {
                const aiBone* bone = source->mBones[boneIndex];
                const auto found = nodesByName.find(bone->mName.C_Str());
                if (found != nodesByName.end() && found->second.size() == 1)
                {
                    referenceBind = bindWorld[found->second.front()] *
                        Matrix(bone->mOffsetMatrix);
                    break;
                }
            }
            for (unsigned boneIndex = 0; boneIndex < source->mNumBones; ++boneIndex)
            {
                const aiBone* bone = source->mBones[boneIndex];
                const auto found = nodesByName.find(bone->mName.C_Str());
                if (found == nodesByName.end()) continue;
                unsigned jointNode = found->second.front();
                float bestError = std::numeric_limits<float>::infinity();
                for (unsigned candidate : found->second)
                {
                    const glm::mat4 rest = bindWorld[candidate] *
                        Matrix(bone->mOffsetMatrix);
                    float difference = 0.f;
                    for (int column = 0; column < 4; ++column)
                        for (int row = 0; row < 4; ++row)
                            difference += std::abs(rest[column][row] -
                                referenceBind[column][row]);
                    if (difference < bestError)
                    {
                        bestError = difference;
                        jointNode = candidate;
                    }
                }
                const unsigned paletteIndex = static_cast<unsigned>(skin.jointNodes.size());
                skin.jointNodes.push_back(jointNode);
                skin.inverseBindMatrices.push_back(Matrix(bone->mOffsetMatrix));
                for (unsigned weight = 0; weight < bone->mNumWeights; ++weight)
                {
                    const aiVertexWeight& value = bone->mWeights[weight];
                    if (value.mVertexId < influences.size())
                        influences[value.mVertexId].push_back({ paletteIndex, value.mWeight });
                }
            }
            if (!skin.jointNodes.empty())
            {
                primitive.skinIndex = static_cast<int>(model.skins.size());
                model.skins.push_back(std::move(skin));
            }
        }

        // This FBX exports FacialsExtra_ with a complete skin palette but no
        // positive vertex weights. Its expression geometry is attached to the
        // head, so keep it on that existing joint and inverse bind transform.
        // Do not invent weights for other meshes: missing authoring data there
        // should remain visible to import validation.
        if (primitive.name.find("FacialsExtra_") != std::string::npos &&
            primitive.skinIndex >= 0)
        {
            const Engine::Model::ImportedSkin& skin =
                model.skins[static_cast<size_t>(primitive.skinIndex)];
            const auto head = std::find_if(skin.jointNodes.begin(), skin.jointNodes.end(),
                [&](unsigned node) { return model.nodes[node].name == "head.x"; });
            if (head != skin.jointNodes.end())
            {
                const unsigned paletteIndex = static_cast<unsigned>(
                    std::distance(skin.jointNodes.begin(), head));
                for (auto& vertexInfluences : influences)
                    if (std::none_of(vertexInfluences.begin(), vertexInfluences.end(),
                        [](const Influence& value) { return value.weight > 0.f; }))
                        vertexInfluences.push_back({ paletteIndex, 1.f });
            }
        }

        primitive.morphTargets.reserve(source->mNumAnimMeshes);
        for (unsigned morphIndex = 0; morphIndex < source->mNumAnimMeshes; ++morphIndex)
        {
            const aiAnimMesh* morph = source->mAnimMeshes[morphIndex];
            Engine::Model::MorphTarget target;
            target.name = Name(morph->mName,
                "Morph " + std::to_string(morphIndex + 1));
            target.positions.resize(source->mNumVertices);
            if (morph->HasNormals()) target.normals.resize(source->mNumVertices);
            if (morph->HasTangentsAndBitangents()) target.tangents.resize(source->mNumVertices);
            for (unsigned vertex = 0; vertex < source->mNumVertices; ++vertex)
            {
                if (morph->HasPositions()) target.positions[vertex] = Vec3(morph->mVertices[vertex] - source->mVertices[vertex]);
                if (morph->HasNormals()) target.normals[vertex] = Vec3(morph->mNormals[vertex] - source->mNormals[vertex]);
                if (morph->HasTangentsAndBitangents()) target.tangents[vertex] = Vec3(morph->mTangents[vertex] - source->mTangents[vertex]);
            }
            primitive.morphTargets.push_back(std::move(target));
            // Assimp uses mWeight for the shape geometry's contribution to an
            // FBX blend-shape channel (often 1 for a single shape). It is not
            // the channel's initial expression weight in the imported model.
            primitive.morphWeights.push_back(0.f);
        }

        for (unsigned faceIndex = 0; faceIndex < source->mNumFaces; ++faceIndex)
        {
            const aiFace& face = source->mFaces[faceIndex];
            if (face.mNumIndices != 3) continue;
            for (unsigned corner = 0; corner < 3; ++corner)
            {
                const unsigned sourceIndex = face.mIndices[corner];
                Engine::Model::AnimationVertex vertex{};
                vertex.color[0] = vertex.color[1] = vertex.color[2] = vertex.color[3] = 1.f;
                const aiVector3D& position = source->mVertices[sourceIndex];
                vertex.pos[0] = position.x; vertex.pos[1] = position.y; vertex.pos[2] = position.z;
                if (source->HasNormals())
                {
                    const aiVector3D& normal = source->mNormals[sourceIndex];
                    vertex.normal[0] = normal.x; vertex.normal[1] = normal.y; vertex.normal[2] = normal.z;
                }
                if (source->HasTextureCoords(0))
                {
                    // Assimp FBX UVs use a bottom-left origin; engine image
                    // uploads and glTF UVs use a top-left origin. Convert both
                    // sets here, leaving image pixels and other importers alone.
                    vertex.uv[0] = source->mTextureCoords[0][sourceIndex].x;
                    vertex.uv[1] = 1.f - source->mTextureCoords[0][sourceIndex].y;
                }
                if (source->HasTextureCoords(1))
                {
                    vertex.uv1[0] = source->mTextureCoords[1][sourceIndex].x;
                    vertex.uv1[1] = 1.f - source->mTextureCoords[1][sourceIndex].y;
                }
                if (source->HasTangentsAndBitangents())
                {
                    const aiVector3D& tangent = source->mTangents[sourceIndex];
                    vertex.tangent[0] = tangent.x; vertex.tangent[1] = tangent.y; vertex.tangent[2] = tangent.z;
                    const aiVector3D handed = source->mNormals[sourceIndex] ^ tangent;
                    vertex.tangent[3] = handed * source->mBitangents[sourceIndex] < 0.f ? -1.f : 1.f;
                    if (source->HasTextureCoords(0)) vertex.tangent[3] *= -1.f;
                }
                if (source->HasVertexColors(0))
                {
                    const aiColor4D& value = source->mColors[0][sourceIndex];
                    vertex.color[0] = value.r; vertex.color[1] = value.g;
                    vertex.color[2] = value.b; vertex.color[3] = value.a;
                }
                StoreInfluences(vertex, influences[sourceIndex]);
                primitive.vertices.push_back(vertex);
            }
        }

        // Morph arrays must follow the expanded triangle vertex stream.
        for (Engine::Model::MorphTarget& target : primitive.morphTargets)
        {
            Engine::Model::MorphTarget expanded;
            expanded.name = target.name;
            expanded.positions.reserve(primitive.vertices.size());
            if (!target.normals.empty()) expanded.normals.reserve(primitive.vertices.size());
            if (!target.tangents.empty()) expanded.tangents.reserve(primitive.vertices.size());
            for (unsigned faceIndex = 0; faceIndex < source->mNumFaces; ++faceIndex)
                for (unsigned corner = 0; corner < source->mFaces[faceIndex].mNumIndices; ++corner)
                {
                    const unsigned vertex = source->mFaces[faceIndex].mIndices[corner];
                    expanded.positions.push_back(target.positions[vertex]);
                    if (!target.normals.empty()) expanded.normals.push_back(target.normals[vertex]);
                    if (!target.tangents.empty()) expanded.tangents.push_back(target.tangents[vertex]);
                }
            target = std::move(expanded);
        }
        // Assimp enumerates FBX blend-shape connections in an unstable order.
        // Keep mesh targets, their defaults, and animated weight indices in a
        // reproducible order so saved clips address the same expressions after
        // a fresh decode or import.
        auto& remap = morphIndexRemaps[meshIndex];
        remap.resize(primitive.morphTargets.size());
        std::vector<unsigned> order(remap.size());
        std::iota(order.begin(), order.end(), 0u);
        std::sort(order.begin(), order.end(), [&](unsigned a, unsigned b)
        {
            const auto& first = primitive.morphTargets[a];
            const auto& second = primitive.morphTargets[b];
            if (first.name != second.name) return first.name < second.name;
            const auto lessPosition = [](const glm::vec3& left,
                const glm::vec3& right)
            {
                if (left.x != right.x) return left.x < right.x;
                if (left.y != right.y) return left.y < right.y;
                return left.z < right.z;
            };
            return std::lexicographical_compare(first.positions.begin(),
                first.positions.end(), second.positions.begin(),
                second.positions.end(), lessPosition);
        });
        std::vector<Engine::Model::MorphTarget> sortedTargets;
        std::vector<float> sortedWeights;
        sortedTargets.reserve(order.size());
        sortedWeights.reserve(order.size());
        for (unsigned sorted = 0; sorted < order.size(); ++sorted)
        {
            const unsigned original = order[sorted];
            remap[original] = sorted;
            sortedTargets.push_back(std::move(primitive.morphTargets[original]));
            sortedWeights.push_back(primitive.morphWeights[original]);
        }
        primitive.morphTargets = std::move(sortedTargets);
        primitive.morphWeights = std::move(sortedWeights);
    }

    std::unique_ptr<ufbx_scene, decltype(&ufbx_free_scene)> identityScene(nullptr, ufbx_free_scene);
    model.animations.reserve(scene->mNumAnimations);
    for (unsigned animationIndex = 0; animationIndex < scene->mNumAnimations; ++animationIndex)
    {
        AssetJobCheckpoint(0.48f);
        const aiAnimation* source = scene->mAnimations[animationIndex];
        Engine::Model::ImportedAnimation animation;
        animation.name = Name(source->mName, "Animation " + std::to_string(animationIndex + 1));
        const double ticksPerSecond = source->mTicksPerSecond > 0.0 ? source->mTicksPerSecond : 25.0;
        animation.duration = static_cast<float>(source->mDuration / ticksPerSecond);
        std::unordered_set<std::string> duplicateNames;
        for (unsigned channel = 0; channel < source->mNumChannels; ++channel)
        {
            const std::string name = source->mChannels[channel]->mNodeName.C_Str();
            const auto found = nodesByName.find(name);
            if (found != nodesByName.end() && found->second.size() > 1)
                duplicateNames.insert(name);
        }
        if (!duplicateNames.empty())
        {
            if (!identityScene)
            {
                ufbx_load_opts options{};
                options.ignore_geometry = true;
                options.ignore_embedded = true;
                ufbx_error loadError{};
                identityScene.reset(ufbx_load_file(sourcePath.c_str(), &options, &loadError));
                if (!identityScene)
                { error = "Could not read FBX source identities for duplicate bone names"; return false; }
            }
            if (!AppendDuplicateNodeAnimations(*identityScene, duplicateNames, model, animation, error))
                return false;
        }
        for (unsigned channelIndex = 0; channelIndex < source->mNumChannels; ++channelIndex)
        {
            const aiNodeAnim* sourceChannel = source->mChannels[channelIndex];
            const std::string nodeName = sourceChannel->mNodeName.C_Str();
            if (duplicateNames.count(nodeName)) continue;
            const auto found = nodesByName.find(nodeName);
            if (found == nodesByName.end() || found->second.size() != 1)
            {
                error = "FBX animation channel has a missing or ambiguous node: " +
                    nodeName;
                return false;
            }
            const unsigned nodeIndex = found->second.front();
            if (sourceChannel->mNumPositionKeys)
                animation.channels.push_back(VectorChannel(nodeIndex,
                    Engine::Model::AnimationChannel::Path::Translation, sourceChannel->mPositionKeys,
                    sourceChannel->mNumPositionKeys, ticksPerSecond));
            if (sourceChannel->mNumScalingKeys)
                animation.channels.push_back(VectorChannel(nodeIndex,
                    Engine::Model::AnimationChannel::Path::Scale, sourceChannel->mScalingKeys,
                    sourceChannel->mNumScalingKeys, ticksPerSecond));
            if (sourceChannel->mNumRotationKeys)
            {
                Engine::Model::AnimationChannel channel;
                channel.nodeIndex = nodeIndex;
                channel.path = Engine::Model::AnimationChannel::Path::Rotation;
                channel.valueWidth = 4;
                channel.times.reserve(sourceChannel->mNumRotationKeys);
                channel.values.reserve(static_cast<size_t>(sourceChannel->mNumRotationKeys) * 4);
                for (unsigned key = 0; key < sourceChannel->mNumRotationKeys; ++key)
                {
                    const aiQuatKey& value = sourceChannel->mRotationKeys[key];
                    channel.times.push_back(static_cast<float>(value.mTime / ticksPerSecond));
                    channel.values.insert(channel.values.end(),
                        { value.mValue.x, value.mValue.y, value.mValue.z, value.mValue.w });
                }
                animation.channels.push_back(std::move(channel));
            }
        }
        for (unsigned channelIndex = 0; channelIndex < source->mNumMorphMeshChannels; ++channelIndex)
        {
            const aiMeshMorphAnim* sourceChannel = source->mMorphMeshChannels[channelIndex];
            unsigned meshIndex = scene->mNumMeshes;
            for (unsigned candidate = 0; candidate < scene->mNumMeshes; ++candidate)
                if (scene->mMeshes[candidate]->mName == sourceChannel->mName)
                { meshIndex = candidate; break; }
            if (meshIndex >= scene->mNumMeshes || sourceChannel->mNumKeys == 0) continue;
            const unsigned width = scene->mMeshes[meshIndex]->mNumAnimMeshes;
            if (width == 0) continue;
            Engine::Model::AnimationChannel channel;
            channel.nodeIndex = meshOwnerNode[meshIndex];
            channel.path = Engine::Model::AnimationChannel::Path::Weights;
            channel.valueWidth = width;
            channel.times.reserve(sourceChannel->mNumKeys);
            channel.values.assign(static_cast<size_t>(sourceChannel->mNumKeys) * width, 0.f);
            for (unsigned keyIndex = 0; keyIndex < sourceChannel->mNumKeys; ++keyIndex)
            {
                const aiMeshMorphKey& key = sourceChannel->mKeys[keyIndex];
                channel.times.push_back(static_cast<float>(key.mTime / ticksPerSecond));
                for (unsigned valueIndex = 0; valueIndex < key.mNumValuesAndWeights; ++valueIndex)
                    if (key.mValues[valueIndex] < width)
                        channel.values[static_cast<size_t>(keyIndex) * width +
                            morphIndexRemaps[meshIndex][key.mValues[valueIndex]]] =
                            static_cast<float>(key.mWeights[valueIndex]);
            }
            animation.channels.push_back(std::move(channel));
        }
        model.animations.push_back(std::move(animation));
    }

    // Animation-only FBX exports have no mesh bones for Assimp to report as a
    // skin. Keep their authored joint hierarchy as a pose-only rig so the
    // writer can produce a standalone clip and an editable source skeleton.
    if (model.primitives.empty() && model.skins.empty() &&
        !model.animations.empty())
    {
        std::vector<bool> animated(model.nodes.size(), false);
        std::vector<bool> ancestorOfAnimation(model.nodes.size(), false);
        for (const auto& animation : model.animations)
            for (const auto& channel : animation.channels)
                if (channel.nodeIndex < model.nodes.size())
                {
                    animated[channel.nodeIndex] = true;
                    for (int node = static_cast<int>(channel.nodeIndex);
                        node >= 0; node = model.nodes[static_cast<size_t>(node)].parent)
                        ancestorOfAnimation[static_cast<size_t>(node)] = true;
                }
        Engine::Model::ImportedSkin skin;
        skin.name = model.name + " Skeleton";
        for (unsigned index = 1; index < model.nodes.size(); ++index)
        {
            const auto& node = model.nodes[index];
            if (node.name.find("$AssimpFbx$") != std::string::npos)
                continue;
            bool descendantOfAnimation = false;
            for (int parent = static_cast<int>(index); parent > 0;
                parent = model.nodes[static_cast<size_t>(parent)].parent)
                if (animated[static_cast<size_t>(parent)])
                { descendantOfAnimation = true; break; }
            if (ancestorOfAnimation[index] || descendantOfAnimation)
                skin.jointNodes.push_back(index);
        }
        if (!skin.jointNodes.empty())
            model.skins.push_back(std::move(skin));
    }

    // Preserve authored mesh-node transforms. A scale of 100 can convert
    // meter vertices into the skeleton's centimeter space; its rotation and
    // translation also place each mesh in the shared bind pose. Bone offsets
    // near identity do not prove that this mesh transform is redundant.

    // Use the runtime's decomposed TRS rest transforms, including bones whose
    // original FBX inheritance cannot be represented exactly by runtime TRS.
    std::vector<glm::mat4> runtimeWorld(model.nodes.size(), glm::mat4(1.f));
    for (size_t index = 0; index < model.nodes.size(); ++index)
    {
        const auto& node = model.nodes[index];
        const glm::mat4 local = glm::translate(glm::mat4(1.f), node.translation) *
            glm::mat4_cast(node.rotation) * glm::scale(glm::mat4(1.f), node.scale);
        runtimeWorld[index] = node.parent < 0 ? local :
            runtimeWorld[static_cast<size_t>(node.parent)] * local;
    }
    // Meshes sharing joints belong to one armature. Store inverse binds in
    // model space, move the mesh-specific bind onto SkinnedMesh, and remap
    // vertex weights to a union palette. Independent armatures remain separate.
    std::vector<size_t> parents(model.skins.size());
    std::iota(parents.begin(), parents.end(), 0u);
    const auto rootOf = [&](size_t index)
    {
        while (parents[index] != index) index = parents[index];
        return index;
    };
    std::unordered_map<unsigned, size_t> ownerByJoint;
    for (size_t skin = 0; skin < model.skins.size(); ++skin)
        for (unsigned joint : model.skins[skin].jointNodes)
        {
            const auto [found, inserted] = ownerByJoint.emplace(joint, skin);
            if (!inserted) parents[rootOf(skin)] = rootOf(found->second);
        }
    std::vector<Engine::Model::ImportedSkin> armatures;
    std::unordered_map<size_t, size_t> armatureByRoot;
    std::vector<size_t> remap(model.skins.size());
    for (size_t skin = 0; skin < model.skins.size(); ++skin)
    {
        const auto [found, inserted] = armatureByRoot.emplace(rootOf(skin), armatures.size());
        if (inserted) armatures.push_back({ model.skins[skin].name });
        remap[skin] = found->second;
        auto& joints = armatures[found->second].jointNodes;
        joints.insert(joints.end(), model.skins[skin].jointNodes.begin(), model.skins[skin].jointNodes.end());
    }
    std::vector<std::unordered_map<unsigned, unsigned>> palettes(armatures.size());
    for (size_t rig = 0; rig < armatures.size(); ++rig)
    {
        auto& skin = armatures[rig];
        std::sort(skin.jointNodes.begin(), skin.jointNodes.end());
        skin.jointNodes.erase(std::unique(skin.jointNodes.begin(), skin.jointNodes.end()), skin.jointNodes.end());
        for (unsigned palette = 0; palette < skin.jointNodes.size(); ++palette)
        {
            const unsigned node = skin.jointNodes[palette];
            const float determinant = glm::determinant(runtimeWorld[node]);
            if (!std::isfinite(determinant) || std::abs(determinant) < 1e-8f)
            {
                error = "FBX joint has a non-invertible bind transform";
                return false;
            }
            palettes[rig].emplace(node, palette);
            skin.inverseBindMatrices.push_back(glm::inverse(runtimeWorld[node]));
        }
    }
    for (size_t node = 0; node < model.nodes.size(); ++node)
        for (unsigned index : model.nodes[node].primitives)
        {
            auto& primitive = model.primitives[index];
            if (primitive.skinIndex < 0) continue;
            const size_t sourceSkin = static_cast<size_t>(primitive.skinIndex);
            const size_t rig = remap[sourceSkin];
            for (auto& vertex : primitive.vertices)
                for (int slot = 0; slot < 8; ++slot)
                {
                    float& joint = slot < 4 ? vertex.joints0[slot] : vertex.joints1[slot - 4];
                    const float weight = slot < 4 ? vertex.weights0[slot] : vertex.weights1[slot - 4];
                    joint = weight > 0.f ? static_cast<float>(palettes[rig].at(
                        model.skins[sourceSkin].jointNodes.at(static_cast<size_t>(joint)))) : 0.f;
                }
            primitive.skinIndex = static_cast<int>(rig);
            primitive.bindMeshToModel = runtimeWorld[node];
        }
    model.skins = std::move(armatures);
    return true;
}

bool FbxModelDecoder::Decode(const std::string& sourcePath, Engine::Model::ImportedModel& model,
    std::string& error)
{
    if (!DecodeFile(sourcePath, model, error)) return false;
    // With the rig that moves them (ControlRigImport), loose bones are where they belong.
    if (!ControlRigImport::Beside(sourcePath)) Engine::Model::DeformBones::Connect(model);
    return true;
}
}
