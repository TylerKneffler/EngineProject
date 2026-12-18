#include "Core/Components/Physics2D/CharacterController2D.h"
#include "Core/Components/Physics2D/Collider2D.h"
#include "Core/Components/Physics2D/RigidBody2D.h"
#include "Core/Components/Sprite/Sprite.h"
#include "Core/Diagnostics/EngineLog.h"
#include "Core/Input/InputActions.h"
#include "Core/Input/NativeInputSnapshot.h"
#include "Core/Physics2D/Physics2D.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Engine::Components
{
namespace
{
bool KeyDown(int key)
{
    return key > 0 && key < 256 && (Engine::Core::ReadNativeKeyState(key) & 0x8000) != 0;
}

}

CharacterController2D::CharacterController2D()
{
    SetTypeName(COMPONENT_TYPE_NAME(CharacterController2D));
    singlecomponent = true;
    RegisterField("moveSpeed", moveSpeed);
    RegisterFieldTooltip("moveSpeed", "Running speed, units a second.");
    RegisterField("groundAcceleration", groundAcceleration);
    RegisterFieldTooltip("groundAcceleration", "Speed gained or lost a second toward the wanted speed on the ground.");
    RegisterField("airAcceleration", airAcceleration);
    RegisterFieldTooltip("airAcceleration", "The same in the air: lower turns more slowly mid-jump.");
    RegisterField("jumpHeight", jumpHeight);
    RegisterFieldTooltip("jumpHeight", "How high a held jump goes, in units (with the scene's 2D gravity).");
    RegisterField("airJumps", airJumps);
    RegisterFieldTooltip("airJumps", "Extra jumps in the air: 1 is a double jump.");
    RegisterField("coyoteTime", coyoteTime);
    RegisterFieldTooltip("coyoteTime", "Seconds after leaving a ledge a jump still starts from the ground.");
    RegisterField("jumpBuffer", jumpBuffer);
    RegisterFieldTooltip("jumpBuffer", "Seconds a jump pressed just before landing waits for the ground.");
    RegisterField("jumpCut", jumpCut);
    RegisterFieldTooltip("jumpCut", "The rising speed kept when the jump key is let go early (0.5: half).");
    RegisterField("maxFallSpeed", maxFallSpeed);
    RegisterField("maxSlope", maxSlope);
    RegisterFieldTooltip("maxSlope", "The steepest ground it stands on, degrees.");
    RegisterField("groundDistance", groundDistance);
    RegisterFieldTooltip("groundDistance", "How far below the feet still counts as standing.");
    RegisterField("readKeys", readKeys);
    RegisterFieldTooltip("readKeys", "Run and jump with the keys. Off: only scripts drive it (SetMoveInput, Jump).");
    RegisterField("leftKey", leftKey);
    RegisterFieldTooltip("leftKey", "Virtual-key codes: 65 A, 68 D, 32 space, 37 left, 39 right, 38 up; 0 none.");
    RegisterField("rightKey", rightKey);
    RegisterField("jumpKey", jumpKey);
    RegisterField("alternateLeftKey", alternateLeftKey);
    RegisterField("alternateRightKey", alternateRightKey);
    RegisterField("alternateJumpKey", alternateJumpKey);
    RegisterField("moveAction", moveAction);
    RegisterFieldTooltip("moveAction", "An input action (scene setting input.actions) read with the keys: its value -1..1 runs. "
        "The default MoveX has A/D, the arrows and a controller's left stick.");
    RegisterField("jumpAction", jumpAction);
    RegisterFieldTooltip("jumpAction", "An input action for jumping, with the keys (the default Jump has Space and a controller's A).");
    RegisterField("flipSprite", flipSprite);
    RegisterFieldTooltip("flipSprite", "Mirror the object's Sprite to face where it runs.");
}

RigidBody2D* CharacterController2D::Body() const
{
    return Owner ? Owner->GetComponent<RigidBody2D>() : nullptr;
}

void CharacterController2D::ReleaseBody()
{
    if (RigidBody2D* body = Body()) body->gravityMultiplier = 1.f;
    m_grounded = false;
}

void CharacterController2D::Start()
{
    m_sinceGrounded = m_sinceJumpPressed = 1e6f;
    m_airJumpsLeft = airJumps;
    RigidBody2D* body = Body();
    const std::string name = Owner ? Owner->name : std::string();
    if (!body)
        Engine::Core::EngineLogOnce(Engine::Core::EngineLogLevel::Warning, "cc2d-body-" + name,
            "[Physics2D] " + name + ": the CharacterController2D needs a RigidBody2D (Dynamic) and a Collider2D on its object.");
    else if (body->GetType() != RigidBody2D::Type::Dynamic)
        Engine::Core::EngineLogOnce(Engine::Core::EngineLogLevel::Warning, "cc2d-type-" + name,
            "[Physics2D] " + name + ": the CharacterController2D moves a Dynamic RigidBody2D; this one is " + body->bodyType + ".");
    if (Owner)
        for (const auto* component : Owner->Components)
            if (const auto* collider = dynamic_cast<const Collider2D*>(component); collider && collider->friction > 0.f &&
                !collider->isTrigger)
            {
                char friction[32];
                std::snprintf(friction, sizeof(friction), "%g", collider->friction);
                Engine::Core::EngineLogOnce(Engine::Core::EngineLogLevel::Warning, "cc2d-friction-" + name,
                    "[Physics2D] " + name + ": its Collider2D has friction " + friction +
                    "; a character with friction sticks to walls it runs into mid-air (0 is usual).");
            }
}

bool CharacterController2D::FindGround(RigidBody2D& body, glm::vec2& normal, glm::vec2& platformVelocity) const
{
    const auto& world = Owner->GetScene()->GetPhysics2D();
    glm::vec2 minimum(0.f), maximum(0.f);
    if (!world.GetBodyBounds(body, minimum, maximum)) return false;
    const float minimumUp = std::cos(glm::radians(std::clamp(maxSlope, 0.f, 89.f)));
    const float inset = std::min(0.1f, (maximum.x - minimum.x) * 0.25f);
    const float startAbove = std::min(0.1f, (maximum.y - minimum.y) * 0.5f);
    bool found = false;
    float nearest = 1e9f;
    for (const float x : { minimum.x + inset, 0.5f * (minimum.x + maximum.x), maximum.x - inset })
    {
        const glm::vec2 origin(x, minimum.y + startAbove);
        for (const auto& hit : world.RaycastAll(origin, { 0.f, -1.f }, startAbove + groundDistance))
        {
            if (hit.body == &body || (hit.collider && hit.collider->isTrigger)) continue;
            if (hit.normal.y < minimumUp) continue;
            if (hit.distance < nearest)
            {
                nearest = hit.distance;
                normal = hit.normal;
                platformVelocity = hit.body && hit.body->GetType() != RigidBody2D::Type::Static
                    ? hit.body->GetVelocity() : glm::vec2(0.f);
                found = true;
            }
            break;
        }
    }
    return found;
}

void CharacterController2D::Update()
{
    if (!Owner || !Owner->GetScene()) return;
    RigidBody2D* body = Body();
    if (!body) return;
    const auto& world = Owner->GetScene()->GetPhysics2D();
    if (!world.BodyOf(*body)) return;   // the body is made at the first physics step
    if (!body->fixedRotation && !m_warned)
    {
        m_warned = true;
        Engine::Core::EngineLogOnce(Engine::Core::EngineLogLevel::Info, "cc2d-rotation-" + Owner->name,
            "[Physics2D] " + Owner->name + ": the CharacterController2D keeps its body upright (Fixed Rotation on the RigidBody2D does it for good).");
    }
    if (!body->fixedRotation) body->SetAngularVelocity(0.f);
    const float deltaTime = std::clamp(Owner->GetScene()->GetDeltaTime(), 0.f, 0.1f);
    if (deltaTime <= 0.f) return;

    // Input: keys and scripts.
    float move = m_scriptMove;
    bool jumpPressed = m_scriptJump, jumpHeld = m_scriptHold;
    m_scriptJump = false;
    if (readKeys && Owner->GetScene()->HasGameInput())
    {
        const auto& actions = Owner->GetScene()->GetInputActions();
        const float keys = (KeyDown(rightKey) || KeyDown(alternateRightKey) ? 1.f : 0.f) -
            (KeyDown(leftKey) || KeyDown(alternateLeftKey) ? 1.f : 0.f);
        // The keys, or the action when it says more (a stick part way; the same keys again add nothing).
        const float action = moveAction.empty() ? 0.f : actions.Value(moveAction);
        move += std::abs(action) > std::abs(keys) ? action : keys;
        const bool keyHeld = KeyDown(jumpKey) || KeyDown(alternateJumpKey) || (!jumpAction.empty() && actions.IsDown(jumpAction));
        jumpPressed = jumpPressed || (keyHeld && !m_jumpHeld);
        m_jumpHeld = keyHeld;
        jumpHeld = jumpHeld || keyHeld;
    }
    else m_jumpHeld = false;
    move = std::clamp(move, -1.f, 1.f);

    glm::vec2 normal(0.f, 1.f), platform(0.f);
    glm::vec2 velocity = body->GetVelocity();
    // Moving away from the ground (a jump's first frames) is not standing; running up a slope is.
    m_grounded = FindGround(*body, normal, platform) && glm::dot(velocity - platform, normal) <= 0.5f;
    m_groundNormal = m_grounded ? normal : glm::vec2(0.f, 1.f);
    if (m_grounded)
    {
        m_sinceGrounded = 0.f;
        m_airJumpsLeft = airJumps;
        m_rising = false;
    }
    else m_sinceGrounded += deltaTime;
    m_sinceJumpPressed = jumpPressed ? 0.f : m_sinceJumpPressed + deltaTime;

    // Running: toward the wanted speed, along the ground's slope, on top of a moving platform's.
    const float wanted = move * moveSpeed;
    const float acceleration = (m_grounded ? groundAcceleration : airAcceleration) * deltaTime;
    const float relative = velocity.x - (m_grounded ? platform.x : 0.f);
    const float next = relative + std::clamp(wanted - relative, -acceleration, acceleration);
    velocity.x = next + (m_grounded ? platform.x : 0.f);
    if (m_grounded && !m_rising)
    {
        // Along a slope: keep to the ground instead of launching off it or sliding down.
        const glm::vec2 along(normal.y, -normal.x);
        velocity.y = platform.y + (std::abs(along.x) > 1e-4f ? next * along.y / along.x : 0.f);
    }
    if (move != 0.f) m_facing = move > 0.f ? 1.f : -1.f;

    // Jumping.
    const glm::vec2 gravity(Owner->GetScene()->settings.physics2D.gravityX, Owner->GetScene()->settings.physics2D.gravityY);
    const float fall = std::max(std::abs(gravity.y * body->gravityScale), 0.01f);
    const bool canGroundJump = m_sinceGrounded <= coyoteTime;
    if (m_sinceJumpPressed <= jumpBuffer && (canGroundJump || m_airJumpsLeft > 0))
    {
        if (!canGroundJump) --m_airJumpsLeft;
        velocity.y = (m_grounded ? platform.y : 0.f) + std::sqrt(2.f * fall * std::max(jumpHeight, 0.f));
        m_sinceJumpPressed = m_sinceGrounded = 1e6f;
        m_grounded = false;
        m_rising = true;
    }
    if (m_rising && !jumpHeld && velocity.y > 0.f)
    {
        velocity.y *= std::clamp(jumpCut, 0.f, 1.f);
        m_rising = false;
    }
    if (velocity.y <= 0.f) m_rising = false;
    velocity.y = std::max(velocity.y, -std::abs(maxFallSpeed));
    body->SetVelocity(velocity);
    // Standing, the controller holds the body to the ground itself: gravity would only push it down slopes.
    body->gravityMultiplier = m_grounded && !m_rising ? 0.f : 1.f;

    if (flipSprite)
        if (auto* sprite = Owner->GetComponent<Sprite>(); sprite && move != 0.f) sprite->flipX = m_facing < 0.f;
}

std::string CharacterController2D::DescribeState() const
{
    char text[160];
    std::snprintf(text, sizeof(text), "%s, facing %s, ground normal %.2f,%.2f, air jumps left %d",
        m_grounded ? "grounded" : "in the air", m_facing < 0.f ? "left" : "right", m_groundNormal.x, m_groundNormal.y,
        m_airJumpsLeft);
    return text;
}
}
