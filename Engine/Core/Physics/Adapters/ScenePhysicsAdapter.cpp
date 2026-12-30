#include "Core/Physics/Adapters/ScenePhysicsAdapter.h"
#include "Core/Components/Physics/Cloth.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Components/Physics/MeshObjectCollider.h"
#include "Core/Components/Animation/BoneContactResponse.h"
#include "Core/Components/Animation/IKBone.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Components/Physics/RigPhysicsBinding.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Diagnostics/EngineLog.h"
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
uint64_t ContactIdentity(const ContactPoint& point, const BackendBody* other)
{
    uint64_t hash = 1469598103934665603ull;
    const auto mix = [&hash](uint64_t value)
    {
        hash ^= value;
        hash *= 1099511628211ull;
    };
    mix(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(other)));
    // The local contact positions survive root translation and
    // rotation. Quantization groups small contact-point drift across steps.
    for (const glm::vec3& local : { point.localA, point.localB })
        for (int axis = 0; axis < 3; ++axis)
            mix(static_cast<uint64_t>(static_cast<int64_t>(
                std::llround(local[axis] * 100.f))));
    return hash;
}

}

struct ScenePhysicsAdapter::Impl
{
    explicit Impl(Engine::Scene::Scene& owner)
        : scene(&owner), backend(CreatePhysicsBackend(DefaultPhysicsEngine())) {}
    Engine::Scene::Scene* scene = nullptr;
    std::unique_ptr<PhysicsBackend> backend;
    bool ownChoice = false;   // SetEngine was called: the default no longer matters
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
    ScenePhysicsAdapter::StepTimings lastStepTimings{};
    std::vector<std::unique_ptr<BackendJoint>> pmxJoints;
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

ScenePhysicsAdapter::ScenePhysicsAdapter(Engine::Scene::Scene& scene) : m_impl(new Impl(scene)) {}
ScenePhysicsAdapter::~ScenePhysicsAdapter()
{
    // The world first: what still refers to it then only lets go.
    m_impl->backend->Close();
    m_impl->pmxJoints.clear();
    m_componentStates.clear();
    delete m_impl;
}
void ScenePhysicsAdapter::ClearPmxJoints()
{
    m_impl->pmxJoints.clear();
    m_impl->pmxBindings.clear();
}
PhysicsBackend& ScenePhysicsAdapter::GetBackend() { return *m_impl->backend; }
PhysicsEngine ScenePhysicsAdapter::GetEngine() const { return m_impl->backend->Kind(); }
const char* ScenePhysicsAdapter::Name() const { return PhysicsEngineName(GetEngine()); }
void ScenePhysicsAdapter::SetEngine(PhysicsEngine engine)
{
    if (m_impl->stepPrepared)
        throw std::logic_error("The physics engine can not change during a step");
    m_impl->ownChoice = true;
    ChangeEngine(engine);
}
void ScenePhysicsAdapter::ChangeEngine(PhysicsEngine engine)
{
    if (engine == GetEngine()) return;
    const PhysicsEngine before = GetEngine();
    // Bodies, joints and cloth begin anew where their objects are.
    ResetOn(engine);
    Engine::Core::EngineLog(Engine::Core::EngineLogLevel::Info, std::string("[Physics] The scene now runs on ") +
        PhysicsEngineName(engine) + " instead of " + PhysicsEngineName(before) + ".");
}

std::unique_ptr<IPhysicsAdapter> CreateScenePhysicsAdapter(
    Engine::Scene::Scene& scene)
{
    return std::make_unique<ScenePhysicsAdapter>(scene);
}

void ScenePhysicsAdapter::EnsureRigidBodyState(
    Engine::Components::RigidBody& body)
{
    if (m_componentStates.find(&body) != m_componentStates.end())
        return;
    auto state = Engine::Components::RigidBody::MakePhysicsState();
    body.BindPhysicsState(state.get());
    m_componentStates.emplace(&body, std::move(state));
}

void ScenePhysicsAdapter::EnsureClothState(Engine::Components::Cloth& cloth)
{
    if (m_componentStates.find(&cloth) != m_componentStates.end())
        return;
    auto state = Engine::Components::Cloth::MakePhysicsState();
    cloth.BindPhysicsState(state.get());
    m_componentStates.emplace(&cloth, std::move(state));
}

void ScenePhysicsAdapter::EnsureIKBoneState(Engine::Components::IKBone& bone)
{
    if (m_componentStates.find(&bone) != m_componentStates.end())
        return;
    auto state = Engine::Components::IKBone::MakePhysicsState();
    bone.BindPhysicsState(state.get());
    m_componentStates.emplace(&bone, std::move(state));
}

void ScenePhysicsAdapter::ApplyRigidBodyAction(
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

glm::vec3 ScenePhysicsAdapter::ReadRigidBodyVector(
    const Engine::Components::RigidBody& body, RigidBodyVector value) const
{
    switch (value)
    {
    case RigidBodyVector::LinearVelocity: return body.NativeGetLinearVelocity();
    case RigidBodyVector::AngularVelocity: return body.NativeGetAngularVelocity();
    }
    return glm::vec3(0.f);
}

bool ScenePhysicsAdapter::GetRigidBodyBounds(
    const Engine::Components::RigidBody& body,
    glm::vec3& minimum, glm::vec3& maximum) const
{
    return body.NativeGetWorldCollisionBounds(minimum, maximum);
}

bool ScenePhysicsAdapter::GetRigidBodyHullVertex(
    const Engine::Components::RigidBody& body, size_t index,
    glm::vec3& position) const
{
    return body.NativeGetWorldMeshHullVertex(index, position);
}

uint64_t ScenePhysicsAdapter::GetRigidBodyGeneration(
    const Engine::Components::RigidBody& body) const
{
    return body.NativeGetPhysicsBodyGeneration();
}

void ScenePhysicsAdapter::NotifyRigidBodyTransformChanged(
    Engine::Components::RigidBody& body)
{
    if (!m_impl->pmxJoints.empty()) ClearPmxJoints();
    EnsureRigidBodyState(body);
    body.NativeNotifyEditorTransformChanged();
}

void ScenePhysicsAdapter::BeforeRigidBodyDestroyed(
    Engine::Components::RigidBody&)
{
    if (!m_impl->pmxJoints.empty()) ClearPmxJoints();
}

void ScenePhysicsAdapter::DestroyRigidBody(Engine::Components::RigidBody& body)
{
    ClearPmxJoints();
    body.DestroyBody();
    body.BindPhysicsState(nullptr);
    m_componentStates.erase(&body);
}

bool ScenePhysicsAdapter::IsClothSimulating(
    const Engine::Components::Cloth& cloth) const
{
    return cloth.NativeIsSimulating();
}

void ScenePhysicsAdapter::ResetCloth(Engine::Components::Cloth& cloth)
{
    EnsureClothState(cloth);
    cloth.NativeResetSimulation();
}

void ScenePhysicsAdapter::DestroyCloth(Engine::Components::Cloth& cloth)
{
    cloth.DestroySoftBody(true);
    cloth.BindPhysicsState(nullptr);
    m_componentStates.erase(&cloth);
}

bool ScenePhysicsAdapter::IsIKBoneSimulating(
    const Engine::Components::IKBone& bone) const
{
    return bone.NativeIsSimulating();
}

bool ScenePhysicsAdapter::IsIKBoneUsingSkinnedCollider(
    const Engine::Components::IKBone& bone) const
{
    return bone.NativeIsUsingSkinnedCollider();
}

bool ScenePhysicsAdapter::GetIKBoneContactSeparation(
    const Engine::Components::IKBone& bone,
    const Engine::Components::RigidBody* other,
    float& separation) const
{
    return bone.NativeGetContactSeparation(other, separation);
}

glm::vec3 ScenePhysicsAdapter::ApplyIKBoneMeshContactTorque(
    Engine::Components::IKBone& bone,
    const glm::vec3& torqueImpulse, float limitPerMass)
{
    EnsureIKBoneState(bone);
    return bone.NativeApplyMeshContactTorque(torqueImpulse, limitPerMass);
}

void ScenePhysicsAdapter::ResetIKBone(Engine::Components::IKBone& bone)
{
    EnsureIKBoneState(bone);
    bone.NativeResetSimulation();
}

void ScenePhysicsAdapter::DestroyIKBone(Engine::Components::IKBone& bone)
{
    bone.DestroyConstraint();
    bone.DestroyBody();
    bone.BindPhysicsState(nullptr);
    m_componentStates.erase(&bone);
}

void ScenePhysicsAdapter::ConfigureFixedStep(double seconds, uint32_t maximumSubsteps,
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
    m_impl->backend->SetIterations(static_cast<int>(solverIterations));
}

void ScenePhysicsAdapter::ConfigureStepBudget(uint32_t targetMilliseconds,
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

double ScenePhysicsAdapter::GetFixedStep() const { return m_impl->fixedStepSeconds; }
uint32_t ScenePhysicsAdapter::GetMaximumSubsteps() const { return m_impl->maximumSubsteps; }
uint32_t ScenePhysicsAdapter::GetSolverIterations() const { return m_impl->solverIterations; }
uint32_t ScenePhysicsAdapter::GetLastSubstepCount() const { return m_impl->lastSubstepCount; }
double ScenePhysicsAdapter::GetLastDroppedSeconds() const
{ return m_impl->lastDroppedSeconds; }
double ScenePhysicsAdapter::GetPendingSeconds() const
{ return m_impl->accumulatorSeconds; }
void ScenePhysicsAdapter::SetProfilingEnabled(bool enabled)
{ m_impl->profilingEnabled = enabled; }
ScenePhysicsAdapter::StepTimings ScenePhysicsAdapter::GetLastStepTimings() const
{ return m_impl->lastStepTimings; }
uint64_t ScenePhysicsAdapter::GetImportedJointRebuildCount() const
{ return m_impl->pmxJointRebuildCount; }

namespace
{
std::vector<Physics::RaycastHit> SortedHits(const std::vector<BackendHit>& found, float distance)
{
    std::vector<Physics::RaycastHit> hits;
    hits.reserve(found.size());
    for (const BackendHit& entry : found)
    {
        Physics::RaycastHit hit;
        hit.point = entry.point;
        hit.normal = entry.normal;
        hit.distance = entry.fraction * distance;
        if (entry.body && entry.body->owner)
        {
            hit.rigidBody = entry.body->owner;
            hit.object = hit.rigidBody->Owner;
        }
        hits.push_back(hit);
    }
    std::sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) { return a.distance < b.distance; });
    return hits;
}
}

std::vector<ScenePhysicsAdapter::RaycastHit> ScenePhysicsAdapter::RaycastAll(
    const glm::vec3& origin, const glm::vec3& direction, float maxDistance,
    uint32_t collisionMask) const
{
    const float length = glm::length(direction);
    if (!std::isfinite(maxDistance) || maxDistance <= 0.f || !std::isfinite(length) || length <= 1e-6f)
        return {};
    std::vector<BackendHit> found;
    m_impl->backend->RayCast(origin, origin + direction / length * maxDistance, collisionMask, found);
    return SortedHits(found, maxDistance);
}

std::vector<ScenePhysicsAdapter::RaycastHit>
ScenePhysicsAdapter::SweepSphereAll(const glm::vec3& origin,
    const glm::vec3& direction, float maxDistance, float radius,
    uint32_t collisionMask) const
{
    const float length = glm::length(direction);
    if (!std::isfinite(maxDistance) || maxDistance <= 0.f || !std::isfinite(radius) || radius <= 0.f ||
        !std::isfinite(length) || length <= 1e-6f)
        return {};
    std::vector<BackendHit> found;
    m_impl->backend->SphereCast(origin, origin + direction / length * maxDistance, radius, collisionMask, found);
    return SortedHits(found, maxDistance);
}

PhysicsBackend& BackendFor(Engine::Scene::Scene* scene)
{
    return scene->GetPhysics().GetAdapter().GetBackend();
}

void ScenePhysicsAdapter::Step(double deltaTime)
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

void ScenePhysicsAdapter::PrepareStep(double deltaTime)
{
    using StepClock = std::chrono::steady_clock;
    if (m_impl->stepPrepared)
        throw std::logic_error("A physics step is already prepared");
    m_impl->preparedDeltaTime = deltaTime;
    if (!m_impl->ownChoice) ChangeEngine(DefaultPhysicsEngine());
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
        // only inspect independent component metadata; native setup and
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
    // bodies was ~5 % of the simulation thread, 2026-12-06); native work
    // (EnsureBody, transform sync) stays here, in body order.
    // ENGINE_PHYSICS_PARALLEL_CHECK=0: serial (A/B).
    static const bool parallelCheck=[] { const char* v=std::getenv("ENGINE_PHYSICS_PARALLEL_CHECK"); return !(v && v[0]=='0'); }();
    for(auto* body:bodies) if(!body->HasPhysicsState()) EnsureRigidBodyState(*body);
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
            bone->DestroyBody();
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
            JointDescription d;
            d.first = first ? first->GetBackendBody() : nullptr;
            d.second = second ? second->GetBackendBody() : nullptr;
            if ((first && !d.first) || (second && !d.second)) continue;
            d.imported = true;
            auto& s = d.settings;
            const auto frame = [scale](const glm::vec3& position,
                const glm::quat& rotation)
            {
                return Pose { position * scale, glm::normalize(rotation) };
            };
            const auto worldFrame = [root = object.get(), scale](const glm::vec3& position,
                const glm::quat& rotation)
            {
                const glm::mat4 world = root->transform.GetWorldMatrix();
                return Pose { glm::vec3(world * glm::vec4(position, 1.f)),
                    glm::normalize(glm::quat_cast(glm::mat3(world) / scale) * rotation) };
            };
            s.frameA = imported.bodyA < 0 ?
                worldFrame(imported.frameAPosition, imported.frameARotation) :
                frame(imported.frameAPosition, imported.frameARotation);
            s.frameB = imported.bodyB < 0 ?
                worldFrame(imported.frameBPosition, imported.frameBRotation) :
                frame(imported.frameBPosition, imported.frameBRotation);
            using Kind = Engine::Model::PhysicsJointKind;
            using Dynamics::JointType;
            if (imported.type == Kind::SpringSixDof || imported.type == Kind::SixDof)
            {
                s.type = JointType::SixDof;
                s.linearLower = imported.linearLower * scale;
                s.linearUpper = imported.linearUpper * scale;
                s.angularLower = imported.angularLower;
                s.angularUpper = imported.angularUpper;
                if (imported.type == Kind::SpringSixDof)
                {
                    s.linearStiffness = glm::abs(imported.linearSpring);
                    s.angularStiffness = glm::abs(imported.angularSpring);
                }
            }
            else if (imported.type == Kind::Point) s.type = JointType::Point;
            else if (imported.type == Kind::ConeTwist)
            {
                s.type = JointType::ConeTwist;
                const glm::vec3 span = glm::abs(imported.angularLower);
                s.twist = span.x;
                s.swingY = span.y;
                s.swingZ = span.z;
                d.softness = imported.linearSpring.x;
                d.bias = imported.linearSpring.y;
                d.relaxation = imported.linearSpring.z;
                d.damping = imported.linearLower.x;
                d.fixThreshold = imported.linearUpper.x;
                if (imported.linearLower.z != 0.f)
                {
                    s.poseMotor = true;
                    // The file gives the impulse of a step of a sixtieth of a second.
                    s.poseTorque = std::abs(imported.linearUpper.z) * 60.f;
                    s.poseTarget = glm::angleAxis(imported.angularSpring.x, glm::vec3(0.f, 1.f, 0.f)) *
                        glm::angleAxis(imported.angularSpring.y, glm::vec3(1.f, 0.f, 0.f)) *
                        glm::angleAxis(imported.angularSpring.z, glm::vec3(0.f, 0.f, 1.f));
                }
            }
            else if (imported.type == Kind::Slider)
            {
                s.type = JointType::Slider;
                s.linearLower.x = imported.linearLower.x * scale;
                s.linearUpper.x = imported.linearUpper.x * scale;
                s.angularLower.x = imported.angularLower.x;
                s.angularUpper.x = imported.angularUpper.x;
                s.linearMotor = imported.linearSpring.x != 0.f;
                s.linearSpeed = imported.linearSpring.y;
                s.linearForce = std::abs(imported.linearSpring.z);
                s.angularMotor = imported.angularSpring.x != 0.f;
                s.angularSpeed = imported.angularSpring.y;
                s.angularTorque = std::abs(imported.angularSpring.z);
            }
            else if (imported.type == Kind::Hinge)
            {
                s.type = JointType::Hinge;
                // The file's hinge turns about x, a joint's about z.
                const glm::quat xToZ = glm::angleAxis(glm::half_pi<float>(), glm::vec3(0.f, 1.f, 0.f));
                s.frameA.q = s.frameA.q * xToZ;
                s.frameB.q = s.frameB.q * xToZ;
                s.angularLower.z = imported.angularLower.x;
                s.angularUpper.z = imported.angularUpper.x;
                d.softness = imported.linearSpring.x;
                d.bias = imported.linearSpring.y;
                d.relaxation = imported.linearSpring.z;
                s.angularMotor = imported.angularSpring.x != 0.f;
                s.angularSpeed = imported.angularSpring.y;
                s.angularTorque = std::abs(imported.angularSpring.z) * 60.f;
            }
            else continue;
            auto joint = m_impl->backend->CreateJoint(d);
            if (!joint) continue;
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

void ScenePhysicsAdapter::SimulatePreparedStep()
{
    if (!m_impl->stepPrepared)
        throw std::logic_error("A physics step was not prepared");
    if (m_impl->activeBodies.empty() && m_impl->preparedClothBodies.empty() &&
        m_impl->preparedIkBones.empty()) return;
    using StepClock = std::chrono::steady_clock;
    const double deltaTime = m_impl->preparedDeltaTime;
    const auto& bodies = m_impl->activeBodies;
    const auto& ikBones = m_impl->preparedIkBones;

    PhysicsBackend& backend = *m_impl->backend;
    backend.SetIterations(static_cast<int>(m_impl->solverIterations));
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
    const auto recordContact = [&](const ContactPoint& point, Engine::Components::RigidBody* body,
        Engine::Components::RigidBody* other, const BackendBody* otherNative,
        const glm::vec3& place, const glm::vec3& normal)
    {
        body->m_isColliding = true;
        if (glm::dot(normal, -body->GetGravityDirection()) > 0.5f)
            body->m_isGrounded = true;
        if (!body->Owner) return;
        if (auto* mesh = body->Owner->GetComponent<Engine::Components::MeshObjectCollider>();
            mesh && mesh->IsActiveForBody(body))
            mesh->RecordContact(other, ContactIdentity(point, otherNative), m_impl->lastSubstepCount,
                place, normal, point.distance, point.impulse);
        if (auto* cloth = body->Owner->GetComponent<Engine::Components::Cloth>())
            cloth->NotifyRigidBodyCollision(normal, place, point.impulse);
    };
    const auto recordSubstepContacts = [&]()
    {
        backend.VisitContacts([&](const ContactPair& pair)
        {
            auto* first = pair.a ? pair.a->owner : nullptr;
            auto* second = pair.b ? pair.b->owner : nullptr;
            if (first && second)
            {
                first->RegisterOverlap(second);
                second->RegisterOverlap(first);
            }
            for (const ContactPoint& point : pair.points)
            {
                if (first) recordContact(point, first, second, pair.b, point.onA, point.normal);
                if (second) recordContact(point, second, first, pair.a, point.onB, -point.normal);
            }
        });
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
        backend.Step(static_cast<float>(m_impl->fixedStepSeconds));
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
            m_impl->lastStepTimings.worldMs[substepIndex] =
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

void ScenePhysicsAdapter::FinishPreparedStep()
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
        for(auto* response:scene.GetComponents<Engine::Components::BoneContactResponse>())
            response->Apply(static_cast<float>(m_impl->lastSubstepCount*m_impl->fixedStepSeconds));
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

void ScenePhysicsAdapter::AbortPreparedStep()
{
    m_impl->stepPrepared = false;
    m_impl->preparedClothBodies.clear();
    m_impl->preparedIkBones.clear();
}

void ScenePhysicsAdapter::Reset()
{
    ResetOn(m_impl->ownChoice ? GetEngine() : DefaultPhysicsEngine());
}

void ScenePhysicsAdapter::ResetOn(PhysicsEngine engine)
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
            if (auto* response = dynamic_cast<
                    Engine::Components::BoneContactResponse*>(component))
                response->Reset();
    for (const auto& object : scene.GetObjects())
        for (Engine::Core::Component* component : object->Components)
            if (auto* collider = dynamic_cast<
                    Engine::Components::MeshObjectCollider*>(component))
                collider->BeginContactFrame();
    for (const auto& object : scene.GetObjects())
        for (Engine::Core::Component* component : object->Components)
            if (auto* body = dynamic_cast<Engine::Components::RigidBody*>(component)) body->DestroyBody();
            else if (auto* cloth = dynamic_cast<Engine::Components::Cloth*>(component)) cloth->DestroySoftBody(true);
            else if (auto* bone = dynamic_cast<Engine::Components::IKBone*>(component)) bone->DestroyConstraint();
    for (const auto& object : scene.GetObjects())
        for (Engine::Core::Component* component : object->Components)
            if (auto* bone = dynamic_cast<Engine::Components::IKBone*>(component)) bone->DestroyBody();
    // Kept until every component let go of it.
    const std::unique_ptr<PhysicsBackend> previous = std::move(m_impl->backend);
    previous->Close();
    m_impl->backend = CreatePhysicsBackend(engine);
    m_impl->backend->SetIterations(static_cast<int>(m_impl->solverIterations));
    for (const auto& object : scene.GetObjects())
        for (Engine::Core::Component* component : object->Components)
            if (auto* body = dynamic_cast<Engine::Components::RigidBody*>(component))
                body->BindPhysicsState(nullptr);
            else if (auto* cloth = dynamic_cast<Engine::Components::Cloth*>(component))
                cloth->BindPhysicsState(nullptr);
            else if (auto* bone = dynamic_cast<Engine::Components::IKBone*>(component))
                bone->BindPhysicsState(nullptr);
    m_componentStates.clear();
    m_impl->accumulatorSeconds = 0.0;
    m_impl->lastSubstepCount = 0u;
    m_impl->lastDroppedSeconds = 0.0;
}
}
