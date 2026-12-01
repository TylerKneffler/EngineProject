#pragma once

#include <glm/glm.hpp>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace Engine::Scene { class Scene; }
namespace Engine::Components { class TerrainManager; }

// Paths drawn on the ground (todo.md landscape demo step 7): the ground under
// a path, "Follow ground" heights for its control points and an even
// resample of its curve. SplinePath runs them on its point objects; these
// are the plain algorithms, also used by tests.
namespace Engine::Path
{
// World height of the ground under world (x, z); none where there is none.
using GroundFunction = std::function<std::optional<double>(double x, double z)>;

struct FollowGroundSettings
{
    // Metres above the ground.
    double offset = 0.0;
    // Metres along the path the height looks at (0: the ground under each
    // point). Average: the mean ground within +-window/2. Highest: the
    // highest ground within +-window/2, eased by a mean over +-window/4 of
    // the points' values, so climbs start before a ridge and never dip
    // under the ground at a point.
    double window = 0.0;
    bool highest = false;
};

// New heights (world y) for the control points, in order. The ground is
// sampled along the straight lines between the points (x, z), every
// window/16 (0.5 to 10 m). A point keeps its height (none) when no ground
// lies within its window. Never below the ground at the point plus offset.
std::vector<std::optional<double>> FollowGroundHeights(const std::vector<glm::dvec3>& points,
    bool closed, const FollowGroundSettings& settings, const GroundFunction& ground);

// Points evenly spaced along a polyline (a densely sampled curve): about
// `spacing` metres apart, fitted so the last lands on the end (closed: the
// spacing divides the loop). tolerance > 0 then drops points while every
// dropped point stays within tolerance metres of the line through the kept
// ones (Douglas-Peucker; the ends of an open line are kept).
std::vector<glm::dvec3> ResamplePolyline(const std::vector<glm::dvec3>& curve, bool closed,
    double spacing, double tolerance);

// Distance from a point to a polyline (closed: with its closing segment).
double DistanceToPolyline(const glm::dvec3& point, const std::vector<glm::dvec3>& line, bool closed);

// The Terrain Manager the scene's paths sit on: the one on the named object,
// or with an empty name the scene's first.
Engine::Components::TerrainManager* FindGroundManager(Engine::Scene::Scene& scene,
    const std::string& objectName);
// The scene's ground: the Terrain Manager's terrain field (seed heights and
// volume edits; the top surface under open sky), else the scene's Terrain
// components. Use it right away: it may hold terrain cells by pointer.
GroundFunction SceneGround(Engine::Scene::Scene& scene, const std::string& objectName);
// Changes whenever the ground SceneGround reads changes (the manager's
// terrain field revision); 0 without a manager.
uint64_t SceneGroundRevision(Engine::Scene::Scene& scene, const std::string& objectName);
}
