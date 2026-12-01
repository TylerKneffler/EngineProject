#include "SceneRoadTool.h"

#include "Core/Assets/Scripts/Landscape/Road.h"
#include "Core/Components/Path/SplinePath.h"
#include "Core/Components/Terrain/RoadProfile.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Scene/Object.h"
#include <algorithm>
#include <limits>
#include <string>

namespace Engine::Editor::RoadTool
{
namespace
{
double DistanceXZ(const glm::dvec3& a, const glm::dvec3& b)
{
    return glm::length(glm::dvec2(a.x - b.x, a.z - b.z));
}

// The nearest point on a b to p (x and z; height interpolated).
glm::dvec3 NearestOnSegment(const glm::dvec3& p, const glm::dvec3& a, const glm::dvec3& b)
{
    const glm::dvec2 ab(b.x - a.x, b.z - a.z);
    const double lengthSquared = glm::dot(ab, ab);
    const double t = lengthSquared > 0.0
        ? std::clamp(glm::dot(glm::dvec2(p.x - a.x, p.z - a.z), ab) / lengthSquared, 0.0, 1.0) : 0.0;
    return a + (b - a) * t;
}
}

Engine::Core::Object* CreateRoad(Engine::Scene::Scene& scene)
{
    Engine::Components::TerrainManager* manager = nullptr;
    for (auto* candidate : scene.GetComponents<Engine::Components::TerrainManager>())
        if (candidate && candidate->Owner) { manager = candidate; break; }
    if (!manager) return nullptr;
    const std::string ground = manager->Owner->name;
    const size_t number = scene.GetComponents<Road>().size() + 1;
    auto* object = scene.AddObject("Road " + std::to_string(number));
    auto* path = object->AddComponent<SplinePath>();
    path->groundObjectName = ground;
    auto* road = object->AddComponent<Road>();
    road->terrainObjectName = ground;
    if (!Road::Presets().empty()) road->ApplyPreset(Road::Presets().front());
    // Registers with the manager (and its editor watcher) as a loaded road does.
    road->OnAfterDeserialize(scene.GetGraphicsProvider());
    return object;
}

bool IsRoad(const SplinePath& path)
{
    return path.Owner && path.Owner->GetComponent<Road>();
}

bool SnapEnd(Engine::Scene::Scene& scene, const SplinePath& path, glm::dvec3& position)
{
    double bestEnd = std::numeric_limits<double>::infinity(), bestLine = bestEnd;
    glm::dvec3 end{}, line{};
    for (Road* road : scene.GetComponents<Road>())
    {
        if (!road || !road->Owner || road->Owner == path.Owner || !road->Owner->IsEnabledInHierarchy()) continue;
        const auto* other = road->Owner->GetComponent<SplinePath>();
        if (!other) continue;
        const auto points = other->GetControlPointObjects();
        if (points.size() < 2) continue;
        Engine::Components::RoadProfile profile;
        const double half = Engine::Components::ParseRoadProfile(road->lanes, profile)
            ? profile.RoadbedWidth() * .5 : 3.0;
        // Far from this road's points (bounds plus its width): skip.
        glm::dvec3 low(std::numeric_limits<double>::max()), high(std::numeric_limits<double>::lowest());
        for (const auto* point : points)
        {
            const glm::dvec3 p = point->transform.GetWorldPositionD();
            low = glm::min(low, p);
            high = glm::max(high, p);
        }
        const double reach = std::max(half, 3.0) + 1.0;
        if (position.x < low.x - reach || position.x > high.x + reach ||
            position.z < low.z - reach || position.z > high.z + reach) continue;
        for (const auto* point : {points.front(), points.back()})
        {
            const glm::dvec3 p = point->transform.GetWorldPositionD();
            const double distance = DistanceXZ(position, p);
            if (distance < std::max(half, 3.0) && distance < bestEnd) { bestEnd = distance; end = p; }
        }
        const auto curve = other->SampleCurve(std::min<size_t>(points.size() * 16u, 4096u));
        for (size_t i = 1; i < curve.size(); ++i)
        {
            const glm::dvec3 p = NearestOnSegment(position, glm::dvec3(curve[i - 1]), glm::dvec3(curve[i]));
            const double distance = DistanceXZ(position, p);
            if (distance < half && distance < bestLine) { bestLine = distance; line = p; }
        }
    }
    if (bestEnd < std::numeric_limits<double>::infinity()) { position = end; return true; }
    if (bestLine < std::numeric_limits<double>::infinity()) { position = line; return true; }
    return false;
}
}
