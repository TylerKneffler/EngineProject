#include "Scripts/Controllers/PathCamera.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Path/SplinePath.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Input/NativeInputSnapshot.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/SceneSerializer.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

PathCamera::PathCamera()
{
    SetTypeName(COMPONENT_TYPE_NAME(PathCamera));
    RegisterField("pathObjectName", pathObjectName);
    RegisterField("speed", speed);
    RegisterField("lookAhead", lookAhead);
    RegisterField("lookDown", lookDown);
    RegisterField("startDistance", startDistance);
    RegisterField("loop", loop);
    RegisterField("takeOverOnPlay", takeOverOnPlay);
    RegisterField("groundHeight", groundHeight);
    RegisterField("fixedFrameStep", fixedFrameStep);
    RegisterField("tourOrder", tourOrder);
    RegisterField("tourFrames", tourFrames);
}

PathCameraPoint::PathCameraPoint()
{
    SetTypeName(COMPONENT_TYPE_NAME(PathCameraPoint));
    singlecomponent = true;
    RegisterField("speed", speed);
    RegisterFieldTooltip("speed", "The path camera's speed from this point (m/s), blending to the next point that sets one. 0: not set here.");
    RegisterField("lookAhead", lookAhead);
    RegisterFieldTooltip("lookAhead", "How far along the path the camera looks (m), blending to the next point that sets it. 0: not set here.");
    RegisterField("groundHeight", groundHeight);
    RegisterFieldTooltip("groundHeight", "Ride this far above the actual ground (m); 0 follows the path's own heights (stairs, floors); below 0: not set here.");
}

namespace
{
struct PathCameraRegistration
{
    PathCameraRegistration()
    {
        Engine::Serialization::RegisterComponentType<PathCamera>("PathCamera");
        Engine::Serialization::RegisterComponentType<PathCameraPoint>("PathCameraPoint");
    }
};
PathCameraRegistration g_pathCameraRegistration;

const SplinePath* FindPath(const Engine::Core::Object* owner, const std::string& name)
{
    if (!owner || name.empty()) return nullptr;
    const auto* object = owner->FindObjectInSceneByName(name);
    return object ? object->GetComponent<SplinePath>() : nullptr;
}

// World position `distance` metres along the path (past the end the last
// segment carries on, so the gaze never collapses onto the eye there).
glm::dvec3 PathPoint(const SplinePath& path, double length, double distance)
{
    const auto at = [&](double d) {
        return glm::dvec3(path.EvaluatePosition(float(std::clamp(d / std::max(length, 1.e-3), 0.0, 1.0))));
    };
    if (distance <= length) return at(distance);
    const glm::dvec3 end = at(length), before = at(std::max(0.0, length - 1.0));
    const glm::dvec3 direction = end - before;
    const double step = glm::length(direction);
    return step > 1.e-9 ? end + direction / step * (distance - length) : end;
}
}

void PathCamera::UpdateProfile(const SplinePath& path, double length)
{
    const auto points = path.GetControlPointObjects();
    const uint64_t signature = path.GetPointSignature();
    if (signature != m_pointSignature || m_pointDistances.size() != points.size())
    {
        // Each control point's distance along the curve: the nearest of dense
        // samples, searched forward from the last point's (a path may pass
        // near itself). One pass per point change, not per frame.
        m_pointSignature = signature;
        m_pointDistances.assign(points.size(), 0.0);
        const size_t samples = std::clamp<size_t>(size_t(length / .25), 64u, 400000u);
        const auto curve = path.SampleCurve(samples);
        const double step = length / double(samples);
        size_t from = 0;
        for (size_t i = 0; i < points.size(); ++i)
        {
            const glm::vec3 at = points[i]->transform.GetWorldPosition();
            // Look on along the curve as far as the straight way from the
            // last point, three times over, and a little more.
            const double reach = i ? 3.0 * glm::length(at - points[i - 1]->transform.GetWorldPosition()) + 5.0 : length;
            const size_t until = std::min(curve.size(), from + size_t(reach / std::max(step, 1.e-6)) + 2u);
            size_t best = from;
            float bestDistance = std::numeric_limits<float>::max();
            for (size_t s = from; s < until; ++s)
            {
                const float d = glm::length(curve[s] - at);
                if (d < bestDistance) { bestDistance = d; best = s; }
            }
            m_pointDistances[i] = double(best) * step;
            from = best;
        }
    }
    m_profile = {};
    m_profile.length = length;
    m_profile.closed = path.closed;
    for (size_t i = 0; i < points.size(); ++i)
    {
        const auto* settings = points[i]->GetComponent<PathCameraPoint>();
        if (!settings) continue;
        const double d = m_pointDistances[i];
        if (settings->speed > 0.f) m_profile.speed.push_back({d, settings->speed});
        if (settings->lookAhead > 0.f) m_profile.lookAhead.push_back({d, settings->lookAhead});
        if (settings->groundHeight >= 0.f)
        {
            m_profile.groundWeight.push_back({d, settings->groundHeight > 0.f ? 1.f : 0.f});
            if (settings->groundHeight > 0.f) m_profile.ground.push_back({d, settings->groundHeight});
        }
    }
}

double PathCamera::Blend(const std::vector<Knot>& knots, const Profile& profile, double distance, double fallback)
{
    if (knots.empty()) return fallback;
    if (knots.size() == 1) return knots.front().value;
    const Knot& first = knots.front();
    const Knot& last = knots.back();
    if (distance < first.distance || distance >= last.distance)
    {
        if (!profile.closed) return distance < first.distance ? first.value : last.value;
        // Around the end of a closed path, from the last knot to the first.
        const double span = profile.length - last.distance + first.distance;
        const double into = distance >= last.distance ? distance - last.distance : profile.length - last.distance + distance;
        const double t = span > 1.e-6 ? std::clamp(into / span, 0.0, 1.0) : 0.0;
        return last.value + (first.value - last.value) * t;
    }
    const auto next = std::upper_bound(knots.begin(), knots.end(), distance,
        [](double d, const Knot& knot) { return d < knot.distance; });
    const Knot& b = *next;
    const Knot& a = *(next - 1);
    const double span = b.distance - a.distance;
    const double t = span > 1.e-6 ? (distance - a.distance) / span : 1.0;
    return a.value + (b.value - a.value) * t;
}

void PathCamera::Start()
{
    m_distance = std::max(0.f, startDistance);
    m_paused = false;
    m_tookOver = false;
    m_reportedStart = false;
    m_hasGround = false;
    m_suspendedCameras.clear();
    if (suspended || !takeOverOnPlay) return;
    TakeView();
}

void PathCamera::TakeView()
{
    m_distance = std::max(0.f, startDistance);
    m_reportedStart = false;
    m_hasGround = false;
    if (m_tookOver || !Owner) return;
    auto* own = Owner->GetComponent<Engine::Components::Camera>();
    auto* scene = Owner->GetScene();
    if (!own || !scene) return;
    // This camera becomes the game camera: the first active one in object
    // order, so every other active camera steps aside until it stops.
    for (auto* camera : scene->GetComponents<Engine::Components::Camera>())
        if (camera && camera != own && camera->active)
        {
            camera->active = false;
            m_suspendedCameras.push_back(camera);
        }
    own->active = true;
    m_tookOver = true;
}

void PathCamera::Update()
{
    if (suspended || !Owner) return;
    auto* camera = Owner->GetComponent<Engine::Components::Camera>();
    auto* scene = Owner->GetScene();
    if (!camera || !scene) return;
    // Only the camera that is the view moves: the demo's other path cameras
    // walked their routes every frame, ground queries included (~1 % of the
    // simulation thread, 2026-11-28).
    if (!m_tookOver && !camera->active) return;
    const auto* path = FindPath(Owner, pathObjectName);
    if (!path) return;
    const double length = path->GetLength();
    if (length <= 1.e-3) return;

    // P pauses and resumes (edge, so holding it does not flicker).
    const bool pauseDown = (Engine::Core::ReadNativeKeyState('P') & 0x8000) != 0;
    if (pauseDown && !m_pauseKeyDown) m_paused = !m_paused;
    m_pauseKeyDown = pauseDown;

    UpdateProfile(*path, length);
    if (!m_paused && !held)
    {
        // The first frame it moves (after Play's wait for the world): video
        // exports trim their head to it (.local/routes/walk_video.py).
        if (!m_reportedStart)
        {
            m_reportedStart = true;
            std::printf("[PathCamera] %s starts at scene frame %llu\n", Owner->name.c_str(),
                static_cast<unsigned long long>(scene->GetFrameIndex()));
            std::fflush(stdout);
        }
        const float delta = fixedFrameStep ? 1.f / 60.f : std::clamp(scene->GetDeltaTime(), 0.f, .25f);
        m_distance += Blend(m_profile.speed, m_profile, m_distance, speed) * delta;
        if (m_distance > length)
            m_distance = loop ? std::fmod(m_distance, length) : length;
    }
    // A closed path looks on around its end; an open one past it.
    const auto along = [&](double d) { return path->closed && d > length ? std::fmod(d, length) : d; };
    const double look = Blend(m_profile.lookAhead, m_profile, m_distance, lookAhead);
    const double targetDistance = m_distance + look;
    Engine::Components::Camera::Pose pose;
    pose.eye = PathPoint(*path, length, m_distance);
    pose.target = PathPoint(*path, length, along(targetDistance)) -
        glm::dvec3(0.0, double(lookDown) * look, 0.0);
    // Ground riding: weight 1 rides `rideHeight` above the actual ground
    // (the path gives x and z only), 0 keeps the path's heights; points
    // blend between the two (a door between the street and a stair).
    const double ownWeight = groundHeight > 0.f ? 1.0 : 0.0;
    const double eyeWeight = Blend(m_profile.groundWeight, m_profile, m_distance, ownWeight);
    const double targetWeight = Blend(m_profile.groundWeight, m_profile, along(targetDistance), ownWeight);
    const double fallbackHeight = groundHeight > 0.f ? groundHeight : 1.7;
    const double eyeRide = Blend(m_profile.ground, m_profile, m_distance, fallbackHeight);
    const double targetRide = Blend(m_profile.ground, m_profile, along(targetDistance), fallbackHeight);
    if (eyeWeight > 0.0 || targetWeight > 0.0)
    {
        // Heights are smoothed over ~0.15 s; where the ground is not loaded
        // the path's own stand.
        const Engine::Components::TerrainManager* terrain = nullptr;
        for (auto* manager : scene->GetComponents<Engine::Components::TerrainManager>())
            if (manager) { terrain = manager; break; }
        double eyeGround = 0.0, targetGround = 0.0;
        if (terrain && terrain->TryGetHeightAtWorldPosition(pose.eye, eyeGround) &&
            terrain->TryGetHeightAtWorldPosition(pose.target, targetGround))
        {
            const double blend = m_hasGround ? 1.0 - std::exp(-double(fixedFrameStep ? 1.f / 60.f
                : std::max(scene->GetDeltaTime(), 1.e-4f)) / .15) : 1.0;
            m_eyeGround += (eyeGround - m_eyeGround) * blend;
            m_targetGround += (targetGround - m_targetGround) * blend;
            m_hasGround = true;
        }
        if (m_hasGround)
        {
            pose.eye.y += (m_eyeGround + eyeRide - pose.eye.y) * eyeWeight;
            const double ridden = m_targetGround + targetRide - double(lookDown) * look;
            pose.target.y += (ridden - pose.target.y) * targetWeight;
        }
    }
    else
        m_hasGround = false;
    pose.up = glm::vec3(0.f, 1.f, 0.f);
    camera->SetWorldPose(pose);
}

void PathCamera::Disabled()
{
    ReleaseView();
}

void PathCamera::ReleaseView()
{
    // Give the view back to the cameras that had it.
    if (!m_tookOver) return;
    for (auto* camera : m_suspendedCameras)
        if (camera) camera->active = true;
    if (Owner)
        if (auto* own = Owner->GetComponent<Engine::Components::Camera>()) own->active = false;
    m_suspendedCameras.clear();
    m_tookOver = false;
}

bool PathCamera::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    bool changed = false;
    char name[128] = {};
    std::snprintf(name, sizeof(name), "%s", pathObjectName.c_str());
    if (ui.InputText("Path object", name, sizeof(name))) { pathObjectName = name; changed = true; }
    ui.Tooltip("Name of the object whose SplinePath this camera flies (e.g. FlightTourLow, FlightTour).");
    changed |= ui.DragFloat("Speed (m/s)", &speed, .5f, 0.f, 500.f);
    changed |= ui.DragFloat("Look ahead (m)", &lookAhead, 1.f, 1.f, 1000.f);
    changed |= ui.DragFloat("Look down (share)", &lookDown, .005f, 0.f, 1.f);
    changed |= ui.DragFloat("Start at (m)", &startDistance, 1.f, 0.f, 100000.f);
    changed |= ui.Checkbox("Loop", &loop);
    changed |= ui.DragFloat("Ground height (m)", &groundHeight, .05f, 0.f, 500.f);
    ui.Tooltip("Ride this far above the actual ground (the path gives only the horizontal route). 0 uses the path's own heights.");
    changed |= ui.Checkbox("Fixed frame step", &fixedFrameStep);
    ui.Tooltip("Advance speed / 60 each frame instead of by elapsed time: even motion in recordings however long frames take.");
    changed |= ui.Checkbox("Take over the view on Play", &takeOverOnPlay);
    ui.Tooltip("On Play this camera becomes the game camera (others are set inactive until Play stops). P pauses the flight.");
    changed |= ui.InputUInt("Benchmark tour stop", &tourOrder);
    ui.Tooltip("Its place in the benchmark tour (GameBackendCapture --tour flies every path camera with a stop above 0, in order). 0: not in the tour.");
    changed |= ui.InputUInt("Tour frames", &tourFrames);
    ui.Tooltip("Measured frames the tour flies this camera for, counted once the world around its start has loaded.");
    return changed;
}
