#pragma once
#include "Core/Component.h"
#include <cstdint>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <unordered_map>

namespace Engine::Components
{
class AnimationBone;
class Skeleton;
// Lets a character whose mesh is the collider give way where it is hit: contacts bend the
// bones their skin hangs on. Beside a Skeleton with the mesh collider mode; the rigid body
// still moves the whole. Can also let the bones hang limp, each held by its joint.
class BoneContactResponse final : public Engine::Core::Component
{
public:
    BoneContactResponse();
    bool RequiresUpdate() const override { return false; }
    static constexpr float DefaultMaxBend = .35f, DefaultGroundedGravityScale = .02f;

    float strength = 8.f;               // of the push a contact gives a bone
    float damping = 7.f;
    float maxBend = DefaultMaxBend;     // radians away from the pose
    // For the bodies of IK bones that follow the pose:
    float impactThreshold = .5f;        // impulse a contact needs to turn them
    float groundedGravityScale = DefaultGroundedGravityScale;
    float torqueLimitPerMass = .015f;
    // Bones without such a body hang from their joints.
    bool limp = false;
    float limpGravity = 3.f;

    // After a physics step, over the time it took.
    void Apply(float stepSeconds);
    // The bones stay as they are; the next step starts from there.
    void Reset();
    uint64_t GetTorqueEvents() const { return m_torqueEvents; }
    // The one beside a skeleton, or null.
    static BoneContactResponse* Of(const Skeleton* skeleton);
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;

private:
    struct State
    {
        glm::quat baseRotation { 1.f, 0.f, 0.f, 0.f };
        glm::quat lastAppliedRotation { 1.f, 0.f, 0.f, 0.f };
        glm::vec3 offset { 0.f };
        glm::vec3 angularVelocity { 0.f };
        bool hasAppliedPose = false;
    };
    std::unordered_map<AnimationBone*, State> m_states;
    uint64_t m_torqueEvents = 0;
};
}
