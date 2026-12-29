#pragma once

#include "Core/Scene/Scene.h"
#include "Editor/Core/Animation/ControlRigShapes.h"
#include "Editor/Core/EditorExtensions.h"

namespace Engine::Editor
{
// The boards and shapes of the selected character's ControlRig, where it stands
// in the scene. Dragging one sets the parameters' own values, which the scene
// saves; keys are made in the Animation Editor.
class SceneControlRigTool final : public ISceneObjectTool
{
public:
    Result Update(IEditorUi& ui, Engine::Scene::Scene& scene, Engine::Core::Object* selected,
        const EditorUiViewportInput& input, bool allowEdit) override;
    bool IsActive(Engine::Core::Object*) const override { return m_drag.control >= 0; }
    bool DeleteSelected(Engine::Core::Object*) override { return false; }

    // The rig of the object or of what it is part of.
    static Engine::Components::ControlRig* RigOf(Engine::Core::Object* object);
    // Sets the parameters' own values, held to their ranges. Whether any changed.
    static bool SetValues(Engine::Components::ControlRig& rig, const ControlRigShapes::Values& values);
private:
    ControlRigDrag m_drag;
    std::string m_selected;
    Engine::Scene::Scene::ObjectId m_owner = 0; // the drag and selection are of this one's rig
};
}
