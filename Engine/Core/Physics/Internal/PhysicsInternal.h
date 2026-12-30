#pragma once

#include "Core/Physics/Backend/PhysicsBackend.h"
#include <glm/glm.hpp>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace Engine::Components
{
class Mesh;
class RigidBody;
}
namespace Engine::Core { class Object; }
namespace Engine::Scene { class Scene; }

namespace Engine::Physics
{
// The simulation of the scene's physics.
PhysicsBackend& BackendFor(Engine::Scene::Scene* scene);

std::string Lower(std::string value);
bool IsDynamic(const Engine::Components::RigidBody& body);
bool IsKinematic(const Engine::Components::RigidBody& body);
glm::vec3 WorldScale(const Engine::Core::Object& object);
// Place and rotation of the object, without its scale.
Pose ObjectWorldPose(const Engine::Core::Object& object);
bool SameVector(const glm::vec3& first, const glm::vec3& second);
}
