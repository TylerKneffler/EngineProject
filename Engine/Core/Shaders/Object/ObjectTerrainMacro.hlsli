// Part of Object.hlsl: included in order from there, not standalone.
// Terrain macro colour/normal maps and canopy noise.

// Terrain macro color map (TerrainManager::GetMacroColorMap), bound in the
// height slot (logical 5), which terrain does not use: linear albedo of the
// map sample under worldPosition, alpha = forest cover. Gradients come from
// the caller so it may be sampled inside divergent branches.
// The terrain's macro and distant paint maps at a ground point: clamped to
// the map, so ground past its edge (the map edge apron, TerrainManager::
// edgeApron) takes the edge's colours instead of the map repeating.
float2 TerrainMacroUv(ObjectData objectData, float3 worldPosition)
{
    return clamp((worldPosition.xz - objectData.terrainMacroMap.xy) * objectData.terrainMacroMap.zw, 0.0005, 0.9995);
}

float4 SampleTerrainMacroColor(ObjectData objectData, float3 worldPosition,
    float3 worldDx, float3 worldDy)
{
    const float2 scale = objectData.terrainMacroMap.zw;
    return heightMap.SampleGrad(materialSampler,
        TerrainMacroUv(objectData, worldPosition),
        worldDx.xz * scale, worldDy.xz * scale);
}

// World-space terrain normal from the macro map's companion texture (normal
// slot, logical 2; terrainMacroParams.w = 1 when bound), 16 m samples.
// Grass share of the ground (0-1) from the macro normal map's alpha
// (TerrainManagerArchiveMap: paint on the layers grass grows on; G1).
float SampleTerrainMacroGrass(ObjectData objectData, float3 worldPosition,
    float3 worldDx, float3 worldDy)
{
    const float2 scale = objectData.terrainMacroMap.zw;
    return normalMap.SampleGrad(materialSampler,
        TerrainMacroUv(objectData, worldPosition),
        worldDx.xz * scale, worldDy.xz * scale).a;
}

float3 SampleTerrainMacroNormal(ObjectData objectData, float3 worldPosition,
    float3 worldDx, float3 worldDy)
{
    const float2 scale = objectData.terrainMacroMap.zw;
    const float3 encoded = normalMap.SampleGrad(materialSampler,
        TerrainMacroUv(objectData, worldPosition),
        worldDx.xz * scale, worldDy.xz * scale).xyz;
    return normalize(encoded * 2.0 - 1.0);
}

// Smooth value noise in 0..1 on a unit lattice (world-space, so distant
// canopy relief stays put as tiles change LOD).
float CanopyValueNoise(float2 p)
{
    const float2 cell = floor(p);
    float2 t = p - cell;
    t = t * t * (3.0 - 2.0 * t);
    const float4 corners = frac(sin(float4(
        dot(cell, float2(127.1, 311.7)), dot(cell + float2(1, 0), float2(127.1, 311.7)),
        dot(cell + float2(0, 1), float2(127.1, 311.7)), dot(cell + float2(1, 1), float2(127.1, 311.7))))
        * 43758.5453);
    return lerp(lerp(corners.x, corners.y, t.x), lerp(corners.z, corners.w, t.x), t.y);
}
