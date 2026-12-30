#pragma once

#include "Core/Physics/IPhysicsAdapter.h"
#include <array>
#include <unordered_map>

namespace Engine::Physics
{
// Connects a scene's components to the simulation. Which engine simulates is
// behind PhysicsBackend: the project setting, or the scene's own choice.
class ScenePhysicsAdapter final : public IPhysicsAdapter
{
public:
    using RaycastHit = Physics::RaycastHit;

    explicit ScenePhysicsAdapter(Engine::Scene::Scene& scene);
    ~ScenePhysicsAdapter() override;
    const char* Name() const override;
    PhysicsBackend& GetBackend() override;
    PhysicsEngine GetEngine() const override;
    void SetEngine(PhysicsEngine engine) override;
    void Step(double deltaTime) override;
    void PrepareStep(double deltaTime) override;
    void SimulatePreparedStep() override;
    void FinishPreparedStep() override;
    void AbortPreparedStep() override;
    void Reset() override;
    void ConfigureFixedStep(double seconds, uint32_t maximumSubsteps,
        uint32_t solverIterations) override;
    void ConfigureStepBudget(uint32_t targetMilliseconds,
        uint32_t maximumSubsteps) override;
    double GetFixedStep() const override;
    uint32_t GetMaximumSubsteps() const override;
    uint32_t GetSolverIterations() const override;
    uint32_t GetLastSubstepCount() const override;
    double GetLastDroppedSeconds() const;
    double GetPendingSeconds() const;
    struct StepTimings
    {
        double setupMs = 0.0;
        double simulationMs = 0.0;
        double postMs = 0.0;
        std::array<double, 12> substepMs{};
        std::array<double, 12> worldMs{};
        std::array<double, 12> contactsMs{};
    };
    void SetProfilingEnabled(bool enabled);
    StepTimings GetLastStepTimings() const;
    uint64_t GetImportedJointRebuildCount() const;
    std::vector<RaycastHit> RaycastAll(const glm::vec3& origin,
        const glm::vec3& direction, float maxDistance,
        uint32_t collisionMask) const override;
    std::vector<RaycastHit> SweepSphereAll(const glm::vec3& origin,
        const glm::vec3& direction, float maxDistance, float radius,
        uint32_t collisionMask) const override;
    void ApplyRigidBodyAction(Engine::Components::RigidBody& body,
        RigidBodyAction action, const glm::vec3& value,
        const glm::quat& rotation) override;
    glm::vec3 ReadRigidBodyVector(
        const Engine::Components::RigidBody& body,
        RigidBodyVector value) const override;
    bool GetRigidBodyBounds(const Engine::Components::RigidBody& body,
        glm::vec3& minimum, glm::vec3& maximum) const override;
    bool GetRigidBodyHullVertex(const Engine::Components::RigidBody& body,
        size_t index, glm::vec3& position) const override;
    uint64_t GetRigidBodyGeneration(
        const Engine::Components::RigidBody& body) const override;
    void NotifyRigidBodyTransformChanged(
        Engine::Components::RigidBody& body) override;
    void BeforeRigidBodyDestroyed(
        Engine::Components::RigidBody& body) override;
    void DestroyRigidBody(Engine::Components::RigidBody& body) override;
    bool IsClothSimulating(const Engine::Components::Cloth& cloth) const override;
    void ResetCloth(Engine::Components::Cloth& cloth) override;
    void DestroyCloth(Engine::Components::Cloth& cloth) override;
    bool IsIKBoneSimulating(const Engine::Components::IKBone& bone) const override;
    bool IsIKBoneUsingSkinnedCollider(
        const Engine::Components::IKBone& bone) const override;
    bool GetIKBoneContactSeparation(const Engine::Components::IKBone& bone,
        const Engine::Components::RigidBody* other,
        float& separation) const override;
    glm::vec3 ApplyIKBoneMeshContactTorque(Engine::Components::IKBone& bone,
        const glm::vec3& torqueImpulse, float limitPerMass) override;
    void ResetIKBone(Engine::Components::IKBone& bone) override;
    void DestroyIKBone(Engine::Components::IKBone& bone) override;

private:
    void ChangeEngine(PhysicsEngine engine);
    void ResetOn(PhysicsEngine engine);
    void EnsureRigidBodyState(Engine::Components::RigidBody& body);
    void EnsureClothState(Engine::Components::Cloth& cloth);
    void EnsureIKBoneState(Engine::Components::IKBone& bone);
    void ClearPmxJoints();
    struct Impl;
    Impl* m_impl = nullptr;
    std::unordered_map<const void*, std::unique_ptr<PhysicsComponentState>>
        m_componentStates;
};
}
