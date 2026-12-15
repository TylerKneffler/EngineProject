#include "Core/Rendering/Instancing/DrawBatchPreparation.h"
#include <algorithm>
#include <chrono>

namespace Engine::Rendering
{
DrawBatchPreparation::Result DrawBatchPreparation::Prepare(std::vector<Input> input,bool allowReuse)
{
    m_stagingBuilt=false;
    return Build(input,input.size(),allowReuse);
}

DrawBatchPreparation::Result DrawBatchPreparation::PrepareStaged(std::size_t count,bool changed)
{
    if(count>m_staging.size()) count=m_staging.size();
    if(!changed && m_stagingBuilt && m_hasLastGroups && count==m_lastOrder.size())
    {
        Result result;
        result.groups=m_lastGroups;
        result.reused=true;
        result.reusedKeys=count;
        return result;
    }
    m_stagingBuilt=false;
    auto result=Build(m_staging,count,true);
    m_stagingBuilt=true;
    return result;
}

DrawBatchPreparation::Result DrawBatchPreparation::Build(const std::vector<Input>& input,std::size_t count,bool allowReuse)
{
    const auto started=std::chrono::steady_clock::now();
    if(!allowReuse)
    {
        m_slotIdentity.clear(); m_cachedSlots.clear(); m_lookup.clear(); m_compatibility.clear();
        m_identityStamp.clear(); m_identityGroup.clear();
        m_free.clear(); m_hasLastGroups=false;
    }
    Result result;
    const auto cachedIdentity=[&](uint32_t slot)
    { return slot<m_slotIdentity.size() ? m_slotIdentity[slot] : UINT32_MAX; };
    // The current snapshot is still checked in full: material, geometry,
    // eligibility, order and draw indices can all change between views.
    bool unchanged=allowReuse && m_hasLastGroups && count==m_lastOrder.size();
    for(size_t i=0;unchanged && i<count;++i)
    {
        const auto& item=input[i];
        const auto identity=cachedIdentity(item.slot);
        unchanged=m_lastOrder[i]==std::make_pair(item.slot,item.index) &&
            identity!=UINT32_MAX && m_compatibility[identity].key==item.key;
    }
    if(unchanged)
    {
        result.groups=m_lastGroups;
        result.reused=true;
        result.reusedKeys=count;
        result.buildMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();
        return result;
    }
    m_hasLastGroups=false;
    // Dense per-slot and per-identity tables stamped per build (80 fps plan
    // 2.6): the visible set changes every frame while the view moves, and the
    // hash set, hash maps and node allocations of a rebuild were 0.54 ms of
    // the camera view for 1,340 draws (Midtown loop, 2026-12-06).
    ++m_stamp;
    uint32_t maximumSlot=0;
    for(size_t i=0;i<count;++i) maximumSlot=std::max(maximumSlot,input[i].slot);
    if(count && m_slotIdentity.size()<=maximumSlot)
    {
        m_slotIdentity.resize(size_t(maximumSlot)+1,UINT32_MAX);
        m_slotStamp.resize(size_t(maximumSlot)+1,0);
    }
    for(size_t i=0;i<count;++i) m_slotStamp[input[i].slot]=m_stamp;
    m_free.reserve(m_free.size()+m_cachedSlots.size());
    for(uint32_t i=0;i<count;++i)
    {
        const auto& item=input[i];
        auto& slotIdentity=m_slotIdentity[item.slot];
        uint32_t identity;
        if(slotIdentity!=UINT32_MAX && m_compatibility[slotIdentity].key==item.key)
        { identity=slotIdentity; ++result.reusedKeys; }
        else
        {
            // Acquire the new assignment before releasing the old one. Slot
            // publication and reference counts remain coherent if allocation
            // fails; no group ID referenced by an active slot can be recycled.
            auto entry=m_lookup.find(item.key);
            if(entry==m_lookup.end())
            {
                identity=uint32_t(m_compatibility.size());
                if(!m_free.empty()) identity=m_free.back();
                Compatibility replacement{item.key,0};
                if(identity==m_compatibility.size())
                {
                    m_compatibility.push_back(std::move(replacement));
                    m_identityStamp.push_back(0); m_identityGroup.push_back(0);
                }
                else m_compatibility[identity]=std::move(replacement);
                try { entry=m_lookup.emplace(item.key,identity).first; }
                catch(...) { m_compatibility[identity]={}; throw; }
                if(!m_free.empty() && m_free.back()==identity) m_free.pop_back();
            }
            identity=entry->second;
            const uint32_t old=slotIdentity;
            if(old==UINT32_MAX) m_cachedSlots.push_back(item.slot);
            slotIdentity=identity;
            ++m_compatibility[identity].references;
            if(old!=UINT32_MAX && --m_compatibility[old].references==0)
            {
                m_lookup.erase(m_compatibility[old].key);
                m_compatibility[old]={}; m_free.push_back(old);
            }
        }
        if(m_identityStamp[identity]!=m_stamp)
        {
            m_identityStamp[identity]=m_stamp;
            m_identityGroup[identity]=uint32_t(result.groups.size());
            result.groups.push_back({});
        }
        result.groups[m_identityGroup[identity]].members.push_back(i);
    }
    result.reused=result.reusedKeys==count;
    for(auto& group:result.groups)
    {
        if(group.members.size()>1)
            std::sort(group.members.begin(),group.members.end(),[&](auto a,auto b) { return input[a].slot<input[b].slot; });
        for(auto& member:group.members) member=input[member].index;
    }
    // Removed or hidden draws stop retaining compatibility entries.
    for(size_t c=0;c<m_cachedSlots.size();)
    {
        const auto slot=m_cachedSlots[c];
        if(m_slotStamp[slot]==m_stamp) { ++c; continue; }
        auto& compatibility=m_compatibility[m_slotIdentity[slot]];
        if(--compatibility.references==0)
        {
            m_lookup.erase(compatibility.key);
            compatibility={};
            m_free.push_back(m_slotIdentity[slot]);
        }
        m_slotIdentity[slot]=UINT32_MAX;
        m_cachedSlots[c]=m_cachedSlots.back(); m_cachedSlots.pop_back();
    }
    m_lastOrder.clear();
    m_lastOrder.reserve(count);
    for(size_t i=0;i<count;++i) m_lastOrder.emplace_back(input[i].slot,input[i].index);
    m_lastGroups=result.groups;
    m_hasLastGroups=true;
    result.buildMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();
    return result;
}
}
