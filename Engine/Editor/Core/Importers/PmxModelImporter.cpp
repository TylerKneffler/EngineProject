#include "Editor/Core/Importers/PmxModelImporter.h"
#include "Editor/Core/Importers/AssetJobControl.h"
#include "Editor/Core/Importers/ModelAssetWriter.h"
#include "Core/AssetRecord.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <variant>
#include <vector>

namespace Engine::Editor
{
namespace
{
bool IsHairOrEar(const std::string& name)
{
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    for (const char* word : { "hair", "bang", "fringe", "ahoge", "ear",
        "pony", "髪", "耳", "毛" })
        if (lower.find(word) != std::string::npos) return true;
    return false;
}

void ApplyPmxPhysicsQuality(Engine::Model::ImportedModel& model,
    PmxImportOptions options, PmxImportReport& report)
{
    if (options.colliderMode == PmxColliderMode::None)
    {
        if (options.dynamicPhysics)
        {
            std::vector<bool> skinned(model.nodes.size(), false);
            for (const auto& skin : model.skins)
                for (unsigned node : skin.jointNodes)
                    if (node < skinned.size()) skinned[node] = true;
            for (const auto& body : model.rigidBodies)
                if (body.mode != Engine::Model::RigidBodyMotion::FollowTransform &&
                    body.relatedBoneNode >= 0 &&
                    static_cast<size_t>(body.relatedBoneNode) < skinned.size() &&
                    skinned[body.relatedBoneNode])
                    model.secondaryMotionNodes.push_back(
                        static_cast<unsigned>(body.relatedBoneNode));
            std::sort(model.secondaryMotionNodes.begin(), model.secondaryMotionNodes.end());
            model.secondaryMotionNodes.erase(std::unique(
                model.secondaryMotionNodes.begin(), model.secondaryMotionNodes.end()),
                model.secondaryMotionNodes.end());
        }
        model.rigidBodies.clear();
        model.physicsJoints.clear();
        model.impulseMorphs.clear();
        model.softBodies.clear();
        report.importedKinematicRigidBodies = 0;
        report.importedDynamicRigidBodies = 0;
        report.importedPhysicsJoints = 0;
        report.importedSoftBodies = 0;
        report.springMotionBones = static_cast<int>(model.secondaryMotionNodes.size());
        report.warnings.push_back("No PMX colliders or Bullet bodies imported; " +
            std::to_string(report.springMotionBones) +
            " bones use pose-following springs without contacts");
        return;
    }
    if (!options.dynamicPhysics ||
        options.physicsQuality == PmxPhysicsQuality::High) return;

    const size_t count = model.rigidBodies.size();
    std::vector<bool> protectedBody(count, false);
    for (const auto& morph : model.impulseMorphs)
        for (const auto& offset : morph.offsets)
            if (offset.bodyIndex >= 0 && static_cast<size_t>(offset.bodyIndex) < count)
                protectedBody[offset.bodyIndex] = true;
    for (const auto& soft : model.softBodies)
        for (const auto& anchor : soft.anchors)
            if (anchor.bodyIndex >= 0 && static_cast<size_t>(anchor.bodyIndex) < count)
                protectedBody[anchor.bodyIndex] = true;

    std::vector<bool> skinnedNode(model.nodes.size(), false);
    for (const auto& skin : model.skins)
        for (unsigned node : skin.jointNodes)
            if (node < skinnedNode.size()) skinnedNode[node] = true;
    // A surviving Bullet body and a spring must never drive the same bone.
    std::vector<bool> protectedNode(model.nodes.size(), false);
    for (size_t index = 0; index < count; ++index)
    {
        const auto& body = model.rigidBodies[index];
        if (protectedBody[index] && body.relatedBoneNode >= 0 &&
            static_cast<size_t>(body.relatedBoneNode) < protectedNode.size())
            protectedNode[body.relatedBoneNode] = true;
    }

    std::vector<bool> replaceBody(count, false);
    for (size_t index = 0; index < count; ++index)
    {
        const auto& body = model.rigidBodies[index];
        bool replace = body.mode != Engine::Model::RigidBodyMotion::FollowTransform &&
            body.relatedBoneNode >= 0 &&
            static_cast<size_t>(body.relatedBoneNode) < model.nodes.size() &&
            skinnedNode[body.relatedBoneNode] &&
            !protectedBody[index] && !protectedNode[body.relatedBoneNode];
        if (replace && options.physicsQuality == PmxPhysicsQuality::Medium)
            replace = IsHairOrEar(body.name) ||
                IsHairOrEar(model.nodes[body.relatedBoneNode].name);
        replaceBody[index] = replace;
        if (!replace && body.mode != Engine::Model::RigidBodyMotion::FollowTransform &&
            body.relatedBoneNode >= 0 &&
            static_cast<size_t>(body.relatedBoneNode) < protectedNode.size())
            protectedNode[body.relatedBoneNode] = true;
    }

    std::vector<int> remap(count, -1);
    std::vector<Engine::Model::ImportedRigidBody> retained;
    retained.reserve(count);
    for (size_t index = 0; index < count; ++index)
    {
        const auto& body = model.rigidBodies[index];
        if (replaceBody[index] && !protectedNode[body.relatedBoneNode])
        {
            model.secondaryMotionNodes.push_back(
                static_cast<unsigned>(body.relatedBoneNode));
            continue;
        }
        remap[index] = static_cast<int>(retained.size());
        retained.push_back(body);
    }
    if (model.secondaryMotionNodes.empty()) return;
    std::sort(model.secondaryMotionNodes.begin(), model.secondaryMotionNodes.end());
    model.secondaryMotionNodes.erase(std::unique(model.secondaryMotionNodes.begin(),
        model.secondaryMotionNodes.end()), model.secondaryMotionNodes.end());
    model.rigidBodies = std::move(retained);

    std::vector<Engine::Model::ImportedPhysicsJoint> joints;
    joints.reserve(model.physicsJoints.size());
    for (auto joint : model.physicsJoints)
    {
        if ((joint.bodyA >= 0 && remap[joint.bodyA] < 0) ||
            (joint.bodyB >= 0 && remap[joint.bodyB] < 0)) continue;
        if (joint.bodyA >= 0) joint.bodyA = remap[joint.bodyA];
        if (joint.bodyB >= 0) joint.bodyB = remap[joint.bodyB];
        joints.push_back(std::move(joint));
    }
    model.physicsJoints = std::move(joints);
    for (auto& morph : model.impulseMorphs)
        for (auto& offset : morph.offsets)
            if (offset.bodyIndex >= 0) offset.bodyIndex = remap[offset.bodyIndex];
    for (auto& soft : model.softBodies)
        for (auto& anchor : soft.anchors)
            if (anchor.bodyIndex >= 0) anchor.bodyIndex = remap[anchor.bodyIndex];

    report.importedDynamicRigidBodies = static_cast<int>(std::count_if(
        model.rigidBodies.begin(), model.rigidBodies.end(), [](const auto& body)
        { return body.mode != Engine::Model::RigidBodyMotion::FollowTransform; }));
    report.importedPhysicsJoints = static_cast<int>(model.physicsJoints.size());
    report.springMotionBones = static_cast<int>(model.secondaryMotionNodes.size());
    report.warnings.push_back(std::to_string(report.springMotionBones) +
        " bones use pose-following spring motion without Bullet contacts");
}
}

Engine::Model::AssetImportSettings PmxModelImporter::DefaultSettings()
{
    return {
        { UnitScaleKey, 1.0 }, { MorphsKey, true }, { RigConstraintsKey, true },
        { FollowBoneCollidersKey, true }, { DynamicPhysicsKey, false },
        { WeightFittedCollidersKey, false }, { PhysicsQualityKey, 1.0 }, { ColliderModeKey, 1.0 } };
}

float PmxModelImporter::UnitScale(const Engine::Model::AssetImportSettings& settings)
{
    const auto found = settings.find(UnitScaleKey);
    const auto* value = found != settings.end() ? std::get_if<double>(&found->second) : nullptr;
    return value ? static_cast<float>(*value) : 1.f;
}

bool PmxModelImporter::Flag(const Engine::Model::AssetImportSettings& settings, const char* key)
{
    const auto found = settings.find(key);
    if (found != settings.end())
        if (const auto* value = std::get_if<bool>(&found->second)) return *value;
    const auto defaults = DefaultSettings();
    const auto fallback = defaults.find(key);
    return fallback != defaults.end() && std::get<bool>(fallback->second);
}

int PmxModelImporter::Choice(const Engine::Model::AssetImportSettings& settings, const char* key)
{
    const auto found = settings.find(key);
    if (found != settings.end())
        if (const auto* value = std::get_if<double>(&found->second))
            return std::clamp(static_cast<int>(*value), 0, 2);
    return 1;
}

PmxImportOptions PmxModelImporter::Options(const Engine::Model::AssetImportSettings& settings)
{
    PmxImportOptions options;
    options.morphs = Flag(settings, MorphsKey);
    options.rigConstraints = Flag(settings, RigConstraintsKey);
    options.followBoneColliders = Flag(settings, FollowBoneCollidersKey);
    options.dynamicPhysics = Flag(settings, DynamicPhysicsKey);
    options.weightFittedColliders = Flag(settings, WeightFittedCollidersKey);
    const int quality = Choice(settings, PhysicsQualityKey);
    options.physicsQuality = quality == 0 ? PmxPhysicsQuality::High :
        quality == 1 ? PmxPhysicsQuality::Medium : PmxPhysicsQuality::Low;
    const int colliders = Choice(settings, ColliderModeKey);
    options.colliderMode = colliders == 0 ? PmxColliderMode::Hull :
        colliders == 1 ? PmxColliderMode::Primitive : PmxColliderMode::None;
    return options;
}

Engine::Model::ModelImportResult PmxModelImporter::Import(const std::string& sourcePath,
    const std::string& assetsDirectory, const Engine::Model::AssetImportSettings& settings)
{
    AssetJobCheckpoint(0.02f);
    PmxImportOptions pmxOptions = Options(settings);
    const float pmxUnitScaleToMeters = UnitScale(settings);
    if (pmxOptions.weightFittedColliders &&
        pmxOptions.colliderMode == PmxColliderMode::Primitive)
        pmxOptions.colliderMode = PmxColliderMode::Hull;
    pmxOptions.weightFittedColliders =
        pmxOptions.colliderMode == PmxColliderMode::Hull;
    if (!std::isfinite(pmxUnitScaleToMeters) ||
        pmxUnitScaleToMeters <= 0.f || pmxUnitScaleToMeters > 1000.f)
        return { false, {}, {}, {}, "PMX unit scale must be greater than zero and at most 1000" };
    Engine::Model::ImportedModel model;
    std::string error;
    PmxImportReport report;
    if (!PmxModelDecoder::Decode(sourcePath, model, error, &report, pmxOptions))
        return { false, {}, {}, {}, error.empty() ? "Could not decode PMX" : error };
    AssetJobCheckpoint(0.5f);
    ApplyPmxPhysicsQuality(model, pmxOptions, report);
    model.unitScaleToMeters = pmxUnitScaleToMeters;
    auto result = ModelAssetWriter::Write(model, sourcePath, assetsDirectory,
        pmxOptions.weightFittedColliders);
    if (result.success)
    {
        result.message.clear();
        for (const auto& warning : report.warnings)
        {
            if (!result.message.empty()) result.message += "; ";
            result.message += warning;
        }
        if (auto record = Engine::Core::AssetRecord::Load(result.prefabPath))
        {
            record->importSettings["pmxImportedGroups"] =
                static_cast<double>(report.importedSupportedGroupMorphs);
            record->importSettings["pmxKinematicRigidBodies"] =
                static_cast<double>(report.importedKinematicRigidBodies);
            record->importSettings["pmxDynamicRigidBodies"] =
                static_cast<double>(report.importedDynamicRigidBodies);
            record->importSettings["pmxPhysicsJoints"] =
                static_cast<double>(report.importedPhysicsJoints);
            record->importSettings["pmxSpringMotionBones"] =
                static_cast<double>(report.springMotionBones);
            record->importSettings["pmxPhysicsQuality"] =
                !pmxOptions.dynamicPhysics ? "Disabled" :
                pmxOptions.physicsQuality == PmxPhysicsQuality::High ? "High" :
                pmxOptions.physicsQuality == PmxPhysicsQuality::Medium ? "Medium" : "Low";
            record->importSettings["pmxSoftBodies"] =
                static_cast<double>(report.importedSoftBodies);
            record->importSettings["pmxAppendRules"] =
                static_cast<double>(report.importedAppendRules);
            record->importSettings["pmxIkChains"] =
                static_cast<double>(report.importedIkChains);
            record->importSettings["pmxBoneMorphs"] =
                static_cast<double>(report.importedBoneMorphs);
            record->importSettings["pmxMaterialMorphs"] =
                static_cast<double>(report.importedMaterialMorphs);
            record->importSettings["pmxUnitScaleToMeters"] =
                static_cast<double>(pmxUnitScaleToMeters);
            record->importSettings["pmxImportMorphs"] = pmxOptions.morphs;
            record->importSettings["pmxImportRigConstraints"] =
                pmxOptions.rigConstraints;
            record->importSettings["pmxImportFollowBoneColliders"] =
                pmxOptions.followBoneColliders;
            record->importSettings["pmxImportDynamicPhysics"] =
                pmxOptions.dynamicPhysics;
            record->importSettings["pmxWeightFittedColliders"] =
                pmxOptions.weightFittedColliders;
            record->importSettings["pmxColliderMode"] =
                pmxOptions.colliderMode == PmxColliderMode::Hull ? "Hull" :
                pmxOptions.colliderMode == PmxColliderMode::Primitive ?
                "Primitive" : "None";
            record->importSettings["pmxWarnings"] = result.message;
            if (!record->Save(result.prefabPath))
                result.message += "; could not save PMX import report";
        }
    }
    return result;
}
}
