#pragma once

#include "Core/Model/Animation/AnimationClip.h"
#include "Core/Model/Animation/HumanoidRig.h"
#include <glm/glm.hpp>
#include <optional>
#include <string>
#include <vector>

namespace Engine::Components { class Model; }
namespace Engine::Model
{
// Standalone skeletal animation. Channels retain target paths so a compatible
// rig can resolve them independently of the model's original node indices.
struct AnimationClipAsset
{
    struct BaseNode
    {
        std::string path;
        std::string parent;
        glm::vec3 position{};
        glm::vec3 rotation{};
        glm::vec3 scale{ 1.f };
    };
    AnimationClip clip;
    std::vector<BaseNode> baseSkeleton;
    // Original imported local transforms, including FBX helper nodes.
    // baseSkeleton is the first animated pose for editing and preview.
    std::vector<BaseNode> bindSkeleton;
    HumanoidRig::Mapping humanoid;
    std::string previewPrefab;
    size_t previewRig = 0;

    static std::optional<AnimationClipAsset> Load(const std::string& path);
    static std::vector<BaseNode> CaptureBaseSkeleton(
        const Engine::Components::Model& model);
    // The same nodes where the mesh was bound to them, whatever pose the model is in. What no
    // skeleton of the model binds keeps its place below its parent.
    static std::vector<BaseNode> CaptureBindSkeleton(
        const Engine::Components::Model& model);
    bool Save(const std::string& path) const;
};
}
