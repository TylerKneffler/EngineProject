#include "pch.h"
#include "Editor/State/EditorViewState.h"
#include "Editor/State/EditorState.h"
#include "Editor/UI/IEditorUi.h"
#include "Editor/Core/View/Views/HierarchyView.h"
#include "Editor/Core/View/Views/PropertiesView.h"
#include "Core/Scene/Scene.h"
#include "Core/Scene/Object.h"
#include "Core/Components/Transform.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Editor/State/EditorStateDocuments.h"
#include "Core/Renderers/IEditorRenderer.h"

namespace Engine::Editor
{
void EditorState::DrawObjectEditTools(IEditorUi& ui)
{
    Engine::Scene::Scene* scene = GetActiveDocumentScene();
    Engine::Core::Object* object = scene ? Engine::Editor::EditorViewState::For(*scene).selectedObject : nullptr;
    if (!object)
    {
        ui.DisabledLabel("Select an object in the hierarchy.");
        return;
    }
    ui.ValueLabel("Selected object", object->name.c_str());
    auto& transform = object->transform;
    const glm::dvec3 previousPosition = transform.position;
    const glm::vec3 previousRotation = transform.rotation;
    const glm::vec3 previousScale = transform.scale;
    glm::vec3 editedPosition(transform.position);
    bool changed = ui.DragFloat3("Position", &editedPosition.x, .01f);
    if (editedPosition != glm::vec3(transform.position))
        transform.position = glm::dvec3(editedPosition);
    changed |= ui.DragFloat3("Rotation", &transform.rotation.x, .01f);
    changed |= ui.DragFloat3("Scale", &transform.scale.x, .01f);
    if (!changed) return;
    uint8_t channels = 0;
    if (transform.position != previousPosition)
        channels |= Engine::Components::Transform::EditorPosition;
    if (transform.rotation != previousRotation)
        channels |= Engine::Components::Transform::EditorRotation;
    if (transform.scale != previousScale)
        channels |= Engine::Components::Transform::EditorScale;
    transform.NotifyEditorTransformChanged(channels);
    if (auto* body = object->GetComponent<Engine::Components::RigidBody>())
        body->NotifyEditorTransformChanged();
    if (Engine::Core::Object* prefabRoot = object->GetPrefabInstanceRoot())
        prefabRoot->PrefabOverrideCacheValid = false;
    if (m_activeSceneAssetDocument)
    {
        m_activeSceneAssetDocument->dirty = true;
        RefreshSceneAssetDocumentTitle(*m_activeSceneAssetDocument);
    }
    else if (scene == m_prefabScene.get())
        SetPrefabDirty(true);
    else
        MarkSceneEdited();
    if (m_renderer) m_renderer->MarkDirty();
}

void EditorState::DrawObjectStageTools(IEditorUi& ui,
    SceneAssetDocument& document)
{
    SceneAssetDocument* raw = &document;
                if (!raw->objectStage) return;
                ui.ColoredLabel("Object Edit Stage", { 0.35f, 0.75f, 1.f, 1.f });
                if (ui.Checkbox("Include child hierarchy", &raw->showChildHierarchy))
                {
                    ApplyObjectStageVisibility(*raw);
                    if (!raw->showChildHierarchy)
                    {
                        Engine::Editor::EditorViewState::For(*raw->scene).SelectObject(raw->subject);
                        if (m_primaryHierarchy)
                            m_primaryHierarchy->SetSelectedObject(raw->subject);
                        if (m_primaryProperties)
                            m_primaryProperties->SetSelectedObject(raw->subject);
                    }
                    if (m_renderer) m_renderer->MarkDirty();
                }
}

}
