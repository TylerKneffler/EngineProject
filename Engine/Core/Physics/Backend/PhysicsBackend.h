#pragma once

#include "Core/Physics/Dynamics/World.h"
#include "Core/Physics/PhysicsEngine.h"
#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace Engine::Components { class RigidBody; }

// What the scene's physics needs from a physics engine. The components
// (RigidBody, IKBone, Cloth) and ScenePhysicsAdapter use only this; Bullet is
// known to BulletBackend.cpp alone and Engine::Dynamics to DynamicsBackend.cpp.
namespace Engine::Physics
{
using Dynamics::Motion;
using Dynamics::Pose;

class CollisionShape;

struct ShapePart
{
    enum class Kind : uint8_t { Sphere, Capsule, Cylinder, Box, Hull, Triangles, Prepared };
    Kind kind = Kind::Box;
    Pose pose;                          // in the body
    float radius = .5f;                 // sphere, capsule, cylinder (these two stand along y)
    float halfHeight = .5f;             // of the cylinder; of the capsule's straight part
    glm::vec3 half { .5f };             // box
    std::vector<glm::vec3> points;      // hull, triangles
    std::vector<uint32_t> indices;      // triangles; none: every three points are one
    std::shared_ptr<const CollisionShape> prepared;
    float margin = -1.f;                // Bullet's rounding of boxes and hulls; negative: its own choice
    bool simplify = false;              // hull: few corners are enough
};

// Built once, on any thread, and shared by bodies.
class CollisionShape
{
public:
    explicit CollisionShape(PhysicsEngine value) : engine(value) {}
    virtual ~CollisionShape() = default;
    // What it was made of, for a scene that runs on the other engine.
    virtual std::vector<ShapePart> Parts() const = 0;
    const PhysicsEngine engine;
};
// Null when nothing solid is left of the parts. Bullet alone minds whether a
// single part is wrapped in a compound; it changes the inertia.
std::shared_ptr<CollisionShape> BuildCollisionShape(PhysicsEngine engine, const std::vector<ShapePart>& parts,
    bool compound = true);
std::shared_ptr<CollisionShape> BuildBulletShape(const std::vector<ShapePart>& parts, bool compound);
std::shared_ptr<CollisionShape> BuildDynamicsShape(const std::vector<ShapePart>& parts);

struct BodyDescription
{
    Motion motion = Motion::Dynamic;
    std::shared_ptr<CollisionShape> shape;
    Pose pose;
    float mass = 1.f;
    bool trigger = false;
    bool neverSleeps = false;
    uint32_t layer = 1, mask = ~0u;
    float linearDamping = 0.f, angularDamping = 0.f, friction = .5f, restitution = 0.f;
    glm::vec3 gravity { 0.f, -9.81f, 0.f };
    glm::vec3 linearVelocity { 0.f }, angularVelocity { 0.f };
    // The RigidBody it belongs to, or null (a bone). Pairs of two RigidBodies
    // rub as RigidBody::ResolveFrictionFor says.
    Engine::Components::RigidBody* owner = nullptr;
    // Bodies of one family never touch each other; null: the owner. A second
    // piece of a RigidBody somewhere else in the scene gives that RigidBody.
    const void* family = nullptr;
    // The whole that shape is a piece of: mass and inertia are those of the
    // whole. Null: of the shape. Bullet always takes the shape.
    std::shared_ptr<CollisionShape> massShape;
};

// Leaves the world when it is destroyed. Its joints and cloth go first.
class BackendBody
{
public:
    explicit BackendBody(const BodyDescription& d) : owner(d.owner), family(d.family ? d.family : d.owner) {}
    virtual ~BackendBody() = default;
    Engine::Components::RigidBody* const owner;
    const void* const family;

    virtual Pose GetPose() const = 0;
    // Wakes it. A kinematic body carries along what it touches.
    virtual void SetPose(const Pose& pose) = 0;
    // Moved together with everything around it: no speed comes from it.
    virtual void Carry(const Pose& pose) = 0;
    virtual glm::vec3 LinearVelocity() const = 0;
    virtual glm::vec3 AngularVelocity() const = 0;
    // These wake it.
    virtual void SetLinearVelocity(const glm::vec3& value) = 0;
    virtual void SetAngularVelocity(const glm::vec3& value) = 0;
    virtual void AddForce(const glm::vec3& value) = 0;
    virtual void AddTorque(const glm::vec3& value) = 0;
    virtual void AddImpulse(const glm::vec3& value) = 0;
    virtual void AddAngularImpulse(const glm::vec3& value) = 0;
    virtual void Wake() = 0;
    // Drops its speed and the forces not applied yet.
    virtual void Stop() = 0;

    // Called before every step with the current settings: cheap when nothing changed.
    virtual void SetDamping(float linear, float angular) = 0;
    virtual void SetSurface(float friction, float restitution) = 0;
    virtual void SetGravity(const glm::vec3& value) = 0;
    virtual void SetFrozen(const glm::bvec3& position, const glm::bvec3& rotation) = 0;
    virtual void SetContinuous(bool value) = 0;

    virtual void Bounds(glm::vec3& minimum, glm::vec3& maximum) const = 0;
    // The place in the world of a point its only hull was made of.
    virtual bool HullPoint(size_t index, glm::vec3& position) const = 0;
    // New places of the same points of its only part, a mesh or a hull. False: build it anew.
    virtual bool Refit(const std::vector<glm::vec3>& points, float mass) = 0;
};

// The settings' own bodies stay empty; first and second are used.
struct JointDescription
{
    Dynamics::JointSettings settings;
    BackendBody* first = nullptr;       // null: the world
    BackendBody* second = nullptr;
    // How Bullet softens its limits (hinge, cone twist); negative: its own values.
    float softness = -1.f, bias = -1.f, relaxation = -1.f;
    float damping = -1.f, fixThreshold = -1.f;   // cone twist
    bool imported = false;              // from a model file, with frames as Bullet's old joints count
};
class BackendJoint
{
public:
    virtual ~BackendJoint() = default;
    // Turns about x, y, z in the first frame; cone twist: x twist, y and z swing.
    virtual void SetTurnLimits(const glm::vec3& lower, const glm::vec3& upper) = 0;
};

struct ClothDescription
{
    std::vector<glm::vec3> nodes;       // in the world
    std::vector<int> triangles;
    std::vector<std::array<int, 2>> links;   // of a rope, which has no faces
    bool rope = false;
    std::vector<int> fixed;
    float mass = 1.f, stretchStiffness = 1.f, bendStiffness = 0.f;
    float damping = 0.f, drag = 0.f, friction = .5f, margin = .02f;
    int iterations = 8;
    bool selfCollision = false;
    int layer = 1, mask = -1;
    // Bullet's clusters. Engine::Dynamics collides with the faces and needs none.
    int clusterCount = 0, clusterIterations = 1;
    glm::vec3 clusterHardness { 0.f }, clusterImpulseSplit { 0.f };
};
class BackendCloth
{
public:
    virtual ~BackendCloth() = default;
    virtual void Place(int node, const glm::vec3& position) = 0;
    // On every free node, during the next step.
    virtual void Push(const glm::vec3& force, const glm::vec3& acceleration) = 0;
    virtual void Attach(int node, BackendBody& body, bool ignoreBody) = 0;
    virtual void Positions(std::vector<glm::vec3>& out) const = 0;
    virtual int Links() const = 0;
    virtual int Faces() const = 0;
    virtual int Attachments() const = 0;
    virtual int Clusters() const = 0;
};

struct BackendHit
{
    const BackendBody* body = nullptr;  // null: cloth
    glm::vec3 point { 0.f }, normal { 0.f, 1.f, 0.f };
    float fraction = 0.f;
};
struct ContactPoint
{
    glm::vec3 onA { 0.f }, onB { 0.f }, normal { 0.f };   // the normal points at a
    glm::vec3 localA { 0.f }, localB { 0.f };             // finds the point again in later steps
    float distance = 0.f;                                 // below zero: overlap
    float impulse = 0.f;                                  // during the last step
};
struct ContactPair
{
    const BackendBody* a = nullptr;
    const BackendBody* b = nullptr;
    const std::vector<ContactPoint>& points;              // those that touch
};

class PhysicsBackend
{
public:
    virtual ~PhysicsBackend() = default;
    virtual PhysicsEngine Kind() const = 0;
    virtual std::unique_ptr<BackendBody> CreateBody(const BodyDescription& description) = 0;
    virtual std::unique_ptr<BackendJoint> CreateJoint(const JointDescription& description) = 0;
    virtual std::unique_ptr<BackendCloth> CreateCloth(const ClothDescription& description) = 0;
    // The scene's solver iterations: more are stiffer and slower.
    virtual void SetIterations(int count) = 0;
    virtual void Step(float seconds) = 0;
    // Every hit, in any order. Bullet knows sixteen layers only.
    virtual void RayCast(const glm::vec3& from, const glm::vec3& to, uint32_t mask, std::vector<BackendHit>& hits) const = 0;
    virtual void SphereCast(const glm::vec3& from, const glm::vec3& to, float radius, uint32_t mask,
        std::vector<BackendHit>& hits) const = 0;
    // The pairs of bodies that touch, a sorted order given by the engine.
    virtual void VisitContacts(const std::function<void(const ContactPair&)>& visit) const = 0;
    // The world goes away before its bodies do: they stop taking leave of it.
    virtual void Close() = 0;
};
std::unique_ptr<PhysicsBackend> CreateBulletBackend();
std::unique_ptr<PhysicsBackend> CreateDynamicsBackend();
std::unique_ptr<PhysicsBackend> CreatePhysicsBackend(PhysicsEngine engine);
}
