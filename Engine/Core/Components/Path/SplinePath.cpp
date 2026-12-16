#include "Core/Components/Path/SplinePath.h"

#include "Core/Components/Path/SplineGround.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Inspection/IInspectorUi.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

namespace
{
float ClampPathTime(float value, bool closed)
{
    if (!closed)
        return std::clamp(value, 0.f, 1.f);
    value = std::fmod(value, 1.f);
    return value < 0.f ? value + 1.f : value;
}

void HashBytes(uint64_t& hash, const void* source, size_t byteCount)
{
    const auto* bytes = static_cast<const unsigned char*>(source);
    for (size_t index = 0; index < byteCount; ++index)
    {
        hash ^= bytes[index];
        hash *= 1099511628211ull;
    }
}
}

SplinePath::SplinePath()
{
    SetTypeName(COMPONENT_TYPE_NAME(SplinePath));
    RegisterField("interpolation", interpolation);
    RegisterField("closed", closed);
    RegisterField("tension", tension);
    RegisterField("arcLengthSamplesPerSegment", arcLengthSamplesPerSegment);
    RegisterField("includeDisabledPoints", includeDisabledPoints);
    RegisterField("groundObjectName", groundObjectName, "Ground");
    RegisterField("groundOffset", groundOffset, "Ground");
    RegisterField("followGroundWindow", followGroundWindow, "Ground");
    RegisterField("followGroundHighest", followGroundHighest, "Ground");
    RegisterField("followGroundOnTerrainEdit", followGroundOnTerrainEdit, "Ground");
    RegisterField("resampleSpacing", resampleSpacing, "Resample");
    RegisterField("resampleTolerance", resampleTolerance, "Resample");
    RegisterFieldTooltip("groundObjectName", "Object with the Terrain Manager the points sit on. Empty: the scene's first.");
    RegisterFieldTooltip("groundOffset", "Metres above the ground for points drawn or dragged in the Scene View and for Follow ground (0 trails, 1.7 walks, 30-60 flights).");
    RegisterFieldTooltip("followGroundWindow", "Follow ground: metres along the path each point's height looks at (0: the ground under the point).");
    RegisterFieldTooltip("followGroundHighest", "Follow ground: the highest ground within the window (eased), instead of the mean. Flights clear ridges this way.");
    RegisterFieldTooltip("followGroundOnTerrainEdit", "Run Follow ground again in the editor whenever the ground changes.");
    RegisterFieldTooltip("resampleSpacing", "Resample points: metres between the new control points.");
    RegisterFieldTooltip("resampleTolerance", "Resample points: drop points while the shape stays within this many metres (0 keeps every evenly spaced point).");
}

std::vector<glm::vec3> SplinePath::SampleCurve(size_t samples) const
{
    const std::vector<glm::vec3> points = CollectPoints();
    std::vector<glm::vec3> curve;
    if (points.empty()) return curve;
    EnsureArcLengthCache(points, closed);
    samples = std::max<size_t>(samples, 1);
    curve.reserve(samples + 1);
    for (size_t i = 0; i <= samples; ++i)
        curve.push_back(EvaluateRaw(points,
            DistanceToParameter(static_cast<float>(i) / static_cast<float>(samples)), closed));
    return curve;
}

std::vector<Engine::Core::Object*> SplinePath::GetControlPointObjects() const
{
    std::vector<Engine::Core::Object*> points;
    if (!Owner) return points;
    for (Engine::Core::Object* child : Owner->Children)
        if (child && !child->runtimeOnly && (includeDisabledPoints || child->IsEnabledInHierarchy()))
            points.push_back(child);
    return points;
}

void SplinePath::SetPointWorldPosition(Engine::Core::Object& point, const glm::dvec3& worldPosition)
{
    const glm::dmat4 parentWorld = point.Parent ? point.Parent->transform.GetWorldMatrixD() : glm::dmat4(1.0);
    point.transform.position = glm::dvec3(glm::inverse(parentWorld) * glm::dvec4(worldPosition, 1.0));
}

size_t SplinePath::FollowGround()
{
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    if (!scene) return 0;
    const auto ground = Engine::Path::SceneGround(*scene, groundObjectName);
    return ground ? FollowGround(ground) : 0;
}

size_t SplinePath::FollowGround(const std::function<std::optional<double>(double, double)>& ground)
{
    const auto objects = GetControlPointObjects();
    std::vector<glm::dvec3> points;
    points.reserve(objects.size());
    for (const auto* object : objects) points.push_back(object->transform.GetWorldPositionD());
    Engine::Path::FollowGroundSettings settings;
    settings.offset = groundOffset;
    settings.window = std::max(followGroundWindow, 0.f);
    settings.highest = followGroundHighest;
    const auto heights = Engine::Path::FollowGroundHeights(points, closed, settings, ground);
    size_t moved = 0;
    for (size_t i = 0; i < objects.size(); ++i)
    {
        // Leave points within a millimetre alone, so a re-run on an
        // unchanged ground changes nothing in the scene.
        if (!heights[i] || std::abs(*heights[i] - points[i].y) < 1e-3) continue;
        SetPointWorldPosition(*objects[i], {points[i].x, *heights[i], points[i].z});
        ++moved;
    }
    return moved;
}

Engine::Core::Object* SplinePath::InsertControlPoint(size_t index, const glm::dvec3& worldPosition)
{
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    if (!scene) return nullptr;
    const auto objects = GetControlPointObjects();
    Engine::Core::Object* point = scene->AddObject("Point " + std::to_string(objects.size() + 1u));
    scene->SetParentLocal(point, Owner);
    if (index < objects.size())
        scene->MoveObject(point, objects[index], Engine::Scene::Scene::ObjectPlacement::Before);
    SetPointWorldPosition(*point, worldPosition);
    return point;
}

size_t SplinePath::NearestInsertIndex(const glm::dvec3& worldPosition) const
{
    const auto points = GetControlPointObjects();
    size_t index = points.size();
    if (points.size() < 2) return index;
    const size_t segments = closed ? points.size() : points.size() - 1;
    double best = std::numeric_limits<double>::infinity();
    for (size_t i = 0; i < segments; ++i)
    {
        const glm::dvec3 a = points[i]->transform.GetWorldPositionD();
        const glm::dvec3 b = points[(i + 1) % points.size()]->transform.GetWorldPositionD();
        const glm::dvec2 p(worldPosition.x, worldPosition.z), from(a.x, a.z), ab(b.x - a.x, b.z - a.z);
        const double lengthSquared = glm::dot(ab, ab);
        const double t = lengthSquared > 0.0 ? std::clamp(glm::dot(p - from, ab) / lengthSquared, 0.0, 1.0) : 0.0;
        const double distance = glm::length(p - (from + ab * t));
        if (distance < best) { best = distance; index = i + 1; }
    }
    return index;
}

bool SplinePath::ResamplePoints()
{
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    const auto objects = GetControlPointObjects();
    if (!scene || objects.size() < 2) return false;
    const float length = GetLength();
    if (!std::isfinite(length) || length <= 1e-3f) return false;
    // The current curve, densely: about 8 samples per new spacing, at least
    // the arc-length samples the path already keeps.
    const double spacing = std::max(static_cast<double>(resampleSpacing), .25);
    const size_t steps = std::clamp<size_t>(static_cast<size_t>(std::ceil(length / (spacing / 8.0))),
        objects.size() * 8u, 1u << 20);
    std::vector<glm::dvec3> curve;
    curve.reserve(steps + 1);
    for (const glm::vec3& sample : SampleCurve(steps)) curve.push_back(glm::dvec3(sample));
    if (closed) curve.pop_back(); // the loop's end is its start
    const auto points = Engine::Path::ResamplePolyline(curve, closed, spacing,
        std::max(static_cast<double>(resampleTolerance), 0.0));
    if (points.size() < 2) return false;

    // Reuse the point objects in order, add or remove the rest. Points named
    // "Point N" are renumbered.
    std::vector<Engine::Core::Object*> kept(objects.begin(),
        objects.begin() + static_cast<std::ptrdiff_t>(std::min(objects.size(), points.size())));
    for (size_t i = kept.size(); i < points.size(); ++i)
    {
        Engine::Core::Object* point = scene->AddObject("Point");
        scene->SetParentLocal(point, Owner);
        if (!kept.empty())
            scene->MoveObject(point, kept.back(), Engine::Scene::Scene::ObjectPlacement::After);
        kept.push_back(point);
    }
    for (size_t i = points.size(); i < objects.size(); ++i) scene->RemoveObject(objects[i]);
    for (size_t i = 0; i < kept.size(); ++i)
    {
        SetPointWorldPosition(*kept[i], points[i]);
        if (kept[i]->name == "Point" || kept[i]->name.rfind("Point ", 0) == 0)
            kept[i]->name = "Point " + std::to_string(i + 1);
    }
    return true;
}

std::vector<glm::vec3> SplinePath::CollectPoints() const
{
    std::vector<glm::vec3> points;
    if (!Owner)
        return points;
    points.reserve(Owner->Children.size());
    for (const Engine::Core::Object* child : Owner->Children)
    {
        if (child && !child->runtimeOnly && (includeDisabledPoints || child->IsEnabledInHierarchy()))
            points.push_back(child->transform.GetWorldPosition());
    }
    return points;
}

uint64_t SplinePath::BuildPointSignature(bool useClosed) const
{
    uint64_t hash = 1469598103934665603ull;
    HashBytes(hash, &interpolation, sizeof(interpolation));
    HashBytes(hash, &useClosed, sizeof(useClosed));
    HashBytes(hash, &tension, sizeof(tension));
    HashBytes(hash, &arcLengthSamplesPerSegment,
        sizeof(arcLengthSamplesPerSegment));
    HashBytes(hash, &includeDisabledPoints, sizeof(includeDisabledPoints));
    if (!Owner)
        return hash;
    for (const Engine::Core::Object* child : Owner->Children)
    {
        if (!child || child->runtimeOnly || (!includeDisabledPoints && !child->IsEnabledInHierarchy()))
            continue;
        const uint64_t revision = child->transform.GetWorldRevision();
        HashBytes(hash, &revision, sizeof(revision));
        const auto address = reinterpret_cast<uintptr_t>(child);
        HashBytes(hash, &address, sizeof(address));
    }
    return hash;
}

glm::vec3 SplinePath::EvaluateRaw(const std::vector<glm::vec3>& points,
    float parameter, bool useClosed) const
{
    if (points.empty())
        return Owner ? Owner->transform.GetWorldPosition() : glm::vec3(0.f);
    if (points.size() == 1u)
        return points.front();

    parameter = ClampPathTime(parameter, useClosed);
    const size_t segmentCount = useClosed ? points.size() : points.size() - 1u;
    const float scaled = parameter * static_cast<float>(segmentCount);
    const size_t segment = std::min(static_cast<size_t>(scaled),
        segmentCount - 1u);
    const float local = std::clamp(scaled - static_cast<float>(segment),
        0.f, 1.f);
    const size_t first = segment;
    const size_t second = (segment + 1u) % points.size();
    if (interpolation == static_cast<int>(Interpolation::Linear))
        return glm::mix(points[first], points[second], local);

    const glm::vec3 p1 = points[first];
    const glm::vec3 p2 = points[second];
    const glm::vec3 p0 = first > 0u ? points[first - 1u]
        : (useClosed ? points.back() : p1 - (p2 - p1));
    const size_t afterSecond = second + 1u;
    const glm::vec3 p3 = afterSecond < points.size() ? points[afterSecond]
        : (useClosed ? points[afterSecond % points.size()] : p2 + (p2 - p1));
    const float tangentScale = 0.5f * (1.f - std::clamp(tension, 0.f, 1.f));
    const glm::vec3 m1 = tangentScale * (p2 - p0);
    const glm::vec3 m2 = tangentScale * (p3 - p1);
    const float t2 = local * local;
    const float t3 = t2 * local;
    return (2.f * t3 - 3.f * t2 + 1.f) * p1 +
        (t3 - 2.f * t2 + local) * m1 +
        (-2.f * t3 + 3.f * t2) * p2 + (t3 - t2) * m2;
}

glm::vec3 SplinePath::EvaluateRawTangent(
    const std::vector<glm::vec3>& points, float parameter,
    bool useClosed) const
{
    if (points.size() < 2u)
        return { 0.f, 0.f, 1.f };
    const float epsilon = 1.f / static_cast<float>(
        std::max<size_t>(256u, points.size() * 64u));
    const float before = useClosed ? parameter - epsilon
        : std::max(0.f, parameter - epsilon);
    const float after = useClosed ? parameter + epsilon
        : std::min(1.f, parameter + epsilon);
    const glm::vec3 tangent = EvaluateRaw(points, after, useClosed) -
        EvaluateRaw(points, before, useClosed);
    const float length = glm::length(tangent);
    return length > 0.000001f ? tangent / length : glm::vec3(0.f, 0.f, 1.f);
}

void SplinePath::EnsureArcLengthCache(
    const std::vector<glm::vec3>& points, bool useClosed) const
{
    const uint64_t signature = BuildPointSignature(useClosed);
    if (signature == m_cachedSignature && !m_arcSamples.empty())
        return;
    m_cachedSignature = signature;
    m_arcSamples.clear();
    m_cachedLength = 0.f;
    if (points.size() < 2u)
    {
        m_arcSamples.push_back({ 0.f, 0.f });
        return;
    }
    const size_t segmentCount = useClosed ? points.size() : points.size() - 1u;
    const size_t sampleCount = segmentCount * static_cast<size_t>(
        std::clamp(arcLengthSamplesPerSegment, 4, 128));
    m_arcSamples.reserve(sampleCount + 1u);
    glm::vec3 previous = EvaluateRaw(points, 0.f, useClosed);
    m_arcSamples.push_back({ 0.f, 0.f });
    for (size_t index = 1; index <= sampleCount; ++index)
    {
        const float parameter = static_cast<float>(index) /
            static_cast<float>(sampleCount);
        // A closed curve evaluates 1 as 0, which is exactly the final closing
        // sample needed for complete length and seam continuity.
        const glm::vec3 position = EvaluateRaw(points, parameter, useClosed);
        m_cachedLength += glm::length(position - previous);
        m_arcSamples.push_back({ parameter, m_cachedLength });
        previous = position;
    }
}

float SplinePath::DistanceToParameter(float normalizedDistance) const
{
    if (m_arcSamples.size() < 2u || m_cachedLength <= 0.000001f)
        return std::clamp(normalizedDistance, 0.f, 1.f);
    const float target = std::clamp(normalizedDistance, 0.f, 1.f) *
        m_cachedLength;
    const auto found = std::lower_bound(m_arcSamples.begin(),
        m_arcSamples.end(), target,
        [](const ArcSample& sample, float distance)
        {
            return sample.distance < distance;
        });
    if (found == m_arcSamples.begin())
        return found->parameter;
    if (found == m_arcSamples.end())
        return 1.f;
    const ArcSample& next = *found;
    const ArcSample& previous = *(found - 1);
    const float span = next.distance - previous.distance;
    const float amount = span > 0.000001f
        ? (target - previous.distance) / span : 0.f;
    return glm::mix(previous.parameter, next.parameter, amount);
}

glm::vec3 SplinePath::EvaluatePosition(float normalizedTime,
    bool constantSpeed, bool forceClosed) const
{
    const std::vector<glm::vec3> points = CollectPoints();
    const bool useClosed = closed || forceClosed;
    EnsureArcLengthCache(points, useClosed);
    float parameter = ClampPathTime(normalizedTime, useClosed);
    if (constantSpeed)
        parameter = DistanceToParameter(parameter);
    return EvaluateRaw(points, parameter, useClosed);
}

glm::vec3 SplinePath::EvaluateTangent(float normalizedTime,
    bool constantSpeed, bool forceClosed) const
{
    const std::vector<glm::vec3> points = CollectPoints();
    const bool useClosed = closed || forceClosed;
    EnsureArcLengthCache(points, useClosed);
    float parameter = ClampPathTime(normalizedTime, useClosed);
    if (constantSpeed)
        parameter = DistanceToParameter(parameter);
    return EvaluateRawTangent(points, parameter, useClosed);
}

float SplinePath::GetLength(bool forceClosed) const
{
    const std::vector<glm::vec3> points = CollectPoints();
    EnsureArcLengthCache(points, closed || forceClosed);
    return m_cachedLength;
}

size_t SplinePath::GetControlPointCount() const
{
    return CollectPoints().size();
}

std::vector<Engine::Core::Component::Action> SplinePath::GetActions()
{
    const std::string noScene = Owner && Owner->GetScene() ? "" : "The object is not in a scene";
    return {
        { "Add Control Point", "Add a point 2 m after the last one", [this]
        {
            glm::dvec3 next(0.0);
            for (const auto* child : Owner->Children)
                if (child && !child->runtimeOnly)
                    next=child->transform.position+glm::dvec3(0.0,0.0,2.0);
            Engine::Core::Object* point = Owner->GetScene()->AddObject(
                "Point " + std::to_string(GetControlPointCount() + 1u));
            Owner->GetScene()->SetParentLocal(point, Owner);
            point->transform.position=next;
            return ActionResult{ true, false, "Added " + point->name };
        }, noScene },
        { "Follow Ground", "Put the control points on the ground below them (Ground settings)", [this]
        {
            const size_t moved = FollowGround();
            return ActionResult{ moved > 0, false, moved ? "Moved " + std::to_string(moved) + " points"
                : "No point moved: there is no ground below them, or they are on it already" };
        }, noScene },
        { "Resample Points", "Replace the points with evenly spaced ones (Resample settings)", [this]
        {
            const size_t before = GetControlPointCount();
            const bool changed = ResamplePoints();
            return ActionResult{ changed, !changed, changed ? std::to_string(before) + " points became " +
                std::to_string(GetControlPointCount()) : "Nothing to resample: the path needs two or more points" };
        }, noScene } };
}

bool SplinePath::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    bool changed = false;
    static const char* interpolationNames[] = { "Linear", "Catmull-Rom" };
    changed = ui.Combo("Interpolation", &interpolation,
        interpolationNames, 2) || changed;
    changed = ui.Checkbox("Closed Loop", &closed) || changed;
    if (interpolation == static_cast<int>(Interpolation::CatmullRom))
        changed = ui.SliderFloat("Tension", &tension, 0.f, 1.f) || changed;
    changed = ui.SliderInt("Arc Samples / Segment",
        &arcLengthSamplesPerSegment, 4, 128) || changed;
    changed = ui.Checkbox("Include Disabled Points",
        &includeDisabledPoints) || changed;
    changed = DrawAction(ui, "Add Control Point") || changed;
    char summary[96]{};
    std::snprintf(summary, sizeof(summary), "%zu points, %.2f units",
        GetControlPointCount(), GetLength());
    ui.ValueLabel("Path", summary);
    ui.DisabledLabel("Direct children define control-point order.");

    if (ui.PropertyGroupHeader("Ground"))
    {
        char groundName[128]{};
        std::snprintf(groundName, sizeof(groundName), "%s", groundObjectName.c_str());
        if (ui.InputText("Ground Object", groundName, sizeof(groundName)))
        {
            groundObjectName = groundName;
            changed = true;
        }
        ui.Tooltip("Object with the Terrain Manager the points sit on. Empty: the scene's first.");
        changed = ui.DragFloat("Ground Offset", &groundOffset, .05f, -100.f, 1000.f) || changed;
        ui.Tooltip("Metres above the ground for points drawn or dragged in the Scene View "
            "(path tool: P) and for Follow ground. 0 trails, 1.7 walks, 30-60 flights.");
        changed = ui.DragFloat("Follow Window (m)", &followGroundWindow, 1.f, 0.f, 5000.f) || changed;
        ui.Tooltip("Metres along the path each point's height looks at (0: the ground under the point).");
        changed = ui.Checkbox("Highest Ground In Window", &followGroundHighest) || changed;
        ui.Tooltip("The highest ground within the window, eased, instead of the mean ground. "
            "Flights clear ridges this way.");
        changed = ui.Checkbox("Follow On Terrain Edit", &followGroundOnTerrainEdit) || changed;
        ui.Tooltip("Run Follow ground again in the editor whenever the ground changes.");
        changed = DrawAction(ui, "Follow Ground") || changed;
    }
    if (ui.PropertyGroupHeader("Resample"))
    {
        changed = ui.DragFloat("Spacing (m)", &resampleSpacing, .1f, .25f, 1000.f) || changed;
        ui.Tooltip("Metres between the new control points.");
        changed = ui.DragFloat("Simplify Tolerance (m)", &resampleTolerance, .01f, 0.f, 100.f) || changed;
        ui.Tooltip("Drop points while the shape stays within this many metres (0 keeps every evenly spaced point).");
        changed = DrawAction(ui, "Resample Points") || changed;
    }
    return changed;
}
