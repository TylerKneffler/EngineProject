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
}

namespace
{
struct PathCameraRegistration
{
    PathCameraRegistration() { Engine::Serialization::RegisterComponentType<PathCamera>("PathCamera"); }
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

void PathCamera::Start()
{
    m_distance = std::max(0.f, startDistance);
    m_paused = false;
    m_tookOver = false;
    m_reportedStart = false;
    m_hasGround = false;
    m_suspendedCameras.clear();
    if (suspended || !takeOverOnPlay || !Owner) return;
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

    if (!m_paused)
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
        m_distance += double(speed) * delta;
        if (m_distance > length)
            m_distance = loop ? std::fmod(m_distance, length) : length;
    }
    Engine::Components::Camera::Pose pose;
    pose.eye = PathPoint(*path, length, m_distance);
    pose.target = PathPoint(*path, length, m_distance + lookAhead) -
        glm::dvec3(0.0, double(lookDown) * lookAhead, 0.0);
    if (groundHeight > 0.f)
    {
        // Ride the ground: the path gives x and z only. Heights are smoothed
        // over ~0.15 s; where the ground is not loaded the path's own stands.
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
            pose.eye.y = m_eyeGround + groundHeight;
            pose.target.y = m_targetGround + groundHeight - double(lookDown) * lookAhead;
        }
    }
    pose.up = glm::vec3(0.f, 1.f, 0.f);
    camera->SetWorldPose(pose);
}

void PathCamera::Disabled()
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
    return changed;
}
