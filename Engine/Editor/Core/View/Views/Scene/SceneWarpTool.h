#pragma once

#include "Core/Scene/Scene.h"
#include "Editor/Core/EditorExtensions.h"
#include <string>

namespace Engine::Editor
{
// Moves the points of the selected sprite's SpriteWarp for one of its shapes. The
// sprite shows that shape alone while it is edited.
class SceneWarpTool final : public ISceneObjectTool
{
public:
    Result Update(IEditorUi& ui, Engine::Scene::Scene& scene, Engine::Core::Object* selected,
        const EditorUiViewportInput& input, bool allowEdit) override;
    bool IsActive(Engine::Core::Object* selected) const override { return selected && m_editing; }
    bool DeleteSelected(Engine::Core::Object*) override { return false; }
private:
    void Show(Engine::Scene::Scene& scene, Engine::Scene::Scene::ObjectId object, const std::string& shape);
    bool m_editing = false;
    std::string m_shape;
    float m_reach = 1.f;                        // cells around the grabbed point that follow it
    int m_grabbed = -1;
    Engine::Scene::Scene::ObjectId m_shown = 0; // whose warp shows only the edited shape
};
}
