#pragma once

#include "Core/Scene/Scene.h"

#include <string>

namespace Engine::Core { class Object; }
namespace Engine::Components { class RoadKit; }

namespace Engine::Editor
{
class IEditorUi;
struct EditorUiViewportInput;

// Scene View road kit tool: edits a selected road's RoadKit where it stands.
// Active while a road with a kit is selected and the tool is on (the
// viewport's "Edit road kit" button or K; Esc ends). Every placed item shows
// as a marker (items white, rows' blue, junction rules' orange) and every
// section as a band along its side past the curb (red), every parking
// stretch as one along its parking lane (blue), with handles at their ends.
// Drag an item along the road (it changes side when the mouse crosses the
// road) or a band's end; click a marker to select it, Delete removes it. The
// palette at the right places a kit item where the road is clicked next, or
// starts a no-sidewalk section or a parking stretch (stalls marked on the
// parking lane) dragged out along the road. Every change is one undo step
// (the component's settings).
class SceneRoadKitTool
{
public:
    struct Result
    {
        bool consumedClick = false;
        bool editActive = false;
    };
    static Engine::Components::RoadKit* TargetKit(Engine::Core::Object* selected);
    bool IsActive(Engine::Core::Object* selected) const { return m_enabled && TargetKit(selected); }
    void SetEnabled(bool enabled);
    Result Update(IEditorUi& ui, Engine::Scene::Scene& scene, Engine::Core::Object* selected,
        const EditorUiViewportInput& input, bool allowEdit);
    // Delete while an item, section or parking stretch is selected: removes it (not the road).
    bool DeleteSelected(Engine::Core::Object* selected);

private:
    enum class Drag { None, Item, SectionFrom, SectionTo, NewSection };
    bool m_enabled = false;
    Engine::Scene::Scene::ObjectId m_road = 0;
    int m_selectedItem = -1, m_selectedSection = -1;
    bool m_selectedParking = false;   // m_selectedSection indexes the kit's parking, not its sections
    Drag m_drag = Drag::None;
    float m_dragStart = 0.f;
    bool m_dragMoved = false;
    std::string m_placing;   // a kit item to place at the next click ("": none)
    bool m_sectionMode = false;
    bool m_parkingMode = false;
};
}
