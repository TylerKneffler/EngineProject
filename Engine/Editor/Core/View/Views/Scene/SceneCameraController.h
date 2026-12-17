#pragma once

#include <glm/glm.hpp>

namespace Engine::Components { class Camera; }
namespace Engine::Scene { class Scene; }

namespace Engine::Editor
{
class SceneCameraController
{
public:
    static void Apply(Engine::Scene::Scene& scene,
        float panDX, float panDY,
        float orbitDX, float orbitDY,
        float zoom, float dolly);
    // Moves eye and target along the view direction, the same distance for
    // every wheel step (EditorViewportSettings::GetFlyStep) however near the
    // target is. A 2D view has no depth: it zooms.
    static void Fly(Engine::Scene::Scene& scene, float steps);
    static void SnapToDirection(Engine::Scene::Scene& scene,
        const glm::vec3& cameraDirection);
    // Gives the Scene View a scene camera's eye and direction.
    static void MoveToViewpoint(Engine::Scene::Scene& scene,
        const Engine::Components::Camera& viewpoint);
};
}
