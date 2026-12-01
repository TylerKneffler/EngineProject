#pragma once

#include "Core/Scene/Scene.h"
#include <glm/glm.hpp>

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
// holds the snapped point.
bool SnapEnd(Engine::Scene::Scene& scene, const SplinePath& path, glm::dvec3& position);
}
