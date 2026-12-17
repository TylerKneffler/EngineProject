#include "Core/Scene/Scene.h"

#include "Core/Components/SpatialUpdateScheduler.h"
#include "Core/Time/SimulationClock.h"

// Structure notifications and what else Scene.h would need more headers for.
namespace Engine::Scene
{
bool Scene::UpdateSpatialScripts(bool editor) { return m_spatialUpdates->Tick(*this,editor); }
double Scene::GetElapsedTime() const { return GetClock().GetElapsedTime(); }
uint64_t Scene::GetFrameIndex() const { return GetClock().GetFrameIndex(); }

void Scene::NotifyStructureChanged(Object* owner,bool removed)
{
    AssertOwnerThread();
    if (++m_structureRevision == 0) ++m_structureRevision;
    if(!owner)
    {
        m_componentRegistry.Reconcile(m_objects); m_updateRegistryFull=true; m_lifecycleFull=true;
        // Unknown removals: every earlier cursor checks everything.
        m_removalLogBase += m_removalLog.size() + 1; m_removalLog.clear();
    }
    else
    {
        if(removed)
        {
            m_componentRegistry.Remove(owner);
            if (m_removalLog.size() >= RemovalLogLimit)
            {
                m_removalLogBase += m_removalLog.size() / 2;
                m_removalLog.erase(m_removalLog.begin(), m_removalLog.begin() + m_removalLog.size() / 2);
            }
            m_removalLog.push_back(owner);
        }
        else m_componentRegistry.Changed(owner);
        m_updateRegistryDirty.insert(owner);
        if(!removed) m_lifecyclePending.push_back(owner);
    }
    for (ISceneObserver* observer : m_observers) observer->OnStructureChanged(owner);
}

void Scene::NotifyComponentRemoved(Engine::Core::Component* component)
{
    AssertOwnerThread();
    m_componentSnapshotCache.erase(component);
    m_componentRegistry.Remove(component);
    if(++m_structureRevision==0) ++m_structureRevision;
    if(component && component->Owner)
    {
        m_updateRegistryDirty.insert(component->Owner);
        for (ISceneObserver* observer : m_observers) observer->OnStructureChanged(component->Owner);
    }
}

void Scene::RequestUpdateRegistryRefresh(Object* owner)
{
    AssertOwnerThread();
    if (owner) m_updateRegistryDirty.insert(owner);
}

bool Scene::IsCommittedObject(Object* owner) const
{ return m_componentRegistry.Contains(owner); }
}
