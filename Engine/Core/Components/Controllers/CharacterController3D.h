#pragma once

#include "Core/Component.h"
#include "Core/Components/PropertyMacros.h"
#include "Core/Physics/Physics.h"
#include <glm/glm.hpp>
#include <cstdint>
#include <optional>

namespace Engine::Core { class Object; }

namespace Engine::Components
{
// Moves its object as an upright capsule through the physics world: walls, slopes, steps, crouching and lying
// down, jumping, vaulting and riding moving bodies. The object's position is the feet.
//
// It reads no input. A script on the same object, placed before it, says each frame what is wanted (SetMoveVelocity,
// SetStance, SetLean, Jump, TryVault); this component's Update then moves the object. It needs no RigidBody; to let
// bodies and rays hit the character, give a child object a Kinematic RigidBody with a collider. Colliders on the
// object and its children are ignored by the movement.
//
// The capsule is tested as spheres stacked no further apart than its radius, through Physics::SweepSphereAll.
// Gravity is world -Y.
class CharacterController3D final : public Engine::Core::Component
{
public:
    enum class Stance { Standing = 0, Crouching = 1, Prone = 2 };

    CharacterController3D();

    PROPERTY(Inspector, EditAnywhere, Category = "Shape", ClampMin = "0.05")
    float radius = 0.3f;
    PROPERTY(Inspector, EditAnywhere, Category = "Shape", ClampMin = "0.1")
    float standingHeight = 1.82f;
    PROPERTY(Inspector, EditAnywhere, Category = "Shape", ClampMin = "0.1")
    float crouchingHeight = 1.25f;
    PROPERTY(Inspector, EditAnywhere, Category = "Shape", ClampMin = "0.1")
    float proneHeight = 0.62f;
    // The gap kept to surfaces.
    PROPERTY(Inspector, EditAnywhere, Category = "Shape", ClampMin = "0.001")
    float skinWidth = 0.025f;

    PROPERTY(Inspector, EditAnywhere, Category = "Stance", ClampMin = "0.01")
    float crouchSeconds = 0.3f;     // standing to crouching, or back
    PROPERTY(Inspector, EditAnywhere, Category = "Stance", ClampMin = "0.01")
    float proneSeconds = 0.8f;      // crouching to prone, or back

    PROPERTY(Inspector, EditAnywhere, Category = "Movement", ClampMin = "0")
    float groundAcceleration = 28.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Movement", ClampMin = "0")
    float groundDeceleration = 32.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Movement", ClampMin = "0")
    float airAcceleration = 4.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Movement", ClampMin = "0")
    float gravity = 9.81f;
    PROPERTY(Inspector, EditAnywhere, Category = "Movement", ClampMin = "0")
    float maximumFallSpeed = 55.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Movement", ClampMin = "0")
    float jumpSpeed = 3.1f;

    PROPERTY(Inspector, EditAnywhere, Category = "Ground", ClampMin = "0")
    float stepHeight = 0.35f;
    PROPERTY(Inspector, EditAnywhere, Category = "Ground", Range = "0, 89")
    float slopeLimit = 48.f;        // degrees
    // Stays on the ground over drops up to this (walking down stairs).
    PROPERTY(Inspector, EditAnywhere, Category = "Ground", ClampMin = "0")
    float snapDistance = 0.35f;
    PROPERTY(Inspector, EditAnywhere, Category = "Ground")
    bool rideMovingBodies = true;

    PROPERTY(Inspector, EditAnywhere, Category = "Lean", ClampMin = "0")
    float leanDistance = 0.32f;     // metres the head moves sideways at full lean
    PROPERTY(Inspector, EditAnywhere, Category = "Lean", ClampMin = "0.01")
    float leanSeconds = 0.28f;      // upright to full lean

    PROPERTY(Inspector, EditAnywhere, Category = "Vault")
    bool vaultEnabled = true;
    PROPERTY(Inspector, EditAnywhere, Category = "Vault", ClampMin = "0")
    float vaultReach = 0.75f;       // metres in front of the capsule
    PROPERTY(Inspector, EditAnywhere, Category = "Vault", ClampMin = "0")
    float vaultMaximumHeight = 1.3f;
    PROPERTY(Inspector, EditAnywhere, Category = "Vault", ClampMin = "0.05")
    float vaultSecondsPerMetre = 0.65f;

    // Impulse per second given to dynamic bodies walked into, per m/s of walking speed.
    PROPERTY(Inspector, EditAnywhere, Category = "Interaction", ClampMin = "0")
    float pushStrength = 12.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Interaction")
    int collisionMask = -1;

    // ---- What the character should do; kept until changed ------------------
    // World space, m/s; the vertical part is ignored.
    void SetMoveVelocity(const glm::vec3& velocity) { m_wanted = glm::vec3(velocity.x, 0.f, velocity.z); }
    // Standing up waits until there is room.
    void SetStance(Stance stance) { m_stance = stance; }
    // -1 (left) .. 1 (right), across the given world direction; walls shorten it.
    void SetLean(float amount, const glm::vec3& worldRight);
    // False in the air, while vaulting, or lying down.
    bool Jump();
    // Climbs onto (or over) an edge in front; false when there is none within reach.
    bool TryVault(const glm::vec3& worldDirection);
    void Teleport(const glm::dvec3& feet);

    // ---- State ---------------------------------------------------------------
    Stance GetWantedStance() const { return m_stance; }
    float GetHeight() const { return m_height; }
    // 0 standing, 1 crouching, 2 prone, and between while it changes.
    float GetStanceAmount() const { return m_stanceAmount; }
    // A stance change is held back by something overhead.
    bool IsHeadroomBlocked() const { return m_headroomBlocked; }
    const glm::vec3& GetVelocity() const { return m_velocity; }
    bool IsGrounded() const { return m_grounded; }
    const glm::vec3& GetGroundNormal() const { return m_groundNormal; }
    Engine::Core::Object* GetGroundObject() const { return m_groundObject; }
    bool IsVaulting() const { return m_vaulting; }
    float GetVaultProgress() const { return m_vaultTime; }
    float GetLean() const { return m_lean; }
    // The speed of the last landing (m/s, downwards positive), once: 0 when there was none since the last call.
    float ConsumeLanding();
    // Vertical metres the feet jumped by (steps, snapping), easing to 0. A camera subtracts it to climb smoothly.
    float GetStepOffset() const { return m_stepOffset; }

    bool WaitsForWorld() const override { return true; }
    void Start() override;
    void Update() override;
    void Simulate(float seconds);

private:
    struct Hit
    {
        float distance = 0.f;          // along the sweep, until the capsule is Skin Width from the surface
        glm::vec3 normal{0.f, 1.f, 0.f}, point{0.f};
        Engine::Core::Object* object = nullptr;
        RigidBody* body = nullptr;
    };

    bool Ignores(const Engine::Physics::Physics::RaycastHit& hit) const;
    std::optional<Hit> SweepSphere(const glm::vec3& center, const glm::vec3& direction, float distance) const;
    std::optional<Hit> SweepCapsule(const glm::vec3& feet, float height, const glm::vec3& direction, float distance) const;
    std::optional<Engine::Physics::Physics::RaycastHit> Ray(const glm::vec3& origin, const glm::vec3& direction,
        float distance) const;
    bool IsWalkable(const glm::vec3& normal) const;
    // The hit, or the face just past the edge that was hit, can be stood on.
    bool StandsOn(const Hit& hit, const glm::vec3& forward) const;
    glm::vec3 Slide(glm::vec3 feet, glm::vec3 motion, bool allowStep);
    bool TryStep(glm::vec3& feet, const glm::vec3& motion);
    void Push(const Hit& hit, const glm::vec3& direction);
    void UpdateStance(glm::vec3& feet, float seconds);
    void UpdateLean(const glm::vec3& feet, float seconds);
    void FindGround(glm::vec3& feet, float seconds);
    void RideGround(glm::vec3& feet);
    void UpdateVault(glm::vec3& feet, float seconds);
    float StanceHeight(float amount) const;

    glm::vec3 m_wanted{0.f}, m_velocity{0.f};
    Stance m_stance = Stance::Standing;
    float m_stanceAmount = 0.f, m_height = 1.82f;
    bool m_headroomBlocked = false;
    float m_leanWanted = 0.f, m_lean = 0.f;
    glm::vec3 m_leanRight{1.f, 0.f, 0.f};
    bool m_grounded = false, m_jumped = false;
    glm::vec3 m_groundNormal{0.f, 1.f, 0.f};
    Engine::Core::Object* m_groundObject = nullptr;
    uint64_t m_groundId = 0;          // the scene's id: the object may be gone by the next frame
    glm::dmat4 m_groundWorld{1.0};
    float m_landing = 0.f, m_stepOffset = 0.f, m_seconds = 0.f;
    bool m_vaulting = false;
    float m_vaultTime = 0.f, m_vaultSeconds = 1.f;
    glm::vec3 m_vaultFrom{0.f}, m_vaultTo{0.f}, m_vaultExit{0.f};
};
}
