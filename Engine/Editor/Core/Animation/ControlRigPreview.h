#pragma once
#include "Core/Components/Animation/ControlRig.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include <vector>

namespace Engine::Editor
{
// Shows control rigs at their own values in a scene that is not playing: the
// bones and shapes are moved until the end of the scope, so saving, undo and the
// inspector only ever see the pose below the controls.
class ControlRigPreview
{
public:
    ControlRigPreview() = default;
    // Every rig, for drawing the scene.
    explicit ControlRigPreview(Engine::Scene::Scene& scene) { Add(scene); }
    // One rig's bones, for knowing where its controls are.
    explicit ControlRigPreview(Engine::Components::ControlRig& rig) { Add(rig, false); }
    ~ControlRigPreview() { Release(); }
    ControlRigPreview(const ControlRigPreview&) = delete;
    ControlRigPreview& operator=(const ControlRigPreview&) = delete;

    void Add(Engine::Scene::Scene& scene)
    { for (auto* rig : scene.GetComponents<Engine::Components::ControlRig>()) if (rig) Add(*rig, true); }
    void Release()
    {
        for (auto* rig : m_rigs) rig->RemoveOffsets();
        m_rigs.clear();
    }
private:
    void Add(Engine::Components::ControlRig& rig, bool shapes)
    {
        // The Animation Editor and Play pose theirs themselves.
        if (!rig.Owner || !rig.Owner->IsEnabledInHierarchy() || rig.keepEdits || rig.HasOffsets()) return;
        rig.Apply(shapes);
        if (shapes) rig.RefreshPoseOutputs(); // the correctives
        m_rigs.push_back(&rig);
    }
    std::vector<Engine::Components::ControlRig*> m_rigs;
};
}
