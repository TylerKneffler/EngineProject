#include "Core/Components/Path/SplineGround.h"

#include "Core/Components/Terrain/Terrain.h"
#include "Core/Components/Terrain/Volume/TerrainField.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace Engine::Path
{
namespace
{
struct GroundSample
{
    double distance = 0.0; // along the path (x, z), from the first point
    double height = 0.0;
};

double HorizontalDistance(const glm::dvec3& a, const glm::dvec3& b)
{
    return std::hypot(b.x - a.x, b.z - a.z);
}

double DistanceToSegment(const glm::dvec3& point, const glm::dvec3& a, const glm::dvec3& b)
{
    const glm::dvec3 ab = b - a;
    const double lengthSquared = glm::dot(ab, ab);
    const double t = lengthSquared > 0.0
        ? std::clamp(glm::dot(point - a, ab) / lengthSquared, 0.0, 1.0) : 0.0;
    return glm::length(point - (a + ab * t));
}

// Douglas-Peucker over [first, last] without recursion (long paths).
void Simplify(const std::vector<glm::dvec3>& points, size_t first, size_t last, double tolerance,
    std::vector<bool>& keep)
{
    std::vector<std::pair<size_t, size_t>> spans{{first, last}};
    while (!spans.empty())
    {
        const auto [a, b] = spans.back();
        spans.pop_back();
        if (b <= a + 1) continue;
        double worst = -1.0;
        size_t worstIndex = a;
        for (size_t i = a + 1; i < b; ++i)
        {
            const double distance = DistanceToSegment(points[i], points[a], points[b]);
            if (distance > worst) { worst = distance; worstIndex = i; }
        }
        if (worst <= tolerance) continue;
        keep[worstIndex] = true;
        spans.push_back({a, worstIndex});
        spans.push_back({worstIndex, b});
    }
}
}

std::vector<std::optional<double>> FollowGroundHeights(const std::vector<glm::dvec3>& points,
    bool closed, const FollowGroundSettings& settings, const GroundFunction& ground)
{
    std::vector<std::optional<double>> result(points.size());
    if (points.empty() || !ground) return result;
    const size_t count = points.size();
    const bool loop = closed && count > 2;
    std::vector<std::optional<double>> atPoint(count);
    for (size_t i = 0; i < count; ++i) atPoint[i] = ground(points[i].x, points[i].z);
    const double window = std::max(settings.window, 0.0);
    if (window <= 0.0)
    {
        for (size_t i = 0; i < count; ++i)
            if (atPoint[i]) result[i] = *atPoint[i] + settings.offset;
        return result;
    }

    // Ground along the path: each point, then every `step` metres to the next.
    const double step = std::clamp(window / 16.0, .5, 10.0);
    std::vector<double> pointDistance(count, 0.0);
    std::vector<GroundSample> samples;
    double travelled = 0.0;
    const size_t segments = loop ? count : count - 1;
    for (size_t i = 0; i < count; ++i)
    {
        pointDistance[i] = travelled;
        if (atPoint[i]) samples.push_back({travelled, *atPoint[i]});
        if (i >= segments) break;
        const glm::dvec3& a = points[i];
        const glm::dvec3& b = points[(i + 1) % count];
        const double length = HorizontalDistance(a, b);
        const int steps = static_cast<int>(std::ceil(length / step));
        for (int s = 1; s < steps; ++s)
        {
            const double t = static_cast<double>(s) / steps;
            if (const auto height = ground(a.x + (b.x - a.x) * t, a.z + (b.z - a.z) * t))
                samples.push_back({travelled + length * t, *height});
        }
        travelled += length;
    }
    const double total = travelled; // closed: the loop's length
    // Samples within `reach` of a distance along the path (a loop wraps).
    const auto within = [&](double centre, double other, double reach)
    {
        double difference = std::abs(other - centre);
        if (loop && total > 0.0) difference = std::min(difference, total - difference);
        return difference <= reach + 1e-9;
    };

    const double half = window * .5;
    std::vector<std::optional<double>> windowed(count);
    for (size_t i = 0; i < count; ++i)
    {
        double sum = 0.0, highest = -std::numeric_limits<double>::infinity();
        size_t used = 0;
        for (const GroundSample& sample : samples)
        {
            if (!within(pointDistance[i], sample.distance, half)) continue;
            sum += sample.height;
            highest = std::max(highest, sample.height);
            ++used;
        }
        if (used) windowed[i] = settings.highest ? highest : sum / static_cast<double>(used);
    }
    for (size_t i = 0; i < count; ++i)
    {
        std::optional<double> height = windowed[i];
        if (settings.highest && height)
        {
            // Ease the highest-ground profile over the points within a
            // quarter window: each of their windows holds this point, so the
            // mean stays at or above the ground here.
            double sum = 0.0;
            size_t used = 0;
            for (size_t j = 0; j < count; ++j)
                if (windowed[j] && within(pointDistance[i], pointDistance[j], window * .25))
                {
                    sum += *windowed[j];
                    ++used;
                }
            height = sum / static_cast<double>(used);
        }
        if (!height) continue;
        if (atPoint[i]) height = std::max(*height, *atPoint[i]);
        result[i] = *height + settings.offset;
    }
    return result;
}

std::vector<glm::dvec3> ResamplePolyline(const std::vector<glm::dvec3>& curve, bool closed,
    double spacing, double tolerance)
{
    if (curve.size() < 2) return curve;
    std::vector<glm::dvec3> line = curve;
    if (closed && glm::length(line.back() - line.front()) > 1e-9) line.push_back(line.front());
    std::vector<double> distance(line.size(), 0.0);
    for (size_t i = 1; i < line.size(); ++i)
        distance[i] = distance[i - 1] + glm::length(line[i] - line[i - 1]);
    const double total = distance.back();
    if (total <= 1e-9) return {curve.front()};

    const size_t minimum = closed ? 3 : 1;
    const size_t intervals = std::max<size_t>(minimum,
        static_cast<size_t>(std::llround(total / std::max(spacing, 1e-3))));
    std::vector<glm::dvec3> even;
    even.reserve(intervals + 1);
    size_t segment = 0;
    for (size_t k = 0; k <= intervals; ++k)
    {
        const double target = total * static_cast<double>(k) / static_cast<double>(intervals);
        while (segment + 2 < line.size() && distance[segment + 1] < target) ++segment;
        const double span = distance[segment + 1] - distance[segment];
        const double t = span > 0.0 ? std::clamp((target - distance[segment]) / span, 0.0, 1.0) : 0.0;
        even.push_back(glm::mix(line[segment], line[segment + 1], t));
    }
    even.back() = line.back(); // exact end (closed: the start again)

    if (tolerance > 0.0 && even.size() > 2)
    {
        std::vector<bool> keep(even.size(), false);
        keep.front() = keep.back() = true;
        Simplify(even, 0, even.size() - 1, tolerance, keep);
        std::vector<glm::dvec3> kept;
        for (size_t i = 0; i < even.size(); ++i)
            if (keep[i]) kept.push_back(even[i]);
        even = std::move(kept);
    }
    if (closed && even.size() > 1) even.pop_back(); // the loop closes itself
    return even;
}

double DistanceToPolyline(const glm::dvec3& point, const std::vector<glm::dvec3>& line, bool closed)
{
    if (line.empty()) return std::numeric_limits<double>::infinity();
    if (line.size() == 1) return glm::length(point - line.front());
    double best = std::numeric_limits<double>::infinity();
    for (size_t i = 0; i + 1 < line.size(); ++i)
        best = std::min(best, DistanceToSegment(point, line[i], line[i + 1]));
    if (closed) best = std::min(best, DistanceToSegment(point, line.back(), line.front()));
    return best;
}

Engine::Components::TerrainManager* FindGroundManager(Engine::Scene::Scene& scene,
    const std::string& objectName)
{
    using Engine::Components::TerrainManager;
    if (!objectName.empty())
    {
        auto* object = scene.FindObjectByName(objectName);
        return object ? object->GetComponentInChildren<TerrainManager>(true) : nullptr;
    }
    for (const auto& object : scene.GetObjects())
        if (object && !object->Parent)
            if (auto* manager = object->GetComponentInChildren<TerrainManager>(true)) return manager;
    return nullptr;
}

GroundFunction SceneGround(Engine::Scene::Scene& scene, const std::string& objectName)
{
    if (auto* manager = FindGroundManager(scene, objectName))
    {
        auto field = manager->GetTerrainField();
        if (!field) return {};
        const glm::dmat4 toWorld = manager->Owner ? manager->Owner->transform.GetWorldMatrixD() : glm::dmat4(1.0);
        const glm::dmat4 toLocal = glm::inverse(toWorld);
        return [field, toWorld, toLocal](double x, double z) -> std::optional<double>
        {
            const glm::dvec4 local = toLocal * glm::dvec4(x, 0.0, z, 1.0);
            const auto surface = field->SurfaceAt(static_cast<float>(local.x), static_cast<float>(local.z));
            if (!surface) return std::nullopt;
            return (toWorld * glm::dvec4(local.x, surface->height, local.z, 1.0)).y;
        };
    }
    // Plain Terrain components: a ray straight down through each.
    std::vector<const Engine::Components::Terrain*> terrains;
    for (const auto* terrain : scene.GetComponents<Engine::Components::Terrain>())
        if (terrain && terrain->Owner && terrain->Owner->IsEnabledInHierarchy()) terrains.push_back(terrain);
    if (terrains.empty()) return {};
    return [terrains](double x, double z) -> std::optional<double>
    {
        constexpr double Top = 1.0e5;
        std::optional<double> best;
        for (const auto* terrain : terrains)
        {
            const glm::dmat4 world = terrain->Owner->transform.GetWorldMatrixD();
            const glm::dmat4 toLocal = glm::inverse(world);
            const glm::vec3 origin(toLocal * glm::dvec4(x, Top, z, 1.0));
            const glm::vec3 direction(toLocal * glm::dvec4(0.0, -1.0, 0.0, 0.0));
            float distance = 0.f;
            if (!terrain->RaycastLocal(origin, direction, distance) || distance < 0.f) continue;
            const double height = Top - static_cast<double>(distance);
            if (!best || height > *best) best = height;
        }
        return best;
    };
}

uint64_t SceneGroundRevision(Engine::Scene::Scene& scene, const std::string& objectName)
{
    auto* manager = FindGroundManager(scene, objectName);
    return manager ? manager->GetTerrainFieldRevision() : 0;
}
}
