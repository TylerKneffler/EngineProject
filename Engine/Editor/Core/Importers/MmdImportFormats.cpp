// MMD import formats: PMX models, VMD motion and its retargeting onto
// character prefabs.
#include "Editor/Core/Importers/MmdImportFormats.h"
#include "Editor/Core/Importers/AnimationKeySettings.h"
#include "Editor/Core/Importers/ImportExtensions.h"
#include "Editor/Core/Importers/MmdDanceAssetBinder.h"
#include "Editor/Core/Importers/PmxModelImporter.h"
#include "Editor/Core/Importers/VmdSceneImporter.h"
#include <imgui.h>
#include <cmath>
#include <string>

namespace Engine::Editor
{
namespace
{
using Settings = Engine::Model::AssetImportSettings;

void DrawPmxSettings(Settings& settings)
{
    ImGui::Separator();
    ImGui::TextUnformatted("PMX parameters");
    float scale = PmxModelImporter::UnitScale(settings);
    if (ImGui::InputFloat("Meters per PMX unit", &scale, 0.01f, 0.1f, "%.6g"))
        settings[PmxModelImporter::UnitScaleKey] = static_cast<double>(scale);
    ImGui::TextWrapped("PMX does not specify a physical unit. This scales the generated prefab root; the source geometry and skeleton retain their original coordinates.");

    auto checkbox = [&](const char* label, const char* key)
    {
        bool value = PmxModelImporter::Flag(settings, key);
        if (ImGui::Checkbox(label, &value)) settings[key] = value;
        return value;
    };
    checkbox("Morphs", PmxModelImporter::MorphsKey);
    ImGui::TextDisabled("Vertex/UV targets and bone/material controls.");
    checkbox("Append and IK constraints", PmxModelImporter::RigConstraintsKey);
    checkbox("Follow-bone colliders", PmxModelImporter::FollowBoneCollidersKey);
    const bool dynamicPhysics = checkbox("Dynamic rigid bodies (experimental)",
        PmxModelImporter::DynamicPhysicsKey);
    ImGui::TextDisabled("Dynamic bodies and supported PMX joints drive bones.");
    if (dynamicPhysics)
    {
        int quality = PmxModelImporter::Choice(settings, PmxModelImporter::PhysicsQualityKey);
        const char* qualities[] = { "High - full PMX physics",
            "Medium - spring hair and ears", "Low - spring secondary bones" };
        if (ImGui::Combo("Physics quality", &quality, qualities, 3))
            settings[PmxModelImporter::PhysicsQualityKey] = static_cast<double>(quality);
        ImGui::TextWrapped("With colliders enabled, High keeps all PMX bodies and joints for export. Medium replaces hair and ear dynamics with springs. Low replaces eligible secondary dynamics with springs. Springs follow animation but do not collide.");
    }
    int colliderMode = PmxModelImporter::Choice(settings, PmxModelImporter::ColliderModeKey);
    const char* colliderModes[] = { "Hull", "Primitive", "None" };
    if (ImGui::Combo("PMX colliders", &colliderMode, colliderModes, 3))
    {
        settings[PmxModelImporter::ColliderModeKey] = static_cast<double>(colliderMode);
        settings[PmxModelImporter::WeightFittedCollidersKey] = colliderMode == 0;
    }
    ImGui::TextWrapped(colliderMode == 0
        ? "Fit convex hulls to weighted mesh vertices. Bodies without enough vertices use their PMX primitive."
        : colliderMode == 1
        ? "Use the PMX sphere, box, or capsule shapes."
        : "Import no PMX collision bodies, regardless of physics quality. Animated secondary bones use springs when dynamic physics is enabled; they will not collide.");
}

bool ParsePmxArgument(const std::wstring& argument, Settings& settings)
{
    const auto physics = [&](int quality)
    {
        settings[PmxModelImporter::DynamicPhysicsKey] = true;
        settings[PmxModelImporter::PhysicsQualityKey] = static_cast<double>(quality);
        return true;
    };
    const auto colliders = [&](int mode)
    {
        settings[PmxModelImporter::WeightFittedCollidersKey] = mode == 0;
        settings[PmxModelImporter::ColliderModeKey] = static_cast<double>(mode);
        return true;
    };
    if (argument == L"--pmx-dynamic-physics" || argument == L"--pmx-physics-high") return physics(0);
    if (argument == L"--pmx-physics-medium") return physics(1);
    if (argument == L"--pmx-physics-low") return physics(2);
    if (argument == L"--pmx-weight-fitted-colliders" || argument == L"--pmx-collider-hull") return colliders(0);
    if (argument == L"--pmx-collider-primitive") return colliders(1);
    if (argument == L"--pmx-collider-none") return colliders(2);
    return false;
}
}

void RegisterMmdImportFormats()
{
    ImportFormat pmx;
    pmx.extension = ".pmx";
    pmx.description = "PMX model";
    pmx.options = "--pmx-physics-high|medium|low, --pmx-collider-hull|primitive|none";
    pmx.inspectorNote = "PMX import supports geometry, base materials, BDEF/SDEF/QDEF skinning, morphs, append/IK and fixed-axis controls, external-parent bindings, follow-bone colliders, and optional dynamic bodies. See imported prefab warnings for remaining MMD features.";
    pmx.import = [](const ImportRequest& request)
    { return PmxModelImporter::Import(request.sourcePath, request.assetsDirectory, request.settings); };
    pmx.defaultSettings = [] { return PmxModelImporter::DefaultSettings(); };
    pmx.drawSettings = DrawPmxSettings;
    pmx.validateSettings = [](const Settings& settings) -> std::string
    {
        const float scale = PmxModelImporter::UnitScale(settings);
        return std::isfinite(scale) && scale > 0.f && scale <= 1000.f ? std::string{}
            : std::string("PMX unit scale must be greater than zero and at most 1000.");
    };
    pmx.parseArgument = ParsePmxArgument;
    ImportExtensions::RegisterFormat(std::move(pmx));

    ImportFormat vmd;
    vmd.extension = ".vmd";
    vmd.description = "VMD motion";
    vmd.model = false;
    vmd.motion = true;
    vmd.import = [](const ImportRequest& request)
    { return VmdSceneImporter::Import(request.sourcePath, request.assetsDirectory, request.asPrefab); };
    vmd.options = AnimationKeySettings::OptionsHelp();
    vmd.defaultSettings = [] { return AnimationKeySettings::Defaults(); };
    vmd.drawSettings = AnimationKeySettings::Draw;
    vmd.validateSettings = [](const Settings& settings) { return AnimationKeySettings::Problem(AnimationKeySettings::Read(settings)); };
    vmd.parseArgument = AnimationKeySettings::ParseArgument;
    vmd.bindToPrefab = [](const MotionBindRequest& request, std::string& message)
    {
        return MmdDanceAssetBinder::BindFromPrefab(request.prefabPath, request.motionPath, message, request.sourcePack,
            AnimationKeySettings::Read(request.settings));
    };
    ImportExtensions::RegisterFormat(std::move(vmd));

    MotionRetargeter retargeter;
    retargeter.name = "MMD";
    retargeter.buildForPrefab = [](const std::string& prefabPath, const std::string& motionPath,
        Engine::Model::AnimationPackAsset& pack, std::string& error, bool& handled, const Settings& settings)
    {
        handled = MmdDanceAssetBinder::HandlesMotion(prefabPath, motionPath);
        return handled && MmdDanceAssetBinder::BuildForPrefab(prefabPath, motionPath, pack, error,
            AnimationKeySettings::Read(settings));
    };
    retargeter.rebindClip = MmdDanceAssetBinder::RebindClipForPrefab;
    ImportExtensions::RegisterRetargeter(std::move(retargeter));
}
}
