#pragma once

#include "Core/Scene/Scene.h"

#include <glm/glm.hpp>

#include <functional>
#include <vector>

namespace Engine::Components { class BuildingAssembly; }

namespace Engine::Editor
{
class IEditorUi;
struct EditorUiViewportInput;

// The building tool's outline mode (O while the building tool is on; .md/buildings_notes.md
// "Putting a building together"): a building's tiers drawn on the ground and at their floor
// lines, each edge coloured by its kind (street, rear, party), its points and the middles of
// its edges as handles. Drag a point to move it; drag an edge's middle to put a point there;
// click an edge to select it and set its kind on the right; Delete removes the selected point.
// The palette sets the floors, each tier's first floor, adds a tier set back above the top
// one or removes one, and draws a tier's outline anew (click its points on the tier's floor;
// click the first point or press Enter to close it, Delete takes the last one back, Esc stops).
// A rectangle building becomes its outline at the first edit (BuildingAssembly::MakeOutline).
// The bays' overrides and overlays follow their edges when points are added or removed.
// Courts are drawn, not edited.
class SceneBuildingOutline
{
public:
    struct Result
    {
        bool consumedClick = false;
        bool editActive = false;
        bool done = false;   // Esc with nothing to cancel: the tool ends
    };

    void Reset();
    Result Update(IEditorUi& ui, Engine::Scene::Scene& scene, Engine::Components::BuildingAssembly& building,
        const EditorUiViewportInput& input, bool allowEdit, bool overUi);
    // Delete: the selected point (or the last one drawn). True when it was the outline's to handle.
    bool DeleteSelected(Engine::Components::BuildingAssembly& building);

private:
    enum class Pick { None, Point, Edge };
    // Every bay override and overlay's face mapped (-1 drops it).
    static void RemapFaces(Engine::Components::BuildingAssembly& building, const std::function<int(int)>& map);
    bool RemovePoint(Engine::Components::BuildingAssembly& building, int point);

    int m_tier = 0;
    Pick m_pick = Pick::None;
    int m_index = -1;
    bool m_dragging = false;
    bool m_dragMoved = false;
    glm::vec2 m_press{0.f};
    bool m_drawing = false;
    std::vector<glm::vec2> m_points;   // the outline being drawn (building frame x, z)
};
}
