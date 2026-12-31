#include "../Portable.hlsli"

struct InstanceRecord { float4 sphere; uint4 meta; float4 lod; };
struct PersistentInstance { float4 row0; float4 row1; float4 row2; uint4 identity; };
struct OutputRecord { uint4 row0; uint4 row1; uint4 row2; };
// Header record (outputInstances[0]): row0 + row1.x the indirect draw
// arguments, row1.y the transition-band placements kept. Pool mode also
// counts what it rejected, for the performance view's visibility funnel
// (C++ PersistentInstanceBatches reads them back): row1.z past the draw
// distance or reach, row1.w thinned, row2.x outside the view, row2.y hidden
// by occlusion. A placement rejected before the level-band test counts only
// in a dispatch whose band it belongs to, so it is counted once.
groupshared uint g_rejected[4];
struct CullConstants
{
    float4x4 viewProjection;
    float4 cameraPosition;
    uint4 counts; // instance count, vertex/index count, indexed, reset phase
    int4 selection; // target LOD, mode, LOD fade extra width (float bits; pool mode), flags (1 shadow, 2 per-placement bands,
                    // 4 occlusion, 8/16 occlusion debug, 32 placement-scaled band distances,
                    // 1<<27 two-phase: keep what occlusion rejects for the retest, below)
                    // mode (selection.y) 3: the retest (two-phase occlusion, RetestHidden)
    float4 occlusion; // x: margin (m), how far the camera moved since the pyramid's frame;
                      // yzw: the occlusion probe's centre x, z and radius (selection.w bit 28);
                      // y with bit 27 or mode 3: where the output's second half starts (uint bits;
                      // DX12 binds root descriptors, which have no size for GetDimensions)
};
#if defined(CULL_JOBS)
// InstanceCullJobs.hlsl: the pass's shared input/output buffers as raw
// bytes (arena chunks; ranges are 512-byte aligned, not whole records) and
// the job table, one entry per batch.
struct CullJob
{
    uint4 offsets;  // input byte offset, output byte offset, first group, tile count
    uint4 params;   // vertex/index count, first vertex/index, reach end (float bits), output half (records)
    int4 selection; // CullConstants::selection of the batch
};
#if defined(VULKAN)
[[vk::push_constant]] CullConstants constants;
[[vk::binding(0, 0)]] ByteAddressBuffer inputRaw;
[[vk::binding(1, 0)]] RWByteAddressBuffer outputRaw;
[[vk::binding(2, 0)]] StructuredBuffer<PersistentInstance> placementPool;
[[vk::binding(3, 0)]] StructuredBuffer<float> occlusionPyramid;
[[vk::binding(4, 0)]] StructuredBuffer<CullJob> cullJobs;
#else
cbuffer Constants : register(b0) { CullConstants constants; };
ByteAddressBuffer inputRaw : register(t0);
RWByteAddressBuffer outputRaw : register(u0);
StructuredBuffer<PersistentInstance> placementPool : register(t1);
StructuredBuffer<float> occlusionPyramid : register(t2);
StructuredBuffer<CullJob> cullJobs : register(t3);
RWStructuredBuffer<uint> occlusionHistory : register(u1);
#endif
static CullJob g_job;
#elif defined(VULKAN)
[[vk::push_constant]] CullConstants constants;
[[vk::binding(0, 0)]] StructuredBuffer<InstanceRecord> inputInstances;
[[vk::binding(1, 0)]] RWStructuredBuffer<OutputRecord> outputInstances;
[[vk::binding(2, 0)]] StructuredBuffer<PersistentInstance> placementPool;
[[vk::binding(3, 0)]] StructuredBuffer<float> occlusionPyramid;
#else
cbuffer Constants : register(b0) { CullConstants constants; };
StructuredBuffer<InstanceRecord> inputInstances : register(t0);
RWStructuredBuffer<OutputRecord> outputInstances : register(u0);
StructuredBuffer<PersistentInstance> placementPool : register(t1);
StructuredBuffer<float> occlusionPyramid : register(t2);
// Occlusion probe log (selection.w bit 28; ProbeRecord below).
RWStructuredBuffer<uint> occlusionHistory : register(u1);
#endif

// Occlusion test against the camera's software occlusion buffer (CPU-built
// from this frame's terrain; layout in Core/Rendering/Visibility/OcclusionBuffer.h,
// SerializeForGpu). Must match OcclusionBuffer::IsBoxHidden: the box is
// hidden only when its nearest point lies behind the farthest occluder depth
// over its whole screen rectangle. Bounds crossing the near plane or wholly
// off screen stay visible. selection.w bit 4 enables it (camera passes only).
// Ground cover thinning, matching Object.hlsl VSMain (GrassWindHash and the
// share formula must stay identical): true when the vertex shader would
// shrink this placement to nothing, so it need not be drawn at all.
// thin = (start, end, minimum share, keep width) from the tile record.
uint ThinHash(int2 cell, uint seed)
{
    uint hash = asuint(cell.x) * 0x8da6b343u ^ asuint(cell.y) * 0xd8163841u ^ seed;
    hash ^= hash >> 16;
    hash *= 0x7feb352du;
    hash ^= hash >> 15;
    hash *= 0x846ca68bu;
    return hash ^ (hash >> 16);
}

bool IsThinnedAway(float4 thin, float3 root, float3 camera)
{
    if (thin.z >= 1.0 || thin.x == thin.y) return false;
    const float share = lerp(1.0, saturate(thin.z), smoothstep(thin.x, thin.y, length(root - camera)));
    const float rank = (float)(ThinHash(int2(floor(root.xz * 16.0)), 0x1b873593u) & 4095u) / 4095.0;
    return share <= rank;
}

// What the last IsBoxOccluded call computed (occlusion probe, below).
static float g_probeNearest = 0.0, g_probeFarthest = 0.0;
static float4 g_probeRect = 0.0;
static uint g_probeLevel = 0u, g_probeExit = 0u;   // exit: 0 tested, 1-5 early outs

bool IsBoxOccluded(float3 center, float3 extent)
{
    g_probeNearest = 0.0; g_probeFarthest = 0.0; g_probeRect = 0.0; g_probeLevel = 0u; g_probeExit = 0u;
    const uint levels = (uint)occlusionPyramid[0];
    if (levels == 0u) { g_probeExit = 1u; return false; }
    // Last frame's depth, seen from where the camera is now: a move of d
    // shifts what lies behind an occluder sideways by less than d at the
    // object's depth, so a box grown by d still covers wherever it could
    // show now (C++ InstanceCullConstants::occlusion).
    extent += max(constants.occlusion.x, 0.0);
    const float width = occlusionPyramid[1], height = occlusionPyramid[2];
    float4x4 viewProjection;
    [unroll] for (uint row = 0u; row < 4u; ++row)
        viewProjection[row] = float4(occlusionPyramid[64u + row * 4u], occlusionPyramid[65u + row * 4u],
            occlusionPyramid[66u + row * 4u], occlusionPyramid[67u + row * 4u]);
    float2 low = float2(3.0e38, 3.0e38), high = float2(-3.0e38, -3.0e38);
    float nearest = 3.0e38;
    [unroll] for (uint corner = 0u; corner < 8u; ++corner)
    {
        const float3 offset = float3((corner & 1u) ? 1.0 : -1.0, (corner & 2u) ? 1.0 : -1.0,
            (corner & 4u) ? 1.0 : -1.0);
        const float4 clip = mul(MATRIX_ROWS(viewProjection), float4(center + extent * offset, 1.0));
        if (clip.w <= 0.05) { g_probeExit = 2u; return false; }
        const float2 screen = float2((clip.x / clip.w * 0.5 + 0.5) * width,
            (0.5 - clip.y / clip.w * 0.5) * height);
        low = min(low, screen); high = max(high, screen);
        nearest = min(nearest, clip.w);
    }
    g_probeNearest = nearest; g_probeRect = float4(low, high);
    if (high.x < 0.0 || high.y < 0.0 || low.x >= width || low.y >= height) { g_probeExit = 3u; return false; }
    // The GPU pyramid ([3] = 1) is the previous frame's view. A box reaching
    // outside it lies partly where that frame saw nothing: an object coming
    // back into view at the screen edge was judged only by its on-screen
    // sliver of last frame's depth, culled for a frame and popped back the
    // next. Unknown ground counts as visible. The CPU buffer ([3] = 0) is this
    // frame's own view, where the off-screen part cannot be seen: it clamps.
    if (occlusionPyramid[3] > 0.5 && (low.x < 0.0 || low.y < 0.0 || high.x > width || high.y > height))
    { g_probeExit = 4u; return false; }
    const int2 first = clamp(int2(floor(low)), int2(0, 0), int2(width - 1.0, height - 1.0));
    const int2 last = clamp(int2(floor(high)), int2(0, 0), int2(width - 1.0, height - 1.0));
    uint level = 0u;
    [loop] while (level + 1u < levels &&
        ((last.x >> level) - (first.x >> level) > 1 || (last.y >> level) - (first.y >> level) > 1))
        ++level;
    const uint offset = (uint)occlusionPyramid[4u + level * 3u];
    const int levelWidth = (int)occlusionPyramid[5u + level * 3u];
    const int levelHeight = (int)occlusionPyramid[6u + level * 3u];
    float farthest = 0.0;
    [loop] for (int y = first.y >> level; y <= min(levelHeight - 1, last.y >> level); ++y)
        [loop] for (int x = first.x >> level; x <= min(levelWidth - 1, last.x >> level); ++x)
            farthest = max(farthest, occlusionPyramid[offset + (uint)(y * levelWidth + x)]);
    g_probeFarthest = farthest; g_probeLevel = level;
    if (farthest >= 3.0e38) { g_probeExit = 5u; return false; }
    return nearest > farthest * 1.002 + 0.05;
}

// Occlusion probe (selection.w bit 28; ENGINE_OCCLUSION_PROBE): every test of
// a placement or object whose centre lies within occlusion.w metres of
// (occlusion.y, occlusion.z) in x/z appends a 16-word record to the history
// buffer (u1): word 0 counts records, records from word 16, a ring of 65535.
// Record: path (0 placement, 1 object), id, decision, exit, centre xyz,
// half extent xyz, nearest, farthest, level, rect xyxy packed as 2 x f16.
void ProbeRecord(uint path, uint id, float3 center, float3 extent, bool occluded)
{
#ifndef VULKAN
    if ((constants.selection.w & (1 << 28)) == 0) return;
    const float2 d = center.xz - constants.occlusion.yz;
    if (dot(d, d) > constants.occlusion.w * constants.occlusion.w) return;
    uint slot;
    InterlockedAdd(occlusionHistory[0], 1u, slot);
    const uint at = 16u + (slot % 65535u) * 16u;
    occlusionHistory[at + 0u] = path;
    occlusionHistory[at + 1u] = id;
    occlusionHistory[at + 2u] = occluded ? 1u : 0u;
    occlusionHistory[at + 3u] = g_probeExit;
    occlusionHistory[at + 4u] = asuint(center.x);
    occlusionHistory[at + 5u] = asuint(center.y);
    occlusionHistory[at + 6u] = asuint(center.z);
    occlusionHistory[at + 7u] = asuint(extent.x);
    occlusionHistory[at + 8u] = asuint(extent.y);
    occlusionHistory[at + 9u] = asuint(extent.z);
    occlusionHistory[at + 10u] = asuint(g_probeNearest);
    occlusionHistory[at + 11u] = asuint(g_probeFarthest);
    occlusionHistory[at + 12u] = g_probeLevel;
    occlusionHistory[at + 13u] = f32tof16(g_probeRect.x) | (f32tof16(g_probeRect.y) << 16);
    occlusionHistory[at + 14u] = f32tof16(g_probeRect.z) | (f32tof16(g_probeRect.w) << 16);
    occlusionHistory[at + 15u] = 0x50524f42u;   // 'PROB': written
#endif
}
// Buffer and per-batch access of the placement cull (CullTile). CSMain: this
// batch's buffers and root constants. CSJobs: the job's byte offsets into the
// pass's shared input and output buffers (arena chunks) and its table entry.
#ifdef CULL_JOBS
InstanceRecord LoadJobInput(uint index)
{
    const uint at = g_job.offsets.x + index * 48u;
    InstanceRecord record;
    record.sphere = asfloat(inputRaw.Load4(at));
    record.meta = inputRaw.Load4(at + 16u);
    record.lod = asfloat(inputRaw.Load4(at + 32u));
    return record;
}
void StoreJobOutput(uint index, OutputRecord record)
{
    const uint at = g_job.offsets.y + index * 48u;
    outputRaw.Store4(at, record.row0);
    outputRaw.Store4(at + 16u, record.row1);
    outputRaw.Store4(at + 32u, record.row2);
}
#define CULL_INPUT(index) LoadJobInput(index)
#define CULL_OUTPUT(index, record) StoreJobOutput(index, record)
#define CULL_HEADER_ADD(member, word, value) outputRaw.InterlockedAdd(g_job.offsets.y + (word) * 4u, value)
#define CULL_HEADER_ADD_GET(member, word, value, previous) outputRaw.InterlockedAdd(g_job.offsets.y + (word) * 4u, value, previous)
#define CULL_SELECTION g_job.selection
#define CULL_REACH_END asfloat(g_job.params.z)
#define CULL_HALF g_job.params.w
#else
#define CULL_INPUT(index) inputInstances[index]
#define CULL_OUTPUT(index, record) outputInstances[index] = record
#define CULL_HEADER_ADD(member, word, value) InterlockedAdd(outputInstances[0].member, value)
#define CULL_HEADER_ADD_GET(member, word, value, previous) InterlockedAdd(outputInstances[0].member, value, previous)
#define CULL_SELECTION constants.selection
#define CULL_REACH_END constants.cameraPosition.w
#define CULL_HALF asuint(constants.occlusion.y)
#endif

// Placement mode (selection.y 2): one group per tile, 64 threads over its
// placements. CSMain runs it for one batch (tile = group); CSJobs
// (InstanceCullJobs.hlsl, CULL_JOBS) for the tile of a job in the pass's table.
void CullTile(uint tile, uint threadX)
{
    InstanceRecord world=CULL_INPUT(tile*3);
    InstanceRecord bounds=CULL_INPUT(tile*3+1);
    InstanceRecord lodData=CULL_INPUT(tile*3+2);
    // Shared LOD uses a tile-origin fade. Independent instance bands use
    // per-fragment fades and conservative per-placement selection.
    if(CULL_SELECTION.x>=0 && (CULL_SELECTION.w & 2)==0)
    {
        const float distance=length(lodData.sphere.xyz-constants.cameraPosition.xyz);
        const float width=max(.001,min(.5,(lodData.lod.y-lodData.lod.x)*.25));
        if((CULL_SELECTION.x==0 && distance>lodData.lod.x+width) ||
           (CULL_SELECTION.x==1 && (distance<lodData.lod.x-width || distance>lodData.lod.y+width)) ||
           (CULL_SELECTION.x==2 && distance<lodData.lod.y-width)) return;
    }
    const float3 localCenter=(bounds.sphere.xyz+bounds.lod.xyz)*.5;
    const float3 localExtent=(bounds.lod.xyz-bounds.sphere.xyz)*.5;
    const float3 worldX=world.sphere.xyz,worldY=asfloat(world.meta.xyz),worldZ=world.lod.xyz;
    const float4 worldRow1=asfloat(world.meta);
    float4 rows[4];
    [unroll] for(uint row=0;row<4;++row) rows[row]=MATRIX_ROWS(constants.viewProjection)[row];
    float4 planes[6]={rows[3]+rows[0],rows[3]-rows[0],rows[3]+rows[1],rows[3]-rows[1],rows[2],rows[3]-rows[2]};
    if(threadX<4u) g_rejected[threadX]=0u;
    GroupMemoryBarrierWithGroupSync();
    for(uint index=threadX;index<bounds.meta.y;index+=64)
    {
        bool isTransitionPlacement=false;
        const uint placementIndex=bounds.meta.x+index;
        PersistentInstance placement=placementPool[placementIndex];
        const float4 center=float4(localCenter,1);
        const float3 instanceCenter=float3(dot(placement.row0,center),dot(placement.row1,center),dot(placement.row2,center));
        const float3 instanceExtent=float3(dot(abs(placement.row0.xyz),localExtent),dot(abs(placement.row1.xyz),localExtent),dot(abs(placement.row2.xyz),localExtent));
        const float4 worldCenter=float4(dot(world.sphere,float4(instanceCenter,1)),dot(worldRow1,float4(instanceCenter,1)),dot(world.lod,float4(instanceCenter,1)),1);
        const float3 worldExtent=float3(dot(abs(worldX),instanceExtent),dot(abs(worldY),instanceExtent),dot(abs(worldZ),instanceExtent));
        const float radius=length(worldExtent);
        const bool shadowPass=(CULL_SELECTION.w & 1)!=0;
        const float nearestDistance=shadowPass
            ? length(max(abs(worldCenter.xyz-constants.cameraPosition.xyz)-worldExtent,0.0))
            : max(0.0,length(worldCenter.xyz-constants.cameraPosition.xyz)-radius);
        // 1: past the draw distance or reach, 2: thinned (g_rejected - 1).
        uint rejectedBy=(lodData.lod.w>0.0 && nearestDistance>=lodData.lod.w) ? 1u:0u;
        // The placement's root (its translation) in world space.
        const float4 rootLocal=float4(placement.row0.w,placement.row1.w,placement.row2.w,1);
        const float3 root=float3(dot(world.sphere,rootLocal),dot(worldRow1,rootLocal),dot(world.lod,rootLocal));
        // A range with a shorter reach (selection.w bits 16-25, in
        // 1/1024ths; Object.hlsl draw.placementReach scales the same way)
        // thins sooner and is gone by cameraPosition.w.
        const uint reachBits=((uint)CULL_SELECTION.w>>16)&0x3ffu;
        float4 thin=asfloat(lodData.meta);
        if(reachBits!=0u)
        {
            thin.xy*=(float)reachBits/1024.0;
            if(rejectedBy==0u && CULL_REACH_END>0.0 &&
                length(root-constants.cameraPosition.xyz)>=CULL_REACH_END) rejectedBy=1u;
        }
        // Bit 26: the range is not thinned (shrubs, bushes; Mesh::InstanceRange::thinned).
        if(rejectedBy==0u && (CULL_SELECTION.w & (1<<26))==0 &&
            IsThinnedAway(thin,root,constants.cameraPosition.xyz)) rejectedBy=2u;
        if(CULL_SELECTION.x>=0 && (CULL_SELECTION.w & 2)!=0)
        {
            // Conservative per-placement bands. Shader dithering resolves the
            // overlap; testing the tile center would lose trees at boundaries.
            const float3 delta=abs(worldCenter.xyz-constants.cameraPosition.xyz);
            // Screen coverage (bit 32): a placement scaled by s covers s
            // times the pixels, so its distance counts as distance / s
            // (Core/Rendering/Lod/ScreenCoverage.h). Object.hlsl divides the
            // same way for geometryFade.w 5; keep the clamp in sync.
            const float coverage=(CULL_SELECTION.w & 32)!=0
                ? clamp(length(placement.row0.xyz),0.25,4.0) : 1.0;
            // Shadow vertices are static. Color vertices can bend in wind,
            // so retain their original conservative spherical envelope.
            // Ground cover (bit 64, Mesh::perPlacementLod): Object.hlsl
            // fades by the distance to the placement's root, so test
            // exactly that. The bounds envelope is far wider than the
            // few metres between ground cover levels and would draw
            // plants only for the pixel shader to discard them.
            const bool rootDistance=(CULL_SELECTION.w & 64)!=0;
            const float rootRange=length(root-constants.cameraPosition.xyz);
            // Each placement's switch distance is jittered by up to
            // InstanceLodJitter (Object.hlsl): widen the tile's range by it.
            const float nearest=(rootDistance ? rootRange : (shadowPass ? length(max(delta-worldExtent,0.0))
                : length(delta)-radius)/coverage)*(1.0-0.08);
            const float farthest=(rootDistance ? rootRange : (shadowPass ? length(delta+worldExtent)
                : length(delta)+radius)/coverage)*(1.0+0.08);
            // Object.hlsl picks each placement's band from the distance to
            // its origin and dissolves the whole placement over
            // InstanceLodFadeWidth either side of a switch; keep in sync.
            // Half of SceneSettings::lodTransitionFraction of the switch distance.
            // (packed: floor = speed half-width in metres, frac = share; Object.hlsl InstanceLodFadeWidth)
            const float packedRaw=asfloat(CULL_SELECTION.z);
            // Review position (packed -(1 + p); Object.hlsl ReviewLodDistance,
            // C++ ReviewBandVisible): bands by position, not distance.
            if(packedRaw<0.0)
            {
                const float lastBand=lodData.lod.y>=1.0e19 ? 1.0:2.0;
                const float p=min(-packedRaw-1.0,lastBand);
                const float band=(float)CULL_SELECTION.x;
                const bool show=band<=0.0 ? p<1.0 : band>=lastBand ? p>lastBand-1.0 : (p>band-1.0 && p<band+1.0);
                if(!show) continue;
            }
            const float packed=max(0.0,packedRaw);
            const float widthX=clamp(max(lodData.lod.x*frac(packed)*.5,floor(packed)),.5,lodData.lod.x*.5);
            const float widthY=clamp(max(lodData.lod.y*frac(packed)*.5,floor(packed)),.5,lodData.lod.y*.5);
            isTransitionPlacement = CULL_SELECTION.x>=0 &&
                ((nearest <= lodData.lod.x+widthX && farthest >= lodData.lod.x-widthX) ||
                 (nearest <= lodData.lod.y+widthY && farthest >= lodData.lod.y-widthY));
            if (packedRaw>=0.0 && ((CULL_SELECTION.x==0 && nearest>lodData.lod.x+widthX) ||
                (CULL_SELECTION.x==1 && (farthest<lodData.lod.x-widthX || nearest>lodData.lod.y+widthY)) ||
                (CULL_SELECTION.x==2 && farthest<lodData.lod.y-widthY))) continue;
        }
        if(rejectedBy!=0u) { InterlockedAdd(g_rejected[rejectedBy-1u],1u); continue; }
        // Range culling is shadow-only. Keep boundary-crossing placements
        // for the per-fragment fade instead of dropping the whole tile.
        if((CULL_SELECTION.w & 1)!=0 && lodData.lod.z>0.0 &&
            length(max(abs(worldCenter.xyz-constants.cameraPosition.xyz)-worldExtent,0.0))>=lodData.lod.z) continue;
        bool visible=true;
        // Shadow passes skip the near plane (5, toward the light): casters
        // past it are depth-clamped onto it and still cast.
        [unroll] for(uint plane=0;plane<6;++plane)
            if((!shadowPass || plane<5u) && dot(planes[plane],worldCenter)<-(shadowPass
                ? dot(abs(planes[plane].xyz),worldExtent)
                : radius*length(planes[plane].xyz))) visible=false;
        if(!visible) { InterlockedAdd(g_rejected[2],1u); continue; }
        // Behind terrain (camera passes only; shadows still need it).
        // Debug (bit 8): keep it and mark it for the Detail view instead.
        uint occludedMark=0u;
        // Bit 16 (debug control): treat everything tested as hidden.
        bool occludedTest=false;
        if(!shadowPass && (CULL_SELECTION.w & 4)!=0)
        {
            occludedTest=(CULL_SELECTION.w & 16)!=0 || IsBoxOccluded(worldCenter.xyz, worldExtent);
            ProbeRecord(0u, placementIndex, worldCenter.xyz, worldExtent, occludedTest);
        }
        if(occludedTest)
        {
            if((CULL_SELECTION.w & 8)==0)
            {
                InterlockedAdd(g_rejected[3],1u);
                // Two-phase occlusion: last frame's depth hid it. Kept in
                // the output's second half (count in the header's row2.z)
                // for the retest against this frame's depth. The box
                // rides along: centre (row2.xyz), half extents x/z
                // (row0.w, their larger) and y (row2.w).
                if((CULL_SELECTION.w & (1<<27))!=0)
                {
                    const uint half=CULL_HALF;
                    uint slot; CULL_HEADER_ADD_GET(row2.z,10u,1u,slot);
                    if(slot<half)
                    {
                        OutputRecord hidden;
                        hidden.row0=uint4(bounds.meta.z,placementIndex,0u,asuint(max(worldExtent.x,worldExtent.z)));
                        hidden.row1=placement.identity;
                        hidden.row2=uint4(asuint(worldCenter.xyz),asuint(worldExtent.y));
                        CULL_OUTPUT(1u+half+slot,hidden);
                    }
                }
                continue;
            }
            occludedMark=1u;
        }
        if (isTransitionPlacement) CULL_HEADER_ADD(row1.y,5u,1);
        uint destination; CULL_HEADER_ADD_GET(row0.y,1u,1,destination);
        OutputRecord result; result.row0=uint4(bounds.meta.z,placementIndex,occludedMark,0); result.row1=placement.identity; result.row2=0;
        CULL_OUTPUT(destination+1,result);
    }
    GroupMemoryBarrierWithGroupSync();
    if(threadX==0u)
    {
        if(g_rejected[0]!=0u) CULL_HEADER_ADD(row1.z,6u,g_rejected[0]);
        if(g_rejected[1]!=0u) CULL_HEADER_ADD(row1.w,7u,g_rejected[1]);
        if(g_rejected[2]!=0u) CULL_HEADER_ADD(row2.x,8u,g_rejected[2]);
        if(g_rejected[3]!=0u) CULL_HEADER_ADD(row2.y,9u,g_rejected[3]);
    }
}

#ifndef CULL_JOBS
[numthreads(64,1,1)]
void CSMain(uint3 id : SV_DispatchThreadID, uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID)
{
    if (constants.counts.w != 0)
    {
        if (id.x == 0)
        {
            OutputRecord args;
            args.row0 = uint4(constants.counts.y,0,constants.selection.y >= 1 ? constants.counts.z : 0,0);
            args.row1 = 0; args.row2 = 0;
            outputInstances[0] = args;
        }
        return;
    }
    if(constants.selection.y == 3)
    {
        // Retest (two-phase occlusion): inputInstances is a mode-2 output
        // whose second half lists what last frame's depth hid; the pyramid is
        // now this frame's. What shows after all is listed for a second draw.
        const uint half=asuint(constants.occlusion.y);
        const uint count=min(asuint(inputInstances[0].lod.z),half);
        if(id.x>=count) return;
        const InstanceRecord hidden=inputInstances[1u+half+id.x];
        const float3 extent=float3(hidden.sphere.w,hidden.lod.w,hidden.sphere.w);
        if(IsBoxOccluded(hidden.lod.xyz,extent)) return;
        uint destination; InterlockedAdd(outputInstances[0].row0.y,1,destination);
        OutputRecord result;
        result.row0=uint4(asuint(hidden.sphere.x),asuint(hidden.sphere.y),0u,0u);
        result.row1=hidden.meta; result.row2=0;
        outputInstances[destination+1]=result;
        return;
    }
    if(constants.selection.y == 2)
    {
        if(group.x >= constants.counts.x) return;
        CullTile(group.x, thread.x);
        return;
    }
    if (id.x >= constants.counts.x) return;
    const bool explicitMesh = constants.selection.y == 1;
    InstanceRecord instance = inputInstances[explicitMesh ? id.x * 2 + 1 : id.x];
    float4 center = float4(instance.sphere.xyz,1);
    float4 rows[4];
    [unroll] for (uint row=0;row<4;++row)
        rows[row] = MATRIX_ROWS(constants.viewProjection)[row];
    float4 planes[6] = {rows[3]+rows[0],rows[3]-rows[0],rows[3]+rows[1],rows[3]-rows[1],rows[2],rows[3]-rows[2]};
    // Shadow passes (selection.w bit 0) skip the near plane: depth-clamped casters.
    const uint planeCount = (constants.selection.w & 1) != 0 ? 5u : 6u;
    [unroll] for (uint plane=0;plane<6;++plane)
        if (plane < planeCount && dot(planes[plane],center) < -instance.sphere.w * length(planes[plane].xyz)) return;
    uint occludedMark = 0u;
    bool objectOccluded = false;
    if ((constants.selection.w & 5) == 4)
    {
        objectOccluded = (constants.selection.w & 16) != 0 || IsBoxOccluded(instance.sphere.xyz, instance.sphere.www);
        ProbeRecord(1u, instance.meta.x, instance.sphere.xyz, instance.sphere.www, objectOccluded);
    }
    if (objectOccluded)
    {
        if ((constants.selection.w & 8) == 0) return;
        occludedMark = 1u;
    }
    const float3 origin=float3(asfloat(instance.meta.z),asfloat(instance.meta.w),instance.lod.z);
    const float distance = length(origin - constants.cameraPosition.xyz);
    if(instance.lod.w>0.0 &&
        max(0.0,length(instance.sphere.xyz-constants.cameraPosition.xyz)-instance.sphere.w)>=instance.lod.w) return;
    if (constants.selection.x >= 0)
    {
        const uint lod = distance < instance.lod.x ? 0 : distance < instance.lod.y ? 1 : 2;
        if (explicitMesh)
        {
            const float width=max(.001,min(.5,(instance.lod.y-instance.lod.x)*.25));
            if ((constants.selection.x == 0 && distance > instance.lod.x+width) ||
                (constants.selection.x == 1 && (distance < instance.lod.x-width || distance > instance.lod.y+width)) ||
                (constants.selection.x == 2 && distance < instance.lod.y-width)) return;
        }
        else if (min(lod,instance.meta.y) != (uint)constants.selection.x) return;
    }

    uint destination;
    InterlockedAdd(outputInstances[0].row0.y,1,destination);
    OutputRecord result;
    result.row0 = uint4(instance.meta.x,0,occludedMark,0); result.row1=0; result.row2=0;
    if (explicitMesh)
    {
        InstanceRecord transform=inputInstances[id.x*2];
        OutputRecord affine;
        affine.row0=asuint(transform.sphere); affine.row1=transform.meta; affine.row2=asuint(transform.lod);
        outputInstances[destination*2+1]=affine;
        result.row0=instance.meta;
        outputInstances[destination*2+2]=result;
    }
    else outputInstances[destination+1] = result;
}
#endif
