#include "Editor/State/EditorViewState.h"
#include "Editor/Core/View/EditorViewportSettings.h"
#include "Editor/Core/View/Views/Scene/SceneCameraController.h"

#include "Core/Components/Camera/Camera.h"
#include "Core/Scene/Scene.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <glm/ext/matrix_transform.hpp>
#include <glm/geometric.hpp>

namespace Engine::Editor
{
void SceneCameraController::SnapToDirection(Engine::Scene::Scene& scene,
    const glm::vec3& cameraDirection)
{
    Engine::Components::Camera* camera =
        scene.editorCamera.GetComponent<Engine::Components::Camera>();
    if (!camera || glm::length(cameraDirection) < 0.0001f)
        return;

    const glm::vec3 direction = glm::normalize(cameraDirection);
    const float distance = std::max(glm::length(
        glm::vec3(scene.editorCamera.transform.position) - camera->target), 0.25f);
    scene.editorCamera.transform.position = camera->target + direction * distance;
    // Looking straight down the Y axis requires a non-parallel up vector.
    // Keeping +Z toward the top of top/bottom views also makes those views
    // stable and predictable when repeatedly snapping between faces.
    camera->up = std::abs(direction.y) > 0.98f
        ? glm::vec3(0.f, 0.f, direction.y > 0.f ? 1.f : -1.f)
        : glm::vec3(0.f, 1.f, 0.f);
}

float SceneCameraController::SetPixelPerfect(Engine::Scene::Scene& scene, bool enabled, float pixelsPerUnit)
{
    auto* camera = scene.editorCamera.GetComponent<Engine::Components::Camera>();
    if (!camera) return 0.f;
    camera->pixelPerfect = enabled;
    if (pixelsPerUnit > 0.f) camera->pixelsPerUnit = pixelsPerUnit;
    else if (const auto* game = scene.FindGameCamera()) camera->pixelsPerUnit = game->pixelsPerUnit;
    return camera->pixelsPerUnit;
}

void SceneCameraController::MoveToViewpoint(Engine::Scene::Scene& scene,
    const Engine::Components::Camera& viewpoint)
{
    auto* camera = scene.editorCamera.GetComponent<Engine::Components::Camera>();
    if (!camera) return;
    // Keep the Scene View's orbit distance so orbiting and zoom
    // behave as before; only the eye and view direction change.
    const Engine::Components::Camera::Pose current = camera->GetWorldPose();
    const double orbitDistance = std::clamp(
        glm::length(current.target - current.eye), 1.0, 500.0);
    Engine::Components::Camera::Pose pose = viewpoint.GetWorldPose();
    const glm::dvec3 offset = pose.target - pose.eye;
    const double length = glm::length(offset);
    if (length > 1e-9)
        pose.target = pose.eye + offset * (orbitDistance / length);
    // Keep the Scene View upright like ordinary navigation.
    pose.up = glm::vec3(0.f, 1.f, 0.f);
    Engine::Editor::EditorViewState::For(scene).StopCameraFollow();
    camera->SetWorldPose(pose);
}

void SceneCameraController::Fly(Engine::Scene::Scene& scene, float steps)
{
    if (steps == 0.f) return;
    if (scene.IsMode2D())
    {
        Apply(scene, 0.f, 0.f, 0.f, 0.f, steps, 0.f);
        return;
    }
    auto* camera = scene.editorCamera.GetComponent<Engine::Components::Camera>();
    if (!camera) return;
    Engine::Components::Camera::Pose pose = camera->GetWorldPose();
    const glm::dvec3 offset = pose.target - pose.eye;
    const double length = glm::length(offset);
    if (!std::isfinite(length) || length < 1e-4) return;
    const glm::dvec3 movement = offset / length *
        (static_cast<double>(steps) * EditorViewportSettings::GetFlyStep());
    pose.eye += movement;
    pose.target += movement;
    Engine::Editor::EditorViewState::For(scene).StopCameraFollow();
    camera->SetWorldPose(pose);
}

void SceneCameraController::Apply(Engine::Scene::Scene& scene,
    float panDX, float panDY,
    float orbitDX, float orbitDY,
    float zoom, float dolly)
{
    if (panDX == 0.f && panDY == 0.f && orbitDX == 0.f &&
        orbitDY == 0.f && zoom == 0.f && dolly == 0.f)
    {
        return;
    }

    Engine::Components::Camera* cam =
        scene.editorCamera.GetComponent<Engine::Components::Camera>();
    assert(cam && "Scene editorCamera must have a Camera component");
    if (panDX != 0.f || panDY != 0.f || dolly != 0.f)
        Engine::Editor::EditorViewState::For(scene).StopCameraFollow();
    glm::dvec3& pos = scene.editorCamera.transform.position;

    if (scene.IsMode2D())
    {
        const float dragX = panDX + orbitDX;
        const float dragY = panDY + orbitDY;
        const float speed = glm::max(cam->orthographicSize, 0.01f) * 0.002f;
        const glm::vec3 pan(-dragX * speed, dragY * speed, 0.f);
        pos += pan;
        cam->target += pan;
        const float zoomInput = zoom + dolly * 0.01f;
        if (zoomInput != 0.f)
        {
            cam->orthographicSize = std::clamp(
                cam->orthographicSize * std::pow(0.85f, zoomInput),
                0.05f, 10000.f);
        }
        return;
    }

    glm::vec3 eye = glm::vec3(pos);
    glm::vec3 target = cam->target;
    const auto isFinite = [](const glm::vec3& value)
    {
        return std::isfinite(value.x) && std::isfinite(value.y) &&
            std::isfinite(value.z);
    };
    const float initialDistance = glm::length(target - eye);
    if (!isFinite(eye) || !isFinite(target) ||
        !std::isfinite(initialDistance) || initialDistance < 0.0001f)
    {
        // Recover cameras saved in a state produced by formerly unbounded
        // zooming instead of feeding invalid values into the view matrix.
        pos = { 0.f, 1.5f, 3.f };
        cam->target = { 0.f, 0.f, 0.f };
        eye = pos;
        target = cam->target;
    }
    glm::vec3 forward = glm::normalize(target - eye);
    const glm::vec3 right = glm::normalize(glm::cross(cam->up, forward));
    const glm::vec3 realUp = glm::normalize(glm::cross(forward, right));

    if (panDX != 0.f || panDY != 0.f)
    {
        const float distance = glm::length(target - eye);
        const float speed = distance * 0.002f;
        const glm::vec3 pan = right * (-panDX * speed) + realUp * (panDY * speed);
        pos += pan;
        cam->target += pan;
        eye = pos;
        target = cam->target;
    }

    if (dolly != 0.f)
    {
        const float speed = std::max(glm::length(target - eye), 0.05f) * 0.002f;
        const glm::vec3 movement = forward * (dolly * speed);
        pos += movement;
        cam->target += movement;
        eye = pos;
        target = cam->target;
    }

    if (orbitDX != 0.f || orbitDY != 0.f)
    {
        constexpr float kSensitivity = 0.005f;
        constexpr float kMaxVerticalLook = 0.999f;
        const float lookDistance = glm::max(glm::length(target - eye), 0.05f);
        const glm::vec3 worldUp = glm::normalize(cam->up);

        // Turn the view direction while leaving the camera in place. The
        // target remains a focus-distance marker for panning and zooming, but
        // is no longer the pivot point for scene-view rotation.
        forward = glm::mat3(glm::rotate(glm::mat4(1.f),
            orbitDX * kSensitivity, worldUp)) * forward;
        const glm::vec3 lookRight = glm::normalize(glm::cross(worldUp, forward));
        const glm::vec3 pitchedForward = glm::normalize(
            glm::mat3(glm::rotate(glm::mat4(1.f),
                orbitDY * kSensitivity, lookRight)) * forward);
        if (std::abs(glm::dot(pitchedForward, worldUp)) < kMaxVerticalLook)
            forward = pitchedForward;

        cam->target = eye + glm::normalize(forward) * lookDistance;
        target = cam->target;
    }

    if (zoom != 0.f)
    {
        constexpr float kZoomPerStep = 0.85f;
        const float minDistance = std::max(cam->nearPlane * 2.f, 0.05f);
        const float distance = glm::length(target - eye);
        forward = glm::normalize(target - eye);
        const float desiredDistance = distance * std::pow(kZoomPerStep, zoom);
        if (!std::isfinite(desiredDistance))
            return;

        // Scale around the focus point so each wheel step covers the same
        // proportion of the remaining distance, including when zooming out.
        // Once close enough, advance the focus point as well so zooming in
        // can continue through it instead of stopping there.
        const float focusAdvance = std::max(minDistance - desiredDistance, 0.f);
        const glm::vec3 nextTarget = target + forward * focusAdvance;
        const glm::vec3 nextEye = nextTarget - forward *
            std::max(desiredDistance, minDistance);
        if (isFinite(nextEye) && isFinite(nextTarget))
        {
            pos = nextEye;
            cam->target = nextTarget;
        }
    }
}
}
