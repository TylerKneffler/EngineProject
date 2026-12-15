#pragma once

#include "Core/Model/AssetData.h"
#include "Core/Model/ImportedModel.h"
#include "Editor/Core/Importers/PmxModelDecoder.h"
#include <string>

namespace Engine::Editor
{
// PMX model import: decode, apply the physics quality, write the prefab and
// record the import report in the asset record. Options come from the import
// dialog's settings (AssetImportSettings, keys below).
class PmxModelImporter
{
public:
    static constexpr const char* UnitScaleKey = "pmxUnitScaleToMeters";
    static constexpr const char* MorphsKey = "pmxImportMorphs";
    static constexpr const char* RigConstraintsKey = "pmxImportRigConstraints";
    static constexpr const char* FollowBoneCollidersKey = "pmxImportFollowBoneColliders";
    static constexpr const char* DynamicPhysicsKey = "pmxImportDynamicPhysics";
    static constexpr const char* WeightFittedCollidersKey = "pmxWeightFittedColliders";
    // 0 High, 1 Medium, 2 Low
    static constexpr const char* PhysicsQualityKey = "pmxPhysicsQualityIndex";
    // 0 Hull, 1 Primitive, 2 None
    static constexpr const char* ColliderModeKey = "pmxColliderModeIndex";

    static Engine::Model::AssetImportSettings DefaultSettings();
    static float UnitScale(const Engine::Model::AssetImportSettings& settings);
    static bool Flag(const Engine::Model::AssetImportSettings& settings, const char* key);
    static int Choice(const Engine::Model::AssetImportSettings& settings, const char* key);
    static PmxImportOptions Options(const Engine::Model::AssetImportSettings& settings);

    static Engine::Model::ModelImportResult Import(const std::string& sourcePath,
        const std::string& assetsDirectory, const Engine::Model::AssetImportSettings& settings);
};
}
