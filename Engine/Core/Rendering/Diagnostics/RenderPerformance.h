#pragma once
#include <cstdint>
#include <algorithm>
#include <array>
#include <cstddef>
#include <ostream>
#include <vector>
namespace Engine::Rendering
{
struct RenderViewIdentity
{
    uint64_t id=0;
    bool shadow=false;
    bool operator==(const RenderViewIdentity& other) const
    { return id==other.id && shadow==other.shadow; }
};
struct InstanceStorageTimings
{
    uint64_t newBytes=0,editedBytes=0,growthBytes=0,metadataBytes=0,visibleIdBytes=0,fallbackBytes=0;
    uint64_t allocations=0,retirements=0,cacheCold=0,cacheMembership=0,cacheMetadata=0,cacheMode=0;
    uint64_t residentBytes=0;
    uint64_t preparedRecords=0,preparationWorkerPasses=0;
    template<class Stream> void WriteJson(Stream& output,const char* prefix="instance_") const
    {
        const auto field=[&](const char* name,uint64_t value) { output<<",\""<<prefix<<name<<"\":"<<value; };
        field("new_bytes",newBytes); field("edited_bytes",editedBytes); field("growth_bytes",growthBytes);
        field("metadata_bytes",metadataBytes); field("visible_id_bytes",visibleIdBytes);
        field("fallback_bytes",fallbackBytes);
        field("allocations",allocations); field("retirements",retirements); field("resident_bytes",residentBytes);
        field("prepared_records",preparedRecords); field("preparation_worker_passes",preparationWorkerPasses);
        field("cache_cold",cacheCold); field("cache_membership",cacheMembership); field("cache_metadata",cacheMetadata); field("cache_mode",cacheMode);
    }
    InstanceStorageTimings& operator+=(const InstanceStorageTimings& value)
    {
#define ADD(field) field+=value.field
        ADD(newBytes); ADD(editedBytes); ADD(growthBytes); ADD(metadataBytes); ADD(visibleIdBytes); ADD(fallbackBytes);
        ADD(allocations); ADD(retirements); ADD(cacheCold); ADD(cacheMembership); ADD(cacheMetadata); ADD(cacheMode);
        ADD(preparedRecords); ADD(preparationWorkerPasses);
#undef ADD
        if(value.residentBytes>residentBytes) residentBytes=value.residentBytes;
        return *this;
    }
};
struct RenderVisibilityMetrics
{
    uint64_t views=0,frameItems=0,candidateItems=0,acceptedItems=0;
    uint64_t viewIdentity=0;
    std::vector<RenderViewIdentity> viewIdentities;
    uint64_t bvhNodesVisited=0,bvhBoundsTested=0,visibleSlots=0;
    uint64_t instanceTilesSubmitted=0,nonTerrainInstanceTilesSubmitted=0,placementCandidates=0;
    std::array<uint64_t,3> placementCandidatesByLod{},placementTrianglesByLod{};
    std::array<uint64_t,3> screenSelectedInstancesByLod{},screenSelectedTrianglesByLod{};
    std::array<uint64_t,3> gpuSelectedInstancesByLod{},gpuTransitionBandInstancesByLod{};
    uint64_t gpuReadbackSamples=0,gpuReadbackViewIdentity=0;
    uint64_t drawGroups=0,materialGroups=0;
    RenderVisibilityMetrics& operator+=(const RenderVisibilityMetrics& value)
    {
        views+=value.views; frameItems+=value.frameItems;
        if (value.viewIdentity) viewIdentity=value.viewIdentity;
        for (const auto& identity : value.viewIdentities)
            if (std::find(viewIdentities.begin(),viewIdentities.end(),identity)==viewIdentities.end())
                viewIdentities.push_back(identity);
        candidateItems+=value.candidateItems; acceptedItems+=value.acceptedItems;
        bvhNodesVisited+=value.bvhNodesVisited;
        bvhBoundsTested+=value.bvhBoundsTested; visibleSlots+=value.visibleSlots;
        instanceTilesSubmitted+=value.instanceTilesSubmitted;
        nonTerrainInstanceTilesSubmitted+=value.nonTerrainInstanceTilesSubmitted;
        placementCandidates+=value.placementCandidates;
        drawGroups+=value.drawGroups; materialGroups+=value.materialGroups;
        for (std::size_t lod=0; lod<placementCandidatesByLod.size(); ++lod)
        {
            placementCandidatesByLod[lod]+=value.placementCandidatesByLod[lod];
            placementTrianglesByLod[lod]+=value.placementTrianglesByLod[lod];
            screenSelectedInstancesByLod[lod]+=value.screenSelectedInstancesByLod[lod];
            screenSelectedTrianglesByLod[lod]+=value.screenSelectedTrianglesByLod[lod];
            gpuSelectedInstancesByLod[lod]+=value.gpuSelectedInstancesByLod[lod];
            gpuTransitionBandInstancesByLod[lod]+=value.gpuTransitionBandInstancesByLod[lod];
        }
        gpuReadbackSamples+=value.gpuReadbackSamples;
        if (value.gpuReadbackViewIdentity) gpuReadbackViewIdentity=value.gpuReadbackViewIdentity;
        return *this;
    }
};
// Camera view: where the scene's content goes before it is drawn, as objects
// and triangles at each step. Measures how well off-screen, distant and
// hidden content is kept from the GPU.
// Meshes (ordinary objects, not terrain or instanced placements) are culled
// on the CPU; their triangles are full-detail (LOD 0) counts, so a culled
// object shows what it would have cost up close. Occlusion-query hides count
// the level that was about to draw.
// Placements (instanced trees, rocks, ground cover) are first skipped by
// whole blocks on the CPU (LOD 0 triangles), then culled one by one on the
// GPU; GPU counts come from each batch's latest readback (a few frames old)
// with the triangles of the level band that was tested, and a placement in
// a level transition is counted in both bands.
struct RenderVisibilityFunnel
{
    struct Count
    {
        uint64_t objects=0,triangles=0;
        void Add(uint64_t objectCount,uint64_t triangleCount) { objects+=objectCount; triangles+=triangleCount; }
        Count& operator+=(const Count& value) { objects+=value.objects; triangles+=value.triangles; return *this; }
    };
    Count meshTotal,meshOutsideView,meshOccluded,meshBeyondDistance,meshQueryHidden;
    Count placementOutsideView,placementBeyondDistance,placementTerrainHidden,
        placementThinned,placementOccluded,placementDrawn;
    uint64_t placementReadbacks=0;
    // Meshes left after every CPU test (sent to draw), never below zero.
    Count MeshDrawn() const
    {
        const auto left=[](uint64_t total,uint64_t removed) { return total>removed ? total-removed:0; };
        return {left(meshTotal.objects,meshOutsideView.objects+meshOccluded.objects+meshBeyondDistance.objects+meshQueryHidden.objects),
            left(meshTotal.triangles,meshOutsideView.triangles+meshOccluded.triangles+meshBeyondDistance.triangles+meshQueryHidden.triangles)};
    }
    Count PlacementTotal() const
    {
        Count total;
        for(const Count* count:{&placementOutsideView,&placementBeyondDistance,&placementTerrainHidden,
            &placementThinned,&placementOccluded,&placementDrawn}) total+=*count;
        return total;
    }
    RenderVisibilityFunnel& operator+=(const RenderVisibilityFunnel& value)
    {
        meshTotal+=value.meshTotal; meshOutsideView+=value.meshOutsideView; meshOccluded+=value.meshOccluded;
        meshBeyondDistance+=value.meshBeyondDistance; meshQueryHidden+=value.meshQueryHidden;
        placementOutsideView+=value.placementOutsideView; placementBeyondDistance+=value.placementBeyondDistance;
        placementTerrainHidden+=value.placementTerrainHidden; placementThinned+=value.placementThinned;
        placementOccluded+=value.placementOccluded; placementDrawn+=value.placementDrawn;
        placementReadbacks+=value.placementReadbacks;
        return *this;
    }
    // ,"funnel_<name>_objects":n,"funnel_<name>_triangles":n for every step.
    template<class Stream> void WriteJson(Stream& output,const char* prefix="funnel_") const
    {
        const auto field=[&](const char* name,const Count& count)
        {
            output<<",\""<<prefix<<name<<"_objects\":"<<count.objects
                <<",\""<<prefix<<name<<"_triangles\":"<<count.triangles;
        };
        field("mesh_total",meshTotal); field("mesh_outside_view",meshOutsideView);
        field("mesh_occluded",meshOccluded); field("mesh_beyond_distance",meshBeyondDistance);
        field("mesh_query_hidden",meshQueryHidden); field("mesh_drawn",MeshDrawn());
        field("placement_total",PlacementTotal()); field("placement_outside_view",placementOutsideView);
        field("placement_beyond_distance",placementBeyondDistance);
        field("placement_terrain_hidden",placementTerrainHidden); field("placement_thinned",placementThinned);
        field("placement_occluded",placementOccluded); field("placement_drawn",placementDrawn);
        output<<",\""<<prefix<<"placement_readbacks\":"<<placementReadbacks;
    }
};
struct RenderCpuTimings
{
    InstanceStorageTimings instances;
    RenderVisibilityMetrics cameraVisibility,shadowVisibility;
    double cullingMs=0, sortingMs=0, materialMs=0, uploadMs=0, submissionMs=0, batchingMs=0;
    double materialPipelineMs=0,materialGeometryBindingMs=0,materialOtherMs=0;
    // Material phase sections: per-draw loop, texture footprint requests,
    // screen LOD + object record upload (nested in materialMs).
    double materialDrawLoopMs=0,materialFootprintMs=0,materialRecordUploadMs=0;
    uint64_t materialShaderPipelineCacheHits=0,materialShaderPipelineCacheMisses=0;
    // Material shader sources looked up while recording (preparation counts its own).
    uint64_t materialShaderResolutions=0;
    double totalMs=0, startupMs=0, terrainPreparationMs=0, occlusionMs=0, otherMs=0;
    double recordPackingMs=0, recordWaitMs=0;
    double batchSnapshotMs=0,batchBuildMs=0,batchWaitMs=0;
    double instanceTilePrepareMs=0;
    double instanceTileInputMs=0; size_t instanceTileRegistrations=0, instanceTileRanges=0;
    double clusterPreparationMs=0;
    uint64_t clusterCacheHits=0,clusterUploadBytes=0;
    uint64_t instanceTileReused=0,instanceTileBuilt=0,instanceTileWorkerPasses=0;
    uint64_t batchEligibleDraws=0,batchCacheHits=0,batchWorkerJobs=0,batchReusedKeys=0;
    double workerActiveMs=0, mainJobMs=0, workerWaitMs=0, retainedUiMs=0;
    double workerQueueMs=0,workerDependencyMs=0;
    uint64_t configuredWorkers=0;
    uint64_t workerJobs=0, workerTasks=0;
    uint64_t gpuGrassBatches=0, grassBatchCacheHits=0, grassPlacementUploadBytes=0;
    uint64_t automaticBatches=0, automaticInstances=0, gpuBatches=0, changedUploadBytes=0;
    uint64_t spriteBatches=0, spriteBatchedSprites=0; // sprite runs drawn as one, and the sprites in them
    uint64_t interleavedParticleDraws=0; // 2D: particle passes drawn between sprites (sorting layers)
    // Camera view: whether the instance cull used last frame's GPU depth
    // pyramid (1) or culled without it (0), and the margin it grew boxes by.
    uint32_t gpuOcclusionUsed=0; float gpuOcclusionMargin=0.f;
    // Camera view: placement blocks (and their placements) dropped before the
    // GPU cull because this frame's terrain hides them (CPU occlusion buffer).
    uint64_t terrainHiddenBlocks=0, terrainHiddenPlacements=0;
    // Camera view: draws timed as GpuTimingStage::Terrain, and their triangles.
    uint64_t terrainDraws=0, terrainTriangles=0;
    uint64_t foliageDepthDraws=0;
    uint64_t candidateDraws=0, physicalDraws=0, candidateTriangles=0, views=0;
    uint64_t visibilityFrameItems=0,visibilityCandidates=0,visibilityAccepted=0;
    std::array<uint64_t,3> colorSelectedLodDraws{},shadowSelectedLodDraws{};
    uint64_t submittedInstances=0, submittedTriangles=0;
    // ENGINE_TRACE_LAYER=<name part>: camera-pass counts for objects whose own
    // or parent name contains it, stage by stage (frame items, visible set,
    // prepared draws, instance tiles and placements kept for the cull).
    uint64_t traceItems=0,traceVisible=0,traceDraws=0,traceTiles=0,tracePlacements=0;
    // Checksum of what the cull receives for the traced tiles: tile LOD and
    // transform, and each placement's pool record (CPU copy).
    double traceDataSum=0;
    // GPU-side copies that disagree with the CPU: placement pool records of
    // the traced tiles, and traced cull batches whose tile list differs.
    uint64_t traceStaleRecords=0,traceStaleInputs=0;
    // The renderer's prepared frame serial (VisibilityMonitor lines carry it).
    uint64_t traceSerial=0;
    // ...and what the GPU cull last kept of them (each batch's latest
    // visibility readback, a few frames old).
    uint64_t traceGpuVisible=0;
    // Shared prefab placements in view (camera pass, per tile kept), by
    // source (Mesh::InstanceData::traceSource) * 3 + LOD band.
    std::array<uint64_t,12> traceSources{};
    // What the GPU cull last kept of those batches, by source * 3 + LOD band.
    std::array<uint64_t,12> traceGpuSources{};
    uint64_t terrainOcclusionRejected=0, solidOcclusionRejected=0;
    RenderVisibilityFunnel visibilityFunnel;
    RenderCpuTimings& operator+=(const RenderCpuTimings& value)
    {
        instances+=value.instances;
        visibilityFunnel+=value.visibilityFunnel;
        cameraVisibility+=value.cameraVisibility;
        shadowVisibility+=value.shadowVisibility;
#define ADD(field) field+=value.field
        ADD(cullingMs); ADD(sortingMs); ADD(materialMs); ADD(uploadMs); ADD(submissionMs); ADD(batchingMs);
        ADD(materialPipelineMs); ADD(materialGeometryBindingMs); ADD(materialOtherMs);
        ADD(materialDrawLoopMs); ADD(materialFootprintMs); ADD(materialRecordUploadMs);
        ADD(materialShaderPipelineCacheHits); ADD(materialShaderPipelineCacheMisses); ADD(materialShaderResolutions);
        ADD(recordPackingMs); ADD(recordWaitMs);
        ADD(batchSnapshotMs); ADD(batchBuildMs); ADD(batchWaitMs);
        ADD(instanceTilePrepareMs); ADD(instanceTileReused); ADD(instanceTileBuilt); ADD(instanceTileWorkerPasses);
        ADD(clusterPreparationMs); ADD(clusterCacheHits); ADD(clusterUploadBytes);
        ADD(batchEligibleDraws); ADD(batchCacheHits); ADD(batchWorkerJobs); ADD(batchReusedKeys);
        ADD(workerActiveMs); ADD(mainJobMs); ADD(workerWaitMs); ADD(retainedUiMs);
        ADD(workerQueueMs); ADD(workerDependencyMs);
        configuredWorkers=std::max(configuredWorkers,value.configuredWorkers);
        ADD(workerJobs); ADD(workerTasks);
        ADD(gpuGrassBatches); ADD(grassBatchCacheHits); ADD(grassPlacementUploadBytes);
        ADD(totalMs); ADD(startupMs); ADD(terrainPreparationMs); ADD(occlusionMs); ADD(otherMs);
        ADD(automaticBatches); ADD(automaticInstances); ADD(gpuBatches); ADD(changedUploadBytes);
        ADD(spriteBatches); ADD(spriteBatchedSprites); ADD(interleavedParticleDraws);
        ADD(foliageDepthDraws);
        ADD(candidateDraws); ADD(physicalDraws); ADD(candidateTriangles); ADD(views);
        ADD(visibilityFrameItems); ADD(visibilityCandidates); ADD(visibilityAccepted);
        for (std::size_t lod = 0; lod < colorSelectedLodDraws.size(); ++lod)
        {
            colorSelectedLodDraws[lod] += value.colorSelectedLodDraws[lod];
            shadowSelectedLodDraws[lod] += value.shadowSelectedLodDraws[lod];
        }
        ADD(submittedInstances); ADD(submittedTriangles);
        ADD(traceItems); ADD(traceVisible); ADD(traceDraws); ADD(traceTiles); ADD(tracePlacements); ADD(traceDataSum); ADD(traceStaleRecords); ADD(traceStaleInputs); traceSerial=std::max(traceSerial,value.traceSerial); ADD(traceGpuVisible);
        for(size_t i=0;i<traceSources.size();++i) traceSources[i]+=value.traceSources[i];
        for(size_t i=0;i<traceGpuSources.size();++i) traceGpuSources[i]+=value.traceGpuSources[i];
        ADD(terrainOcclusionRejected); ADD(solidOcclusionRejected);
#undef ADD
        return *this;
    }
};
}
