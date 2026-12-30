#pragma once

#include "Core/Physics/Dynamics/BoundsTree.h"
#include "Core/Physics/Dynamics/Narrowphase.h"
#include <functional>
#include <unordered_map>

namespace Engine::Dynamics
{
class World;
class SoftBody;
struct SoftBodySettings;
class Joint;

enum class Motion : uint8_t { Static, Kinematic, Dynamic };

struct BodySettings
{
    Motion motion = Motion::Dynamic;
    ShapePtr shape;
    ShapePtr massShape;              // the whole that shape is a piece of, for center and inertia; null: shape
    Pose pose;                       // of the shape's origin
    float mass = 1.f;
    float friction = .5f;
    float restitution = 0.f;
    float linearDamping = 0.f;       // the part of the speed lost in a second
    float angularDamping = 0.f;
    Vec3 gravity { 0.f, -9.81f, 0.f };
    Vec3 linearVelocity { 0.f };     // of the center of mass
    Vec3 angularVelocity { 0.f };
    uint32_t layer = 1, mask = ~0u;
    const void* family = nullptr;    // bodies of the same one never touch each other
    bool trigger = false;            // reports contacts, pushes nothing
    bool continuous = false;         // never passes through moving bodies either
    bool allowSleep = true;
    void* user = nullptr;
};

class Body
{
public:
    Motion GetMotion() const { return m_motion; }
    const ShapePtr& GetShape() const { return m_shape; }
    void* User() const { return m_user; }
    const Pose& GetPose() const { return m_pose; }
    Vec3 CenterOfMass() const { return m_center; }
    // A kinematic body reaches the pose during the next step and carries
    // what touches it; any other body is simply put there.
    void SetPose(const Pose& pose);
    // Moves the body along with its frame of reference: no speed comes from it.
    void Teleport(const Pose& pose);
    const Vec3& LinearVelocity() const { return m_velocity; }
    const Vec3& AngularVelocity() const { return m_spin; }
    void SetLinearVelocity(const Vec3& value);
    void SetAngularVelocity(const Vec3& value);
    // Forces and torques act during the next step.
    void AddForce(const Vec3& force);
    void AddTorque(const Vec3& torque);
    void AddImpulse(const Vec3& impulse);
    void AddAngularImpulse(const Vec3& impulse);
    void ClearForces() { m_force = m_torque = Vec3(0.f); }
    void SetGravity(const Vec3& acceleration);
    void SetDamping(float linear, float angular) { m_linearDamping = linear; m_angularDamping = angular; }
    void SetSurface(float friction, float restitution) { m_friction = friction; m_restitution = restitution; }
    void SetContinuous(bool value) { m_continuous = value; }
    // True: the axis (world) can not move or turn.
    void SetFrozen(const glm::bvec3& position, const glm::bvec3& rotation);
    // Another shape or a changed one; the origin stays where it is. Forgets the contacts.
    void SetShape(ShapePtr shape, float mass);
    void Wake();
    bool Awake() const { return m_awake; }
    size_t JointCount() const { return m_joints.size(); }
    float Mass() const { return m_mass; }
    Mat3 InverseInertia() const;   // in the world
    Aabb Bounds() const { return m_shape->Bounds(m_pose); }
    float Friction() const { return m_friction; }
    float Restitution() const { return m_restitution; }
    const std::vector<uint32_t>& Contacts() const { return m_contacts; }

private:
    friend class World;
    friend class SoftBody;
    friend class Joint;
    void UpdateMass();
    void UpdateCenter() { m_center = Transform(m_pose, m_localCenter); }
    World* m_world = nullptr;
    uint32_t m_index = 0;
    Motion m_motion = Motion::Dynamic;
    bool m_trigger = false, m_continuous = false, m_allowSleep = true, m_awake = true;
    bool m_anyRotationFrozen = false, m_touchesSoft = false;
    glm::bvec3 m_frozenPosition { false }, m_frozenRotation { false };
    ShapePtr m_shape, m_massShape;
    Pose m_pose;
    Vec3 m_center { 0.f }, m_localCenter { 0.f };
    Quat m_localAxes { 1.f, 0.f, 0.f, 0.f };   // principal axes of inertia
    Vec3 m_inertia { 0.f }, m_inverseInertia { 0.f };
    float m_mass = 0.f, m_inverseMass = 0.f;
    Vec3 m_velocity { 0.f }, m_spin { 0.f }, m_force { 0.f }, m_torque { 0.f }, m_gravity { 0.f };
    float m_linearDamping = 0.f, m_angularDamping = 0.f, m_friction = .5f, m_restitution = 0.f;
    uint32_t m_layer = 1, m_mask = ~0u;
    const void* m_family = nullptr;
    float m_sleepTime = 0.f, m_reach = 0.f, m_thickness = 0.f;
    Pose m_stepStart;                          // where the last step began
    Pose m_reached;                            // kinematic: where the last step ended
    int m_proxy = BoundsTree::None;
    bool m_queued = false;                     // in the list of moved bodies
    int m_solverIndex = -1;
    std::vector<uint32_t> m_contacts;
    std::vector<Joint*> m_joints;
    void* m_user = nullptr;
};

struct TouchPoint
{
    Vec3 localA, localB;          // on the bodies, to find the point again
    Vec3 point;
    float separation = 0.f;
    float normalImpulse = 0.f;    // of the last substep, for the next step to start from
    float stepImpulse = 0.f;      // over the whole step
    uint32_t id = 0;
};
struct TouchPatch
{
    Vec3 normal { 0.f };          // from a to b
    Vec3 frictionImpulse { 0.f };
    float twistImpulse = 0.f;
    int count = 0;
    TouchPoint points[4];
};
struct Contact
{
    Body* a = nullptr;
    Body* b = nullptr;
    float friction = 0.f, restitution = 0.f;
    bool used = false, touching = false, responds = false, separated = false;
    int patchCount = 0;
    std::vector<TouchPatch> patches;
};

enum class JointType : uint8_t { Fixed, Point, Hinge, Slider, ConeTwist, SixDof };
struct JointSettings
{
    JointType type = JointType::Fixed;
    Body* a = nullptr;               // null: the world
    Body* b = nullptr;
    Pose frameA, frameB;             // in the bodies' (the world's) frame
    bool bodiesCollide = false;
    // Lower above upper: free. Equal: locked.
    // SixDof: position of b along the axes of frame A, and the angles by
    // which frame A is turned seen from frame B (as Bullet and PMX count).
    // Slider: x only. Hinge: angular z only, of b seen from a.
    Vec3 linearLower { 0.f }, linearUpper { 0.f };
    Vec3 angularLower { 0.f }, angularUpper { 0.f };
    // SixDof springs toward zero: N/m and Nm/rad.
    Vec3 linearStiffness { 0.f }, angularStiffness { 0.f };
    Vec3 linearDamping { 0.f }, angularDamping { 0.f };
    bool dampingIsRatio = false;     // one: comes to rest without swinging over
    // ConeTwist: largest turns about y, z (an elliptic cone) and x.
    float swingY = 0.f, swingZ = 0.f, twist = 0.f;
    bool poseMotor = false;          // ConeTwist: turns b to this rotation in frame A
    Quat poseTarget { 1.f, 0.f, 0.f, 0.f };
    float poseTorque = 0.f;
    // Slider along x, hinge about z.
    bool linearMotor = false, angularMotor = false;
    float linearSpeed = 0.f, linearForce = 0.f, angularSpeed = 0.f, angularTorque = 0.f;
};

struct WorldSettings
{
    // Each step is solved in this many short ones: more make stiffer joints and stacks.
    int substeps = 8;
    float contactHertz = 120.f, contactDamping = 10.f, pushSpeed = 3.f;
    float jointHertz = 120.f, jointDamping = 2.f;
    float slop = .0005f;             // overlap that keeps resting contacts alive
    float margin = .02f;             // contacts are known this far ahead
    float restitutionSpeed = .5f;    // slower impacts do not bounce
    float sleepSpeed = .05f, sleepSeconds = .5f;
    bool allowSleep = true;
};

struct RayHit
{
    Body* body = nullptr;            // null: a soft body
    Vec3 point { 0.f }, normal { 0.f };
    float fraction = 0.f;
};

struct WorldStatistics
{
    int bodies = 0, awakeBodies = 0, contacts = 0, touchingContacts = 0, patches = 0, colors = 0;
    double broadMs = 0, narrowMs = 0, prepareMs = 0, solveMs = 0, finishMs = 0, softMs = 0;
};

class World
{
public:
    World();
    ~World();
    World(const World&) = delete;
    World& operator=(const World&) = delete;

    WorldSettings settings;
    ParallelRunner parallel;
    // Friction and restitution of a pair, instead of the product of both. Called from any thread.
    std::function<void(const Body&, const Body&, float& friction, float& restitution)> surfacePair;
    Vec3 softGravity { 0.f, -9.81f, 0.f };

    Body* CreateBody(const BodySettings& settings);
    void DestroyBody(Body* body);
    Joint* CreateJoint(const JointSettings& settings);
    void DestroyJoint(Joint* joint);
    SoftBody* CreateSoftBody(SoftBodySettings settings);
    void DestroySoftBody(SoftBody* soft);

    void Step(float seconds);

    // Hits come in no particular order. A body is asked when it and the mask
    // share a layer and it collides with layer one.
    void RayCast(const Vec3& from, const Vec3& delta, uint32_t mask, std::vector<RayHit>& hits) const;
    void SphereCast(const Vec3& from, const Vec3& delta, float radius, uint32_t mask, std::vector<RayHit>& hits) const;

    template <class F> void ForEachContact(F&& visit) const
    {
        for (const Contact& contact : m_contacts) if (contact.used && contact.touching) visit(contact);
    }
    const Contact& GetContact(uint32_t index) const { return m_contacts[index]; }
    const WorldStatistics& Statistics() const { return m_statistics; }
    const std::vector<Body*>& Bodies() const { return m_bodies; }   // holds null for free places

private:
    friend class Body;
    friend class SoftBody;
    friend class Joint;
    struct SolverBody;
    struct SolverBodyInput;
    struct Solver;

    void QueueMoved(Body& body);
    void PlaceProxy(Body& body);
    void ForgetContacts(Body& body, bool wakeOthers);
    void RemoveContact(uint32_t index);
    bool MayCollide(const Body& a, const Body& b) const;
    void FindPairs();
    void UpdateContact(Contact& contact, float seconds) const;
    void UpdateContacts(float seconds);
    void UpdateIslands();
    void Solve(float seconds);
    void StopAtSurfaces(Body& body, const Vec3& from, float seconds);
    void StepSoftBodies(float seconds);

    std::vector<Body*> m_bodies;
    std::vector<uint32_t> m_freeBodies;
    std::vector<Joint*> m_joints;
    std::vector<SoftBody*> m_softBodies;
    std::vector<Contact> m_contacts;
    std::vector<uint32_t> m_freeContacts;
    std::unordered_map<uint64_t, uint32_t> m_pairs;
    std::vector<Body*> m_moved;
    BoundsTree m_still, m_moving;    // static bodies, and all others
    std::unique_ptr<Solver> m_solver;
    WorldStatistics m_statistics;
};
}
