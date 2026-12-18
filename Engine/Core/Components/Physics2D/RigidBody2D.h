#pragma once

#include "Core/Components/Component.h"
#include "Core/Components/PropertyMacros.h"
#include <glm/glm.hpp>
#include <string>

namespace Engine::Components
{
// A 2D body (Physics2D::World): Dynamic moves under gravity and contacts and drives the object's
// transform; Kinematic follows the transform (moved by scripts or animation) and pushes dynamic bodies;
// Static stays. Its shapes are the Collider2D components on the object and its children.
class RigidBody2D : public Engine::Core::Component
{
public:
    RigidBody2D();
    bool RequiresUpdate() const override { return false; }

    // Dynamic, Kinematic or Static.
    PROPERTY(Inspector, EditAnywhere, Category = "Rigid Body 2D")
    std::string bodyType = "Dynamic";
    PROPERTY(Inspector, EditAnywhere, Category = "Rigid Body 2D")
    float gravityScale = 1.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Rigid Body 2D", ClampMin = "0")
    float linearDamping = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Rigid Body 2D", ClampMin = "0")
    float angularDamping = 0.05f;
    // Never turns (characters).
    PROPERTY(Inspector, EditAnywhere, Category = "Rigid Body 2D")
    bool fixedRotation = false;
    // Continuous collision against other dynamic bodies: fast, small bodies (bullets).
    PROPERTY(Inspector, EditAnywhere, Category = "Rigid Body 2D")
    bool continuous = false;
    PROPERTY(Inspector, EditAnywhere, Category = "Rigid Body 2D")
    bool canSleep = true;
    // The velocity it starts with when play starts, world units a second.
    PROPERTY(Inspector, EditAnywhere, Category = "Rigid Body 2D")
    glm::vec3 startVelocity { 0.f, 0.f, 0.f };

    enum class Type { Dynamic, Kinematic, Static };
    Type GetType() const;
    static const char* TypeName(Type type);

    // In play: velocity and forces, world units. Before the body's first step they wait for it.
    glm::vec2 GetVelocity() const;
    void SetVelocity(const glm::vec2& velocity);
    float GetAngularVelocity() const;   // radians a second, counterclockwise
    void SetAngularVelocity(float radiansPerSecond);
    void AddForce(const glm::vec2& force);       // for the next step
    void AddImpulse(const glm::vec2& impulse);   // a change of momentum now
    void AddTorque(float torque);
    float GetMass() const;
    bool IsAwake() const;
    // Moves the body (and its object) there now, without sweeping through what lies between.
    void Teleport(const glm::vec2& position, float angle);

    void Deserialize(const JsonValue& value) override;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;

    // In play, not saved: a factor on Gravity Scale for controllers (the CharacterController2D turns gravity
    // off while it stands, so it does not creep down slopes).
    float gravityMultiplier = 1.f;

    // Physics2D::World's bookkeeping.
    uint64_t physicsSerial = 0;
    struct Pending
    {
        bool velocity = false, angularVelocity = false;
        glm::vec2 linear { 0.f };
        float angular = 0.f;
        glm::vec2 force { 0.f }, impulse { 0.f };
        float torque = 0.f;
        bool any() const { return velocity || angularVelocity || force != glm::vec2(0.f) ||
            impulse != glm::vec2(0.f) || torque != 0.f; }
    } pending;

private:
    uint64_t Body() const;
};
}
