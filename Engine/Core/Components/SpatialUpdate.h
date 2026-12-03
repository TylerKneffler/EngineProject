#pragma once
#include "Core/Scene/Object.h"
#include "Core/Rendering/Visibility/RenderSpatialIndex.h"
#include <unordered_map>
#include <unordered_set>

namespace Engine::Components
{
struct SpatialUpdateRegion
{
    Core::Object* owner=nullptr;
    Core::Object* viewer=nullptr;
    Rendering::RenderBounds bounds{};
};
// Optional scheduling contract for viewer-local scripts. Mutation stays on
// the scene thread; dormant fields participate only in region invalidation.
class SpatialUpdate
{
public:
    virtual ~SpatialUpdate()=default;
    virtual uint64_t SpatialRegionRevision() const=0;
    virtual SpatialUpdateRegion DescribeSpatialRegion()=0;
    virtual bool TickSpatialRegion(bool editor)=0;
    virtual void LeaveSpatialRegion()=0;
};
class SpatialUpdateScheduler
{
    struct Entry { SpatialUpdate* source; uint64_t revision; SpatialUpdateRegion region; };
    std::vector<Entry> m_entries;
    std::unordered_set<SpatialUpdate*> m_active;
    uint64_t m_structure=UINT64_MAX;
    uint64_t m_poll=0;
    Rendering::RenderSpatialIndex m_index;
public:
    size_t activeCount=0, dormantCount=0;
    // Dormant entries' revisions are checked one in DormantPollStride a frame
    // (active ones every frame): a dormant field's region only decides when
    // it wakes, a few frames late at worst.
    static constexpr uint64_t DormantPollStride=16;
    template<class Scene> bool Tick(Scene& scene,bool editor)
    {
        bool changed=false, rebuild=false;
        const auto& sources=scene.template GetComponents<SpatialUpdate>();
        // The scene's structure changes most frames while terrain streams
        // (any object added or removed anywhere). Entries whose source is
        // still there keep their region; only new sources are described.
        // Describing every source on each change, and polling every revision
        // each frame, was ~30 % of the simulation thread with 300 cells of
        // grass fields loaded (2026-11-29). A source's object goes with it, so
        // its references stay valid while it is listed.
        if(m_structure!=scene.GetStructureRevision())
        {
            std::unordered_map<SpatialUpdate*,size_t> previous;
            previous.reserve(m_entries.size());
            for(size_t i=0;i<m_entries.size();++i) previous.emplace(m_entries[i].source,i);
            std::vector<Entry> next; next.reserve(sources.size());
            for(auto* source:sources)
            {
                if(const auto found=previous.find(source); found!=previous.end())
                    next.push_back(m_entries[found->second]);
                else
                {
                    Entry entry{source,UINT64_MAX,{}};
                    entry.region=source->DescribeSpatialRegion();
                    entry.revision=source->SpatialRegionRevision();
                    next.push_back(entry);
                    rebuild=true;
                }
            }
            if(next.size()!=m_entries.size()) rebuild=true;
            std::unordered_set<SpatialUpdate*> live(sources.begin(),sources.end());
            for(auto it=m_active.begin();it!=m_active.end();)
                if(!live.count(*it)) it=m_active.erase(it); else ++it;
            m_entries=std::move(next);
            m_structure=scene.GetStructureRevision();
        }
        const uint64_t poll=m_poll++;
        for(size_t i=0;i<m_entries.size();++i)
        {
            auto& entry=m_entries[i];
            if(!m_active.count(entry.source) && (i+poll)%DormantPollStride!=0) continue;
            if(entry.revision!=entry.source->SpatialRegionRevision())
            { entry.region=entry.source->DescribeSpatialRegion(); entry.revision=entry.source->SpatialRegionRevision(); rebuild=true; }
        }
        if(rebuild)
        {
            std::vector<Rendering::RenderBounds> bounds; bounds.reserve(m_entries.size());
            for(const auto& entry:m_entries) bounds.push_back(entry.region.bounds);
            m_index.Update(std::move(bounds));
        }
        std::unordered_map<Core::Object*,glm::vec3> viewers;
        for(const auto& entry:m_entries) if(entry.region.viewer)
            viewers.try_emplace(entry.region.viewer,glm::vec3(0));
        std::unordered_set<SpatialUpdate*> next;
        for(auto& [viewer,position]:viewers)
        {
            position=viewer->transform.GetWorldPosition();
            for(auto index:m_index.QueryPointXZ(position))
            {
                auto& entry=m_entries[index];
                if(entry.region.viewer==viewer && entry.region.owner && entry.region.owner->IsEnabledInHierarchy())
                    next.insert(entry.source);
            }
        }
        for(auto* source:m_active) if(!next.count(source))
        { source->LeaveSpatialRegion(); changed=true; }
        // Keep authored order for a deterministic shared preparation budget.
        for(const auto& entry:m_entries) if(next.count(entry.source))
            changed=entry.source->TickSpatialRegion(editor) || changed;
        m_active=std::move(next); activeCount=m_active.size(); dormantCount=m_entries.size()-activeCount;
        return changed;
    }
};
}
