#include "Core/Components/Camera/CameraFollow2D.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Camera/ParallaxLayer2D.h"
#include "Core/Components/Physics2D/RigidBody2D.h"
#include "Core/Components/Transform.h"
#include "Core/Diagnostics/EngineLog.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Engine::Components
{
CameraFollow2D::CameraFollow2D()
{
    SetTypeName(COMPONENT_TYPE_NAME(CameraFollow2D));
    singlecomponent = true;
    RegisterField("target", target);
    RegisterFieldTooltip("target", "The object to follow. Empty: the camera stays where it is (bounds, shake and angle still apply).");
    RegisterField("offset", offset);
    RegisterFieldTooltip("offset", "Where the view's centre sits from the target, world units (x,y).");
    RegisterField("deadZone", deadZone);
    RegisterFieldTooltip("deadZone", "Width and height of the box round the view's centre the target moves in without moving the camera.");
    RegisterField("smoothing", smoothing);
    RegisterFieldTooltip("smoothing", "Seconds the camera takes to catch up (about two thirds of the way); 0: at once.");
    RegisterField("lookAhead", lookAhead);
    RegisterFieldTooltip("lookAhead", "Leads the target by this many seconds of its RigidBody2D's velocity.");
    RegisterField("useBounds", useBounds);
    RegisterField("boundsMin", boundsMin);
    RegisterFieldTooltip("boundsMin", "The lower left corner the view's edges stay inside (x,y), with Use Bounds.");
    RegisterField("boundsMax", boundsMax);
    RegisterFieldTooltip("boundsMax", "The upper right corner the view's edges stay inside (x,y). A view bigger than the bounds centres on them.");
    RegisterField("angle", angle);
    RegisterFieldTooltip("angle", "The view's turn in degrees, counterclockwise: written to the camera's rotation about z.");
    RegisterField("shakeFrequency", shakeFrequency);
    RegisterField("shakeAngle", shakeAngle);
    RegisterFieldTooltip("shakeAngle", "Degrees of twist at full shake (Shake(strength, seconds) from scripts, `camera2d shake`).");
}

void CameraFollow2D::Start()
{
    m_snap = true;
    m_shakeLeft = m_shakeStrength = 0.f;
    m_time = 0.f;
    if (Owner) m_focus = glm::vec2(Owner->transform.position.x, Owner->transform.position.y);
    if (Owner && !Owner->GetComponent<Camera>())
        Engine::Core::EngineLogOnce(Engine::Core::EngineLogLevel::Warning, "camera-follow-2d:" + Owner->name,
            "[Camera2D] " + Owner->name + ": CameraFollow2D moves the object it is on; put it on the camera's object.");
}

void CameraFollow2D::Shake(float strength, float seconds)
{
    if (strength <= 0.f || seconds <= 0.f) return;
    const float current = m_shakeDuration > 0.f ? m_shakeStrength * m_shakeLeft / m_shakeDuration : 0.f;
    if (strength < current) return;
    m_shakeStrength = strength;
    m_shakeDuration = m_shakeLeft = seconds;
}

glm::vec2 CameraFollow2D::TargetPoint() const
{
    auto* followed = target.IsAssigned() ? Engine::Core::ResolveComponentReference<Engine::Components::Transform>(Owner, target) : nullptr;
    if (!followed || !followed->Owner) return m_focus;
    const glm::vec3 position = followed->Owner->transform.GetWorldPosition();
    glm::vec2 point = glm::vec2(position) + glm::vec2(offset);
    if (lookAhead > 0.f)
        if (const auto* body = followed->Owner->GetComponent<RigidBody2D>()) point += body->GetVelocity() * lookAhead;
    return point;
}

glm::vec2 CameraFollow2D::HalfView() const
{
    const Camera* camera = Owner ? Owner->GetComponent<Camera>() : nullptr;
    if (!camera) return glm::vec2(0.f);
    const float halfHeight = std::max(camera->orthographicSize, 0.01f);
    return { halfHeight * camera->GetViewportAspect(16.f / 9.f), halfHeight };
}

void CameraFollow2D::Update()
{
    if (!Owner || !Owner->GetScene()) return;
    const float deltaTime = std::max(Owner->GetScene()->GetDeltaTime(), 0.f);
    m_time += deltaTime;
    const glm::vec2 goal = TargetPoint();
    if (m_snap)
    {
        m_focus = goal;
        m_snap = false;
    }
    else
    {
        // The target outside the dead zone pulls the centre until it is back on the zone's edge.
        const glm::vec2 half = glm::max(glm::vec2(deadZone), glm::vec2(0.f)) * 0.5f;
        const glm::vec2 difference = goal - m_focus;
        glm::vec2 wanted = m_focus;
        for (int axis = 0; axis < 2; ++axis)
        {
            if (difference[axis] > half[axis]) wanted[axis] = goal[axis] - half[axis];
            else if (difference[axis] < -half[axis]) wanted[axis] = goal[axis] + half[axis];
        }
        const float blend = smoothing > 0.f ? 1.f - std::exp(-deltaTime / smoothing) : 1.f;
        m_focus += (wanted - m_focus) * blend;
    }
    if (useBounds)
    {
        const glm::vec2 half = HalfView();
        const glm::vec2 low = glm::min(glm::vec2(boundsMin), glm::vec2(boundsMax));
        const glm::vec2 high = glm::max(glm::vec2(boundsMin), glm::vec2(boundsMax));
        for (int axis = 0; axis < 2; ++axis)
            m_focus[axis] = high[axis] - low[axis] <= 2.f * half[axis] ? 0.5f * (low[axis] + high[axis])
                : std::clamp(m_focus[axis], low[axis] + half[axis], high[axis] - half[axis]);
    }
    glm::vec2 shake(0.f);
    float twist = 0.f;
    if (m_shakeLeft > 0.f)
    {
        m_shakeLeft = std::max(m_shakeLeft - deltaTime, 0.f);
        const float fade = m_shakeDuration > 0.f ? m_shakeLeft / m_shakeDuration : 0.f;
        const float amount = m_shakeStrength * fade * fade;
        const float phase = m_time * shakeFrequency * 6.2831853f;
        // Sums of unrelated sines: irregular, but smooth and the same in every run.
        shake = amount * glm::vec2(0.6f * std::sin(phase) + 0.4f * std::sin(phase * 2.37f + 1.3f),
            0.6f * std::sin(phase * 1.13f + 2.1f) + 0.4f * std::sin(phase * 2.71f + 0.4f));
        twist = shakeAngle * fade * fade * std::sin(phase * 0.91f + 0.7f);
    }
    Owner->transform.position.x = m_focus.x + shake.x;
    Owner->transform.position.y = m_focus.y + shake.y;
    Owner->transform.rotation.z = glm::radians(angle + twist);
    // Layers follow the camera where it now is, whatever order the components update in.
    ParallaxLayer2D::FollowCamera(*Owner->GetScene(), *Owner);
}

std::string CameraFollow2D::Describe() const
{
    char text[200];
    std::snprintf(text, sizeof(text), "focus %.3f,%.3f, angle %g, shake %.2f s left", m_focus.x, m_focus.y, angle, m_shakeLeft);
    return text;
}

bool CameraFollow2D::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    bool changed = DrawReferenceProperty(ui, "target", "Target", target);
    const auto tip = [&](const char* key) { if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip(key)); };
    const auto pair = [&](const char* label, const char* key, glm::vec3& value, float speed)
    {
        float edited[3] = { value.x, value.y, 0.f };
        if (ui.DragFloat3(label, edited, speed)) { value = { edited[0], edited[1], 0.f }; changed = true; }
        tip(key);
    };
    pair("Offset", "offset", offset, 0.05f);
    pair("Dead Zone", "deadZone", deadZone, 0.05f);
    changed = ui.DragFloat("Smoothing", &smoothing, 0.01f, 0.f, 10.f) || changed;
    tip("smoothing");
    changed = ui.DragFloat("Look Ahead", &lookAhead, 0.01f, 0.f, 5.f) || changed;
    tip("lookAhead");
    changed = ui.Checkbox("Use Bounds", &useBounds) || changed;
    if (useBounds)
    {
        pair("Bounds Min", "boundsMin", boundsMin, 0.1f);
        pair("Bounds Max", "boundsMax", boundsMax, 0.1f);
    }
    changed = ui.DragFloat("Angle", &angle, 0.5f, -360.f, 360.f) || changed;
    tip("angle");
    changed = ui.DragFloat("Shake Frequency", &shakeFrequency, 0.5f, 0.f, 200.f) || changed;
    changed = ui.DragFloat("Shake Angle", &shakeAngle, 0.1f, 0.f, 90.f) || changed;
    tip("shakeAngle");
    if (ui.Button("Test Shake")) Shake(0.3f, 0.5f);
    if (ui.IsItemHovered()) ui.Tooltip("In play: a 0.3 unit shake for half a second.");
    return changed;
}
}
