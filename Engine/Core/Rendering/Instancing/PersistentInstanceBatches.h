#pragma once
#include <unordered_map>
#include <algorithm>
#include <string>
#include "Core/Rendering/Instancing/PersistentInstancePool.h"
#include "Core/Graphics/IGraphicsContext.h"
#include <array>
#include <mutex>

namespace Engine::Rendering
{
struct InstanceTileRecord
{
    glm::vec4 world[3]{};
    glm::vec4 minimum{0}; glm::uvec4 range{0}; glm::vec4 maximum{0};
    // reserved: ground cover thinning (start, end, minimum share, keep
    // width) as float bits; InstanceCull.hlsl reads it as lodData.meta.
    glm::vec4 origin{0}; glm::uvec4 reserved{0}; glm::vec4 lod{0};
};
static_assert(sizeof(InstanceTileRecord)==144);
inline void AppendInstanceCullChunks(std::vector<InstanceTileRecord>& records,
    const InstanceTileRecord& tile)
{
    constexpr uint32_t placementsPerGroup = 256;
    for (uint32_t offset = 0; offset < tile.range.y;)
    {
        auto chunk = tile;
        chunk.range.x += offset;
        chunk.range.y = std::min(placementsPerGroup, tile.range.y - offset);
        records.push_back(chunk);
        offset += chunk.range.y;
    }
}
struct VisibleInstanceRecord { glm::uvec4 rows[3]{}; };

class PersistentInstanceBatches
{
public:
    using Key=std::vector<uintptr_t>;
    struct Batch
    {
        uint64_t serial=0;
        uint64_t keepFrames=8;   // unused this many frames: retired (Acquire's keepFrames)
        bool gpu=false,metadataChanged=false;
        bool cold=false,membershipChanged=false,modeChanged=false;
        uint32_t candidates=0;
        uint64_t metadataUploadBytes=0,idUploadBytes=0,allocations=0;
        std::vector<InstanceTileRecord> previous;
        std::vector<VisibleInstanceRecord> ids;
        std::array<uint8_t,256> constants{};
        std::unique_ptr<Graphics::IGraphicsBuffer> input,output,draw;
        // Prepass visibility culling: output keeping only the placements
        // that won a prepass pixel (PrepassVisibility.hlsl CSCompact).
        std::unique_ptr<Graphics::IGraphicsBuffer> compact;
        // Two-phase occlusion (Acquire retest): the output's second half holds
        // the placements last frame's depth hid (InstanceCull.hlsl bit 27), and
        // this list what this frame's depth then shows (mode 3), drawn second.
        std::unique_ptr<Graphics::IGraphicsBuffer> retest;
        std::unique_ptr<Graphics::IGraphicsBuffer> visibilityReadback;
        bool visibilityReadbackPending=false;
        uint32_t completedGpuCandidates=0,completedTransitionCandidates=0,readbackLod=0;
        // What the cull rejected (InstanceCull.hlsl header): past the draw
        // distance or reach, thinned, outside the view, hidden by occlusion.
        std::array<uint32_t,4> completedRejected{};
        bool completedReadback=false,readbackShadow=false;
        uint64_t readbackViewIdentity=0;
        // Visibility monitor (VisibilityMonitor.h): the placements the CPU
        // expects this batch's cull to keep, and its whole visible list
        // copied back after the cull, compared once the slot comes round.
        struct Monitor
        {
            bool armed=false,pending=false;
            uint64_t serial=0;
            std::string label;
            std::vector<uint32_t> expected;     // pool indices
            std::vector<glm::vec4> info;        // world centre, distance
            std::vector<std::string> tileNames; // per expected
            std::unique_ptr<Graphics::IGraphicsBuffer> readback;
            uint32_t bytes=0;
        } monitor;
    };
    // Defined in VisibilityMonitor.cpp: compares a landed monitor readback.
    static void CompleteMonitorReadback(Batch& batch,const uint8_t* mapped);
private:
public:
    // A batch unused this many frames gives its buffers to the spare list.
    static constexpr uint64_t SpareAfterFrames=8;
    // Shadow batches: their cascades redraw only every 8-120 frames (stepped)
    // or 240-600 (the far tile). Retired after 8 frames, every redraw rebuilt
    // all of them cold under the recording lock, and the camera pass waited
    // on it: ~83,000 cold batches in a 3.3 km Midtown flight, frames of
    // 20-180 ms (2026-12-02). Kept past the far tile's longest refresh.
    static constexpr uint64_t ShadowKeepFrames=720;
private:
    static constexpr size_t MaxSpareBatches=256;
    // Keys are ~15 words; a hash map finds one with a single compare (an
    // ordered map compared ~12 keys a lookup: 1.4 % of the DX12 simulation
    // thread, 2026-12-06).
    struct KeyHash
    {
        size_t operator()(const Key& key) const noexcept
        {
            uint64_t hash=0x9e3779b97f4a7c15ull^key.size();
            for(const auto word:key)
            {
                hash^=uint64_t(word)+0x9e3779b97f4a7c15ull+(hash<<6)+(hash>>2);
                hash*=0xff51afd7ed558ccdull;
            }
            return size_t(hash^(hash>>33));
        }
    };
    struct Slot { uint64_t serial=UINT64_MAX; std::unordered_map<Key,Batch,KeyHash> batches;
        std::vector<Batch> spare;
        std::vector<std::unique_ptr<Graphics::IGraphicsBuffer>> retired;
        Slot()=default; Slot(const Slot&)=delete; Slot& operator=(const Slot&)=delete;
        Slot(Slot&&) noexcept=default; Slot& operator=(Slot&&) noexcept=default; };
    std::vector<Slot> m_slots;
    // The prepared frame's slot, retired batches parked and landed readbacks
    // read the first time a frame asks.
    Slot& CurrentSlot(Graphics::IGraphicsProvider* provider)
    {
        auto* contexts=provider->GetContextFactory(); const auto index=contexts->GetRecordingFrameSlot(); const auto serial=contexts->GetRecordingFrameSerial();
        if(m_slots.size()<=index) m_slots.resize(size_t(index)+1);
        auto& slot=m_slots[index];
        if(slot.serial!=serial)
        {
            // The context factory has waited this slot's GPU fence.
            for (auto& entry : slot.batches)
            {
                auto& previous = entry.second;
                if (!previous.visibilityReadbackPending || !previous.visibilityReadback)
                    continue;
                if (!previous.visibilityReadback->IsReadbackReady()) continue;
                if (auto* mapped = static_cast<const uint8_t*>(previous.visibilityReadback->Map()))
                {
                    std::memcpy(&previous.completedGpuCandidates, mapped + sizeof(uint32_t),
                        sizeof(previous.completedGpuCandidates));
                    std::memcpy(&previous.completedTransitionCandidates, mapped + 20,
                        sizeof(previous.completedTransitionCandidates));
                    std::memcpy(previous.completedRejected.data(), mapped + 24,
                        sizeof(previous.completedRejected));
                    // Readback memory stays mapped (read after the slot's fence; an
                    // Unmap here made every batch map it again each frame).
                    previous.completedReadback = true;
                    previous.visibilityReadbackPending = false;
                }
            }
            for (auto& entry : slot.batches)
            {
                auto& monitor = entry.second.monitor;
                if (!monitor.pending || !monitor.readback || !monitor.readback->IsReadbackReady()) continue;
                if (const auto* mapped = static_cast<const uint8_t*>(monitor.readback->Map()))
                {
                    CompleteMonitorReadback(entry.second, mapped);
                    monitor.readback->Unmap();
                }
                monitor.pending = false;
            }
            slot.serial=serial;
            slot.retired.clear();
            // This slot's fence has passed, so buffers of batches it no longer
            // uses are idle. Park them for reuse by new keys (bounded).
            for(auto it=slot.batches.begin();it!=slot.batches.end();)
                if(serial>it->second.serial && serial-it->second.serial>it->second.keepFrames)
                {
                    if(it->second.output && slot.spare.size()<MaxSpareBatches)
                    {
                        it->second.visibilityReadbackPending=false;
                        it->second.monitor=Batch::Monitor{};
                        slot.spare.push_back(std::move(it->second));
                    }
                    it=slot.batches.erase(it);
                }
                else ++it;
        }
        return slot;
    }
public:
    // A batch looked up ahead of its Acquire, on a worker (the camera pass's
    // parallel gather): Acquire then skips the map search and the tile compare,
    // the slowest part of the ordered submission (0.5 of ~1.5 ms, 2026-12-06).
    struct Prefetch
    {
        Batch* batch=nullptr;
        bool tilesUnchanged=false;
    };
    // Serially, before any Lookup of the frame: rotates the frame's slot.
    void PrepareFrame(Graphics::IGraphicsProvider* provider) { CurrentSlot(provider); }
    // Read only, so workers may call it at once as long as nothing acquires
    // meanwhile; PrepareFrame first, else it finds nothing.
    Prefetch Lookup(Graphics::IGraphicsProvider* provider,const Key& key,
        const std::vector<InstanceTileRecord>& tiles) const
    {
        auto* contexts=provider->GetContextFactory(); const auto index=contexts->GetRecordingFrameSlot();
        if(index>=m_slots.size() || m_slots[index].serial!=contexts->GetRecordingFrameSerial()) return {};
        const auto& batches=m_slots[index].batches;
        const auto found=batches.find(key);
        if(found==batches.end()) return {};
        Prefetch result;
        result.batch=const_cast<Batch*>(&found->second);
        result.tilesUnchanged=found->second.previous.size()==tiles.size() &&
            std::memcmp(found->second.previous.data(),tiles.data(),tiles.size()*sizeof(InstanceTileRecord))==0;
        return result;
    }
    // minimumCandidates: room in the visible list beyond the tiles' placements
    // (GPU grass blade carriers write blades, not placements). prefetch: from
    // Lookup this frame with this key and these tiles (used only while its
    // batch is not yet acquired this frame).
    Batch& Acquire(Graphics::IGraphicsProvider* provider,const Key& key,bool gpu,
        const std::vector<InstanceTileRecord>& tiles,const void* drawData,
        const PersistentInstancePool& pool,uint64_t& uploadBytes,uint32_t minimumCandidates=0,
        uint64_t keepFrames=SpareAfterFrames,bool retest=false,const Prefetch* prefetch=nullptr,
        std::recursive_mutex* createLock=nullptr)
    {
        // createLock: several threads acquire distinct prefetched batches at
        // once (the shadow pass's parallel replay); buffer creation, the
        // slot's retired list and the CPU id list (pool reads) take it.
        const auto guard=[createLock]
        { return createLock ? std::unique_lock<std::recursive_mutex>(*createLock) : std::unique_lock<std::recursive_mutex>(); };
        auto& slot=CurrentSlot(provider);
        const auto serial=slot.serial;
        auto* factory=provider->GetBufferFactory();
        // Found by the caller's key; copied only for a new batch (nearly
        // every batch exists already: a key per call was ~2 % of the
        // simulation thread in allocations, 2026-11-29).
        const bool prefetched=prefetch && prefetch->batch && prefetch->batch->serial!=serial;
        bool inserted=false;
        Batch* found=prefetched ? prefetch->batch : nullptr;
        if(!found)
        {
            auto entry=slot.batches.find(key);
            inserted=entry==slot.batches.end();
            if(inserted) entry=slot.batches.emplace(key,Batch{}).first;
            found=&entry->second;
        }
        auto& batch=*found;
        if(inserted && !slot.spare.empty())
        {
            // Keys change whenever streaming replaces a bound texture or mesh
            // buffer, which happens constantly while the view turns. The
            // buffers below do not depend on those resources; recycle a
            // retired batch's buffers instead of creating new ones.
            auto& spare=slot.spare.back();
            batch.input=std::move(spare.input); batch.output=std::move(spare.output);
            batch.draw=std::move(spare.draw); batch.visibilityReadback=std::move(spare.visibilityReadback);
            batch.compact=std::move(spare.compact); batch.retest=std::move(spare.retest);
            batch.gpu=spare.gpu; batch.constants=spare.constants;
            slot.spare.pop_back();
        }
        batch.cold=inserted || !batch.output;
        batch.modeChanged=!batch.cold && batch.gpu!=gpu;
        batch.serial=serial; batch.keepFrames=keepFrames; batch.metadataUploadBytes=0; batch.idUploadBytes=0; batch.allocations=0;
        const auto bytes=tiles.size()*sizeof(InstanceTileRecord);
        // Retained batch (80 fps plan 2.6): equal tile records mean equal
        // members, so the range walk and the copy below run only on change.
        const bool tilesChanged=prefetched ? !prefetch->tilesUnchanged :
            batch.previous.size()!=tiles.size() || std::memcmp(batch.previous.data(),tiles.data(),bytes)!=0;
        batch.membershipChanged=!batch.cold && tilesChanged && batch.previous.size()!=tiles.size();
        if(!batch.cold && tilesChanged && !batch.membershipChanged)
            for(size_t i=0;i<tiles.size();++i)
                if(batch.previous[i].range!=tiles[i].range) { batch.membershipChanged=true; break; }
        batch.metadataChanged=batch.cold || batch.gpu!=gpu || tilesChanged;
        if (gpu && !batch.visibilityReadback)
            if(auto lock=guard(); true) batch.visibilityReadback=factory->CreateBuffer(
                Graphics::IGraphicsBuffer::Usage::StorageBuffer,
                Graphics::IGraphicsBuffer::AccessMode::Readback,48,nullptr,48);
        batch.candidates=0; for(const auto& tile:tiles) batch.candidates+=tile.range.y;
        batch.candidates=std::max(batch.candidates,minimumCandidates);
        if(gpu && (!batch.input || batch.metadataChanged))
        {
            const size_t needed=std::max<size_t>(sizeof(InstanceTileRecord),bytes);
            if(!batch.input || batch.input->GetSize()<needed)
            {
                auto lock=guard();
                // Powers of two, as the output: an exact fit was replaced
                // whenever a batch gained a tile (buffer creation, mapping and
                // release were ~3 % of the simulation thread, 2026-11-28).
                size_t capacity=sizeof(InstanceTileRecord)*16; while(capacity<needed) capacity*=2;
                if (batch.input) slot.retired.push_back(std::move(batch.input));
                batch.input=factory->CreateBuffer(Graphics::IGraphicsBuffer::Usage::ShaderResource,Graphics::IGraphicsBuffer::AccessMode::Upload,capacity,nullptr,48); ++batch.allocations;
                if(auto* mapped=batch.input->Map())
                { std::memcpy(mapped,tiles.data(),bytes); batch.input->FlushMappedWrites(0,bytes); }
            }
            else if(auto* mapped=batch.input->Map())
            { std::memcpy(mapped,tiles.data(),bytes); batch.input->FlushMappedWrites(0,bytes); }
            batch.metadataUploadBytes=bytes; uploadBytes+=bytes;
        }
        const size_t outputBytes=size_t(batch.candidates+1)*sizeof(VisibleInstanceRecord);
        // Retest: room for every placement twice (visible, then hidden by last frame's depth).
        const size_t outputNeeded=gpu && retest ? size_t(2*size_t(batch.candidates)+1)*sizeof(VisibleInstanceRecord) : outputBytes;
        if(!batch.output || batch.gpu!=gpu || batch.output->GetSize()<outputNeeded)
        {
            auto lock=guard();
            size_t capacity=48*64; while(capacity<outputNeeded) capacity*=2;
            if (batch.output) slot.retired.push_back(std::move(batch.output));
            batch.output=gpu ? factory->CreateArenaStorageBuffer(Graphics::IGraphicsBufferFactory::ArenaRole::InstanceOutput,capacity,48)
                : factory->CreateBuffer(Graphics::IGraphicsBuffer::Usage::ShaderResource,
                    Graphics::IGraphicsBuffer::AccessMode::Upload,capacity,nullptr,48);
            ++batch.allocations; batch.metadataChanged=true;
        }
        if(gpu && retest && (!batch.retest || batch.retest->GetSize()<outputBytes))
        {
            auto lock=guard();
            size_t capacity=48*64; while(capacity<outputBytes) capacity*=2;
            if (batch.retest) slot.retired.push_back(std::move(batch.retest));
            batch.retest=factory->CreateArenaStorageBuffer(Graphics::IGraphicsBufferFactory::ArenaRole::InstanceRetest,capacity,48);
            ++batch.allocations;
        }
        if(!gpu && batch.metadataChanged)
        {
            auto lock=guard();
            batch.ids.assign(size_t(batch.candidates)+1,{});
            size_t destination=1;
            for(const auto& tile:tiles) for(uint32_t i=0;i<tile.range.y;++i)
            {
                auto& visible=batch.ids[destination++]; visible.rows[0]={tile.range.z,tile.range.x+i,0,0};
                visible.rows[1]=pool.Get(tile.range.x+i).identity;
            }
            if(auto* mapped=batch.output->Map())
            { std::memcpy(mapped,batch.ids.data(),outputBytes); batch.output->FlushMappedWrites(0,outputBytes); }
            batch.idUploadBytes=outputBytes; uploadBytes+=outputBytes;
        }
        batch.gpu=gpu; if(tilesChanged) batch.previous=tiles;
        // Only the first 16 bytes carry draw data; the rest stays zero.
        if(!batch.draw || std::memcmp(batch.constants.data(),drawData,16)!=0)
        {
            std::array<uint8_t,256> constants{}; std::memcpy(constants.data(),drawData,16);
            if(!batch.draw) { auto lock=guard(); batch.draw=factory->CreateBuffer(Graphics::IGraphicsBuffer::Usage::ConstantBuffer,Graphics::IGraphicsBuffer::AccessMode::Upload,256,constants.data()); ++batch.allocations; }
            // Upload memory stays mapped (Map caches it; an Unmap here made
            // every frame map it again).
            else if(auto* mapped=batch.draw->Map()) { std::memcpy(mapped,constants.data(),256); batch.draw->FlushMappedWrites(0,256); }
            batch.constants=constants; uploadBytes+=256;
        }
        return batch;
    }
    // Copies the whole visible list of an armed batch for the monitor.
    static void ScheduleMonitorReadback(Graphics::IGraphicsProvider* provider,
        Graphics::IGraphicsContext* context, Batch& batch)
    {
        auto& monitor = batch.monitor;
        if (!monitor.armed || monitor.pending || !batch.output || !context) return;
        monitor.armed = false;
        const uint32_t bytes = uint32_t(std::min<uint64_t>(batch.output->GetSize(),
            uint64_t(batch.candidates + 1) * sizeof(VisibleInstanceRecord)));
        if (!monitor.readback || monitor.readback->GetSize() < bytes)
            monitor.readback = provider->GetBufferFactory()->CreateBuffer(
                Graphics::IGraphicsBuffer::Usage::StorageBuffer,
                Graphics::IGraphicsBuffer::AccessMode::Readback, bytes, nullptr, sizeof(VisibleInstanceRecord));
        if (!monitor.readback || !context->CopyBuffer(batch.output.get(), monitor.readback.get(), bytes)) return;
        monitor.bytes = bytes;
        monitor.pending = true;
    }
    static bool ScheduleVisibilityReadback(Graphics::IGraphicsContext* context,
        Batch& batch, uint32_t lod, bool shadow, uint64_t viewIdentity)
    {
        if (!context || !batch.gpu || !batch.output || !batch.visibilityReadback ||
            batch.visibilityReadbackPending)
            return false;
        // The counters occupy the first structured record. Copy the complete
        // element so backends requiring structure-aligned regions can read it.
        if (!context->CopyBuffer(batch.output.get(), batch.visibilityReadback.get(),
            sizeof(VisibleInstanceRecord)))
            return false;
        batch.readbackLod=lod;
        batch.readbackShadow=shadow;
        batch.readbackViewIdentity=viewIdentity;
        batch.visibilityReadbackPending=true;
        return true;
    }
};
}
