// Prepass visibility culling (SceneRenderer, SceneSettings::
// prepassVisibilityCulling). The foliage depth prepass writes each pixel's
// winning placement (pool index + 1, Object.hlsl PSFoliageIdMain). The
// colour pass after it draws with depth EQUAL, so a placement that owns no
// pixel draws nothing there: CSMark flags the placements that own pixels,
// CSCompact copies each batch's visible list keeping only flagged ones.
// Layout of a visible list: InstanceCull.hlsl (record 0 the indirect
// arguments, row0.y the instance count; records 1.. row0.y the pool index).

// A visible-list record is 12 uints (three uint4 rows).
static const uint RecordWords = 12u;
struct Constants
{
    uint4 extent;   // width, height, row pitch (elements) for mark; w: flag count (both)
    uint4 frame;    // x: stamp (never 0); y: compaction phase (1 reset); z: list capacity
};
#ifdef VULKAN
[[vk::push_constant]] Constants constants;
#else
cbuffer PassConstants : register(b0) { Constants constants; };
#endif

// t0: the pixel IDs (mark) or a batch's visible list (compact); t1: the
// flags (compact); u0: the flags (mark) or the compacted list (compact).
StructuredBuffer<uint> source : register(t0);
StructuredBuffer<uint> flagsRead : register(t1);
RWStructuredBuffer<uint> target : register(u0);

[numthreads(8, 8, 1)]
void CSMark(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= constants.extent.x || id.y >= constants.extent.y) return;
    const uint placement = source[id.y * constants.extent.z + id.x];
    if (placement != 0u && placement - 1u < constants.extent.w)
        target[placement - 1u] = constants.frame.x;
}

[numthreads(64, 1, 1)]
void CSCompact(uint3 id : SV_DispatchThreadID)
{
    if (constants.frame.y != 0u)
    {
        if (id.x < RecordWords)
            target[id.x] = id.x == 1u ? 0u : source[id.x];   // word 1: the instance count
        return;
    }
    const uint count = min(source[1], constants.frame.z);
    if (id.x >= count) return;
    const uint from = (id.x + 1u) * RecordWords;
    // Word 1: the pool index. Root views have no bounds checks: guard it.
    const uint placement = source[from + 1u];
    if (placement >= constants.extent.w || flagsRead[placement] != constants.frame.x) return;
    uint destination;
    InterlockedAdd(target[1], 1u, destination);
    const uint to = (destination + 1u) * RecordWords;
    [unroll] for (uint word = 0u; word < RecordWords; ++word)
        target[to + word] = source[from + word];
}
