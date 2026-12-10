// Part of Object.hlsl: included in order from there, not standalone.
// Editor performance-heat and triangle debug views.

// Editor Performance render mode. The CPU writes morphParams.z = -(1 + heat)
// (positive values are the weight-paint bone), heat in [0, 1] ranking the
// draw's CPU + GPU cost. Shading by the view angle keeps shapes readable.
bool IsPerformanceHeatDraw(ObjectData data)
{
    return data.morphParams.z < -0.5;
}

uint TriangleHash(uint value)
{
    value ^= value >> 16; value *= 0x7feb352du;
    value ^= value >> 15; value *= 0x846ca68bu;
    return value ^ (value >> 16);
}

float3 HueToRgb(float hue)
{
    return saturate(abs(frac(hue + float3(0.0, 2.0 / 3.0, 1.0 / 3.0)) * 6.0 - 3.0) - 1.0);
}

// Neighbouring triangles have nearby primitive IDs (strips, grid rows). The
// R2 low-discrepancy sequence (plastic-number steps) spreads consecutive IDs
// as far apart as possible in hue x lightness for every offset, unlike a
// random hash, which repeats close colours by chance. Each object record
// starts the sequence at its own hashed offset.
float3 TriangleColor(ObjectData data, float3 worldPos, float3 normal, bool frontFace)
{
    const float sequence = float(g_primitiveId % 1048576u) +
        float(TriangleHash(g_triangleObject) % 65536u);
    const float2 r2 = frac(sequence * float2(0.7548776662, 0.5698402910) + 0.5);
    const float3 hue = HueToRgb(r2.x);
    const float level = 0.45 + 0.55 * r2.y;
    float3 color = lerp(level.xxx, hue * level, 0.85);
    // Light view-angle shading keeps silhouettes readable without blending
    // neighbouring colours together.
    float3 n = normalize(frontFace ? normal : -normal);
    float3 v = normalize(data.viewPositionAlphaCutoff.xyz - worldPos);
    return color * (0.7 + 0.3 * saturate(abs(dot(n, v))));
}

float4 PerformanceHeatColor(ObjectData data, float3 worldPos, float3 normal,
    bool frontFace, float alpha)
{
    if (IsTriangleDraw(data))
        return float4(TriangleColor(data, worldPos, normal, frontFace), alpha);
    // Buildings mode (SceneRenderMode::Buildings, morphParams.z -160 - category,
    // Mesh::debugCategory), best to worst: own parts blue (1), far mesh level 0
    // cyan (2), level 1 green (6), distant level yellow (7), facade shell
    // violet (8), stand-in box orange (3), far skyline box red (4); a blockout
    // box drawn near magenta (5, a fault); anything else grey.
    [branch] if (data.morphParams.z > -168.5 && data.morphParams.z < -159.5)
    {
        const int category = (int)round(-160.0 - data.morphParams.z);
        const float3 color = category == 1 ? float3(0.1, 0.2, 1.0) : category == 2 ? float3(0.1, 0.85, 0.95)
            : category == 6 ? float3(0.1, 0.9, 0.2) : category == 7 ? float3(1.0, 0.9, 0.05)
            : category == 8 ? float3(0.55, 0.3, 1.0)
            : category == 3 ? float3(1.0, 0.5, 0.05) : category == 4 ? float3(0.95, 0.05, 0.05)
            : category == 5 ? float3(0.95, 0.1, 0.9) : float3(0.5, 0.5, 0.5);
        const float3 bn = normalize(frontFace ? normal : -normal);
        const float3 bv = normalize(data.viewPositionAlphaCutoff.xyz - worldPos);
        return float4(color * (0.5 + 0.5 * saturate(abs(dot(bn, bv)))), alpha);
    }
    // Levels mode (SceneRenderMode::Levels, morphParams.z -150): flat colour
    // by level, so a dithered band between two levels resolves to their mix
    // (blue to red: purple). Instanced bands carry their level in
    // geometryFade.x (4, 5) or the draw flags (ground cover); terrain in
    // terrainTrailReserved.w (20 + level, PrepareTerrainMaterial).
    [branch] if (data.morphParams.z > -150.5 && data.morphParams.z < -149.5)
    {
        int level = -1;
        if (data.geometryFade.w >= 4.0 && data.geometryFade.w < 5.5) level = (int)data.geometryFade.x;
        else if (data.geometryFade.w >= 2.0) level = (int)((draw.drawFlags >> 21u) & 3u);
        else if (data.terrainTrailReserved.w >= 19.5)
        {
            // Terrain: the grey ramp of the terrain pass (level 9: cell height mesh).
            const int terrainLevel = (int)round(data.terrainTrailReserved.w - 20.0);
            const float3 grey = terrainLevel == 9 ? float3(0.6, 0.6, 0.6)
                : terrainLevel <= 3 ? float3(0.2, 0.2, 0.2) + 0.25 * terrainLevel
                : lerp(float3(0.5, 0.9, 1.0), float3(0.05, 0.1, 0.6), saturate((terrainLevel - 10) / 6.0));
            return float4(grey * (0.55 + 0.45 * saturate(normalize(normal).y)), alpha);
        }
        float3 color = level == 0 ? float3(0.1, 0.2, 1.0) : level == 1 ? float3(1.0, 0.1, 0.05)
            : level == 2 ? float3(0.1, 0.9, 0.2) : level == 3 ? float3(1.0, 0.85, 0.05)
            : level >= 10 ? lerp(float3(0.5, 0.9, 1.0), float3(0.05, 0.1, 0.6), saturate((level - 10) / 6.0))
            : float3(0.5, 0.5, 0.5);
        const float3 nn = normalize(frontFace ? normal : -normal);
        const float3 vv = normalize(data.viewPositionAlphaCutoff.xyz - worldPos);
        return float4(color * (0.5 + 0.5 * saturate(abs(dot(nn, vv)))), alpha);
    }
    // Cold-to-hot ramp: blue, cyan, green, yellow, red at quarter steps.
    // Keep in sync with the legend swatch in EditToolsViewTemplate.cpp.
    float heat = saturate(-data.morphParams.z - 1.0);
    if (IsDetailHeatDraw(data))
    {
        // Detail view: red = full geometry and full texture detail, blue =
        // least; the lower of the two decides.
        // Geometry: instanced LOD bands rate by band (LOD0 1, LOD1 .55,
        // LOD2 .2), which is what the detail budget moves. Other meshes
        // (terrain cells and far tiles, props) carry their mean triangle
        // edge in metres (morphParams.z = -1000 - edge) and rate by its size
        // on screen here: up to 3 pixels is full detail, 96 pixels none.
        float geometry = 1.0;
        if (data.geometryFade.w >= 4.0)
        {
            const float band = data.geometryFade.x;
            geometry = band < .5 ? 1.0 : band < 1.5 ? .55 : .2;
        }
        else if (-data.morphParams.z >= 1000.0 && -data.morphParams.z < 8000.0)
        {
            const float edge = -data.morphParams.z - 1000.0;
            const float pixelWorld = sqrt(length(ddx(worldPos)) * length(ddy(worldPos)));
            const float edgePixels = edge / max(pixelWorld, 1.0e-5);
            geometry = saturate(1.0 - log2(max(edgePixels, 1.0) / 3.0) / 5.0);
        }
        heat = min(geometry, g_detailTexture);
        // Occlusion debug (ENGINE_OCCLUSION_DEBUG): anything the occlusion
        // buffer would hide is kept and painted magenta. Magenta on screen
        // means something visible would have been culled.
        if (-data.morphParams.z >= 8000.0 || g_instanceLodDistance < -1.5)
            return float4(1.0, 0.0, 1.0, alpha);
    }
    float3 ramp[5] = {
        float3(0.10, 0.20, 0.95),
        float3(0.05, 0.80, 0.95),
        float3(0.10, 0.85, 0.20),
        float3(1.00, 0.85, 0.05),
        float3(1.00, 0.08, 0.03) };
    float position = heat * 4.0;
    uint segment = min((uint)position, 3u);
    float3 color = lerp(ramp[segment], ramp[segment + 1u], position - segment);
    float3 n = normalize(frontFace ? normal : -normal);
    float3 v = normalize(data.viewPositionAlphaCutoff.xyz - worldPos);
    float facing = saturate(abs(dot(n, v)));
    return float4(color * (0.35 + 0.65 * facing), alpha);
}
