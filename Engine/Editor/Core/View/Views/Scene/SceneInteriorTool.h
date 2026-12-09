#pragma once

#include "Core/Scene/Scene.h"

#include <glm/glm.hpp>

#include <string>

namespace Engine::Core { class Object; }
namespace Engine::Components { class BuildingAssembly; }

namespace Engine::Editor
{
class IEditorUi;
struct EditorUiViewportInput;

// Scene View interior tool (.md/buildings_notes.md "Floor kits"): edits a Modular
// interior's laid pieces where they stand. Active while a building with the Modular
// interior is selected and the tool is on (the viewport's "Edit interior" button or I;
// Esc ends). One floor at a time (PageUp, PageDown or the palette's arrows) is drawn as
// an x-ray plan over the building: partitions and doors as lines, props as their
// footprints. Hover a piece to highlight it, click to select it; drag a prop to move it,
// R turns the selection a quarter. The palette at the viewport's right removes the
// selected piece or resets it to the kit's, replaces a prop with another of the floor
// kits', sets the selected room's type (the kit's draw, a type of the kit, or empty)
// and places props (the next click on the floor puts one there). Delete removes the
// selected piece. Every change is an interior edit on the component (roomTypes,
// pieceEdits, addedProps): one undo step, saved with the scene.
class SceneInteriorTool
{
public:
    struct Result
    {
        bool consumedClick = false;  // the gizmo must not see this click
        bool editActive = false;     // the scene changed this frame (undo step)
    };

    // The selection's building when its interior is Modular.
    static Engine::Components::BuildingAssembly* TargetBuilding(Engine::Core::Object* selected);

    bool IsActive(Engine::Core::Object* selected) const { return m_enabled && TargetBuilding(selected); }
    bool IsEnabled() const { return m_enabled; }
    void SetEnabled(bool enabled);

    Result Update(IEditorUi& ui, Engine::Scene::Scene& scene, Engine::Core::Object* selected,
        const EditorUiViewportInput& input, bool allowEdit);

    // Delete in the Scene View while a piece is selected: removes it. False otherwise.
    bool DeleteSelected(Engine::Core::Object* selected);

private:
    struct Key
    {
        int room = 0, piece = -1;   // piece -2 - i: added prop i (room -1)
        bool operator==(const Key& other) const { return room == other.room && piece == other.piece; }
    };
    bool Remove(Engine::Components::BuildingAssembly& building);

    bool m_enabled = false;
    Engine::Scene::Scene::ObjectId m_building = 0;
    int m_floor = 0;
    bool m_hasSelection = false;
    Key m_selected;
    int m_room = -1;              // the selected room (its type in the palette), -1: none
    std::string m_placing;        // a prop to put at the next click ("": not placing)
    bool m_dragging = false;
    bool m_dragMoved = false;     // the drag has moved it (an undo step)
    glm::vec2 m_grab{0.f};        // the prop's centre minus the grab point (building frame x, z)
    glm::vec2 m_press{0.f};       // where the click was (screen): a drag starts past a few pixels
};
}
