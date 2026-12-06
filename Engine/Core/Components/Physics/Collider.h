#pragma once

#include "Core/Component.h"
#include "Core/Components/PropertyMacros.h"
#include <glm/glm.hpp>

namespace Engine::Components
{
// Geometry is intentionally separate from RigidBody. Multiple collider
// components on one object are combined into one compound rigid body.
class Collider : public Engine::Core::Component
{
public:
    // No per-frame callback: keeps its owner out of the update loop.
    bool RequiresUpdate() const override { return false; }
    bool collisionEnabled = true;
    glm::vec3 center { 0.f };

protected:
    Collider();
};
}
