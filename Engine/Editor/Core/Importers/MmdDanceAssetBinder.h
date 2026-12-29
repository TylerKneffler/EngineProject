#pragma once

#include "Core/Model/Animation/AnimationKeyReduction.h"
#include "Core/Model/ImportedModel.h"
#include "Editor/Core/Importers/MmdPoseRetargeter.h"
#include "Core/Model/Animation/AnimationClipAsset.h"
#include "Core/Model/Animation/AnimationPackAsset.h"
#include <string>
#include <vector>

namespace Engine::Editor
{
// MMD motion retargeting (MotionRetargeter, registered by ProjectEditorExtensions.cpp):
// binds one VMD dance to an existing imported character prefab. The two
// animation assets use stable paths so rebinding updates them in place.
class MmdDanceAssetBinder
{
public:
    // MMD motion (.vmd, .vmdtrack, VMD-sourced packs) or a PMX character prefab.
    static bool HandlesMotion(const std::string& prefabPath, const std::string& motionPath);
    // MotionRetargeter::rebindClip: .anim files whose tracks stayed in the VMD pack.
    static bool RebindClipForPrefab(const std::string& prefabPath,
        const std::string& animationPath, Engine::Model::AnimationClipAsset& asset,
        bool& rebound, std::string& error);
    static bool RebindLegacyClipForPrefab(const std::string& prefabPath,
        const std::string& animationPath, Engine::Model::AnimationClipAsset& asset,
        bool& rebound, std::string& error);
    // Bake onto the prefab's neutral skeleton without changing the prefab or
    // source assets. Used when dropping motion onto a scene instance.
    static bool BuildForPrefab(const std::string& prefabPath,
        const std::string& motionPath, Engine::Model::AnimationPackAsset& pack,
        std::string& error, const Engine::Model::AnimationKeyReduction& reduction = {});
    // Resolve an imported FBX through its retarget map or bind a PMX directly.
    // The message is why it failed, or how many keys it kept.
    static bool BindFromPrefab(const std::string& prefabPath,
        const std::string& vmdPath, std::string& message,
        const std::string& sourcePackPath = {},
        const Engine::Model::AnimationKeyReduction& reduction = {});

    static bool Bind(const std::string& prefabPath,
        const std::string& fbxPath, const std::string& vmdPath,
        const std::string& profilePath, const std::string& mapPath,
        std::string& message, const std::string& sourcePackPath = {},
        const Engine::Model::AnimationKeyReduction& reduction = {});

    static bool BindBaked(const std::string& prefabPath,
        const std::string& vmdPath, const std::string& profilePath,
        const std::string& mapPath,
        const Engine::Model::AnimationClip& body,
        const MmdPoseRetargeter::FacialBake& facial,
        std::string& error, const std::string& sourcePackPath = {},
        const std::vector<std::string>& limitations = {});
};
}
