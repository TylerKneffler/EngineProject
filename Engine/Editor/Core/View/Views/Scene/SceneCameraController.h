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
    static void SnapToDirection(Engine::Scene::Scene& scene,
        const glm::vec3& cameraDirection);
    // Gives the Scene View a scene camera's eye and direction.
    static void MoveToViewpoint(Engine::Scene::Scene& scene,
        const Engine::Components::Camera& viewpoint);
};
}
