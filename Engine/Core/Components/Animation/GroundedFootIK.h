#pragma once

#include "Core/Component.h"
#include <vector>
#include <cstdint>
#include <glm/glm.hpp>

namespace Engine::Core { class Object; }
namespace Engine::Components
{
class RigidBody;
// Adds a bounded two-joint correction to the animated legs of a body, however many
// it has. The caller, a script, owns gait timing and root motion and names the
// legs; this component owns ground queries and the joint solve.
class GroundedFootIK final : public Engine::Core::Component
{
public:
    struct Leg
    {
        Engine::Core::Object* upper = nullptr;
        Engine::Core::Object* lower = nullptr;
        Engine::Core::Object* foot = nullptr;
        glm::vec3 plantedPoint { 0.f };
        glm::vec3 supportLocalPoint { 0.f };
        RigidBody* supportBody = nullptr;
        bool planted = false;
        uint64_t plantSequence = 0;
        float plantAgeSeconds = 0.f;
        // Foot displacement from the animated pose, as a percentage of the
        // animated upper-to-lower-to-foot chain length for this frame.
        float lastPoseToIKPercent = 0.f;
    };

    GroundedFootIK();
    // World units above and below a foot that the ground is looked for in.
    float probeAbove = 2.f, probeBelow = 2.5f;
    void SetLeg(unsigned index, Engine::Core::Object* upper,
        Engine::Core::Object* lower, Engine::Core::Object* foot);
    void Clear();
    bool SampleGround(const glm::vec3& position,
        const Engine::Core::Object& character, glm::vec3& point) const;
    // One phase for each leg, normalized to [0,1); a leg without one is left alone.
    // supportFraction controls stance duration.
    // Ground queries ignore the moving character and accept any upward-facing
    // static or kinematic collider.
    void Solve(Engine::Core::Object& character,
        const std::vector<float>& phases, float supportFraction,
        float footClearance, float influence, float deltaSeconds);
    size_t LegCount() const { return m_legs.size(); }
    const Leg& GetLeg(unsigned index) const { return m_legs.at(index); }

private:
    bool FindGround(const glm::vec3& position, const Engine::Core::Object& character,
        glm::vec3& point, RigidBody*& body) const;
    static void RotateToward(Engine::Core::Object& joint,
        const glm::vec3& foot, const glm::vec3& target, float weight);
    std::vector<Leg> m_legs;
};
}
