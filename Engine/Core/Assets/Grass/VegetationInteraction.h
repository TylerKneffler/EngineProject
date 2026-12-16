#pragma once
#include "Core/Rendering/VertexBendData.h"
#include <glm/glm.hpp>
#include <vector>
namespace Engine::Scene { class Scene; }
// Vegetation bending: capsules from moving colliders flagged bendGrass
// (PrimitiveObjectCollider), captured once per frame and narrowed to the four
// nearest the camera (Core/Rendering/VertexBendData.h). Any material drawn
// with Assets/Shaders/GrassFootBend.hlsl bends
// around them, whether or not a GrassField placed it.
namespace Engine::Rendering
{
struct VegetationBendCapsule { glm::vec4 startRadius{}, endReach{}; };
VegetationBendCapsule MakeVegetationBendCapsule(const glm::mat4& world,
    const glm::vec3& center, float radius, float height, float reach = .65f);
std::vector<VegetationBendCapsule> CaptureVegetationBendCapsules(const Engine::Scene::Scene& scene);
VertexBendData SelectVegetationBendCapsules(
    const std::vector<VegetationBendCapsule>& capsules, const glm::vec3& camera);
}
