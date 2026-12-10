#pragma once

#include "Core/Scene/Scene.h"
#include <glm/glm.hpp>
#include "SceneRoadTool.h"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

class SplinePath;
namespace Engine::Core { class Object; }

namespace Engine::Editor
{
class IEditorUi;
struct EditorUiViewportInput;

// Scene View path tool (todo.md landscape demo step 7): draws a SplinePath's
// points on the ground. Active while a path or one of its points is selected
// and the tool is switched on (the viewport's "Edit path" button or P):
// click the ground to append a point, Ctrl-click to insert one into the
// nearest segment, drag a point along the ground, Delete removes the
// selected point. Points sit SplinePath::groundOffset above the ground.
// A road's (SceneRoadTool.h) first and last points snap to another road's
// end or centre line, so roads join; a ring shows where a click would snap.
// Dragging a road's point carries the other roads' ends joined to it: those
// on the point move with it, those ending on the road (T) follow its curve.
// Dropping a road's end on another road's end makes them one road (same
// lanes; RoadTool::JoinRoads): two T roads across a street become one road
// crossing it, a 4-way junction.
// Heights (bridge decks, Road::decks): Shift-drag a point to raise or lower
// it; a point standing above the ground (a deck's) keeps its height while
// dragged along.
// Every edit is reported as a scene edit (one undo step per click or drag).
class SceneSplineTool
{
public:
    struct Result
    {
        bool consumedClick = false;  // the gizmo must not see this click
        bool editActive = false;     // the scene changed this frame (undo step)
        Engine::Core::Object* select = nullptr;  // a point to select
        Engine::Core::Object* created = nullptr; // a new point (select it too)
    };

    // The path a selection belongs to: the selected object's SplinePath, or
    // its parent's (a point is selected; returned in `point`).
    static SplinePath* TargetPath(Engine::Core::Object* selected, Engine::Core::Object** point = nullptr);

    // True while the tool edits points: the Scene View hides its gizmo.
    bool IsActive(Engine::Core::Object* selected) const { return m_enabled && TargetPath(selected); }
    // Switches the tool on or off (a new road starts with it on).
    void SetEnabled(bool enabled) { m_enabled = enabled; m_dragPoint = 0; }

    // Each Scene View frame in Object mode: the toggle button, the path
    // overlay and the point edits.
    Result Update(IEditorUi& ui, Engine::Scene::Scene& scene, Engine::Core::Object* selected,
        const EditorUiViewportInput& input, bool allowEdit);

    // Delete in the Scene View while the tool is active and a point is
    // selected: removes it and selects its neighbour. False otherwise (the
    // ordinary delete runs). select is called before the point goes.
    template<typename Select>
    bool DeleteSelectedPoint(Engine::Scene::Scene& scene, Engine::Core::Object* selected, Select&& select)
    {
        Engine::Core::Object* next = nullptr;
        Engine::Core::Object* point = PointToDelete(selected, next);
        if (!point) return false;
        m_dragPoint = 0;
        select(next);
        scene.RemoveObject(point);
        return true;
    }

    // Paths with followGroundOnTerrainEdit follow the ground again when it
    // changed (editor only). True when a point moved.
    bool FollowGroundOnTerrainEdits(Engine::Scene::Scene& scene);

private:
    Engine::Core::Object* PointToDelete(Engine::Core::Object* selected, Engine::Core::Object*& next) const;

    bool m_enabled = false;
    Engine::Scene::Scene::ObjectId m_dragPoint = 0;
    // Other roads' ends moving with the dragged point (RoadTool::FindAttachments).
    std::vector<RoadTool::Attachment> m_attachments;
    std::vector<const Engine::Core::Object*> m_attachedRoads;
    // The drag's start: the point's height and the mouse's y (Shift-drag
    // moves it up and down), and whether it stood above the ground (it keeps
    // its height while dragged along).
    double m_dragHeight = 0.0;
    float m_dragMouseY = 0.f;
    bool m_dragRaised = false;
    bool m_dragVertical = false;
    // A short note in the viewport (roads joined, or why not), for a few seconds.
    std::string m_message;
    int m_messageFrames = 0;
    // Ground revision each followed path last saw.
    std::unordered_map<const SplinePath*, uint64_t> m_groundRevisions;
};
}
