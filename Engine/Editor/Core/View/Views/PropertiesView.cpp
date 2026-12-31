#include "Core/EngineExtensions.h"
#include "Core/Inspection/ComponentInspector.h"
#include "Core/Rendering/RenderSystem.h"
#include "Core/Rendering/SceneRenderer.h"
#include "Core/Rendering/Lod/DetailBudget.h"
#include "Editor/Core/View/Views/PropertiesView.h"
#include "Core/UI/Gui/Gui.h"
#include "Editor/UI/IEditorUi.h"
#include "Core/Input/InputActions.h"
#include "Core/Components/Materials/Texture.h"
#include "Editor/UI/EditorComponentIcons.h"
#include "Editor/UI/EditorIcons.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Components/Animation/AnimationManager.h"
#include "Core/Component.h"
#include "Core/Graphics/IGraphicsTexture.h"
#include "Core/Scene/Scene.h"
#include "Core/Scene/StaticObjects.h"
#include "Core/Serialization/SceneSerializer.h"
#include "Editor/Core/View/Focus/WindowFocusHandler.h"
#include "Editor/Core/View/Templates/Properties/PropertiesViewTemplateHelpers.h"
#include "Core/Platform/WinApi.h"
#include <filesystem>
#include <algorithm>
#include <cstdio>
#include <shellapi.h>

namespace Engine::Editor
{
// ---------------------------------------------------------------------------
// Constructor
// ---------------------------------------------------------------------------
PropertiesView::PropertiesView()
{
    // Properties is an editor UI panel with normal cursor
    SetCursorBehaviorOnFocus(CursorBehaviorOnFocus::Visible);
}

namespace
{
const char* const StaticTooltip =
    "Nothing moves this object while the game runs.\n"
    "Static prefab instances made only of meshes, materials and fixed colliders are\n"
    "drawn as instanced batches during play (two or more of the same prefab),\n"
    "which removes their per-object cost. Lights, cameras, terrain and emitters can\n"
    "be static too; they stay scene objects. Problems are listed below and in the\n"
    "Console when play starts.";
// Project layer picker. Returns true and the new index when it changes.
bool DrawLayerCombo(Engine::Editor::IEditorUi& ui, int current, bool mixed,
    int& selected)
{
    const auto layers = Engine::Rendering::DetailBudget::Get().GetLayers();
    std::vector<std::string> names;
    for (size_t i = 0; i < layers.size(); ++i)
        names.push_back(std::to_string(i) + ": " + layers[i].name);
    // An index beyond the list (layer removed) stays visible until changed.
    if (current >= static_cast<int>(names.size()))
        for (int i = static_cast<int>(names.size()); i <= current; ++i)
            names.push_back(std::to_string(i) + ": (missing)");
    std::vector<const char*> items;
    for (const auto& name : names) items.push_back(name.c_str());
    selected = std::max(0, current);
    ui.SetNextItemMixedValue(mixed);
    return ui.Combo("Layer", &selected, items.data(), static_cast<int>(items.size())) &&
        selected != current;
}

bool IsObjectInScene(const Engine::Scene::Scene* scene,
    const Engine::Core::Object* object)
{
    if (!scene || !object) return false;
    const auto contains = [&object](const auto& self,
        const Engine::Core::Object* root) -> bool
    {
        if (root == object) return true;
        for (const Engine::Core::Object* child : root->Children)
            if (child && self(self, child)) return true;
        return false;
    };
    const auto& objects = scene->GetObjects();
    return std::any_of(objects.begin(), objects.end(),
        [&contains](const auto& candidate)
        { return candidate && contains(contains, candidate.get()); });
}

void RevealFileInExplorer(const std::string& path)
{
    if (path.empty())
        return;
    std::error_code error;
    const std::filesystem::path absolutePath =
        std::filesystem::absolute(path, error);
    const std::filesystem::path selectedPath = error
        ? std::filesystem::path(path) : absolutePath;
    const std::wstring parameters =
        L"/select,\"" + selectedPath.wstring() + L"\"";
    ShellExecuteW(nullptr, L"open", L"explorer.exe", parameters.c_str(),
        nullptr, SW_SHOWNORMAL);
}

// The scene's camera effects (SceneSettings::cameraEffects). Returns true
// when a value changed (already clamped).
bool DrawCameraEffectsSettings(Engine::Editor::IEditorUi& ui,
    Engine::Model::CameraEffectsSettings& effects)
{
    bool changed = ui.Checkbox("Physical Exposure", &effects.physicalExposure);
    ui.Tooltip("Aperture, shutter speed and ISO set the exposure like a real camera: each "
        "stop of difference from the Reference EV100 brightens or darkens the output "
        "exposure by one stop (with Auto Exposure, as compensation). Camera components "
        "can override every camera effect.");
    changed |= ui.DragFloat("Aperture (f-number)", &effects.aperture, 0.05f, 0.7f, 64.f);
    ui.Tooltip("f/1.4 lets in much light and blurs the background strongly; f/16 little "
        "light and keeps everything sharp. Used by Depth of Field even without Physical Exposure.");
    if (effects.physicalExposure)
    {
        changed |= ui.DragFloat("Shutter Speed (1/s)", &effects.shutterSpeed, 1.f, 1.f / 60.f, 32000.f);
        ui.Tooltip("Exposure time as 1/value seconds: 125 is 1/125 s, 0.5 is two seconds.");
        changed |= ui.DragFloat("ISO", &effects.iso, 10.f, 25.f, 409600.f);
        ui.Tooltip("Sensor sensitivity: doubling it brightens the image by one stop.");
        changed |= ui.DragFloat("Reference EV100", &effects.referenceEv100, 0.05f, -10.f, 24.f);
        ui.Tooltip("The camera exposure that leaves the scene as authored. 13 is f/8, "
            "1/125 s, ISO 100.");
        char summary[96];
        std::snprintf(summary, sizeof(summary), "Camera EV100 %.2f, exposure %+.2f EV",
            effects.Ev100(), effects.ExposureOffsetEv());
        ui.DisabledLabel(summary);
    }
    changed |= ui.Checkbox("Depth of Field", &effects.depthOfField);
    ui.Tooltip("Thin-lens blur of what is nearer or farther than the focus distance, sized "
        "by the aperture, the camera's field of view and the sensor size. Needs "
        "single-sample depth (not with MSAA). Lit views only.");
    if (effects.depthOfField)
    {
        changed |= ui.Checkbox("Auto Focus", &effects.autoFocus);
        ui.Tooltip("Focus on whatever is at the centre of the screen.");
        if (!effects.autoFocus)
        {
            changed |= ui.DragFloat("Focus Distance (m)", &effects.focusDistance, 0.05f, 0.05f, 100000.f);
            ui.Tooltip("Distance from the camera that is perfectly sharp.");
        }
        changed |= ui.DragFloat("Sensor Height (mm)", &effects.sensorHeight, 0.1f, 1.f, 100.f);
        ui.Tooltip("24 is full frame, 15.6 APS-C. With the field of view it sets the focal "
            "length: a larger sensor blurs more at the same framing.");
        changed |= ui.DragFloat("Max Blur (% height)", &effects.maxBlur, 0.01f, 0.f, 10.f);
        ui.Tooltip("Largest blur radius as a share of the image height; caps the cost and "
            "keeps extreme out-of-focus areas readable.");
        if (effects.autoFocus)
        {
            changed |= ui.DragFloat("Focus Speed (1/s)", &effects.focusSpeed, 0.05f, 0.f, 100.f);
            ui.Tooltip("How fast auto focus follows a new subject at the centre; 0 snaps "
                "every frame.");
        }
        changed |= ui.SliderInt("Aperture Blades", &effects.apertureBlades, 0, 16);
        ui.Tooltip("Shape of out-of-focus highlights: 0 round, 3..16 a polygon with that "
            "many blades.");
        if (effects.apertureBlades >= 3)
            changed |= ui.DragFloat("Blade Rotation (deg)", &effects.bladeRotation, 0.5f, -360.f, 360.f);
    }
    changed |= ui.Checkbox("Motion Blur", &effects.motionBlur);
    ui.Tooltip("Smears camera motion over the time the shutter is open (1/shutter speed "
        "seconds), after anti-aliasing and depth of field. Lit views only.");
    if (effects.motionBlur)
    {
        if (!effects.physicalExposure)
        {
            changed |= ui.DragFloat("Shutter Speed (1/s)", &effects.shutterSpeed, 1.f, 1.f / 60.f, 32000.f);
            ui.Tooltip("Exposure time as 1/value seconds; slower shutters blur more.");
        }
        changed |= ui.DragFloat("Motion Blur Strength", &effects.motionBlurStrength, 0.01f, 0.f, 4.f);
        ui.Tooltip("Scales the blur length; 1 is physical for the shutter speed.");
    }
    ui.Label("Lens");
    changed |= ui.DragFloat("Vignette Intensity", &effects.vignetteIntensity, 0.01f, 0.f, 1.f);
    ui.Tooltip("Darkens the image toward the corners. 0 off, 1 black corners.");
    changed |= ui.DragFloat("Vignette Falloff", &effects.vignetteFalloff, 0.05f, 0.5f, 8.f);
    ui.Tooltip("Higher keeps the darkening at the very edges; lower spreads it inward.");
    changed |= ui.DragFloat("Film Grain", &effects.grainIntensity, 0.01f, 0.f, 1.f);
    ui.Tooltip("Animated noise over the final image, strongest in the mid tones.");
    changed |= ui.DragFloat("Grain Size (px)", &effects.grainSize, 0.05f, 1.f, 8.f);
    changed |= ui.DragFloat("Chromatic Aberration", &effects.chromaticAberration, 0.01f, 0.f, 1.f);
    ui.Tooltip("Red and blue fringes that grow toward the image edges, as from a simple lens.");
    changed |= ui.DragFloat("Lens Flare", &effects.lensFlareIntensity, 0.005f, 0.f, 1.f);
    ui.Tooltip("Ghosts and a halo from bright lights on screen; fades out as a light leaves the "
        "screen. 0 off.");
    if (effects.lensFlareIntensity > 0.f)
    {
        changed |= ui.DragFloat("Flare Threshold", &effects.lensFlareThreshold, 0.02f, 0.f, 100.f);
        ui.Tooltip("Brightness on screen that starts to flare; 1 is white.");
        changed |= ui.SliderInt("Flare Ghosts", &effects.lensFlareGhosts, 0, 12);
        changed |= ui.DragFloat("Ghost Spacing", &effects.lensFlareGhostSpacing, 0.005f, 0.05f, 1.f);
        ui.Tooltip("Distance between ghosts as a share of the light's distance to the image centre.");
        changed |= ui.DragFloat("Flare Halo", &effects.lensFlareHalo, 0.005f, 0.f, 1.f);
        ui.Tooltip("Strength of the ring against the ghosts.");
        changed |= ui.DragFloat("Halo Radius", &effects.lensFlareHaloRadius, 0.005f, 0.1f, 1.f);
        ui.Tooltip("Share of the image height.");
        changed |= ui.DragFloat("Flare Color Spread", &effects.lensFlareColorSpread, 0.01f, 0.f, 1.f);
    }
    changed |= Engine::Core::Component::DrawAssetPathPicker(ui, &effects, "lensDirtTexture",
        "Lens Dirt Texture", "texture", effects.lensDirtTexture);
    if (!effects.lensDirtTexture.empty())
    {
        changed |= ui.DragFloat("Lens Dirt", &effects.lensDirtIntensity, 0.05f, 0.f, 20.f);
        ui.Tooltip("How strongly bloom and lens flare light up the dust and smudges in the "
            "texture. Shows only where there is bloom or flare.");
    }
    if (changed)
        effects.Clamp();
    return changed;
}

}

bool PropertiesView::HasLiveSelectedObject() const
{
    return IsObjectInScene(m_scene, m_selectedObject) &&
        std::all_of(m_selectedObjects.begin(), m_selectedObjects.end(),
            [this](const Engine::Core::Object* object)
            { return IsObjectInScene(m_scene, object); });
}

void PropertiesView::ApplySelectedObjects(
    const std::vector<Engine::Core::Object*>& objects)
{
    Engine::Core::Object* obj = objects.empty() ? nullptr : objects.back();
    if (obj != m_selectedObject)
    {
        Engine::Core::ComponentInspector::ClearReferenceSearches();
        if (m_deferredTransformPrefabRoot && HasLiveSelectedObject())
            m_deferredTransformPrefabRoot->PrefabOverrideCacheValid = false;
        m_deferredTransformPrefabRoot = nullptr;
        m_componentPickerOpen = false;
        m_componentSearch[0] = '\0';
        m_componentJumpTarget = nullptr;
        m_componentHeaderOverride = -1;
        m_editingSkyboxTexture = false;
    }
    m_selectedObjects = objects;
    m_selectedObject = obj;
    m_assetInspector.Clear();
}

void PropertiesView::SetSelectedObjects(
    const std::vector<Engine::Core::Object*>& objects)
{
    m_followingObjects = objects;
    m_followingAsset.clear();
    if (m_selectionLocked && (HasLiveSelectedObject() ||
        m_assetInspector.HasSelection()))
        return;
    m_selectionLocked = false;
    ApplySelectedObjects(objects);
}

void PropertiesView::ApplySelectedAsset(const std::string& path)
{
    m_selectedObject = nullptr;
    m_selectedObjects.clear();
    m_assetInspector.Select(path);
}

void PropertiesView::SetSelectedAsset(const std::string& path)
{
    m_followingObjects.clear();
    m_followingAsset = path;
    if (m_selectionLocked && (HasLiveSelectedObject() ||
        m_assetInspector.HasSelection()))
        return;
    m_selectionLocked = false;
    ApplySelectedAsset(path);
}

void PropertiesView::DrawMultiSelection(IEditorUi& ui)
{
    const std::string title = std::to_string(m_selectedObjects.size()) +
        " Objects (Multi-Selection)";
    ui.Label(title.c_str());

    bool sameName = true;
    bool sameEnabled = true;
    const std::string firstName = m_selectedObjects.front()->name;
    const bool firstEnabled = m_selectedObjects.front()->enabled;
    for (Engine::Core::Object* object : m_selectedObjects)
    {
        sameName &= object->name == firstName;
        sameEnabled &= object->enabled == firstEnabled;
    }

    char name[256];
    strncpy_s(name, sameName ? firstName.c_str() : "-", sizeof(name));
    ui.SetNextItemMixedValue(!sameName);
    if (ui.InputText("Name", name, sizeof(name)))
    {
        for (Engine::Core::Object* object : m_selectedObjects)
        {
            object->name = name;
            object->InvalidatePrefabOverrideCache();
        }
        if (OnComponentsChanged) OnComponentsChanged();
    }

    bool enabled = firstEnabled;
    ui.SetNextItemMixedValue(!sameEnabled);
    if (ui.Checkbox("Enabled", &enabled))
    {
        for (Engine::Core::Object* object : m_selectedObjects)
        {
            enabled ? object->Enabled() : object->Disabled();
            object->InvalidatePrefabOverrideCache();
        }
        if (OnComponentsChanged) OnComponentsChanged();
    }

    bool sameLayer = true;
    const int firstLayer = m_selectedObjects.front()->layer;
    for (Engine::Core::Object* object : m_selectedObjects)
        sameLayer &= object->layer == firstLayer;
    int layer = 0;
    if (DrawLayerCombo(ui, firstLayer, !sameLayer, layer))
    {
        for (Engine::Core::Object* object : m_selectedObjects)
        {
            object->layer = layer;
            object->InvalidatePrefabOverrideCache();
        }
        if (OnComponentsChanged) OnComponentsChanged();
    }

    bool sameStatic = true;
    const bool firstStatic = m_selectedObjects.front()->isStatic;
    for (Engine::Core::Object* object : m_selectedObjects)
        sameStatic &= object->isStatic == firstStatic;
    bool isStatic = firstStatic;
    ui.SetNextItemMixedValue(!sameStatic);
    if (ui.Checkbox("Static", &isStatic))
    {
        for (Engine::Core::Object* object : m_selectedObjects)
        {
            object->isStatic = isStatic;
            object->InvalidatePrefabOverrideCache();
        }
        if (OnComponentsChanged) OnComponentsChanged();
    }
    if (ui.IsItemHovered()) ui.Tooltip(StaticTooltip);
    {
        // One line per distinct problem across the selection.
        std::vector<std::string> shown;
        for (Engine::Core::Object* object : m_selectedObjects)
            for (const auto& note : Engine::Scene::StaticObjects::Describe(*object))
                if (note.severity == Engine::Scene::StaticObjects::Severity::Warning &&
                    std::find(shown.begin(), shown.end(), note.text) == shown.end() &&
                    shown.size() < 6)
                {
                    shown.push_back(note.text);
                    ui.ColoredLabel(("Static '" + object->name + "': " + note.text).c_str(),
                        { 1.f, 0.65f, 0.15f, 1.f });
                }
    }

    ui.Separator();
    ui.Indent(8.f);

    std::vector<Engine::Core::Component*> transforms;
    transforms.reserve(m_selectedObjects.size());
    std::vector<glm::dvec3> previousPositions;
    std::vector<glm::vec3> previousRotations, previousScales;
    previousPositions.reserve(m_selectedObjects.size());
    previousRotations.reserve(m_selectedObjects.size());
    previousScales.reserve(m_selectedObjects.size());
    for (Engine::Core::Object* object : m_selectedObjects)
    {
        transforms.push_back(&object->transform);
        previousPositions.push_back(object->transform.position);
        previousRotations.push_back(object->transform.rotation);
        previousScales.push_back(object->transform.scale);
    }
    if (ui.ComponentHeader(ComponentIconForType("Transform"), "Transform"))
    {
        ui.Indent(12.f);
        if (transforms.front()->DrawPropertiesMulti(ui, transforms))
        {
            for (size_t index = 0; index < m_selectedObjects.size(); ++index)
            {
                Engine::Core::Object* object = m_selectedObjects[index];
                uint8_t channels = 0;
                if (object->transform.position != previousPositions[index])
                    channels |= Engine::Components::Transform::EditorPosition;
                if (object->transform.rotation != previousRotations[index])
                    channels |= Engine::Components::Transform::EditorRotation;
                if (object->transform.scale != previousScales[index])
                    channels |= Engine::Components::Transform::EditorScale;
                object->transform.NotifyEditorTransformChanged(channels);
                if (auto* body = object->GetComponent<Engine::Components::RigidBody>())
                    body->NotifyEditorTransformChanged();
                object->InvalidatePrefabOverrideCache();
            }
            if (OnComponentsChanged) OnComponentsChanged();
        }
        if (std::any_of(m_selectedObjects.begin(), m_selectedObjects.end(),
                [](const Engine::Core::Object* object)
                { return object->transform.HasEditorOverride(); }) &&
            ui.Button("Resume Animation and Physics"))
            for (Engine::Core::Object* object : m_selectedObjects)
                object->transform.ClearEditorOverride();
        ui.Unindent(12.f);
    }

    std::unordered_map<std::string, size_t> occurrences;
    for (Engine::Core::Component* component : m_selectedObjects.front()->Components)
    {
        if (!component) continue;
        const std::string type = component->GetTypeName();
        const size_t wantedOccurrence = occurrences[type]++;
        std::vector<Engine::Core::Component*> common{ component };
        for (size_t objectIndex = 1; objectIndex < m_selectedObjects.size(); ++objectIndex)
        {
            size_t occurrence = 0;
            Engine::Core::Component* match = nullptr;
            for (Engine::Core::Component* candidate : m_selectedObjects[objectIndex]->Components)
            {
                if (candidate && candidate->GetTypeName() == type)
                {
                    if (occurrence == wantedOccurrence) { match = candidate; break; }
                    ++occurrence;
                }
            }
            if (!match) { common.clear(); break; }
            common.push_back(match);
        }
        if (common.empty()) continue;

        ui.PushId(component);
        if (ui.ComponentHeader(ComponentIconForType(type), type.c_str()))
        {
            ui.Indent(12.f);
            const bool changed = component->DrawPropertiesMulti(ui, common);
            ui.Unindent(12.f);
            if (changed)
            {
                for (Engine::Core::Component* edited : common)
                    if (edited) edited->MarkConfigurationDirty();
                for (Engine::Core::Object* object : m_selectedObjects)
                {
                    if (auto* body = object->GetComponent<Engine::Components::RigidBody>())
                        body->NotifyEditorTransformChanged();
                    object->InvalidatePrefabOverrideCache();
                }
                if (OnComponentsChanged) OnComponentsChanged();
            }
        }
        ui.PopId();
    }
    ui.Unindent(8.f);
}

void PropertiesView::NotifyEdited(Engine::Core::Object& object)
{
    if (auto* body = object.GetComponent<Engine::Components::RigidBody>())
        body->NotifyEditorTransformChanged();
    object.InvalidatePrefabOverrideCache();
    if (OnComponentsChanged) OnComponentsChanged();
}

void PropertiesView::NotifyTransformEdited(Engine::Core::Object& object, uint8_t channels)
{
    object.transform.NotifyEditorTransformChanged(channels);
    NotifyEdited(object);
}

bool PropertiesView::MoveComponent(Engine::Core::Object& object,
    Engine::Core::Component& reorderSource, Engine::Core::Component& reorderTarget)
{
    auto& components = object.Components;
    const auto source = std::find(components.begin(), components.end(), &reorderSource);
    const auto target = std::find(components.begin(), components.end(), &reorderTarget);
    if (source == target || source == components.end() || target == components.end())
        return false;
    const bool sourceBeforeTarget =
        std::distance(components.begin(), source) < std::distance(components.begin(), target);
    components.splice(sourceBeforeTarget ? std::next(target) : target, components, source);
    object.NotifyStructureChanged();
    LogAssetDrop("[Properties] Moved component '" +
        reorderSource.GetTypeName() + "' " +
        (sourceBeforeTarget ? "down" : "up"));
    if (OnComponentsChanged)
        OnComponentsChanged();
    return true;
}

void PropertiesView::RemoveComponent(Engine::Core::Object& object, Engine::Core::Component& component)
{
    object.AssertSceneOwner();
    const std::string deletedType = component.GetTypeName();
    object.Components.remove(&component);
    object.NotifyStructureChanged();
    if (object.GetScene())
    {
        object.GetScene()->WaitForSceneJobs();
        object.GetScene()->WaitForGpuResourceDestruction();
    }
    component.FenceBackgroundWork();
    component.DispatchDestroy();
    delete &component;
    LogAssetDrop("[Properties] Deleted component '" + deletedType + "'");
    if (OnComponentsChanged)
        OnComponentsChanged();
}

void PropertiesView::DrawPanel(IEditorUi& ui)
{
    if (m_scene) m_scene->AssertOwnerThread();
    if (m_skyboxRevealPending &&
        std::chrono::steady_clock::now() - m_skyboxRevealRequestedAt >=
            std::chrono::milliseconds(GetDoubleClickTime()))
    {
        RevealFileInExplorer(m_skyboxRevealPath);
        m_skyboxRevealPending = false;
        m_skyboxRevealPath.clear();
    }
    const bool windowVisible = ui.BeginWindow(m_title.c_str(), &m_open);
    if (ui.IsWindowFocused() && OnFocused) OnFocused();
    if (!windowVisible)
    {
        ui.EndWindow();
        return;
    }
    ui.BeginTextWrap();
    if (m_selectedObject && !HasLiveSelectedObject())
    {
        m_selectionLocked = false;
        ApplySelectedObjects({});
        if (!m_followingAsset.empty())
            ApplySelectedAsset(m_followingAsset);
        else if (std::all_of(m_followingObjects.begin(),
            m_followingObjects.end(), [this](const auto* object)
            { return IsObjectInScene(m_scene, object); }))
            ApplySelectedObjects(m_followingObjects);
    }
    ui.Label("Properties");
    ui.SameLineRight(Gui::Px(32.f));
    const char* lockIcon = m_selectionLocked ? Icons::Lock : Icons::Unlock;
    const std::string lockLabel = std::string(lockIcon) + "##propertiesSelectionLock";
    if (ui.Button(lockLabel.c_str(), Gui::Px(28.f)))
    {
        m_selectionLocked = !m_selectionLocked;
        if (!m_selectionLocked)
        {
            if (!m_followingAsset.empty())
                ApplySelectedAsset(m_followingAsset);
            else if (std::all_of(m_followingObjects.begin(),
                m_followingObjects.end(), [this](const auto* object)
                { return IsObjectInScene(m_scene, object); }))
                ApplySelectedObjects(m_followingObjects);
            else
                ApplySelectedObjects({});
        }
    }
    ui.Tooltip(m_selectionLocked
        ? "Unlock Properties to follow selection"
        : "Lock Properties to this selection");
    ui.Separator();
    const auto drawContext = OnDrawContext;
    if (drawContext && drawContext(ui))
    {
        ui.EndTextWrap();
        ui.EndWindow();
        return;
    }
    if (m_assetInspector.HasSelection())
    {
        m_assetInspector.OnRenamed = OnAssetRenamed;
        m_assetInspector.OnContentsChanged = OnAssetContentsChanged;
        m_assetInspector.OnOpenAnimation = OnOpenAnimation;
        m_assetInspector.OnImportAgain = OnImportAgain;
        m_assetInspector.Draw(ui, m_scene);
        ui.EndTextWrap();
        ui.EndWindow();
        return;
    }
    if (!m_selectedObject)
    {
        ui.Label("Scene");
        ui.Separator();
        if (!m_scene)
            ui.DisabledLabel("No scene loaded");
        else
        {
            ui.Label("Scene Mode");
            const char* dimensions[] = { "3D", "2D" };
            int dimension = m_scene->settings.dimension ==
                Engine::Model::SceneDimension::TwoD ? 1 : 0;
            if (ui.Combo("Dimension", &dimension, dimensions, 2))
            {
                m_scene->SetMode2D(dimension == 1);
                if (OnComponentsChanged)
                    OnComponentsChanged();
            }
            ui.Tooltip("2D uses an orthographic editor camera, an XY grid, and sprite layer ordering for this scene only.");
            ui.Separator();

            ui.Label("Skybox Texture Override");
            if (ui.Checkbox("Render Skybox", &m_scene->settings.skyboxEnabled) &&
                OnComponentsChanged)
                OnComponentsChanged();
            if (!m_editingSkyboxTexture)
            {
                const Engine::Components::Texture* skybox =
                    Engine::Rendering::RenderSystem::For(*m_scene).GetSkyboxPreviewTexture();
                void* textureHandle = skybox && skybox->GetGraphicsTexture()
                    ? skybox->GetGraphicsTexture()->GetUiHandle()
                    : nullptr;
                if (textureHandle)
                {
                    const float previewWidth = Gui::Px(160.f);
                    const float aspect = skybox->GetHeight() > 0
                        ? static_cast<float>(skybox->GetWidth()) /
                            static_cast<float>(skybox->GetHeight())
                        : 2.f;
                    ui.DrawImage(textureHandle,
                        previewWidth, previewWidth / std::max(aspect, 0.1f));
                }
                else
                {
                    ui.DisabledLabel("[Skybox preview unavailable]");
                }

                const bool previewDoubleClicked = ui.IsItemDoubleClicked();
                const bool previewClicked = ui.IsItemClicked();
                if (previewDoubleClicked)
                {
                    m_skyboxRevealPending = false;
                    m_skyboxRevealPath.clear();
                    strncpy_s(m_skyboxTextureEdit,
                        m_scene->settings.skyboxTexture.c_str(),
                        sizeof(m_skyboxTextureEdit));
                    m_editingSkyboxTexture = true;
                }
                else if (previewClicked && skybox)
                {
                    m_skyboxRevealPending = true;
                    m_skyboxRevealRequestedAt =
                        std::chrono::steady_clock::now();
                    m_skyboxRevealPath = skybox->GetFilePath();
                }
            }
            else
            {
                ui.InputText("##sceneSkyboxTexture",
                    m_skyboxTextureEdit, sizeof(m_skyboxTextureEdit));
                if (ui.Button("Apply"))
                {
                    m_scene->settings.skyboxTexture = m_skyboxTextureEdit;
                    m_editingSkyboxTexture = false;
                    if (OnComponentsChanged)
                        OnComponentsChanged();
                }
                ui.SameLine();
                if (ui.Button("Cancel"))
                    m_editingSkyboxTexture = false;
            }
            if (Engine::Core::Component::DrawAssetPathPicker(ui, m_scene,
                "sceneSkyboxTexture", "Skybox Texture", "texture",
                m_scene->settings.skyboxTexture))
            {
                m_editingSkyboxTexture = false;
                if (OnComponentsChanged)
                    OnComponentsChanged();
            }

            ui.Separator();
            ui.Label("HDRI Environment");
            bool environmentChanged = false;
            environmentChanged |= ui.Checkbox("Use Skybox for Lighting",
                &m_scene->settings.hdriLightingEnabled);
            environmentChanged |= ui.DragFloat("Intensity",
                &m_scene->settings.hdriIntensity, 0.02f, 0.f, 32.f);
            environmentChanged |= ui.DragFloat("Exposure (EV)",
                &m_scene->settings.hdriExposure, 0.05f, -16.f, 16.f);
            environmentChanged |= ui.DragFloat("Rotation",
                &m_scene->settings.hdriRotation, 0.5f, -360.f, 360.f);
            if (environmentChanged)
            {
                m_scene->settings.hdriIntensity = std::max(
                    0.f, m_scene->settings.hdriIntensity);
                m_scene->settings.hdriExposure = std::clamp(
                    m_scene->settings.hdriExposure, -16.f, 16.f);
                if (OnComponentsChanged)
                    OnComponentsChanged();
            }
            if (ui.DragFloat("Canopy Sky Shade", &m_scene->settings.canopySkyShade, .01f, 0.f, 1.f) && OnComponentsChanged)
                OnComponentsChanged();
            ui.Tooltip("Sky light under what shadows a point from above (down to 35 %), read from the sun's shadow map: forest floors darker than meadows. It cannot tell trees from buildings, so turn it off for cities (streets in a building's shadow came out nearly black).");

            ui.Separator();
            ui.Label("Graphics Quality");
            auto& quality = m_scene->settings.graphicsQuality;
            const char* presets[] = {"Reference (authored)", "High", "Medium", "Low", "Auto"};
            bool qualityChanged = ui.Combo("Preset", &quality.preset, presets, 5);
            if (const int project = quality.EffectivePreset(); project != quality.preset)
                ui.DisabledLabel((std::string("The project's graphics profile (") +
                    Engine::Model::GraphicsQualitySettings::PresetNames[static_cast<size_t>(project)] +
                    ") replaces this preset: Preferences > Rendering.").c_str());
            if (quality.preset == Engine::Model::GraphicsQualitySettings::AutoPreset)
                ui.Tooltip("Auto adjusts shadows, vegetation, view distance, texture and material quality "
                    "while the game runs, for the best quality that holds the frame-time target "
                    "(the game's FPS cap, or Render Scale Target ms when uncapped). Overrides below cap it.");
            auto channels = Engine::Model::GraphicsQualitySettings::Channels(quality.overrides);
            for (size_t i=0;i<channels.size();++i) {
                qualityChanged |= ui.DragFloat(Engine::Model::GraphicsQualitySettings::Keys[i], channels[i], .05f, -1.f, 1.f);
                ui.Tooltip("-1 inherits the preset. Positive values reduce authored quality budgets.");
            }
            auto effective = quality.Resolve();
            auto resolved = Engine::Model::GraphicsQualitySettings::Channels(effective);
            for (size_t i=0;i<resolved.size();++i) {
                const auto label = std::string("Effective ") + Engine::Model::GraphicsQualitySettings::Keys[i] + ": " + std::to_string(*resolved[i]);
                ui.Label(label.c_str());
            }
            if (qualityChanged && OnComponentsChanged) OnComponentsChanged();
            ui.Separator();
            ui.Label("Visibility");
            if (ui.Checkbox("CPU Occlusion Culling", &m_scene->settings.cpuOcclusionCulling) && OnComponentsChanged)
                OnComponentsChanged();
            ui.Tooltip("Rasterizes the drawn terrain on the CPU each frame and skips objects wholly behind it. Saves GPU work behind hills; costs ~1 ms of main-thread time before the camera records. Instanced vegetation uses GPU occlusion either way.");
            if (ui.Checkbox("GPU Occlusion Culling", &m_scene->settings.gpuOcclusionCulling) && OnComponentsChanged)
                OnComponentsChanged();
            ui.Tooltip("Instanced objects (trees, bushes, grass) hidden behind last frame's depth are not drawn. Trees hide trees: about half the frame in a dense forest.");
            ui.BeginDisabled(!m_scene->settings.gpuOcclusionCulling);
            if (ui.DragFloat("Occlusion Max Camera Move (m)", &m_scene->settings.gpuOcclusionMaxCameraMove, .05f, 0.f, 1000.f) && OnComponentsChanged)
                OnComponentsChanged();
            ui.Tooltip("Last frame's depth is used only while the camera moved at most this far since; past it the frame draws every placement in view.");
            if (ui.DragFloat("Occlusion Max Turn (deg)", &m_scene->settings.gpuOcclusionMaxTurnDegrees, .1f, 0.f, 180.f) && OnComponentsChanged)
                OnComponentsChanged();
            ui.Tooltip("Last frame's depth is used only while the camera turned at most this much since.");
            if (ui.Checkbox("Two-Phase Occlusion", &m_scene->settings.gpuOcclusionTwoPhase) && OnComponentsChanged)
                OnComponentsChanged();
            ui.Tooltip("Placement pools (buildings, interiors, trees): what last frame's depth hid is tested again against this frame's depth and drawn if it shows, so nothing pops in after a fast move or turn. The move and turn limits then apply to single objects only.");
            if (ui.SliderInt("Occlusion Pyramid Width", &m_scene->settings.gpuOcclusionPyramidWidth, 128, 1024) && OnComponentsChanged)
                OnComponentsChanged();
            ui.Tooltip("Cells across the finest level of the depth pyramid (height follows the view). Finer hides more behind thin trunks and gaps; coarser is cheaper to build and test.");
            ui.EndDisabled();
            if (ui.Checkbox("Seamless Terrain Swaps", &m_scene->settings.terrainSeamlessSwaps) && OnComponentsChanged)
                OnComponentsChanged();
            ui.Tooltip("Terrain detail changes swap in a single frame with no overlap: a chunk's new level replaces the old one as soon as it is built, the distant tiles swap as a set once all are built, and distant terrain under a loaded cell stays behind the cell's own ground. Off, the two cross-fade through a dither, which can flicker while the camera moves.");
            if (ui.Checkbox("Prepass Visibility Culling", &m_scene->settings.prepassVisibilityCulling) && OnComponentsChanged)
                OnComponentsChanged();
            ui.Tooltip("The foliage depth pre-pass records which tree or plant won each pixel; the colour pass then skips every one that won none (it would draw nothing there). Saves colour-pass vertex work behind leaves; nothing on screen changes. DX12.");
            if (ui.Checkbox("Parallel Shadow Recording", &m_scene->settings.parallelShadowRecording) && OnComponentsChanged)
                OnComponentsChanged();
            ui.Tooltip("Records the sun shadow pass on a worker thread while the camera pass records (the game player's frame). Saves most of the shadow recording on the main thread.");
            if (ui.DragFloat("Prefab Build Budget (ms)", &m_scene->settings.prefabBuildBudgetMs, .1f, .25f, 50.f) && OnComponentsChanged)
                OnComponentsChanged();
            ui.Tooltip("Main-thread time per frame for building streamed object layers (trees, props) while cells stream in. Lower spreads the work over more frames; far blocks keep drawing until a cell is ready.");
            if (ui.SliderInt("Prefab Uploads Per Frame", &m_scene->settings.prefabUploadsPerFrame, 1, 64) && OnComponentsChanged)
                OnComponentsChanged();
            ui.Tooltip("Object layers that may upload new mesh geometry per frame while playing (each upload is main-thread buffer creation). A cell with many new prefabs hands over in about one frame per mesh at 1. While Play waits for the world, only the build budget limits uploads.");
            if (ui.DragFloat("Runtime Build Budget (ms)", &m_scene->settings.runtimeBuildBudgetMs, .1f, .5f, 50.f) && OnComponentsChanged)
                OnComponentsChanged();
            ui.Tooltip("Main-thread time per frame for components preparing graphics while playing (generated geometry coming near or going). Lower spreads the work over more frames; one component's own build is not split.");
            for (const auto& setting : Engine::EngineExtensions::SceneSettings())
            {
                float current = Engine::EngineExtensions::SceneSetting(m_scene->settings, setting.key);
                bool on = current > .5f;
                const bool edited = setting.toggle ? ui.Checkbox(setting.label.c_str(), &on)
                    : ui.DragFloat(setting.label.c_str(), &current, setting.speed, setting.minimum, setting.maximum);
                if (edited) m_scene->settings.projectValues[setting.key] = setting.toggle ? (on ? 1.f : 0.f) : current;
                if (edited && OnComponentsChanged) OnComponentsChanged();
                if (!setting.tooltip.empty()) ui.Tooltip(setting.tooltip.c_str());
            }
            if (ui.DragFloat("LOD Transition (s)", &m_scene->settings.lodTransitionSeconds, .01f, 0.f, 2.f) && OnComponentsChanged)
                OnComponentsChanged();
            ui.Tooltip("Every detail transition's band is at least as wide as the camera covers in this time, so a fast camera still sees a dissolve (the band is in metres: a still camera holds it). Also how long the near/far cell handover takes.");
            if (ui.DragFloat("LOD Transition Width", &m_scene->settings.lodTransitionFraction, .01f, 0.f, 1.f) && OnComponentsChanged)
                OnComponentsChanged();
            if (ui.Checkbox("Wait for world before play", &m_scene->settings.waitForWorldBeforePlay) && OnComponentsChanged)
                OnComponentsChanged();
            ui.Tooltip("On Play (editor and game) scripts such as the player and path cameras wait until the terrain, trees and textures around the viewer have loaded; streaming and rendering run meanwhile.");
            if (m_scene->settings.waitForWorldBeforePlay)
            {
                if (ui.DragFloat("Longest wait (s)", &m_scene->settings.waitForWorldSeconds, 1.f, 1.f, 600.f) && OnComponentsChanged)
                    OnComponentsChanged();
                ui.Tooltip("Play starts after this long even when the world has not finished loading. A dense city needs more than 30 s.");
            }
            ui.Tooltip("Width of every distance-driven detail transition as a share of its switch distance: a tree's levels dissolve into each other over this share centred on the switch (0.2: 270-330 m at 300 m), a terrain chunk's old and new mesh cross-fade over this share of the level's distance as the camera moves on, the distant terrain's node sets likewise. Both levels are drawn across the band; the fades follow the camera's distance only, so a still camera holds them and turning back runs them back.");
            if (ui.Checkbox("Batch Static Objects", &m_scene->settings.batchStaticObjects) && OnComponentsChanged)
                OnComponentsChanged();
            ui.Tooltip("On Play (editor and game), two or more static instances of the same prefab are drawn as instanced batches instead of as scene objects. An object's Static notes say whether it qualifies.");
            if (m_scene->settings.batchStaticObjects)
            {
                if (ui.DragFloat("Static Batch Size (m)", &m_scene->settings.staticBatchSize, 1.f, 1.f, 4096.f) && OnComponentsChanged)
                    OnComponentsChanged();
                ui.Tooltip("A batch covers a square of this size. Smaller batches are culled more tightly; larger ones make fewer draws.");
            }
            ui.Separator();
            ui.Label("Texture LOD");
            auto& textureLod = m_scene->settings.textureLod;
            bool textureLodChanged = ui.Checkbox("Distance Texture LOD", &textureLod.enabled);
            textureLodChanged |= ui.DragFloat("Full Quality Distance", &textureLod.nearDistance, .5f, 0.f, 10000.f);
            textureLodChanged |= ui.DragFloat("Lowest Quality Distance", &textureLod.farDistance, .5f, .01f, 10000.f);
            textureLodChanged |= ui.DragFloat("Maximum Mip Bias", &textureLod.mipBias, .1f, 0.f, 8.f);
            ui.Tooltip("Adds progressively coarser texture sampling at distance. Does not unload texture mip levels.");
            textureLodChanged |= ui.Checkbox("Simplify Distant Shading", &textureLod.simplifyShading);
            textureLodChanged |= ui.DragFloat("Maximum Alpha Mip Bias", &textureLod.alphaMipBias, .1f, 0.f, 8.f);
            textureLodChanged |= ui.Checkbox("Disable Alpha Testing At Far Distance", &textureLod.disableAlphaAtFar);
            ui.Tooltip("Fade normal and material detail maps and reflections over the same distance interval. Materials can override these settings.");
            if (textureLodChanged)
            {
                textureLod.Normalize();
                if (OnComponentsChanged) OnComponentsChanged();
            }
            ui.Separator();
            ui.Label("Output Tone Mapping");
            const char* toneMappingOperators[] = { "None", "ACES", "Reinhard", "AgX" };
            int toneMapping = static_cast<int>(m_scene->settings.toneMapping);
            bool outputChanged = ui.Combo("Operator", &toneMapping,
                toneMappingOperators, 4);
            if (outputChanged)
                m_scene->settings.toneMapping = static_cast<
                    Engine::Model::ToneMappingOperator>(toneMapping);
            outputChanged |= ui.DragFloat("Output Exposure (EV)",
                &m_scene->settings.outputExposure, 0.05f, -16.f, 16.f);
            ui.Tooltip("Fixed exposure; with Auto Exposure on, compensation on "
                "top of the metered exposure.");
            auto& autoExposure = m_scene->settings.autoExposure;
            outputChanged |= ui.Checkbox("Auto Exposure", &autoExposure.enabled);
            ui.Tooltip("Eye adaptation: meters the scene's brightness each frame "
                "(luminance histogram) and eases exposure toward mapping its "
                "average to mid grey. Lit views only.");
            if (autoExposure.enabled)
            {
                bool exposureChanged = ui.DragFloat("Min EV", &autoExposure.minEv,
                    0.1f, -14.f, 10.f);
                ui.Tooltip("Darkest average brightness (log2 luminance) adapted to; "
                    "darker scenes stay darker instead of being brightened further.");
                exposureChanged |= ui.DragFloat("Max EV", &autoExposure.maxEv,
                    0.1f, -14.f, 10.f);
                ui.Tooltip("Brightest average brightness (log2 luminance) adapted to; "
                    "brighter scenes stay brighter instead of being darkened further.");
                exposureChanged |= ui.DragFloat("Speed Up", &autoExposure.speedUp,
                    0.05f, 0.f, 50.f);
                ui.Tooltip("Adaptation rate (1/s) when the scene gets brighter.");
                exposureChanged |= ui.DragFloat("Speed Down", &autoExposure.speedDown,
                    0.05f, 0.f, 50.f);
                ui.Tooltip("Adaptation rate (1/s) when the scene gets darker.");
                exposureChanged |= ui.DragFloat("Low Percent", &autoExposure.lowPercent,
                    0.01f, 0.f, 0.98f);
                ui.Tooltip("Share of the darkest pixels ignored by metering.");
                exposureChanged |= ui.DragFloat("High Percent", &autoExposure.highPercent,
                    0.01f, 0.01f, 1.f);
                ui.Tooltip("Pixels brighter than this share (sun, specular "
                    "highlights) are ignored by metering.");
                if (exposureChanged)
                    autoExposure.Normalize();
                outputChanged |= exposureChanged;
            }
            if (outputChanged && OnComponentsChanged)
                OnComponentsChanged();

            ui.Separator();
            ui.Label("Ambient Occlusion");
            {
                auto& occlusion = m_scene->settings.ambientOcclusion;
                bool occlusionChanged = ui.Checkbox("Screen-Space AO", &occlusion.enabled);
                ui.Tooltip("Ground-truth ambient occlusion (GTAO) from the view's depth at "
                    "half resolution, accumulated over frames. Darkens ambient and sky "
                    "lighting in creases, under trees and where objects meet; sunlight "
                    "is unaffected. Lit views only.");
                if (occlusion.enabled)
                {
                    occlusionChanged |= ui.DragFloat("AO Radius (m)", &occlusion.radius,
                        0.05f, 0.1f, 20.f);
                    ui.Tooltip("World-space reach of the occlusion search. Larger finds "
                        "broader creases but loses contact detail.");
                    occlusionChanged |= ui.DragFloat("AO Intensity", &occlusion.intensity,
                        0.02f, 0.f, 4.f);
                    ui.Tooltip("Exponent on the computed visibility: 1 is as computed, "
                        "higher darkens occluded areas further.");
                    occlusionChanged |= ui.DragFloat("AO Temporal Blend",
                        &occlusion.temporalBlend, 0.01f, 0.02f, 1.f);
                    ui.Tooltip("Weight of each new frame against the accumulated history. "
                        "Lower is smoother but slower to follow moving objects.");
                    occlusionChanged |= ui.DragFloat("Specular Occlusion",
                        &occlusion.specularOcclusion, 0.01f, 0.f, 1.f);
                    ui.Tooltip("How environment reflections are occluded: 0 darkens them like the "
                        "ambient light, 1 by how much of the reflection the occlusion blocks at "
                        "this view angle and roughness.");
                }
                if (occlusionChanged)
                {
                    occlusion.Normalize();
                    if (OnComponentsChanged) OnComponentsChanged();
                }
            }

            ui.Separator();
            ui.Label("Contact Shadows");
            {
                auto& contact = m_scene->settings.contactShadows;
                bool contactChanged = ui.Checkbox("Ray-Traced Contact Shadows", &contact.enabled);
                ui.Tooltip("Screen-space ray tracing: from every visible surface a short ray is "
                    "marched toward the sun through the depth buffer, and a hit shades it. Adds "
                    "the fine shadows the sun's shadow map is too coarse for (objects meeting the "
                    "ground, wall detail, grass clumps, feet). Needs a shadow-casting sun; Lit views only.");
                if (contact.enabled)
                {
                    contactChanged |= ui.DragFloat("Ray Length (m)", &contact.length, 0.01f, 0.02f, 10.f);
                    ui.Tooltip("How far toward the sun each ray reaches. Longer catches taller "
                        "occluders but misses more where the occluder is off screen.");
                    contactChanged |= ui.DragFloat("Occluder Thickness (m)", &contact.thickness,
                        0.01f, 0.01f, 5.f);
                    ui.Tooltip("How far behind its visible face an occluder is assumed to extend. "
                        "Too thin lets light leak through solid objects; too thick casts "
                        "shadows from objects floating in front.");
                    contactChanged |= ui.SliderInt("Ray Steps", &contact.steps, 2,
                        Engine::Model::ContactShadowSettings::MaximumSteps);
                    ui.Tooltip("Samples along each ray (scaled by the project's Contact Shadow Step "
                        "Scale). More find thinner occluders and cost more.");
                    contactChanged |= ui.DragFloat("Shadow Intensity", &contact.intensity, 0.01f, 0.f, 1.f);
                    ui.Tooltip("How dark a contact shadow is: 1 removes the sunlight, 0 has no effect.");
                }
                if (contactChanged)
                {
                    contact.Normalize();
                    if (OnComponentsChanged) OnComponentsChanged();
                }
            }

            ui.Separator();
            ui.Label("Screen-Space Reflections");
            {
                auto& reflections = m_scene->settings.screenSpaceReflections;
                bool reflectionsChanged = ui.Checkbox("Screen-Space Reflections", &reflections.enabled);
                ui.Tooltip("Screen-space ray tracing: smooth surfaces march their reflection ray "
                    "through the previous frame's depth and show the scene where it hits (buildings "
                    "in glass and wet roads, objects on polished floors). Where the ray misses or "
                    "leaves the screen the environment reflection remains, so objects need a sky or "
                    "reflection environment. Lit views only; off with MSAA.");
                if (reflections.enabled)
                {
                    reflectionsChanged |= ui.DragFloat("Reflection Intensity", &reflections.intensity,
                        0.01f, 0.f, 1.f);
                    ui.Tooltip("How much of a hit replaces the environment reflection: 1 all, 0 none.");
                    reflectionsChanged |= ui.DragFloat("Max Roughness", &reflections.maxRoughness,
                        0.01f, 0.05f, 1.f);
                    ui.Tooltip("Surfaces rougher than this keep the environment reflection only "
                        "(the trace gives a sharp mirror image). Lower is faster.");
                    reflectionsChanged |= ui.DragFloat("Max Distance (m)", &reflections.maxDistance,
                        0.5f, 1.f, 500.f);
                    ui.Tooltip("How far each reflection ray travels.");
                    reflectionsChanged |= ui.DragFloat("Surface Thickness (m)", &reflections.thickness,
                        0.01f, 0.02f, 10.f);
                    ui.Tooltip("How far behind its visible face a surface is assumed to extend. "
                        "Too thin lets rays slip through objects; too thick reflects objects "
                        "the ray passed behind.");
                    reflectionsChanged |= ui.SliderInt("Reflection Steps", &reflections.steps, 4,
                        Engine::Model::ScreenSpaceReflectionSettings::MaximumSteps);
                    ui.Tooltip("Samples along each ray before the hit is refined (scaled by the "
                        "project's Reflection Step Scale). More find thinner objects and cost more.");
                    reflectionsChanged |= ui.DragFloat("Edge Fade", &reflections.edgeFade,
                        0.005f, 0.01f, 0.5f);
                    ui.Tooltip("Share of the screen over which reflections fade out toward its "
                        "edges, hiding where the screen's information ends.");
                }
                if (reflectionsChanged)
                {
                    reflections.Normalize();
                    if (OnComponentsChanged) OnComponentsChanged();
                }
            }

            ui.Separator();
            ui.Label("Screen-Space Indirect Light");
            {
                auto& indirect = m_scene->settings.screenSpaceGI;
                bool indirectChanged = ui.Checkbox("Screen-Space GI", &indirect.enabled);
                ui.Tooltip("Light bounced between the surfaces on screen: sunlit ground brightens "
                    "the walls beside it, coloured and emissive surfaces tint their surroundings. "
                    "What is off screen gives no light. Best with Screen-Space AO on, which removes "
                    "the sky light this replaces. Lit views only; off with MSAA.");
                if (indirect.enabled)
                {
                    indirectChanged |= ui.DragFloat("GI Intensity", &indirect.intensity, 0.01f, 0.f, 2.f);
                    ui.Tooltip("Strength of the bounced light: 1 as computed, above exaggerates it.");
                    indirectChanged |= ui.DragFloat("GI Radius (m)", &indirect.radius, 0.05f, 0.1f, 50.f);
                    ui.Tooltip("How far away a surface can be and still give light. Larger reaches "
                        "further but is noisier and misses small nearby surfaces.");
                    indirectChanged |= ui.DragFloat("GI Thickness (m)", &indirect.thickness,
                        0.01f, 0.02f, 10.f);
                    ui.Tooltip("How far behind its visible face a surface is assumed to extend. "
                        "Thin lets light pass behind poles and leaves; thick blocks it.");
                    indirectChanged |= ui.SliderInt("GI Steps", &indirect.steps, 2,
                        Engine::Model::ScreenSpaceGISettings::MaximumSteps);
                    ui.Tooltip("Depth samples per direction (scaled by the project's GI Step Scale). "
                        "More is smoother and costs more.");
                    indirectChanged |= ui.DragFloat("GI Temporal Blend", &indirect.temporalBlend,
                        0.005f, 0.02f, 1.f);
                    ui.Tooltip("Weight of each new frame against the accumulated history. Lower is "
                        "smoother but slower to follow moving objects and lights.");
                    indirectChanged |= ui.DragFloat("GI Max Brightness", &indirect.maxBrightness,
                        0.1f, 0.1f, 1000.f);
                    ui.Tooltip("Brightest colour one sample can give. Lower it when small highlights "
                        "or lamps make the bounced light sparkle.");
                }
                if (indirectChanged)
                {
                    indirect.Normalize();
                    if (OnComponentsChanged) OnComponentsChanged();
                }
            }

            ui.Separator();
            ui.Label("Camera Effects");
            if (DrawCameraEffectsSettings(ui, m_scene->settings.cameraEffects) && OnComponentsChanged)
                OnComponentsChanged();

            ui.Separator();
            ui.Label("Atmosphere");
            auto& fog = m_scene->settings.atmosphereFog;
            bool fogChanged = ui.Checkbox("Height Fog", &fog.enabled);
            ui.Tooltip("Distance haze that pools in low ground. Applies to every "
                "surface and the sky horizon in Lit views.");
            if (fog.enabled)
            {
                fogChanged |= ui.DragFloat("Fog Density", &fog.density,
                    0.00001f, 0.f, 1.f);
                ui.Tooltip("Extinction per metre at the base height. 0.0002 "
                    "hides terrain about 15 km away; 0.002 about 1.5 km.");
                fogChanged |= ui.DragFloat("Fog Height Falloff",
                    &fog.heightFalloff, 0.0001f, -1.f, 1.f);
                ui.Tooltip("How quickly fog thins with altitude, per metre. "
                    "0.004 halves density every ~170 m; 0 is uniform fog. "
                    "Negative thickens it upward: -0.025 doubles every ~28 m.");
                fogChanged |= ui.DragFloat("Fog Base Height", &fog.baseHeight,
                    1.f, -100000.f, 100000.f);
                ui.Tooltip("World height where the density applies; set near "
                    "the valley floor.");
                fogChanged |= ui.DragFloat("Fog Start Distance",
                    &fog.startDistance, 1.f, 0.f, 100000.f);
                fogChanged |= ui.DragFloat("Fog Max Opacity", &fog.maxOpacity,
                    0.01f, 0.f, 1.f);
                fogChanged |= ui.ColorEdit3("Fog Inscatter Color",
                    &fog.inscatterColor.x);
                fogChanged |= ui.DragFloat("Fog Inscatter Intensity",
                    &fog.inscatterIntensity, 0.02f, 0.f, 64.f);
                ui.Tooltip("Brightness of the haze (linear HDR). Match it to the "
                    "sky near the horizon.");
                fogChanged |= ui.DragFloat("Sun Glow Strength",
                    &fog.sunGlowStrength, 0.01f, 0.f, 16.f);
                fogChanged |= ui.DragFloat("Sun Glow Anisotropy",
                    &fog.sunGlowAnisotropy, 0.01f, 0.f, 0.95f);
                ui.Tooltip("How tightly the haze glows around the brightest "
                    "directional light (Henyey-Greenstein g).");
                fogChanged |= ui.DragFloat("Sky Haze Distance",
                    &fog.skyDistance, 100.f, 0.f, 1000000.f);
                ui.Tooltip("Ray length used to haze the skybox toward the "
                    "horizon. 0 leaves the sky untouched.");
                fogChanged |= ui.DragFloat("Fog Cloudiness", &fog.cloudiness,
                    0.01f, 0.f, 1.f);
                ui.Tooltip("Breaks the fog into drifting clouds with the odd "
                    "clear gap. 0 is smooth fog.");
                fogChanged |= ui.DragFloat("Ground Mist", &fog.groundMist,
                    0.0005f, 0.f, 0.1f);
                ui.Tooltip("Drifting banks of mist near the ground: extinction "
                    "per metre. 0.01 halves the light in about 70 m.");
                if (fog.groundMist > 0.f)
                {
                    fogChanged |= ui.DragFloat("Ground Mist Top", &fog.groundMistTop,
                        0.5f, -100000.f, 100000.f);
                    ui.Tooltip("World height the mist fills up to; it thins out "
                        "over the six metres above.");
                }
                if (fog.cloudiness > 0.f || fog.groundMist > 0.f)
                {
                    fogChanged |= ui.DragFloat("Fog Cloud Size", &fog.cloudSize,
                        1.f, 1.f, 2000.f);
                    ui.Tooltip("Width of a billow in metres.");
                    fogChanged |= ui.DragFloat("Fog Cloud Drift", &fog.cloudDrift,
                        0.1f, -100.f, 100.f);
                    ui.Tooltip("Speed of the cover along x, metres per second.");
                }
                fogChanged |= ui.Checkbox("Light Shafts", &fog.lightShafts);
                ui.Tooltip("Shadowed haze: fog behind trees and ridges loses "
                    "the sun glow, so shafts of light show between them. "
                    "Needs a shadow-casting directional light.");
                if (fog.lightShafts)
                {
                    fogChanged |= ui.SliderInt("Light Shaft Samples",
                        &fog.lightShaftSamples, 1,
                        Engine::Model::AtmosphereFogSettings::
                            MaximumLightShaftSamples);
                    ui.Tooltip("Shadow-map taps per pixel along the view ray. "
                        "More samples resolve thinner shafts at higher GPU "
                        "cost; few samples show as fine dither.");
                    fogChanged |= ui.DragFloat("Light Shaft Strength",
                        &fog.lightShaftStrength, 0.01f, 0.f, 1.f);
                    ui.Tooltip("Share of the sun glow that shadow removes.");
                }
                if (ui.Button("Reset Atmosphere"))
                {
                    fog = Engine::Model::AtmosphereFogSettings{};
                    fog.enabled = true;
                    fogChanged = true;
                }
            }
            if (fogChanged)
            {
                fog.Normalize();
                if (OnComponentsChanged)
                    OnComponentsChanged();
            }

            auto& sky = m_scene->settings.physicalSky;
            bool skyChanged = ui.Checkbox("Physical Sky", &sky.enabled);
            ui.Tooltip("Sky computed from a physical atmosphere (Rayleigh, Mie, ozone) "
                "and the brightest directional light, instead of the HDRI panorama. It "
                "also lights the scene (ambient and reflections), reddens the sun "
                "through the air, and can replace the height fog with the atmosphere's "
                "aerial perspective. Rebuilt in the background when the sun moves.");
            if (sky.enabled)
            {
                skyChanged |= ui.DragFloat("Atmosphere Ground Height", &sky.groundHeight,
                    1.f, -100000.f, 100000.f);
                ui.Tooltip("World height of the planet surface the air starts at; set it "
                    "near the lowest terrain.");
                skyChanged |= ui.DragFloat("Air Density (Rayleigh)", &sky.rayleighScale,
                    0.01f, 0.f, 20.f);
                ui.Tooltip("Scales the air molecules: the blue of the sky and of distant "
                    "hills. 1 is Earth.");
                skyChanged |= ui.DragFloat("Haze Density (Mie)", &sky.mieScale,
                    0.05f, 0.f, 200.f);
                ui.Tooltip("Scales aerosols: whitish haze, the glow around the sun and "
                    "milky distance. 1 is a clear day; 5-20 is hazy.");
                skyChanged |= ui.DragFloat("Haze Height (m)", &sky.mieScaleHeight,
                    10.f, 10.f, 20000.f);
                ui.Tooltip("Haze thins by e every this many metres of altitude; low values "
                    "pool it in valleys.");
                skyChanged |= ui.SliderFloat("Haze Anisotropy", &sky.mieAnisotropy, 0.f, 0.99f);
                ui.Tooltip("How strongly haze scatters forward, toward the sun.");
                skyChanged |= ui.DragFloat("Ozone", &sky.ozoneScale, 0.01f, 0.f, 20.f);
                ui.Tooltip("Ozone absorption: deepens the blue of a low-sun sky.");
                skyChanged |= ui.ColorEdit3("Planet Ground Albedo", &sky.groundAlbedo.x);
                ui.Tooltip("Reflectance of the ground the atmosphere sees below the "
                    "horizon; tints the light bounced back into the sky.");
                skyChanged |= ui.DragFloat("Sky Intensity", &sky.skyIntensity, 0.01f, 0.f, 64.f);
                ui.Tooltip("Scales the sky on screen only (not its lighting).");
                skyChanged |= ui.Checkbox("Sun Through Atmosphere", &sky.attenuateSun);
                ui.Tooltip("Multiplies the brightest directional light by the atmosphere's "
                    "transmittance: dimmer and redder toward the horizon.");
                skyChanged |= ui.Checkbox("Aerial Perspective", &sky.aerialPerspective);
                ui.Tooltip("Distance colour from the same atmosphere (blue air, white "
                    "haze, sun glow) instead of the height fog above. The height fog's "
                    "light-shaft settings still apply.");
            }
            if (skyChanged)
            {
                sky.Normalize();
                if (OnComponentsChanged)
                    OnComponentsChanged();
            }

            auto& clouds = m_scene->settings.volumetricClouds;
            bool cloudsChanged = ui.Checkbox("Volumetric Clouds", &clouds.enabled);
            ui.Tooltip("Ray-marched cumulus layer drawn over the sky, lit by the "
                "brightest directional light. Terrain and objects in front hide it.");
            if (clouds.enabled)
            {
                cloudsChanged |= ui.SliderFloat("Cloud Coverage", &clouds.coverage, 0.f, 1.f);
                ui.Tooltip("Share of the sky covered: 0 clear, 1 overcast.");
                cloudsChanged |= ui.DragFloat("Cloud Density", &clouds.density,
                    0.001f, 0.f, 1.f);
                ui.Tooltip("Extinction per metre inside a dense cloud. Higher values "
                    "give harder edges and darker bases.");
                cloudsChanged |= ui.DragFloat("Cloud Base Height", &clouds.baseHeight,
                    10.f, -100000.f, 100000.f);
                ui.Tooltip("World height of the cloud bottoms. Keep it above the "
                    "highest terrain the clouds should not intersect.");
                cloudsChanged |= ui.DragFloat("Cloud Thickness", &clouds.thickness,
                    10.f, 1.f, 20000.f);
                ui.Tooltip("Height of the cloud layer above its base.");
                cloudsChanged |= ui.DragFloat("Cloud Shape Scale", &clouds.shapeScale,
                    10.f, 10.f, 100000.f);
                ui.Tooltip("Size of the cloud shapes in metres; larger values make "
                    "bigger, sparser clouds.");
                cloudsChanged |= ui.SliderFloat("Cloud Edge Detail", &clouds.detail, 0.f, 1.f);
                ui.Tooltip("How strongly fine noise erodes the cloud edges into wisps.");
                cloudsChanged |= ui.DragFloat("Cloud Wind Speed", &clouds.windSpeed,
                    0.1f, 0.f, 200.f);
                ui.Tooltip("Drift in metres per second.");
                cloudsChanged |= ui.DragFloat("Cloud Wind Direction", &clouds.windDirection,
                    1.f, -360.f, 360.f);
                ui.Tooltip("Degrees from +X toward +Z.");
                cloudsChanged |= ui.ColorEdit3("Cloud Sky Light", &clouds.ambientColor.x);
                cloudsChanged |= ui.DragFloat("Cloud Sky Light Intensity",
                    &clouds.ambientIntensity, 0.01f, 0.f, 16.f);
                ui.Tooltip("Ambient light from the sky on the clouds (linear HDR); "
                    "it lifts the shaded undersides.");
                cloudsChanged |= ui.DragFloat("Cloud Sun Intensity", &clouds.sunIntensity,
                    0.01f, 0.f, 16.f);
                ui.Tooltip("Scales the directional light's contribution to the clouds.");
                cloudsChanged |= ui.SliderInt("Cloud March Steps", &clouds.steps, 8, 128);
                ui.Tooltip("Samples per pixel through the layer. More steps resolve "
                    "thin clouds and edges at higher GPU cost.");
                cloudsChanged |= ui.SliderInt("Cloud Resolution Divisor", &clouds.resolutionDivisor, 1, 4);
                ui.Tooltip("The clouds are marched at 1/n of the view's size per axis and "
                    "upsampled. 2 costs four times what 4 does; 1 is full resolution.");
                cloudsChanged |= ui.DragFloat("Cloud Max Distance", &clouds.maxDistance,
                    100.f, 100.f, 200000.f);
                ui.Tooltip("Clouds fade out toward this distance so the horizon "
                    "blends into the sky.");
                if (ui.Button("Reset Clouds"))
                {
                    clouds = Engine::Model::VolumetricCloudSettings{};
                    clouds.enabled = true;
                    cloudsChanged = true;
                }
            }
            if (cloudsChanged)
            {
                clouds.Normalize();
                if (OnComponentsChanged)
                    OnComponentsChanged();
            }

            ui.Separator();
            ui.Label("Bloom and Color Grading");
            auto& output = m_scene->settings;
            bool postChanged = ui.Checkbox("Bloom", &output.bloomEnabled);
            postChanged |= ui.DragFloat("Bloom Intensity", &output.bloomIntensity,
                0.002f, 0.f, 1.f);
            ui.Tooltip("Fraction of a wide multi-scale blur mixed into the HDR image. "
                "Bright sources such as the sun disc bleed the most.");
            postChanged |= ui.Checkbox("Color Grading", &output.colorGradingEnabled);
            postChanged |= ui.ColorEdit3("Shadow Tint", &output.gradingShadowTint.x);
            postChanged |= ui.ColorEdit3("Highlight Tint", &output.gradingHighlightTint.x);
            postChanged |= ui.DragFloat("Shadow/Highlight Balance",
                &output.gradingBalance, 0.01f, -1.f, 1.f);
            postChanged |= ui.DragFloat("Contrast", &output.gradingContrast,
                0.01f, 0.25f, 4.f);
            postChanged |= ui.DragFloat("Saturation", &output.gradingSaturation,
                0.01f, 0.f, 4.f);
            if (postChanged && OnComponentsChanged)
                OnComponentsChanged();

            ui.Separator();
            ui.Label("Sun Disc");
            bool sunChanged = ui.Checkbox("Draw Sun Disc", &output.sunDiscEnabled);
            ui.Tooltip("Draws the brightest directional light into the skybox, "
                "with a forward-scattering glow around it.");
            sunChanged |= ui.DragFloat("Angular Diameter (deg)",
                &output.sunDiscAngularDiameter, 0.01f, 0.05f, 20.f);
            sunChanged |= ui.DragFloat("Disc Intensity", &output.sunDiscIntensity,
                0.5f, 0.f, 100000.f);
            sunChanged |= ui.DragFloat("Glow Intensity", &output.sunGlowIntensity,
                0.01f, 0.f, 100.f);
            if (sunChanged && OnComponentsChanged)
                OnComponentsChanged();

            ui.Separator();
            ui.Label("Physics 2D");
            {
                auto& physics = m_scene->settings.physics2D;
                bool physicsChanged = ui.DragFloat("Gravity X", &physics.gravityX, 0.05f, -1000.f, 1000.f);
                physicsChanged |= ui.DragFloat("Gravity Y", &physics.gravityY, 0.05f, -1000.f, 1000.f);
                ui.Tooltip("Units a second squared; -9.81 is Earth's for a world of metres.");
                physicsChanged |= ui.DragFloat("Steps a Second", &physics.rate, 1.f, 1.f, 1000.f);
                physicsChanged |= ui.SliderInt("Sub-steps", &physics.subSteps, 1, 16);
                ui.Tooltip("Solver sub-steps in each step: more keep stacks and joints stiffer.");
                physicsChanged |= ui.SliderInt("Most Steps a Frame", &physics.maximumStepsPerFrame, 1, 64);
                ui.Tooltip("A slow frame runs at most this many steps; the rest of the time is dropped.");
                if (physicsChanged && OnComponentsChanged)
                    OnComponentsChanged();
            }

            ui.Separator();
            ui.Label("Input Actions");
            ui.Tooltip("Name = binding | binding: keys (Space, A, Left, MouseLeft), Mouse.Wheel, Touch, Pad.A B X Y LB RB "
                "Start Back DpadUp.., Pad.LeftX LeftY RightX RightY LT RT (Pad1..Pad4 for one controller). A trailing - or + "
                "makes a key count -1 or +1. Scripts read Scene::GetInputActions(); `engine input actions` lists them.");
            {
                auto& stored = m_scene->settings.input.actions;
                auto entries = Engine::Input::InputActions::SplitActions(
                    stored.empty() ? std::string(Engine::Input::InputActions::DefaultActions()) : stored);
                bool actionsChanged = false;
                for (size_t index = 0; index < entries.size(); ++index)
                {
                    char buffer[512]{};
                    strncpy_s(buffer, sizeof(buffer), entries[index].second.c_str(), _TRUNCATE);
                    const std::string rowId = "inputAction" + std::to_string(index);
                    ui.PushId(rowId.c_str());
                    if (ui.InputTextSubmit(entries[index].first.c_str(), buffer, sizeof(buffer)))
                    {
                        entries[index].second = buffer;
                        actionsChanged = true;
                    }
                    ui.SameLine();
                    if (ui.Button("x"))
                    {
                        entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(index));
                        actionsChanged = true;
                        ui.PopId();
                        break;
                    }
                    ui.PopId();
                }
                static char newAction[512]{};
                if (ui.InputTextSubmit("New Action", newAction, sizeof(newAction)) && newAction[0])
                {
                    const auto added = Engine::Input::InputActions::SplitActions(newAction);
                    entries.insert(entries.end(), added.begin(), added.end());
                    newAction[0] = 0;
                    actionsChanged = true;
                }
                ui.Tooltip("Name = bindings, then Enter: 'Dash = Shift | Pad.B'.");
                if (actionsChanged)
                {
                    std::string text;
                    for (const auto& [name, bindings] : entries) text += (text.empty() ? "" : "\n") + name + " = " + bindings;
                    stored = text;
                    if (OnComponentsChanged) OnComponentsChanged();
                }
                const auto& problems = m_scene->GetInputActions().GetProblems();
                for (const std::string& problem : problems) ui.DisabledLabel(problem.c_str());
            }
        }
        ui.EndTextWrap();
        ui.EndWindow();
        return;
    }
    if (m_selectedObjects.size() > 1)
    {
        DrawMultiSelection(ui);
        ui.EndTextWrap();
        ui.EndWindow();
        return;
    }
    const std::string assetDropPreview = m_allowComponentStructureEdits
        ? HandleWindowAssetDrop(ui) : std::string{};
    Engine::Core::Object* prefabRoot = m_selectedObject->GetPrefabInstanceRoot();
    const bool hasPrefabOverrides = prefabRoot &&
        (m_scene && m_scene->HasStarted() ? prefabRoot->PrefabHasOverrides :
            Engine::Serialization::SceneSerializer::HasPrefabOverrides(*prefabRoot, true));
    char name[256]; strncpy_s(name, m_selectedObject->name.c_str(), sizeof(name));
    bool enabled = m_selectedObject->enabled;
    const EditorUiObjectRowResult header = ui.ObjectHeader(
        m_selectedObject, name, sizeof(name), &enabled,
        false);
    if (prefabRoot)
        HandlePrefabMenu(ui.PrefabOverrideMenu(m_selectedObject,
            hasPrefabOverrides));
    if (hasPrefabOverrides)
    {
        ui.SameLine();
        ui.ColoredLabel("◆", { 1.f, 0.65f, 0.15f, 1.f });
        if (ui.IsItemHovered())
            ui.Tooltip("This prefab instance has local overrides");
    }
    if (header.nameChanged)
    {
        m_selectedObject->name = name;
        m_selectedObject->InvalidatePrefabOverrideCache();
        if (OnComponentsChanged)
            OnComponentsChanged();
    }
    if (header.enabledChanged)
    {
        enabled ? m_selectedObject->Enabled() : m_selectedObject->Disabled();
        m_selectedObject->InvalidatePrefabOverrideCache();
        if (OnComponentsChanged)
            OnComponentsChanged();
    }
    int layer = 0;
    if (DrawLayerCombo(ui, m_selectedObject->layer, false, layer))
    {
        m_selectedObject->layer = layer;
        m_selectedObject->InvalidatePrefabOverrideCache();
        if (OnComponentsChanged)
            OnComponentsChanged();
    }
    bool isStatic = m_selectedObject->isStatic;
    if (ui.Checkbox("Static", &isStatic))
    {
        m_selectedObject->isStatic = isStatic;
        m_selectedObject->InvalidatePrefabOverrideCache();
        if (OnComponentsChanged)
            OnComponentsChanged();
    }
    if (ui.IsItemHovered()) ui.Tooltip(StaticTooltip);
    for (const auto& note : Engine::Scene::StaticObjects::Describe(*m_selectedObject))
    {
        if (note.severity == Engine::Scene::StaticObjects::Severity::Warning)
            ui.ColoredLabel(("Static: " + note.text).c_str(), { 1.f, 0.65f, 0.15f, 1.f });
        else
            ui.DisabledLabel(note.text.c_str());
    }
    if (!prefabRoot)
    {
        ui.ValueLabel("Owner", m_selectedObject->Parent
            ? m_selectedObject->Parent->name.c_str() : "Scene Root");
    }
    else
        ui.ColoredLabel("Linked Prefab", { 0.35f, 0.7f, 1.f, 1.f });
    
    ui.Separator();
    ui.Indent(8.f);
    
    // Draw Engine::Components::Transform (always present, not in Components list)
    if (ui.Button(m_componentOutlineOpen
            ? "List <##componentOutlineToggle"
            : "List >##componentOutlineToggle", Gui::Px(48.f)))
        m_componentOutlineOpen = !m_componentOutlineOpen;
    ui.Tooltip("Show or hide the component outline");
    ui.SameLine();
    if (ui.Button("-##collapseComponents", Gui::Px(24.f)))
    {
        m_componentHeaderOverride = 0;
        m_propertiesSearch[0] = '\0';
    }
    ui.Tooltip("Collapse all components");
    ui.SameLine();
    if (ui.Button("+##expandComponents", Gui::Px(24.f)))
    {
        m_componentHeaderOverride = 1;
        m_propertiesSearch[0] = '\0';
    }
    ui.Tooltip("Expand all components");
    ui.SameLine();
    ui.SearchInput("##propertiesSearch", m_propertiesSearch,
        sizeof(m_propertiesSearch), "Find component...");
    if (m_componentOutlineOpen)
    {
        const bool outlineVisible = ui.BeginChildRegion("componentOutline", 112.f);
        if (outlineVisible)
        {
            const auto outlineEntry = [&](const void* id, const std::string& name)
            {
                ui.PushId(id);
                if (ui.Selectable(name.c_str()))
                {
                    m_componentJumpTarget = id;
                    m_propertiesSearch[0] = '\0';
                }
                ui.PopId();
            };
            outlineEntry(&m_selectedObject->transform, "Transform");
            for (Engine::Core::Component* component : m_selectedObject->Components)
                if (component)
                    outlineEntry(component, component->GetTypeName());
        }
        ui.EndChild();
    }
    ui.Separator();
    const bool transformMatches = ContainsIgnoringCase("Transform", m_propertiesSearch);
    if (transformMatches)
        DrawTransform(ui);
    bool foundComponent = transformMatches;

    if (prefabRoot && prefabRoot->Prefab)
    {
        const std::string prefabPath = prefabRoot->Prefab->GetPath();
        ui.ValueLabel("Prefab Asset", prefabPath.c_str());
    }
    
    // Draw all components with accordion views
    Engine::Core::Component* componentToDelete = nullptr;
    Engine::Core::Component* reorderSource = nullptr;
    Engine::Core::Component* reorderTarget = nullptr;
    bool componentPropertiesChanged = false;
    for (Engine::Core::Component* component : m_selectedObject->Components)
    {
        if (!component) continue;
        std::string componentType = component->GetTypeName();
        if (componentType.empty()) componentType = "Component";
        if (!ContainsIgnoringCase(componentType, m_propertiesSearch)) continue;
        foundComponent = true;
        ui.PushId(component);
        if (m_componentHeaderOverride >= 0 || m_componentJumpTarget == component ||
            m_propertiesSearch[0] != '\0')
            ui.SetNextComponentHeaderOpen(m_componentHeaderOverride >= 0
                ? m_componentHeaderOverride != 0 : true);
        const bool componentOpen = ui.ComponentHeader(
            ComponentIconForType(componentType), componentType.c_str());
        if (m_componentJumpTarget == component)
            ui.ScrollItemIntoView();
        Engine::Core::Object* componentPrefabRoot = m_selectedObject->GetPrefabInstanceRoot();
        const bool componentEditable = componentPrefabRoot == nullptr;
        // Bind the menu to the header before drag/drop helpers replace the
        // UI backend's current item.
        EditorUiContextMenuResult menu;
        if (componentPrefabRoot)
            HandlePrefabMenu(ui.PrefabOverrideMenu(component,
                hasPrefabOverrides));
        else if (m_allowComponentStructureEdits)
            menu = ui.ContextMenu(component, "Add Component",
                "Delete Component", false);
        if (menu.addRequested)
        {
            m_componentPickerOpen = true;
            m_positionComponentPicker = true;
            m_componentSearch[0] = '\0';
        }
        if (menu.deleteRequested)
            componentToDelete = component;
        if (m_allowComponentStructureEdits && componentEditable &&
            ui.BeginDragDropSource())
        {
            Engine::Core::Component* payload = component;
            ui.SetDragDropPayload(
                "ENGINE_COMPONENT_REORDER", &payload, sizeof(payload));
            ui.Label(componentType.c_str());
            ui.EndDragDropSource();
        }
        if (m_allowComponentStructureEdits && componentEditable &&
            ui.BeginDragDropTarget())
        {
            size_t payloadSize = 0;
            const void* payload = ui.AcceptDragDropPayload(
                "ENGINE_COMPONENT_REORDER", &payloadSize);
            if (payload && payloadSize == sizeof(Engine::Core::Component*))
            {
                reorderSource = *static_cast<Engine::Core::Component* const*>(payload);
                reorderTarget = component;
            }
            ui.EndDragDropTarget();
        }
        if (componentOpen)
        {
            ui.Indent(12.f);
            if (component->DrawProperties(ui))
            {
                component->MarkConfigurationDirty();
                componentPropertiesChanged = true;
            }
            if (auto* manager = dynamic_cast<Engine::Components::AnimationManager*>(component);
                manager && !manager->editAnimationRequest.empty())
            {
                const auto clipName = std::move(manager->editAnimationRequest);
                manager->editAnimationRequest.clear();
                if (OnEditObjectAnimation) OnEditObjectAnimation(manager->Owner, clipName);
            }
            ui.Unindent(12.f);
        }
        ui.PopId();
    }
    if (!foundComponent)
        ui.DisabledLabel("No matching components");
    m_componentHeaderOverride = -1;
    m_componentJumpTarget = nullptr;

    if (componentPropertiesChanged) NotifyEdited(*m_selectedObject);

    if (reorderSource && reorderTarget)
        MoveComponent(*m_selectedObject, *reorderSource, *reorderTarget);
    if (componentToDelete)
        RemoveComponent(*m_selectedObject, *componentToDelete);

    if (!assetDropPreview.empty())
    {
        const std::string label = "Drop to add: " + assetDropPreview;
        ui.DisabledLabel(label.c_str());
    }

    ui.BeginDisabled(!CanEditSelectedObject());
    const std::string addComponentLabel = std::string(Icons::Add) +
        " Add Component";
    if (ui.Button(addComponentLabel.c_str()))
    {
        m_componentPickerOpen = true;
        m_positionComponentPicker = true;
        m_componentSearch[0] = '\0';
    }
    ui.EndDisabled();
    ui.Unindent(8.f);

    ui.EndTextWrap();
    ui.EndWindow();
    DrawComponentPicker(ui);
}
}
