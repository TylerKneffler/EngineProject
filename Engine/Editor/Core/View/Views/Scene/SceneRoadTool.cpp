#include "SceneRoadTool.h"

#include "Core/Assets/Scripts/Landscape/Road.h"
#include "Core/Components/Path/SplinePath.h"
#include "Core/Components/Terrain/Roads/RoadKit.h"
#include "Core/Components/Terrain/Roads/RoadProfile.h"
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

// A lanes spec as FormatRoadProfile writes it (so equal roads compare equal).
std::string Normalized(const std::string& spec)
{
    Engine::Components::RoadProfile profile;
    return spec.empty() || !Engine::Components::ParseRoadProfile(spec, profile)
        ? spec : Engine::Components::FormatRoadProfile(profile);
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

bool SnapEnd(Engine::Scene::Scene& scene, const SplinePath& path, glm::dvec3& position,
    const std::vector<const Engine::Core::Object*>* ignore)
{
    double bestEnd = std::numeric_limits<double>::infinity(), bestLine = bestEnd;
    glm::dvec3 end{}, line{};
    for (Road* road : scene.GetComponents<Road>())
    {
        if (!road || !road->Owner || road->Owner == path.Owner || !road->Owner->IsEnabledInHierarchy()) continue;
        if (ignore && std::find(ignore->begin(), ignore->end(), road->Owner) != ignore->end()) continue;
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

std::vector<Attachment> FindAttachments(Engine::Scene::Scene& scene, const SplinePath& path,
    const Engine::Core::Object& dragged)
{
    // Snapped ends copy the target's position (an end) or lie on the
    // sampled curve SnapEnd used (a T): a few centimetres covers both.
    constexpr double OnPoint = .05, OnCurve = .1;
    std::vector<Attachment> attachments;
    const auto points = path.GetControlPointObjects();
    if (points.size() < 2) return attachments;
    const glm::dvec3 at = dragged.transform.GetWorldPositionD();
    const auto curve = path.SampleCurve(std::min<size_t>(points.size() * 16u, 4096u));
    std::vector<double> arc(curve.size(), 0.0);
    for (size_t i = 1; i < curve.size(); ++i)
        arc[i] = arc[i - 1] + DistanceXZ(glm::dvec3(curve[i - 1]), glm::dvec3(curve[i]));
    const double length = curve.empty() ? 0.0 : arc.back();
    for (Road* road : scene.GetComponents<Road>())
    {
        if (!road || !road->Owner || road->Owner == path.Owner) continue;
        const auto* other = road->Owner->GetComponent<SplinePath>();
        if (!other) continue;
        const auto otherPoints = other->GetControlPointObjects();
        if (otherPoints.size() < 2) continue;
        for (auto* end : {otherPoints.front(), otherPoints.back()})
        {
            const glm::dvec3 p = end->transform.GetWorldPositionD();
            Attachment attachment;
            attachment.point = scene.GetObjectId(end);
            attachment.road = road->Owner;
            if (DistanceXZ(p, at) < OnPoint)
            {
                attachments.push_back(attachment);
                continue;
            }
            double best = OnCurve, along = -1.0;
            for (size_t i = 1; i < curve.size(); ++i)
            {
                const glm::dvec3 a(curve[i - 1]), b(curve[i]);
                const glm::dvec3 q = NearestOnSegment(p, a, b);
                const double distance = DistanceXZ(p, q);
                if (distance < best) { best = distance; along = arc[i - 1] + DistanceXZ(a, q); }
            }
            if (along >= 0.0 && length > 0.0)
            {
                attachment.onCurve = true;
                // Anchored to the end that stays (dragging the first point:
                // the last; the last: the first), else to the nearer end.
                if (&dragged == points.front()) attachment.fromStart = false;
                else if (&dragged == points.back()) attachment.fromStart = true;
                else attachment.fromStart = along <= length - along;
                attachment.metres = static_cast<float>(attachment.fromStart ? along : length - along);
                attachments.push_back(attachment);
            }
        }
    }
    return attachments;
}

EndJoin FindEndJoin(Engine::Scene::Scene& scene, const SplinePath& path, const Engine::Core::Object& endPoint,
    std::string* reason)
{
    constexpr double OnPoint = .05;
    EndJoin join;
    const auto points = path.GetControlPointObjects();
    const auto* road = path.Owner ? path.Owner->GetComponent<Road>() : nullptr;
    if (!road || points.size() < 2 || (&endPoint != points.front() && &endPoint != points.back())) return join;
    const bool ownStart = &endPoint == points.front();
    const glm::dvec3 at = endPoint.transform.GetWorldPositionD();
    for (Road* candidate : scene.GetComponents<Road>())
    {
        if (!candidate || !candidate->Owner || candidate->Owner == path.Owner) continue;
        const auto* other = candidate->Owner->GetComponent<SplinePath>();
        if (!other) continue;
        const auto otherPoints = other->GetControlPointObjects();
        if (otherPoints.size() < 2) continue;
        for (const bool otherStart : {true, false})
        {
            const auto* end = otherStart ? otherPoints.front() : otherPoints.back();
            if (DistanceXZ(end->transform.GetWorldPositionD(), at) >= OnPoint) continue;
            // Roads that differ stay two (a junction node joins them). Lanes
            // are along each road's own direction: one drawn the other way
            // (end to end, or start to start) is compared reversed.
            std::string why;
            const bool reversed = ownStart == otherStart;
            const std::string otherLanes = reversed
                ? Engine::Components::ReverseRoadSpec(candidate->endLanes.empty() ? candidate->lanes : candidate->endLanes)
                : candidate->lanes;
            const std::string otherEnd = reversed
                ? (candidate->endLanes.empty() ? std::string{} : Engine::Components::ReverseRoadSpec(candidate->lanes))
                : candidate->endLanes;
            if (Normalized(otherLanes) != Normalized(road->lanes) || Normalized(otherEnd) != Normalized(road->endLanes))
                why = "their lanes differ";
            else if (other->interpolation != path.interpolation) why = "their curves differ";
            else if (candidate->Owner->GetComponent<Engine::Components::RoadKit>()) why = "it has a road kit";
            if (!why.empty())
            {
                if (reason) *reason = "Not joined with " + candidate->Owner->name + ": " + why;
                continue;
            }
            join.other = candidate->Owner;
            join.ownStart = ownStart;
            join.otherStart = otherStart;
            if (reason) reason->clear();
            return join;
        }
    }
    return join;
}

bool JoinRoads(Engine::Scene::Scene& scene, SplinePath& path, const EndJoin& join)
{
    if (!join.other || join.other == path.Owner) return false;
    const auto* other = join.other->GetComponent<SplinePath>();
    if (!other) return false;
    // The other road's points from the shared end outward (the shared one skipped).
    std::vector<glm::dvec3> positions;
    for (const auto* point : other->GetControlPointObjects())
        positions.push_back(point->transform.GetWorldPositionD());
    if (positions.size() < 2) return false;
    if (!join.otherStart) std::reverse(positions.begin(), positions.end());
    positions.erase(positions.begin());
    if (join.ownStart)
    {
        // Before the first point: insert each further one at the front.
        for (const auto& position : positions)
            if (!path.InsertControlPoint(0, position)) return false;
    }
    else
        for (const auto& position : positions)
            if (!path.InsertControlPoint(path.GetControlPointCount(), position)) return false;
    // Its trail leaves the network now (removal may only finish later).
    if (auto* otherRoad = join.other->GetComponent<Road>()) otherRoad->Disabled();
    scene.RemoveObject(join.other);
    if (auto* road = path.Owner->GetComponent<Road>()) road->Publish();
    return true;
}

void MoveAttachments(Engine::Scene::Scene& scene, const SplinePath& path,
    const std::vector<Attachment>& attachments, const glm::dvec3& position)
{
    // The curve as it is now, by length (as FindAttachments measured it).
    std::vector<glm::vec3> curve;
    std::vector<double> arc;
    const auto pointAt = [&](const Attachment& attachment)
    {
        if (curve.empty())
        {
            curve = path.SampleCurve(std::min<size_t>(path.GetControlPointCount() * 16u, 4096u));
            arc.assign(curve.size(), 0.0);
            for (size_t i = 1; i < curve.size(); ++i)
                arc[i] = arc[i - 1] + DistanceXZ(glm::dvec3(curve[i - 1]), glm::dvec3(curve[i]));
        }
        if (curve.size() < 2) return position;
        const double length = arc.back();
        const double s = std::clamp(attachment.fromStart ? double(attachment.metres)
                                                          : length - double(attachment.metres), 0.0, length);
        const size_t i = std::clamp<size_t>(
            size_t(std::upper_bound(arc.begin(), arc.end(), s) - arc.begin()), 1, curve.size() - 1);
        const double span = arc[i] - arc[i - 1];
        const double t = span > 0.0 ? (s - arc[i - 1]) / span : 0.0;
        return glm::mix(glm::dvec3(curve[i - 1]), glm::dvec3(curve[i]), t);
    };
    for (const auto& attachment : attachments)
    {
        auto* point = scene.FindObjectById(attachment.point);
        if (!point) continue;
        const glm::dvec3 target = attachment.onCurve ? pointAt(attachment) : position;
        if (glm::length(target - point->transform.GetWorldPositionD()) > 1e-5)
            SplinePath::SetPointWorldPosition(*point, target);
    }
}
}
