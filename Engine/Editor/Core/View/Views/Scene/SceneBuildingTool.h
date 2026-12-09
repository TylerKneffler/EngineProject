#pragma once

#include "Core/Scene/Scene.h"
#include "SceneBuildingOutline.h"

#include <string>
#include <vector>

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
// kit's, lays overlays over it (fire escape, awning, sign board, scaffolding,
// wall lamp: the kit's overlay choices), and on the front's ground floor puts
// the entrance there; the entrance can also be dragged along the ground floor.
// Bays hidden behind other objects are not picked. Delete removes the
// selected bays. Every change is a bay override (or the entrance
// column) on the component: one undo step, saved with the scene.
// O switches to the outline mode (SceneBuildingOutline): the tiers' points and
// edges, edge kinds, floors and tiers.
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
    // The bays the selection covers (its scope), from the kit's layout (removed bays included).
    std::vector<Key> SelectedBays(const Engine::Components::BuildingAssembly& building) const;
    bool Apply(Engine::Components::BuildingAssembly& building, const std::string* module);

    bool m_enabled = false;
    bool m_outlineMode = false;
    SceneBuildingOutline m_outline;
    Engine::Scene::Scene::ObjectId m_building = 0;
    bool m_hasSelection = false;
    Key m_selected;
    Scope m_scope = Scope::Bay;
    bool m_draggingEntrance = false;
    bool m_entranceMoved = false;   // the drag has moved it (an undo step)
};
}
