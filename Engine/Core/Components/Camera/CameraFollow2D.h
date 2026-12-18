#pragma once

#include "Core/Components/Component.h"
#include "Core/Components/ComponentReference.h"
#include "Core/Components/PropertyMacros.h"
#include <glm/glm.hpp>
#include <string>

namespace Engine::Components
{
// On a 2D camera's object: follows a target, keeps the view inside bounds, and shakes. The target may move inside
// the Dead Zone (a box round the view's centre, world units) without moving the camera; outside it the camera catches
// up over Smoothing seconds (0: at once). Look Ahead leads the target along its RigidBody2D's velocity. With Use Bounds
// the view's edges stay inside Bounds Min..Max (the camera's orthographic size and view shape give its extent).
// Shake(strength, seconds) shakes it, fading out; Shake Angle adds a twist. The camera's own z rotation turns the view
// (Angle, degrees).
class CameraFollow2D : public Engine::Core::Component
{
public:
    CameraFollow2D();

    PROPERTY(Inspector, EditAnywhere, Category = "Camera Follow 2D")
    Engine::Core::ComponentReference target { "Transform" };
    PROPERTY(Inspector, EditAnywhere, Category = "Camera Follow 2D")
    glm::vec3 offset { 0.f, 0.f, 0.f };
    PROPERTY(Inspector, EditAnywhere, Category = "Camera Follow 2D")
    glm::vec3 deadZone { 1.f, 1.f, 0.f };
    PROPERTY(Inspector, EditAnywhere, Category = "Camera Follow 2D", ClampMin = "0")
    float smoothing = 0.15f;
    // Seconds of the target's velocity to lead by (0: none).
    PROPERTY(Inspector, EditAnywhere, Category = "Camera Follow 2D", ClampMin = "0")
    float lookAhead = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Camera Follow 2D")
    bool useBounds = false;
    PROPERTY(Inspector, EditAnywhere, Category = "Camera Follow 2D")
    glm::vec3 boundsMin { -10.f, -10.f, 0.f };
    PROPERTY(Inspector, EditAnywhere, Category = "Camera Follow 2D")
    glm::vec3 boundsMax { 10.f, 10.f, 0.f };
    // The view's turn, degrees counterclockwise (written to the camera's rotation about z).
    PROPERTY(Inspector, EditAnywhere, Category = "Camera Follow 2D")
    float angle = 0.f;
    // Shakes a second.
    PROPERTY(Inspector, EditAnywhere, Category = "Camera Follow 2D", ClampMin = "0")
    float shakeFrequency = 25.f;
    // Degrees of twist at full shake.
    PROPERTY(Inspector, EditAnywhere, Category = "Camera Follow 2D", ClampMin = "0")
    float shakeAngle = 2.f;

    void Start() override;
    void Update() override;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;

    // Shakes up to strength world units, fading to nothing over seconds. A stronger shake replaces a weaker one.
    void Shake(float strength, float seconds);
    // Moves at once to the target (after a teleport or a scene cut).
    void SnapToTarget() { m_snap = true; }
    glm::vec2 GetFocus() const { return m_focus; }
    float GetShakeLeft() const { return m_shakeLeft; }
    std::string Describe() const;

private:
    glm::vec2 TargetPoint() const;
    glm::vec2 HalfView() const;

    glm::vec2 m_focus { 0.f };   // where the camera is, before shaking
    bool m_snap = true;
    float m_shakeStrength = 0.f, m_shakeDuration = 0.f, m_shakeLeft = 0.f, m_time = 0.f;
};
}
