#pragma once

#include "Core/Physics/PhysicsEngine.h"
#include <cstddef>
#include <cstdint>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <memory>
#include <vector>

namespace Engine::Scene { class Scene; }
namespace Engine::Core { class Object; }
namespace Engine::Components { class RigidBody; }
namespace Engine::Components { class Cloth; class IKBone; }

namespace Engine::Physics
{
class IPhysicsAdapter;
enum class RigidBodyAction : uint8_t
{
    AddForce, AddTorque, AddImpulse, AddAngularImpulse,
    SetWorldPosition, SetWorldPose, SetLinearVelocity,
    SetAngularVelocity, SetGravityDirection, StopMotion
};
enum class RigidBodyVector : uint8_t
{
    LinearVelocity, AngularVelocity
};
class Physics
{
public:
    struct RaycastHit
    {
        Engine::Core::Object* object = nullptr;
        Engine::Components::RigidBody* rigidBody = nullptr;
        glm::vec3 point { 0.f };
        glm::vec3 normal { 0.f, 1.f, 0.f };
        float distance = 0.f;
    };

    explicit Physics(Engine::Scene::Scene& scene);
    Physics(Engine::Scene::Scene& scene, std::unique_ptr<IPhysicsAdapter> adapter);
    ~Physics();

    Physics(const Physics&) = delete;
    Physics& operator=(const Physics&) = delete;

    void Step(double deltaTime);
    void PrepareStep(double deltaTime);
    void SimulatePreparedStep();
    void FinishPreparedStep();
    void AbortPreparedStep();
    void Reset();

    // Advances the selected adapter in fixed quanta, independently of output
    // frame sampling.
    void ConfigureFixedStep(double seconds, uint32_t maximumSubsteps,
        uint32_t solverIterations);
    void ConfigureStepBudget(uint32_t targetMilliseconds,
        uint32_t maximumSubsteps);
    double GetFixedStep() const;
    uint32_t GetMaximumSubsteps() const;
    uint32_t GetSolverIterations() const;
    uint32_t GetLastSubstepCount() const;

    // Returns every adapter hit in ascending distance order.
    std::vector<RaycastHit> RaycastAll(const glm::vec3& origin,
        const glm::vec3& direction, float maxDistance,
        uint32_t collisionMask = ~0u) const;
    // Sweeps a sphere along a straight segment and returns every hit.
    std::vector<RaycastHit> SweepSphereAll(const glm::vec3& origin,
        const glm::vec3& direction, float maxDistance, float radius,
        uint32_t collisionMask = ~0u) const;
    struct SphereSweepRequest
    {
        glm::vec3 origin { 0.f };
        glm::vec3 direction { 0.f };
        float distance = 0.f;
        float radius = 0.f;
        uint32_t collisionMask = ~0u;
    };
    // Call on the simulation owner between physics steps. The native world is
    // stable for the complete ordered batch; no worker touches it.
    std::vector<std::vector<RaycastHit>> SweepSphereBatch(
        const std::vector<SphereSweepRequest>& requests) const;

    void ApplyRigidBodyAction(Engine::Components::RigidBody& body,
        RigidBodyAction action, const glm::vec3& value,
        const glm::quat& rotation = {});
    glm::vec3 ReadRigidBodyVector(const Engine::Components::RigidBody& body,
        RigidBodyVector value) const;
    bool GetRigidBodyBounds(const Engine::Components::RigidBody& body,
        glm::vec3& minimum, glm::vec3& maximum) const;
    bool GetRigidBodyHullVertex(const Engine::Components::RigidBody& body,
        size_t index, glm::vec3& position) const;
    uint64_t GetRigidBodyGeneration(
        const Engine::Components::RigidBody& body) const;
    void NotifyRigidBodyTransformChanged(Engine::Components::RigidBody& body);
    void DestroyRigidBody(Engine::Components::RigidBody& body);
    bool IsClothSimulating(const Engine::Components::Cloth& cloth) const;
    void ResetCloth(Engine::Components::Cloth& cloth);
    void DestroyCloth(Engine::Components::Cloth& cloth);
    bool IsIKBoneSimulating(const Engine::Components::IKBone& bone) const;
    bool IsIKBoneUsingSkinnedCollider(
        const Engine::Components::IKBone& bone) const;
    bool GetIKBoneContactSeparation(const Engine::Components::IKBone& bone,
        const Engine::Components::RigidBody* other, float& separation) const;
    glm::vec3 ApplyIKBoneMeshContactTorque(Engine::Components::IKBone& bone,
        const glm::vec3& torqueImpulse, float limitPerMass);
    void ResetIKBone(Engine::Components::IKBone& bone);
    void DestroyIKBone(Engine::Components::IKBone& bone);

    IPhysicsAdapter& GetAdapter();
    const IPhysicsAdapter& GetAdapter() const;
    const char* GetAdapterName() const;
    // Which simulation runs this scene. A choice made here stays, whatever
    // the project setting says; its bodies start anew. Not during a step.
    PhysicsEngine GetEngine() const;
    void SetEngine(PhysicsEngine engine);

private:
    std::unique_ptr<IPhysicsAdapter> m_adapter;
};
}
