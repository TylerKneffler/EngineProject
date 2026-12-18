#pragma once

#include <glm/glm.hpp>

namespace Engine::Core { class Object; }
namespace Engine::Components { class Collider2D; class RigidBody2D; }

namespace Engine::Physics2D
{
// What a script's OnCollisionEnter2D / OnTriggerEnter2D (and Exit) hears about (Physics2D::World). The
// colliders are this object's and the other's; on exit after the other was removed, other is null.
struct Contact2D
{
    Engine::Core::Object* other = nullptr;
    Engine::Components::Collider2D* collider = nullptr;        // this object's (or its body's) collider
    Engine::Components::Collider2D* otherCollider = nullptr;
    Engine::Components::RigidBody2D* otherBody = nullptr;      // null for a static collider of its own
    glm::vec2 point { 0.f };     // where they touch, world (enter of a collision only)
    glm::vec2 normal { 0.f };    // from this collider toward the other (enter of a collision only)
    bool trigger = false;        // one of the two is a trigger
};
}
