#include "Core/Components/Physics2D/RigidBody2D.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Physics2D/Physics2D.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include <box2d/box2d.h>
#include <algorithm>

namespace Engine::Components
{
namespace
{
constexpr const char* Types[] = { "Dynamic", "Kinematic", "Static" };
}

RigidBody2D::RigidBody2D()
{
    SetTypeName(COMPONENT_TYPE_NAME(RigidBody2D));
    singlecomponent = true;
    RegisterField("bodyType", bodyType);
    RegisterFieldTooltip("bodyType", "Dynamic: moved by gravity and contacts. Kinematic: follows the transform and pushes "
        "dynamic bodies. Static: stays.");
    RegisterField("gravityScale", gravityScale);
    RegisterField("linearDamping", linearDamping);
    RegisterField("angularDamping", angularDamping);
    RegisterField("fixedRotation", fixedRotation);
    RegisterFieldTooltip("fixedRotation", "Never turns (characters).");
    RegisterField("continuous", continuous);
    RegisterFieldTooltip("continuous", "Continuous collision against other dynamic bodies, for fast small ones.");
    RegisterField("canSleep", canSleep);
    RegisterField("startVelocity", startVelocity);
    RegisterFieldTooltip("startVelocity", "The velocity when play starts (x, y), world units a second.");
}

RigidBody2D::Type RigidBody2D::GetType() const
{
    if (bodyType == "Kinematic") return Type::Kinematic;
    if (bodyType == "Static") return Type::Static;
    return Type::Dynamic;
}

const char* RigidBody2D::TypeName(Type type)
{
    return Types[static_cast<int>(type)];
}

void RigidBody2D::Deserialize(const JsonValue& value)
{
    Component::Deserialize(value);
    bodyType = TypeName(GetType());
    linearDamping = std::max(linearDamping, 0.f);
    angularDamping = std::max(angularDamping, 0.f);
}

bool RigidBody2D::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    int selected = static_cast<int>(GetType());
    bool changed = false;
    if (ui.Combo("Body Type", &selected, Types, 3)) { bodyType = Types[selected]; changed = true; }
    if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("bodyType"));
    if (GetType() == Type::Dynamic)
    {
        changed = ui.DragFloat("Gravity Scale", &gravityScale, 0.01f, -100.f, 100.f) || changed;
        changed = ui.DragFloat("Linear Damping", &linearDamping, 0.01f, 0.f, 100.f) || changed;
        changed = ui.DragFloat("Angular Damping", &angularDamping, 0.01f, 0.f, 100.f) || changed;
        changed = ui.Checkbox("Fixed Rotation", &fixedRotation) || changed;
        if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("fixedRotation"));
        changed = ui.Checkbox("Continuous", &continuous) || changed;
        if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("continuous"));
        changed = ui.Checkbox("Can Sleep", &canSleep) || changed;
    }
    if (GetType() != Type::Static)
    {
        float velocity[3] = { startVelocity.x, startVelocity.y, 0.f };
        if (ui.DragFloat3("Start Velocity", velocity, 0.05f))
        {
            startVelocity = { velocity[0], velocity[1], 0.f };
            changed = true;
        }
        if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("startVelocity"));
    }
    linearDamping = std::max(linearDamping, 0.f);
    angularDamping = std::max(angularDamping, 0.f);
    if (Owner && Owner->GetScene())
        if (const uint64_t body = Body())
        {
            const b2BodyId id = b2LoadBodyId(body);
            const b2Vec2 velocity = b2Body_GetLinearVelocity(id);
            char text[160];
            std::snprintf(text, sizeof(text), "Velocity %.2f, %.2f  mass %.2f  %s", velocity.x, velocity.y,
                b2Body_GetMass(id), b2Body_IsAwake(id) ? "awake" : "asleep");
            ui.Separator();
            ui.Label(text);
        }
    return changed;
}

uint64_t RigidBody2D::Body() const
{
    if (!Owner || !Owner->GetScene()) return 0;
    return Owner->GetScene()->GetPhysics2D().BodyOf(*this);
}

glm::vec2 RigidBody2D::GetVelocity() const
{
    if (const uint64_t body = Body())
    {
        const b2Vec2 velocity = b2Body_GetLinearVelocity(b2LoadBodyId(body));
        return { velocity.x, velocity.y };
    }
    return pending.velocity ? pending.linear : glm::vec2(startVelocity);
}

void RigidBody2D::SetVelocity(const glm::vec2& velocity)
{
    if (const uint64_t body = Body()) b2Body_SetLinearVelocity(b2LoadBodyId(body), { velocity.x, velocity.y });
    else { pending.velocity = true; pending.linear = velocity; }
}

float RigidBody2D::GetAngularVelocity() const
{
    if (const uint64_t body = Body()) return b2Body_GetAngularVelocity(b2LoadBodyId(body));
    return pending.angularVelocity ? pending.angular : 0.f;
}

void RigidBody2D::SetAngularVelocity(float radiansPerSecond)
{
    if (const uint64_t body = Body()) b2Body_SetAngularVelocity(b2LoadBodyId(body), radiansPerSecond);
    else { pending.angularVelocity = true; pending.angular = radiansPerSecond; }
}

void RigidBody2D::AddForce(const glm::vec2& force)
{
    if (const uint64_t body = Body()) b2Body_ApplyForceToCenter(b2LoadBodyId(body), { force.x, force.y }, true);
    else pending.force += force;
}

void RigidBody2D::AddImpulse(const glm::vec2& impulse)
{
    if (const uint64_t body = Body()) b2Body_ApplyLinearImpulseToCenter(b2LoadBodyId(body), { impulse.x, impulse.y }, true);
    else pending.impulse += impulse;
}

void RigidBody2D::AddTorque(float torque)
{
    if (const uint64_t body = Body()) b2Body_ApplyTorque(b2LoadBodyId(body), torque, true);
    else pending.torque += torque;
}

float RigidBody2D::GetMass() const
{
    const uint64_t body = Body();
    return body ? b2Body_GetMass(b2LoadBodyId(body)) : 0.f;
}

bool RigidBody2D::IsAwake() const
{
    const uint64_t body = Body();
    return body && b2Body_IsAwake(b2LoadBodyId(body));
}

void RigidBody2D::Teleport(const glm::vec2& position, float angle)
{
    if (!Owner) return;
    // The world follows a transform it did not write (Physics2D::World::Step) on its next step.
    const glm::mat4 world = Owner->transform.GetWorldMatrix();
    const float current = std::atan2(world[0][1], world[0][0]);
    const glm::vec2 delta = position - glm::vec2(world[3]);
    if (Owner->Parent)
    {
        const glm::mat4 parent = glm::inverse(Owner->Parent->transform.GetWorldMatrix());
        const glm::vec4 local = parent * glm::vec4(position, world[3].z, 1.f);
        Owner->transform.position.x = local.x;
        Owner->transform.position.y = local.y;
    }
    else
    {
        Owner->transform.position.x += delta.x;
        Owner->transform.position.y += delta.y;
    }
    Owner->transform.rotation.z += angle - current;
    Owner->transform.MarkDirty();
    if (const uint64_t body = Body())
        b2Body_SetTransform(b2LoadBodyId(body), { position.x, position.y }, b2MakeRot(angle));
}
}
