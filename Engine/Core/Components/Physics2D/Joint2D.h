#pragma once

#include "Core/Components/Component.h"
#include "Core/Components/ComponentReference.h"
#include "Core/Components/PropertyMacros.h"
#include <glm/glm.hpp>
#include <string>

namespace Engine::Components
{
// Joins the RigidBody2D on this object (or its nearest parent with one) to another RigidBody2D, or to the
// world when Connected Body is empty (Physics2D::World):
//   Hinge     turns round the anchor; limits and motor in degrees
//   Slider    moves along Axis only; limits and motor in units
//   Distance  keeps the anchors Length apart (0: as they start), a rope with Min/Max, a spring with Frequency
//   Weld      holds them together (softly with Frequency)
//   Wheel     a wheel on a suspension along Axis: turns freely, springs along the axis; motor turns the wheel
// Anchor is in this object's local units, Connected Anchor in the connected object's (or the world's);
// Auto Connected Anchor puts it where Anchor starts.
class Joint2D : public Engine::Core::Component
{
public:
    Joint2D();
    bool RequiresUpdate() const override { return false; }

    // Hinge, Slider, Distance, Weld or Wheel.
    PROPERTY(Inspector, EditAnywhere, Category = "Joint 2D")
    std::string jointType = "Hinge";
    Engine::Core::ComponentReference connectedBody { "RigidBody2D" };
    PROPERTY(Inspector, EditAnywhere, Category = "Joint 2D")
    glm::vec3 anchor { 0.f, 0.f, 0.f };
    PROPERTY(Inspector, EditAnywhere, Category = "Joint 2D")
    bool autoConnectedAnchor = true;
    PROPERTY(Inspector, EditAnywhere, Category = "Joint 2D")
    glm::vec3 connectedAnchor { 0.f, 0.f, 0.f };
    // Slider and Wheel: the direction of travel, degrees from this object's x axis.
    PROPERTY(Inspector, EditAnywhere, Category = "Joint 2D")
    float axisAngle = 90.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Joint 2D")
    bool collideConnected = false;
    PROPERTY(Inspector, EditAnywhere, Category = "Joint 2D")
    bool enableLimit = false;
    // Hinge: degrees; Slider and Wheel: units along the axis; Distance: the shortest and longest length.
    PROPERTY(Inspector, EditAnywhere, Category = "Joint 2D")
    float lowerLimit = -45.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Joint 2D")
    float upperLimit = 45.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Joint 2D")
    bool enableMotor = false;
    // Hinge and Wheel: degrees a second; Slider and Distance: units a second.
    PROPERTY(Inspector, EditAnywhere, Category = "Joint 2D")
    float motorSpeed = 90.f;
    // The torque (Hinge, Wheel) or force (Slider, Distance) the motor may use.
    PROPERTY(Inspector, EditAnywhere, Category = "Joint 2D", ClampMin = "0")
    float maxMotorForce = 100.f;
    // Distance: the length to keep, 0 for the distance when it is made.
    PROPERTY(Inspector, EditAnywhere, Category = "Joint 2D", ClampMin = "0")
    float length = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Joint 2D")
    bool enableSpring = false;
    // A spring's (or a soft weld's) stiffness in oscillations a second, and its damping (1 stops without bouncing).
    PROPERTY(Inspector, EditAnywhere, Category = "Joint 2D", ClampMin = "0")
    float frequency = 4.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Joint 2D", ClampMin = "0")
    float dampingRatio = 0.7f;

    enum class Type { Hinge, Slider, Distance, Weld, Wheel };
    Type GetType() const;
    static const char* TypeName(Type type);

    // In play: the joint's angle (Hinge, radians) and the force it holds with, 0 without one.
    float GetAngle() const;
    glm::vec2 GetForce() const;

    void Deserialize(const JsonValue& value) override;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;

    // Physics2D::World's bookkeeping.
    uint64_t physicsSerial = 0;
};
}
