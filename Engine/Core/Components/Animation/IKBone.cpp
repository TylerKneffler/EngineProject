#include "Core/Components/Animation/IKBone.h"

#include "Core/Components/Animation/AnimationBone.h"
#include "Core/Components/Animation/BoneContactResponse.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Components/Animation/SkinnedMesh.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Physics/PrimitiveObjectCollider.h"
#include "Core/Components/Physics/MeshObjectCollider.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Scene/Object.h"
#include "Core/Physics/Internal/PhysicsInternal.h"
#include "Core/Physics/IPhysicsAdapter.h"
#include "Core/Scene/Scene.h"
#include <BulletCollision/CollisionShapes/btShapeHull.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/matrix_decompose.hpp>
#include <glm/gtx/quaternion.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>

namespace Engine::Components
{
namespace
{
std::string Lower(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(),
        [](unsigned char character)
        {
            return static_cast<char>(std::tolower(character));
        });
    return value;
}

glm::quat MatrixRotation(const glm::mat4& matrix)
{
    glm::mat3 basis(1.f);
    for (int column = 0; column < 3; ++column)
    {
        const glm::vec3 axis(matrix[column]);
        const float axisLength = glm::length(axis);
        if (axisLength > 0.00001f)
            basis[column] = axis / axisLength;
    }
    if (glm::determinant(basis) < 0.f)
        basis[0] = -basis[0];
    return glm::normalize(glm::quat_cast(basis));
}

btTransform RigidTransform(const glm::vec3& position, const glm::quat& rotation)
{
    btTransform result;
    result.setIdentity();
    result.setOrigin(Engine::Physics::ToBullet(position));
    result.setRotation(btQuaternion(rotation.x, rotation.y, rotation.z,
        rotation.w));
    return result;
}

glm::mat4 GlmTransform(const btTransform& transform)
{
    const btQuaternion value = transform.getRotation();
    const glm::quat rotation(value.w(), value.x(), value.y(), value.z());
    return glm::translate(glm::mat4(1.f),
        Engine::Physics::ToGlm(transform.getOrigin())) *
        glm::mat4_cast(rotation);
}
}

struct IKBone::Impl final : Engine::Physics::PhysicsComponentState
{
    btDynamicsWorld* world = nullptr;
    std::unique_ptr<btCollisionShape> shape;
    std::unique_ptr<btDefaultMotionState> motionState;
    std::unique_ptr<btRigidBody> body;
    std::unique_ptr<btTypedConstraint> constraint;
    IKBone* constraintParent = nullptr;
    btTransform bodyToBone;
    const PrimitiveObjectCollider* collider = nullptr;
    uint64_t colliderRevision = 0;
    bool poseOnlyCollision = false;
    bool poseOnlyAnchor = false;
    Skeleton* poseOnlySkeleton = nullptr;
    RigidBody* poseOnlyRootBody = nullptr;
    bool fittedSkinnedCollider = false;
    btTransform poseRootWorld;
};

std::unique_ptr<Engine::Physics::PhysicsComponentState> IKBone::MakeBulletState()
{
    return std::make_unique<Impl>();
}

void IKBone::BindBulletState(Engine::Physics::PhysicsComponentState* state)
{
    m_impl = static_cast<Impl*>(state);
}

IKBone::IKBone()
{
    SetTypeName(COMPONENT_TYPE_NAME(IKBone));
    singlecomponent = true;
    RegisterField("simulate", simulate, "IK Bone");
    RegisterField("poseOnlyWithMeshCollider", poseOnlyWithMeshCollider, "IK Bone");
    RegisterField("colliderReference", colliderReference, "IK Bone | Collider");
    RegisterField("mass", mass, "IK Bone | Body");
    RegisterField("friction", friction, "IK Bone | Body");
    RegisterField("linearDamping", linearDamping, "IK Bone | Body");
    RegisterField("angularDamping", angularDamping, "IK Bone | Body");
    RegisterField("meshPoseLinearDamping", meshPoseLinearDamping,
        "IK Bone | Body");
    RegisterField("meshPoseAngularDamping", meshPoseAngularDamping,
        "IK Bone | Body");
    RegisterField("initialLinearVelocity", initialLinearVelocity,
        "IK Bone | Body");
    RegisterField("initialAngularVelocity", initialAngularVelocity,
        "IK Bone | Body");
    RegisterField("connectToParent", connectToParent,
        "IK Bone | Joint");
    RegisterField("jointType", jointType, "IK Bone | Joint");
    RegisterField("swingLimit", swingLimit, "IK Bone | Joint");
    RegisterField("twistLimit", twistLimit, "IK Bone | Joint");
    RegisterField("hingeLimit", hingeLimit, "IK Bone | Joint");
    RegisterField("springStiffness", springStiffness,
        "IK Bone | Joint | Spring");
    RegisterField("springDamping", springDamping,
        "IK Bone | Joint | Spring");
    RegisterField("wiggleEnabled", wiggleEnabled, "IK Bone | Wiggle");
    RegisterField("wiggleStiffness", wiggleStiffness, "IK Bone | Wiggle");
    RegisterField("wiggleDamping", wiggleDamping, "IK Bone | Wiggle");
    RegisterField("wiggleMaxAngle", wiggleMaxAngle, "IK Bone | Wiggle");
    RegisterField("wiggleTipLength", wiggleTipLength, "IK Bone | Wiggle");
    RegisterField("collideWithParent", collideWithParent,
        "IK Bone | Joint");
}

IKBone::~IKBone()
{
    if (Owner && Owner->GetScene())
        Owner->GetScene()->GetPhysics().DestroyIKBone(*this);
    else
    {
        DestroyConstraint();
        DestroyBody();
    }
}

void IKBone::SetInfluence(float value)
{
    m_influence = std::clamp(value, 0.f, 1.f);
}

void IKBone::ResetWiggle()
{
    if (m_wiggleInitialized && Owner &&
        std::abs(glm::dot(glm::normalize(glm::quat(
            Owner->transform.rotation)), m_wiggleAppliedRotation)) > 0.99999f)
        Owner->transform.rotation = glm::eulerAngles(m_wiggleBaseRotation);
    m_wiggleInitialized = false;
    m_wiggleVelocity = glm::vec3(0.f);
}

void IKBone::ApplyWiggle(float stepSeconds)
{
    if (!Owner || !wiggleEnabled || !Owner->IsEnabledInHierarchy() ||
        IsSimulating() || Owner->transform.HasEditorOverride(
            Transform::EditorRotation))
    {
        ResetWiggle();
        return;
    }

    // AnimationManager writes the target pose before physics. If a bone has no
    // rotation channel, remove our previous result before sampling its target.
    glm::quat base = glm::normalize(glm::quat(Owner->transform.rotation));
    if (m_wiggleInitialized &&
        std::abs(glm::dot(base, m_wiggleAppliedRotation)) > 0.99999f)
    {
        base = m_wiggleBaseRotation;
        Owner->transform.rotation = glm::eulerAngles(base);
    }

    glm::vec3 localTip(std::max(wiggleTipLength, 0.001f), 0.f, 0.f);
    if (auto* bone = Owner->GetComponent<AnimationBone>())
        for (AnimationBone* child : bone->GetChildBones())
            if (child && child->Owner &&
                glm::length(child->Owner->transform.position) > 0.001f)
            {
                localTip = child->Owner->transform.position;
                break;
            }
    const glm::mat4 targetMatrix = Owner->transform.GetWorldMatrix();
    const glm::vec3 pivot(targetMatrix[3]);
    const glm::vec3 target = glm::vec3(targetMatrix *
        glm::vec4(localTip, 1.f));
    const float length = glm::length(target - pivot);
    if (length < 0.001f) return;

    if (!m_wiggleInitialized || stepSeconds <= 0.f ||
        glm::length(m_wiggleTip - target) > length * 4.f)
    {
        m_wiggleTip = target;
        m_wiggleVelocity = glm::vec3(0.f);
        m_wiggleInitialized = true;
    }
    else
    {
        const float dt = std::clamp(stepSeconds, 0.f, 0.1f);
        const int steps = std::max(1, static_cast<int>(std::ceil(dt / 0.008f)));
        const float substep = dt / steps;
        for (int i = 0; i < steps; ++i)
        {
            m_wiggleVelocity += (target - m_wiggleTip) *
                std::max(wiggleStiffness, 0.f) * substep;
            m_wiggleVelocity *= std::exp(-std::max(wiggleDamping, 0.f) *
                substep);
            m_wiggleTip += m_wiggleVelocity * substep;
        }
    }

    const glm::vec3 targetDirection = glm::normalize(target - pivot);
    glm::vec3 simulatedDirection = m_wiggleTip - pivot;
    if (glm::length(simulatedDirection) < 0.001f)
        simulatedDirection = targetDirection;
    else
        simulatedDirection = glm::normalize(simulatedDirection);
    const float angle = std::acos(std::clamp(glm::dot(targetDirection,
        simulatedDirection), -1.f, 1.f));
    const float limit = std::clamp(wiggleMaxAngle, 0.f, 3.14159f);
    if (angle > limit && angle > 0.f)
    {
        simulatedDirection = glm::normalize(glm::mix(targetDirection,
            simulatedDirection, limit / angle));
        m_wiggleVelocity *= 0.5f;
    }
    m_wiggleTip = pivot + simulatedDirection * length;

    const glm::quat worldBend = glm::rotation(targetDirection,
        simulatedDirection);
    const glm::quat parentRotation = Owner->Parent
        ? MatrixRotation(Owner->Parent->transform.GetWorldMatrix())
        : glm::quat(1.f, 0.f, 0.f, 0.f);
    const glm::quat worldBase = MatrixRotation(targetMatrix);
    m_wiggleBaseRotation = base;
    m_wiggleAppliedRotation = glm::normalize(glm::inverse(parentRotation) *
        worldBend * worldBase);
    Owner->transform.rotation = glm::eulerAngles(m_wiggleAppliedRotation);
}

bool IKBone::WantsSimulation() const
{
    if (!simulate || !Owner || !Owner->IsEnabledInHierarchy()) return false;
    const AnimationBone* bone = Owner->GetComponent<AnimationBone>();
    for (Object* ancestor = Owner; ancestor; ancestor = ancestor->Parent)
        if (auto* skeleton = ancestor->GetComponent<Skeleton>();
            skeleton && bone && skeleton->skinIndex == bone->skinIndex)
            return !skeleton->UsesMeshCollider() || poseOnlyWithMeshCollider;
    return true;
}

bool IKBone::UsesMeshColliderPoseOnly() const
{
    if (!poseOnlyWithMeshCollider || !Owner) return false;
    const AnimationBone* bone = Owner->GetComponent<AnimationBone>();
    for (Object* ancestor = Owner; ancestor; ancestor = ancestor->Parent)
        if (auto* skeleton = ancestor->GetComponent<Skeleton>();
            skeleton && bone && skeleton->skinIndex == bone->skinIndex)
            return skeleton->UsesMeshCollider();
    return false;
}

Engine::Core::Object* IKBone::FindSegmentChild(
    const std::string& childName) const
{
    if (!Owner)
        return nullptr;
    AnimationBone* hierarchyBone = Owner->GetComponent<AnimationBone>();
    if (!hierarchyBone)
        return nullptr;
    for (AnimationBone* child : hierarchyBone->GetChildBones())
        if (child && child->Owner &&
            ((!childName.empty() && child->Owner->name == childName) ||
                (childName.empty() && child->Owner->GetComponent<IKBone>())))
            return child->Owner;
    return nullptr;
}

IKBone* IKBone::FindParentIKBone() const
{
    AnimationBone* hierarchyBone = Owner
        ? Owner->GetComponent<AnimationBone>() : nullptr;
    for (AnimationBone* parent = hierarchyBone
            ? hierarchyBone->GetParentBone() : nullptr;
        parent; parent = parent->GetParentBone())
        if (parent->Owner)
            if (IKBone* bone = parent->Owner->GetComponent<IKBone>())
                return bone;
    return nullptr;
}

bool IKBone::EnsureBody()
{
    if (!WantsSimulation() || !Owner ||
        !Owner->GetScene() || !Owner->GetComponent<AnimationBone>())
        return IsSimulating();

    PrimitiveObjectCollider* collider = colliderReference.IsAssigned()
        ? Engine::Core::ResolveComponentReference<PrimitiveObjectCollider>(
            Owner, colliderReference) : nullptr;
    if (!colliderReference.IsAssigned())
        for (Component* component : Owner->Components)
            if (auto* candidate = dynamic_cast<PrimitiveObjectCollider*>(component);
                candidate && candidate->collisionEnabled)
            {
                collider = candidate;
                break;
            }
    if (!collider || collider->Owner != Owner || !collider->collisionEnabled)
    {
        if (IsSimulating()) DestroyBody();
        return false;
    }
    const bool poseOnlyCollision = UsesMeshColliderPoseOnly();
    const bool poseOnlyAnchor = poseOnlyCollision && !FindParentIKBone();
    m_impl->poseOnlySkeleton = nullptr;
    m_impl->poseOnlyRootBody = nullptr;
    if (poseOnlyCollision)
        for (Object* ancestor = Owner; ancestor; ancestor = ancestor->Parent)
            if (auto* skeleton = ancestor->GetComponent<Skeleton>();
                skeleton && skeleton->UsesMeshCollider())
            {
                m_impl->poseOnlySkeleton = skeleton;
                m_impl->poseOnlyRootBody = ancestor->GetComponent<RigidBody>();
                break;
            }
    if (IsSimulating() && m_impl->collider == collider &&
        m_impl->colliderRevision == collider->GetConfigurationRevision() &&
        m_impl->poseOnlyCollision == poseOnlyCollision &&
        m_impl->poseOnlyAnchor == poseOnlyAnchor)
        return true;
    if (IsSimulating()) DestroyBody();
    m_impl->fittedSkinnedCollider = false;

    const glm::mat4 boneMatrix = Owner->transform.GetWorldMatrix();
    const glm::vec3 bonePosition(boneMatrix[3]);
    const glm::quat boneRotation = MatrixRotation(boneMatrix);
    Engine::Core::Object* segmentChild = collider->alignToBoneChild
        ? FindSegmentChild(collider->childBone) : nullptr;
    glm::vec3 direction = boneRotation * glm::vec3(1.f, 0.f, 0.f);
    float segmentLength = std::max(collider->height, 0.f);
    if (segmentChild)
    {
        const glm::vec3 childPosition = segmentChild->transform.GetWorldPosition();
        const glm::vec3 delta = childPosition - bonePosition;
        if (glm::length(delta) > 0.00001f)
        {
            direction = glm::normalize(delta);
            if (segmentLength <= 0.f)
                segmentLength = glm::length(delta);
        }
    }

    const std::string shape = Lower(collider->shape);
    const float bodyRadius = std::max(collider->radius, 0.001f);
    const bool sphere = shape == "sphere" || shape == "circle" ||
        (shape == "capsule" && segmentLength <= 0.001f);
    const bool alongChild = collider->alignToBoneChild && !sphere &&
        (shape == "capsule" || shape == "cylinder");
    const glm::vec3 center = bonePosition +
        boneRotation * collider->center +
        (alongChild ? direction * segmentLength * 0.5f : glm::vec3(0.f));
    const glm::quat bodyRotation = alongChild ? glm::normalize(
        glm::rotation(glm::vec3(0.f, 1.f, 0.f), direction)) : boneRotation;
    const btTransform bodyWorld = RigidTransform(center, bodyRotation);
    const btTransform boneWorld = RigidTransform(bonePosition, boneRotation);

    if (sphere)
        m_impl->shape = std::make_unique<btSphereShape>(bodyRadius);
    else if (shape == "cylinder")
        m_impl->shape = std::make_unique<btCylinderShape>(btVector3(
            bodyRadius, std::max(segmentLength, 0.001f) * 0.5f, bodyRadius));
    else if (shape == "box" || shape == "cube")
    {
        const glm::vec3 halfSize = glm::max(glm::abs(collider->size) * 0.5f,
            glm::vec3(0.0005f));
        m_impl->shape = std::make_unique<btBoxShape>(
            Engine::Physics::ToBullet(halfSize));
    }
    else
        m_impl->shape = std::make_unique<btCapsuleShape>(bodyRadius,
            std::max(segmentLength - bodyRadius * 2.f, 0.001f));
    if (!poseOnlyCollision && collider->fitToSkinnedMesh)
    {
        Skeleton* skeleton = nullptr;
        for (Object* ancestor = Owner; ancestor; ancestor = ancestor->Parent)
            if (auto* candidate = ancestor->GetComponent<Skeleton>();
                candidate && candidate->skinIndex ==
                    Owner->GetComponent<AnimationBone>()->skinIndex)
            {
                skeleton = candidate;
                break;
            }
        MeshObjectCollider* meshCollider = skeleton
            ? skeleton->ResolveMeshCollider() : nullptr;
        Mesh* mesh = meshCollider && meshCollider->Owner &&
            meshCollider->meshReference.IsAssigned()
            ? Engine::Core::ResolveComponentReference<Mesh>(
                meshCollider->Owner, meshCollider->meshReference) : nullptr;
        SkinnedMesh* skin = mesh && mesh->Owner
            ? mesh->Owner->GetComponent<SkinnedMesh>() : nullptr;
        if (mesh && skin && skin->ResolveSkeleton() == skeleton)
        {
            const unsigned paletteIndex =
                Owner->GetComponent<AnimationBone>()->paletteIndex;
            const glm::mat4 meshWorld =
                mesh->Owner->transform.GetWorldMatrix();
            const auto vertices = mesh->BuildPosedTriangleStream(
                &skin->BuildPalette());
            btConvexHullShape cloud;
            unsigned included = 0;
            for (const Mesh::Vertex& vertex : vertices)
            {
                float influence = 0.f;
                for (int index = 0; index < 4; ++index)
                {
                    if (std::abs(vertex.joints0[index] -
                            static_cast<float>(paletteIndex)) < 0.5f)
                        influence += vertex.weights0[index];
                    if (std::abs(vertex.joints1[index] -
                            static_cast<float>(paletteIndex)) < 0.5f)
                        influence += vertex.weights1[index];
                }
                if (influence < 0.15f) continue;
                const glm::vec3 worldPoint(meshWorld * glm::vec4(
                    vertex.pos[0], vertex.pos[1], vertex.pos[2], 1.f));
                if (!std::isfinite(worldPoint.x) ||
                    !std::isfinite(worldPoint.y) ||
                    !std::isfinite(worldPoint.z))
                    continue;
                cloud.addPoint(bodyWorld.inverse() *
                    Engine::Physics::ToBullet(worldPoint), false);
                ++included;
            }
            if (included >= 4)
            {
                cloud.recalcLocalAabb();
                btShapeHull reduced(&cloud);
                if (reduced.buildHull(cloud.getMargin()) &&
                    reduced.numVertices() >= 4)
                {
                    auto hull = std::make_unique<btConvexHullShape>();
                    for (int index = 0; index < reduced.numVertices();
                        ++index)
                        hull->addPoint(reduced.getVertexPointer()[index],
                            false);
                    hull->setMargin(0.03f);
                    hull->recalcLocalAabb();
                    m_impl->shape = std::move(hull);
                    m_impl->fittedSkinnedCollider = true;
                }
            }
        }
    }
    btVector3 inertia(0.f, 0.f, 0.f);
    const float bodyMass = poseOnlyAnchor ? 0.f : std::max(mass, 0.001f);
    if (bodyMass > 0.f)
        m_impl->shape->calculateLocalInertia(bodyMass, inertia);
    m_impl->motionState = std::make_unique<btDefaultMotionState>(bodyWorld);
    btRigidBody::btRigidBodyConstructionInfo info(bodyMass,
        m_impl->motionState.get(), m_impl->shape.get(), inertia);
    m_impl->body = std::make_unique<btRigidBody>(info);
    if (poseOnlyAnchor)
    {
        m_impl->body->setCollisionFlags(m_impl->body->getCollisionFlags() |
            btCollisionObject::CF_KINEMATIC_OBJECT);
        m_impl->body->setActivationState(DISABLE_DEACTIVATION);
    }
    m_impl->body->setDamping(std::clamp(linearDamping, 0.f, 1.f),
        std::clamp(angularDamping, 0.f, 1.f));
    m_impl->body->setFriction(std::clamp(friction, 0.f, 1.f));
    m_impl->body->setLinearVelocity(
        Engine::Physics::ToBullet(initialLinearVelocity));
    m_impl->body->setAngularVelocity(
        Engine::Physics::ToBullet(initialAngularVelocity));
    m_impl->body->setActivationState(DISABLE_DEACTIVATION);
    m_impl->bodyToBone = bodyWorld.inverse() * boneWorld;
    m_impl->world = Engine::Physics::StateFor(Owner->GetScene()).world.get();
    if (poseOnlyCollision)
    {
        m_impl->world->addRigidBody(m_impl->body.get(), 0, 0);
        m_impl->body->setGravity(btVector3(0.f, 0.f, 0.f));
        for (Object* ancestor = Owner; ancestor; ancestor = ancestor->Parent)
            if (auto* skeleton = ancestor->GetComponent<Skeleton>();
                skeleton && skeleton->UsesMeshCollider())
            {
                const glm::mat4 rootMatrix = ancestor->transform.GetWorldMatrix();
                m_impl->poseRootWorld = RigidTransform(
                    glm::vec3(rootMatrix[3]), MatrixRotation(rootMatrix));
                break;
            }
    }
    else
        m_impl->world->addRigidBody(m_impl->body.get());
    m_impl->collider = collider;
    m_impl->colliderRevision = collider->GetConfigurationRevision();
    m_impl->poseOnlyCollision = poseOnlyCollision;
    m_impl->poseOnlyAnchor = poseOnlyAnchor;
    return true;
}

bool IKBone::EnsureConstraint()
{
    if (m_impl->constraint || !m_impl->body || !connectToParent)
        return static_cast<bool>(m_impl->constraint) || !connectToParent;
    IKBone* parent = FindParentIKBone();
    if (!parent || !parent->m_impl->body || parent->m_impl->world != m_impl->world)
        return false;

    const glm::mat4 jointMatrix = Owner->transform.GetWorldMatrix();
    const btTransform jointWorld = RigidTransform(glm::vec3(jointMatrix[3]),
        MatrixRotation(jointMatrix));
    const btTransform frameA = parent->m_impl->body->getWorldTransform().inverse()
        * jointWorld;
    const btTransform frameB = m_impl->body->getWorldTransform().inverse()
        * jointWorld;
    const std::string type = Lower(jointType);
    if (type == "fixed")
    {
        m_impl->constraint = std::make_unique<btFixedConstraint>(
            *parent->m_impl->body, *m_impl->body, frameA, frameB);
    }
    else if (type == "hinge")
    {
        auto hinge = std::make_unique<btHingeConstraint>(
            *parent->m_impl->body, *m_impl->body, frameA, frameB);
        const float limit = std::clamp(hingeLimit, 0.f, 3.14159f);
        hinge->setLimit(-limit, limit);
        m_impl->constraint = std::move(hinge);
    }
    else if (type == "spring")
    {
        auto spring = std::make_unique<btGeneric6DofSpring2Constraint>(
            *parent->m_impl->body, *m_impl->body, frameA, frameB);
        // The joint anchors may not translate. Axis 3 is twist and axes 4/5
        // are swing in the joint frame, matching the ConeTwist controls.
        spring->setLinearLowerLimit(btVector3(0.f, 0.f, 0.f));
        spring->setLinearUpperLimit(btVector3(0.f, 0.f, 0.f));
        const float swing = std::clamp(swingLimit, 0.f, 3.14159f);
        const float twist = std::clamp(twistLimit, 0.f, 3.14159f);
        spring->setAngularLowerLimit(btVector3(-twist, -swing, -swing));
        spring->setAngularUpperLimit(btVector3(twist, swing, swing));
        for (int axis = 3; axis < 6; ++axis)
        {
            spring->enableSpring(axis, true);
            spring->setStiffness(axis, std::max(springStiffness, 0.f));
            spring->setDamping(axis,
                std::clamp(springDamping, 0.f, 1.f));
        }
        // The authored orientation at activation is the rest pose.
        spring->setEquilibriumPoint();
        m_impl->constraint = std::move(spring);
    }
    else
    {
        auto cone = std::make_unique<btConeTwistConstraint>(
            *parent->m_impl->body, *m_impl->body, frameA, frameB);
        cone->setLimit(std::clamp(swingLimit, 0.f, 3.14159f),
            std::clamp(swingLimit, 0.f, 3.14159f),
            std::clamp(twistLimit, 0.f, 3.14159f));
        m_impl->constraint = std::move(cone);
    }
    m_impl->constraintParent = parent;
    m_impl->world->addConstraint(m_impl->constraint.get(),
        !collideWithParent);
    return true;
}

void IKBone::RemoveInvalidConstraint()
{
    if (m_impl->constraint && (!WantsSimulation() ||
        !m_impl->constraintParent ||
        !m_impl->constraintParent->WantsSimulation()))
        DestroyConstraint(true);
}

bool IKBone::HasManualEditInHierarchy() const
{
    for (const Object* object = Owner; object; object = object->Parent)
        if (object->transform.HasEditorOverride(
                object == Owner
                    ? Transform::EditorPosition | Transform::EditorRotation
                    : Transform::EditorAll))
            return true;
    return false;
}

void IKBone::SyncBodyFromBone()
{
    if (!m_impl->body || !Owner ||
        (!m_impl->poseOnlyAnchor && !HasManualEditInHierarchy()))
        return;
    const glm::mat4 boneMatrix = Owner->transform.GetWorldMatrix();
    const btTransform simulatedBoneWorld =
        m_impl->body->getWorldTransform() * m_impl->bodyToBone;
    bool inheritedOverride = false;
    for (const Object* ancestor = Owner->Parent; ancestor;
        ancestor = ancestor->Parent)
        inheritedOverride = inheritedOverride ||
            ancestor->transform.HasEditorOverride();
    const bool overridePosition = m_impl->poseOnlyAnchor || inheritedOverride ||
        Owner->transform.HasEditorOverride(Transform::EditorPosition);
    const bool overrideRotation = m_impl->poseOnlyAnchor || inheritedOverride ||
        Owner->transform.HasEditorOverride(Transform::EditorRotation);
    const btQuaternion simulatedRotation = simulatedBoneWorld.getRotation();
    const glm::quat simulatedGlmRotation(simulatedRotation.w(),
        simulatedRotation.x(), simulatedRotation.y(), simulatedRotation.z());
    const btTransform boneWorld = RigidTransform(
        overridePosition ? glm::vec3(boneMatrix[3])
            : Engine::Physics::ToGlm(simulatedBoneWorld.getOrigin()),
        overrideRotation ? MatrixRotation(boneMatrix) : simulatedGlmRotation);
    const btTransform bodyWorld = boneWorld * m_impl->bodyToBone.inverse();
    m_impl->body->setWorldTransform(bodyWorld);
    m_impl->body->setInterpolationWorldTransform(bodyWorld);
    if (m_impl->motionState)
        m_impl->motionState->setWorldTransform(bodyWorld);
    if (overridePosition && !m_impl->poseOnlyAnchor)
        m_impl->body->setLinearVelocity(btVector3(0.f, 0.f, 0.f));
    if (overrideRotation && !m_impl->poseOnlyAnchor)
        m_impl->body->setAngularVelocity(btVector3(0.f, 0.f, 0.f));
    m_impl->body->activate(true);
    if (m_impl->world)
        m_impl->world->updateSingleAabb(m_impl->body.get());
}

void IKBone::ApplyLiveBodySettings()
{
    if (!m_impl->body) return;
    Skeleton* meshSkeleton = m_impl->poseOnlyCollision
        ? m_impl->poseOnlySkeleton : nullptr;
    const bool dynamicMeshRoot = meshSkeleton &&
        m_impl->poseOnlyRootBody &&
        m_impl->poseOnlyRootBody->bodyType == "Dynamic";
    m_impl->body->setDamping(std::clamp(dynamicMeshRoot
        ? meshPoseLinearDamping : linearDamping, 0.f, 1.f),
        std::clamp(dynamicMeshRoot
            ? meshPoseAngularDamping : angularDamping, 0.f, 1.f));
    m_impl->body->setFriction(std::clamp(friction, 0.f, 1.f));
    if (dynamicMeshRoot && meshSkeleton && m_impl->constraint)
    {
        const auto* response = BoneContactResponse::Of(meshSkeleton);
        const float maxBend = std::max(response ? response->maxBend : BoneContactResponse::DefaultMaxBend, 0.f);
        if (auto* cone = dynamic_cast<btConeTwistConstraint*>(
                m_impl->constraint.get()))
            cone->setLimit(std::min(swingLimit, maxBend),
                std::min(swingLimit, maxBend),
                std::min(twistLimit, maxBend));
        else if (auto* hinge = dynamic_cast<btHingeConstraint*>(
                m_impl->constraint.get()))
        {
            const float limit = std::min(hingeLimit, maxBend);
            hinge->setLimit(-limit, limit);
        }
        else if (auto* spring = dynamic_cast<
                btGeneric6DofSpring2Constraint*>(m_impl->constraint.get()))
        {
            const float swing = std::min(swingLimit, maxBend);
            const float twist = std::min(twistLimit, maxBend);
            spring->setAngularLowerLimit(btVector3(-twist, -swing, -swing));
            spring->setAngularUpperLimit(btVector3(twist, swing, swing));
        }
    }
}

void IKBone::ApplyGroundedPoseGravity()
{
    if (!m_impl->body || !m_impl->poseOnlyCollision) return;
    glm::vec3 gravity(0.f);
    const auto* response = BoneContactResponse::Of(m_impl->poseOnlySkeleton);
    if (!m_impl->poseOnlyAnchor)
        if (auto* root = m_impl->poseOnlyRootBody;
            root && root->bodyType == "Dynamic" &&
            root->useGravity && root->IsGrounded() &&
            m_impl->poseOnlySkeleton)
            gravity = root->GetGravityDirection() *
                (9.81f * std::max(root->gravityScale, 0.f) *
                    std::max(response ? response->groundedGravityScale : BoneContactResponse::DefaultGroundedGravityScale, 0.f));
    m_impl->body->setGravity(Engine::Physics::ToBullet(gravity));
}

void IKBone::SyncBoneFromBody()
{
    if (!m_impl->body || !Owner)
        return;
    if (m_impl->poseOnlyAnchor)
        return;
    if (m_impl->poseOnlyCollision)
        for (Object* ancestor = Owner; ancestor; ancestor = ancestor->Parent)
            if (auto* skeleton = ancestor->GetComponent<Skeleton>();
                skeleton && skeleton->UsesMeshCollider())
            {
                const glm::mat4 rootMatrix = ancestor->transform.GetWorldMatrix();
                const btTransform rootWorld = RigidTransform(
                    glm::vec3(rootMatrix[3]), MatrixRotation(rootMatrix));
                const btTransform delta = rootWorld *
                    m_impl->poseRootWorld.inverse();
                if (delta.getOrigin().length2() > btScalar(1e-12) ||
                    btFabs(delta.getRotation().getAngle()) > btScalar(1e-6))
                {
                    const btTransform transform = delta *
                        m_impl->body->getWorldTransform();
                    m_impl->body->setWorldTransform(transform);
                    m_impl->body->setInterpolationWorldTransform(transform);
                    m_impl->body->setLinearVelocity(btMatrix3x3(
                        delta.getRotation()) * m_impl->body->getLinearVelocity());
                    m_impl->body->setAngularVelocity(btMatrix3x3(
                        delta.getRotation()) * m_impl->body->getAngularVelocity());
                    if (m_impl->motionState)
                        m_impl->motionState->setWorldTransform(transform);
                    if (m_impl->world)
                        m_impl->world->updateSingleAabb(m_impl->body.get());
                }
                m_impl->poseRootWorld = rootWorld;
                break;
            }
    const bool overridePosition = Owner->transform.HasEditorOverride(
        Transform::EditorPosition);
    const bool overrideRotation = Owner->transform.HasEditorOverride(
        Transform::EditorRotation);
    const float influence = m_influence;
    if (influence <= 0.f)
        return;
    const btTransform boneWorld = m_impl->body->getWorldTransform() *
        m_impl->bodyToBone;
    const glm::mat4 desiredWorld = GlmTransform(boneWorld);
    // The first simulated joint carries the whole character. Keep the rig
    // origin with that joint so the object transform, root joint, and mesh
    // travel with the ragdoll instead of remaining at the spawn position.
    AnimationBone* hierarchyBone = Owner->GetComponent<AnimationBone>();
    AnimationBone* parentBone = hierarchyBone
        ? hierarchyBone->GetParentBone() : nullptr;
    if (hierarchyBone && !UsesMeshColliderPoseOnly() &&
        (hierarchyBone->hierarchyRoot ||
            (parentBone && parentBone->hierarchyRoot)) &&
        !FindParentIKBone())
    {
        for (Object* ancestor = Owner->Parent; ancestor;
            ancestor = ancestor->Parent)
        {
            if (ancestor->transform.HasEditorOverride(Transform::EditorPosition))
                break;
            if (auto* skeleton = ancestor->GetComponent<Skeleton>();
                skeleton && skeleton->skinIndex == hierarchyBone->skinIndex)
            {
                const glm::vec3 currentBonePosition =
                    Owner->transform.GetWorldPosition();
                const glm::vec3 rootWorldPosition =
                    ancestor->transform.GetWorldPosition();
                const glm::vec3 desiredRootWorldPosition =
                    rootWorldPosition +
                    (glm::vec3(desiredWorld[3]) - currentBonePosition) * influence;
                const glm::mat4 rootParentWorld = ancestor->Parent
                    ? ancestor->Parent->transform.GetWorldMatrix()
                    : glm::mat4(1.f);
                ancestor->transform.position = glm::vec3(
                    glm::inverse(rootParentWorld) *
                    glm::vec4(desiredRootWorldPosition, 1.f));
                ancestor->transform.MarkDirty();
                break;
            }
        }
    }
    const glm::mat4 parentWorld = Owner->Parent
        ? Owner->Parent->transform.GetWorldMatrix() : glm::mat4(1.f);
    const glm::mat4 local = glm::inverse(parentWorld) * desiredWorld;
    glm::vec3 scale, translation, skew;
    glm::vec4 perspective;
    glm::quat rotation;
    if (glm::decompose(local, scale, rotation, translation, skew, perspective))
    {
        const glm::quat animationRotation = glm::normalize(
            glm::quat(Owner->transform.rotation));
        const glm::quat simulatedRotation = glm::normalize(rotation);
        if (!overridePosition)
            Owner->transform.position = glm::mix(
                glm::vec3(Owner->transform.position), translation, influence);
        if (!overrideRotation)
            Owner->transform.rotation = glm::eulerAngles(glm::normalize(
                glm::slerp(animationRotation, simulatedRotation, influence)));
        Owner->transform.MarkDirty();
    }
}

glm::vec3 IKBone::ApplyMeshContactTorque(
    const glm::vec3& torqueImpulse, float limitPerMass)
{
    if (Owner && Owner->GetScene())
        return Owner->GetScene()->GetPhysics().ApplyIKBoneMeshContactTorque(
            *this, torqueImpulse, limitPerMass);
    return NativeApplyMeshContactTorque(torqueImpulse, limitPerMass);
}

glm::vec3 IKBone::NativeApplyMeshContactTorque(
    const glm::vec3& torqueImpulse, float limitPerMass)
{
    if (!m_impl || !m_impl->body || !m_impl->poseOnlyCollision ||
        m_impl->poseOnlyAnchor)
        return glm::vec3(0.f);
    const float magnitude = glm::length(torqueImpulse);
    if (!std::isfinite(magnitude) || magnitude <= 0.f)
        return glm::vec3(0.f);
    const float limit = std::max(limitPerMass, 0.f) *
        std::max(mass, 0.1f);
    const glm::vec3 applied = torqueImpulse *
        std::min(1.f, limit / magnitude);
    m_impl->body->applyTorqueImpulse(Engine::Physics::ToBullet(applied));
    m_impl->body->activate(true);
    return applied;
}

bool IKBone::IsSimulating() const
{
    if (Owner && Owner->GetScene())
        return Owner->GetScene()->GetPhysics().IsIKBoneSimulating(*this);
    return NativeIsSimulating();
}

bool IKBone::IsUsingSkinnedCollider() const
{
    if (Owner && Owner->GetScene())
        return Owner->GetScene()->GetPhysics()
            .IsIKBoneUsingSkinnedCollider(*this);
    return NativeIsUsingSkinnedCollider();
}

bool IKBone::GetContactSeparation(const RigidBody* other,
    float& deepestSeparation) const
{
    if (Owner && Owner->GetScene())
        return Owner->GetScene()->GetPhysics()
            .GetIKBoneContactSeparation(*this, other, deepestSeparation);
    return NativeGetContactSeparation(other, deepestSeparation);
}

bool IKBone::NativeIsSimulating() const
{
    return m_impl && static_cast<bool>(m_impl->body);
}

bool IKBone::NativeIsUsingSkinnedCollider() const
{
    return m_impl && m_impl->body && m_impl->fittedSkinnedCollider;
}

bool IKBone::NativeGetContactSeparation(const RigidBody* other,
    float& deepestSeparation) const
{
    if (!IsSimulating() || !m_impl->world || !other) return false;
    bool found = false;
    btDispatcher* dispatcher = m_impl->world->getDispatcher();
    for (int index = 0; index < dispatcher->getNumManifolds(); ++index)
    {
        const btPersistentManifold* manifold =
            dispatcher->getManifoldByIndexInternal(index);
        const btCollisionObject* first =
            static_cast<const btCollisionObject*>(manifold->getBody0());
        const btCollisionObject* second =
            static_cast<const btCollisionObject*>(manifold->getBody1());
        const btCollisionObject* counterpart = first == m_impl->body.get()
            ? second : second == m_impl->body.get() ? first : nullptr;
        if (!counterpart || counterpart->getUserPointer() != other) continue;
        for (int contact = 0; contact < manifold->getNumContacts(); ++contact)
        {
            const float separation = manifold->getContactPoint(contact)
                .getDistance();
            if (separation > 0.f) continue;
            deepestSeparation = found
                ? std::min(deepestSeparation, separation) : separation;
            found = true;
        }
    }
    return found;
}

void IKBone::DestroyConstraint(bool removeFromWorld)
{
    if (!m_impl)
        return;
    if (removeFromWorld && m_impl->world && m_impl->constraint)
        m_impl->world->removeConstraint(m_impl->constraint.get());
    m_impl->constraint.reset();
    m_impl->constraintParent = nullptr;
}

void IKBone::DestroyBody(bool removeFromWorld)
{
    if (!m_impl)
        return;
    DestroyConstraint(removeFromWorld);
    // A child's joint is owned by the child, but references this body. Remove
    // those joints before releasing the body when one bone is disabled alone.
    if (removeFromWorld && Owner && Owner->GetScene())
        for (const auto& object : Owner->GetScene()->GetObjects())
            for (Engine::Core::Component* component : object->Components)
                if (auto* child = dynamic_cast<IKBone*>(component);
                    child && child->m_impl &&
                    child->m_impl->constraintParent == this)
                    child->DestroyConstraint(true);
    if (removeFromWorld && m_impl->world && m_impl->body)
        m_impl->world->removeRigidBody(m_impl->body.get());
    m_impl->body.reset();
    m_impl->motionState.reset();
    m_impl->shape.reset();
    m_impl->collider = nullptr;
    m_impl->colliderRevision = 0;
    m_impl->fittedSkinnedCollider = false;
    m_impl->world = nullptr;
}

void IKBone::ResetSimulation()
{
    if (Owner && Owner->GetScene())
        Owner->GetScene()->GetPhysics().ResetIKBone(*this);
    else NativeResetSimulation();
}

void IKBone::NativeResetSimulation()
{
    DestroyConstraint();
    DestroyBody();
}

void IKBone::Disabled()
{
    ResetWiggle();
    if (Owner && Owner->GetScene())
        Owner->GetScene()->GetPhysics().DestroyIKBone(*this);
    else
    {
        DestroyConstraint();
        DestroyBody();
    }
}

void IKBone::OnDestroy() { Disabled(); }
}
