#pragma once

#include "Core/Physics2D/Contact2D.h"
#include <cstdint>
#include <optional>
#include <memory>
#include <string>
#include <vector>
#include <glm/glm.hpp>

namespace Engine::Scene { class Scene; }
namespace Engine::Core { class Object; }
namespace Engine::Components { class RigidBody2D; class Collider2D; class Joint2D; }

// 2D physics (Box2D v3) in the scene's XY plane, y up. The world follows the scene's RigidBody2D and
// Collider2D components: before each step it creates, changes and removes bodies and shapes to match
// them (a collider without a RigidBody2D in its parents gets a static body of its own), then steps at
// the scene's fixed rate (scene settings, physics2D) and writes dynamic bodies back to their
// transforms: x, y and the rotation about z; z, the other rotations and the scale stay.
namespace Engine::Physics2D
{
struct Stats
{
    bool running = false;
    size_t bodies = 0, dynamicBodies = 0, kinematicBodies = 0, staticBodies = 0, awakeBodies = 0;
    size_t colliders = 0, shapes = 0, contacts = 0;
    uint64_t steps = 0;
    uint32_t lastSubsteps = 0;     // fixed steps in the last Step call
    size_t lastRebuilt = 0;        // colliders whose shapes were rebuilt in the last Step call
    uint64_t rebuilt = 0;          // and in all
    double lastStepMilliseconds = 0.0;
    glm::vec2 gravity { 0.f, -9.81f };
    float rate = 60.f;
};

struct RaycastHit2D
{
    Engine::Core::Object* object = nullptr;
    Engine::Components::Collider2D* collider = nullptr;
    Engine::Components::RigidBody2D* body = nullptr;   // null: a static collider of its own
    glm::vec2 point { 0.f };
    glm::vec2 normal { 0.f };
    float distance = 0.f;
};

class World
{
public:
    explicit World(Engine::Scene::Scene& scene);
    ~World();
    World(const World&) = delete;
    World& operator=(const World&) = delete;

    // Matches the components, then advances by `seconds` in fixed steps. Nothing at 0.
    void Step(double seconds);
    // Drops the world and every body (scene cleared, play stopped).
    void Reset();
    bool IsRunning() const;
    Stats GetStats() const;

    // The Box2D body of a RigidBody2D (b2StoreBodyId), 0 before its first step.
    uint64_t BodyOf(const Engine::Components::RigidBody2D& body) const;
    // The world box round a body's shapes; false before its first step or without shapes.
    bool GetBodyBounds(const Engine::Components::RigidBody2D& body, glm::vec2& minimum, glm::vec2& maximum) const;
    // Shapes made for a collider (for the overlay and `physics2d get`).
    size_t ShapeCount(const Engine::Components::Collider2D& collider) const;
    // Warnings about a collider's shape (a concave or too long polygon), empty when fine.
    std::string ColliderNote(const Engine::Components::Collider2D& collider) const;

    // A joint in play: its angle (Hinge, radians) and the force it holds with; why it is not made, empty when it is.
    float JointAngle(const Engine::Components::Joint2D& joint) const;
    glm::vec2 JointForce(const Engine::Components::Joint2D& joint) const;
    std::string JointNote(const Engine::Components::Joint2D& joint) const;
    // Where a joint's two anchors are in the world, from the transforms (for the editor's overlay).
    static bool JointAnchors(const Engine::Components::Joint2D& joint, glm::vec2& anchor, glm::vec2& connected);

    // Queries, in play (false / empty before the world's first step). mask: the layers to find (bits).
    std::optional<RaycastHit2D> Raycast(const glm::vec2& origin, const glm::vec2& direction, float distance,
        uint32_t mask = ~0u) const;
    // Every hit along the ray, nearest first.
    std::vector<RaycastHit2D> RaycastAll(const glm::vec2& origin, const glm::vec2& direction, float distance,
        uint32_t mask = ~0u) const;
    std::vector<Engine::Components::Collider2D*> OverlapPoint(const glm::vec2& point, uint32_t mask = ~0u) const;
    std::vector<Engine::Components::Collider2D*> OverlapCircle(const glm::vec2& center, float radius,
        uint32_t mask = ~0u) const;
    std::vector<Engine::Components::Collider2D*> OverlapBox(const glm::vec2& center, const glm::vec2& size,
        float angle, uint32_t mask = ~0u) const;
    // The colliders this one touches (collisions and trigger overlaps) since the last step.
    std::vector<Engine::Components::Collider2D*> GetTouching(const Engine::Components::Collider2D& collider) const;
    // The last enter and exit events, oldest first ("frame 120: Crate entered Floor").
    std::vector<std::string> RecentEvents() const;

    // The outline of a collider's shape in the collider object's local space, for the editor's overlay:
    // closed loops of points, circles as polygons. False for nothing to draw.
    static bool ColliderOutline(const Engine::Components::Collider2D& collider,
        std::vector<std::vector<glm::vec2>>& loops, std::vector<std::vector<glm::vec2>>& lines);

private:
    // Tells scripts (Script::OnCollisionEnter2D and the rest) this frame's enters and exits.
    void DispatchEvents();
    struct Impl;
    Engine::Scene::Scene& m_scene;
    std::unique_ptr<Impl> m_impl;
};
}
