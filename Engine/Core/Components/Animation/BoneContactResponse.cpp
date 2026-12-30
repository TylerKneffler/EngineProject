#include "Core/Components/Animation/BoneContactResponse.h"
#include "Core/Components/Animation/AnimationBone.h"
#include "Core/Components/Animation/IKBone.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Components/Physics/MeshObjectCollider.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Scene/Object.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

namespace Engine::Components
{
namespace
{
std::string LowerJointType(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(),
        [](unsigned char character) { return static_cast<char>(
            std::tolower(character)); });
    return value;
}

void ClampJointAxis(float& angle, float& velocity, float limit)
{
    const float bounded = std::clamp(angle, -std::max(limit, 0.f),
        std::max(limit, 0.f));
    if (angle != bounded && velocity * angle > 0.f)
        velocity = 0.f;
    angle = bounded;
}

glm::vec3 ParentLocalTorque(const Engine::Core::Object* bone,
    const glm::vec3& worldTorque)
{
    if (!bone || !bone->Parent) return worldTorque;
    glm::mat3 basis(bone->Parent->transform.GetWorldMatrix());
    for (int column = 0; column < 3; ++column)
    {
        const float length = glm::length(basis[column]);
        if (length > 1e-6f) basis[column] /= length;
    }
    return glm::transpose(basis) * worldTorque;
}
}

BoneContactResponse::BoneContactResponse()
{
    SetTypeName(COMPONENT_TYPE_NAME(BoneContactResponse));
    singlecomponent = true;
    RegisterField("strength", strength);
    RegisterFieldTooltip("strength", "How hard a contact pushes the bones its skin hangs on.");
    RegisterField("damping", damping);
    RegisterField("maxBend", maxBend);
    RegisterFieldTooltip("maxBend", "How far a bone may turn away from its pose, in radians.");
    RegisterField("limp", limp, "Limp");
    RegisterFieldTooltip("limp", "Bones without an IK body hang from their joints while the rigid body is dynamic.");
    RegisterField("limpGravity", limpGravity, "Limp");
    RegisterField("impactThreshold", impactThreshold, "IK Bodies");
    RegisterFieldTooltip("impactThreshold", "The impulse a contact needs to turn a bone that has a body of its own.");
    RegisterField("groundedGravityScale", groundedGravityScale, "IK Bodies");
    RegisterField("torqueLimitPerMass", torqueLimitPerMass, "IK Bodies");
}

BoneContactResponse* BoneContactResponse::Of(const Skeleton* skeleton)
{ return skeleton && skeleton->Owner ? skeleton->Owner->GetComponent<BoneContactResponse>() : nullptr; }

bool BoneContactResponse::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    const Skeleton* skeleton = Owner ? Owner->GetComponent<Skeleton>() : nullptr;
    if (!skeleton) ui.DisabledLabel("Belongs on an object with a Skeleton.");
    else if (!skeleton->UsesMeshCollider()) ui.DisabledLabel("Works while the Skeleton's collision is set to Mesh Collider.");
    return Component::DrawProperties(ui);
}

void BoneContactResponse::Reset()
{
    m_states.clear();
    m_torqueEvents = 0;
}

void BoneContactResponse::Apply(float stepSeconds)
{
    const Skeleton* skeleton = Owner ? Owner->GetComponent<Skeleton>() : nullptr;
    MeshObjectCollider* collider = skeleton && skeleton->UsesMeshCollider()
        ? skeleton->ResolveMeshCollider() : nullptr;
    RigidBody* rootBody = collider && collider->Owner
        ? collider->Owner->GetComponent<RigidBody>() : nullptr;
    if (!collider || !collider->collisionEnabled ||
        !rootBody)
    {
        Reset();
        return;
    }
    if (!std::isfinite(stepSeconds) || stepSeconds <= 0.f) return;
    const float dt = std::min(stepSeconds, 0.1f);
    const auto& bones = skeleton->ResolveBones();
    for (auto it = m_states.begin();
        it != m_states.end();)
        if (std::find(bones.begin(), bones.end(), it->first) == bones.end())
            it = m_states.erase(it);
        else
            ++it;
    for (AnimationBone* bone : bones)
        if (bone && bone->Owner)
        {
            if (auto* joint = bone->Owner->GetComponent<IKBone>();
                joint && joint->IsSimulating() &&
                joint->UsesMeshColliderPoseOnly())
            {
                m_states.erase(bone);
                continue;
            }
            auto [it, inserted] = m_states.try_emplace(bone);
            const glm::quat current(bone->Owner->transform.rotation);
            // Animation or IK may have written a new pose since the last
            // physics step. Treat it as the new base while retaining the
            // accumulated contact bend.
            if (inserted || !it->second.hasAppliedPose ||
                std::abs(glm::dot(current,
                    it->second.lastAppliedRotation)) < 0.99999f)
                it->second.baseRotation = current;
        }

    if (limp && rootBody->bodyType == "Dynamic" &&
        rootBody->useGravity)
        for (AnimationBone* bone : bones)
        {
            if (!bone || !bone->Owner || !bone->GetParentBone()) continue;
            IKBone* joint = bone->Owner->GetComponent<IKBone>();
            if (!joint || !joint->connectToParent || joint->IsSimulating())
                continue;
            const glm::vec3 pivot = bone->Owner->transform.GetWorldPosition();
            glm::vec3 arm(0.f);
            unsigned childCount = 0;
            for (AnimationBone* child : bone->GetChildBones())
                if (child && child->Owner)
                {
                    arm += child->Owner->transform.GetWorldPosition() - pivot;
                    ++childCount;
                }
            if (childCount)
                arm *= 0.5f / childCount;
            else if (bone->GetParentBone()->Owner)
                arm = (pivot - bone->GetParentBone()->Owner->transform.GetWorldPosition()) * 0.5f;
            const glm::vec3 gravity = rootBody->GetGravityDirection() *
                (9.81f * std::max(rootBody->gravityScale, 0.f) *
                    std::max(joint->mass, 0.f));
            const glm::vec3 torque = ParentLocalTorque(bone->Owner,
                glm::cross(arm, gravity));
            if (std::isfinite(torque.x) && std::isfinite(torque.y) &&
                std::isfinite(torque.z))
                m_states[bone].angularVelocity += torque *
                    (std::max(limpGravity, 0.f) * dt);
        }

    glm::vec3 rootReaction(0.f);
    for (const MeshObjectCollider::Contact& contact : collider->GetContacts())
    {
        if (!contact.surfaceMapped || contact.normalImpulse <= 0.f) continue;
        glm::vec3 force = contact.impulseWorld;
        const float impulseLength = glm::length(force);
        const float impulseLimit = 5.f *
            std::max<unsigned>(contact.substepSamples, 1u);
        if (impulseLength > impulseLimit && impulseLength > 0.f)
            force *= impulseLimit / impulseLength;
        for (uint8_t index = 0; index < contact.boneWeightCount; ++index)
        {
            const MeshObjectCollider::BoneWeight& influence =
                contact.boneWeights[index];
            AnimationBone* bone = influence.bone;
            if (!bone || !bone->Owner || influence.weight <= 0.f ||
                std::find(bones.begin(), bones.end(), bone) == bones.end())
                continue;
            const glm::vec3 arm = contact.surfacePointWorld -
                bone->Owner->transform.GetWorldPosition();
            const glm::vec3 worldTorque = glm::cross(arm, force);
            if (auto* joint = bone->Owner->GetComponent<IKBone>();
                joint && joint->IsSimulating() &&
                joint->UsesMeshColliderPoseOnly())
            {
                if (contact.normalImpulse <=
                    std::max(impactThreshold, 0.f) *
                        std::max<unsigned>(contact.substepSamples, 1u))
                    continue;
                const glm::vec3 applied = joint->ApplyMeshContactTorque(worldTorque *
                    influence.weight *
                    std::max(strength, 0.f),
                    std::max(torqueLimitPerMass, 0.f));
                rootReaction -= applied;
                if (glm::dot(applied, applied) > 0.f)
                    ++m_torqueEvents;
                continue;
            }
            const glm::vec3 torque = ParentLocalTorque(bone->Owner,
                worldTorque);
            if (!std::isfinite(torque.x) || !std::isfinite(torque.y) ||
                !std::isfinite(torque.z))
                continue;
            m_states[bone].angularVelocity +=
                torque * influence.weight *
                std::max(strength, 0.f);
        }
    }
    if (rootBody->bodyType == "Dynamic" &&
        glm::dot(rootReaction, rootReaction) > 0.f)
        rootBody->AddAngularImpulse(rootReaction);

    for (auto& [bone, state] : m_states)
    {
        if (!bone || !bone->Owner) continue;
        const float speed = glm::length(state.angularVelocity);
        if (speed > 8.f)
            state.angularVelocity *= 8.f / speed;
        float spring = 0.f;
        float slowing = std::max(damping, 0.f);
        IKBone* joint = bone->Owner->GetComponent<IKBone>();
        const bool hasParentJoint = joint && joint->connectToParent &&
            bone->GetParentBone();
        const std::string jointType = hasParentJoint
            ? LowerJointType(joint->jointType) : std::string();
        if (jointType == "spring" && !joint->IsSimulating())
        {
            spring = std::max(joint->springStiffness, 0.f);
            slowing = std::max(slowing, 2.f * std::sqrt(spring) *
                std::clamp(joint->springDamping, 0.f, 1.f));
        }
        state.angularVelocity -= spring * state.offset * dt;
        state.angularVelocity *= std::exp(-slowing * dt);
        state.offset += state.angularVelocity * dt;
        if (jointType == "fixed")
        {
            state.offset = glm::vec3(0.f);
            state.angularVelocity = glm::vec3(0.f);
        }
        else if (jointType == "hinge")
        {
            ClampJointAxis(state.offset.x, state.angularVelocity.x, 0.f);
            ClampJointAxis(state.offset.y, state.angularVelocity.y, 0.f);
            ClampJointAxis(state.offset.z, state.angularVelocity.z,
                joint->hingeLimit);
        }
        else if (hasParentJoint)
        {
            ClampJointAxis(state.offset.x, state.angularVelocity.x,
                joint->twistLimit);
            ClampJointAxis(state.offset.y, state.angularVelocity.y,
                joint->swingLimit);
            ClampJointAxis(state.offset.z, state.angularVelocity.z,
                joint->swingLimit);
        }
        const float limit = std::max(maxBend, 0.f);
        const float bend = glm::length(state.offset);
        if (bend > limit && bend > 0.f)
        {
            state.offset *= limit / bend;
            state.angularVelocity *= 0.5f;
        }
        const float appliedBend = glm::length(state.offset);
        const glm::quat bendRotation = appliedBend > 1e-6f
            ? glm::angleAxis(appliedBend, state.offset / appliedBend)
            : glm::quat(1.f, 0.f, 0.f, 0.f);
        state.lastAppliedRotation = glm::normalize(
            bendRotation * state.baseRotation);
        state.hasAppliedPose = true;
        bone->Owner->transform.rotation = glm::eulerAngles(
            state.lastAppliedRotation);
    }
}
}
