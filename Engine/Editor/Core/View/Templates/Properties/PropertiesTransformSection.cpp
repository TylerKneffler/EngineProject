#include "Editor/Core/View/Views/PropertiesView.h"
#include "Editor/UI/IEditorUi.h"
#include "Editor/UI/EditorComponentIcons.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/SceneSerializer.h"

namespace Engine::Editor
{
void PropertiesView::DrawTransform(IEditorUi& ui)
{
    Engine::Components::Transform& t = m_selectedObject->transform;
    Engine::Core::Object* prefabRoot = m_selectedObject->GetPrefabInstanceRoot();
    ui.PushId(&t);

    // A completed inspector drag needs one fresh prefab patch.  While the
    // control is active, keep the previous patch cached so drawing this panel
    // does not serialize and diff a large imported hierarchy every frame.
    if (m_deferredTransformPrefabRoot && !ui.IsAnyItemActive())
    {
        m_deferredTransformPrefabRoot->PrefabOverrideCacheValid = false;
        m_deferredTransformPrefabRoot = nullptr;
    }

    if (m_componentHeaderOverride >= 0 || m_componentJumpTarget == &t ||
        m_propertiesSearch[0] != '\0')
        ui.SetNextComponentHeaderOpen(m_componentHeaderOverride >= 0
            ? m_componentHeaderOverride != 0 : true);
    const bool transformOpen = ui.ComponentHeader(
        ComponentIconForType("Transform"), "Transform");
    if (m_componentJumpTarget == &t)
        ui.ScrollItemIntoView();
    EditorUiContextMenuResult menu;
    if (prefabRoot)
        HandlePrefabMenu(ui.PrefabOverrideMenu(&t,
            Engine::Serialization::SceneSerializer::HasPrefabOverrides(*prefabRoot, true)));
    else
        menu = ui.ContextMenu(&t, "Add Component", nullptr, false);
    if (menu.addRequested)
    {
        m_componentPickerOpen = true;
        m_positionComponentPicker = true;
        m_componentSearch[0] = '\0';
    }
    if (transformOpen)
    {
        ui.Indent(12.f);
        bool transformChanged = false;
        const glm::dvec3 previousPosition = t.position;
        const glm::vec3 previousRotation = t.rotation;
        const glm::vec3 previousScale = t.scale;
        if (m_scene && m_scene->IsMode2D())
        {
            // In a 2D scene X/Y are spatial axes while Z only orders what overlaps.
            // Present that model directly instead of exposing
            // three misleading 3D vector controls.
            glm::vec3 editedPosition(t.position);
            const bool positionChanged = ui.DragFloat("Position X", &editedPosition.x, 0.01f) |
                ui.DragFloat("Position Y", &editedPosition.y, 0.01f) |
                ui.DragFloat("Depth (Z)", &editedPosition.z, 0.01f);
            if (ui.IsItemHovered())
                ui.Tooltip("The lower one is in front. A sprite's sorting layer comes first; meshes are layer 0.");
            if (positionChanged) t.position = glm::dvec3(editedPosition);
            transformChanged |= positionChanged;
            transformChanged |= ui.DragFloat("Rotation", &t.rotation.z, 0.01f);
            transformChanged |= ui.DragFloat("Scale X", &t.scale.x, 0.01f);
            transformChanged |= ui.DragFloat("Scale Y", &t.scale.y, 0.01f);
        }
        else
        {
            transformChanged = t.DrawProperties(ui);
        }
        if (transformChanged)
        {
            uint8_t channels = 0;
            if (t.position != previousPosition)
                channels |= Engine::Components::Transform::EditorPosition;
            if (t.rotation != previousRotation)
                channels |= Engine::Components::Transform::EditorRotation;
            if (t.scale != previousScale)
                channels |= Engine::Components::Transform::EditorScale;
            t.NotifyEditorTransformChanged(channels);
            if (auto* body =
                m_selectedObject->GetComponent<Engine::Components::RigidBody>())
                body->NotifyEditorTransformChanged();

            // A prefab root's placement transform is serialized separately.
            // Keep its potentially large non-transform override patch cached
            // while the user drags position/rotation/scale values.
            if (m_selectedObject != prefabRoot)
                m_deferredTransformPrefabRoot = prefabRoot;
            if (OnComponentsChanged) OnComponentsChanged();
        }
        if (t.HasEditorOverride() &&
            ui.Button("Resume Animation and Physics"))
            t.ClearEditorOverride();
        ui.Unindent(12.f);
    }
    ui.PopId();
}
}
