#include "Core/Rendering/SceneRenderer.h"
#include "Core/Rendering/SceneRenderer/Frame/MaterialRenderRecord.h"
#include <cstdlib>
#include "Core/Rendering/SceneRenderer/Frame/SceneInstanceBatching.h"
#include "Core/Rendering/SceneRenderer/SceneRendererCaches.h"
#include "Core/Rendering/RenderUtilities.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Mesh/MeshRenderState.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Terrain/Objects/TerrainObjectLayer.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Rendering/RenderJobs.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <future>
#include <unordered_map>
#include <unordered_set>

namespace Engine::Rendering
{
using Scene = Engine::Scene::Scene;
glm::vec2 SceneInstanceBatching::ScaleShadowLodDistances(glm::vec2 distances, bool shadowOnly)
{
    if (!shadowOnly) return distances;
    const float lod1 = std::max(0.f, distances.x * .3f);
    const float lod2 = std::max(lod1, distances.y * .6f);
    return {lod1, lod2};
}

SceneInstanceBatching::Result SceneInstanceBatching::Prepare(SceneRenderer& renderer,
    std::vector<PreparedDraw>& preparedDraws, bool shadowOnly, bool automaticInstancing,
    bool includeEditorVisuals)
{
    using RenderClock = std::chrono::steady_clock;
    Result result;
    const auto batchingStart = RenderClock::now();
    using BatchPreparation=Engine::Rendering::DrawBatchPreparation;
    // Retained input (80 fps plan 2.6): each view rewrites the cache's staged
    // keys in place and notes whether anything differs from the last view of
    // this kind; unchanged views reuse the groups without a key compare. A key
    // built per draw was 0.38 ms of the camera view and its compare on a
    // worker 0.54 ms, waited on (Midtown loop, 1,340 keys, 2026-12-06).
    auto& batchCache=renderer.m_caches->drawBatchPreparation[shadowOnly ? 1:0];
    auto& staging=batchCache.Staging();
    size_t stagedCount=0;
    bool stagedChanged=false;
    const auto assign=[&stagedChanged](auto& target,const auto& value)
    {
        if(!(target==value)) { target=value; stagedChanged=true; }
    };
    for (uint32_t index=0;index<preparedDraws.size();++index)
    {
        auto& draw=preparedDraws[index];
        // Custom surface shaders draw on the ordinary path, unless already in
        // the draw's pipeline (ResolveObjectPipeline). Shared prefab parts
        // (instance blocks) batch regardless: the ordinary path has no
        // placements for them, so they would not draw at all (shadows, or a
        // shader still compiling, use the base pipeline).
        const bool custom = draw.materialRecord &&
            !draw.materialRecord->fastFoliageSurface &&
            !draw.materialRecord->shader.empty() && !draw.surfaceShaderResolved &&
            !(draw.meshState && draw.meshState->usesInstanceBlocks);
        // The draw's mesh as prepared (MeshRenderState), not the live mesh.
        const auto* instanceData = draw.meshState && draw.meshState->geometry.instanced
            ? draw.meshState->geometry.instanceData.get() : nullptr;
        const auto* drawLayer = includeEditorVisuals && renderer.GetViewOverlays().selectedPlacementId != 0 &&
            renderer.GetViewOverlays().selectedPlacementLayer && instanceData && draw.object
            ? draw.object->GetComponentInParent<
                Engine::Components::TerrainObjectLayer>() : nullptr;
        const bool selectedPlacement = includeEditorVisuals &&
            renderer.GetViewOverlays().selectedPlacementId != 0 && renderer.GetViewOverlays().selectedPlacementLayer &&
            drawLayer && drawLayer->Owner == renderer.GetViewOverlays().selectedPlacementLayer &&
            instanceData &&
            std::find(instanceData->placementIds.begin(),
                instanceData->placementIds.end(), renderer.GetViewOverlays().selectedPlacementId) !=
                    instanceData->placementIds.end();
        const bool selected=includeEditorVisuals && (selectedPlacement ||
            draw.object==renderer.GetViewOverlays().selectedObject ||
            draw.mesh==renderer.GetViewOverlays().selectedMesh ||
            draw.mesh==renderer.GetViewOverlays().weightPaintMesh);
        // Blended draws stay on the ordinary path (each in its sorted place), except shared
        // parts (instance blocks): their stub instance data holds no placements, so only the
        // batched path draws them (a building's clear glass drew nothing, 2026-12-08).
        if ((!automaticInstancing && !(draw.drawData.flags & (0x00100000u|0x00800000u))) || renderer.FrameMode2D() || !draw.mesh ||
            (draw.blended && !draw.meshState->usesInstanceBlocks) ||
            draw.preview || draw.pmxOutline ||
            draw.objectData.skinParams.y>0 || draw.meshConfig.hasMorphTargets || draw.meshConfig.hasSurfaceOffsets ||
            draw.vertexBuffer!=draw.meshState->geometry.VertexBuffer() || custom || selected || !draw.meshConfig.hasBounds) continue;
        if(staging.size()<=stagedCount) { staging.emplace_back(); stagedChanged=true; }
        auto& item=staging[stagedCount++];
        auto& key=item.key;
        assign(item.slot,draw.drawData.objectIndex);
        assign(item.index,index);
        assign(std::get<0>(key),static_cast<const void*>(draw.vertexBuffer));
        assign(std::get<1>(key),static_cast<const void*>(draw.indexBuffer));
        assign(std::get<2>(key),static_cast<const void*>(draw.pipeline));
        assign(std::get<3>(key),draw.textures);
        assign(std::get<4>(key),draw.vertexStride);
        assign(std::get<5>(key),draw.vertexCount);
        assign(std::get<6>(key),draw.indexCount);
        assign(std::get<7>(key),draw.drawData.lightCount);
        assign(std::get<8>(key),draw.drawData.flags | (draw.terrain ? 0x08000000u : 0u) | (draw.doubleSided ? 0x04000000u : 0u));
        assign(std::get<9>(key),draw.castsShadow);
        assign(std::get<10>(key),draw.gpuLod);
        // Generated instances (GpuInstanceGenerator) are the object's own: two that
        // share a template (the grass blades' far rings) would draw only the first.
        assign(std::get<13>(key),static_cast<const void*>(
            automaticInstancing && !draw.meshConfig.instanceGenerator ? nullptr:draw.object));
        auto& ranges=std::get<11>(key);
        std::array<const void*,3> lodBuffers{};
        const auto& meshState=*draw.meshState;
        if(meshState.geometry.instanced)
        {
            // Compared in place; rebuilt (capacity kept) only on a change.
            const auto& source=meshState.geometry.instanceRanges;
            bool same=ranges.size()==source.size();
            for(size_t r=0;same && r<source.size();++r)
                same=ranges[r].first==source[r].firstVertex && ranges[r].second==source[r].vertexCount;
            if(!same)
            {
                ranges.clear();
                for(const auto& range:source) ranges.emplace_back(range.firstVertex,range.vertexCount);
                stagedChanged=true;
            }
            if(draw.drawData.flags & 0x00100000u) for(int lod=0;lod<=draw.gpuMaximumLod;++lod)
                lodBuffers[lod]=meshState.Lod(lod)->VertexBuffer();
        }
        else if(!ranges.empty()) { ranges.clear(); stagedChanged=true; }
        assign(std::get<12>(key),lodBuffers);
    }
    if(stagedCount!=staging.size())
    {
        // Entries past this view's count go (a later longer view rebuilds them).
        staging.resize(stagedCount);
        stagedChanged=true;
    }
    renderer.PassTimings().batchEligibleDraws=stagedCount;
    renderer.PassTimings().batchSnapshotMs=std::chrono::duration<double,std::milli>(RenderClock::now()-batchingStart).count();
    BatchPreparation::Result batchResult;
    std::future<BatchPreparation::Result> batchJob;
    struct BatchFence { std::future<BatchPreparation::Result>& job; ~BatchFence() { if(job.valid()) job.wait(); } } batchFence{batchJob};
    auto& batchScheduler=Engine::Rendering::RenderJobs::Get();
    // Small sets stay on the owner. Large copied snapshots can overlap the
    // draw statistics below; workers never inspect live meshes or materials.
    if(stagedChanged && stagedCount>=256 && batchScheduler.WorkerCount() && batchScheduler.ParallelForEnabled())
    {
        renderer.PassTimings().batchWorkerJobs=1;
        batchJob=batchScheduler.Submit([&batchCache,stagedCount]() {
            return batchCache.PrepareStaged(stagedCount,true);
        });
    }
    else batchResult=batchCache.PrepareStaged(stagedCount,stagedChanged);
    renderer.PassOrdinaryDraws() = 0;
    renderer.PassOrdinaryTriangles() = 0;
    for (const PreparedDraw& draw : preparedDraws)
    {
        if (draw.mesh && draw.meshState->geometry.instanced)
        {
            for (const auto& range : draw.meshState->geometry.instanceRanges)
                if (range.instanceCount && range.vertexCount)
                {
                    ++renderer.PassOrdinaryDraws();
                    renderer.PassOrdinaryTriangles() += uint64_t(range.vertexCount / 3) * range.instanceCount;
                }
        }
        else
        {
            ++renderer.PassOrdinaryDraws();
            renderer.PassOrdinaryTriangles() += (draw.indexBuffer ? draw.indexCount : draw.vertexCount) / 3;
        }
    }
    if(shadowOnly)
    {
        std::unordered_set<const Engine::Core::Object*> eligibleCasters;
        for(const auto& draw:preparedDraws)
            if(draw.castsShadow && draw.vertexBuffer)
                eligibleCasters.insert(draw.object);
        renderer.m_shadowDebugSnapshot.casterCount=static_cast<uint32_t>(eligibleCasters.size());
    }
    if (shadowOnly) renderer.m_shadowDebugSnapshot.submittedCasterDrawCount = 0;

    const auto batchWaitStart=RenderClock::now();
    if(batchJob.valid()) batchResult=batchJob.get();
    renderer.PassTimings().batchWaitMs=std::chrono::duration<double,std::milli>(RenderClock::now()-batchWaitStart).count();
    renderer.PassTimings().batchBuildMs=batchResult.buildMs;
    renderer.PassTimings().batchCacheHits=batchResult.reused ? 1:0;
    renderer.PassTimings().batchReusedKeys=batchResult.reusedKeys;
    auto& automaticGroups = result.automaticGroups;
    automaticGroups=std::move(batchResult.groups);
    for (uint32_t group=0;group<automaticGroups.size();++group)
        // Shared parts (instance blocks) always draw through the batched
        // path: their stub instance data holds no placements of its own.
        if (automaticGroups[group].members.size()>1 || preparedDraws[automaticGroups[group].members.front()].gpuLod>=0 || (preparedDraws[automaticGroups[group].members.front()].drawData.flags & 0x00100000u) ||
            preparedDraws[automaticGroups[group].members.front()].meshState->usesInstanceBlocks ||
            preparedDraws[automaticGroups[group].members.front()].meshConfig.instanceGenerator)
            for(auto index:automaticGroups[group].members) preparedDraws[index].automaticGroup=group;
    renderer.PassTimings().batchingMs=std::chrono::duration<double,std::milli>(RenderClock::now()-batchingStart).count();

    // Register resident placements once per source/view, not once per species,
    // LOD and cascade. Camera changes are compute constants, not placement edits.
    const auto tilePrepareStart=RenderClock::now();
    // Registrations stamp the shared placement data, and the tile
    // preparation and pool upload are shared (SceneRenderer::m_recordingMutex).
    auto sharedLock=renderer.LockRecordingShared();
    renderer.PassTimings().instanceTileRegistrations=0;
    renderer.PassTimings().instanceTileRanges=0;
    using TilePreparation=Engine::Rendering::InstanceTilePreparation;
    // Scratch per recording thread (the shadow pass records on a worker):
    // the inputs and their range lists keep their capacity between frames
    // (allocation was ~10 % of the simulation thread, 2026-11-29 profile).
    static thread_local std::vector<TilePreparation::Input> tileInputs;
    static thread_local std::vector<size_t> tileDrawIndexes;
    // Per input: where its placement bases (one, or one per shared-part
    // block) start in blockBases.
    static thread_local std::vector<uint32_t> inputBases, blockBases;
    tileDrawIndexes.clear();
    inputBases.clear();
    blockBases.clear();
    // Each placement source registers once per frame: a stamp on the data, as
    // a shared part's blocks are visited by every part drawing them, and the
    // shadow and camera views of a frame see the same placements (the stamp
    // was per view, so the camera repeated the shadow pass's registrations).
    // ENGINE_REGISTER_PER_VIEW=1 restores the per-view stamp (A/B runs).
    static std::atomic<uint64_t> registrationPasses{0};
    static const bool perView=[]{ const char* v=std::getenv("ENGINE_REGISTER_PER_VIEW"); return v && v[0]=='1'; }();
    const uint64_t pass=perView ? ++registrationPasses
        : (renderer.FrameSerial() << 1) | 1u;
    const auto registerPlacements=[&](const std::shared_ptr<Engine::Components::Mesh::InstanceData>& data)
    {
        if(data->poolPass!=pass)
        {
            ++renderer.PassTimings().instanceTileRegistrations;
            data->poolBase=renderer.m_caches->persistentInstances.Register(data,data->revision,data->transforms.data(),
                uint32_t(data->transforms.size()),data->stableId,data->placementIds,&data->poolHandle);
            data->poolPass=pass;
        }
        return data->poolBase;
    };
    // The instanced draws, and where each one's placement bases go: one slot
    // for its placement data, or one per block for a shared part.
    for(size_t index=0;index<preparedDraws.size();++index)
    {
        const auto& draw=preparedDraws[index];
        if(draw.automaticGroup==UINT32_MAX || !draw.meshState->geometry.instanced) continue;
        tileDrawIndexes.push_back(index);
        inputBases.push_back(uint32_t(blockBases.size()));
        blockBases.resize(blockBases.size() + (draw.meshState->usesInstanceBlocks ? draw.meshState->InstanceBlocks().size() : 1));
    }
    // The scratch lists are this thread's (thread_local): a lambda run on a
    // worker would see the worker's own, so they are reached by reference.
    const auto& drawIndexList=tileDrawIndexes;
    const auto sourceOf=[&](size_t input, size_t block) -> const std::shared_ptr<Engine::Components::Mesh::InstanceData>&
    {
        const auto& meshState=*preparedDraws[drawIndexList[input]].meshState;
        return meshState.usesInstanceBlocks ? meshState.InstanceBlocks()[block].data : meshState.geometry.instanceData;
    };
    // Unchanged sources (nearly all) on the workers: a read of the source's
    // registration handle (PersistentInstancePool::FindUnchanged); the rest,
    // UINT32_MAX here, register in order below. ~0.5 ms in order, 2026-12-06.
    {
        auto& pool=renderer.m_caches->persistentInstances;
        auto& slots=blockBases;
        const auto& firstSlot=inputBases;
        Engine::Rendering::RenderJobs::Get().For(drawIndexList.size(), 64, [&](size_t input)
        {
            const size_t end=input+1<firstSlot.size() ? firstSlot[input+1] : slots.size();
            for(size_t slot=firstSlot[input];slot<end;++slot)
            {
                const auto& data=sourceOf(input,slot-firstSlot[input]);
                slots[slot]=data->poolPass==pass ? data->poolBase
                    : pool.FindUnchanged(data->poolHandle,data.get(),data->revision,uint32_t(data->transforms.size()));
            }
        });
    }
    for(size_t input=0;input<tileDrawIndexes.size();++input)
    {
        const size_t end=input+1<inputBases.size() ? inputBases[input+1] : blockBases.size();
        for(size_t slot=inputBases[input];slot<end;++slot)
            if(blockBases[slot]==UINT32_MAX) blockBases[slot]=registerPlacements(sourceOf(input,slot-inputBases[input]));
    }
    const size_t inputCount=tileDrawIndexes.size();
    if(tileInputs.size()<inputCount) tileInputs.resize(inputCount);
    auto& inputs=tileInputs;
    const auto& drawIndexes=tileDrawIndexes;
    const auto& baseOf=inputBases;
    const auto& blockBaseList=blockBases;
    Engine::Rendering::RenderJobs::Get().For(inputCount, 64, [&](size_t inputIndex)
    {
        const auto& draw=preparedDraws[drawIndexes[inputIndex]];
        auto& input=inputs[inputIndex];
        input.ranges.clear();
        input.base=0;
        input.slot=draw.drawData.objectIndex;
        const auto& meshState=*draw.meshState;
        if(meshState.usesInstanceBlocks)
        {
            // Shared part: one tile per geometry range and block, range-major
            // (SceneRendering reads tile rangeIndex*blocks+block). Records
            // address the pool directly, so the base stays 0.
            const auto& blocks=meshState.InstanceBlocks();
            const uint32_t first=baseOf[inputIndex];
            for(size_t range=0;range<meshState.geometry.instanceRanges.size();++range)
                for(size_t block=0;block<blocks.size();++block)
                    input.ranges.emplace_back(blockBaseList[first+block],uint32_t(blocks[block].data->transforms.size()));
        }
        else input.base=blockBaseList[baseOf[inputIndex]];
        input.maximumLod=uint32_t(draw.gpuMaximumLod);
        input.world=draw.objectData.world;
        input.thin=draw.objectData.placementThin;
        // GetInstanceGeometryBounds of the mesh and of each level (with the
        // mesh's deformation policy), as prepared.
        if (!meshState.geometry.hasInstanceBounds)
            throw std::logic_error("Instanced geometry requires source bounds");
        input.minimum=meshState.geometry.instanceBoundsMinimum;
        input.maximum=meshState.geometry.instanceBoundsMaximum;
        if(draw.drawData.flags & 0x00100000u) for(int lod=1;lod<=draw.gpuMaximumLod;++lod)
        {
            const auto* level=meshState.Lod(lod);
            if (!level || !level->hasInstanceBounds)
                throw std::logic_error("Instanced LOD requires source bounds");
            input.minimum=glm::min(input.minimum,level->instanceBoundsMinimum);
            input.maximum=glm::max(input.maximum,level->instanceBoundsMaximum);
        }
        // Never union the aggregate batch bounds here: compute applies each
        // placement transform to this source-local box. Applying placements
        // again to an entire tile defeats frustum, range and LOD rejection.
        float shadowRange = draw.objectData.shadowCasterFade.x;
        if (shadowOnly && draw.gpuLod >= 0 && draw.meshConfig.instanceLodBand<0)
        {
            if (draw.gpuLod == 1) shadowRange *= .7f;
            else if (draw.gpuLod >= 2) shadowRange *= .4f;
        }
        // The LOD policy (objectMesh, the same mesh as draw.mesh) from the config.
        const float finalCullDistance = draw.meshConfig.cullAfterLastLod
            ? std::max(0.f, draw.meshConfig.finalLodCullDistance) * draw.lodScale : 0.f;
        input.lod={ScaleShadowLodDistances(draw.gpuLodDistances, shadowOnly),
            shadowRange,finalCullDistance};
        if(!meshState.usesInstanceBlocks)
            for(const auto& range:meshState.geometry.instanceRanges)
                input.ranges.emplace_back(range.firstInstance,range.instanceCount);
    });
    // Unused inputs past this frame's count go (their capacity with them).
    tileInputs.resize(inputCount);
    renderer.PassTimings().instanceTileInputMs=std::chrono::duration<double,std::milli>(RenderClock::now()-tilePrepareStart).count();
    for(const auto& input:tileInputs) renderer.PassTimings().instanceTileRanges+=input.ranges.size();
    const auto tileResult=renderer.m_caches->instanceTilePreparation.Prepare(tileInputs,
        renderer.FrameSerial(),shadowOnly ? 1u:0u);
    auto& instanceTiles = result.instanceTiles;
    instanceTiles.resize(preparedDraws.size());
    for(size_t i=0;i<tileDrawIndexes.size();++i)
        instanceTiles[tileDrawIndexes[i]]=tileResult.records[i];
    renderer.PassTimings().instanceTileReused=tileResult.reused;
    renderer.PassTimings().instanceTileBuilt=tileResult.built;
    renderer.PassTimings().instanceTileWorkerPasses=tileResult.workerBatches;
    renderer.PassTimings().instanceTilePrepareMs=std::chrono::duration<double,std::milli>(RenderClock::now()-tilePrepareStart).count();
    auto& residentPlacementPool = result.residentPlacementPool;
    if(!tileInputs.empty())
    {
        const auto uploadStart=RenderClock::now();
        const auto allocations=renderer.m_caches->persistentInstances.stats.allocations;
        residentPlacementPool=renderer.m_caches->persistentInstances.Upload(renderer.m_graphicsProvider);
        renderer.PassTimings().instances.allocations+=renderer.m_caches->persistentInstances.stats.allocations-allocations;
        renderer.PassTimings().uploadMs+=std::chrono::duration<double,std::milli>(RenderClock::now()-uploadStart).count();
    }

    return result;
}
}
