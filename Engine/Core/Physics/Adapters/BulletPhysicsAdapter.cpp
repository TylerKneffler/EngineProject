#include "Core/Components/Terrain/Terrain.h"
#include "Core/Components/Mesh/Mesh.h"
#include <BulletCollision/CollisionShapes/btTriangleShape.h>
#include "Core/Physics/Adapters/BulletPhysicsAdapter.h"
#include "Core/Components/Physics/Cloth.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Components/Physics/MeshObjectCollider.h"
#include "Core/Components/Animation/IKBone.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Components/Physics/RigPhysicsBinding.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Physics/Internal/PhysicsInternal.h"
#include "Core/Threading/JobScheduler.h"
#include <algorithm>
#include <chrono>
#include <array>
#include <cstdint>
#include <memory>
#include <cmath>
#include <stdexcept>
#include <unordered_map>
#include <vector>
#include <glm/gtc/quaternion.hpp>

namespace Engine::Physics
{
namespace
{
bool SamePoints(const std::vector<glm::vec3>& first,
    const std::vector<glm::vec3>& second)
{
    if (first.size() != second.size())
        return false;
    for (size_t index = 0; index < first.size(); ++index)
    {
        if (first[index].x != second[index].x ||
            first[index].y != second[index].y ||
            first[index].z != second[index].z)
        {
            return false;
        }
    }
    return true;
}

uint64_t ContactIdentity(const btManifoldPoint& point,
    const btCollisionObject* other)
{
    uint64_t hash = 1469598103934665603ull;
    const auto mix = [&hash](uint64_t value)
    {
        hash ^= value;
        hash *= 1099511628211ull;
    };
    mix(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(other)));
    // Bullet's local manifold positions survive root translation and
    // rotation. Quantization groups small contact-point drift across steps.
    for (const btVector3& local : { point.m_localPointA,
        point.m_localPointB })
        for (int axis = 0; axis < 3; ++axis)
            mix(static_cast<uint64_t>(static_cast<int64_t>(
                std::llround(local[axis] * 100.f))));
    return hash;
}

void AddPortalRimBox(btTriangleMesh& triangles, const glm::vec3& first,
    const glm::vec3& second, const glm::vec3& normal,
    const glm::vec3& outward, float halfWidth,
    float halfDepth)
{
    const glm::vec3 edge = second - first;
    const float edgeLength = glm::length(edge);
    if (edgeLength <= 1e-5f)
        return;
    // The authored polygon describes the usable opening. A symmetric box
    // around its edge steals half its width from that opening, so keep almost
    // all of the rim on the exterior. Let it overlap the opening by only five
    // millimetres, however: a separation here can become a real collision
    // seam where the generated rim meets an independently triangulated room
    // floor or wall, allowing a capsule to slip out beside the portal.
    const glm::vec3 inside = -glm::normalize(outward) * 0.005f;
    const glm::vec3 outside = glm::normalize(outward) *
        (std::max(halfWidth, 0.001f) * 2.f + 0.001f);
    const glm::vec3 depth = glm::normalize(normal) *
        std::max(halfDepth, 0.001f);
    const std::array<glm::vec3, 8> vertices {
        first + inside - depth, second + inside - depth,
        second + outside - depth, first + outside - depth,
        first + inside + depth, second + inside + depth,
        second + outside + depth, first + outside + depth
    };
    constexpr std::array<std::array<int, 3>, 12> faces {{
        {{0, 2, 1}}, {{0, 3, 2}}, {{4, 5, 6}}, {{4, 6, 7}},
        {{0, 1, 5}}, {{0, 5, 4}}, {{1, 2, 6}}, {{1, 6, 5}},
        {{2, 3, 7}}, {{2, 7, 6}}, {{3, 0, 4}}, {{3, 4, 7}}
    }};
    for (const auto& face : faces)
        triangles.addTriangle(ToBullet(vertices[face[0]]),
            ToBullet(vertices[face[1]]), ToBullet(vertices[face[2]]), true);
}
}

struct BulletPhysicsAdapter::Impl
{
    explicit Impl(Engine::Scene::Scene& owner)
        : scene(&owner), state(std::make_unique<PhysicsWorldState>()) {}
    Engine::Scene::Scene* scene = nullptr;
    std::unique_ptr<PhysicsWorldState> state;
    double fixedStepSeconds = 1.0 / 60.0;
    double accumulatorSeconds = 0.0;
    uint32_t maximumSubsteps = 6u;
    uint32_t targetStepMilliseconds = 0u; // 0 keeps offline fixed-step runs unbudgeted.
    uint32_t solverIterations = 10u;
    uint32_t lastSubstepCount = 0u;
    double lastDroppedSeconds = 0.0;
    bool profilingEnabled = false;
    uint64_t bodyRegistryRevision=UINT64_MAX,colliderRegistryRevision=UINT64_MAX,activityRevision=UINT64_MAX;
    std::vector<Engine::Components::RigidBody*> activeBodies;
    std::vector<int8_t> bodyChecks;   // PrepareStep: per active body, CheckBodyUnchanged
    std::vector<Engine::Components::MeshObjectCollider*> activeColliders;
    std::vector<Engine::Components::Cloth*> preparedClothBodies;
    std::vector<Engine::Components::IKBone*> preparedIkBones;
    double preparedDeltaTime = 0.0;
    double preparedBoundedDelta = 0.0;
    std::chrono::steady_clock::time_point preparedBegin{};
    std::chrono::steady_clock::time_point preparedAfterSetup{};
    std::chrono::steady_clock::time_point preparedAfterSimulation{};
    bool stepPrepared = false;
    BulletPhysicsAdapter::StepTimings lastStepTimings{};
    struct PortalMeshCollider
    {
        const Engine::Components::RigidBody* owner = nullptr;
        std::vector<glm::vec3> vertices;
        glm::vec3 normal { 0.f };
        float edgeHalfWidth = 0.f;
        float edgeHalfDepth = 0.f;
        std::unique_ptr<btTriangleMesh> triangles;
        std::unique_ptr<btBvhTriangleMeshShape> shape;
        std::unique_ptr<btCollisionObject> object;
    };
    std::unordered_map<const void*, PortalMeshCollider> portalMeshColliders;
    std::unordered_map<const void*, PortalMeshCollider> portalApertureColliders;
    std::vector<std::unique_ptr<btTypedConstraint>> pmxJoints;
    struct PmxBindingState
    {
        const Engine::Components::RigPhysicsBinding* binding = nullptr;
        uint64_t configurationRevision = 0;
        size_t jointCount = 0;
        float scale = 0.f;
        uint64_t worldRevision = 0;
        bool operator==(const PmxBindingState& other) const
        {
            return binding == other.binding &&
                configurationRevision == other.configurationRevision &&
                jointCount == other.jointCount && scale == other.scale &&
                worldRevision == other.worldRevision;
        }
    };
    std::vector<PmxBindingState> pmxBindings;
    uint64_t pmxJointRebuildCount = 0;
};

BulletPhysicsAdapter::BulletPhysicsAdapter(Engine::Scene::Scene& scene) : m_impl(new Impl(scene)) {}
BulletPhysicsAdapter::~BulletPhysicsAdapter()
{
    ClearPmxJoints();
    delete m_impl;
}
void BulletPhysicsAdapter::ClearPmxJoints()
{
    if (!m_impl || !m_impl->state) return;
    for (const auto& joint : m_impl->pmxJoints)
        m_impl->state->world->removeConstraint(joint.get());
    m_impl->pmxJoints.clear();
    m_impl->pmxBindings.clear();
}
PhysicsWorldState* BulletPhysicsAdapter::GetInternalState()
{
    return m_impl ? m_impl->state.get() : nullptr;
}

std::unique_ptr<IPhysicsAdapter> CreateBulletPhysicsAdapter(
    Engine::Scene::Scene& scene)
{
    return std::make_unique<BulletPhysicsAdapter>(scene);
}

void BulletPhysicsAdapter::EnsureRigidBodyState(
    Engine::Components::RigidBody& body)
{
    if (m_componentStates.find(&body) != m_componentStates.end())
        return;
    auto state = Engine::Components::RigidBody::MakeBulletState();
    body.BindBulletState(state.get());
    m_componentStates.emplace(&body, std::move(state));
}

void BulletPhysicsAdapter::EnsureClothState(Engine::Components::Cloth& cloth)
{
    if (m_componentStates.find(&cloth) != m_componentStates.end())
        return;
    auto state = Engine::Components::Cloth::MakeBulletState();
    cloth.BindBulletState(state.get());
    m_componentStates.emplace(&cloth, std::move(state));
}

void BulletPhysicsAdapter::EnsureIKBoneState(Engine::Components::IKBone& bone)
{
    if (m_componentStates.find(&bone) != m_componentStates.end())
        return;
    auto state = Engine::Components::IKBone::MakeBulletState();
    bone.BindBulletState(state.get());
    m_componentStates.emplace(&bone, std::move(state));
}

void BulletPhysicsAdapter::ApplyRigidBodyAction(
    Engine::Components::RigidBody& body, RigidBodyAction action,
    const glm::vec3& value, const glm::quat& rotation)
{
    EnsureRigidBodyState(body);
    switch (action)
    {
    case RigidBodyAction::AddForce: body.NativeAddForce(value); break;
    case RigidBodyAction::AddTorque: body.NativeAddTorque(value); break;
    case RigidBodyAction::AddImpulse: body.NativeAddImpulse(value); break;
    case RigidBodyAction::AddAngularImpulse: body.NativeAddAngularImpulse(value); break;
    case RigidBodyAction::SetWorldPosition: body.NativeSetWorldPosition(value); break;
    case RigidBodyAction::SetWorldPose: body.NativeSetWorldPose(value, rotation); break;
    case RigidBodyAction::SetLinearVelocity: body.NativeSetLinearVelocity(value); break;
    case RigidBodyAction::SetAngularVelocity: body.NativeSetAngularVelocity(value); break;
    case RigidBodyAction::StopMotion: body.NativeStopMotion(); break;
    case RigidBodyAction::SetGravityDirection: body.NativeSetGravityDirection(value); break;
    }
}

glm::vec3 BulletPhysicsAdapter::ReadRigidBodyVector(
    const Engine::Components::RigidBody& body, RigidBodyVector value) const
{
    switch (value)
    {
    case RigidBodyVector::LinearVelocity: return body.NativeGetLinearVelocity();
    case RigidBodyVector::AngularVelocity: return body.NativeGetAngularVelocity();
    }
    return glm::vec3(0.f);
}

bool BulletPhysicsAdapter::GetRigidBodyBounds(
    const Engine::Components::RigidBody& body,
    glm::vec3& minimum, glm::vec3& maximum) const
{
    return body.NativeGetWorldCollisionBounds(minimum, maximum);
}

bool BulletPhysicsAdapter::GetRigidBodyHullVertex(
    const Engine::Components::RigidBody& body, size_t index,
    glm::vec3& position) const
{
    return body.NativeGetWorldMeshHullVertex(index, position);
}

uint64_t BulletPhysicsAdapter::GetRigidBodyGeneration(
    const Engine::Components::RigidBody& body) const
{
    return body.NativeGetPhysicsBodyGeneration();
}

void BulletPhysicsAdapter::NotifyRigidBodyTransformChanged(
    Engine::Components::RigidBody& body)
{
    if (!m_impl->pmxJoints.empty()) ClearPmxJoints();
    EnsureRigidBodyState(body);
    body.NativeNotifyEditorTransformChanged();
}

void BulletPhysicsAdapter::BeforeRigidBodyDestroyed(
    Engine::Components::RigidBody&)
{
    if (!m_impl->pmxJoints.empty()) ClearPmxJoints();
}

void BulletPhysicsAdapter::SetPortalLocalMeshCollider(
    Engine::Components::RigidBody& body, const void* key,
    const std::vector<glm::vec3>& vertices)
{
    EnsureRigidBodyState(body);
    body.NativeSetPortalLocalMeshCollider(key, vertices);
}

void BulletPhysicsAdapter::ClearPortalLocalMeshCollider(
    Engine::Components::RigidBody& body, const void* key)
{
    body.NativeClearPortalLocalMeshCollider(key);
}

bool BulletPhysicsAdapter::HasPortalLocalMeshCollider(
    const Engine::Components::RigidBody& body) const
{
    return body.NativeHasPortalLocalMeshCollider();
}

void BulletPhysicsAdapter::DestroyRigidBody(Engine::Components::RigidBody& body)
{
    ClearPmxJoints();
    body.DestroyBody();
    body.BindBulletState(nullptr);
    m_componentStates.erase(&body);
}

bool BulletPhysicsAdapter::IsClothSimulating(
    const Engine::Components::Cloth& cloth) const
{
    return cloth.NativeIsSimulating();
}

void BulletPhysicsAdapter::ResetCloth(Engine::Components::Cloth& cloth)
{
    EnsureClothState(cloth);
    cloth.NativeResetSimulation();
}

void BulletPhysicsAdapter::DestroyCloth(Engine::Components::Cloth& cloth)
{
    cloth.DestroySoftBody(true);
    cloth.BindBulletState(nullptr);
    m_componentStates.erase(&cloth);
}

bool BulletPhysicsAdapter::IsIKBoneSimulating(
    const Engine::Components::IKBone& bone) const
{
    return bone.NativeIsSimulating();
}

bool BulletPhysicsAdapter::IsIKBoneUsingSkinnedCollider(
    const Engine::Components::IKBone& bone) const
{
    return bone.NativeIsUsingSkinnedCollider();
}

bool BulletPhysicsAdapter::GetIKBoneContactSeparation(
    const Engine::Components::IKBone& bone,
    const Engine::Components::RigidBody* other,
    float& separation) const
{
    return bone.NativeGetContactSeparation(other, separation);
}

glm::vec3 BulletPhysicsAdapter::ApplyIKBoneMeshContactTorque(
    Engine::Components::IKBone& bone,
    const glm::vec3& torqueImpulse, float limitPerMass)
{
    EnsureIKBoneState(bone);
    return bone.NativeApplyMeshContactTorque(torqueImpulse, limitPerMass);
}

void BulletPhysicsAdapter::ResetIKBone(Engine::Components::IKBone& bone)
{
    EnsureIKBoneState(bone);
    bone.NativeResetSimulation();
}

void BulletPhysicsAdapter::DestroyIKBone(Engine::Components::IKBone& bone)
{
    bone.DestroyConstraint();
    bone.DestroyBody();
    bone.BindBulletState(nullptr);
    m_componentStates.erase(&bone);
}

void BulletPhysicsAdapter::ConfigureFixedStep(double seconds, uint32_t maximumSubsteps,
    uint32_t solverIterations)
{
    if (!std::isfinite(seconds) || seconds <= 0.0)
        throw std::invalid_argument(
            "A physics fixed step must be finite and positive");
    if (maximumSubsteps == 0u || solverIterations == 0u)
        throw std::invalid_argument(
            "Physics substeps and solver iterations must be positive");
    m_impl->fixedStepSeconds = seconds;
    m_impl->maximumSubsteps = maximumSubsteps;
    m_impl->solverIterations = solverIterations;
    m_impl->accumulatorSeconds = 0.0;
    m_impl->lastDroppedSeconds = 0.0;
    m_impl->lastSubstepCount = 0u;
    if (m_impl->profilingEnabled)
        m_impl->lastStepTimings = {};
    m_impl->state->world->getSolverInfo().m_numIterations =
        static_cast<int>(solverIterations);
}

void BulletPhysicsAdapter::ConfigureStepBudget(uint32_t targetMilliseconds,
    uint32_t maximumSubsteps)
{
    if (targetMilliseconds == 0u || maximumSubsteps == 0u)
        throw std::invalid_argument(
            "Physics target milliseconds and maximum substeps must be positive");
    m_impl->targetStepMilliseconds = targetMilliseconds;
    m_impl->maximumSubsteps = maximumSubsteps;
    m_impl->accumulatorSeconds = std::min(m_impl->accumulatorSeconds,
        2.0 * m_impl->fixedStepSeconds * m_impl->maximumSubsteps);
}

double BulletPhysicsAdapter::GetFixedStep() const { return m_impl->fixedStepSeconds; }
uint32_t BulletPhysicsAdapter::GetMaximumSubsteps() const { return m_impl->maximumSubsteps; }
uint32_t BulletPhysicsAdapter::GetSolverIterations() const { return m_impl->solverIterations; }
uint32_t BulletPhysicsAdapter::GetLastSubstepCount() const { return m_impl->lastSubstepCount; }
double BulletPhysicsAdapter::GetLastDroppedSeconds() const
{ return m_impl->lastDroppedSeconds; }
double BulletPhysicsAdapter::GetPendingSeconds() const
{ return m_impl->accumulatorSeconds; }
void BulletPhysicsAdapter::SetProfilingEnabled(bool enabled)
{ m_impl->profilingEnabled = enabled; }
BulletPhysicsAdapter::StepTimings BulletPhysicsAdapter::GetLastStepTimings() const
{ return m_impl->lastStepTimings; }
uint64_t BulletPhysicsAdapter::GetImportedJointRebuildCount() const
{ return m_impl->pmxJointRebuildCount; }

void BulletPhysicsAdapter::RemovePortalMeshCollider(const void* instanceKey)
{
    if (!m_impl || !instanceKey)
        return;
    const auto found = m_impl->portalMeshColliders.find(instanceKey);
    if (found == m_impl->portalMeshColliders.end())
        return;
    if (found->second.object && m_impl->state && m_impl->state->world)
    {
        m_impl->state->portalProxyFilter->ignoredOwner.erase(
            found->second.object.get());
        m_impl->state->portalProxyFilter->portalStaticGeometry.erase(
            found->second.object.get());
        m_impl->state->world->removeCollisionObject(found->second.object.get());
    }
    m_impl->portalMeshColliders.erase(found);
}

void BulletPhysicsAdapter::SetPortalMeshCollider(const void* instanceKey,
    const Engine::Components::RigidBody& owner,
    const std::vector<glm::vec3>& worldVertices)
{
    if (!m_impl || !m_impl->state || !instanceKey)
        return;
    const auto existing = m_impl->portalMeshColliders.find(instanceKey);
    if (existing != m_impl->portalMeshColliders.end() &&
        existing->second.owner == &owner &&
        SamePoints(existing->second.vertices, worldVertices))
    {
        return;
    }
    RemovePortalMeshCollider(instanceKey);
    auto* ownerObject = static_cast<btCollisionObject*>(
        owner.GetNativeCollisionObjectForPhysics());
    if (!ownerObject || worldVertices.size() < 3u)
        return;

    Impl::PortalMeshCollider collider;
    collider.owner = &owner;
    collider.vertices = worldVertices;
    collider.triangles = std::make_unique<btTriangleMesh>();
    for (size_t index = 0; index + 2u < worldVertices.size(); index += 3u)
    {
        collider.triangles->addTriangle(ToBullet(worldVertices[index]),
            ToBullet(worldVertices[index + 1u]),
            ToBullet(worldVertices[index + 2u]), true);
    }
    collider.shape = std::make_unique<btBvhTriangleMeshShape>(
        collider.triangles.get(), true);
    collider.object = std::make_unique<btCollisionObject>();
    collider.object->setCollisionShape(collider.shape.get());
    collider.object->setWorldTransform(btTransform::getIdentity());

    btCollisionObject* proxy = collider.object.get();
    m_impl->state->portalProxyFilter->ignoredOwner.emplace(proxy, ownerObject);
    m_impl->state->portalProxyFilter->portalStaticGeometry.emplace(proxy);
    m_impl->state->world->addCollisionObject(proxy,
        static_cast<short>(owner.collisionLayer),
        static_cast<short>(owner.collisionMask));
    m_impl->portalMeshColliders.emplace(instanceKey, std::move(collider));
}

size_t BulletPhysicsAdapter::GetPortalMeshColliderCount(
    const Engine::Components::RigidBody& owner) const
{
    if (!m_impl)
        return 0u;
    size_t count = 0u;
    for (const auto& pair : m_impl->portalMeshColliders)
        if (pair.second.owner == &owner)
            ++count;
    return count;
}

void BulletPhysicsAdapter::RemovePortalApertureCollider(const void* instanceKey)
{
    if (!m_impl || !instanceKey)
        return;
    const auto found = m_impl->portalApertureColliders.find(instanceKey);
    if (found == m_impl->portalApertureColliders.end())
        return;
    if (found->second.object && m_impl->state && m_impl->state->world)
    {
        m_impl->state->portalProxyFilter->portalStaticGeometry.erase(
            found->second.object.get());
        m_impl->state->world->removeCollisionObject(found->second.object.get());
    }
    m_impl->portalApertureColliders.erase(found);
}

void BulletPhysicsAdapter::SetPortalApertureCollider(const void* instanceKey,
    const std::vector<glm::vec3>& worldPoints, const glm::vec3& worldNormal,
    float edgeHalfWidth, float edgeHalfDepth)
{
    if (!m_impl || !m_impl->state || !instanceKey)
        return;
    const glm::vec3 normalizedNormal = glm::length(worldNormal) > 1e-5f
        ? glm::normalize(worldNormal) : glm::vec3(0.f);
    const auto existing = m_impl->portalApertureColliders.find(instanceKey);
    if (existing != m_impl->portalApertureColliders.end() &&
        SamePoints(existing->second.vertices, worldPoints) &&
        existing->second.normal.x == normalizedNormal.x &&
        existing->second.normal.y == normalizedNormal.y &&
        existing->second.normal.z == normalizedNormal.z &&
        existing->second.edgeHalfWidth == edgeHalfWidth &&
        existing->second.edgeHalfDepth == edgeHalfDepth)
    {
        return;
    }
    RemovePortalApertureCollider(instanceKey);
    if (worldPoints.size() < 3u || glm::length(worldNormal) <= 1e-5f)
        return;

    Impl::PortalMeshCollider collider;
    collider.vertices = worldPoints;
    collider.normal = normalizedNormal;
    collider.edgeHalfWidth = edgeHalfWidth;
    collider.edgeHalfDepth = edgeHalfDepth;
    collider.triangles = std::make_unique<btTriangleMesh>();
    const glm::vec3 normal = normalizedNormal;
    glm::vec3 centroid(0.f);
    for (const glm::vec3& point : worldPoints)
        centroid += point;
    centroid /= static_cast<float>(worldPoints.size());
    for (size_t index = 0; index < worldPoints.size(); ++index)
    {
        const glm::vec3 first = worldPoints[index];
        const glm::vec3 second = worldPoints[(index + 1u) % worldPoints.size()];
        const glm::vec3 edge = second - first;
        glm::vec3 outward = glm::cross(normal, edge);
        if (glm::length(outward) <= 1e-5f)
            continue;
        outward = glm::normalize(outward);
        // cross(normal, edge) points inward for the usual counter-clockwise
        // aperture winding.  Detect winding rather than relying on it.
        if (glm::dot(outward, centroid - (first + second) * 0.5f) > 0.f)
            outward = -outward;
        AddPortalRimBox(*collider.triangles, first, second, normal, outward,
            edgeHalfWidth, edgeHalfDepth);
    }
    collider.shape = std::make_unique<btBvhTriangleMeshShape>(
        collider.triangles.get(), true);
    collider.object = std::make_unique<btCollisionObject>();
    collider.object->setCollisionShape(collider.shape.get());
    collider.object->setWorldTransform(btTransform::getIdentity());
    m_impl->state->portalProxyFilter->portalStaticGeometry.emplace(
        collider.object.get());
    m_impl->state->world->addCollisionObject(collider.object.get(),
        static_cast<short>(-1), static_cast<short>(-1));
    m_impl->portalApertureColliders.emplace(instanceKey, std::move(collider));
}

std::vector<BulletPhysicsAdapter::RaycastHit> BulletPhysicsAdapter::RaycastAll(
    const glm::vec3& origin, const glm::vec3& direction, float maxDistance,
    uint32_t collisionMask) const
{
    std::vector<RaycastHit> hits;
    if (!m_impl || !m_impl->state || !m_impl->state->world ||
        !std::isfinite(maxDistance) || maxDistance <= 0.f)
        return hits;
    const float directionLength = glm::length(direction);
    if (!std::isfinite(directionLength) || directionLength <= 1e-6f)
        return hits;

    const glm::vec3 unitDirection = direction / directionLength;
    const btVector3 from = ToBullet(origin);
    const btVector3 to = ToBullet(origin + unitDirection * maxDistance);
    btCollisionWorld::AllHitsRayResultCallback callback(from, to);
    callback.m_collisionFilterMask = static_cast<short>(collisionMask);
    m_impl->state->world->rayTest(from, to, callback);
    if (!callback.hasHit())
        return hits;

    hits.reserve(callback.m_collisionObjects.size());
    for (int index = 0; index < callback.m_collisionObjects.size(); ++index)
    {
        const btCollisionObject* collisionObject =
            callback.m_collisionObjects[index];
        if (!collisionObject)
            continue;
        RaycastHit result;
        result.point = ToGlm(callback.m_hitPointWorld[index]);
        result.normal = glm::normalize(ToGlm(callback.m_hitNormalWorld[index]));
        result.distance = callback.m_hitFractions[index] * maxDistance;
        if (auto* body = static_cast<Engine::Components::RigidBody*>(
                collisionObject->getUserPointer()))
        {
            result.rigidBody = body;
            result.object = body->Owner;
        }
        for (const auto& pair : m_impl->portalMeshColliders)
        {
            if (pair.second.object.get() != collisionObject)
                continue;
            result.kind = RaycastHitKind::PortalSplitPiece;
            result.rigidBody = const_cast<Engine::Components::RigidBody*>(
                pair.second.owner);
            result.object = result.rigidBody ? result.rigidBody->Owner : nullptr;
            result.instanceKey = pair.first;
            break;
        }
        for (const auto& pair : m_impl->portalApertureColliders)
        {
            if (pair.second.object.get() != collisionObject)
                continue;
            result.kind = RaycastHitKind::PortalApertureRim;
            result.instanceKey = pair.first;
            break;
        }
        hits.push_back(result);
    }
    std::sort(hits.begin(), hits.end(), [](const RaycastHit& first,
        const RaycastHit& second) { return first.distance < second.distance; });
    return hits;
}

std::vector<BulletPhysicsAdapter::RaycastHit>
BulletPhysicsAdapter::SweepSphereAll(const glm::vec3& origin,
    const glm::vec3& direction, float maxDistance, float radius,
    uint32_t collisionMask) const
{
    std::vector<RaycastHit> hits;
    if (!m_impl || !m_impl->state || !m_impl->state->world ||
        !std::isfinite(maxDistance) || maxDistance <= 0.f ||
        !std::isfinite(radius) || radius <= 0.f)
        return hits;
    const float directionLength = glm::length(direction);
    if (!std::isfinite(directionLength) || directionLength <= 1e-6f)
        return hits;

    struct AllSphereHits final : btCollisionWorld::ConvexResultCallback
    {
        struct Entry
        {
            const btCollisionObject* object;
            btVector3 normal;
            btVector3 point;
            btScalar fraction;
        };
        std::vector<Entry> entries;

        btScalar addSingleResult(btCollisionWorld::LocalConvexResult& result,
            bool normalInWorldSpace) override
        {
            const btVector3 normal = normalInWorldSpace
                ? result.m_hitNormalLocal
                : result.m_hitCollisionObject->getWorldTransform().getBasis() *
                    result.m_hitNormalLocal;
            entries.push_back({result.m_hitCollisionObject, normal,
                result.m_hitPointLocal, result.m_hitFraction});
            return btScalar(1.0); // Keep collecting beyond the first hit.
        }
    } callback;
    callback.m_collisionFilterMask = static_cast<short>(collisionMask);
    btSphereShape sphere(radius);
    btTransform from;
    from.setIdentity();
    from.setOrigin(ToBullet(origin));
    btTransform to = from;
    to.setOrigin(ToBullet(origin + direction / directionLength * maxDistance));
    m_impl->state->world->convexSweepTest(&sphere, from, to, callback);

    hits.reserve(callback.entries.size());
    for (const auto& entry : callback.entries)
    {
        RaycastHit hit;
        hit.point = ToGlm(entry.point);
        hit.normal = glm::normalize(ToGlm(entry.normal));
        hit.distance = entry.fraction * maxDistance;
        if (auto* body = static_cast<Engine::Components::RigidBody*>(
                entry.object->getUserPointer()))
        {
            hit.rigidBody = body;
            hit.object = body->Owner;
        }
        for (const auto& pair : m_impl->portalMeshColliders)
            if (pair.second.object.get() == entry.object)
            {
                hit.kind = RaycastHitKind::PortalSplitPiece;
                hit.rigidBody = const_cast<Engine::Components::RigidBody*>(
                    pair.second.owner);
                hit.object = hit.rigidBody ? hit.rigidBody->Owner : nullptr;
                hit.instanceKey = pair.first;
                break;
            }
        for (const auto& pair : m_impl->portalApertureColliders)
            if (pair.second.object.get() == entry.object)
            {
                hit.kind = RaycastHitKind::PortalApertureRim;
                hit.instanceKey = pair.first;
                break;
            }
        hits.push_back(hit);
    }
    std::sort(hits.begin(), hits.end(), [](const RaycastHit& a,
        const RaycastHit& b) { return a.distance < b.distance; });
    return hits;
}

PhysicsWorldState& StateFor(Engine::Scene::Scene* scene)
{
    auto& physics = scene->GetPhysics();
    auto* bullet = dynamic_cast<BulletPhysicsAdapter*>(&physics.GetAdapter());
    if (!bullet || !bullet->GetInternalState())
        throw std::logic_error("Bullet physics component requires the Bullet adapter");
    return *bullet->GetInternalState();
}
}

namespace Engine::Physics
{
bool ContactFrictionAdded(btManifoldPoint& point,
    const btCollisionObjectWrapper* firstObject, int, int,
    const btCollisionObjectWrapper* secondObject, int, int)
{
    if (!firstObject || !secondObject)
        return false;
    auto* first = static_cast<Engine::Components::RigidBody*>(
        firstObject->getCollisionObject()->getUserPointer());
    auto* second = static_cast<Engine::Components::RigidBody*>(
        secondObject->getCollisionObject()->getUserPointer());
    if (!first || !second)
        return false;
    // Flat terrain is one continuous support surface. Triangle-edge normals
    // can otherwise kick a moving capsule upward even inside a single cell.
    // Keep non-planar terrain and ordinary mesh collisions unchanged.
    if (second->Owner && second->Owner->GetComponent<Engine::Components::Terrain>() &&
        secondObject->getCollisionShape()->getShapeType() == TRIANGLE_SHAPE_PROXYTYPE)
        if (const auto* mesh = second->Owner->GetComponent<Engine::Components::Mesh>();
            mesh && mesh->HasBounds() &&
            std::abs(mesh->GetBoundsMax().y - mesh->GetBoundsMin().y) < 1.e-5f)
        {
            const auto* triangle = static_cast<const btTriangleShape*>(secondObject->getCollisionShape());
            btVector3 faceNormal;
            triangle->calcNormal(faceNormal);
            faceNormal = secondObject->getWorldTransform().getBasis() * faceNormal;
            faceNormal.normalize();
            btScalar alignment = faceNormal.dot(point.m_normalWorldOnB);
            if (alignment < 0) { faceNormal = -faceNormal; alignment = -alignment; }
            if (alignment > .5f)
            {
                point.m_normalWorldOnB = faceNormal;
                point.m_positionWorldOnB = point.m_positionWorldOnA - faceNormal * point.getDistance();
                point.m_localPointB = secondObject->getCollisionObject()->getWorldTransform().invXform(
                    point.m_positionWorldOnB);
            }
        }
    point.m_combinedFriction = std::clamp(
        first->ResolveFrictionFor(second) * second->ResolveFrictionFor(first),
        0.f, 1.f);
    return true;
}

PhysicsWorldState::PhysicsWorldState()
    : collisionConfiguration(std::make_unique<btSoftBodyRigidBodyCollisionConfiguration>()),
      dispatcher(std::make_unique<btCollisionDispatcher>(collisionConfiguration.get())),
      broadphase(std::make_unique<btDbvtBroadphase>()),
      solver(std::make_unique<btSequentialImpulseConstraintSolver>()),
      world(std::make_unique<btSoftRigidDynamicsWorld>(dispatcher.get(), broadphase.get(),
          solver.get(), collisionConfiguration.get())),
      portalProxyFilter(std::make_unique<PortalProxyFilter>())
{
    gContactAddedCallback = ContactFrictionAdded;
    world->setGravity(btVector3(0.f, -9.81f, 0.f));
    world->getPairCache()->setOverlapFilterCallback(portalProxyFilter.get());
    softBodyInfo.m_broadphase = broadphase.get();
    softBodyInfo.m_dispatcher = dispatcher.get();
    softBodyInfo.m_gravity = world->getGravity();
    softBodyInfo.m_sparsesdf.Initialize();
}

void BulletPhysicsAdapter::Step(double deltaTime)
{
    try
    {
        PrepareStep(deltaTime);
        SimulatePreparedStep();
        FinishPreparedStep();
    }
    catch (...)
    {
        AbortPreparedStep();
        throw;
    }
}

void BulletPhysicsAdapter::PrepareStep(double deltaTime)
{
    using StepClock = std::chrono::steady_clock;
    if (m_impl->stepPrepared)
        throw std::logic_error("A physics step is already prepared");
    m_impl->preparedDeltaTime = deltaTime;
    if (m_impl->profilingEnabled)
        m_impl->lastStepTimings = {};
    const auto stepBegin = m_impl->profilingEnabled
        ? StepClock::now() : StepClock::time_point{};
    Engine::Scene::Scene& scene = *m_impl->scene;
    const auto bodyRevision=scene.GetComponentRevision<Engine::Components::RigidBody>();
    const auto colliderRevision=scene.GetComponentRevision<Engine::Components::MeshObjectCollider>();
    const auto activityRevision=scene.GetPhysicsActivityRevision();
    if(m_impl->bodyRegistryRevision!=bodyRevision || m_impl->colliderRegistryRevision!=colliderRevision || m_impl->activityRevision!=activityRevision)
    {
        m_impl->activeBodies.clear(); m_impl->activeColliders.clear();
        // The owner keeps the component registry stable until this join. Workers
        // only inspect independent component metadata; native Bullet setup and
        // the ordered active lists remain on the simulation owner.
        const auto& registeredBodies = scene.GetComponents<Engine::Components::RigidBody>();
        const auto& registeredColliders = scene.GetComponents<Engine::Components::MeshObjectCollider>();
        std::vector<uint8_t> bodyActive(registeredBodies.size());
        std::vector<uint8_t> colliderActive(registeredColliders.size());
        auto& jobs = Engine::Threading::JobScheduler::Get();
        jobs.For(registeredBodies.size() + registeredColliders.size(), 256,
            [&](size_t index)
        {
            if (index < registeredBodies.size())
            {
                bodyActive[index] =
                    !registeredBodies[index]->IsCollisionSuspended();
                return;
            }
            index -= registeredBodies.size();
            auto* collider = registeredColliders[index];
            const auto* body=collider->Owner->GetComponent<Engine::Components::RigidBody>();
            colliderActive[index] = !body || !body->IsCollisionSuspended();
        });
        for (size_t index = 0; index < registeredBodies.size(); ++index)
            if (bodyActive[index]) m_impl->activeBodies.push_back(registeredBodies[index]);
        for (size_t index = 0; index < registeredColliders.size(); ++index)
            if (colliderActive[index]) m_impl->activeColliders.push_back(registeredColliders[index]);
        m_impl->bodyRegistryRevision=bodyRevision; m_impl->colliderRegistryRevision=colliderRevision; m_impl->activityRevision=activityRevision;
    }
    const auto& meshColliders=m_impl->activeColliders;
    for(auto* collider:meshColliders) collider->BeginContactFrame();
    auto& ikBones=m_impl->preparedIkBones;
    ikBones=scene.GetComponents<Engine::Components::IKBone>();
    for(auto* bone:ikBones) if(bone->UsesMeshColliderPoseOnly() && bone->IsSimulating()) bone->SyncBoneFromBody();
    const auto& bodies=m_impl->activeBodies;
    // What every body's check depends on, scene-wide, taken once per step.
    Engine::Components::RigidBody::EnsureStamp ensureStamp;
    ensureStamp.skeletons=scene.GetComponentRevision<Engine::Components::Skeleton>();
    // The unchanged check and the per-step resets touch only their own body:
    // they run on the jobs (a serial walk over the city's ~thousands of static
    // bodies was ~5 % of the simulation thread, 2026-12-06); Bullet work
    // (EnsureBody, transform sync) stays here, in body order.
    // ENGINE_PHYSICS_PARALLEL_CHECK=0: serial (A/B).
    static const bool parallelCheck=[] { const char* v=std::getenv("ENGINE_PHYSICS_PARALLEL_CHECK"); return !(v && v[0]=='0'); }();
    for(auto* body:bodies) if(!body->HasBulletState()) EnsureRigidBodyState(*body);
    auto& checks=m_impl->bodyChecks;
    checks.assign(bodies.size(),int8_t(-1));
    const auto check=[&](size_t index)
    {
        auto* body=bodies[index];
        body->m_isColliding=false; body->m_isGrounded=false; body->BeginOverlapFrame();
        int8_t result=int8_t(body->CheckBodyUnchanged(ensureStamp));
        // 2: ready and its transform must be synced.
        if(result==1 && body->NeedsTransformSync() && (body->m_editorTransformChanged || !Engine::Physics::IsDynamic(*body))) result=2;
        checks[index]=result;
    };
    if(parallelCheck && bodies.size()>512) Engine::Threading::JobScheduler::Get().For(bodies.size(),256,check);
    else for(size_t index=0;index<bodies.size();++index) check(index);
    for(size_t index=0;index<bodies.size();++index)
    {
        auto* body=bodies[index];
        const int8_t result=checks[index];
        if(result==2) body->SyncBodyFromTransform();
        else if(result<0 && body->EnsureBodyIfChanged(ensureStamp) &&
            (!Engine::Physics::IsDynamic(*body) || body->m_editorTransformChanged)) body->SyncBodyFromTransform();
    }
    auto& clothBodies=m_impl->preparedClothBodies;
    clothBodies=scene.GetComponents<Engine::Components::Cloth>();
    for(auto* cloth:clothBodies)
    {
        EnsureClothState(*cloth);
        if(cloth->collisionMorph) cloth->EnsureCollisionMorph();
        else if(cloth->EnsureSoftBody()) { cloth->UpdatePinnedNodes(); cloth->ApplyForces(); }
    }
    for(auto* bone:ikBones) EnsureIKBoneState(*bone);
    for (Engine::Components::IKBone* bone : ikBones)
        bone->RemoveInvalidConstraint();
    for (Engine::Components::IKBone* bone : ikBones)
        if (!bone->WantsSimulation())
            bone->DestroyBody(true);
    for (Engine::Components::IKBone* bone : ikBones)
        bone->EnsureBody();
    for (Engine::Components::IKBone* bone : ikBones)
        bone->EnsureConstraint();
    for (Engine::Components::IKBone* bone : ikBones)
        bone->SyncBodyFromBone();
    for (Engine::Components::Cloth* cloth : clothBodies)
        if (!cloth->collisionMorph && cloth->IsSimulating())
            cloth->BindAnchors();
    std::vector<Impl::PmxBindingState> currentPmxBindings;
    for (auto* binding : scene.GetComponents<Engine::Components::RigPhysicsBinding>())
    {
        auto* object=binding->Owner;
        if (!object || !object->IsEnabledInHierarchy() || binding->physicsJoints.empty()) continue;
        const float scale = glm::length(glm::vec3(
            object->transform.GetWorldMatrix()[0]));
        if (!std::isfinite(scale) || scale <= 0.f) continue;
        const bool hasWorldAnchor = std::any_of(binding->physicsJoints.begin(),
            binding->physicsJoints.end(), [](const auto& joint)
            { return joint.bodyA < 0 || joint.bodyB < 0; });
        currentPmxBindings.push_back({ binding,
            binding->GetConfigurationRevision(), binding->physicsJoints.size(),
            scale, hasWorldAnchor ? object->transform.GetWorldRevision() : 0 });
    }
    const bool rebuildPmxJoints =
        currentPmxBindings != m_impl->pmxBindings ||
        (!currentPmxBindings.empty() && m_impl->pmxJoints.empty());
    if (rebuildPmxJoints)
    {
        ClearPmxJoints();
        m_impl->pmxBindings = currentPmxBindings;
        if (!currentPmxBindings.empty())
            ++m_impl->pmxJointRebuildCount;
    for (const auto& object : scene.GetObjects())
    {
        if (!object || !object->IsEnabledInHierarchy()) continue;
        auto* binding = object->GetComponent<Engine::Components::RigPhysicsBinding>();
        if (!binding || binding->physicsJoints.empty()) continue;
        const float scale = glm::length(glm::vec3(
            object->transform.GetWorldMatrix()[0]));
        if (!std::isfinite(scale) || scale <= 0.f) continue;
        for (const auto& imported : binding->physicsJoints)
        {
            auto* first = imported.bodyA < 0 ? nullptr :
                binding->ResolveBody(imported.bodyAName);
            auto* second = imported.bodyB < 0 ? nullptr :
                binding->ResolveBody(imported.bodyBName);
            if ((imported.bodyA >= 0 && !first) ||
                (imported.bodyB >= 0 && !second) || first == second) continue;
            auto* firstNative = first ? btRigidBody::upcast(
                static_cast<btCollisionObject*>(
                    first->GetNativeCollisionObjectForPhysics())) :
                &btTypedConstraint::getFixedBody();
            auto* secondNative = second ? btRigidBody::upcast(
                static_cast<btCollisionObject*>(
                    second->GetNativeCollisionObjectForPhysics())) :
                &btTypedConstraint::getFixedBody();
            if (!firstNative || !secondNative) continue;
            const auto frame = [scale](const glm::vec3& position,
                const glm::quat& rotation)
            {
                return btTransform(btQuaternion(rotation.x, rotation.y,
                    rotation.z, rotation.w), ToBullet(position * scale));
            };
            const auto worldFrame = [root = object.get(), scale](const glm::vec3& position,
                const glm::quat& rotation)
            {
                const glm::mat4 world = root->transform.GetWorldMatrix();
                const glm::quat worldRotation = glm::normalize(glm::quat_cast(
                    glm::mat3(world) / scale) * rotation);
                const glm::vec3 worldPosition = glm::vec3(world *
                    glm::vec4(position, 1.f));
                return btTransform(btQuaternion(worldRotation.x,
                    worldRotation.y, worldRotation.z, worldRotation.w),
                    ToBullet(worldPosition));
            };
            const btTransform frameA = imported.bodyA < 0 ?
                worldFrame(imported.frameAPosition, imported.frameARotation) :
                frame(imported.frameAPosition, imported.frameARotation);
            const btTransform frameB = imported.bodyB < 0 ?
                worldFrame(imported.frameBPosition, imported.frameBRotation) :
                frame(imported.frameBPosition, imported.frameBRotation);
            std::unique_ptr<btTypedConstraint> joint;
            if (imported.type == Engine::Model::PhysicsJointKind::SpringSixDof)
            {
                auto spring = std::make_unique<btGeneric6DofSpringConstraint>(
                    *firstNative, *secondNative, frameA, frameB, true);
                spring->setLinearLowerLimit(ToBullet(imported.linearLower * scale));
                spring->setLinearUpperLimit(ToBullet(imported.linearUpper * scale));
                spring->setAngularLowerLimit(ToBullet(imported.angularLower));
                spring->setAngularUpperLimit(ToBullet(imported.angularUpper));
                for (int axis = 0; axis < 6; ++axis)
                {
                    const float stiffness = std::abs(axis < 3 ?
                        imported.linearSpring[axis] : imported.angularSpring[axis - 3]);
                    if (stiffness <= 0.f) continue;
                    spring->enableSpring(axis, true);
                    spring->setStiffness(axis, stiffness);
                    spring->setEquilibriumPoint(axis, 0.f);
                }
                joint = std::move(spring);
            }
            else if (imported.type == Engine::Model::PhysicsJointKind::SixDof)
            {
                auto sixDof = std::make_unique<btGeneric6DofConstraint>(
                    *firstNative, *secondNative, frameA, frameB, true);
                sixDof->setLinearLowerLimit(ToBullet(imported.linearLower * scale));
                sixDof->setLinearUpperLimit(ToBullet(imported.linearUpper * scale));
                sixDof->setAngularLowerLimit(ToBullet(imported.angularLower));
                sixDof->setAngularUpperLimit(ToBullet(imported.angularUpper));
                joint = std::move(sixDof);
            }
            else if (imported.type == Engine::Model::PhysicsJointKind::Point)
                joint = std::make_unique<btPoint2PointConstraint>(
                    *firstNative, *secondNative,
                    frameA.getOrigin(), frameB.getOrigin());
            else if (imported.type == Engine::Model::PhysicsJointKind::ConeTwist)
            {
                auto cone = std::make_unique<btConeTwistConstraint>(
                    *firstNative, *secondNative, frameA, frameB);
                const glm::vec3 span = glm::abs(imported.angularLower);
                cone->setLimit(span.z, span.y, span.x,
                    imported.linearSpring.x, imported.linearSpring.y,
                    imported.linearSpring.z);
                cone->setDamping(imported.linearLower.x);
                cone->setFixThresh(imported.linearUpper.x);
                if (imported.linearLower.z != 0.f)
                {
                    cone->enableMotor(true);
                    cone->setMaxMotorImpulse(std::abs(imported.linearUpper.z));
                    cone->setMotorTargetInConstraintSpace(btQuaternion(
                        imported.angularSpring.x, imported.angularSpring.y,
                        imported.angularSpring.z));
                }
                joint = std::move(cone);
            }
            else if (imported.type == Engine::Model::PhysicsJointKind::Slider)
            {
                auto slider = std::make_unique<btSliderConstraint>(
                    *firstNative, *secondNative, frameA, frameB, true);
                slider->setLowerLinLimit(imported.linearLower.x * scale);
                slider->setUpperLinLimit(imported.linearUpper.x * scale);
                slider->setLowerAngLimit(imported.angularLower.x);
                slider->setUpperAngLimit(imported.angularUpper.x);
                if (imported.linearSpring.x != 0.f)
                {
                    slider->setPoweredLinMotor(true);
                    slider->setTargetLinMotorVelocity(imported.linearSpring.y);
                    slider->setMaxLinMotorForce(std::abs(imported.linearSpring.z));
                }
                if (imported.angularSpring.x != 0.f)
                {
                    slider->setPoweredAngMotor(true);
                    slider->setTargetAngMotorVelocity(imported.angularSpring.y);
                    slider->setMaxAngMotorForce(std::abs(imported.angularSpring.z));
                }
                joint = std::move(slider);
            }
            else if (imported.type == Engine::Model::PhysicsJointKind::Hinge)
            {
                btTransform hingeFrameA = frameA;
                btTransform hingeFrameB = frameB;
                const btQuaternion xToBulletHinge(btVector3(0, 1, 0),
                    SIMD_HALF_PI);
                hingeFrameA.setRotation(frameA.getRotation() * xToBulletHinge);
                hingeFrameB.setRotation(frameB.getRotation() * xToBulletHinge);
                auto hinge = std::make_unique<btHingeConstraint>(
                    *firstNative, *secondNative, hingeFrameA, hingeFrameB, true);
                hinge->setLimit(imported.angularLower.x,
                    imported.angularUpper.x, imported.linearSpring.x,
                    imported.linearSpring.y, imported.linearSpring.z);
                if (imported.angularSpring.x != 0.f)
                    hinge->enableAngularMotor(true, imported.angularSpring.y,
                        std::abs(imported.angularSpring.z));
                joint = std::move(hinge);
            }
            if (!joint) continue;
            m_impl->state->world->addConstraint(joint.get(), true);
            m_impl->pmxJoints.push_back(std::move(joint));
        }
    }
    }
    m_impl->lastSubstepCount = 0u;
    const auto afterSetup = m_impl->profilingEnabled
        ? StepClock::now() : StepClock::time_point{};
    m_impl->preparedBegin = stepBegin;
    m_impl->preparedAfterSetup = afterSetup;
    m_impl->stepPrepared = true;
    if (bodies.empty() && clothBodies.empty() && ikBones.empty())
    {
        m_impl->accumulatorSeconds = 0.0;
        m_impl->lastDroppedSeconds = 0.0;
        m_impl->lastStepTimings = {};
        return;
    }
}

void BulletPhysicsAdapter::SimulatePreparedStep()
{
    if (!m_impl->stepPrepared)
        throw std::logic_error("A physics step was not prepared");
    if (m_impl->activeBodies.empty() && m_impl->preparedClothBodies.empty() &&
        m_impl->preparedIkBones.empty()) return;
    using StepClock = std::chrono::steady_clock;
    const double deltaTime = m_impl->preparedDeltaTime;
    const auto& bodies = m_impl->activeBodies;
    const auto& ikBones = m_impl->preparedIkBones;

    Engine::Physics::PhysicsWorldState& physics = *m_impl->state;
    physics.world->getSolverInfo().m_numIterations =
        static_cast<int>(m_impl->solverIterations);
    const double inputDelta = std::max(0.0,
        std::isfinite(deltaTime) ? deltaTime : 0.0);
    const double maximumFrameDelta =
        m_impl->fixedStepSeconds * m_impl->maximumSubsteps;
    const double boundedDelta = std::min(inputDelta, maximumFrameDelta);
    m_impl->preparedBoundedDelta = boundedDelta;
    const double maximumPending = 2.0 * maximumFrameDelta;
    const double pending = m_impl->accumulatorSeconds + boundedDelta;
    m_impl->lastDroppedSeconds = inputDelta - boundedDelta +
        std::max(0.0, pending - maximumPending);
    m_impl->accumulatorSeconds = std::min(pending, maximumPending);
    const double epsilon = m_impl->fixedStepSeconds * 1e-9;
    const auto recordSubstepContacts = [&]()
    {
        const int manifoldCount = physics.dispatcher->getNumManifolds();
        for (int index = 0; index < manifoldCount; ++index)
        {
            btPersistentManifold* manifold = physics.dispatcher->getManifoldByIndexInternal(index);
            auto* first = static_cast<Engine::Components::RigidBody*>(manifold->getBody0()->getUserPointer());
            auto* second = static_cast<Engine::Components::RigidBody*>(manifold->getBody1()->getUserPointer());

            bool hasPenetratingContact = false;
            for (int contact = 0; contact < manifold->getNumContacts(); ++contact)
            {
                const btManifoldPoint& point = manifold->getContactPoint(contact);
                if (point.getDistance() <= 0.f)
                {
                    hasPenetratingContact = true;
                    break;
                }
            }
            if (hasPenetratingContact)
            {
                if (first && second)
                {
                    first->RegisterOverlap(second);
                    second->RegisterOverlap(first);
                }
            }

            for (int contact = 0; contact < manifold->getNumContacts(); ++contact)
            {
                const btManifoldPoint& point = manifold->getContactPoint(contact);
                if (point.getDistance() > 0.f) continue;
                if (first)
                {
                    first->m_isColliding = true;
                    const glm::vec3 firstUp = -first->GetGravityDirection();
                    if (glm::dot(Engine::Physics::ToGlm(point.m_normalWorldOnB),
                            firstUp) > 0.5f)
                        first->m_isGrounded = true;
                    if (first->Owner)
                    {
                        if (auto* mesh = first->Owner->GetComponent<
                                Engine::Components::MeshObjectCollider>();
                            mesh && mesh->IsActiveForBody(first))
                            mesh->RecordContact(second,
                                ContactIdentity(point, manifold->getBody1()),
                                m_impl->lastSubstepCount,
                                Engine::Physics::ToGlm(point.getPositionWorldOnA()),
                                Engine::Physics::ToGlm(point.m_normalWorldOnB),
                                point.getDistance(), point.getAppliedImpulse());
                        if (auto* cloth = first->Owner->GetComponent<Engine::Components::Cloth>())
                            cloth->NotifyRigidBodyCollision(
                                Engine::Physics::ToGlm(point.m_normalWorldOnB),
                                Engine::Physics::ToGlm(point.getPositionWorldOnA()),
                                point.getAppliedImpulse());
                    }
                }
                if (second)
                {
                    second->m_isColliding = true;
                    const glm::vec3 secondUp = -second->GetGravityDirection();
                    if (glm::dot(-Engine::Physics::ToGlm(point.m_normalWorldOnB),
                            secondUp) > 0.5f)
                        second->m_isGrounded = true;
                    if (second->Owner)
                    {
                        if (auto* mesh = second->Owner->GetComponent<
                                Engine::Components::MeshObjectCollider>();
                            mesh && mesh->IsActiveForBody(second))
                            mesh->RecordContact(first,
                                ContactIdentity(point, manifold->getBody0()),
                                m_impl->lastSubstepCount,
                                Engine::Physics::ToGlm(point.getPositionWorldOnB()),
                                -Engine::Physics::ToGlm(point.m_normalWorldOnB),
                                point.getDistance(), point.getAppliedImpulse());
                        if (auto* cloth = second->Owner->GetComponent<Engine::Components::Cloth>())
                            cloth->NotifyRigidBodyCollision(
                                -Engine::Physics::ToGlm(point.m_normalWorldOnB),
                                Engine::Physics::ToGlm(point.getPositionWorldOnB()),
                                point.getAppliedImpulse());
                    }
                }
            }
        }
    };
    const auto budgetBegin = StepClock::now();
    while (m_impl->lastSubstepCount < m_impl->maximumSubsteps &&
        m_impl->accumulatorSeconds + epsilon >= m_impl->fixedStepSeconds)
    {
        // Always perform the first due fixed step. Subsequent steps use the
        // remaining CPU budget, while a bounded backlog permits later frames
        // to catch up when simulation becomes cheaper.
        if (m_impl->targetStepMilliseconds > 0u &&
            m_impl->lastSubstepCount > 0u &&
            std::chrono::duration<double, std::milli>(
                StepClock::now() - budgetBegin).count() >=
                static_cast<double>(m_impl->targetStepMilliseconds))
            break;
        const uint32_t substepIndex = m_impl->lastSubstepCount;
        const auto substepBegin = m_impl->profilingEnabled
            ? StepClock::now() : StepClock::time_point{};
        // Reapply live settings at simulation cadence, not output cadence.
        // Besides making runtime edits visible, this prevents calls such as
        // setAngularFactor/updateInertiaTensor from making contact outcomes
        // depend on how fixed physics steps were grouped into video frames.
        for (Engine::Components::RigidBody* body : bodies)
            body->ApplyBodySettings();
        for (Engine::Components::IKBone* bone : ikBones)
            bone->ApplyLiveBodySettings();
        const auto beforeWorld = m_impl->profilingEnabled
            ? StepClock::now() : StepClock::time_point{};
        const btScalar step = static_cast<btScalar>(m_impl->fixedStepSeconds);
        // maxSubSteps = 0 disables Bullet's float accumulator. The engine's
        // double accumulator above makes chunking independent of output FPS.
        physics.world->stepSimulation(step, 0, step);
        const auto afterWorld = m_impl->profilingEnabled
            ? StepClock::now() : StepClock::time_point{};
        recordSubstepContacts();
        const auto afterContacts = m_impl->profilingEnabled
            ? StepClock::now() : StepClock::time_point{};
        for (Engine::Components::IKBone* bone : ikBones)
            bone->ApplyGroundedPoseGravity();
        m_impl->accumulatorSeconds -= m_impl->fixedStepSeconds;
        if (m_impl->accumulatorSeconds < 0.0 &&
            m_impl->accumulatorSeconds > -epsilon)
            m_impl->accumulatorSeconds = 0.0;
        if (m_impl->profilingEnabled &&
            substepIndex < m_impl->lastStepTimings.substepMs.size())
        {
            const auto ms = [](auto first, auto last)
            { return std::chrono::duration<double, std::milli>(last - first).count(); };
            m_impl->lastStepTimings.substepMs[substepIndex] =
                ms(substepBegin, StepClock::now());
            m_impl->lastStepTimings.bulletWorldMs[substepIndex] =
                ms(beforeWorld, afterWorld);
            m_impl->lastStepTimings.contactsMs[substepIndex] =
                ms(afterWorld, afterContacts);
        }
        ++m_impl->lastSubstepCount;
    }
    const auto afterSimulation = m_impl->profilingEnabled
        ? StepClock::now() : StepClock::time_point{};
    m_impl->preparedAfterSimulation = afterSimulation;
}

void BulletPhysicsAdapter::FinishPreparedStep()
{
    if (!m_impl->stepPrepared)
        throw std::logic_error("A physics step was not prepared");
    m_impl->stepPrepared = false;
    if (m_impl->activeBodies.empty() && m_impl->preparedClothBodies.empty() &&
        m_impl->preparedIkBones.empty()) return;
    using StepClock = std::chrono::steady_clock;
    const auto& bodies = m_impl->activeBodies;
    auto& ikBones = m_impl->preparedIkBones;
    const auto& clothBodies = m_impl->preparedClothBodies;
    const auto& meshColliders = m_impl->activeColliders;
    Engine::Scene::Scene& scene = *m_impl->scene;
    const double boundedDelta = m_impl->preparedBoundedDelta;
    const auto stepBegin = m_impl->preparedBegin;
    const auto afterSetup = m_impl->preparedAfterSetup;
    const auto afterSimulation = m_impl->preparedAfterSimulation;

    for (Engine::Components::RigidBody* body : bodies)
    {
        if (Engine::Physics::IsDynamic(*body))
            body->SyncTransformFromBody();
        body->m_editorTransformChanged = false;
    }
    for (Engine::Components::Cloth* cloth : clothBodies)
        if (!cloth->collisionMorph && cloth->IsSimulating())
            cloth->SyncMeshFromSoftBody();
    for (Engine::Components::IKBone* bone : ikBones)
        bone->SyncBoneFromBody();

    for (Engine::Components::MeshObjectCollider* collider : meshColliders)
        collider->ResolveContactSurfaces();
    if(m_impl->lastSubstepCount>0)
        for(auto* skeleton:scene.GetComponents<Engine::Components::Skeleton>())
            skeleton->ApplyMeshContactResponse(static_cast<float>(m_impl->lastSubstepCount*m_impl->fixedStepSeconds));
    for (Engine::Components::Cloth* cloth : clothBodies)
        if (cloth->collisionMorph)
            cloth->UpdateCollisionMorph(static_cast<float>(boundedDelta));
    // Secondary bone motion follows the final animated, IK, and physics pose.
    // Solve parents first even when scene objects were inserted out of order.
    std::stable_sort(ikBones.begin(), ikBones.end(),
        [](const auto* first, const auto* second)
        {
            const auto depth = [](const auto* bone)
            {
                unsigned result = 0;
                for (auto* parent = bone->Owner->Parent; parent;
                    parent = parent->Parent)
                    ++result;
                return result;
            };
            return depth(first) < depth(second);
        });
    for (Engine::Components::IKBone* bone : ikBones)
        bone->ApplyWiggle(static_cast<float>(boundedDelta));
    if (m_impl->profilingEnabled)
    {
        const auto ms = [](auto first, auto last)
        { return std::chrono::duration<double, std::milli>(last - first).count(); };
        m_impl->lastStepTimings.setupMs = ms(stepBegin, afterSetup);
        m_impl->lastStepTimings.simulationMs =
            ms(afterSetup, afterSimulation);
        m_impl->lastStepTimings.postMs =
            ms(afterSimulation, StepClock::now());
    }
}

void BulletPhysicsAdapter::AbortPreparedStep()
{
    m_impl->stepPrepared = false;
    m_impl->preparedClothBodies.clear();
    m_impl->preparedIkBones.clear();
}

void BulletPhysicsAdapter::Reset()
{
    AbortPreparedStep();
    m_impl->bodyRegistryRevision=UINT64_MAX; m_impl->activityRevision=UINT64_MAX;
    m_impl->activeBodies.clear(); m_impl->activeColliders.clear();
    ClearPmxJoints();
    Engine::Scene::Scene& scene = *m_impl->scene;
    for (const auto& object : scene.GetObjects())
        for (Engine::Core::Component* component : object->Components)
            if (auto* bone = dynamic_cast<Engine::Components::IKBone*>(component))
                bone->ResetWiggle();
    for (const auto& object : scene.GetObjects())
        for (Engine::Core::Component* component : object->Components)
            if (auto* skeleton = dynamic_cast<
                    Engine::Components::Skeleton*>(component))
                skeleton->ResetMeshContactResponse();
    for (const auto& object : scene.GetObjects())
        for (Engine::Core::Component* component : object->Components)
            if (auto* collider = dynamic_cast<
                    Engine::Components::MeshObjectCollider*>(component))
                collider->BeginContactFrame();
    for (const auto& object : scene.GetObjects())
        for (Engine::Core::Component* component : object->Components)
            if (auto* body = dynamic_cast<Engine::Components::RigidBody*>(component)) body->DestroyBody();
            else if (auto* cloth = dynamic_cast<Engine::Components::Cloth*>(component)) cloth->DestroySoftBody(true);
            else if (auto* bone = dynamic_cast<Engine::Components::IKBone*>(component)) bone->DestroyConstraint(true);
    for (const auto& object : scene.GetObjects())
        for (Engine::Core::Component* component : object->Components)
            if (auto* bone = dynamic_cast<Engine::Components::IKBone*>(component)) bone->DestroyBody(true);
    for (const auto& pair : m_impl->portalMeshColliders)
        if (pair.second.object)
            m_impl->state->world->removeCollisionObject(pair.second.object.get());
    m_impl->portalMeshColliders.clear();
    for (const auto& pair : m_impl->portalApertureColliders)
        if (pair.second.object)
            m_impl->state->world->removeCollisionObject(pair.second.object.get());
    m_impl->portalApertureColliders.clear();
    m_impl->state = std::make_unique<Engine::Physics::PhysicsWorldState>();
    m_impl->state->world->getSolverInfo().m_numIterations =
        static_cast<int>(m_impl->solverIterations);
    for (const auto& object : scene.GetObjects())
        for (Engine::Core::Component* component : object->Components)
            if (auto* body = dynamic_cast<Engine::Components::RigidBody*>(component))
                body->BindBulletState(nullptr);
            else if (auto* cloth = dynamic_cast<Engine::Components::Cloth*>(component))
                cloth->BindBulletState(nullptr);
            else if (auto* bone = dynamic_cast<Engine::Components::IKBone*>(component))
                bone->BindBulletState(nullptr);
    m_componentStates.clear();
    m_impl->accumulatorSeconds = 0.0;
    m_impl->lastSubstepCount = 0u;
    m_impl->lastDroppedSeconds = 0.0;
}
}
