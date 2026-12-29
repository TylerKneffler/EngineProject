// Part of Object.hlsl: included in order from there, not standalone.
// Terrain surface helpers, terrain virtual texture lookup and the main
// surface shader ObjectSurfacePS.

// Share of a terrain pixel under ground cover, and the weighted mean colour of
// its layers (the ground-cover tint keeps the layer texture as brightness
// detail against this mean).
void TerrainCoverShare(ObjectData objectData, float weights[6], float weightSum,
    out float cover, out float3 layerMean)
{
    const uint coverMask = (uint)objectData.groundCoverRange.z;
    cover = 0.0;
    layerMean = 0.0;
    [unroll] for (uint layer = 0u; layer < 6u; ++layer)
    {
        if (coverMask & (1u << layer)) cover += weights[layer];
        layerMean += objectData.terrainMacroColors[layer].rgb * weights[layer];
    }
    cover = saturate(cover / max(weightSum, 1e-5));
    layerMean /= max(weightSum, 1e-5);
}

// terrainLayerParams[layer] (SceneRendererDrawPreparation): x holds the
// layer's roughness and normal scale as two halves, y its lush tint (RGB8,
// bit 24 set, bits 25-26 a scale exponent: x1, x2 or x4 so dark layers can
// turn lighter; Material::PackTerrainLushTint), z height blend, w uv scale.
// Bit 27 of y: the layer tiles regularly (Material::terrainRegularTiling:
// paving flags, tiles), on the world's axes, without the hex tiling, the
// per-position offset and the turned second sample that hide other layers'
// repeats, so its joints run straight.
bool TerrainLayerRegular(ObjectData objectData, uint layer)
{
    return (asuint(objectData.terrainLayerParams[layer].y) & (1u << 27)) != 0u;
}
float TerrainLayerRoughness(ObjectData objectData, uint layer)
{
    return f16tof32(asuint(objectData.terrainLayerParams[layer].x) & 0xffffu);
}
float TerrainLayerNormalScale(ObjectData objectData, uint layer)
{
    return f16tof32(asuint(objectData.terrainLayerParams[layer].x) >> 16);
}
// The tint full lushness gives a pixel: its layers' tints by their weights
// (Material::lushTint, lushStrength). A layer without one takes the default;
// the macro colour map (TerrainManagerArchiveMap.cpp MacroGroundColor) mixes
// the same values, so near and far ground match.
float3 TerrainLushTint(ObjectData objectData, float weights[6])
{
    float3 tint = 0.0;
    float total = 0.0;
    [unroll] for (uint layer = 0u; layer < 6u; ++layer)
    {
        const uint packed = asuint(objectData.terrainLayerParams[layer].y);
        const float3 own = (packed & (1u << 24)) != 0u
            ? float3(packed & 255u, (packed >> 8) & 255u, (packed >> 16) & 255u) / 255.0
                * float(1u << ((packed >> 25) & 3u))
            : float3(184.0, 235.0, 140.0) / 255.0;
        tint += own * weights[layer];
        total += weights[layer];
    }
    return total > 1e-5 ? tint / total : float3(184.0, 235.0, 140.0) / 255.0;
}

#ifdef TERRAIN_VIRTUAL_TEXTURE
// The terrain virtual texture at a ground point (TerrainVirtualTexture.cpp):
// level by the pixel's footprint, never finer than the level whose window
// (centred on the camera, kept within 1/8 of its extent of it) holds the
// point; the two nearest levels blended. False where no level holds it or a
// texel was never filled.
bool SampleTerrainVirtualTexture(ObjectData objectData, float3 worldPos,
    out float4 albedo, out float4 normalRough, out float4 mean)
{
    albedo = 0.0; normalRough = 0.0; mean = 0.0;
    const float texel0 = objectData.terrainTrailReserved.x;
    const float levels = objectData.terrainTrailReserved.y;
    const float texels = objectData.terrainTrailReserved.z;
    const float2 dx = ddx(worldPos.xz), dy = ddy(worldPos.xz);
    // Geometric mean of the footprint's axes: the long axis alone blurs
    // ground seen at a grazing angle, the short one aliases.
    const float footprint = sqrt(max(length(dx) * length(dy), 1e-12));
    float level = max(log2(max(footprint / texel0, 1e-6)), 0.0);
    const float2 offset = abs(worldPos.xz - objectData.viewPositionAlphaCutoff.xz);
    const float reach = max(offset.x, offset.y) / (texel0 * texels * 0.375);
    level = max(level, ceil(log2(max(reach, 1.0))));
    [branch] if (level > levels - 1.0) return false;
    const float level0 = floor(level);
    const float level1 = min(level0 + 1.0, levels - 1.0);
    const float blend = level - level0;
    const float extent0 = texel0 * texels * exp2(level0);
    const float extent1 = texel0 * texels * exp2(level1);
    const float3 c0 = float3(worldPos.xz / extent0, level0);
    const float3 c1 = float3(worldPos.xz / extent1, level1);
    float4 a = terrainVtAlbedo.SampleLevel(materialSampler, c0, 0.0);
    float4 n = terrainVtNormal.SampleLevel(materialSampler, c0, 0.0);
    float4 m = terrainVtMean.SampleLevel(materialSampler, c0, 0.0);
    [branch] if (blend > 0.001)
    {
        a = lerp(a, terrainVtAlbedo.SampleLevel(materialSampler, c1, 0.0), blend);
        n = lerp(n, terrainVtNormal.SampleLevel(materialSampler, c1, 0.0), blend);
        m = lerp(m, terrainVtMean.SampleLevel(materialSampler, c1, 0.0), blend);
    }
    // Unfilled texels (cleared to 0) or a bilinear tap across a hole.
    [branch] if (m.a < 0.999) return false;
    albedo = a; normalRough = n; mean = m;
    return true;
}
#endif

// The object surface shader. PSMain below is its entry point; material
// shaders that wrap this file call it through their renamed PSMain.
float4 ObjectSurfacePS(
    float4 pos : SV_POSITION,
    float3 worldPos : TEXCOORD2,
    float3 normal : NORMAL,
    float2 uv : TEXCOORD,
    float2 uv1 : TEXCOORD1,
    float4 vertexColor : COLOR,
    float4 tangent : TANGENT,
    float4 uvChannels0 : TEXCOORD3,
    float4 uvChannels1 : TEXCOORD4,
    float4 uvChannels2 : TEXCOORD5,
    float4 uvChannels3 : TEXCOORD6,
    float4 uvChannels4 : TEXCOORD7,
    nointerpolation uint objectIndex : TEXCOORD11,
    bool frontFace : SV_IsFrontFace) : SV_TARGET
{
    g_triangleObject = (draw.drawFlags & 0x13080000u) != 0u ? objectIndex : draw.objectIndex;
    ObjectData objectData = objects[g_triangleObject];
    // Terrain level debug view (ENGINE_TERRAIN_LEVEL_DEBUG=1): volume chunk
    // levels 0-3 a grey ramp, dark to light (the Levels render mode colours
    // instanced LODs blue, red, green: terrain stays apart from the trees,
    // and a chunk cross-fade reads as the grey between its two levels);
    // distant nodes by size, light to dark blue; cell height meshes (9)
    // mid grey. Shaded only by the normal.
    // ENGINE_TERRAIN_LEVEL_DEBUG=3's distance frames (40 + level): metres to
    // the camera / 2000 in red (monotonic through the tonemap, so equal
    // distances read equal).
    [branch] if (objectData.terrainTrailReserved.w >= 39.5)
        return float4(distance(worldPos, objectData.viewPositionAlphaCutoff.xyz) / 2000.0, 0.0, 0.0, 1.0);
    [branch] if (objectData.terrainTrailReserved.w >= 19.5)
    {
        const int level = (int)round(objectData.terrainTrailReserved.w - 20.0);
        float3 color = level == 9 ? float3(0.6, 0.6, 0.6)
            : level >= 0 && level <= 3 ? float3(0.2, 0.2, 0.2) + 0.25 * level
            : lerp(float3(0.5, 0.9, 1.0), float3(0.05, 0.1, 0.6), saturate((level - 10) / 6.0));
        color *= 0.55 + 0.45 * saturate(normalize(normal).y);
        return float4(color, 1.0);
    }
    // Derivatives before any clip() below (the coverage hash ignores parallax
    // offsets: it needs a stable surface anchor, not the exact texel).
    const float3 facet = SurfaceFacet(worldPos);
    g_softShadowPixel = float3(pos.xy, objectData.skinParams.z);
    g_softShadowFacet = facet;
    const float2 maskUv = SelectMaterialUv(objectData.textureUvSets0.x,
        uv, uv1, uvChannels0, uvChannels1, uvChannels2,
        uvChannels3, uvChannels4);
    const float2 maskUvDx = ddx(maskUv), maskUvDy = ddy(maskUv);
    g_impostorBorder = ImpostorBorder(objectData, uvChannels0, uvChannels3);
    if (!g_terrainVirtualTextureFill) ApplyGeometryFade(objectData, worldPos, pos.xy);
    [branch] if (g_impostorBorder) return float4(0.0, 0.1, 1.0, 1.0);
    ApplyAlphaLod(objectData, worldPos);
    float textureBias = TextureLodBias(objectData, worldPos);
    uint flags = (uint)objectData.materialParams.w;
    float materialDetail = objectData.textureLodParams.w > 1.5
        ? 1.0 - TextureLodBlend(objectData, worldPos) : 1.0;
    // Glass (Material::glassFresnel: a negative reflection strength) stays glass however far.
    const bool glassFresnel = objectData.environmentParams.w < 0.0;
    objectData.environmentParams.w *= materialDetail;

    // Material::vertexAlphaMasksTextures (flag 1024): vertex alpha is how much
    // of the textures a surface shows (kit wall bodies 1, trims 0), not opacity.
    const bool alphaMasksTextures = (flags & 1056u) == 1024u;   // not impostors (1024 + 32)
    const float textureMask = alphaMasksTextures ? saturate(vertexColor.a) : 1.0;
    float4 base = objectData.baseColor * ((flags & 4096u) ? float4(1, 1, 1, 1) :
        (alphaMasksTextures ? float4(vertexColor.rgb, 1.0) : vertexColor));
    const float edgeFade = CardEdgeFade(objectData, worldPos, facet);
    base.a *= edgeFade;
    // Alpha-tested surfaces fall through to keep their cutout silhouettes.
    if (IsPerformanceHeatDraw(objectData) && !(flags & 32u))
    {
        // The Detail view also rates the base color texture (the mask UV set
        // is the base color set unless a material splits them).
        [branch] if (IsDetailHeatDraw(objectData) && (flags & 1u))
            SampleObjectBaseColor(objectData, maskUv, 0.0, 1.0, 0.0);
        return PerformanceHeatColor(objectData, worldPos, normal, frontFace, base.a);
    }
    if (!g_noTerrain && (flags & 32768u))
    {
        // The ruler repeats every 100 metres in world space. Cell borders use
        // the manager's real dimensions, so LODs and distant tiles line up.
        float3 gridColor = baseColorMap.Sample(materialSampler,
            worldPos.xz / 100.0).rgb;
        float2 span = max(objectData.textureUvSets1.xy, 0.001);
        float2 cellMetres = abs(frac(worldPos.xz / span + 0.5) - 0.5) * span;
        float2 borderWidth = max(fwidth(worldPos.xz), 0.2);
        float border = 1.0 - saturate(min(cellMetres.x / borderWidth.x,
            cellMetres.y / borderWidth.y));
        gridColor = lerp(gridColor, float3(1.0, 0.66, 0.15), border);
        return float4(gridColor, 1.0);
    }
    // Distant tiles are lit in the vertex shader unless a long-range shadow
    // map is bound: then the sun term is applied here, shadowed per pixel.
    // Without the map, one far-cascade shadow tap removes the sun's share
    // (vertex alpha) where hills and forests shade them. Their unlit material
    // has no other texture or per-pixel lighting work.
    if (!g_noTerrain && (flags & 16384u))
    {
        float distantOcclusion = 1.0;   // the layers' material occlusion (ApplyDistantLayerDetail)
        const bool macroMap = objectData.terrainMacroParams.z > 0.5;
        const bool sunMap = objectData.terrainSunShadow.z > 0.0;
        float3 surfaceNormal = normalize(normal);
        // Macro color map: its albedo replaces the far palette's vertex
        // color, and its 16 m normals the tiles' 128 m triangle normals, so
        // distant ranges shade with ridges and gullies instead of facets.
        [branch] if (macroMap)
        {
            const float3 positionDx = ddx(worldPos), positionDy = ddy(worldPos);
            const float4 macro = SampleTerrainMacroColor(objectData, worldPos,
                positionDx, positionDy);
            // The macro color is the ground; its alpha the forest cover,
            // splatted from the real tree placements (TerrainManagerArchiveMap). The
            // painted canopy (colour and relief) shows only where the real
            // trees stop drawing (TerrainManager::farCanopyDistance, z),
            // fading in over its last 10 %. Nearer, the real trees are the
            // only cover (fair visibility, 2026-11-24).
            const float canopyEnd = objectData.terrainMacroParams.z;
            const float canopyCover = macro.a * smoothstep(canopyEnd * 0.9, canopyEnd,
                distance(worldPos, objectData.viewPositionAlphaCutoff.xyz));
            // w: 0 = no normal map, else 1 + canopy relief strength.
            if (objectData.terrainMacroParams.w > 0.5)
                surfaceNormal = SampleTerrainMacroNormal(objectData, worldPos,
                    positionDx, positionDy);
            // The near cells' materials as detail on the ground (not the
            // painted canopy): albedo and normal from the inferred layers.
            float3 ground = macro.rgb;
            // Distant paint (TerrainManager::distantPaint, flag 524288 here,
            // the baked paint in the paint slot on the macro map's samples):
            // the loaded cells' material at 16 m. Their layers' measured
            // colours by the paint weights, the steep layer from the slope,
            // lushness and ground cover as there, instead of a colour averaged
            // into the map and layers guessed from it (user, 2026-11-29: near
            // and far ground looked like two materials).
            const bool distantPaint = (flags & 524288u) != 0u;
            float paintWeights[6] = {0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
            float paintSum = 0.0;
            [branch] if (distantPaint)
            {
                const float2 paintScale = objectData.terrainMacroMap.zw;
                const float2 paintUv = TerrainMacroUv(objectData, worldPos);
                const float4 paintA = terrainPaint.SampleGrad(materialSampler, float3(paintUv, 0.0),
                    positionDx.xz * paintScale, positionDy.xz * paintScale);
                const float4 paintB = terrainPaint.SampleGrad(materialSampler, float3(paintUv, 1.0),
                    positionDx.xz * paintScale, positionDy.xz * paintScale);
                paintWeights[0] = paintA.x; paintWeights[1] = paintA.y;
                paintWeights[2] = paintA.z; paintWeights[3] = paintA.w;
                paintWeights[4] = paintB.x; paintWeights[5] = paintB.y;
                float3 painted = 0.0;
                [unroll] for (uint layer = 0u; layer < 6u; ++layer)
                    painted += objectData.terrainMacroColors[layer].rgb * paintWeights[layer];
                // The layer textures as the loaded cells sample them at this
                // distance (SampleTerrainLayer, top projection): each layer
                // at its own tiling, half blended with itself at 0.37 of the
                // scale turned 37 degrees (dual scale), the two strongest
                // layers by the paint; then the strongest layer's 16x and
                // 64x variation (the cells' macroFade). Layer means times a
                // ratio from a quarter-scale sample left a band of darker
                // sand and gravel past the cells' edge and a larger pattern
                // (user, 2026-11-29: blend like the grass). Distant tiles
                // mark their bound layer arrays with 4194304.
                [branch] if ((flags & 4194304u) != 0u)
                {
                    uint first = 0u, second = 0u;
                    float w1 = 0.0, w2 = 0.0;
                    [unroll] for (uint layer = 0u; layer < 6u; ++layer)
                    {
                        if ((objectData.terrainMapMasks.w & (1u << layer)) == 0u) continue;
                        const float w = paintWeights[layer];
                        if (w > w1) { w2 = w1; second = first; w1 = w; first = layer; }
                        else if (w > w2) { w2 = w; second = layer; }
                    }
                    [branch] if (w1 > 0.0)
                    {
                        const float repeats = objectData.textureUvSets1.x > 0.0
                            ? objectData.textureUvSets1.z / objectData.textureUvSets1.x : 0.5;
                        const float2x2 turn = float2x2(0.7986, -0.6018, 0.6018, 0.7986);
                        const float2 uv = worldPos.xz, uvDx = positionDx.xz, uvDy = positionDy.xz;
                        float3 textured = 0.0;
                        [unroll] for (uint k = 0u; k < 2u; ++k)
                        {
                            const uint layer = k == 0u ? first : second;
                            const float w = k == 0u ? w1 : w2;
                            [branch] if (w > 0.0)
                            {
                                const float layerScale = objectData.terrainLayerParams[layer].w > 0.0
                                    ? objectData.terrainLayerParams[layer].w : 1.0;
                                const float scale = repeats * layerScale;
                                const float3 one = terrainAlbedoHeight.SampleGrad(materialSampler,
                                    float3(uv * scale, (float)layer), uvDx * scale, uvDy * scale).rgb;
                                const float scale2 = 0.37 * scale;
                                const float3 two = terrainAlbedoHeight.SampleGrad(materialSampler,
                                    float3(mul(turn, uv) * scale2 + float2(0.31, 0.67), (float)layer),
                                    mul(turn, uvDx) * scale2, mul(turn, uvDy) * scale2).rgb;
                                // Regular layers keep their straight joints (no turned sample).
                                textured += (TerrainLayerRegular(objectData, layer) ? one : lerp(one, two, 0.5)) * w;
                            }
                        }
                        // The other layers' share at their means; the whole
                        // paint sums to paintSum.
                        float rest = 0.0;
                        float3 restColor = 0.0;
                        [unroll] for (uint layer = 0u; layer < 6u; ++layer)
                            if (layer != first && !(layer == second && w2 > 0.0))
                            {
                                rest += paintWeights[layer];
                                restColor += objectData.terrainMacroColors[layer].rgb * paintWeights[layer];
                            }
                        painted = textured + restColor;
                        // The strongest layer's large-scale variation.
                        const float3 luma = float3(0.2126, 0.7152, 0.0722);
                        const float meanLuma = max(dot(objectData.terrainMacroColors[first].rgb, luma), 0.02);
                        const float scale1 = repeats / 16.0, scale2 = repeats / 64.0;
                        const float macro1 = dot(terrainAlbedoHeight.SampleGrad(materialSampler,
                            float3(float2(uv.y, -uv.x) * scale1, (float)first),
                            float2(uvDx.y, -uvDx.x) * scale1, float2(uvDy.y, -uvDy.x) * scale1).rgb, luma) / meanLuma;
                        const float macro2 = dot(terrainAlbedoHeight.SampleGrad(materialSampler,
                            float3(-uv * scale2 + 0.37, (float)first), -uvDx * scale2, -uvDy * scale2).rgb, luma) / meanLuma;
                        painted *= clamp(lerp(1.0, macro1, 0.6) * lerp(1.0, macro2, 0.5), 0.5, 1.8);
                    }
                }
                // Lush valley floors, as the loaded cells tint them.
                painted *= lerp(float3(1.0, 1.0, 1.0), TerrainLushTint(objectData, paintWeights),
                    saturate(paintB.z));
                // Steep faces: the loaded cells draw them as the scanned rock
                // (triplanar rock), not a paint layer; the macro colour
                // carries that rock's colour there (MacroGroundColor's steep
                // band), so the steep share takes it from the map. The steep
                // layer's weight stands in for the rock in the detail and
                // ground cover below.
                float steepShare = 0.0;
                [branch] if (objectData.terrainSteep.w > 0.5)
                {
                    const float t = saturate((1.0 - surfaceNormal.y - objectData.terrainSteep.x) /
                        max(objectData.terrainSteep.y - objectData.terrainSteep.x, 0.001));
                    steepShare = t * t * (3.0 - 2.0 * t);
                    const uint steepLayer = (uint)objectData.terrainSteep.z;
                    [unroll] for (uint layer = 0u; layer < 6u; ++layer)
                        paintWeights[layer] = paintWeights[layer] * (1.0 - steepShare) +
                            (layer == steepLayer ? steepShare : 0.0);
                }
                [unroll] for (uint layer = 0u; layer < 6u; ++layer) paintSum += paintWeights[layer];
                // The scanned rock itself where bound (slice + 1 and tint in
                // terrainTrailOffset.z, repeats per metre in w): the near
                // cells' triplanar rock, here from the side the face looks
                // to (the top on gentle slopes); mips give its distant colour.
                float3 steepColor = macro.rgb;
                const uint rockPacked = asuint(objectData.terrainTrailOffset.z);
                [branch] if ((rockPacked & 255u) != 0u && steepShare > 0.0)
                {
                    const float rockSlice = (float)((rockPacked & 255u) - 1u);
                    const float3 rockTint = float3((rockPacked >> 8) & 255u, (rockPacked >> 16) & 255u,
                        (rockPacked >> 24) & 255u) / 255.0 * 2.0;
                    const float repeats = objectData.terrainTrailOffset.w;
                    const bool alongX = abs(surfaceNormal.x) > abs(surfaceNormal.z);
                    const bool top = surfaceNormal.y > 0.8;
                    const float2 rockUv = top ? worldPos.xz : (alongX ? worldPos.zy : worldPos.xy);
                    const float2 rockDx = top ? positionDx.xz : (alongX ? positionDx.zy : positionDx.xy);
                    const float2 rockDy = top ? positionDy.xz : (alongX ? positionDy.zy : positionDy.xy);
                    steepColor = terrainAlbedoHeight.SampleGrad(materialSampler, float3(rockUv * repeats, rockSlice),
                        rockDx * repeats, rockDy * repeats).rgb * rockTint;
                }
                ground = lerp(painted, steepColor, steepShare);
            }
            [branch] if ((flags & 4194304u) != 0u)
                ApplyDistantLayerDetail(objectData, worldPos, positionDx, positionDy,
                    ground, surfaceNormal, distantOcclusion, distantPaint,
                    float4(paintWeights[0], paintWeights[1], paintWeights[2], paintWeights[3]),
                    float2(paintWeights[4], paintWeights[5]));
            // Grass to the horizon (G1-G2): where the macro map says grass
            // grows, the ground takes the cover colour (the blades' mean, with
            // their dry/lush patches) and the wind's gust fronts as sheen, as
            // the loaded cells do past their blades.
            // With the paint: the cover share and blend of the loaded cells
            // past their blades (their ground-cover block, beyond = 1).
            [branch] if (distantPaint && objectData.groundCoverColor.w > 0.0 && paintSum > 0.00001)
            {
                float coverShare;
                float3 layerMean;
                TerrainCoverShare(objectData, paintWeights, paintSum, coverShare, layerMean);
                coverShare *= 1.0 - canopyCover;
                g_fieldShare = coverShare * objectData.groundCoverColor.w;
                [branch] if (coverShare > 0.0)
                {
                    const float3 luma = float3(0.2126, 0.7152, 0.0722);
                    const float detail = clamp(dot(ground, luma) /
                        max(dot(layerMean, luma) * paintSum, 0.002), 0.6, 1.4);
                    float3 tinted = GrassPatchVariation(objectData.groundCoverColor.rgb, worldPos) *
                        lerp(1.0, detail, 0.5);
                    tinted *= GrassGroundShells(worldPos,
                        normalize(objectData.viewPositionAlphaCutoff.xyz - worldPos), surfaceNormal,
                        min(length(positionDx.xz), length(positionDy.xz)));
                    [branch] if (objectData.grassAnimation.x > 0.0)
                        tinted *= GrassGroundWind(worldPos, objectData.grassAnimation.x,
                            normalize(objectData.viewPositionAlphaCutoff.xyz - worldPos),
                            sqrt(max(length(positionDx.xz) * length(positionDy.xz), 1e-8)));
                    ground = lerp(ground, tinted * paintSum, coverShare);
                }
            }
            else if (objectData.groundCoverColor.w > 0.0 && objectData.terrainMacroParams.w > 0.5)
            {
                const float grass = SampleTerrainMacroGrass(objectData, worldPos, positionDx, positionDy) *
                    objectData.groundCoverColor.w * (1.0 - canopyCover);
                g_fieldShare = grass;
                [branch] if (grass > 0.01)
                {
                    float3 cover = GrassPatchVariation(objectData.groundCoverColor.rgb, worldPos);
                    // The tufts the loaded cells shade their cover with past the
                    // blades (GrassGroundShells): without them the distant grass
                    // was ~1.4x as bright as the near ground beside it.
                    cover *= GrassGroundShells(worldPos,
                        normalize(objectData.viewPositionAlphaCutoff.xyz - worldPos), surfaceNormal,
                        min(length(positionDx.xz), length(positionDy.xz)));
                    [branch] if (objectData.grassAnimation.x > 0.0)
                        cover *= GrassGroundWind(worldPos, objectData.grassAnimation.x,
                            normalize(objectData.viewPositionAlphaCutoff.xyz - worldPos),
                            sqrt(max(length(positionDx.xz) * length(positionDy.xz), 1e-8)));
                    ground = lerp(ground, cover, grass);
                }
            }
            base.rgb = objectData.baseColor.rgb * lerp(ground, TerrainCanopyColor, canopyCover);
            [branch] if (objectData.terrainMacroParams.w > 0.5)
                base.rgb *= ApplyDistantCanopy(surfaceNormal, worldPos,
                    max(length(positionDx), length(positionDy)), canopyCover,
                    objectData.terrainMacroParams.w - 1.0);
        }
        // The ground overlay at the far tiles' own resolution. Only where the
        // tile is lit per pixel (base is albedo there; otherwise VSMain baked
        // the light in).
        [branch] if (objectData.terrainTrailKeys.w != 0u && (sunMap || macroMap))
            GroundOverlayFar(objectData, worldPos, surfaceNormal, base.rgb);
        // Lit per pixel whenever a map is bound (VSMain leaves the light out).
        [branch] if (sunMap || macroMap)
        {
            const float sunFacing = FieldSunFacing(surfaceNormal,
                objectData.bakedLightDirection.xyz, g_fieldShare);
            float shadow = sunMap ? TerrainLongRangeShadow(objectData, worldPos) : 1.0;
            // The realtime cascades too (trees, nearby ground), as the loaded
            // cells take them (one shading path, todo.md "Unified terrain LOD"
            // Phase 4): beside the loaded cells the distant side was sunlit
            // where the near side lay in the forest's shadow, ~10 % lighter.
            // The cascades fade out at their range on their own.
            [branch] if (sunFacing > 0.0 && objectData.bakedDirectional.w > 0.5 &&
                objectData.shadowParams.z > 0.5)
            {
                SceneLightData sun = sceneLights[
                    (uint)objectData.bakedDirectional.w - 1u];
                shadow *= EvaluateDirectionalShadow(objectData, sun, worldPos,
                    surfaceNormal, objectData.bakedLightDirection.xyz, 0);
            }
            shadow *= SunCookie(objectData, worldPos);
            // No canopy sky term here (the loaded cells' CanopySkyVisibility):
            // on a distant tile its shadow-map taps 2.5 m above a coarse,
            // averaged surface fell below the real ground and inside the
            // terrain's own shadow, so large dark patches came and went
            // (user, 2026-11-28). The boundary colour it narrowed is left to
            // the unified shading (todo.md "Unified terrain LOD", Phase 1).
            base.rgb *= TerrainSkyAmbient(objectData, surfaceNormal) * ScreenAmbientOcclusion(worldPos) * distantOcclusion +
                ScreenIndirectLight(worldPos) * distantOcclusion +
                objectData.bakedDirectional.rgb * (sunFacing * shadow * 0.31830988618);
            return float4(base.rgb + objectData.emissiveOcclusion.rgb, base.a);
        }
        float shadow = 1.0;
        [branch] if (objectData.bakedDirectional.w > 0.5 &&
            objectData.shadowParams.z > 0.5 && vertexColor.a > 0.0)
        {
            SceneLightData sun = sceneLights[
                (uint)objectData.bakedDirectional.w - 1u];
            shadow = EvaluateDirectionalShadow(objectData, sun, worldPos,
                normalize(normal), objectData.bakedLightDirection.xyz, 0);
        }
        shadow *= SunCookie(objectData, worldPos);
        const float sunShare = saturate(vertexColor.a);
        return float4(base.rgb * (1.0 - sunShare * (1.0 - shadow)) +
            objectData.emissiveOcclusion.rgb, 1.0);
    }
    // Height-field triangles and normals consistently face the top surface.
    float3 terrainNormalForLighting = normalize(normal);
    float terrainRoughness = 1.0;
    float terrainOcclusion = 1.0;
    // Relief self-shadow toward the first directional light (normally the
    // sun), resolved here so the lighting loops carry one float.
    float terrainReliefShadow = 1.0;
    uint terrainReliefLight = 0xffffffffu;
    // How much of the pixel is triplanar rock (below).
    float terrainRockShare = 0.0;
    // Where the view ray meets the relief, in metres along the surface.
    float3 reliefOffset = 0.0;
    // Authored terrain stores six painted weights in the spare UV channels.
    // Vertex color carries the contribution of layers without a texture.
    if (!g_noTerrain && (flags & 2048u))
    {
        // Texture repeats per metre. Runtime cells map world X/Z; without a
        // known span the terrain's own 0..1 UV is tiled.
        const bool worldMapped = objectData.textureUvSets1.x > 0.0;
        const float repeatsPerMetre = worldMapped
            ? objectData.textureUvSets1.z / objectData.textureUvSets1.x : 0.0;
        const float uvTiling = max(1.0, objectData.textureUvSets1.z);
        // Gradients for every projection, taken before any per-pixel branch.
        // The texture-LOD bias becomes a gradient scale for SampleGrad.
        const float gradientScale = exp2(textureBias);
        const float3 worldDx = ddx(worldPos) * gradientScale;
        const float3 worldDy = ddy(worldPos) * gradientScale;
        float2 terrainUv = worldMapped ? worldPos.xz * repeatsPerMetre : uv * uvTiling;
        const float2 terrainDx = worldMapped ? worldDx.xz * repeatsPerMetre
            : ddx(uv) * uvTiling * gradientScale;
        const float2 terrainDy = worldMapped ? worldDy.xz * repeatsPerMetre
            : ddy(uv) * uvTiling * gradientScale;
        const float2 terrainVariation = TerrainTextureOffset(worldPos.xz);
        const float nearDistance = distance(worldPos,
            objectData.viewPositionAlphaCutoff.xyz);
        const bool hexTiling = (flags & 65536u) != 0u;
        if (!hexTiling) terrainUv += terrainVariation * 0.9;
        // Measured lowest-mip colors supply inexpensive macro appearance.
        // From 300 m (512 before 2026-11-24: 40-500 m of plain tiling
        // showed its repeats), fully at 1.5 km.
        const float macroBlend = (flags & 131072u)
            ? smoothstep(300.0, 1500.0, nearDistance) : 0.0;
        // Share of triplanar rock (VolumeTerrain's steep faces, shaded below).
        const float rockBlend = (flags & 262144u) && macroBlend < 0.999 && uvChannels4.z < -0.5
            ? saturate(uvChannels4.w) : 0.0;
        // Terrain virtual texture: flat-enough ground (not the biplanar side
        // projections, not triplanar rock) takes the material blended once
        // into the clipmap instead of blending the layers here.
        bool terrainVtUsed = false;
        float terrainVtCover = 0.0;
        float3 terrainVtMean = 0.0;
#ifdef TERRAIN_VIRTUAL_TEXTURE
        [branch] if (!g_terrainVirtualTextureFill && objectData.terrainTrailReserved.w > 0.5 &&
            objectData.terrainTrailReserved.w < 9.5 &&
            worldMapped && (uvChannels4.z > -0.5 || uvChannels4.w < 0.002) && macroBlend < 0.999 && abs(normalize(normal).y) >= 0.80)
        {
            float4 vtAlbedo, vtNormal, vtMean;
            [branch] if (SampleTerrainVirtualTexture(objectData, worldPos, vtAlbedo, vtNormal, vtMean))
            {
                terrainVtUsed = true;
                base.rgb = vtAlbedo.rgb;
                terrainVtCover = vtAlbedo.a;
                terrainVtMean = vtMean.rgb;
                const float2 nxz = vtNormal.xy * 2.0 - 1.0;
                terrainNormalForLighting = normalize(float3(nxz.x,
                    sqrt(saturate(1.0 - dot(nxz, nxz))), nxz.y));
                terrainRoughness = clamp(vtNormal.z, 0.045, 1.0);
                terrainOcclusion = vtNormal.w;
                // Debug (ENGINE_TERRAIN_VT_DEBUG=1): tint the pixels it served.
                // Debug 2: the cached normal X/Z (red/green, 0.5 = flat) and occlusion (blue).
                if (objectData.terrainTrailReserved.w > 2.5)
                {
                    const float2 tilt = vtNormal.xy * 2.0 - 1.0;
                    return dot(tilt, tilt) > 0.5 ? float4(0.2, 0.0, 0.0, 1.0) : float4(0.0, 0.2, 0.0, 1.0);
                }
                if (objectData.terrainTrailReserved.w > 1.5) base.rgb = lerp(base.rgb, float3(1.0, 0.0, 1.0), 0.5);
            }
            else if (objectData.terrainTrailReserved.w > 1.5)
                g_terrainVtDebugMiss = true;
        }
        const bool terrainVtDebugIneligible = !g_terrainVirtualTextureFill &&
            objectData.terrainTrailReserved.w > 1.5 && !terrainVtUsed && !g_terrainVtDebugMiss;
#else
        const bool terrainVtDebugIneligible = false;
#endif
        float weights[6] = {uvChannels2.x, uvChannels2.y,
            uvChannels2.z, uvChannels2.w, uvChannels3.x, uvChannels3.y};
        // Paint map: weights at finer than vertex spacing. Its samples sit on
        // the vertex grid, so texel centres map to uv 0 and 1 exactly.
        [branch] if (!terrainVtUsed && (flags & 524288u))
        {
            uint paintWidth, paintHeight, paintSlices;
            terrainPaint.GetDimensions(paintWidth, paintHeight, paintSlices);
            const float2 paintSize = float2(paintWidth, paintHeight);
            const float2 paintUv = (saturate(uv) * (paintSize - 1.0) + 0.5) / paintSize;
            const float4 paintA = terrainPaint.Sample(materialSampler, float3(paintUv, 0.0));
            const float2 paintB = terrainPaint.Sample(materialSampler, float3(paintUv, 1.0)).rg;
            weights[0] = paintA.x; weights[1] = paintA.y;
            weights[2] = paintA.z; weights[3] = paintA.w;
            weights[4] = paintB.x; weights[5] = paintB.y;
            // A volume chunk: its vertices carried the steep layer blended
            // in (VolumeTerrain ApplyPaintWeights); the paint map does not,
            // so it is blended in here from the surface normal, as there.
            [branch] if (objectData.terrainSteep.w > 0.5)
            {
                const float4 steepParams = objectData.terrainSteep;
                const float t = saturate((1.0 - terrainNormalForLighting.y - steepParams.x) /
                    max(steepParams.y - steepParams.x, 0.001));
                const float steep = t * t * (3.0 - 2.0 * t);
                const uint steepLayer = (uint)steepParams.z;
                [unroll] for (uint layer = 0u; layer < 6u; ++layer)
                    weights[layer] = weights[layer] * (1.0 - steep) + (layer == steepLayer ? steep : 0.0);
            }
        }
        // The ground overlay: its layers take over where it runs.
        GroundOverlayHit overlay;
        overlay.share = 0.0; overlay.farColor = 0.0; overlay.paint = 0.0; overlay.paintColour = 0.0;
        [branch] if (!terrainVtUsed && objectData.terrainTrailKeys.w != 0u)
            overlay = GroundOverlayLayers(objectData, worldPos, worldDx.xz / gradientScale,
                worldDy.xz / gradientScale, weights);
        float originalWeightSum = 0.0;
        [unroll] for (uint layer = 0u; layer < 6u; ++layer)
            originalWeightSum += weights[layer];
        const uint4 masks = objectData.terrainMapMasks;

        [branch] if (terrainVtUsed)
        {
            // Blended in the virtual texture (above).
        }
        else if ((flags & 262144u) == 0u || macroBlend >= 0.999)
        {
            // Layer arrays not resident yet, or beyond detail range: the
            // measured mean color of each layer.
            float roughnessSum = 0.0;
            [unroll] for (uint layer = 0u; layer < 6u; ++layer)
            {
                // Every layer's mean colour, textured or not (a plain-colour
                // layer is its colour).
                base.rgb += objectData.terrainMacroColors[layer].rgb * weights[layer];
                roughnessSum += weights[layer] * TerrainLayerRoughness(objectData, layer);
            }
            if (originalWeightSum > 0.00001)
                terrainRoughness = clamp(roughnessSum / originalWeightSum, 0.045, 1.0);
        }
        else
        {
            // Shade the three strongest layers; weaker ones are dropped.
            uint selected[3] = {0u, 0u, 0u};
            float selectedWeight[3] = {0.0, 0.0, 0.0};
            [unroll] for (uint layer = 0u; layer < 6u; ++layer)
            {
                const float w = weights[layer];
                if (w > selectedWeight[0])
                {
                    selected[2] = selected[1]; selectedWeight[2] = selectedWeight[1];
                    selected[1] = selected[0]; selectedWeight[1] = selectedWeight[0];
                    selected[0] = layer; selectedWeight[0] = w;
                }
                else if (w > selectedWeight[1])
                {
                    selected[2] = selected[1]; selectedWeight[2] = selectedWeight[1];
                    selected[1] = layer; selectedWeight[1] = w;
                }
                else if (w > selectedWeight[2])
                {
                    selected[2] = layer; selectedWeight[2] = w;
                }
            }
            float selectedSum = 0.0;
            [unroll] for (uint k = 0u; k < 3u; ++k)
            {
                if (selectedWeight[k] < 0.01) selectedWeight[k] = 0.0;
                selectedSum += selectedWeight[k];
            }

            TerrainProjection projection;
            projection.normal = terrainNormalForLighting;
            const float3 tangentAxis = tangent.xyz - projection.normal *
                dot(projection.normal, tangent.xyz);
            projection.tangent = dot(tangentAxis, tangentAxis) > 1e-8
                ? normalize(tangentAxis) : float3(1.0, 0.0, 0.0);
            projection.bitangent = cross(projection.normal, projection.tangent) * tangent.w;
            projection.topUv = terrainUv;
            projection.variation = hexTiling ? float2(0.0, 0.0) : terrainVariation * 0.9;
            projection.topDx = terrainDx;
            projection.topDy = terrainDy;
            // Slope-gated biplanar mapping: faces steeper than ~37 degrees
            // fade to world-aligned side projections, which do not stretch.
            // The projection follows the triangle where it leans far from
            // its smoothed normal (sharp facets, overhangs)
            // and faces pointing down take the top projection; a side
            // projection chosen by the smoothed normal smeared their texture
            // into vertical streaks. Height-field triangles stay close to
            // their normals, so they keep the smooth selection.
            float3 n = projection.normal;
            [flatten] if (dot(facet, facet) > 1e-12)
            {
                float3 faceNormal = normalize(facet);
                if (dot(faceNormal, n) < 0.0) faceNormal = -faceNormal;
                const float facetShare = saturate((0.94 - dot(faceNormal, n)) * 5.0);
                n = normalize(lerp(n, faceNormal, facetShare));
            }
            const float sideAmount = worldMapped
                ? saturate((0.80 - abs(n.y)) / 0.15) : 0.0;
            const float xShare = saturate((abs(n.x) - abs(n.z)) * 4.0 + 0.5);
            projection.weights = float3(1.0 - sideAmount,
                sideAmount * xShare, sideAmount * (1.0 - xShare));
            const float signX = n.x >= 0.0 ? 1.0 : -1.0;
            const float signZ = n.z >= 0.0 ? 1.0 : -1.0;
            projection.sideXUv = float2(worldPos.z * signX, worldPos.y) * repeatsPerMetre;
            projection.sideXDx = float2(worldDx.z * signX, worldDx.y) * repeatsPerMetre;
            projection.sideXDy = float2(worldDy.z * signX, worldDy.y) * repeatsPerMetre;
            projection.sideZUv = float2(-worldPos.x * signZ, worldPos.y) * repeatsPerMetre;
            projection.sideZDx = float2(-worldDx.x * signZ, worldDx.y) * repeatsPerMetre;
            projection.sideZDy = float2(-worldDy.x * signZ, worldDy.y) * repeatsPerMetre;
            // Hex-tiling near; one sample per map beyond 40 m.
            projection.hexAmount = hexTiling
                ? 1.0 - smoothstep(24.0, 40.0, nearDistance) : 0.0;
            // Dual-scale albedo where the hex tiling ends, until the macro
            // color takes over.
            projection.dualScale = smoothstep(28.0, 60.0, nearDistance) * (1.0 - macroBlend);

            // Relief near the camera (TerrainManager::reliefMapping): the height
            // maps marched as depth, on the ground, on cliffs and on the
            // triplanar rock. parallaxParams, unused by terrain otherwise: x
            // strength, y distance (m), z most steps, w the rock's height
            // scale (below 1: it reads as no parallax flags). View-dependent,
            // so never baked into the virtual texture.
            const float reliefDistance = objectData.parallaxParams.y;
            [branch] if ((flags & 1048576u) && !g_terrainVirtualTextureFill && worldMapped &&
                materialDetail > 0.0 && nearDistance < reliefDistance)
            {
                const float strength = objectData.parallaxParams.x * materialDetail *
                    (1.0 - smoothstep(reliefDistance * 0.6, reliefDistance, nearDistance));
                // Where ground turns into rock the relief flattens, so the
                // change from one height map to the other does not show.
                const bool onRock = rockBlend > 0.5;
                const float share = abs(rockBlend * 2.0 - 1.0);
                ReliefField relief = (ReliefField)0;
                relief.position = worldPos;
                relief.positionDx = worldDx;
                relief.positionDy = worldDy;
                relief.normal = projection.normal;
                if (onRock)
                {
                    // Projections as the rock's own sampling below.
                    const float scale = max(uvChannels4.x, 1e-4);
                    relief.weights = pow(abs(projection.normal), 4.0).yxz;
                    relief.sideSigns = 1.0;
                    relief.layers[0].slice = -uvChannels4.z - 1.0;
                    relief.layers[0].repeats = scale;
                    relief.layers[0].depth = objectData.parallaxParams.w / scale * strength * share;
                }
                else
                {
                    relief.weights = projection.weights;
                    relief.sideSigns = float2(signX, -signZ);
                    [unroll] for (uint k = 0u; k < 2u; ++k)
                    {
                        const uint layer = selected[k];
                        const float4 params = objectData.terrainLayerParams[layer];
                        relief.layers[k].slice = (float)layer;
                        relief.layers[k].repeats = (params.w > 0.0 ? params.w : 1.0) * repeatsPerMetre;
                        relief.layers[k].depth = objectData.terrainMacroColors[layer].w /
                            relief.layers[k].repeats * strength * share;
                        relief.layers[k].weight = selectedWeight[k] /
                            max(selectedWeight[0] + selectedWeight[1], 1e-6);
                        relief.layers[k].blend = (masks.z & (1u << layer)) ? params.z : 0.0;
                        relief.layers[k].hex = projection.hexAmount >= 0.5 &&
                            !TerrainLayerRegular(objectData, layer);
                    }
                    relief.second = relief.layers[1].weight > 0.05;
                }
                relief.weights *= step(0.05, relief.weights / max(dot(relief.weights, 1.0), 1e-6));
                relief.weights /= max(dot(relief.weights, 1.0), 1e-6);
                ReliefMeasure(relief);
                [branch] if (relief.top + relief.bottom > 1e-4)
                {
                    float hitHeight, lookups;
                    reliefOffset = ReliefMarch(relief,
                        normalize(objectData.viewPositionAlphaCutoff.xyz - worldPos),
                        objectData.parallaxParams.z, hitHeight, lookups);
                    projection.topUv += reliefOffset.xz * repeatsPerMetre;
                    projection.sideXUv += ReliefSideX(relief, reliefOffset) *
                        (onRock ? float2(signX, 1.0) : 1.0) * repeatsPerMetre;
                    projection.sideZUv += ReliefSideZ(relief, reliefOffset) *
                        (onRock ? float2(-signZ, 1.0) : 1.0) * repeatsPerMetre;
                    // Relief shadows are their own, costlier quality tier.
                    const float shadowShare = (flags & 2097152u)
                        ? 1.0 - smoothstep(reliefDistance * 0.5, reliefDistance * 0.8, nearDistance) : 0.0;
                    [branch] if (shadowShare > 0.0)
                    {
                        float3 reliefLight = 0.0;
                        [loop] for (uint lightIndex = 0u; lightIndex < draw.lightCount; ++lightIndex)
                        {
                            const SceneLightData light = sceneLights[lightIndex];
                            if (abs(light.params.y - 1.0) >= 0.25) continue;
                            terrainReliefLight = lightIndex;
                            reliefLight = normalize(light.positionRange.xyz);
                            break;
                        }
                        [branch] if (terrainReliefLight != 0xffffffffu)
                            terrainReliefShadow = lerp(1.0, ReliefShadow(relief, reliefOffset,
                                hitHeight, reliefLight, objectData.parallaxParams.z), shadowShare);
                    }
                }
            }

            TerrainLayerSample samples[3];
            [unroll] for (uint k = 0u; k < 3u; ++k)
            {
                samples[k] = (TerrainLayerSample)0;
                samples[k].normal = projection.normal;
                samples[k].roughness = 1.0;
                samples[k].occlusion = 1.0;
                [branch] if (selectedWeight[k] > 0.0)
                {
                    const uint layer = selected[k];
                    const float4 params = objectData.terrainLayerParams[layer];
                    const bool sampleNormal = materialDetail > 0.0 &&
                        ((masks.x | masks.y) & (1u << layer)) != 0u;
                    // Regular layers (paving): straight joints on the world's axes.
                    TerrainProjection layerProjection = projection;
                    [branch] if (TerrainLayerRegular(objectData, layer))
                    {
                        layerProjection.topUv -= projection.variation;
                        layerProjection.hexAmount = 0.0;
                        layerProjection.dualScale = 0.0;
                    }
                    samples[k] = SampleTerrainLayer(layerProjection, layer,
                        params.w > 0.0 ? params.w : 1.0, sampleNormal,
                        TerrainLayerNormalScale(objectData, layer) * materialDetail);
                }
            }

            // Height-lerp: w' = max(w + s*h - (max(w + s*h) - depth), 0), so
            // the taller layer shows through in the transition (stones over
            // sand) instead of a linear cross-fade.
            float finalWeight[3];
            float heightTop = -1e9;
            float heightValue[3];
            [unroll] for (uint k = 0u; k < 3u; ++k)
            {
                const uint layer = selected[k];
                const float strength = (masks.z & (1u << layer))
                    ? objectData.terrainLayerParams[layer].z : 0.0;
                heightValue[k] = selectedWeight[k] / max(selectedSum, 1e-6) +
                    strength * samples[k].height;
                if (selectedWeight[k] > 0.0) heightTop = max(heightTop, heightValue[k]);
            }
            float heightSum = 0.0;
            [unroll] for (uint k = 0u; k < 3u; ++k)
            {
                finalWeight[k] = selectedWeight[k] > 0.0
                    ? max(heightValue[k] - (heightTop - 0.2), 0.0) : 0.0;
                heightSum += finalWeight[k];
            }
            // Stones and tufts a pixel can no longer show mix by the plain weights, as
            // the distant tiles do: a third of rock won nearly the whole ground and
            // drew the repeats as a grey grid (user, 2026-12-16).
            const float repeatsPerPixel = sqrt(length(projection.topDx) * length(projection.topDy));
            const float heightBlend = materialDetail * (1.0 - smoothstep(0.06, 0.25, repeatsPerPixel)) *
                (((masks.z & ((1u << selected[0]) | (1u << selected[1]) |
                    (1u << selected[2]))) != 0u) ? 1.0 : 0.0);
            [unroll] for (uint k = 0u; k < 3u; ++k)
                finalWeight[k] = lerp(selectedWeight[k] / max(selectedSum, 1e-6),
                    finalWeight[k] / max(heightSum, 1e-6), heightBlend);

            // Large-scale variation beyond 32 m: a 1/8-scale, rotated sample
            // modulates brightness against the layer's mean color.
            const float detailAmount = smoothstep(32.0, 96.0, nearDistance) *
                (1.0 - macroBlend);
            float3 blendedNormal = 0.0;
            float roughnessSum = 0.0;
            float occlusionSum = 0.0;
            [unroll] for (uint k = 0u; k < 3u; ++k)
            {
                const float w = finalWeight[k];
                if (w <= 0.0) continue;
                const uint layer = selected[k];
                const float4 params = objectData.terrainLayerParams[layer];
                const float3 macroColor = objectData.terrainMacroColors[layer].rgb;
                if (masks.w & (1u << layer))
                {
                    float3 albedo = samples[k].albedo;
                    [branch] if (detailAmount > 0.0)
                    {
                        const float scale = (params.w > 0.0 ? params.w : 1.0) * 0.125;
                        const float3 far = terrainAlbedoHeight.SampleGrad(materialSampler,
                            float3(float2(-terrainUv.y, terrainUv.x) * scale, (float)layer),
                            float2(-terrainDx.y, terrainDx.x) * scale,
                            float2(-terrainDy.y, terrainDy.x) * scale).rgb;
                        const float3 luminance = float3(0.2126, 0.7152, 0.0722);
                        const float variation = dot(far, luminance) /
                            max(dot(macroColor, luminance), 0.02);
                        albedo *= lerp(1.0, clamp(variation, 0.75, 1.25), detailAmount * 0.75);
                    }
                    base.rgb += lerp(albedo, macroColor, macroBlend) *
                        (w * originalWeightSum);
                }
                else
                {
                    // A layer without an albedo map (a plain-colour material)
                    // shows its colour, as the distant tiles do; it added
                    // nothing before, so such ground drew black.
                    base.rgb += macroColor * (w * originalWeightSum);
                }
                roughnessSum += TerrainLayerRoughness(objectData, layer) *
                    lerp(1.0, samples[k].roughness, materialDetail) * w;
                occlusionSum += lerp(1.0, samples[k].occlusion, materialDetail) * w;
                blendedNormal += samples[k].normal * w;
            }
            if (selectedSum > 0.00001)
            {
                terrainRoughness = clamp(roughnessSum, 0.045, 1.0);
                terrainOcclusion = saturate(occlusionSum);
                if (dot(blendedNormal, blendedNormal) > 1e-8)
                    terrainNormalForLighting = normalize(blendedNormal);
            }
        }
        if (!hexTiling && !terrainVtUsed)
            base.rgb *= 1.0 + (terrainVariation.x + terrainVariation.y) * 0.10;
        // Macro variation past the close range: the strongest layer's own
        // texture at 4x and 16x its scale, as a brightness ratio around 1,
        // so the mid-range ground (single samples of a 2 m repeat, mostly
        // its mean colour there) is not a flat colour. The distant nodes do
        // the same (ApplyDistantLayerDetail), so both sides match.
        [branch] if (!terrainVtUsed && (flags & 262144u) != 0u && worldMapped)
        {
            const float macroFade = smoothstep(20.0, 60.0, nearDistance);
            uint strongest = 0u;
            float strongestWeight = -1.0;
            [unroll] for (uint layer = 0u; layer < 6u; ++layer)
                if ((objectData.terrainMapMasks.w & (1u << layer)) != 0u && weights[layer] > strongestWeight)
                { strongestWeight = weights[layer]; strongest = layer; }
            [branch] if (macroFade > 0.0 && strongestWeight > 0.0)
            {
                const float3 luma = float3(0.2126, 0.7152, 0.0722);
                const float meanLuma = max(dot(objectData.terrainMacroColors[strongest].rgb, luma), 0.02);
                const float2 position = worldPos.xz, positionX = worldDx.xz, positionY = worldDy.xz;
                const float scale1 = repeatsPerMetre / 16.0, scale2 = repeatsPerMetre / 64.0;
                const float macro1 = dot(terrainAlbedoHeight.SampleGrad(materialSampler,
                    float3(float2(position.y, -position.x) * scale1, (float)strongest),
                    float2(positionX.y, -positionX.x) * scale1, float2(positionY.y, -positionY.x) * scale1).rgb, luma) / meanLuma;
                const float macro2 = dot(terrainAlbedoHeight.SampleGrad(materialSampler,
                    float3(-position * scale2 + 0.37, (float)strongest),
                    -positionX * scale2, -positionY * scale2).rgb, luma) / meanLuma;
                base.rgb *= lerp(1.0, clamp(lerp(1.0, macro1, 0.6) * lerp(1.0, macro2, 0.5), 0.5, 1.8), macroFade);
            }
        }
        // Lush valley floors (Terrain::lushness, uvChannels1.w): each layer's
        // lush tint by its weight (TerrainLushTint), as the macro colour map
        // gives the same ground far away. Not on the ground overlay's share
        // (the default tint is green: roads beside a lush park came out olive).
        if (!terrainVtUsed && uvChannels1.w > 0.0)
            base.rgb *= lerp(float3(1.0, 1.0, 1.0), TerrainLushTint(objectData, weights),
                saturate(uvChannels1.w) * (1.0 - saturate(overlay.share)));
        // The overlay's paint over the ground (after the weeds: paint stays paint).
        if (overlay.paint > 0.0) base.rgb = lerp(base.rgb, overlay.paintColour, saturate(overlay.paint));
        if (g_terrainVtDebugMiss) base.rgb = lerp(base.rgb, float3(0.0, 0.3, 1.0), 0.6);
        if (terrainVtDebugIneligible) base.rgb = lerp(base.rgb, float3(1.0, 1.0, 0.0), 0.6);
        // Virtual texture fill: the blended material ends here; ground cover
        // (view-dependent shells, wind), rock and lighting stay per pixel.
        [branch] if (g_terrainVirtualTextureFill)
        {
            float cover;
            float3 layerMean;
            TerrainCoverShare(objectData, weights, originalWeightSum, cover, layerMean);
            g_terrainVtAlbedo = float4(saturate(base.rgb), cover);
            g_terrainVtNormal = float4(terrainNormalForLighting.xz * 0.5 + 0.5,
                terrainRoughness, terrainOcclusion);
            g_terrainVtMean = float4(saturate(layerMean), 1.0);
            return 0.0;
        }
        // Ground under ground cover (Terrain::GroundCover). Inside the cover's
        // range the gaps between plants show darker root-coloured
        // undergrowth instead of the bare layer texture; across and past its
        // fade the cover's own colour, with the same dry/lush pattern as the
        // blades (GrassColorVariation), carries on so its edge does not show.
        // The layer texture survives as brightness detail.
        [branch] if (objectData.groundCoverColor.w > 0.0 && originalWeightSum > 0.00001)
        {
            float cover = terrainVtCover;
            float3 layerMean = terrainVtMean;
            if (!terrainVtUsed)
                TerrainCoverShare(objectData, weights, originalWeightSum, cover, layerMean);
            [branch] if (cover > 0.0)
            {
                const float3 luma = float3(0.2126, 0.7152, 0.0722);
                const float detail = clamp(dot(base.rgb, luma) /
                    max(dot(layerMean, luma) * originalWeightSum, 0.002), 0.6, 1.4);
                const float fadeStart = objectData.groundCoverRange.x;
                const float fadeEnd = objectData.groundCoverRange.y;
                const float beyond = fadeEnd > fadeStart
                    ? smoothstep(fadeStart, fadeEnd, nearDistance) : 1.0;
                const float3 coverColor = objectData.groundCoverColor.rgb;
                const float3 target = GrassPatchVariation(lerp(
                    coverColor * objectData.groundCoverRange.w, coverColor, beyond), worldPos);
                g_fieldShare = cover * objectData.groundCoverColor.w * beyond;
                // Keep more texture detail up close, where it reads as soil.
                float3 tinted = target * lerp(1.0, detail, lerp(0.8, 0.5, beyond));
                // Where the blades thin out and beyond them the ground is
                // shaded as grass tufts with depth (GrassGroundShells) rather
                // than flat paint, so it carries on from the blade field.
                [branch] if (beyond > 0.0)
                {
                    // The pixel's narrow axis: at a grazing angle a pixel covers a
                    // long strip of ground along the view, but the tufts slide along
                    // that same direction, so they stay readable across it.
                    const float footprint = min(length(ddx(worldPos.xz)), length(ddy(worldPos.xz)));
                    const float3 toCamera = normalize(objectData.viewPositionAlphaCutoff.xyz - worldPos);
                    tinted *= lerp(1.0, GrassGroundShells(worldPos, toCamera,
                        terrainNormalForLighting, footprint), beyond);
                    // Scene time is 0 for draws without wind (SceneRendering.cpp).
                    [branch] if (objectData.grassAnimation.x > 0.0)
                        tinted *= lerp(1.0, GrassGroundWind(worldPos, objectData.grassAnimation.x,
                            toCamera, sqrt(max(length(ddx(worldPos.xz)) * length(ddy(worldPos.xz)), 1e-8))),
                            beyond);
                }
                // Past the blades the cover stands in for them in full: at the
                // tint strength alone the soil texture showed through and the
                // band past the blade field read brown against the green
                // field (user, 2026-11-28).
                base.rgb = lerp(base.rgb, tinted * originalWeightSum,
                    cover * lerp(objectData.groundCoverColor.w, 1.0, beyond));
            }
        }
        // Triplanar rock (VolumeTerrain's steep faces) marks its vertices
        // with a negative slice (uvChannels4: repeats per metre, -,
        // -(slice + 1), blend): a seamless rock tile (tools/cliff_rock_texture.py),
        // a layer-array slice after the painted layers, projected from three
        // sides, its normals combined with the surface's on each side, tinted
        // at the vertex (uvChannels0.zw, uvChannels1.z).
        terrainRockShare = rockBlend;
        [branch] if (rockBlend > 0.001)
        {
            const float slice = -uvChannels4.z - 1.0;
            const float scale = uvChannels4.x;
            const float3 surface = normalize(terrainNormalForLighting);
            float3 sideWeights = pow(abs(surface), 4.0);
            sideWeights /= max(sideWeights.x + sideWeights.y + sideWeights.z, 1.0e-4);
            const float3 rockPos = worldPos + reliefOffset;
            const float2 uvX = rockPos.zy * scale, uvY = rockPos.xz * scale, uvZ = rockPos.xy * scale;
            const float2 dX0 = worldDx.zy * scale, dX1 = worldDy.zy * scale;
            const float2 dY0 = worldDx.xz * scale, dY1 = worldDy.xz * scale;
            const float2 dZ0 = worldDx.xy * scale, dZ1 = worldDy.xy * scale;
            float4 albedoSum = 0.0;
            float2 roughAoSum = 0.0;
            float3 normalSum = 0.0;
            [branch] if (sideWeights.x > 0.01)
            {
                const float3 c = float3(uvX, slice);
                albedoSum += terrainAlbedoHeight.SampleGrad(materialSampler, c, dX0, dX1) * sideWeights.x;
                roughAoSum += terrainRoughAo.SampleGrad(materialSampler, c, dX0, dX1).rg * sideWeights.x;
                float3 t = UnpackTerrainNormal(terrainNormal.SampleGrad(materialSampler, c, dX0, dX1).rg);
                t = float3(t.xy + surface.zy, abs(t.z) * surface.x);
                normalSum += t.zyx * sideWeights.x;
            }
            [branch] if (sideWeights.y > 0.01)
            {
                const float3 c = float3(uvY, slice);
                albedoSum += terrainAlbedoHeight.SampleGrad(materialSampler, c, dY0, dY1) * sideWeights.y;
                roughAoSum += terrainRoughAo.SampleGrad(materialSampler, c, dY0, dY1).rg * sideWeights.y;
                float3 t = UnpackTerrainNormal(terrainNormal.SampleGrad(materialSampler, c, dY0, dY1).rg);
                t = float3(t.xy + surface.xz, abs(t.z) * surface.y);
                normalSum += t.xzy * sideWeights.y;
            }
            [branch] if (sideWeights.z > 0.01)
            {
                const float3 c = float3(uvZ, slice);
                albedoSum += terrainAlbedoHeight.SampleGrad(materialSampler, c, dZ0, dZ1) * sideWeights.z;
                roughAoSum += terrainRoughAo.SampleGrad(materialSampler, c, dZ0, dZ1).rg * sideWeights.z;
                float3 t = UnpackTerrainNormal(terrainNormal.SampleGrad(materialSampler, c, dZ0, dZ1).rg);
                t = float3(t.xy + surface.xy, abs(t.z) * surface.z);
                normalSum += t.xyz * sideWeights.z;
            }
            const float3 tint = float3(uvChannels0.zw, uvChannels1.z);
            base.rgb = lerp(base.rgb, albedoSum.rgb * tint, rockBlend);
            terrainNormalForLighting = normalize(lerp(terrainNormalForLighting,
                normalize(normalSum), rockBlend));
            terrainRoughness = lerp(terrainRoughness, clamp(roughAoSum.x, 0.045, 1.0), rockBlend);
            terrainOcclusion = lerp(terrainOcclusion, roughAoSum.y, rockBlend);
        }
        // Toward the edge of the loaded cells, fade to the macro color map
        // the distant tiles beyond use, so both sides meet with one color.
        // Rock keeps its own surface: a flat macro texel over a rock face
        // changed it as its cell came within the stride-1 rings.
        [branch] if (objectData.terrainMacroParams.z > 0.5)
        {
            const float macroAmount = smoothstep(objectData.terrainMacroParams.x,
                objectData.terrainMacroParams.y, nearDistance) * (1.0 - terrainRockShare);
            // The macro map carries no ground overlay (it is shaded per pixel).
            [branch] if (macroAmount > 0.0)
                base.rgb = lerp(base.rgb, lerp(SampleTerrainMacroColor(objectData,
                    worldPos, worldDx, worldDy).rgb, overlay.farColor, overlay.share),
                    macroAmount);
        }
    }
    // Static runtime terrain shares one global sun at every view distance.
    // It takes a single-tap realtime shadow across the whole shadow range,
    // including the far cascade: hills and forests shade the ground at any
    // distance, and the cascades fade out on their own at the range's end.
    // Triplanar rock faces take the full lighting below; this pass's flat
    // ambient and Lambert sun left them far darker than scanned rock in the
    // same light.
    if (!g_noTerrain && (flags & 8192u) && objectData.ambientUnlit.w < 0.5 && terrainRockShare < 0.5)
    {
        float3 terrainNormal = terrainNormalForLighting;
        // Canopy shade only on ground trees can stand on: on steep slopes the
        // estimate's taps land inside the hillside (and a mountain's own
        // shadow is not a canopy), which turned rock faces nearly black.
        float3 diffuseLight = TerrainSkyAmbient(objectData, terrainNormal) * terrainOcclusion *
            ScreenAmbientOcclusion(worldPos) * lerp(1.0, CanopySkyVisibility(objectData, worldPos, terrainNormal),
                smoothstep(0.72, 0.9, terrainNormal.y));
        diffuseLight += ScreenIndirectLight(worldPos) * terrainOcclusion;
        float3 specularLight = 0.0;
        float3 sunDirection = objectData.bakedLightDirection.xyz;
        float sunFacing = FieldSunFacing(terrainNormal, sunDirection, g_fieldShare);
        if (sunFacing > 0.0)
        {
            float shadow = 1.0;
            [branch] if (objectData.bakedDirectional.w > 0.5 &&
                objectData.shadowParams.z > 0.5)
            {
                SceneLightData sun = sceneLights[
                    (uint)objectData.bakedDirectional.w - 1u];
                shadow = EvaluateDirectionalShadow(objectData, sun,
                    worldPos, terrainNormal, sunDirection, -1);
            }
            // The long-range shadow is traced against the height grid; rock
            // faces (volume overhangs) stand off it, so the grid shadowed
            // them wrongly. They are real geometry in the cascades above.
            shadow *= terrainReliefShadow *
                lerp(TerrainLongRangeShadow(objectData, worldPos), 1.0, terrainRockShare) *
                SunCookie(objectData, worldPos);
            diffuseLight += objectData.bakedDirectional.rgb *
                (sunFacing * shadow / PI);
            // Near ring: one GGX sun lobe on the blended normal and roughness
            // so wet rock and packed soil keep a highlight. Dielectric F0.
            const float specularFade = 1.0 - smoothstep(64.0, 96.0,
                distance(worldPos, objectData.viewPositionAlphaCutoff.xyz));
            [branch] if (specularFade > 0.0)
            {
                const float3 viewDir = normalize(
                    objectData.viewPositionAlphaCutoff.xyz - worldPos);
                const float3 halfDir = normalize(viewDir + sunDirection);
                const float nDotV = max(dot(terrainNormal, viewDir), 0.001);
                const float specular = DistributionGGX(terrainNormal, halfDir, terrainRoughness) *
                    GeometrySmith(terrainNormal, viewDir, sunDirection, terrainRoughness) /
                    (4.0 * nDotV * sunFacing + 0.0001) *
                    FresnelSchlick(saturate(dot(halfDir, viewDir)), 0.04).x;
                specularLight = objectData.bakedDirectional.rgb *
                    (specular * sunFacing * shadow * specularFade);
            }
        }
        return float4(base.rgb * diffuseLight + specularLight +
            objectData.emissiveOcclusion.rgb, base.a);
    }
    float metallic = saturate(objectData.materialParams.x);
    float roughness = (flags & 2048u) ? terrainRoughness :
        clamp(objectData.materialParams.y, 0.045, 1.0);
    float occlusion = (flags & 2048u) ? terrainOcclusion : 1.0;
    float3 emissive = objectData.emissiveOcclusion.rgb;
    float2 baseUv = SelectMaterialUv(objectData.textureUvSets0.x, uv, uv1,
        uvChannels0, uvChannels1, uvChannels2, uvChannels3, uvChannels4);
    float2 metallicRoughnessUv = SelectMaterialUv(objectData.textureUvSets0.y, uv, uv1,
        uvChannels0, uvChannels1, uvChannels2, uvChannels3, uvChannels4);
    float2 normalUv = SelectMaterialUv(objectData.textureUvSets0.z, uv, uv1,
        uvChannels0, uvChannels1, uvChannels2, uvChannels3, uvChannels4);
    float2 occlusionUv = SelectMaterialUv(objectData.textureUvSets0.w, uv, uv1,
        uvChannels0, uvChannels1, uvChannels2, uvChannels3, uvChannels4);
    float2 emissiveUv = SelectMaterialUv(objectData.textureUvSets1.x, uv, uv1,
        uvChannels0, uvChannels1, uvChannels2, uvChannels3, uvChannels4);
    float2 heightUv = SelectMaterialUv(objectData.textureUvSets1.y, uv, uv1,
        uvChannels0, uvChannels1, uvChannels2, uvChannels3, uvChannels4);

    const FoliageLeaf leaf = GetFoliageLeaf(objectData, flags, uv1);
    float3 geometryNormal = normalize(normal) * (frontFace || leaf.cooked ? 1.0 : -1.0);
    bool hasTangents = dot(tangent.xyz, tangent.xyz) > 0.0001;
    float3 tangentDirection = hasTangents
        ? normalize(tangent.xyz - geometryNormal *
            dot(geometryNormal, tangent.xyz))
        : float3(1.0, 0.0, 0.0);
    float3 bitangentDirection =
        cross(geometryNormal, tangentDirection) * tangent.w;
    float3 viewDirection = normalize(
        objectData.viewPositionAlphaCutoff.xyz - worldPos);

    // Triplanar props (Material::triplanarScale, metres per repeat). Terrain
    // and the measurement grid use this lane for their own tiling.
    const float triplanarScale = (flags & (2048u | 32768u)) == 0u
        ? objectData.textureUvSets1.z : 0.0;
    const bool triplanar = triplanarScale > 0.0;
    const float3 worldPosDx = ddx(worldPos);
    const float3 worldPosDy = ddy(worldPos);
    float3 triplanarPos = 0.0, triplanarDx = 0.0, triplanarDy = 0.0, triplanarWeights = 0.0;
    if (triplanar)
    {
        const float repeatsPerMetre = 1.0 / triplanarScale;
        const float gradientScale = exp2(textureBias) * repeatsPerMetre;
        triplanarPos = worldPos * repeatsPerMetre;
        triplanarDx = worldPosDx * gradientScale;
        triplanarDy = worldPosDy * gradientScale;
        // Sharp blend: mostly one projection, short transitions, and
        // projections under 4% skipped entirely.
        float3 w = pow(abs(geometryNormal), 4.0);
        w /= max(w.x + w.y + w.z, 1e-5);
        w = saturate((w - 0.04) / 0.96);
        triplanarWeights = w / max(w.x + w.y + w.z, 1e-5);
    }

    // Derivatives must be taken in uniform control flow, before the branch.
    const float2 heightUvDx = ddx(heightUv);
    const float2 heightUvDy = ddy(heightUv);
    // World metres per UV unit, for converting relief depth to world depth.
    const float worldPerUv = sqrt(length(cross(ddx(worldPos), ddy(worldPos))) /
        max(abs(heightUvDx.x * heightUvDy.y - heightUvDx.y * heightUvDy.x), 1e-14));
    const uint parallaxFlags = (uint)objectData.parallaxParams.w;
    const bool heightIsDepth = (parallaxFlags & ParallaxFlagHeightIsDepth) != 0u;
    const float parallaxHeightScale = objectData.parallaxParams.x * materialDetail;
    ParallaxHit parallaxHit = (ParallaxHit)0;
    // Relief self-shadow weight: material strength, faded out by 15 m.
    float parallaxShadowWeight = 0.0;
    if (materialDetail > 0.0 && (flags & 64u) && hasTangents && !triplanar &&
        objectData.parallaxParams.x > 0.0)
    {
        float3 viewDirectionTangent = float3(
            dot(viewDirection, tangentDirection),
            dot(viewDirection, bitangentDirection),
            dot(viewDirection, geometryNormal));
        parallaxHit = ParallaxOcclusion(
            heightUv, heightUvDx, heightUvDy, viewDirectionTangent,
            parallaxHeightScale,
            objectData.parallaxParams.y, objectData.parallaxParams.z, textureBias,
            heightIsDepth);
        // Decals and trim sheets: relief that leaves the 0..1 tile is cut.
        if (parallaxFlags & ParallaxFlagClampUv)
            clip(min(min(parallaxHit.uv.x, parallaxHit.uv.y),
                1.0 - max(parallaxHit.uv.x, parallaxHit.uv.y)));
        if ((parallaxFlags & ParallaxFlagSelfShadow) && parallaxHit.marched)
            parallaxShadowWeight = saturate(frac(objectData.parallaxParams.w) * 2.0) *
                (1.0 - smoothstep(10.0, 15.0, distance(worldPos,
                    objectData.viewPositionAlphaCutoff.xyz)));
        // Push the pixel along the view ray to the relief hit so props and
        // contact with other geometry intersect the visible surface.
        [branch] if ((parallaxFlags & ParallaxFlagDepthOffset) && parallaxHit.depth > 0.0)
        {
            const float rayLength = parallaxHit.depth * parallaxHeightScale *
                worldPerUv / max(abs(viewDirectionTangent.z), 0.08);
            const float4 hitClip = mul(objectData.viewProjection,
                float4(worldPos - viewDirection * rayLength, 1.0));
            g_parallaxClipDepth = hitClip.z / hitClip.w;
        }
        float2 parallaxOffset = parallaxHit.uv - heightUv;
        baseUv += parallaxOffset; metallicRoughnessUv += parallaxOffset;
        normalUv += parallaxOffset; occlusionUv += parallaxOffset;
        emissiveUv += parallaxOffset;
    }

    // Triplanar meshes: the same relief as the terrain's, over all three
    // projections, its strength (heightScale) in texture repeats too.
    ReliefField meshRelief = (ReliefField)0;
    float3 meshReliefOffset = 0.0;
    float meshReliefHeight = 0.0, meshReliefShadow = 0.0;
    [branch] if (materialDetail > 0.0 && (flags & 64u) && triplanar && parallaxHeightScale > 0.0)
    {
        meshRelief.mesh = true;
        meshRelief.heightIsDepth = heightIsDepth;
        meshRelief.position = triplanarPos;
        meshRelief.positionDx = triplanarDx;
        meshRelief.positionDy = triplanarDy;
        meshRelief.normal = geometryNormal;
        meshRelief.weights = triplanarWeights.yxz;
        meshRelief.layers[0].depth = parallaxHeightScale;
        ReliefMeasure(meshRelief);
        meshReliefOffset = ReliefMarch(meshRelief, viewDirection, objectData.parallaxParams.z,
            meshReliefHeight, parallaxHit.fetches);
        triplanarPos += meshReliefOffset;
        if ((parallaxFlags & ParallaxFlagSelfShadow) && parallaxHit.fetches > 0.0)
            meshReliefShadow = saturate(frac(objectData.parallaxParams.w) * 2.0) *
                (1.0 - smoothstep(10.0, 15.0, distance(worldPos, objectData.viewPositionAlphaCutoff.xyz)));
    }

    [branch] if ((flags & 1u) && triplanar)
    {
        float4 texel = SampleTriplanar(baseColorMap, triplanarPos, triplanarDx, triplanarDy,
            triplanarWeights) * objectData.pmxTextureTint;
        if (alphaMasksTextures) texel = float4(lerp(1.0, texel.rgb, textureMask), 1.0);
        base *= texel;
    }
    else if (flags & 1u)
    {
        float4 texel = SampleObjectBaseColor(objectData, baseUv, textureBias,
            base.a * objectData.pmxTextureTint.a,
            AlphaLodBias(objectData, worldPos)) *
            objectData.pmxTextureTint;
        if (alphaMasksTextures) texel = float4(lerp(1.0, texel.rgb, textureMask), 1.0);
        base *= texel;
    }
    // Reject empty leaf-card pixels before fetching normal, roughness or occlusion.
    if (flags & 32u)
    {
        clip(base.a - objectData.viewPositionAlphaCutoff.w);
        ApplyMaskedAlphaTransmission(objectData, maskUv, maskUvDx, maskUvDy, edgeFade);
        if (IsPerformanceHeatDraw(objectData))
            return PerformanceHeatColor(objectData, worldPos, normal, frontFace, base.a);
    }
    [branch] if ((flags & 32u) && (flags & 2048u) == 0u && objectData.textureUvSets1.w > 0.0)
        base.rgb = ApplyFoliageVariation(base.rgb, worldPos, objectData.textureUvSets1.w);
    // Weathering (Material::weathering, minus textureUvSets1.w on opaque
    // materials): grime darkens the base colour here and roughens below.
    float grime = 0.0;
    // Metres a pixel covers, outside the branch (derivatives): far walls fade the fine noise.
    const float weatheringFootprint = max(length(ddx(worldPos)), length(ddy(worldPos)));
    [branch] if ((flags & (32u | 2048u | 32768u)) == 0u && objectData.textureUvSets1.w < 0.0)
    {
        const float weathering = -objectData.textureUvSets1.w;
        grime = WeatheringGrime(worldPos, geometryNormal, min(weathering, 1.0), weatheringFootprint);
        base.rgb *= lerp(float3(1.0, 1.0, 1.0), float3(0.6, 0.58, 0.54), grime);
        [branch] if (weathering > 1.0)
        {
            const float decay = saturate(weathering - 1.0);
            const float2 worn = WeatheringDecay(worldPos, geometryNormal, decay, weatheringFootprint);
            // Faded, then stained dark, then mossed over.
            const float grey = dot(base.rgb, float3(0.3, 0.55, 0.15));
            base.rgb = lerp(base.rgb, grey * float3(0.95, 0.92, 0.85), 0.35 * decay);
            base.rgb *= lerp(float3(1.0, 1.0, 1.0), float3(0.2, 0.19, 0.18), worn.y);
            base.rgb = lerp(base.rgb, float3(0.085, 0.135, 0.04) * (0.6 + 0.9 * grey), worn.x * 0.92);
            grime = saturate(grime + 0.6 * max(worn.x, worn.y));
        }
    }
    // The terrain's ground overlay on a mesh (Material::groundOverlayPaint):
    // the overlay in slot 3, terrainTrailGrid.w -1
    // (SceneRendererDrawPreparation::PrepareTerrainMaterial).
    const float2 overlayUvDx = ddx(uv), overlayUvDy = ddy(uv);
    [branch] if ((flags & (32u | 2048u | 32768u)) == 0u && objectData.terrainTrailGrid.w < 0.0 &&
        objectData.terrainTrailKeys.w != 0u)
        GroundOverlayMesh(objectData, worldPos, uv, uv1, overlayUvDx, overlayUvDy, base.rgb);
    float subsurfaceThickness = objectData.subsurfaceRadiusThickness.w;
    if ((flags & 128u) && objectData.subsurfaceColorWeight.w > 0.0)
        subsurfaceThickness *= subsurfaceThicknessMap.SampleBias(
            materialSampler, baseUv, textureBias).r;
    // An impostor's self-shadowing (Impostor::sunShading) in the slot's place:
    // the light reaching it along a direction is w + dot(xyz, direction).
    const bool impostorSun = (flags & 2u) && IsImpostorFlags(flags);
    float4 impostorLight = 0.0;
    [branch] if (impostorSun)
    {
        const float4 fit = metallicRoughnessMap.SampleBias(materialSampler,
            metallicRoughnessUv, textureBias);
        const float3 slope = (fit.xyz - 0.5) * 3.5;
        const float3 quadNormal = normalize(normal), quadTangent = normalize(tangent.xyz);
        impostorLight.xyz = quadTangent * slope.x +
            cross(quadNormal, quadTangent) * tangent.w * slope.y + quadNormal * slope.z;
        impostorLight.w = fit.w * 2.0 - 0.5;
        // The whole sky: the fit at its mean direction, half way up.
        occlusion *= saturate(impostorLight.w + 0.5 * impostorLight.y);
    }
    else if ((flags & 2u) && materialDetail > 0.0)
    {
        float4 mr;
        [branch] if (triplanar)
            mr = SampleTriplanar(metallicRoughnessMap, triplanarPos, triplanarDx, triplanarDy,
                triplanarWeights);
        else
            mr = SampleMaterialMap(objectData, metallicRoughnessMap, metallicRoughnessUv, textureBias);
        roughness *= lerp(1.0, mr.g, materialDetail * textureMask);
        metallic *= lerp(1.0, mr.b, materialDetail * textureMask);
    }
    roughness = lerp(roughness, 1.0, grime * 0.35);
    roughness = clamp(roughness, 0.045, 1.0);
    metallic = saturate(metallic);
    const bool blinnPhongSpecular = objectData.blinnPhongSpecularShininess.w > 0.0;
    if (blinnPhongSpecular)
        roughness = clamp(sqrt(2.0 /
            (objectData.blinnPhongSpecularShininess.w + 1.0)), 0.045, 1.0);
    [branch] if ((flags & 8u) && materialDetail > 0.0)
    {
        float sampledOcclusion;
        [branch] if (triplanar)
            sampledOcclusion = SampleTriplanar(occlusionMap, triplanarPos, triplanarDx,
                triplanarDy, triplanarWeights).r;
        else
            sampledOcclusion = SampleMaterialMap(objectData, occlusionMap, occlusionUv, textureBias).r;
        occlusion = lerp(1.0, sampledOcclusion, objectData.emissiveOcclusion.w * materialDetail * textureMask);
    }
    if (flags & 16u)
        emissive *= SampleMaterialMap(objectData, emissiveMap, emissiveUv, textureBias).rgb;
    // Cooked leaves: sky and ambient light reach the crown interior far less
    // than its shell. Direct light keeps more of it (the shadow map already
    // darkens the interior, but too coarsely for single leaves).
    occlusion *= leaf.occlusion;
    // Sky light under a tree canopy (cooked leaves carry their own crown
    // occlusion instead).
    // Not on steep terrain (taps would land inside the hillside).
    if (!leaf.cooked)
        occlusion *= lerp(1.0, CanopySkyVisibility(objectData, worldPos,
                (flags & 2048u) ? terrainNormalForLighting : geometryNormal),
            (flags & 2048u) ? smoothstep(0.72, 0.9, terrainNormalForLighting.y) : 1.0);
    const float leafDirect = lerp(0.45, 1.0, leaf.occlusion);
    normal = (flags & 2048u) ? terrainNormalForLighting : geometryNormal;
    [branch] if ((flags & 4u) && triplanar && materialDetail > 0.0)
        normal = SampleTriplanarNormal(triplanarPos, triplanarDx, triplanarDy, triplanarWeights,
            geometryNormal, objectData.materialParams.z * materialDetail * textureMask);
    else if ((flags & 4u) && hasTangents && materialDetail > 0.0)
    {
        float3 sampledNormal = UnpackNormal(SampleMaterialMap(objectData, normalMap, normalUv, textureBias).xyz);
        sampledNormal.xy *= objectData.materialParams.z * materialDetail * textureMask;
        normal = normalize(
            sampledNormal.x * tangentDirection +
            sampledNormal.y * bitangentDirection +
            sampledNormal.z * geometryNormal);
    }
    if ((flags & 256u) && objectData.pmxParams.y > 0.5)
    {
        // Modes 1 and 2 project the posed world normal in camera space.
        // Mode 3 uses the first PMX additional UV channel directly.
        float2 sphereUv = objectData.pmxParams.y > 2.5 ? uv1 :
            normalize(mul((float3x3)objectData.sphereView,
                geometryNormal)).xy * float2(0.5, -0.5) + 0.5;
        float4 sphere = sphereMap.SampleBias(materialSampler, sphereUv, textureBias) *
            objectData.pmxSphereTint;
        if (objectData.pmxParams.y > 1.5 && objectData.pmxParams.y < 2.5)
            base.rgb += sphere.rgb * sphere.a;
        else
            base.rgb *= lerp(float3(1.0, 1.0, 1.0), sphere.rgb,
                saturate(sphere.a));
    }


    if (objectData.ambientUnlit.w > 0.5)
        return float4(base.rgb + emissive, base.a);

    float3 n = normalize(normal);
    float3 v = viewDirection;
    // Cooked leaf normals point out of the crown on both card faces, so on
    // the crown's far side they can face away from the viewer; the GGX term
    // then divides by n.v ~ 0 and sparkles white. Bend them just into the
    // view hemisphere.
    [branch] if (leaf.cooked && dot(n, v) < 0.1)
        n = normalize(n + v * (0.1 - dot(n, v)));
    float3 f0 = blinnPhongSpecular
        ? saturate(objectData.blinnPhongSpecularShininess.rgb)
        : lerp(float3(0.04, 0.04, 0.04), base.rgb, metallic);
    float3 directLight = 0.0;
    float toonLight = 0.0;
    uint lightListOffset = 0u;
    uint lightIterationCount = draw.lightCount;
    const bool clusteredLighting = (draw.drawFlags & 1u) != 0u;
    if (clusteredLighting)
    {
        uint tileSize = max((uint)objectData.lightingClusterParams.x, 1u);
        uint tilesX = max((uint)objectData.lightingClusterParams.y, 1u);
        uint tilesY = max((uint)objectData.lightingClusterParams.z, 1u);
        uint depthSlices = max((uint)objectData.lightingClusterParams.w, 1u);
        uint tileX = min((uint)pos.x / tileSize, tilesX - 1u);
        uint tileY = min((uint)pos.y / tileSize, tilesY - 1u);
        float viewDepth = max(0.001,
            dot(worldPos - objectData.viewPositionAlphaCutoff.xyz,
                objectData.lightingCameraData.xyz));
        float nearPlane = max(objectData.shadowCameraData.w, 0.001);
        uint depthSlice = min((uint)max(0.0,
            log2(viewDepth / nearPlane) * objectData.lightingCameraData.w),
            depthSlices - 1u);
        uint cluster = depthSlice * tilesX * tilesY + tileY * tilesX + tileX;
        uint2 header = clusteredLightGrid[cluster];
        lightListOffset = header.x;
        lightIterationCount = min(header.y, draw.lightCount);
    }
    [loop] for (uint iteration = 0; iteration < lightIterationCount; ++iteration)
    {
        uint index = clusteredLighting
            ? clusteredLightIndices[lightListOffset + iteration]
            : iteration;
        SceneLightData light = sceneLights[index];
        if ((objectData.lightingChannels.x & asuint(light.attenuation.z)) == 0u)
            continue;
        float3 lightDirection;
        float attenuation = 1.0;
        bool directional = abs(light.params.y - 1.0) < 0.25;
        if (directional)
        {
            lightDirection = normalize(light.positionRange.xyz);
        }
        else
        {
            float3 toLight = light.positionRange.xyz - worldPos;
            float distanceToLight = length(toLight);
            lightDirection = distanceToLight > 0.0001
                ? toLight / distanceToLight : float3(0.0, 1.0, 0.0);
            float normalizedDistance = distanceToLight /
                max(light.positionRange.w, 0.0001);
            if (light.attenuation.y > 0.5)
            {
                float smoothCutoff = saturate(1.0 -
                    normalizedDistance * normalizedDistance *
                    normalizedDistance * normalizedDistance);
                attenuation = smoothCutoff * smoothCutoff /
                    max(distanceToLight * distanceToLight, 0.01);
            }
            else
                attenuation = pow(saturate(1.0 - normalizedDistance),
                    max(light.params.x, 0.1));

            if (light.params.y > 1.5)
            {
                float cosine = dot(-lightDirection,
                    normalize(light.directionCone.xyz));
                attenuation *= smoothstep(light.directionCone.w,
                    max(light.attenuation.x, light.directionCone.w + 0.0001),
                    cosine);
            }
        }
        uint cookieIndex = (uint)light.photometry.x;
        uint iesIndex = (uint)light.photometry.y;
        if (cookieIndex != 0u && light.params.y > 0.5)
        {
            float2 cookieUv;
            if (directional)
                attenuation *= DirectionalCookie(light, worldPos);
            else
            {
                float3 fromLight = worldPos - light.positionRange.xyz;
                float forward = max(dot(fromLight,
                    normalize(light.directionCone.xyz)), 0.0001);
                float coneRadius = forward * sqrt(max(1.0 /
                    max(light.directionCone.w * light.directionCone.w, 0.0001) - 1.0, 0.0));
                cookieUv = float2(dot(fromLight, light.cookieRight.xyz),
                    dot(fromLight, light.cookieUp.xyz)) /
                    max(2.0 * coneRadius * light.photometry.z, 0.0001) + 0.5;
                if (any(cookieUv < 0.0) || any(cookieUv > 1.0)) attenuation = 0.0;
                attenuation *= SampleCookie(cookieIndex, cookieUv);
            }
        }
        if (iesIndex != 0u && light.params.y > 1.5)
            attenuation *= SampleIes(iesIndex, dot(-lightDirection,
                normalize(light.directionCone.xyz)));
        const float nDotLRaw = dot(n, lightDirection);
        float nDotL = saturate(nDotLRaw);
        toonLight = max(toonLight, nDotL);
        float3 radiance = light.colorIntensity.rgb *
            light.colorIntensity.w * attenuation;
        float scatteringWeight = objectData.subsurfaceColorWeight.w * materialDetail;
        float centerShadow = 1.0;
        // Unlit-facing surfaces have no direct contribution to shadow unless
        // subsurface scattering or leaf transmission is active. Avoid
        // filtering an unused shadow.
        [branch] if (nDotL > 0.0 || scatteringWeight > 0.0 || leaf.on)
            centerShadow = EvaluateDirectionalShadow(
                objectData, light, worldPos,
                FoliageShadowNormal(leaf, facet, n, lightDirection), lightDirection,
                (int)objectData.shadowParams.w);
        // Relief self-shadow for directional lights, near the camera only.
        [branch] if (directional && nDotL > 0.0 && parallaxShadowWeight > 0.0)
        {
            const float3 lightDirectionTangent = float3(
                dot(lightDirection, tangentDirection),
                dot(lightDirection, bitangentDirection),
                dot(lightDirection, geometryNormal));
            const float shadowSteps = round(lerp(6.0, 16.0, parallaxHit.depth));
            centerShadow *= lerp(1.0, ParallaxSelfShadow(parallaxHit,
                lightDirectionTangent, parallaxHeightScale, heightIsDepth,
                shadowSteps), parallaxShadowWeight);
            if (parallaxHit.depth > 0.001 && lightDirectionTangent.z > 0.0)
                parallaxHit.fetches += shadowSteps;
        }
        [branch] if (directional && nDotL > 0.0 && meshReliefShadow > 0.0)
            centerShadow *= lerp(1.0, ReliefShadow(meshRelief, meshReliefOffset, meshReliefHeight,
                lightDirection, objectData.parallaxParams.z), meshReliefShadow);
        if (index == terrainReliefLight) centerShadow *= terrainReliefShadow;
        if (impostorSun)
            centerShadow *= saturate(impostorLight.w + dot(impostorLight.xyz, lightDirection));
        // Leaves: the highlight scaled by Material::foliageSpecular (the
        // diffuse part stays; a crown's scattered normals glinted white).
        [branch] if (nDotL > 0.0)
        {
            float3 brdf = EvaluatePbrBrdf(
                base.rgb, metallic, roughness, f0, n, v, lightDirection, materialDetail);
            if (leaf.on)
                brdf = lerp(base.rgb * (1.0 - metallic) / PI, brdf, leaf.specular);
            directLight += brdf * radiance * centerShadow * nDotL * leafDirect;
        }
        [branch] if (leaf.on)
            directLight += radiance * centerShadow * base.rgb *
                ((1.0 - metallic) / PI * FoliageWrapExtra(nDotLRaw) * leafDirect) +
                FoliageTransmission(base.rgb, radiance, n, v, lightDirection,
                    centerShadow, leaf);
        if (scatteringWeight > 0.0)
        {
            float3 radius = max(objectData.subsurfaceRadiusThickness.rgb, 0.0);
            float3 wrap = radius / (radius + 0.01);
            float3 wrappedNdotL = saturate((dot(geometryNormal,
                lightDirection) + wrap) / (1.0 + wrap));
            float3 halfDirection = normalize(v + lightDirection);
            float3 diffuse = (1.0 - FresnelSchlick(
                saturate(dot(halfDirection, v)), f0)) *
                (1.0 - metallic) * base.rgb / PI;
            float3 tint = saturate(objectData.subsurfaceColorWeight.rgb);
            float3 diffusedShadow = EvaluateSubsurfaceShadow(objectData,
                light, worldPos, geometryNormal, lightDirection,
                radius, centerShadow);
            directLight += diffuse * radiance * scatteringWeight *
                (tint * wrappedNdotL * diffusedShadow -
                    nDotL * centerShadow);
            float3 transmission = exp(-max(subsurfaceThickness, 0.0) /
                max(radius, 0.000001));
            directLight += diffuse * radiance * centerShadow * tint * transmission *
                scatteringWeight * saturate(objectData.subsurfaceTransmission.x) *
                saturate(-dot(geometryNormal, lightDirection));
        }
    }

    float3 bakedDirect = 0.0;
    if (dot(objectData.bakedDirectional.rgb,
        objectData.bakedDirectional.rgb) > 0.000001)
    {
        float3 bakedDirection = normalize(objectData.bakedLightDirection.xyz);
        float3 bakedBrdf = EvaluatePbrBrdf(
            base.rgb, metallic, roughness, f0, n, v, bakedDirection, materialDetail);
        if (leaf.on)
            bakedBrdf = lerp(base.rgb * (1.0 - metallic) / PI, bakedBrdf, leaf.specular);
        bakedDirect = bakedBrdf * objectData.bakedDirectional.rgb * saturate(dot(n, bakedDirection));
    }
    // Glass writes no depth: the screen's ambient occlusion is the room behind it, and it printed
    // the floor slabs onto the reflection (2026-12-09, review scene: floors "clear as day" through
    // glass at 0.98 opacity, gone with ambient occlusion off).
    const float screenOcclusionFactor = glassFresnel ? 1.0 : ScreenAmbientOcclusion(worldPos);
    float3 ambient = objectData.ambientUnlit.rgb *
        (base.rgb * (1.0 - metallic) + f0 * 0.25) * occlusion * screenOcclusionFactor;
    // Light from surfaces on screen arrives from the directions the screen's
    // occlusion closed, so it is not scaled by it.
    if (!glassFresnel)
        ambient += ScreenIndirectLight(worldPos) * base.rgb * ((1.0 - metallic) * occlusion);
    float3 environment = 0.0;
    bool useEnvironmentDiffuse = objectData.environmentParams.x > 0.0 &&
        objectData.environmentParams.z > 0.0;
    // environmentParams.w: the reflection strength, negative for glass (Material::glassFresnel).
    const float reflectionStrength = abs(objectData.environmentParams.w);
    // reflectionEnvironmentParams.w: 2 when the map also holds reflection probes.
    const bool probeReflection = objectData.reflectionEnvironmentParams.w > 1.5;
    const bool environmentReflection = reflectionStrength > 0.0 &&
        (objectData.environmentParams.x > 0.0 || probeReflection ||
            objectData.reflectionEnvironmentParams.z > 0.5);
    // Screen-space reflections also reflect in scenes without an environment
    // (black where the ray misses).
    bool useEnvironmentReflection = environmentReflection ||
        (reflectionStrength > 0.0 && ScreenReflectionsActive());
    if (useEnvironmentDiffuse || useEnvironmentReflection)
    {
        float3 diffuseEnvironment = 0.0;
        if (useEnvironmentDiffuse)
        {
            float3 diffuseIrradiance = EvaluateEnvironmentIrradiance(objectData, n);
            diffuseEnvironment = diffuseIrradiance * base.rgb *
                (1.0 - metallic) / PI * objectData.environmentParams.z *
                objectData.environmentParams.x;
        }

        float3 specularEnvironment = 0.0;
        const float specularOcclusionFactor = glassFresnel ? 1.0 :
            ScreenSpecularOcclusion(screenOcclusionFactor, dot(n, v), roughness);
        if (useEnvironmentReflection)
        {
            float3 reflectionDirection = reflect(-v, n);
            float3 reflectedRadiance = 0.0;
            if (!environmentReflection)
                reflectedRadiance = 0.0;
            else if (probeReflection)
                reflectedRadiance = EvaluateProbeReflectionRadiance(
                    objectData, worldPos, reflectionDirection, roughness);
            else if (objectData.reflectionEnvironmentParams.w > 0.5)
                reflectedRadiance = EvaluateDirectReflectionRadiance(
                    objectData, reflectionDirection, roughness);
            else
            {
                float3 roughReflectionDirection = normalize(lerp(
                    reflectionDirection, n, roughness * roughness));
                reflectedRadiance =
                    objectData.reflectionEnvironmentParams.z > 0.5
                        ? EvaluateCustomReflectionRadiance(
                            objectData, roughReflectionDirection)
                        : EvaluateEnvironmentRadiance(
                            objectData, roughReflectionDirection) *
                            objectData.environmentParams.x;
            }
            // Screen-space reflections: where the reflection ray hits something
            // on screen, its colour replaces the environment's (both are the
            // light arriving along the ray; the BRDF below applies to either).
            const float4 screenReflection = ScreenSpaceReflection(worldPos, n, v, roughness,
                ScreenDitherThreshold(pos.xy, objectData.skinParams.z));
            reflectedRadiance = lerp(reflectedRadiance, screenReflection.rgb, screenReflection.a);
            float2 integratedBrdf = brdfIntegrationLut.SampleLevel(
                materialSampler,
                float2(saturate(dot(n, v)), roughness), 0.0).rg;
            specularEnvironment = reflectedRadiance *
                (f0 * integratedBrdf.x + integratedBrdf.y) *
                reflectionStrength;
        }
        environment = (diffuseEnvironment * screenOcclusionFactor +
            specularEnvironment * specularOcclusionFactor) * occlusion;
    }
    float3 litColor = ambient + environment + directLight + bakedDirect;
    if ((flags & 512u) || objectData.pmxParams.z >= 0.0)
    {
        float builtinToon = lerp(0.65, 1.0,
            smoothstep(0.0, 1.0, toonLight));
        float3 toon = (flags & 512u)
            ? toonMap.Sample(materialSampler,
                float2(0.5, clamp(1.0 - toonLight, 0.001, 0.999))).rgb
            : float3(builtinToon, builtinToon, builtinToon);
        litColor *= lerp(float3(1.0, 1.0, 1.0),
            toon * objectData.pmxToonTint.rgb,
            saturate(objectData.pmxToonTint.a));
    }
    // Parallax cost view: height fetches per pixel on the performance ramp,
    // 0 = blue, 32 (the worst-case ground budget) = red; grey = no march.
    [branch] if (parallaxFlags & ParallaxFlagCostView)
    {
        if (parallaxHit.fetches <= 0.0)
            return float4(0.25, 0.25, 0.25, base.a);
        ObjectData heat = objectData;
        heat.morphParams.z = -1.0 - saturate(parallaxHit.fetches / 32.0);
        return PerformanceHeatColor(heat, worldPos, geometryNormal, true, base.a);
    }
    // Glass: what shows through is (1 - opacity) less the Fresnel reflectance, and the surface's
    // own light (mostly reflection) is drawn whole, not scaled by the opacity: the blend
    // (source alpha) multiplies the colour back by the coverage written.
    [branch] if (glassFresnel)
    {
        const float3 fresnel = f0 + (1.0 - f0) * pow(1.0 - saturate(dot(n, v)), 5.0);
        const float seen = saturate(1.0 - base.a) *
            (1.0 - saturate(dot(fresnel, float3(0.2126, 0.7152, 0.0722))));
        const float coverage = max(1.0 - seen, 1e-3);
        return float4((litColor + emissive) / coverage, coverage);
    }
    return float4(litColor + emissive, base.a);
}
