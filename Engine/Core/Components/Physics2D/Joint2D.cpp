#include "Core/Components/Physics2D/Joint2D.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Physics2D/Physics2D.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include <algorithm>

namespace Engine::Components
{
namespace
{
constexpr const char* Types[] = { "Hinge", "Slider", "Distance", "Weld", "Wheel" };
constexpr int TypeCount = 5;
}

Joint2D::Joint2D()
{
    SetTypeName(COMPONENT_TYPE_NAME(Joint2D));
    RegisterField("jointType", jointType);
    RegisterFieldTooltip("jointType", "Hinge: turns round the anchor. Slider: moves along the axis. Distance: keeps a "
        "length (rope, spring). Weld: holds. Wheel: turns, springs along the axis.");
    RegisterField("connectedBody", connectedBody);
    RegisterFieldTooltip("connectedBody", "The other RigidBody2D. Empty: the joint holds this body to the world.");
    RegisterField("anchor", anchor);
    RegisterFieldTooltip("anchor", "Where the joint is, in this object's local units.");
    RegisterField("autoConnectedAnchor", autoConnectedAnchor);
    RegisterFieldTooltip("autoConnectedAnchor", "The connected anchor is where the anchor is when play starts.");
    RegisterField("connectedAnchor", connectedAnchor);
    RegisterFieldTooltip("connectedAnchor", "Where the joint is on the connected object (its local units), or in the world.");
    RegisterField("axisAngle", axisAngle);
    RegisterFieldTooltip("axisAngle", "Slider and Wheel: the direction of travel, degrees from this object's x axis.");
    RegisterField("collideConnected", collideConnected);
    RegisterField("enableLimit", enableLimit);
    RegisterField("lowerLimit", lowerLimit);
    RegisterFieldTooltip("lowerLimit", "Hinge: degrees. Slider and Wheel: units along the axis. Distance: the shortest length.");
    RegisterField("upperLimit", upperLimit);
    RegisterField("enableMotor", enableMotor);
    RegisterField("motorSpeed", motorSpeed);
    RegisterFieldTooltip("motorSpeed", "Hinge and Wheel: degrees a second. Slider and Distance: units a second.");
    RegisterField("maxMotorForce", maxMotorForce);
    RegisterFieldTooltip("maxMotorForce", "The torque (Hinge, Wheel) or force (Slider, Distance) the motor may use.");
    RegisterField("length", length);
    RegisterFieldTooltip("length", "Distance: the length to keep; 0 for the distance when play starts.");
    RegisterField("enableSpring", enableSpring);
    RegisterField("frequency", frequency);
    RegisterFieldTooltip("frequency", "A spring's stiffness in oscillations a second (Weld with Spring: a soft weld).");
    RegisterField("dampingRatio", dampingRatio);
    RegisterFieldTooltip("dampingRatio", "How fast the spring settles: 1 stops without bouncing.");
}

Joint2D::Type Joint2D::GetType() const
{
    for (int index = 0; index < TypeCount; ++index)
        if (jointType == Types[index]) return static_cast<Type>(index);
    return Type::Hinge;
}

const char* Joint2D::TypeName(Type type)
{
    return Types[static_cast<int>(type)];
}

float Joint2D::GetAngle() const
{
    return Owner && Owner->GetScene() ? Owner->GetScene()->GetPhysics2D().JointAngle(*this) : 0.f;
}

glm::vec2 Joint2D::GetForce() const
{
    return Owner && Owner->GetScene() ? Owner->GetScene()->GetPhysics2D().JointForce(*this) : glm::vec2(0.f);
}

void Joint2D::Deserialize(const JsonValue& value)
{
    Component::Deserialize(value);
    jointType = TypeName(GetType());
    maxMotorForce = std::max(maxMotorForce, 0.f);
    length = std::max(length, 0.f);
    frequency = std::max(frequency, 0.f);
    dampingRatio = std::max(dampingRatio, 0.f);
}

bool Joint2D::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    int selected = static_cast<int>(GetType());
    bool changed = false;
    if (ui.Combo("Joint Type", &selected, Types, TypeCount)) { jointType = Types[selected]; changed = true; }
    if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("jointType"));
    changed = DrawReferenceProperty(ui, "connectedBody", "Connected Body", connectedBody) || changed;
    const auto pair = [&](const char* label, glm::vec3& value, const char* field)
    {
        float values[3] = { value.x, value.y, 0.f };
        const bool edited = ui.DragFloat3(label, values, 0.01f);
        if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip(field));
        if (!edited) return false;
        value = { values[0], values[1], 0.f };
        return true;
    };
    changed = pair("Anchor", anchor, "anchor") || changed;
    changed = ui.Checkbox("Auto Connected Anchor", &autoConnectedAnchor) || changed;
    if (!autoConnectedAnchor) changed = pair("Connected Anchor", connectedAnchor, "connectedAnchor") || changed;
    const Type type = GetType();
    if (type == Type::Slider || type == Type::Wheel)
        changed = ui.DragFloat("Axis Angle", &axisAngle, 0.5f, -360.f, 360.f) || changed;
    if (type == Type::Distance) changed = ui.DragFloat("Length", &length, 0.01f, 0.f, 10000.f) || changed;
    changed = ui.Checkbox("Collide Connected", &collideConnected) || changed;
    if (type != Type::Weld)
    {
        changed = ui.Checkbox("Limit", &enableLimit) || changed;
        if (enableLimit)
        {
            changed = ui.DragFloat("Lower Limit", &lowerLimit, 0.1f) || changed;
            if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("lowerLimit"));
            changed = ui.DragFloat("Upper Limit", &upperLimit, 0.1f) || changed;
        }
        changed = ui.Checkbox("Motor", &enableMotor) || changed;
        if (enableMotor)
        {
            changed = ui.DragFloat("Motor Speed", &motorSpeed, 0.5f) || changed;
            if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("motorSpeed"));
            changed = ui.DragFloat("Max Motor Force", &maxMotorForce, 0.5f, 0.f, 1e6f) || changed;
        }
    }
    changed = ui.Checkbox("Spring", &enableSpring) || changed;
    if (enableSpring)
    {
        changed = ui.DragFloat("Frequency", &frequency, 0.05f, 0.f, 100.f) || changed;
        if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("frequency"));
        changed = ui.DragFloat("Damping Ratio", &dampingRatio, 0.01f, 0.f, 10.f) || changed;
    }
    if (Owner && Owner->GetScene())
        if (const std::string note = Owner->GetScene()->GetPhysics2D().JointNote(*this); !note.empty())
            ui.DisabledLabel(("This joint " + note + ".").c_str());
    return changed;
}
}
