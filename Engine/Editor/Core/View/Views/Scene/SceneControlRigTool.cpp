#include "pch.h"
#include "Editor/Core/View/Views/Scene/SceneControlRigTool.h"

#include "Core/Components/Camera/Camera.h"
#include "Core/Scene/Object.h"
#include "Editor/Core/Animation/ControlRigPreview.h"
#include "Editor/Core/View/EditorViewportSettings.h"

#include <algorithm>

namespace Engine::Editor
{
using Engine::Components::ControlRig;

ControlRig* SceneControlRigTool::RigOf(Engine::Core::Object* object)
{
    for (; object; object = object->Parent)
        if (auto* rig = object->GetComponent<ControlRig>()) return rig;
    return nullptr;
}

bool SceneControlRigTool::SetValues(ControlRig& rig, const ControlRigShapes::Values& values)
{
    bool changed = false;
    for (const auto& [name, value] : values)
        if (auto* parameter = rig.FindParameter(name))
        {
            const float held = std::clamp(value, parameter->minimum, std::max(parameter->minimum, parameter->maximum));
            changed = changed || parameter->value != held;
            parameter->value = held;
        }
    if (changed) rig.MarkConfigurationDirty();
    return changed;
}

ISceneObjectTool::Result SceneControlRigTool::Update(IEditorUi& ui, Engine::Scene::Scene& scene, Engine::Core::Object* selected,
    const EditorUiViewportInput& input, bool allowEdit)
{
    Result result;
    auto* rig = RigOf(selected);
    const auto* camera = scene.editorCamera.GetComponent<Engine::Components::Camera>();
    if (!rig || !allowEdit || rig->keepEdits || rig->HasOffsets() || (rig->controls.empty() && rig->rigFile.empty()) || !camera || !rig->Owner->IsEnabledInHierarchy() ||
        !EditorViewportSettings::AreControlRigsVisible() || input.available.x <= 1.f || input.available.y <= 1.f)
    {
        m_drag = {};
        return result;
    }
    if (const auto owner = scene.GetObjectId(rig->Owner); owner != m_owner) { m_owner = owner; m_drag = {}; m_selected.clear(); }

    ControlRigShapes::Result shapes;
    {
        const ControlRigPreview preview(*rig);
        shapes = ControlRigShapes::Update(ui, input, *rig, *camera, { m_selected, selected == rig->Owner ? "" : selected->name }, m_drag);
    }
    result.consumedClick = shapes.consumed;
    if (shapes.chosen)
    {
        m_selected = shapes.selection.control;
        if (!shapes.selection.bone.empty()) result.select = rig->FindBone(shapes.selection.bone);
    }
    if (shapes.rest)
        for (auto& [name, value] : shapes.values) value = 0.f; // the parameters' own values are what is being set
    if (!shapes.values.empty()) result.editActive = SetValues(*rig, shapes.values);
    result.editActive = result.editActive || shapes.boneMoved || m_drag.Active();
    return result;
}
}
