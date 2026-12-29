#include "Editor/State/EditorViewState.h"
#include "Editor/Core/View/EditorViewportSettings.h"
#include "Core/Rendering/Lod/ScreenCoverage.h"
#include "Core/Scene/Scene.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace Engine::Editor
{
namespace
{
struct Preferences
{
    bool bones = true;
    bool colliders = false;
    bool meshNormals = false;
    bool bounds = false;
    bool lightVolumes = false;
    bool cameraFrustums = false;
    bool controlRigs = true;
    bool gamePerformance = true;
    EditorViewportSettings::Snap snap;
    float flyStep = 2.f;
};
Preferences preferences;

void SetPreference(bool& preference, bool visible)
{
    if (preference == visible) return;
    preference = visible;
    if (ImGui::GetCurrentContext()) ImGui::MarkIniSettingsDirty();
}

float InSteps(float value, float step)
{
    return preferences.snap.enabled && step > 0.f ? std::round(value / step) * step : value;
}
}

void EditorViewportSettings::RegisterSettingsHandler()
{
    if (ImGui::FindSettingsHandler("SceneView")) return;
    preferences = {};
    ImGuiSettingsHandler handler;
    handler.TypeName = "SceneView";
    handler.TypeHash = ImHashStr(handler.TypeName);
    handler.UserData = &preferences;
    handler.ClearAllFn = handler.ReadInitFn = [](ImGuiContext*, ImGuiSettingsHandler* settings)
    { *static_cast<Preferences*>(settings->UserData) = {}; };
    handler.ReadOpenFn = [](ImGuiContext*, ImGuiSettingsHandler* settings, const char* name) -> void*
    { return std::strcmp(name, "Preferences") == 0 ? settings->UserData : nullptr; };
    handler.ReadLineFn = [](ImGuiContext*, ImGuiSettingsHandler*, void* entry, const char* line)
    {
        int value = -1;
        float step = 0.f;
        auto& prefs = *static_cast<Preferences*>(entry);
        if (sscanf_s(line, "SnapMove=%f", &step) == 1 && step > 0.f) prefs.snap.move = step;
        else if (sscanf_s(line, "SnapRotate=%f", &step) == 1 && step > 0.f) prefs.snap.rotate = step;
        else if (sscanf_s(line, "SnapScale=%f", &step) == 1 && step > 0.f) prefs.snap.scale = step;
        else if (sscanf_s(line, "FlyStep=%f", &step) == 1 && step > 0.f) prefs.flyStep = step;
        bool* target = nullptr;
        if (sscanf_s(line, "ShowBones=%d", &value) == 1) target = &prefs.bones;
        else if (sscanf_s(line, "ShowControlRigs=%d", &value) == 1) target = &prefs.controlRigs;
        else if (sscanf_s(line, "ShowColliders=%d", &value) == 1) target = &prefs.colliders;
        else if (sscanf_s(line, "ShowMeshNormals=%d", &value) == 1) target = &prefs.meshNormals;
        else if (sscanf_s(line, "ShowBounds=%d", &value) == 1) target = &prefs.bounds;
        else if (sscanf_s(line, "ShowLightVolumes=%d", &value) == 1) target = &prefs.lightVolumes;
        else if (sscanf_s(line, "ShowCameraFrustums=%d", &value) == 1) target = &prefs.cameraFrustums;
        else if (sscanf_s(line, "ShowImpostorBorders=%d", &value) == 1 && (value == 0 || value == 1))
            Engine::Rendering::ImpostorBorders() = value != 0;
        else if (sscanf_s(line, "GamePerformance=%d", &value) == 1) target = &prefs.gamePerformance;
        else if (sscanf_s(line, "Snap=%d", &value) == 1) target = &prefs.snap.enabled;
        if (target && (value == 0 || value == 1)) *target = value != 0;
    };
    handler.WriteAllFn = [](ImGuiContext*, ImGuiSettingsHandler* settings, ImGuiTextBuffer* output)
    {
        const auto& prefs = *static_cast<Preferences*>(settings->UserData);
        output->appendf("[SceneView][Preferences]\nShowBones=%d\nShowControlRigs=%d\nShowColliders=%d\n"
            "ShowMeshNormals=%d\nShowBounds=%d\nShowLightVolumes=%d\n"
            "ShowCameraFrustums=%d\nShowImpostorBorders=%d\nGamePerformance=%d\nSnap=%d\nSnapMove=%g\nSnapRotate=%g\nSnapScale=%g\nFlyStep=%g\n\n",
            prefs.bones, prefs.controlRigs, prefs.colliders,
            prefs.meshNormals, prefs.bounds, prefs.lightVolumes, prefs.cameraFrustums,
            EditorViewportSettings::AreImpostorBordersVisible(), prefs.gamePerformance,
            prefs.snap.enabled, prefs.snap.move, prefs.snap.rotate, prefs.snap.scale, prefs.flyStep);
    };
    ImGui::AddSettingsHandler(&handler);
}

bool EditorViewportSettings::AreBonesVisible() { return preferences.bones; }

void EditorViewportSettings::SetBonesVisible(bool visible)
{
    SetPreference(preferences.bones, visible);
}

bool EditorViewportSettings::AreControlRigsVisible() { return preferences.controlRigs; }
void EditorViewportSettings::SetControlRigsVisible(bool value) { SetPreference(preferences.controlRigs, value); }
bool EditorViewportSettings::AreCollidersVisible() { return preferences.colliders; }
void EditorViewportSettings::SetCollidersVisible(bool value) { SetPreference(preferences.colliders, value); }
bool EditorViewportSettings::AreMeshNormalsVisible() { return preferences.meshNormals; }
void EditorViewportSettings::SetMeshNormalsVisible(bool value) { SetPreference(preferences.meshNormals, value); }
bool EditorViewportSettings::AreBoundsVisible() { return preferences.bounds; }
void EditorViewportSettings::SetBoundsVisible(bool value) { SetPreference(preferences.bounds, value); }
bool EditorViewportSettings::AreLightVolumesVisible() { return preferences.lightVolumes; }
void EditorViewportSettings::SetLightVolumesVisible(bool value) { SetPreference(preferences.lightVolumes, value); }
bool EditorViewportSettings::AreCameraFrustumsVisible() { return preferences.cameraFrustums; }
void EditorViewportSettings::SetCameraFrustumsVisible(bool value) { SetPreference(preferences.cameraFrustums, value); }
bool EditorViewportSettings::IsGamePerformanceOn() { return preferences.gamePerformance; }
void EditorViewportSettings::SetGamePerformance(bool on) { SetPreference(preferences.gamePerformance, on); }
// Kept in the renderer, which reads it from its own threads.
bool EditorViewportSettings::AreImpostorBordersVisible() { return Engine::Rendering::ImpostorBorders(); }
void EditorViewportSettings::SetImpostorBordersVisible(bool value)
{
    if (Engine::Rendering::ImpostorBorders().exchange(value) != value && ImGui::GetCurrentContext())
        ImGui::MarkIniSettingsDirty();
}

const EditorViewportSettings::Snap& EditorViewportSettings::GetSnap() { return preferences.snap; }
void EditorViewportSettings::SetSnap(const Snap& snap)
{
    Snap valid = snap;
    valid.move = std::max(valid.move, .0001f);
    valid.rotate = std::clamp(valid.rotate, .01f, 180.f);
    valid.scale = std::max(valid.scale, .0001f);
    if (valid == preferences.snap) return;
    preferences.snap = valid;
    if (ImGui::GetCurrentContext()) ImGui::MarkIniSettingsDirty();
}
float EditorViewportSettings::SnapMove(float distance) { return InSteps(distance, preferences.snap.move); }
float EditorViewportSettings::SnapAngle(float radians)
{ return InSteps(radians, preferences.snap.rotate * 3.14159265f / 180.f); }
float EditorViewportSettings::SnapScale(float change) { return InSteps(change, preferences.snap.scale); }

float EditorViewportSettings::GetFlyStep() { return preferences.flyStep; }
void EditorViewportSettings::SetFlyStep(float metres)
{
    const float valid = std::clamp(metres, .001f, 1000.f);
    if (valid == preferences.flyStep) return;
    preferences.flyStep = valid;
    if (ImGui::GetCurrentContext()) ImGui::MarkIniSettingsDirty();
}

void EditorViewportSettings::Apply(Engine::Scene::Scene& scene)
{
    Engine::Editor::EditorViewState::For(scene).bonesVisible = preferences.bones;
}
}
