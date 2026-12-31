#pragma once
#include "Core/Components/Script.h"
#include "Core/Components/Camera/CameraLateLatch.h"
#include "Core/Components/PropertyMacros.h"
#include "Core/Input/NativeInputSnapshot.h"
#include <glm/glm.hpp>

// FirstPersonController — simple free-look movement for a camera-bearing player.
// It uses the owning object's yaw/pitch transform and supports WASD movement,
// mouse look, and optional sprint.
class FirstPersonController : public Engine::Core::Script, public Engine::Components::CameraLateLatch
{
public:
    FirstPersonController();
    ~FirstPersonController() override;

    PROPERTY(Inspector, EditAnywhere, Category = "Movement")
    float moveSpeed = 4.f;

    PROPERTY(Inspector, EditAnywhere, Category = "Movement")
    float sprintMultiplier = 1.6f;

    PROPERTY(Inspector, EditAnywhere, Category = "Movement")
    float lookSensitivity = 0.0025f;

    PROPERTY(Inspector, EditAnywhere, Category = "Movement")
    bool invertY = false;

    PROPERTY(Inspector, EditAnywhere, Category = "Movement")
    bool lockCursor = true;
    // Set by an on-screen panel: frees the cursor for the UI
    // and stops mouse-look; the keys still move. Not serialized.
    bool pointerReleased = false;

    // Free flight for exploring large maps: no gravity, Space climbs, Shift
    // descends, Ctrl boosts by sprintMultiplier. Velocity eases toward the
    // input (flightResponse per second) for smooth, glide-like motion.
    PROPERTY(Inspector, EditAnywhere, Category = "Flight")
    bool flightMode = false;
    PROPERTY(Inspector, EditAnywhere, Category = "Flight", ClampMin = "0.5", ClampMax = "30")
    float flightResponse = 3.f;
    // Kept above terrain (any TerrainManager in the scene) so fast flight
    // cannot pass through ground whose colliders have not streamed in yet.
    PROPERTY(Inspector, EditAnywhere, Category = "Flight", ClampMin = "0")
    float flightGroundClearance = 1.5f;
    // Flight never goes below this world height (for example just above a
    // water surface). Very low values disable it.
    PROPERTY(Inspector, EditAnywhere, Category = "Flight")
    float flightMinimumHeight = -1.e9f;
    // Flight collides with the world (pushed by colliders, kept above the terrain); off: no
    // collision at all (the body's collision is suspended while flying).
    PROPERTY(Inspector, EditAnywhere, Category = "Flight")
    bool flightCollides = true;
    // Virtual-key code toggling between walking (gravity, colliders) and flight while playing
    // (0: no key). 'V' = 86.
    PROPERTY(Inspector, EditAnywhere, Category = "Flight")
    int toggleFlightKey = 0;

    // Walking (flight off) speeds in m/s: walkSpeed (0: moveSpeed), runSpeed with Shift held
    // (0: walkSpeed x sprintMultiplier); flight keeps moveSpeed and sprintMultiplier.
    PROPERTY(Inspector, EditAnywhere, Category = "Walking", ClampMin = "0")
    float walkSpeed = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Walking", ClampMin = "0")
    float runSpeed = 0.f;
    // Upward speed (m/s) of a jump with Space while standing on something; 0: no jumping.
    PROPERTY(Inspector, EditAnywhere, Category = "Walking", ClampMin = "0")
    float jumpSpeed = 0.f;

    void Start() override;
    void Update() override;
    void Disabled() override;
    bool WaitsForWorld() const override { return true; }
    // Mouse look for the newest input, for the pipelined frame's late latch.
    bool LateLatchLook(glm::vec3& forward, glm::vec3& up) const override;

private:
    bool m_wasPointerReleased = false;
    void UpdateLook();
    // The look anchor and this tick's mouse delta (raw counts, else the
    // cursor's offset from the anchor); reads only the input snapshot.
    bool ReadLookDelta(Engine::Core::NativePoint& lookAnchor, float& deltaX, float& deltaY) const;
    struct LookResult
    {
        glm::vec3 forward{0.f, 0.f, 1.f}, cameraUp{0.f, 1.f, 0.f}, worldPosition{0.f};
        glm::mat3 worldBasis{1.f};   // the body's upright basis (yaw only)
        bool hasBody = false;
    };
    // The look after (deltaX, deltaY) from lookForward; changes nothing.
    void ComputeLook(const glm::vec3& lookForward, float deltaX, float deltaY, LookResult& look) const;
    void UpdateMovement(float deltaTime);
    void SetCursorLock(bool locked);
    bool IsApplicationFocused() const;
    bool GetLookAnchor(Engine::Core::NativePoint& anchor) const;
    static bool IsKeyDown(int virtualKey);

    bool m_cursorLocked = false;
    bool m_inputSuspended = false;
    bool m_leftMouseWasDown = false;
    bool m_hasLastCursorPosition = false;
    Engine::Core::NativePoint m_lastCursorPosition{};
    bool m_hasLookForward = false;
    glm::vec3 m_lookForward { 0.f, 0.f, 1.f };
    bool m_hasBodyFrame = false;
    glm::mat3 m_lastBodyBasis { 1.f };
    glm::vec3 m_flightVelocity { 0.f };
    void UpdateFlight(float deltaTime);
    // Flight on or off (the toggle key): gravity and collision set for the mode.
    void ApplyMode(bool flying);
    bool m_modeApplied = false, m_appliedFlying = false;
    bool m_gravityBeforeFlight = true;
    bool m_toggleWasDown = false;
    bool m_jumpWasDown = false;
};
