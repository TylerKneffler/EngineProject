#pragma once

#include "Core/Components/Component.h"
#include "Core/Components/PropertyMacros.h"
#include <glm/glm.hpp>
#include <string>

namespace Engine::Components
{
class RigidBody2D;

// A platformer character on the RigidBody2D of its object (Dynamic; it keeps it from turning): runs with
// the left and right keys, jumps with the jump key. Ground is found with three short rays below the body's
// shapes (slopes up to Max Slope); a moving platform carries it. Jumps reach Jump Height (from the scene's
// 2D gravity), start a little after leaving a ledge (Coyote Time) or a little before landing (Jump Buffer),
// and end lower when the key is let go early. Keys are virtual-key codes (65 'A', 68 'D', 32 space; 0 none).
// Scripts may drive it instead (Read Keys off): SetMoveInput and Jump.
class CharacterController2D : public Engine::Core::Component
{
public:
    CharacterController2D();

    PROPERTY(Inspector, EditAnywhere, Category = "Character Controller 2D")
    float moveSpeed = 6.f;
    // Units a second gained (or lost) each second toward the wanted speed, on the ground and in the air.
    PROPERTY(Inspector, EditAnywhere, Category = "Character Controller 2D", ClampMin = "0")
    float groundAcceleration = 70.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Character Controller 2D", ClampMin = "0")
    float airAcceleration = 35.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Character Controller 2D", ClampMin = "0")
    float jumpHeight = 2.5f;
    // Extra jumps in the air (1: a double jump).
    PROPERTY(Inspector, EditAnywhere, Category = "Character Controller 2D", ClampMin = "0")
    int airJumps = 0;
    PROPERTY(Inspector, EditAnywhere, Category = "Character Controller 2D", ClampMin = "0")
    float coyoteTime = 0.1f;
    PROPERTY(Inspector, EditAnywhere, Category = "Character Controller 2D", ClampMin = "0")
    float jumpBuffer = 0.12f;
    // The rising speed kept when the jump key is let go early (0.5: half).
    PROPERTY(Inspector, EditAnywhere, Category = "Character Controller 2D", ClampMin = "0", ClampMax = "1")
    float jumpCut = 0.5f;
    PROPERTY(Inspector, EditAnywhere, Category = "Character Controller 2D", ClampMin = "0")
    float maxFallSpeed = 20.f;
    // The steepest ground, degrees.
    PROPERTY(Inspector, EditAnywhere, Category = "Character Controller 2D", ClampMin = "0", ClampMax = "89")
    float maxSlope = 50.f;
    // How far below the feet still counts as standing.
    PROPERTY(Inspector, EditAnywhere, Category = "Character Controller 2D", ClampMin = "0")
    float groundDistance = 0.08f;
    PROPERTY(Inspector, EditAnywhere, Category = "Character Controller 2D")
    bool readKeys = true;
    PROPERTY(Inspector, EditAnywhere, Category = "Character Controller 2D")
    int leftKey = 65;
    PROPERTY(Inspector, EditAnywhere, Category = "Character Controller 2D")
    int rightKey = 68;
    PROPERTY(Inspector, EditAnywhere, Category = "Character Controller 2D")
    int jumpKey = 32;
    // Second keys for the same (arrows: 37 left, 39 right, 38 up).
    PROPERTY(Inspector, EditAnywhere, Category = "Character Controller 2D")
    int alternateLeftKey = 37;
    PROPERTY(Inspector, EditAnywhere, Category = "Character Controller 2D")
    int alternateRightKey = 39;
    PROPERTY(Inspector, EditAnywhere, Category = "Character Controller 2D")
    int alternateJumpKey = 38;
    // Input actions (scene setting input.actions) read as well as the keys, for controllers; empty: none.
    PROPERTY(Inspector, EditAnywhere, Category = "Character Controller 2D")
    std::string moveAction = "MoveX";
    PROPERTY(Inspector, EditAnywhere, Category = "Character Controller 2D")
    std::string jumpAction = "Jump";
    // Mirror the object's Sprite to face where it runs.
    PROPERTY(Inspector, EditAnywhere, Category = "Character Controller 2D")
    bool flipSprite = true;

    void Start() override;
    void Update() override;
    void Disabled() override { ReleaseBody(); }
    void OnDestroy() override { ReleaseBody(); }

    // For scripts (with Read Keys off, or on top of the keys): -1..1 left to right, and a jump press;
    // HoldJump(false) cuts a rising jump short.
    void SetMoveInput(float value) { m_scriptMove = glm::clamp(value, -1.f, 1.f); }
    void Jump() { m_scriptJump = true; m_scriptHold = true; }
    void HoldJump(bool held) { m_scriptHold = held; }

    bool IsGrounded() const { return m_grounded; }
    float GetFacing() const { return m_facing; }
    glm::vec2 GetGroundNormal() const { return m_groundNormal; }
    std::string DescribeState() const;

private:
    RigidBody2D* Body() const;
    void ReleaseBody();   // gives the body its gravity back
    bool FindGround(RigidBody2D& body, glm::vec2& normal, glm::vec2& platformVelocity) const;

    float m_scriptMove = 0.f;
    bool m_scriptJump = false, m_scriptHold = false;
    bool m_grounded = false, m_jumpHeld = false, m_rising = false;
    float m_sinceGrounded = 1e6f, m_sinceJumpPressed = 1e6f;
    int m_airJumpsLeft = 0;
    float m_facing = 1.f;
    glm::vec2 m_groundNormal { 0.f, 1.f };
    bool m_warned = false;
};
}
