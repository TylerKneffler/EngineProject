#define GLM_ENABLE_EXPERIMENTAL
#include "Scripts/Controllers/FirstPersonController.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Physics/PrimitiveObjectCollider.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Input/NativeInputSnapshot.h"
#include "Core/Physics/Physics.h"
#include "Core/Serialization/SceneSerializer.h"
#include <algorithm>
#include <cstdio>
#include <optional>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtx/norm.hpp>

namespace
{
constexpr float kMaxPitch = 1.55f;

glm::vec3 SafeNormalize(const glm::vec3& value, const glm::vec3& fallback)
{
    const float lengthSquared = glm::dot(value, value);
    return lengthSquared > 1e-8f ? value / std::sqrt(lengthSquared) : fallback;
}

glm::vec3 PerpendicularForward(const glm::vec3& up)
{
    const glm::vec3 reference = std::abs(up.z) < 0.9f
        ? glm::vec3(0.f, 0.f, 1.f) : glm::vec3(1.f, 0.f, 0.f);
    return SafeNormalize(reference - up * glm::dot(reference, up),
        glm::vec3(1.f, 0.f, 0.f));
}

void SetSystemCursorVisible(bool visible)
{
    Engine::Core::RequestNativeCursorVisible(visible);
}
}

FirstPersonController::FirstPersonController()
{
    SetTypeName(COMPONENT_TYPE_NAME(FirstPersonController));
    RegisterField("moveSpeed", moveSpeed);
    RegisterField("sprintMultiplier", sprintMultiplier);
    RegisterField("lookSensitivity", lookSensitivity);
    RegisterField("invertY", invertY);
    RegisterField("lockCursor", lockCursor);
    RegisterField("flightMode", flightMode);
    RegisterField("flightResponse", flightResponse);
    RegisterField("flightGroundClearance", flightGroundClearance);
    RegisterField("flightMinimumHeight", flightMinimumHeight);
    RegisterField("flightCollides", flightCollides);
    RegisterField("toggleFlightKey", toggleFlightKey);
    RegisterField("walkSpeed", walkSpeed);
    RegisterField("runSpeed", runSpeed);
    RegisterField("jumpSpeed", jumpSpeed);
    RegisterFieldTooltip("flightCollides", "Flight collides with the world; off: no collision while flying.");
    RegisterFieldTooltip("toggleFlightKey", "Virtual-key code switching between walking and flight while playing "
        "(0: none; 86 = V).");
    RegisterFieldTooltip("walkSpeed", "Walking speed (m/s); 0 uses moveSpeed.");
    RegisterFieldTooltip("runSpeed", "Running speed with Shift (m/s); 0 uses walkSpeed x sprintMultiplier.");
    RegisterFieldTooltip("jumpSpeed", "Upward speed of a jump with Space when standing (m/s); 0: no jumping.");
}

FirstPersonController::~FirstPersonController()
{
    SetCursorLock(false);
}

void FirstPersonController::Disabled()
{
    m_inputSuspended = true;
    SetCursorLock(false);
    if (m_modeApplied && m_appliedFlying) ApplyMode(false);   // the body back as it was
    m_modeApplied = false;
}

void FirstPersonController::ApplyMode(bool flying)
{
    auto* body = Owner ? Owner->GetComponent<Engine::Components::RigidBody>() : nullptr;
    const bool wasFlying = m_modeApplied && m_appliedFlying;
    if (body && flying && !wasFlying)
    {
        m_gravityBeforeFlight = body->useGravity;
        body->useGravity = false;
        body->SetGravityDirection(body->GetGravityDirection());   // pushes the change to the body
        body->SetLinearVelocity(glm::vec3(0.f));
        if (!flightCollides) body->SetCollisionSuspended(true);
    }
    else if (body && !flying && wasFlying)
    {
        // Landing out of a no-collision flight inside the ground or a floor: the
        // collider's foot back on top of it. (The eye 1 m above the terrain left
        // the 1.65 m capsule sunk in the street, and it was pushed out downwards.)
        if (body->IsCollisionSuspended())
        {
            if (auto* scene = Owner->GetScene())
            {
                // Eye to the bottom of the collider (gravity is -Y in flight).
                double footOffset = -1.0;
                if (const auto* collider = Owner->GetComponent<Engine::Components::PrimitiveObjectCollider>())
                {
                    const std::string& shape = collider->shape;
                    const float halfHeight = shape == "Capsule" || shape == "Cylinder"
                        ? .5f * std::max(collider->height, shape == "Capsule" ? 2.f * collider->radius : 0.f)
                        : shape == "Sphere" || shape == "Circle" ? collider->radius : .5f * collider->size.y;
                    footOffset = (collider->center.y - halfHeight) *
                        glm::length(glm::vec3(Owner->transform.GetWorldMatrix()[1]));
                }
                const glm::dvec3 position = Owner->transform.GetWorldPositionD();
                const double foot = position.y + footOffset;
                // The first surface facing up from the eye down past the foot (street,
                // curb, building floor, bridge deck; not the floor above); else the terrain.
                std::optional<double> ground;
                const auto hits = scene->GetPhysics().RaycastAll(glm::vec3(position),
                    glm::vec3(0.f, -1.f, 0.f), .5f - static_cast<float>(footOffset));
                for (const auto& hit : hits)
                    if (hit.object != Owner && hit.rigidBody != body && hit.normal.y > .45f)
                    { ground = hit.point.y; break; }
                if (!ground)
                    for (auto* manager : scene->GetComponents<Engine::Components::TerrainManager>())
                    {
                        double height = 0.0;
                        if (manager->TryGetHeightAtWorldPosition(position, height)) { ground = height; break; }
                    }
                constexpr double kLandingGap = .05;
                if (ground && foot < *ground + kLandingGap)
                    Owner->transform.position.y += *ground + kLandingGap - foot;
            }
            body->SetCollisionSuspended(false);
        }
        body->useGravity = m_gravityBeforeFlight;
        body->SetGravityDirection(body->GetGravityDirection());
        body->SetLinearVelocity(glm::vec3(0.f));
    }
    m_flightVelocity = glm::vec3(0.f);
    m_modeApplied = true;
    m_appliedFlying = flying;
}

namespace
{
struct FirstPersonControllerRegistration
{
    FirstPersonControllerRegistration()
    {
        Engine::Serialization::RegisterComponentType<FirstPersonController>("FirstPersonController");
    }
};

FirstPersonControllerRegistration g_registration;
}

void FirstPersonController::Start()
{
    m_hasLookForward = false;
    m_hasBodyFrame = false;
    const bool focused = IsApplicationFocused();
    m_inputSuspended = !focused;
    m_leftMouseWasDown = IsKeyDown(VK_LBUTTON);
    SetCursorLock(lockCursor && focused);
}

void FirstPersonController::Update()
{
    if (!Owner)
        return;

    const float dt = Owner->GetScene()
        ? Owner->GetScene()->GetDeltaTime() : 0.f;
    // The body's gravity and collision follow the mode whether or not input is
    // ours yet: a benchmark never gives it, and the player fell under gravity
    // from an airborne start while the scene was in flight mode.
    if (!m_modeApplied || m_appliedFlying != flightMode)
        ApplyMode(flightMode);

    const bool focused = IsApplicationFocused();
    // Read both bits in one call. The transition bit preserves a quick
    // down/up click even when the window message queue is fully drained before
    // this update, while the high bit still tracks a held button.
    const SHORT leftMouseState = Engine::Core::ReadNativeKeyState(VK_LBUTTON);
    const bool leftMouseDown = (leftMouseState & 0x8000) != 0;
    const bool leftMousePressed = (leftMouseState & 0x0001) != 0;
    if (pointerReleased && focused)
    {
        // A UI has the pointer: no look, keys still move.
        if (m_cursorLocked) SetCursorLock(false);
        m_wasPointerReleased = true;
        m_leftMouseWasDown = leftMouseDown;
        UpdateMovement(dt);
        return;
    }
    if (m_wasPointerReleased)
    {
        m_wasPointerReleased = false;
        m_inputSuspended = false;
        SetCursorLock(lockCursor && focused);
    }
    if (!focused || IsKeyDown(VK_ESCAPE))
    {
        m_inputSuspended = true;
        SetCursorLock(false);
        m_leftMouseWasDown = leftMouseDown;
        return;
    }

    if (m_inputSuspended)
    {
        // Focus loss and Escape deliberately require a fresh click before the
        // controller can own the pointer again. This prevents Alt+Tab or the
        // Windows key from immediately snapping the cursor back on return.
        const bool clickedAfterRelease = leftMousePressed ||
            (leftMouseDown && !m_leftMouseWasDown);
        m_leftMouseWasDown = leftMouseDown;
        const bool viewportAcquired = Owner->GetScene() &&
            Owner->GetScene()->IsGameplayInputManaged();
        if (!viewportAcquired && !clickedAfterRelease)
            return;
        m_inputSuspended = false;
        SetCursorLock(lockCursor);
    }
    else
    {
        m_leftMouseWasDown = leftMouseDown;
    }

    // The walk/flight toggle (on the key's press).
    const bool toggleDown = toggleFlightKey > 0 && IsKeyDown(toggleFlightKey);
    if (toggleDown && !m_toggleWasDown)
    {
        flightMode = !flightMode;
        std::printf("[FirstPersonController] %s\n", flightMode ?
            (flightCollides ? "flying" : "flying (no collision)") : "walking");
    }
    m_toggleWasDown = toggleDown;

    UpdateLook();
    if (m_inputSuspended)
        return;
    UpdateMovement(dt);
}

bool FirstPersonController::ReadLookDelta(POINT& lookAnchor, float& deltaX, float& deltaY) const
{
    if (!GetLookAnchor(lookAnchor))
        return false;
    POINT cursor{};
    if (!Engine::Core::ReadNativeCursorPosition(cursor))
        return false;
    // Polling an absolute cursor eventually produces no movement at a monitor
    // edge. Treat the client centre as a relative-input anchor and restore it
    // after every sample, giving mouse-look an unlimited range while capture
    // is active. Focus loss still releases capture in Update().
    // Raw mouse counts when the window gets them: every movement, no pointer
    // acceleration. The cursor offset misses whatever moves between the input
    // capture and the re-centring after the update (several ms a frame).
    long rawX = 0, rawY = 0;
    const bool raw = Engine::Core::ReadNativeRawMouseDelta(rawX, rawY);
    deltaX = static_cast<float>(raw ? rawX : cursor.x - lookAnchor.x);
    deltaY = static_cast<float>(raw ? rawY : cursor.y - lookAnchor.y);
    return true;
}

void FirstPersonController::ComputeLook(const glm::vec3& lookForward, float deltaX, float deltaY,
    LookResult& look) const
{
    auto* body = Owner->GetComponent<Engine::Components::RigidBody>();
    const glm::vec3 gravityDown = body
        ? body->GetGravityDirection() : glm::vec3(0.f, -1.f, 0.f);
    const glm::vec3 gravityUp = -gravityDown;
    const glm::mat4 ownerWorld = Owner->transform.GetWorldMatrix();
    look.worldPosition = glm::vec3(ownerWorld[3]);
    look.hasBody = body != nullptr;
    glm::vec3 forward = lookForward;

    // Portal traversal intentionally remaps the body's whole gravity frame
    // after controller update. Carry that external frame change into the
    // stored view direction on the following tick. Ordinary collision
    // impulses cannot enter this path because the capsule's rotation is
    // locked and the controller publishes the same upright basis each frame.
    if (body)
    {
        const glm::vec3 currentBodyForward = SafeNormalize(
            glm::vec3(ownerWorld[2]) - gravityUp *
                glm::dot(glm::vec3(ownerWorld[2]), gravityUp),
            PerpendicularForward(gravityUp));
        const glm::vec3 currentBodyRight = SafeNormalize(
            glm::cross(gravityUp, currentBodyForward),
            glm::cross(gravityUp, PerpendicularForward(gravityUp)));
        glm::mat3 currentBodyBasis(1.f);
        currentBodyBasis[0] = currentBodyRight;
        currentBodyBasis[1] = gravityUp;
        currentBodyBasis[2] = currentBodyForward;
        if (m_hasBodyFrame)
            forward = SafeNormalize(
                currentBodyBasis * glm::transpose(m_lastBodyBasis) * forward,
                currentBodyForward);
    }

    // Windows cursor X grows to the right. A positive rotation around the
    // gravity-up axis turns the engine's +Z forward direction to the right.
    if (deltaX != 0.f)
        forward = SafeNormalize(glm::angleAxis(deltaX * lookSensitivity,
            gravityUp) * forward, forward);
    glm::vec3 right = SafeNormalize(glm::cross(gravityUp, forward),
        SafeNormalize(glm::vec3(ownerWorld[0]),
            glm::cross(gravityUp, PerpendicularForward(gravityUp))));

    const float currentPitch = std::asin(std::clamp(
        glm::dot(forward, gravityUp), -1.f, 1.f));
    // Screen Y grows downward. Around the camera-right axis, a negative
    // rotation looks up, so the raw delta already provides conventional
    // mouse-look. Flip it only when the explicit Invert Y option is enabled.
    const float pitchDelta = (invertY ? -1.f : 1.f) * deltaY *
        lookSensitivity;
    const float targetPitch = std::clamp(currentPitch + pitchDelta,
        -kMaxPitch, kMaxPitch);
    if (deltaY != 0.f)
        forward = SafeNormalize(glm::angleAxis(targetPitch - currentPitch, right) *
            forward, forward);
    right = SafeNormalize(glm::cross(gravityUp, forward), right);
    look.forward = forward;
    look.cameraUp = SafeNormalize(glm::cross(forward, right), gravityUp);

    // Pitch changes the view only. Keep the physical capsule aligned to its
    // gravity frame so stair and ledge contacts cannot roll or spin it.
    const glm::vec3 bodyForward = SafeNormalize(forward - gravityUp *
        glm::dot(forward, gravityUp), PerpendicularForward(gravityUp));
    const glm::vec3 bodyRight = SafeNormalize(
        glm::cross(gravityUp, bodyForward), right);
    look.worldBasis = glm::mat3(1.f);
    look.worldBasis[0] = bodyRight;
    look.worldBasis[1] = gravityUp;
    look.worldBasis[2] = bodyForward;
}

bool FirstPersonController::LateLatchLook(glm::vec3& forward, glm::vec3& up) const
{
    // Update's gates (pointer released, focus, Escape, suspended input) and
    // UpdateLook's own: only a look the next update applies.
    if (!Owner || !m_cursorLocked || pointerReleased || m_inputSuspended ||
        !m_hasLastCursorPosition || !m_hasLookForward ||
        !IsApplicationFocused() || IsKeyDown(VK_ESCAPE))
        return false;
    POINT lookAnchor{};
    float deltaX = 0.f, deltaY = 0.f;
    if (!ReadLookDelta(lookAnchor, deltaX, deltaY) || (deltaX == 0.f && deltaY == 0.f))
        return false;
    LookResult look;
    ComputeLook(m_lookForward, deltaX, deltaY, look);
    forward = look.forward;
    up = look.cameraUp;
    return true;
}

void FirstPersonController::UpdateLook()
{
    if (!m_cursorLocked || !Owner)
        return;

    POINT lookAnchor{};
    float deltaX = 0.f, deltaY = 0.f;
    if (!ReadLookDelta(lookAnchor, deltaX, deltaY))
        return;

    if (!m_hasLastCursorPosition)
    {
        Engine::Core::RequestNativeCursorPosition(lookAnchor);
        m_lastCursorPosition = lookAnchor;
        m_hasLastCursorPosition = true;
        return;
    }

    Engine::Core::RequestNativeCursorPosition(lookAnchor);
    m_lastCursorPosition = lookAnchor;
    SetSystemCursorVisible(false);

    Engine::Components::Camera* camera =
        Owner->GetComponent<Engine::Components::Camera>();
    if (!m_hasLookForward)
    {
        const glm::mat4 ownerWorld = Owner->transform.GetWorldMatrix();
        const glm::vec3 worldPosition = glm::vec3(ownerWorld[3]);
        auto* body = Owner->GetComponent<Engine::Components::RigidBody>();
        const glm::vec3 gravityUp = body
            ? -body->GetGravityDirection() : glm::vec3(0.f, 1.f, 0.f);
        m_lookForward = camera && !camera->useTransformRotation
            ? SafeNormalize(camera->target - worldPosition,
                SafeNormalize(glm::vec3(ownerWorld[2]),
                    PerpendicularForward(gravityUp)))
            : SafeNormalize(glm::vec3(ownerWorld[2]),
                PerpendicularForward(gravityUp));
        m_hasLookForward = true;
    }

    LookResult look;
    ComputeLook(m_lookForward, deltaX, deltaY, look);
    m_lookForward = look.forward;
    const glm::quat worldRotation = glm::normalize(glm::quat_cast(look.worldBasis));
    if (look.hasBody)
    {
        auto* body = Owner->GetComponent<Engine::Components::RigidBody>();
        body->SetWorldPose(look.worldPosition, worldRotation);
        body->SetAngularVelocity(glm::vec3(0.f));
        m_lastBodyBasis = look.worldBasis;
        m_hasBodyFrame = true;
    }
    else
        Owner->transform.rotation = glm::eulerAngles(worldRotation);

    if (camera)
    {
        camera->useTransformRotation = false;
        // Camera::target is a world-space point. Keep it distant so movement
        // performed later in the physics tick cannot noticeably bend the view.
        camera->target = look.worldPosition + look.forward * 1000.f;
        camera->up = look.cameraUp;
    }
}

void FirstPersonController::UpdateFlight(float deltaTime)
{
    auto* body = Owner->GetComponent<Engine::Components::RigidBody>();
    if (body && body->useGravity) body->useGravity = false;
    const float moveX = static_cast<float>(IsKeyDown('D') || IsKeyDown(VK_RIGHT)) -
        static_cast<float>(IsKeyDown('A') || IsKeyDown(VK_LEFT));
    const float moveZ = static_cast<float>(IsKeyDown('W') || IsKeyDown(VK_UP)) -
        static_cast<float>(IsKeyDown('S') || IsKeyDown(VK_DOWN));
    const float moveY = static_cast<float>(IsKeyDown(VK_SPACE)) -
        static_cast<float>(IsKeyDown(VK_SHIFT));
    const float boost = IsKeyDown(VK_CONTROL) ? sprintMultiplier : 1.f;
    // Horizontal axes follow the view's heading; Space/Shift are world up.
    const glm::vec3 up(0.f, 1.f, 0.f);
    const glm::vec3 rawForward = glm::vec3(Owner->transform.GetWorldMatrix()[2]);
    const glm::vec3 forward = SafeNormalize(rawForward - up * glm::dot(rawForward, up),
        PerpendicularForward(up));
    const glm::vec3 right = SafeNormalize(glm::cross(up, forward),
        glm::cross(up, PerpendicularForward(up)));
    glm::vec3 input = forward * moveZ + right * moveX + up * moveY;
    if (glm::length2(input) > 1.f) input = glm::normalize(input);
    const glm::vec3 target = input * moveSpeed * boost;
    const float blend = 1.f - std::exp(-std::max(.5f, flightResponse) * deltaTime);
    m_flightVelocity += (target - m_flightVelocity) * blend;

    // No collision: straight through everything (no ground clearance, no floor).
    if (!flightCollides)
    {
        Owner->transform.position += glm::dvec3(m_flightVelocity * deltaTime);
        return;
    }
    // Ground clearance from the streamed terrain, independent of colliders.
    if (auto* scene = Owner->GetScene())
        for (auto* manager : scene->GetComponents<Engine::Components::TerrainManager>())
        {
            const glm::dvec3 next = Owner->transform.GetWorldPositionD() +
                glm::dvec3(m_flightVelocity) * static_cast<double>(deltaTime);
            double ground = 0.0;
            if (!manager->TryGetHeightAtWorldPosition(next, ground)) continue;
            // Climb back to the clearance within this step (physics owns the
            // transform when there is a rigid body, so steer by velocity).
            const double floor = ground + flightGroundClearance;
            if (next.y < floor && deltaTime > 0.f)
                m_flightVelocity.y = static_cast<float>(
                    (floor - Owner->transform.GetWorldPositionD().y) / deltaTime);
            break;
        }
    // Stay above the minimum height (water) as well as the ground.
    if (deltaTime > 0.f)
    {
        const double current = Owner->transform.GetWorldPositionD().y;
        const double next = current + static_cast<double>(m_flightVelocity.y) * deltaTime;
        if (next < flightMinimumHeight)
            m_flightVelocity.y = static_cast<float>((flightMinimumHeight - current) / deltaTime);
    }
    if (body) body->SetLinearVelocity(m_flightVelocity);
    else Owner->transform.position += m_flightVelocity * deltaTime;
}

void FirstPersonController::UpdateMovement(float deltaTime)
{
    if (!Owner)
        return;
    if (flightMode)
    {
        UpdateFlight(deltaTime);
        return;
    }

    const float moveX = static_cast<float>(IsKeyDown('D') || IsKeyDown(VK_RIGHT)) -
        static_cast<float>(IsKeyDown('A') || IsKeyDown(VK_LEFT));
    const float moveZ = static_cast<float>(IsKeyDown('W') || IsKeyDown(VK_UP)) -
        static_cast<float>(IsKeyDown('S') || IsKeyDown(VK_DOWN));
    const float walk = walkSpeed > 0.f ? walkSpeed : moveSpeed;
    const float run = runSpeed > 0.f ? runSpeed : walk * sprintMultiplier;
    const float speed = IsKeyDown(VK_SHIFT) ? run : walk;

    auto* body = Owner->GetComponent<Engine::Components::RigidBody>();
    const glm::vec3 gravityDown = body
        ? body->GetGravityDirection() : glm::vec3(0.f, -1.f, 0.f);
    const glm::vec3 gravityUp = -gravityDown;
    const glm::mat4 ownerWorld = Owner->transform.GetWorldMatrix();
    const glm::vec3 rawForward = glm::vec3(ownerWorld[2]);
    const glm::vec3 forward = SafeNormalize(rawForward - gravityUp *
        glm::dot(rawForward, gravityUp), PerpendicularForward(gravityUp));
    const glm::vec3 right = SafeNormalize(glm::cross(gravityUp, forward),
        glm::cross(gravityUp, PerpendicularForward(gravityUp)));
    const glm::vec3 movement = (forward * moveZ + right * moveX);

    if (glm::length2(movement) > 0.0001f)
    {
        const glm::vec3 direction = glm::normalize(movement);
        if (body)
        {
            glm::vec3 velocity = body->GetLinearVelocity();
            const glm::vec3 gravityVelocity = gravityDown *
                glm::dot(velocity, gravityDown);
            velocity = gravityVelocity + direction * speed;
            body->SetLinearVelocity(velocity);
        }
        else
        {
            Owner->transform.position += direction * speed * deltaTime;
        }
    }
    else if (body)
    {
        glm::vec3 velocity = body->GetLinearVelocity();
        velocity = gravityDown * glm::dot(velocity, gravityDown);
        body->SetLinearVelocity(velocity);
    }
    // Jump (Space pressed while standing on something).
    const bool jumpDown = IsKeyDown(VK_SPACE);
    if (body && jumpSpeed > 0.f && jumpDown && !m_jumpWasDown && body->IsGrounded())
    {
        glm::vec3 velocity = body->GetLinearVelocity();
        velocity += gravityUp * (jumpSpeed - glm::dot(velocity, gravityUp));
        body->SetLinearVelocity(velocity);
    }
    m_jumpWasDown = jumpDown;
}

void FirstPersonController::SetCursorLock(bool locked)
{
    if (m_cursorLocked == locked)
        return;
    m_cursorLocked = locked;
    if (locked)
    {
        POINT center{};
        if (GetLookAnchor(center))
        {
            Engine::Core::RequestNativeCursorPosition(center);
            m_lastCursorPosition = center;
            m_hasLastCursorPosition = true;
        }
        SetSystemCursorVisible(false);
    }
    else
    {
        m_hasLastCursorPosition = false;
        SetSystemCursorVisible(true);
    }
}

bool FirstPersonController::GetLookAnchor(POINT& anchor) const
{
    if (auto* input = Engine::Core::CurrentNativeInputSnapshot())
    {
        anchor = input->center;
        return input->hasCenter;
    }
    if (Owner && Owner->GetScene() && Owner->GetScene()->IsGameplayInputManaged())
    {
        const auto& position = Owner->GetScene()->GetGameplayInputAnchor();
        anchor = { static_cast<LONG>(position.x), static_cast<LONG>(position.y) };
        return true;
    }
    const HWND foreground = GetForegroundWindow();
    RECT clientRect{};
    if (!foreground || !GetClientRect(foreground, &clientRect))
        return false;
    anchor = { (clientRect.left + clientRect.right) / 2,
        (clientRect.top + clientRect.bottom) / 2 };
    return ClientToScreen(foreground, &anchor) != FALSE;
}

bool FirstPersonController::IsApplicationFocused() const
{
    if (Owner && Owner->GetScene() && !Owner->GetScene()->IsGameplayInputEnabled())
        return false;
    if (Engine::Core::CurrentNativeInputSnapshot())
        return Engine::Core::IsNativeInputFocused();
    const HWND foreground = GetForegroundWindow();
    if (!foreground || !GetFocus())
        return false;

    DWORD foregroundProcess = 0;
    GetWindowThreadProcessId(foreground, &foregroundProcess);
    return foregroundProcess == GetCurrentProcessId();
}

bool FirstPersonController::IsKeyDown(int virtualKey)
{
    return (Engine::Core::ReadNativeKeyState(virtualKey) & 0x8000) != 0;
}
