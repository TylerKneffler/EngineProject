#include "Core/Serialization/PrefabLoadProfile.h"
#include "Core/Physics2D/Physics2D.h"
#include <cstdlib>
#include <set>
#include <cstdio>
#include "Core/Scene/Scene.h"
#include "Core/Scene/SceneCounters.h"
#include "Core/Components/SpatialUpdateScheduler.h"
#include "Core/Components/TransformHierarchy.h"
#include "Core/Runtime/Game.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Materials/Material.h"
#include <typeinfo>
#include "Core/Components/Animation/TwoBoneIK.h"
#include "Core/Components/Animation/ChainIK.h"
#include "Core/Components/Animation/AnimationManager.h"
#include "Core/Components/Animation/RigController.h"
#include "Core/Components/Animation/RigConstraints.h"
#include "Core/Components/Animation/RigMorphControls.h"
#include "Core/Components/Animation/ControlRig.h"
#include "Core/Components/Physics/RigPhysicsBinding.h"
#include "Core/Components/Materials/MaterialPropertyMorph.h"
#include "Core/Components/Constraints/TransformConstraint.h"
#include "Core/Audio/Audio.h"
#include "Core/Components/Animation/SoftTissueSurface.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Components/Physics/Cloth.h"
#include "Core/Components/Animation/IKBone.h"
#include "Core/Components/Particles/ParticleEmitter.h"
#include "Core/Physics/Physics.h"
#include "Core/Physics/IPhysicsAdapter.h"
#include "Core/Input/NativeInputSnapshot.h"
#include "Core/Input/InputActions.h"
#include "Core/Input/Pointer.h"
#include "Core/Threading/ComponentUpdateScheduler.h"
#include "Core/Threading/JobScheduler.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <unordered_set>
#include <unordered_map>

namespace Engine::Scene
{
namespace
{
bool ContainsObject(const Engine::Core::Object* root,
    const Engine::Core::Object* candidate)
{
    if (!root)
        return false;
    if (root == candidate)
        return true;
    for (const Engine::Core::Object* child : root->Children)
        if (ContainsObject(child, candidate))
            return true;
    return false;
}
}

Scene::Scene()
    : Scene([](Scene& owner)
        { return Engine::Physics::CreateBulletPhysicsAdapter(owner); })
{
}

void Scene::AddObserver(ISceneObserver* observer)
{
    if (observer && std::find(m_observers.begin(), m_observers.end(),
            observer) == m_observers.end())
        m_observers.push_back(observer);
}

void Scene::RemoveObserver(ISceneObserver* observer)
{
    m_observers.erase(std::remove(m_observers.begin(), m_observers.end(),
        observer), m_observers.end());
}

Scene::Scene(PhysicsAdapterFactory physicsAdapterFactory)
    : m_transformHierarchy(std::make_unique<Engine::Components::TransformHierarchy>()),
      m_spatialUpdates(std::make_unique<Engine::Components::SpatialUpdateScheduler>()),
      m_counters(std::make_unique<SceneCounters>())
{
    m_physics = std::make_unique<Engine::Physics::Physics>(
        *this, physicsAdapterFactory ? physicsAdapterFactory(*this) : nullptr);
    m_physics2D = std::make_unique<Engine::Physics2D::World>(*this);
    m_inputActions = std::make_unique<Engine::Input::InputActions>();
    m_pointer = std::make_unique<Engine::Input::Pointer>();
    CommitPendingObjectChanges();
}

Scene::~Scene()
{
    // Observers may unregister (or delete themselves) while notified.
    const auto observers = m_observers;
    for (ISceneObserver* observer : observers)
        observer->OnSceneDestroying();
    m_observers.clear();
    try
    {
        FenceBackgroundWork();
        // Normal frame handoff empties this list. Protect a scene destroyed
        // before that handoff as well, including removal of its final object.
        if(!m_retiredRenderObjects.empty() && m_beforeGpuResourceDestruction)
            m_beforeGpuResourceDestruction();
    }
    catch (...) { /* Component destructors still join their own workers. */ }
    m_physics->Reset();
    m_physics2D->Reset();
    for (const auto& object : m_objects)
        if (object)
            object->OwnerScene = nullptr;
}

void Scene::FenceBackgroundWork()
{
    AssertOwnerThread();
    if (m_isUpdating)
        throw std::logic_error("Background work cannot be fenced during Update");
    FenceRenderReaders("Scene::FenceBackgroundWork");
    if (m_game)
        m_game->CancelPendingSceneLoad();
    FenceSceneGeneration();
    {
        const auto observers = m_observers;
        for (ISceneObserver* observer : observers)
            observer->OnBackgroundWorkFence();
    }
    // A worker can execute code from a reloadable script module. Join it
    // before replacing scene objects or unloading that module.
    for (const auto& object : m_objects)
        if (object) object->FenceBackgroundWork();
}

void Scene::RefreshUpdateRegistry()
{
    if(m_updateRegistryRevision==GetStructureRevision() && !m_updateRegistryFull &&
        m_updateRegistryDirty.empty()) return;
    const auto classify=[](Object* object) {
        bool updates=typeid(*object)!=typeid(Object),pose=false;
        for(auto* component:object->Components) if(component)
        {
            updates|=component->RequiresUpdate();
            pose|=dynamic_cast<Engine::Components::RigController*>(component) ||
                dynamic_cast<Engine::Components::MaterialPropertyMorph*>(component) ||
                dynamic_cast<Engine::Components::RigConstraints*>(component) ||
                dynamic_cast<Engine::Components::RigMorphControls*>(component) ||
                dynamic_cast<Engine::Components::ControlRig*>(component) ||
                dynamic_cast<Engine::Components::RigPhysicsBinding*>(component) ||
                dynamic_cast<Engine::Components::TwoBoneIK*>(component) ||
                dynamic_cast<Engine::Components::ChainIK*>(component) ||
                dynamic_cast<Engine::Components::TransformConstraint*>(component);
        }
        return std::pair<bool,bool>{updates,pose};
    };
    if(m_updateRegistryFull)
    {
        m_updateObjects.clear(); m_poseObjects.clear();
        for(const auto& object:m_objects)
        { const auto state=classify(object.get()); if(state.first) m_updateObjects.push_back(object.get()); if(state.second) m_poseObjects.push_back(object.get()); }
    }
    else for(auto* owner:m_updateRegistryDirty)
    {
        const auto state=m_componentRegistry.Contains(owner) ? classify(owner):std::pair<bool,bool>{false,false};
        const auto update=[&](auto& list,bool active) {
            auto found=std::find(list.begin(),list.end(),owner);
            if(active && found==list.end()) list.push_back(owner);
            else if(!active && found!=list.end()) list.erase(found);
        };
        update(m_updateObjects,state.first); update(m_poseObjects,state.second);
    }
    m_updateRegistryDirty.clear(); m_updateRegistryFull=false; m_updateRegistryRevision=GetStructureRevision();
}

void Scene::BeginUpdatePass()
{
    m_componentRegistry.ReleaseSnapshots();
    m_isUpdating = true;
}

const std::vector<Engine::Core::Object*>& Scene::GetUpdateObjects()
{
    RefreshUpdateRegistry();
    return m_updateObjects;
}

bool Scene::PreparesTransform(const Object& object)
{
    // ENGINE_SKIP_STATIC_LEAVES=0 snapshots every object again (A/B runs).
    static const bool skip = [] { const char* v = std::getenv("ENGINE_SKIP_STATIC_LEAVES"); return !(v && v[0] == '0'); }();
    if (!skip) return true;
    return !(object.Components.empty() && object.Children.empty() && object.IsStaticInHierarchy());
}

const std::vector<Engine::Components::Transform*>& Scene::GatherPreparedTransforms()
{
    // ENGINE_SKIP_STATIC_TRANSFORMS=0 keeps static objects in the list while
    // playing (A/B runs).
    static const bool skipStatic = [] { const char* v = std::getenv("ENGINE_SKIP_STATIC_TRANSFORMS"); return !(v && v[0] == '0'); }();
    const bool started = m_hasStarted;
    auto& values = m_transformPreparationScratch;
    if (m_preparedTransformsRevision == m_structureRevision && m_preparedTransformsStarted == started)
        return values;
    m_preparedTransformsRevision = m_structureRevision;
    m_preparedTransformsStarted = started;
    values.clear();
    // The structure changes nearly every frame while the city streams, and
    // one serial pass over every object (~50k, parent walks for the static
    // test) took ~1.3 ms of the update (2026-12-06). The pass only reads, so
    // it runs in ordered chunks on the workers; static transforms without a
    // world cache are settled afterwards here, on the owner thread.
    constexpr size_t Chunk = 2048;
    const size_t chunks = (m_objects.size() + Chunk - 1) / Chunk;
    struct Part { std::vector<Engine::Components::Transform*> moving, unsettled; };
    std::vector<Part> parts(chunks);
    const auto gather = [&](size_t chunk)
    {
        Part& part = parts[chunk];
        const size_t end = std::min(m_objects.size(), (chunk + 1) * Chunk);
        for (size_t index = chunk * Chunk; index < end; ++index)
        {
            Object& object = *m_objects[index];
            if (!PreparesTransform(object)) continue;
            if (started && skipStatic && object.IsStaticInHierarchy())
            {
                if (!object.transform.HasWorldCache()) part.unsettled.push_back(&object.transform);
                continue;
            }
            part.moving.push_back(&object.transform);
        }
    };
    if (chunks > 1) Engine::Threading::JobScheduler::Get().For(chunks, 1, gather);
    else if (chunks) gather(0);
    size_t total = 0;
    for (const Part& part : parts) total += part.moving.size();
    values.reserve(total);
    for (const Part& part : parts)
    {
        values.insert(values.end(), part.moving.begin(), part.moving.end());
        // Settle its cache on the owner thread, once (static: it stays valid).
        for (auto* transform : part.unsettled)
            if (!transform->HasWorldCache()) transform->GetWorldMatrixD();
    }
    return values;
}

void Scene::PrepareTransformHierarchy()
{
    // Shares the render preparation's list; both run on the owner thread.
    m_transformHierarchy->Prepare(GatherPreparedTransforms());
}

float Scene::GetDeltaTime() const
{
    return m_game ? m_game->GetDeltaTime() : 0.f;
}

const Engine::Time::SimulationClock& Scene::GetClock() const
{
    static const Engine::Time::SimulationClock stopped;
    return m_game ? m_game->GetClock() : stopped;
}

void Scene::SetParticleBudget(size_t capacity)
{
    m_particleBudget = std::min(capacity, size_t{100000});
    EnforceParticleBudget();
}

size_t Scene::GetParticleLiveCount() const
{
    size_t count=0;
    for(auto* emitter:GetComponents<Engine::Components::ParticleEmitter>()) count+=emitter->GetParticles().size();
    return count;
}
size_t Scene::GetParticleCapacityFor(const Engine::Components::ParticleEmitter* target) const
{
    size_t remaining=m_particleBudget;
    for(auto* emitter:GetComponents<Engine::Components::ParticleEmitter>())
    {
        if(emitter==target) continue;
        const auto reserved=std::max(emitter->GetParticles().size(),size_t(emitter->GetGpuReservedCapacity()));
        remaining=reserved>=remaining ? 0:remaining-reserved;
    }
    return remaining;
}
void Scene::EnforceParticleBudget()
{
    size_t remaining=m_particleBudget;
    for(auto* emitter:GetComponents<Engine::Components::ParticleEmitter>())
    {
        emitter->TrimToCapacity(remaining);
        const auto reserved=std::max(emitter->GetParticles().size(),size_t(emitter->GetGpuReservedCapacity()));
        remaining=reserved>=remaining ? 0:remaining-reserved;
    }
}

void Scene::ApplyPoseConstraints()
{
    RefreshUpdateRegistry();
    const auto poseObjects = m_poseObjects;
    for (auto* object : poseObjects)
        if (object && object->IsEnabledInHierarchy())
            if (auto* legacy = object->GetComponent<Engine::Components::RigController>())
                legacy->EnsureComponents();
    // Control rigs drive morph weights and bones below every constraint. Uploads
    // morph weights, so it stays on this thread.
    for (auto* object : poseObjects)
        if (object && object->IsEnabledInHierarchy())
            if (auto* controls = object->GetComponent<Engine::Components::ControlRig>())
            {
                controls->RemoveCorrectives();
                if (auto* constraints = object->GetComponent<Engine::Components::RigConstraints>()) constraints->RestorePose();
                if (auto* morphs = object->GetComponent<Engine::Components::RigMorphControls>()) morphs->RestoreBoneMorphs();
                controls->Apply();
            }
    for (auto* object : poseObjects)
        if (object && object->IsEnabledInHierarchy())
            for (Engine::Core::Component* component : object->Components)
                if (auto* morph = dynamic_cast<Engine::Components::MaterialPropertyMorph*>(component))
                    morph->Apply();
    const auto applyRig = [](Engine::Core::Object* object)
    {
        auto* constraints = object->GetComponent<Engine::Components::RigConstraints>();
        auto* morphs = object->GetComponent<Engine::Components::RigMorphControls>();
        if (constraints) constraints->RestorePose();
        if (morphs) morphs->ApplyBoneMorphs();
        if (constraints) constraints->Apply();
        if (auto* binding = object->GetComponent<Engine::Components::RigPhysicsBinding>())
            binding->Apply();
        if (morphs) morphs->ApplyImpulseMorphs();
    };
    auto& jobs = Engine::Threading::JobScheduler::Get();
    std::vector<Engine::Core::Object*> independentRigs;
    const auto finishIndependentRigs = [&]
    {
        jobs.For(independentRigs.size(), 1, [&](size_t index)
        { applyRig(independentRigs[index]); });
        independentRigs.clear();
    };
    for (auto* object : poseObjects)
    {
        if (!object || !object->IsEnabledInHierarchy()) continue;
        const auto* constraints = object->GetComponent<Engine::Components::RigConstraints>();
        const auto* morphs = object->GetComponent<Engine::Components::RigMorphControls>();
        const auto* binding = object->GetComponent<Engine::Components::RigPhysicsBinding>();
        if (!constraints && !morphs && !binding) continue;
        // Top-level rigs own disjoint transform trees. External parents and
        // impulse/physics bindings can read or change another tree or Bullet,
        // so they retain their original owner-thread position in the order.
        const bool independent = !object->Parent &&
            !binding &&
            (!constraints || constraints->externalParents.empty()) &&
            (!morphs || morphs->impulseMorphs.empty());
        if (independent)
            independentRigs.push_back(object);
        else
        {
            finishIndependentRigs();
            applyRig(object);
        }
    }
    finishIndependentRigs();
    for (auto* object : poseObjects)
        if (object && object->IsEnabledInHierarchy())
            for (Engine::Core::Component* component : object->Components)
                if (auto* ik = dynamic_cast<Engine::Components::TwoBoneIK*>(component))
                    ik->Apply();
    std::unordered_map<Engine::Core::Object*,
        std::vector<Engine::Components::ChainIK*>> chainGroups;
    std::vector<Engine::Core::Object*> chainRoots;
    for (auto* object : poseObjects)
        if (object && object->IsEnabledInHierarchy())
            for (auto* component : object->Components)
                if (auto* ik = dynamic_cast<Engine::Components::ChainIK*>(component))
                {
                    if (chainGroups.find(object) == chainGroups.end())
                        chainRoots.push_back(object);
                    chainGroups[object].push_back(ik);
                }
    for (auto* root : chainRoots)
        Engine::Components::ChainIK::ApplyGroup(chainGroups[root]);
    // Animation and IK establish the input pose. Constraint targets and
    // constrained parents must be evaluated before their dependents.
    std::vector<Engine::Components::TransformConstraint*> constraints;
    std::unordered_map<Engine::Core::Object*,
        std::vector<Engine::Components::TransformConstraint*>> byOwner;
    for (auto* object : poseObjects)
        if (object && object->IsEnabledInHierarchy())
            for (auto* component : object->Components)
                if (auto* constraint = dynamic_cast<
                        Engine::Components::TransformConstraint*>(component))
                {
                    constraints.push_back(constraint);
                    byOwner[object].push_back(constraint);
                }
    std::stable_sort(constraints.begin(), constraints.end(),
        [](const auto* left, const auto* right)
        { return left->evaluationPriority < right->evaluationPriority; });
    for (auto& [owner, ownerConstraints] : byOwner)
        std::stable_sort(ownerConstraints.begin(), ownerConstraints.end(),
            [](const auto* left, const auto* right)
            { return left->evaluationPriority < right->evaluationPriority; });
    std::unordered_map<Engine::Components::TransformConstraint*, int> state;
    std::unordered_map<Engine::Components::TransformConstraint*, bool> valid;
    const auto evaluate = [&](auto&& self,
        Engine::Components::TransformConstraint* constraint) -> bool
    {
        const int current = state[constraint];
        if (current == 2) return valid[constraint];
        if (current == 1) return false;
        state[constraint] = 1;
        bool okay = constraint->ValidationError().empty();
        const auto dependency = [&](Engine::Core::Object* object)
        {
            if (!okay) return;
            if (auto found = byOwner.find(object); found != byOwner.end())
                for (auto* candidate : found->second)
                    if (candidate != constraint && !self(self, candidate))
                    { okay = false; break; }
        };
        if (auto same = byOwner.find(constraint->Owner); same != byOwner.end())
            for (auto* earlier : same->second)
            {
                if (earlier == constraint) break;
                if (!self(self, earlier)) { okay = false; break; }
            }
        for (auto* parent = constraint->Owner->Parent; parent;
            parent = parent->Parent) dependency(parent);
        if (okay)
            for (auto* target = constraint->Target(); target;
                target = target->Parent) dependency(target);
        if (okay) constraint->Apply();
        state[constraint] = 2;
        valid[constraint] = okay;
        return okay;
    };
    for (auto* constraint : constraints) evaluate(evaluate, constraint);
    for (auto* object : poseObjects)
        if (object && object->IsEnabledInHierarchy())
            if (auto* controls = object->GetComponent<Engine::Components::ControlRig>())
                controls->RefreshPoseOutputs();
}

Engine::Core::Object* Scene::AddObject()
{
    return AddObjectWithId(m_nextObjectId.fetch_add(1, std::memory_order_relaxed));
}

Engine::Core::Object* Scene::AddObjectWithId(ObjectId id)
{
    AssertOwnerThread();
    auto obj = std::make_unique<Engine::Core::Object>();
    Engine::Core::Object* raw = obj.get();
    raw->OwnerScene = this;
    m_objectIds.emplace(raw, id);
    m_objectsById.emplace(id, raw);
    raw->SceneObjectId = id;
    if (m_isUpdating || m_isCommitting)
        m_pendingObjectAdditions.push_back(std::move(obj));
    else
    {
        m_objects.push_back(std::move(obj));
        m_componentRegistry.Adopt(raw);
    }
    NotifyStructureChanged(raw);
    return raw;
}

Engine::Core::Object* Scene::AddObject(const std::string& name)
{
    Engine::Core::Object* obj = AddObject();
    obj->name = name;
    obj->OwnerScene = this;
    return obj;
}

Engine::Core::Object* Scene::FindObjectByName(const std::string& name)
{
    const Scene* constScene = this;
    return const_cast<Engine::Core::Object*>(constScene->FindObjectByName(name));
}

const Engine::Core::Object* Scene::FindObjectByName(const std::string& name) const
{
    const auto findNamed = [&name](const auto& objects)
        -> const Engine::Core::Object*
    {
        for (const auto& object : objects)
        {
            if (object && object->name == name)
                return object.get();
        }
        return nullptr;
    };
    if (const Engine::Core::Object* object = findNamed(m_objects))
        return object;
    return findNamed(m_pendingObjectAdditions);
}

bool Scene::TryGetObjectPath(const Engine::Core::Object* object, ObjectPath& path) const
{
    path.clear();
    if (!object)
        return false;

    for (const Engine::Core::Object* current = object; current; current = current->Parent)
    {
        std::size_t index = 0;
        bool found = false;
        if (current->Parent)
        {
            const auto& siblings = current->Parent->Children;
            const auto position =
                std::find(siblings.begin(), siblings.end(), current);
            if (position != siblings.end())
            {
                index = static_cast<std::size_t>(
                    position - siblings.begin());
                found = true;
            }
        }
        else
        {
            for (const auto& candidate : m_objects)
            {
                if (candidate->Parent)
                    continue;
                if (candidate.get() == current)
                {
                    found = true;
                    break;
                }
                ++index;
            }
        }

        if (!found)
        {
            path.clear();
            return false;
        }
        path.push_back(index);
    }

    std::reverse(path.begin(), path.end());
    return true;
}

Engine::Core::Object* Scene::FindObjectByPath(const ObjectPath& path) const
{
    if (path.empty())
        return nullptr;

    Engine::Core::Object* current = nullptr;
    std::size_t rootIndex = 0;
    for (const auto& candidate : m_objects)
    {
        if (candidate->Parent)
            continue;
        if (rootIndex++ == path.front())
        {
            current = candidate.get();
            break;
        }
    }
    if (!current)
        return nullptr;

    for (std::size_t depth = 1; depth < path.size(); ++depth)
    {
        if (path[depth] >= current->Children.size())
            return nullptr;
        current = current->Children[path[depth]];
    }
    return current;
}

bool Scene::MoveObject(
    Engine::Core::Object* object,
    Engine::Core::Object* target,
    ObjectPlacement placement)
{
    AssertOwnerThread();
    if (!object || object == target)
        return false;

    Engine::Core::Object* newParent = placement == ObjectPlacement::AsChild
        ? target
        : (target ? target->Parent : nullptr);
    for (Engine::Core::Object* ancestor = newParent; ancestor; ancestor = ancestor->Parent)
        if (ancestor == object)
            return false;

    const glm::mat4 oldWorld = object->transform.GetWorldMatrix();
    if (object->Parent)
    {
        auto& oldSiblings = object->Parent->Children;
        oldSiblings.erase(
            std::remove(oldSiblings.begin(), oldSiblings.end(), object),
            oldSiblings.end());
    }
    object->Parent = newParent;

    if (newParent)
    {
        auto& siblings = newParent->Children;
        if (placement == ObjectPlacement::AsChild || !target)
            siblings.push_back(object);
        else
        {
            auto position = std::find(siblings.begin(), siblings.end(), target);
            if (position == siblings.end())
                siblings.push_back(object);
            else
                siblings.insert(
                    placement == ObjectPlacement::After
                        ? position + 1
                        : position,
                    object);
        }
    }
    else
    {
        auto moving = std::find_if(
            m_objects.begin(),
            m_objects.end(),
            [object](const auto& value) { return value.get() == object; });
        if (moving == m_objects.end())
            return false;

        std::unique_ptr<Engine::Core::Object> owned = std::move(*moving);
        m_objects.erase(moving);
        auto position = target
            ? std::find_if(
                m_objects.begin(),
                m_objects.end(),
                [target](const auto& value)
                {
                    return value.get() == target;
                })
            : m_objects.end();
        if (position == m_objects.end())
            m_objects.push_back(std::move(owned));
        else
            m_objects.insert(
                placement == ObjectPlacement::After
                    ? position + 1
                    : position,
                std::move(owned));
    }

    const glm::mat4 parentWorld =
        newParent ? newParent->transform.GetWorldMatrix() : glm::mat4(1.f);
    const glm::mat4 local = glm::inverse(parentWorld) * oldWorld;
    object->transform.position = glm::vec3(local[3]);
    object->transform.scale = {
        glm::length(glm::vec3(local[0])),
        glm::length(glm::vec3(local[1])),
        glm::length(glm::vec3(local[2]))
    };

    glm::mat3 rotation(1.f);
    for (int column = 0; column < 3; ++column)
    {
        const float scale = object->transform.scale[column];
        if (scale > 0.000001f)
            rotation[column] = glm::vec3(local[column]) / scale;
    }

    const float y = std::asin(std::clamp(-rotation[0][2], -1.f, 1.f));
    const float cosineY = std::cos(y);
    const float x = std::abs(cosineY) > 0.00001f
        ? std::atan2(rotation[1][2], rotation[2][2])
        : std::atan2(-rotation[2][1], rotation[1][1]);
    const float z = std::abs(cosineY) > 0.00001f
        ? std::atan2(rotation[0][1], rotation[0][0])
        : 0.f;
    object->transform.rotation = { x, y, z };
    // Appending a child leaves the scene's object order alone, so only this
    // object's entries change (as in SetParentLocal). A whole-scene
    // notification here made every streamed terrain tile, far-object block
    // and cell reconcile the component registry and rebuild all render
    // items: ~40 ms hitches while turning or walking on the landscape.
    if (placement == ObjectPlacement::AsChild && newParent) NotifyStructureChanged(object);
    else NotifyStructureChanged();
    return true;
}

bool Scene::SetParentLocal(Object* object, Object* parent)
{
    AssertOwnerThread();
    if (!object || object->OwnerScene != this ||
        (parent && parent->OwnerScene != this)) return false;
    for (Object* ancestor = parent; ancestor; ancestor = ancestor->Parent)
        if (ancestor == object) return false;
    if (object->Parent == parent) return true;
    if (object->Parent)
    {
        auto& siblings = object->Parent->Children;
        siblings.erase(std::remove(siblings.begin(), siblings.end(), object),
            siblings.end());
    }
    object->Parent = parent;
    if (parent) parent->Children.push_back(object);
    NotifyStructureChanged(object);
    return true;
}

void Scene::RemoveObject(Engine::Core::Object* obj)
{
    AssertOwnerThread();
    if (!obj)
        return;
    RemoveObjects({obj});
}

void Scene::RemoveObjects(const std::vector<Engine::Core::Object*>& roots)
{
    AssertOwnerThread();
    if (m_isUpdating || (m_isCommitting && !m_isFlushingRemovals))
    {
        for (Engine::Core::Object* root : roots)
            if (root) RequestRemoveObject(root);
        return;
    }
    // Several subtrees at once (a building's door leaves): one pass over the
    // scene's object list instead of one per subtree (each a ~50k-entry
    // search and erase in the city, 360 doors took 10 ms, 2026-12-05).
    // A root inside another root's subtree is removed with it.
    std::unordered_set<const Engine::Core::Object*> rootSet(roots.begin(), roots.end());
    std::vector<Engine::Core::Object*> topRoots;
    for (Engine::Core::Object* root : roots)
    {
        if (!root) continue;
        bool nested = false;
        for (const auto* parent = root->Parent; parent && !nested; parent = parent->Parent)
            nested = rootSet.count(parent) != 0;
        if (!nested && std::find(topRoots.begin(), topRoots.end(), root) == topRoots.end())
            topRoots.push_back(root);
    }
    if (topRoots.empty()) return;
    Engine::Core::Object* obj = topRoots.front();

    // Scene jobs can retain references to any object. Finish them before
    // callbacks or destructors invalidate those references.
    WaitForSceneJobs();

    // Generated runtime content (grass and prefab leaves, terrain cells and
    // their chunks, far-object blocks, chunk colliders) owns only engine
    // components whose GPU resources are released with the object. Such a
    // subtree is retired: its components are destroyed now and its storage
    // kept alive behind the submitted frame's fence. Anything else (scripts,
    // other components, Object subclasses) still drains the GPU first. The
    // drain was 7-14 ms on every cell crossing (todo.md Step 0). Door leaves
    // (Door, PrimitiveObjectCollider: plain state, no GPU resources) stream
    // in and out with building interiors: ~1,500 drains in a 700-frame city
    // run before they were listed (2026-12-05).
    static const std::set<std::string> retirableTypes{
        "Mesh", "Material", "TerrainBatchAppearance", "TerrainObjectLayer", "MeshObjectCollider",
        "RigidBody", "Terrain", "VolumeTerrain", "GrassField", "Door", "PrimitiveObjectCollider"};
    const auto retirable = [&](const Engine::Core::Object* current) {
        return current->runtimeOnly && typeid(*current) == typeid(Engine::Core::Object) &&
            std::all_of(current->Components.begin(), current->Components.end(),
                [](const Engine::Core::Component* component) {
                    return !component || retirableTypes.count(component->GetTypeName()) != 0;
                });
    };
    std::vector<Engine::Core::Object*> objectsToRemove;
    std::function<void(Engine::Core::Object*)> collect = [&](Engine::Core::Object* current)
    {
        if (!current)
            return;
        objectsToRemove.push_back(current);
        for (Engine::Core::Object* child : current->Children)
            collect(child);
    };
    for (Engine::Core::Object* root : topRoots)
        collect(root);
    const bool retireRenderLeaf = m_deferGraphicsRetirement &&
        std::all_of(objectsToRemove.begin(), objectsToRemove.end(),
            [&](const Engine::Core::Object* current) { return current && retirable(current); });
    // A frame still recording may draw these objects (pipelined frame). A
    // retired subtree's storage outlives it (released behind the next frame's
    // fence) and its components free nothing a packet recording reads (mesh
    // states and material records own their buffers and textures).
    if (retireRenderLeaf) FenceLiveRenderReaders("Scene::RemoveObjects (retired)");
    else FenceRenderReaders("Scene::RemoveObjects");
    if (!retireRenderLeaf && m_beforeGpuResourceDestruction)
    {
        static const bool removalLog = std::getenv("ENGINE_COMMIT_LOG") != nullptr;
        if (removalLog)
        {
            std::set<std::string> types;
            size_t count = 0;
            for (const auto* current : objectsToRemove)
            {
                ++count;
                for (const auto* component : current->Components) if (component) types.insert(component->GetTypeName());
            }
            std::string list;
            for (const auto& type : types) list += type + " ";
            std::printf("[Remove] waits for GPU: '%s' runtimeOnly %d, %zu objects, components: %s\n",
                obj->name.c_str(), obj->runtimeOnly ? 1 : 0, count, list.c_str());
        }
        m_beforeGpuResourceDestruction();
    }


    for (Engine::Core::Object* object : objectsToRemove)
        object->FenceBackgroundWork();

    // Observers drop pointers into the subtree while it is still valid.
    {
        const auto observers = m_observers;
        for (ISceneObserver* observer : observers)
            observer->OnObjectsRemoving(objectsToRemove);
    }

    // Physics component state is keyed by component address. Release it before
    // detaching the object from the scene, or a later streaming cell can reuse
    // the address and inherit a stale state with no bound body.
    for (Engine::Core::Object* object : objectsToRemove)
        for (Engine::Core::Component* component : object->Components)
        {
            m_componentSnapshotCache.erase(component);
            if (auto* body = dynamic_cast<Engine::Components::RigidBody*>(component))
                m_physics->DestroyRigidBody(*body);
            else if (auto* cloth = dynamic_cast<Engine::Components::Cloth*>(component))
                m_physics->DestroyCloth(*cloth);
            else if (auto* bone = dynamic_cast<Engine::Components::IKBone*>(component))
                m_physics->DestroyIKBone(*bone);
        }
    for (Engine::Core::Object* object : objectsToRemove)
        if (object)
        {
            NotifyStructureChanged(object,true);
            m_objectsById.erase(GetObjectId(object));
            m_objectIds.erase(object);
            object->SceneObjectId = 0;
            object->OwnerScene = nullptr;
        }

    // Detach the roots from their parents, one pass per parent.
    {
        std::unordered_map<Engine::Core::Object*, std::unordered_set<const Engine::Core::Object*>> byParent;
        for (Engine::Core::Object* root : topRoots)
            if (root->Parent) byParent[root->Parent].insert(root);
        for (auto& [parent, children] : byParent)
        {
            auto& siblings = parent->Children;
            siblings.erase(std::remove_if(siblings.begin(), siblings.end(),
                [&](const Engine::Core::Object* child) { return children.count(child) != 0; }), siblings.end());
        }
        for (Engine::Core::Object* root : topRoots) root->Parent = nullptr;
    }
    if(retireRenderLeaf)
    {
        // Deliver logical destruction now, on the scene owner, children
        // first. The fence releases storage later; DispatchDestroy is
        // idempotent at that point.
        for(auto it=objectsToRemove.rbegin();it!=objectsToRemove.rend();++it)
            (*it)->DispatchComponentDestroy();
        if(objectsToRemove.size()==1)
        {
            // From the back: streamed content (door leaves, cells) is recent,
            // so this stops early instead of scanning ~50k objects per removal.
            auto found=std::find_if(m_objects.rbegin(),m_objects.rend(),
                [obj](const auto& candidate) { return candidate.get()==obj; });
            if(found!=m_objects.rend())
            {
                m_retiredRenderObjects.push_back(std::move(*found));
                m_objects.erase(std::next(found).base());
            }
            return;
        }
        const std::unordered_set<const Engine::Core::Object*> removing(objectsToRemove.begin(),objectsToRemove.end());
        auto keep=std::stable_partition(m_objects.begin(),m_objects.end(),
            [&](const std::unique_ptr<Engine::Core::Object>& candidate) { return !removing.count(candidate.get()); });
        for(auto it=keep;it!=m_objects.end();++it) m_retiredRenderObjects.push_back(std::move(*it));
        m_objects.erase(keep,m_objects.end());
        return;
    }
    const std::unordered_set<const Engine::Core::Object*> removing(objectsToRemove.begin(), objectsToRemove.end());
    m_objects.erase(
        std::remove_if(
            m_objects.begin(),
            m_objects.end(),
            [&](const std::unique_ptr<Engine::Core::Object>& candidate)
            { return removing.count(candidate.get()) != 0; }),
        m_objects.end());
}

void Scene::RequestRemoveObject(Engine::Core::Object* obj)
{
    AssertOwnerThread();
    if (!obj || std::find(m_pendingObjectRemovals.begin(),
            m_pendingObjectRemovals.end(), obj) != m_pendingObjectRemovals.end())
    {
        return;
    }
    m_pendingObjectRemovals.push_back(obj);
}

void Scene::FlushPendingObjectAdditions()
{
    std::vector<std::unique_ptr<Object>> pending;
    pending.swap(m_pendingObjectAdditions);
    for (auto& object : pending)
    {
        if (!object)
            continue;
        // A runtime-spawned object cannot receive Start() until all of its
        // components have been attached by its creator. That is now true at
        // this update boundary.
        if (m_hasStarted)
            object->Start();
        auto* added=object.get();
        m_objects.push_back(std::move(object));
        m_componentRegistry.Adopt(added); NotifyStructureChanged(added);
    }
}

void Scene::FlushPendingObjectRemovals()
{
    std::vector<Engine::Core::Object*> pending;
    pending.swap(m_pendingObjectRemovals);
    m_isFlushingRemovals = true;
    struct RemovalGuard { bool& flag; ~RemovalGuard() { flag = false; } }
        guard{m_isFlushingRemovals};
    for (Engine::Core::Object* object : pending)
    {
        // An earlier request can remove a parent. Do not dereference the
        // stale child pointer; compare it only against the live objects.
        // Every object has an id from creation until RemoveObject drops it
        // with its subtree, so the id table answers that directly. (This
        // walked the whole hierarchy per request: 33 ms for the 584 objects
        // one landscape commit removes among 10.6k.)
        const bool isLive = m_objectIds.find(object) != m_objectIds.end();
        if (isLive)
            RemoveObject(object);
    }
}

void Scene::ClearObjects()
{
    AssertOwnerThread();
    if (m_isUpdating)
        throw std::logic_error("Clearing a scene during Update requires a commit boundary");
    FenceBackgroundWork();
    {
        const auto observers = m_observers;
        for (ISceneObserver* observer : observers)
            observer->OnObjectsClearing();
    }
    if (m_beforeGpuResourceDestruction &&
        (!m_objects.empty() || !m_retiredRenderObjects.empty()))
        m_beforeGpuResourceDestruction();
    m_restorePrefabPrototypes.clear();
    m_retiredRenderObjects.clear();
    m_hasStarted = false;
    m_graphicsPreparationPending = false;
    m_graphicsPreparationRestart = false;
    m_graphicsPreparationBudgetMs = 0;
    m_graphicsPreparationItems.clear();
    m_graphicsPreparationCursor = 0;
    {
        std::lock_guard<std::mutex> lock(m_queuedSceneMutationsMutex);
        m_queuedSceneMutations.clear();
    }
    m_pendingObjectAdditions.clear();
    m_pendingObjectRemovals.clear();
    m_physics->Reset();
    m_physics2D->Reset();
    for (const auto& object : m_objects)
        if (object)
            object->OwnerScene = nullptr;
    m_objects.clear();
    m_objectIds.clear();
    m_objectsById.clear();
    m_componentSnapshotCache.clear();
    NotifyStructureChanged();
    CommitPendingObjectChanges();
}

Engine::Threading::JobScheduler::Handle Scene::ScheduleSceneJob(
    std::function<void(SceneGeneration)> work)
{
    AssertOwnerThread();
    auto& scheduler = Engine::Threading::JobScheduler::Get();
    m_sceneJobs.erase(std::remove_if(m_sceneJobs.begin(), m_sceneJobs.end(),
        [&scheduler](const auto& handle) { return scheduler.IsComplete(handle); }),
        m_sceneJobs.end());
    const SceneGeneration generation = CaptureSceneGeneration();
    auto handle = scheduler.Schedule([this, generation, work = std::move(work)]
    {
        if (CaptureSceneGeneration() == generation)
            work(generation);
    }, {}, false);
    m_sceneJobs.push_back(handle);
    return handle;
}

void Scene::FenceSceneGeneration()
{
    AssertOwnerThread();
    {
        std::lock_guard lock(m_queuedSceneMutationsMutex);
        SceneGeneration next = m_sceneGeneration.load(std::memory_order_relaxed) + 1;
        if (!next) ++next;
        m_sceneGeneration.store(next, std::memory_order_release);
        m_queuedSceneMutations.clear();
    }
    WaitForSceneJobs();
}

void Scene::WaitForSceneJobs()
{
    AssertOwnerThread();
    auto jobs = std::move(m_sceneJobs);
    m_sceneJobs.clear();
    auto& scheduler = Engine::Threading::JobScheduler::Get();
    // Drain every callback even when one job failed. Callers receive job
    // errors through their handles; lifecycle cleanup must still finish.
    for (const auto& job : jobs)
        try { scheduler.Wait(job); } catch (...) {}
}

bool Scene::QueueSceneMutation(SceneGeneration generation,
    std::function<void(Scene&)> mutation)
{
    std::lock_guard<std::mutex> lock(m_queuedSceneMutationsMutex);
    if (generation != m_sceneGeneration.load(std::memory_order_acquire))
        return false;
    m_queuedSceneMutations.push_back({generation, std::move(mutation)});
    return true;
}

Scene::ObjectId Scene::GetObjectId(const Object* object) const
{
    AssertOwnerThread();
    const auto found = m_objectIds.find(object);
    return found == m_objectIds.end() ? 0 : found->second;
}

Scene::Object* Scene::FindObjectById(ObjectId id) const
{
    AssertOwnerThread();
    const auto found = m_objectsById.find(id);
    return found == m_objectsById.end() ? nullptr : found->second;
}

Scene::ObjectId Scene::QueueAddObject(SceneGeneration generation, std::string name)
{
    const ObjectId id = m_nextObjectId.fetch_add(1, std::memory_order_relaxed);
    return QueueSceneMutation(generation, [id, name = std::move(name)](Scene& scene)
    {
        scene.AddObjectWithId(id)->name = name;
    }) ? id : 0;
}

void Scene::QueueRemoveObject(SceneGeneration generation, ObjectId id)
{
    QueueSceneMutation(generation, [id](Scene& scene)
    {
        if (Object* object = scene.FindObjectById(id))
            scene.RemoveObject(object);
    });
}

void Scene::QueueMoveObject(SceneGeneration generation, ObjectId id, ObjectId target,
    ObjectPlacement placement)
{
    QueueSceneMutation(generation, [id, target, placement](Scene& scene)
    {
        Object* object = scene.FindObjectById(id);
        Object* destination = target ? scene.FindObjectById(target) : nullptr;
        if (object && (!target || destination))
            scene.MoveObject(object, destination, placement);
    });
}

void Scene::QueueObjectFieldWrite(SceneGeneration generation, ObjectId id,
    std::function<void(Object&)> write)
{
    QueueSceneMutation(generation, [id, write = std::move(write)](Scene& scene)
    {
        if (Object* object = scene.FindObjectById(id))
            write(*object);
    });
}

void Scene::CommitPendingObjectChanges()
{
    AssertOwnerThread();
    if (m_isUpdating || m_isCommitting) return;
    // Commits add, start and remove objects and release the component lists
    // a frame still recording may hold (pipelined frame). A commit with none
    // of that to do neither waits for the recording nor releases the lists
    // (retired lists wait for the next commit with work).
    bool queued = false;
    {
        std::lock_guard<std::mutex> lock(m_queuedSceneMutationsMutex);
        queued = !m_queuedSceneMutations.empty();
    }
    const bool lifecyclePending = m_hasStarted ? m_lifecycleRevision != m_structureRevision
                                               : !m_lifecyclePending.empty();
    const bool structural = queued || !m_pendingObjectAdditions.empty() ||
        !m_pendingObjectRemovals.empty() || lifecyclePending;
    // Additions, starts, queued mutations and released component lists are
    // what the update itself does beside a recording; a packet-only recording
    // does not read them. Removals fence on their own (RemoveObjects).
    if (structural) FenceLiveRenderReaders("Scene::CommitPendingObjectChanges");
    else ProbeRenderReaders("Scene::CommitPendingObjectChanges (empty)");
    m_isCommitting = true;
    struct CommitGuard { bool& flag; ~CommitGuard() { flag = false; } } guard{m_isCommitting};
    std::vector<QueuedSceneMutation> commands;
    {
        std::lock_guard<std::mutex> lock(m_queuedSceneMutationsMutex);
        commands.swap(m_queuedSceneMutations);
    }
    static const bool commitLog = std::getenv("ENGINE_COMMIT_LOG") != nullptr;
    using CommitClock = std::chrono::steady_clock;
    const auto c0 = CommitClock::now();
    const size_t commandCount = commands.size();
    const SceneGeneration generation = CaptureSceneGeneration();
    for (auto& command : commands)
        if (command.generation == generation) command.apply(*this);
    const auto c1 = CommitClock::now();
    const size_t objectsBefore = m_objects.size();
    FlushPendingObjectAdditions();
    const auto c2 = CommitClock::now();
    // Before play every commit is followed by a full pass at start.
    if (!m_hasStarted) m_lifecyclePending.clear();
    if (m_hasStarted && m_lifecycleRevision != m_structureRevision)
    {
        m_lifecycleRevision = m_structureRevision;
        // Newly attached components begin at the next owner commit. The
        // per-component state makes this stable across repeated commits.
        // Only objects added or changed since the last pass are visited (and
        // those still disabled then), unless the whole scene changed.
        // ENGINE_INCREMENTAL_START=0 visits every object (A/B runs).
        static const bool incremental = [] { const char* v = std::getenv("ENGINE_INCREMENTAL_START"); return !(v && v[0] == '0'); }();
        std::vector<Object*> objects;
        if (m_lifecycleFull || !incremental)
        {
            objects.reserve(m_objects.size());
            for (const auto& object : m_objects) objects.push_back(object.get());
            m_lifecycleDeferred.clear();
            m_lifecycleFull = false;
        }
        else
        {
            objects.swap(m_lifecyclePending);
            objects.insert(objects.end(), m_lifecycleDeferred.begin(), m_lifecycleDeferred.end());
            m_lifecycleDeferred.clear();
            std::sort(objects.begin(), objects.end());
            objects.erase(std::unique(objects.begin(), objects.end()), objects.end());
        }
        m_lifecyclePending.clear();
        // Contains before any dereference: a queued pointer may belong to an
        // object removed since.
        for (Object* object : objects)
            if (m_componentRegistry.Contains(object))
            {
                if (object->IsEnabledInHierarchy()) object->Start();
                else m_lifecycleDeferred.push_back(object);
            }
    }
    const auto c3 = CommitClock::now();
    const size_t objectsBeforeRemoval = m_objects.size();
    FlushPendingObjectRemovals();
    const auto c4 = CommitClock::now();
    if (structural) m_componentRegistry.ReleaseSnapshots();
    if (!m_suppressSceneSnapshotPublication)
        PublishSceneSnapshot();
    if (commitLog)
    {
        const auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
        const auto end = CommitClock::now();
        if (ms(c0, end) > 3.0)
            std::printf("[Commit]   %zu commands %.1f, add %zu %.1f, start %.1f, remove %zu %.1f, snapshot %.1f ms\n",
                commandCount, ms(c0, c1), m_objects.size() >= objectsBefore ? objectsBeforeRemoval - objectsBefore : 0,
                ms(c1, c2), ms(c2, c3), objectsBeforeRemoval - m_objects.size(), ms(c3, c4), ms(c4, end));
    }
}

void Scene::BeginIncrementalRestore()
{
    AssertOwnerThread();
    m_suppressSceneSnapshotPublication = true;
    m_incrementalRestoreActive = true;
}

void Scene::EndIncrementalRestore()
{
    AssertOwnerThread();
    m_suppressSceneSnapshotPublication = false;
    m_incrementalRestoreActive = false;
    CommitPendingObjectChanges();
}

void Scene::PublishSceneSnapshot()
{
    Engine::Serialization::PrefabLoadProfile::Stage profile("scene_snapshot_publish");
    AssertOwnerThread();
    if (!m_isCommitting)
        throw std::logic_error("Scene snapshots may only publish at a commit boundary");
    const auto publishBegin = std::chrono::steady_clock::now();
    const auto current = GetPublishedSceneSnapshot();
    if (!m_sceneSnapshotObjects)
    {
        // Serialized component state kept for the object list.
        if (!m_componentSnapshotCache.empty()) m_componentSnapshotCache.clear();
        if (!current || current->structureRevision != m_structureRevision ||
            !current->objects.empty())
        {
            auto snapshot = std::make_shared<SceneSnapshot>();
            snapshot->generation = ++m_snapshotGeneration;
            snapshot->structureRevision = m_structureRevision;
            std::shared_ptr<const SceneSnapshot> immutable = std::move(snapshot);
            std::atomic_store_explicit(&m_publishedSceneSnapshot,
                std::move(immutable), std::memory_order_release);
        }
        m_lastSnapshotPublishMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - publishBegin).count();
        return;
    }
    bool unchanged = current && current->structureRevision == m_structureRevision &&
        current->objects.size() == m_objects.size();
    if (unchanged)
        for (size_t index = 0; index < m_objects.size(); ++index)
        {
            const Object* object = m_objects[index].get();
            const auto& prior = current->objects[index];
            if (prior.id != GetObjectId(object) ||
                prior.parentId != GetObjectId(object->Parent) ||
                prior.name != object->name || prior.enabled != object->enabled ||
                glm::any(glm::notEqual(prior.position, object->transform.position)) ||
                glm::any(glm::notEqual(prior.rotation, object->transform.rotation)) ||
                glm::any(glm::notEqual(prior.scale, object->transform.scale)) ||
                prior.components.size() != object->Components.size())
            { unchanged = false; break; }
            size_t componentIndex = 0;
            for (const auto* component : object->Components)
                if (!component ||
                    prior.components[componentIndex++].configurationRevision !=
                        component->GetConfigurationRevision())
                { unchanged = false; break; }
            if (!unchanged) break;
        }
    if (unchanged)
    {
        m_lastSnapshotPublishMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - publishBegin).count();
        return;
    }
    auto snapshot = std::make_shared<SceneSnapshot>();
    snapshot->generation = ++m_snapshotGeneration;
    snapshot->structureRevision = m_structureRevision;
    snapshot->objects.reserve(m_objects.size());
    for (const auto& owned : m_objects)
    {
        const Object* object = owned.get();
        SceneSnapshot::ObjectInfo state;
        state.id = GetObjectId(object);
        state.parentId = GetObjectId(object->Parent);
        state.name = object->name;
        state.enabled = object->enabled;
        state.position = object->transform.position;
        state.rotation = object->transform.rotation;
        state.scale = object->transform.scale;
        state.components.reserve(object->Components.size());
        for (const auto* component : object->Components)
            if (component)
            {
                const auto revision = component->GetConfigurationRevision();
                auto& cached = m_componentSnapshotCache[component];
                if (!cached.state || cached.revision != revision)
                {
                    cached.state = std::make_shared<const
                        Engine::Serialization::JsonValue>(component->Serialize());
                    cached.revision = revision;
                }
                state.components.push_back({component->GetTypeName(), revision,
                    cached.state});
            }
        snapshot->objects.push_back(std::move(state));
    }
    std::shared_ptr<const SceneSnapshot> immutable = std::move(snapshot);
    std::atomic_store_explicit(&m_publishedSceneSnapshot,
        std::move(immutable), std::memory_order_release);
    m_lastSnapshotPublishMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - publishBegin).count();
}

bool Scene::HasGameInput() const
{
    if (!IsGameplayInputEnabled() || m_uiTextInput) return false;
    if (Engine::Core::CurrentNativeInputSnapshot()) return Engine::Core::IsNativeInputFocused();
    const HWND foreground = GetForegroundWindow();
    DWORD process = 0;
    if (!foreground) return false;
    GetWindowThreadProcessId(foreground, &process);
    return process == GetCurrentProcessId();
}

}
