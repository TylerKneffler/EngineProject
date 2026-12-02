#pragma once

#include "Core/Scene/Scene.h"

#include <string>

namespace Engine::Core { class Object; }
namespace Engine::Components { class BuildingAssembly; }

namespace Engine::Editor
{
class IEditorUi;
struct EditorUiViewportInput;

// Scene View building tool (.md/buildings_notes.md "Putting a building
// together" 5): edits a BuildingAssembly's bays where they stand. Active while
// a building is selected and the tool is on (the viewport's "Edit building"
// button or B; Esc ends). Every bay facing the camera is outlined; hover one to
// highlight it, click to select it (Shift-click picks the bay's whole column,
// Ctrl-click its whole floor). The palette at the viewport's right gives the
// selection any module of the building's kit, removes it or resets it to the
// kit's, and on the front's ground floor puts the entrance there. Delete
// removes the selected bays. Every change is a bay override (or the entrance
// column) on the component: one undo step, saved with the scene.
class SceneBuildingTool
{
public:
    struct Result
    {
        bool consumedClick = false;  // the gizmo must not see this click
        bool editActive = false;     // the scene changed this frame (undo step)
    };

    // The building a selection belongs to: the selected object's
    // BuildingAssembly, or the one above a runtime draw object under it.
    static Engine::Components::BuildingAssembly* TargetBuilding(Engine::Core::Object* selected);

    bool IsActive(Engine::Core::Object* selected) const { return m_enabled && TargetBuilding(selected); }
    void SetEnabled(bool enabled);

    Result Update(IEditorUi& ui, Engine::Scene::Scene& scene, Engine::Core::Object* selected,
        const EditorUiViewportInput& input, bool allowEdit);

    // Delete in the Scene View while bays are selected: removes them. False
    // otherwise (the ordinary delete runs).
    bool DeleteSelectedBays(Engine::Core::Object* selected);

private:
    enum class Scope { Bay, Column, Floor, Face };
    struct Key
    {
        int face = 0, column = 0, floor = 0;
        bool operator==(const Key& other) const
        {
            return face == other.face && column == other.column && floor == other.floor;
        }
    };
    bool Apply(Engine::Components::BuildingAssembly& building, const std::string* module);

    bool m_enabled = false;
    Engine::Scene::Scene::ObjectId m_building = 0;
    bool m_hasSelection = false;
    Key m_selected;
    Scope m_scope = Scope::Bay;
};
}
