// One placement cull dispatch for many instance batches (DX12; SceneRendering
// runDeferredCulls). Each batch is a job in a table (t3): its tiles are a run
// of the dispatch's groups, and its input (tile records) and output (visible
// list) are byte offsets into the shared buffers bound at t0/u0, the arena
// chunks the batches' buffers live in (IGraphicsBufferFactory::
// CreateArenaStorageBuffer). The cull itself is InstanceCull.hlsl CullTile
// (CULL_JOBS selects its raw-buffer access); root constants carry the pass's
// shared values (view projection, camera position, occlusion margin) and
//   counts.x: the number of jobs; counts.y: the first group of this dispatch
//   (a pass with more than 65535 tiles takes several); counts.w: 1 resets the
//   jobs' output headers (one thread per job), 0 culls.
// The C++ side of the table is Engine::Rendering::InstanceCullJob.
#define CULL_JOBS 1
#include "../InstanceCull/InstanceCull.hlsl"

[numthreads(64,1,1)]
void CSJobs(uint3 id : SV_DispatchThreadID, uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID)
{
    const uint jobCount = constants.counts.x;
    if (constants.counts.w != 0)
    {
        // Reset each job's header, as CSMain's reset does for mode 2.
        if (id.x >= jobCount) return;
        g_job = cullJobs[id.x];
        const uint at = g_job.offsets.y;
        outputRaw.Store4(at, uint4(g_job.params.x, 0u, g_job.params.y, 0u));
        outputRaw.Store4(at + 16u, uint4(0u, 0u, 0u, 0u));
        outputRaw.Store4(at + 32u, uint4(0u, 0u, 0u, 0u));
        return;
    }
    if (jobCount == 0u) return;
    // The job whose run of groups holds this one (first groups ascend).
    const uint target = constants.counts.y + group.x;
    uint low = 0u, high = jobCount;
    [loop] while (high - low > 1u)
    {
        const uint middle = (low + high) / 2u;
        if (cullJobs[middle].offsets.z <= target) low = middle; else high = middle;
    }
    g_job = cullJobs[low];
    if (target < g_job.offsets.z || target - g_job.offsets.z >= g_job.offsets.w) return;
    CullTile(target - g_job.offsets.z, thread.x);
}
