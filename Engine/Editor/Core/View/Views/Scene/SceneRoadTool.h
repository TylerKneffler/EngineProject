#pragma once

#include "Core/Scene/Scene.h"
#include <glm/glm.hpp>
#include <vector>

class SplinePath;
namespace Engine::Core { class Object; }

// Road drawing in the Scene View (.md/todo.md "Road system" phase 5). A road
// is an ordinary object: a SplinePath and a Road script on a Terrain
// Manager's ground, so the path tool (SceneSplineTool) places and drags its
// points, the inspector edits its lanes (with presets), and the trail network
// rebuilds its junctions, paint, carve and curbs live as it changes.
namespace Engine::Editor::RoadTool
{
// Creates "Road N" with no points yet: a SplinePath on the ground of the
// scene's first Terrain Manager and a Road with the first lane preset.
// Null without a Terrain Manager.
Engine::Core::Object* CreateRoad(Engine::Scene::Scene& scene);

// Whether a path is a road's (its object has a Road script).
bool IsRoad(const SplinePath& path);

// Where a road's first or last point at `position` (world) joins another
// road: onto that road's end within its half-width (at least 3 m; the two
// continue each other), else onto its centre line within its half-width
// (the road ends on it: a T junction). True when it snapped; position then
// holds the snapped point. Roads whose objects are in `ignore` are skipped
// (the ones moving with a dragged junction).
bool SnapEnd(Engine::Scene::Scene& scene, const SplinePath& path, glm::dvec3& position,
    const std::vector<const Engine::Core::Object*>* ignore = nullptr);

// Other roads' ends joined to a road whose point is being dragged: ends on
// the dragged point (roads meeting there, a junction node) move with it;
// ends on the road's centre line (T junctions) keep their share of its
// length and follow the curve. Found when the drag starts.
struct Attachment
{
    Engine::Scene::Scene::ObjectId point = 0;   // the other road's end point
    const Engine::Core::Object* road = nullptr; // its road object
    bool onCurve = false;                       // a T end (else on the dragged point)
    float along = 0.f;                          // share of the road's length (onCurve)
};
std::vector<Attachment> FindAttachments(Engine::Scene::Scene& scene, const SplinePath& path,
    const Engine::Core::Object& dragged);
// After the dragged point moved to `position` (world): moves the attached ends.
void MoveAttachments(Engine::Scene::Scene& scene, const SplinePath& path,
    const std::vector<Attachment>& attachments, const glm::dvec3& position);
}
