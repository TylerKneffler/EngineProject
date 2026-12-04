// Part of Object.hlsl: included in order from there, not standalone.
// Material UV selection and terrain layer sampling (hex tiling, parallax,
// relief shadow, biplanar projection).

// UV selector: 0-4 choose XY from primary/additional UV1-4;
// 5-9 choose ZW from the same sets.
float2 SelectMaterialUv(float set, float2 uv, float2 uv1,
    float4 uvChannels0, float4 uvChannels1, float4 uvChannels2,
    float4 uvChannels3, float4 uvChannels4)
{
    uint index = min((uint)max(set, 0.0), 9u);
    if (index == 0u) return uv;
    if (index == 1u) return uv1;
    if (index == 2u) return uvChannels2.xy;
    if (index == 3u) return uvChannels3.xy;
    if (index == 4u) return uvChannels4.xy;
    if (index == 5u) return uvChannels0.zw;
    if (index == 6u) return uvChannels1.zw;
    if (index == 7u) return uvChannels2.zw;
    if (index == 8u) return uvChannels3.zw;
    return uvChannels4.zw;
}

// Smooth, world-anchored offset breaks up the short repeating period of the
// terrain color maps when hex-tiling is off.
float2 TerrainTextureHash(float2 gridPoint)
{
    float3 value = frac(float3(gridPoint.x, gridPoint.y, gridPoint.x) * 0.1031);
    value += dot(value, value.yzx + 33.33);
    return frac((value.xx + value.yz) * value.zy);
}

float2 TerrainTextureOffset(float2 worldXZ)
{
    float2 cell = worldXZ / 48.0;
    float2 corner = floor(cell);
    float2 blend = frac(cell);
    blend = blend * blend * (3.0 - 2.0 * blend);
    float2 a = TerrainTextureHash(corner);
    float2 b = TerrainTextureHash(corner + float2(1.0, 0.0));
    float2 c = TerrainTextureHash(corner + float2(0.0, 1.0));
    float2 d = TerrainTextureHash(corner + 1.0);
    return lerp(lerp(a, b, blend.x), lerp(c, d, blend.x), blend.y) - 0.5;
}

// ---------------------------------------------------------------------------
// Terrain layer arrays. Slice i of each array is painted layer i.
//   terrainAlbedoHeight: rgb albedo (sRGB view), a height (white = raised)
//   terrainNormal:       rg tangent normal XY (BC5)
//   terrainRoughAo:      r roughness, g occlusion (BC5)
// The shader works on a packed float4 (normal XY, roughness, occlusion).
// Layers are sampled with explicit gradients so hex-tiling and the
// biplanar cliff projection keep correct mip selection.
// ---------------------------------------------------------------------------
static const float TerrainHexTileRate = 0.6;  // hex cells per texture repeat
static const float TerrainHexRotation = 1.0;  // fraction of a full random turn
static const float TerrainHexContrast = 0.6;  // height-weighted seam contrast

struct TerrainLayerSample
{
    float3 albedo;
    float height;
    float3 normal; // world space, unnormalised
    float roughness;
    float occlusion;
};

uint2 TerrainPcg2d(uint2 v)
{
    v = v * 1664525u + 1013904223u;
    v.x += v.y * 1664525u;
    v.y += v.x * 1664525u;
    v ^= v >> 16u;
    v.x += v.y * 1664525u;
    v.y += v.x * 1664525u;
    v ^= v >> 16u;
    return v;
}

float3 UnpackTerrainNormal(float2 encoded)
{
    float3 n;
    n.xy = encoded * 2.0 - 1.0;
    n.z = sqrt(saturate(1.0 - dot(n.xy, n.xy)));
    return n;
}

// Distant terrain layer detail (flag 4194304). Distant nodes carry no paint,
// so the layers are inferred per pixel: the macro colour's chroma and
// brightness against each layer's mean (terrainMacroColors) and the slope
// (terrainSteep: start, end, layer, on). The two strongest layers give the
// fine grain and the strongest also macro variation at 4x and 16x its scale
// (steep faces from the side), applied as albedo ratio and normal detail on
// the macro colour, so far ground reads as the near cells' materials instead
// of a flat 16 m colour. Fades out between 1.2 and 2.5 km.
void ApplyDistantLayerDetail(ObjectData objectData, float3 worldPos, float3 positionDx,
    float3 positionDy, inout float3 ground, inout float3 surfaceNormal, inout float occlusion,
    bool known = false, float4 knownA = 0.0, float2 knownB = 0.0)
{
    const float viewDistance = distance(worldPos, objectData.viewPositionAlphaCutoff.xyz);
    // The fine grain resolves to ~2.5 km; the macro variation (4x and 16x
    // scales) and its normals carry on to ~8 km.
    const float amount = 1.0 - smoothstep(1200.0, 2500.0, viewDistance);
    const float macroAmount = 1.0 - smoothstep(4000.0, 8000.0, viewDistance);
    [branch] if (macroAmount <= 0.0) return;
    const uint mask = objectData.terrainMapMasks.w;
    const float3 luma = float3(0.2126, 0.7152, 0.0722);
    const float groundLuma = max(dot(ground, luma), 1e-3);
    const float3 groundChroma = ground / groundLuma;
    const uint steepLayer = (uint)objectData.terrainSteep.z;
    const float steep = objectData.terrainSteep.w > 0.5
        ? smoothstep(objectData.terrainSteep.x, objectData.terrainSteep.y, 1.0 - surfaceNormal.y) : 0.0;
    uint first = 0u, second = 0u;
    float w1 = 0.0, w2 = 0.0;
    [unroll] for (uint layer = 0u; layer < 6u; ++layer)
    {
        if ((mask & (1u << layer)) == 0u) continue;
        const float3 mean = objectData.terrainMacroColors[layer].rgb;
        const float meanLuma = max(dot(mean, luma), 1e-3);
        const float3 chroma = groundChroma - mean / meanLuma;
        const float brightness = log2(groundLuma / meanLuma);
        float weight = exp(-(dot(chroma, chroma) * 6.0 + brightness * brightness * 0.5));
        weight = layer == steepLayer ? max(weight, steep) : weight * (1.0 - steep);
        // The baked paint (distant paint; its steep layer already blended in).
        if (known) weight = layer < 4u ? knownA[layer] : knownB[layer - 4u];
        if (weight > w1) { w2 = w1; second = first; w1 = weight; first = layer; }
        else if (weight > w2) { w2 = weight; second = layer; }
    }
    [branch] if (w1 <= 1e-4) return;
    const float total = w1 + w2;
    const float repeats = objectData.textureUvSets1.x > 0.0
        ? objectData.textureUvSets1.z / objectData.textureUvSets1.x : 0.5;
    // Steep faces from the side (the top projection streaks there).
    const bool side = steep > 0.5;
    const bool alongX = abs(surfaceNormal.x) > abs(surfaceNormal.z);
    const float2 position = side ? (alongX ? worldPos.zy : worldPos.xy) : worldPos.xz;
    const float2 positionX = side ? (alongX ? positionDx.zy : positionDx.xy) : positionDx.xz;
    const float2 positionY = side ? (alongX ? positionDy.zy : positionDy.xy) : positionDy.xz;
    // Three scales: a quarter of the near repeat (the material's grain where
    // the mips still resolve it), then 4x and 16x larger (macro variation:
    // the same textures as large patches, which survive the distance's
    // mips; a single small-scale sample averages to the layer mean far out
    // and showed nothing). Each is a ratio to the layer mean, around 1.
    const float3 meanFirst = max(objectData.terrainMacroColors[first].rgb, 0.02);
    const float3 meanSecond = max(objectData.terrainMacroColors[second].rgb, 0.02);
    const float scale0 = repeats * 0.25;
    float3 ratio = terrainAlbedoHeight.SampleGrad(materialSampler, float3(position * scale0, (float)first),
        positionX * scale0, positionY * scale0).rgb / meanFirst * (w1 / total);
    [branch] if (w2 > 1e-4)
        ratio += terrainAlbedoHeight.SampleGrad(materialSampler, float3(position * scale0, (float)second),
            positionX * scale0, positionY * scale0).rgb / meanSecond * (w2 / total);
    else ratio += w2 / total;
    const float lumaFirst = max(dot(meanFirst, luma), 0.02);
    // Rotated against each other so the larger patterns do not line up.
    const float scale1 = repeats / 16.0, scale2 = repeats / 64.0;
    const float2 uv1 = float2(position.y, -position.x) * scale1;
    const float2 uv2 = float2(-position.x, -position.y) * scale2 + 0.37;
    const float macro1 = dot(terrainAlbedoHeight.SampleGrad(materialSampler, float3(uv1, (float)first),
        float2(positionX.y, -positionX.x) * scale1, float2(positionY.y, -positionY.x) * scale1).rgb, luma) / lumaFirst;
    const float macro2 = dot(terrainAlbedoHeight.SampleGrad(materialSampler, float3(uv2, (float)first),
        -positionX * scale2, -positionY * scale2).rgb, luma) / lumaFirst;
    // With the paint (known) the caller built the colour as the loaded cells
    // do; only the normal detail and occlusion are added here.
    if (!known) ground *= lerp(1.0, clamp(ratio, 0.45, 1.9), amount);
    // The layers' own occlusion (terrainRoughAo .g), as the loaded cells
    // shade their ambient with it: mip-filtered at this scale it is the
    // material's average, so the distant tiles' sky light matches theirs.
    float layerOcclusion = terrainRoughAo.SampleGrad(materialSampler, float3(position * scale0, (float)first),
        positionX * scale0, positionY * scale0).g * (w1 / total);
    [branch] if (w2 > 1e-4)
        layerOcclusion += terrainRoughAo.SampleGrad(materialSampler, float3(position * scale0, (float)second),
            positionX * scale0, positionY * scale0).g * (w2 / total);
    else layerOcclusion += w2 / total;
    occlusion = lerp(1.0, saturate(layerOcclusion), macroAmount);
    if (!known) ground *= lerp(1.0, clamp(lerp(1.0, macro1, 0.6) * lerp(1.0, macro2, 0.5), 0.5, 1.8), macroAmount);
    // Normal detail from the 32 m scale (resolves where the fine one is flat).
    const float3 detail = UnpackTerrainNormal(terrainNormal.SampleGrad(materialSampler,
        float3(uv1, (float)first), float2(positionX.y, -positionX.x) * scale1,
        float2(positionY.y, -positionY.x) * scale1).rg);
    // Tangent frame from the projection axes (rotated as uv1), on the surface.
    const float3 axisU = side ? float3(0.0, 1.0, 0.0) : float3(0.0, 0.0, 1.0);
    const float3 axisV = side ? (alongX ? float3(0.0, 0.0, -1.0) : float3(-1.0, 0.0, 0.0)) : float3(-1.0, 0.0, 0.0);
    const float3 tangentU = normalize(axisU - surfaceNormal * dot(axisU, surfaceNormal) + 1e-5);
    const float3 tangentV = normalize(axisV - surfaceNormal * dot(axisV, surfaceNormal) + 1e-5);
    surfaceNormal = normalize(surfaceNormal + (detail.x * tangentU + detail.y * tangentV) * 0.8 * macroAmount);
}

// Mikkelsen, "Practical Real-Time Hex-Tiling" (JCGT 2022): three randomly
// offset and rotated copies on a triangle grid, blended with a contrast ramp.
// Returns the blend of the copies; tangent normals are rotated back into the
// unrotated UV frame.
// Triangle grid cell of a UV: barycentric weights and the three vertices.
void TerrainHexGrid(float2 uv, out float3 barycentric, out float2 vertices[3])
{
    const float2 st = uv * (TerrainHexTileRate * 3.46410162);
    const float2 skewed = float2(st.x - 0.57735027 * st.y, 1.15470054 * st.y);
    const float2 baseCell = floor(skewed);
    float3 temp = float3(frac(skewed), 0.0);
    temp.z = 1.0 - temp.x - temp.y;
    const float s = step(0.0, -temp.z);
    const float s2 = 2.0 * s - 1.0;
    barycentric = float3(-temp.z * s2, s - temp.y * s2, s - temp.x * s2);
    vertices[0] = baseCell + float2(s, s);
    vertices[1] = baseCell + float2(s, 1.0 - s);
    vertices[2] = baseCell + float2(1.0 - s, s);
}

// UV of the copy belonging to one grid vertex: random offset and rotation
// about the hex centre.
float2 TerrainHexCopyUv(float2 uv, float2 vertex, out float2x2 rotation)
{
    const uint2 hash = TerrainPcg2d(asuint(int2(vertex)));
    const float2 offset = float2(hash.x & 0xffffu, hash.x >> 16u) / 65535.0;
    const float angle = ((hash.y & 0xffffu) / 65535.0 * 2.0 - 1.0) *
        3.14159265 * TerrainHexRotation;
    float sine, cosine;
    sincos(angle, sine, cosine);
    rotation = float2x2(cosine, -sine, sine, cosine);
    const float2 centre = float2(vertex.x + 0.5 * vertex.y, 0.8660254 * vertex.y) /
        (TerrainHexTileRate * 3.46410162);
    return mul(uv - centre, rotation) + centre + offset;
}

// Blend weights of the three copies: sharp toward the hex edges, taller
// texels winning the overlap.
float3 TerrainHexWeights(float3 barycentric, float3 heights)
{
    float3 weights = pow(barycentric, 7.0) * lerp(1.0, heights, TerrainHexContrast);
    return weights / max(dot(weights, 1.0), 1e-6);
}

// Height (white = raised) exactly as the hex-tiled or plain albedo sample
// shows it, for the relief march.
float SampleTerrainHeight(float2 uv, float2 uvDx, float2 uvDy, float slice, bool hex)
{
    if (!hex)
        return terrainAlbedoHeight.SampleGrad(materialSampler, float3(uv, slice), uvDx, uvDy).a;
    float3 barycentric;
    float2 vertices[3];
    TerrainHexGrid(uv, barycentric, vertices);
    float3 heights;
    [unroll] for (uint i = 0u; i < 3u; ++i)
    {
        float2x2 rotation;
        const float2 copyUv = TerrainHexCopyUv(uv, vertices[i], rotation);
        heights[i] = terrainAlbedoHeight.SampleGrad(materialSampler, float3(copyUv, slice),
            mul(uvDx, rotation), mul(uvDy, rotation)).a;
    }
    return dot(TerrainHexWeights(barycentric, heights), heights);
}

// Relief march on one layer's height. shift is the UV offset, in the
// caller's (unscaled) UV units, at full relief depth along the view ray.
// Returns the UV where the ray meets the surface.
float2 TerrainParallax(float2 uv, float2 uvDx, float2 uvDy, float uvScale, float slice,
    bool hex, float2 shift, out float hitDepth)
{
    hitDepth = 0.0;
    const float2 layerDx = uvDx * uvScale, layerDy = uvDy * uvScale;
    const float uvPerPixel = sqrt(max(abs(layerDx.x * layerDy.y - layerDx.y * layerDy.x), 1e-14));
    const float pixels = length(shift * uvScale) / uvPerPixel;
    [branch] if (pixels < 0.5) return uv;
    // One step per two pixels of travel; hex heights cost three fetches.
    const float steps = clamp(ceil(pixels * 0.5), 4.0, hex ? 8.0 : 16.0);
    const float stepDepth = 1.0 / steps;
    float rayDepth = 0.0;
    float surfaceDepth = 1.0 - SampleTerrainHeight(uv * uvScale, layerDx, layerDy, slice, hex);
    float previousRay = 0.0, previousSurface = surfaceDepth;
    [loop] for (int i = 0; i < 16; ++i)
    {
        if (rayDepth >= surfaceDepth || i >= (int)steps) break;
        previousRay = rayDepth;
        previousSurface = surfaceDepth;
        rayDepth += stepDepth;
        surfaceDepth = 1.0 - SampleTerrainHeight((uv - shift * rayDepth) * uvScale,
            layerDx, layerDy, slice, hex);
    }
    // Secant step between the last point above and the first below.
    const float above = previousSurface - previousRay;
    const float below = rayDepth - surfaceDepth;
    const float t = saturate(above / max(above + below, 1e-5));
    hitDepth = lerp(previousRay, rayDepth, t);
    return uv - shift * hitDepth;
}

// Relief state the lighting needs after the march (top projection).
struct TerrainRelief
{
    float weight;        // 0 = no relief shadow
    float2 uv;           // hit, in terrain UV units
    float depth;         // hit depth, 0..1 of the relief
    float depthToUv;     // terrain UV travelled per unit of depth at 45 degrees
    float layerScale;
    float slice;
    float2 uvDx, uvDy;
    bool hex;
    float3 tangent, bitangent, normal;
};

// Soft self-shadow of the relief toward a light (Tatarchuk): march from the
// hit toward the light and keep the strongest occluder, weighted down with
// distance along the ray. Same falloff and gain as the mesh version.
float TerrainReliefShadow(TerrainRelief relief, float3 lightDirection)
{
    const float3 lightTangent = float3(dot(lightDirection, relief.tangent),
        dot(lightDirection, relief.bitangent), dot(lightDirection, relief.normal));
    [branch] if (relief.weight <= 0.0 || relief.depth <= 0.001 || lightTangent.z <= 0.0)
        return 1.0;
    const float2 ray = lightTangent.xy / max(lightTangent.z, 0.08) * relief.depthToUv;
    const float steps = round(lerp(3.0, relief.hex ? 6.0 : 10.0, relief.depth));
    const float stepDepth = relief.depth / steps;
    const float2 layerDx = relief.uvDx * relief.layerScale;
    const float2 layerDy = relief.uvDy * relief.layerScale;
    float occlusion = 0.0;
    [loop] for (float i = 1.0; i <= steps; i += 1.0)
    {
        const float rayDepth = relief.depth - stepDepth * i;
        const float surfaceDepth = 1.0 - SampleTerrainHeight(
            (relief.uv + ray * (stepDepth * i)) * relief.layerScale,
            layerDx, layerDy, relief.slice, relief.hex);
        occlusion = max(occlusion, (rayDepth - surfaceDepth) * (1.0 - (i - 1.0) / steps));
    }
    return lerp(1.0, 1.0 - saturate(occlusion * 8.0), relief.weight);
}

void SampleTerrainHex(float2 uv, float2 uvDx, float2 uvDy, float slice,
    bool sampleNormal, out float4 albedoHeight, out float4 normalRough)
{
    float3 barycentric;
    float2 vertices[3];
    TerrainHexGrid(uv, barycentric, vertices);

    float4 a[3];
    float4 b[3];
    float2x2 rotation[3];
    [unroll] for (uint i = 0u; i < 3u; ++i)
    {
        const float2 copyUv = TerrainHexCopyUv(uv, vertices[i], rotation[i]);
        const float2 copyDx = mul(uvDx, rotation[i]);
        const float2 copyDy = mul(uvDy, rotation[i]);
        a[i] = terrainAlbedoHeight.SampleGrad(materialSampler,
            float3(copyUv, slice), copyDx, copyDy);
        b[i] = sampleNormal ? float4(
            terrainNormal.SampleGrad(materialSampler, float3(copyUv, slice), copyDx, copyDy).rg,
            terrainRoughAo.SampleGrad(materialSampler, float3(copyUv, slice), copyDx, copyDy).rg)
            : float4(0.5, 0.5, 1.0, 1.0);
    }
    // Sharp falloff toward each hex edge; taller texels win the overlap.
    const float3 weights = TerrainHexWeights(barycentric, float3(a[0].a, a[1].a, a[2].a));
    albedoHeight = a[0] * weights.x + a[1] * weights.y + a[2] * weights.z;
    float2 normalXy = 0.0;
    float2 rest = 0.0;
    [unroll] for (uint j = 0u; j < 3u; ++j)
    {
        // A copy sampled at uv' = R^T (uv - c) has gradients R * g in uv.
        normalXy += mul(rotation[j], b[j].rg * 2.0 - 1.0) * weights[j];
        rest += b[j].ba * weights[j];
    }
    normalRough = float4(normalXy * 0.5 + 0.5, rest);
}

void SampleTerrainPlain(float2 uv, float2 uvDx, float2 uvDy, float slice,
    bool sampleNormal, out float4 albedoHeight, out float4 normalRough)
{
    albedoHeight = terrainAlbedoHeight.SampleGrad(materialSampler,
        float3(uv, slice), uvDx, uvDy);
    normalRough = sampleNormal ? float4(
        terrainNormal.SampleGrad(materialSampler, float3(uv, slice), uvDx, uvDy).rg,
        terrainRoughAo.SampleGrad(materialSampler, float3(uv, slice), uvDx, uvDy).rg)
        : float4(0.5, 0.5, 1.0, 1.0);
}

// One planar projection of one layer: hex-tiled near (hexAmount 1), plain
// far (0), both in the narrow band between.
void SampleTerrainProjection(float2 uv, float2 uvDx, float2 uvDy, float slice,
    bool sampleNormal, float hexAmount, out float4 albedoHeight, out float4 normalRough)
{
    albedoHeight = 0.0;
    normalRough = 0.0;
    [branch] if (hexAmount > 0.0)
        SampleTerrainHex(uv, uvDx, uvDy, slice, sampleNormal, albedoHeight, normalRough);
    [branch] if (hexAmount < 1.0)
    {
        float4 plainAlbedo, plainNormal;
        SampleTerrainPlain(uv, uvDx, uvDy, slice, sampleNormal, plainAlbedo, plainNormal);
        albedoHeight = lerp(plainAlbedo, albedoHeight, hexAmount);
        normalRough = lerp(plainNormal, normalRough, hexAmount);
    }
}

struct TerrainProjection
{
    // Top projection (terrain UV) and its tangent frame.
    float2 topUv, topDx, topDy;
    float3 tangent, bitangent, normal;
    // Side projections for cliffs, in world metres scaled to texture repeats.
    float2 sideXUv, sideXDx, sideXDy;
    float2 sideZUv, sideZDx, sideZDy;
    float3 weights; // top, x-facing, z-facing
    float hexAmount;
    // The per-position offset added to topUv (no hex tiling); regular
    // layers take it back out.
    float2 variation;
    // Past the hex-tiled range: share of a second, larger and rotated sample
    // of the top projection's albedo (SampleTerrainLayer).
    float dualScale;
};

TerrainLayerSample SampleTerrainLayer(TerrainProjection projection, uint layer,
    float uvScale, bool sampleNormal, float normalStrength)
{
    TerrainLayerSample result = (TerrainLayerSample)0;
    const float slice = (float)layer;
    const float3 n = projection.normal;
    float4 albedoHeight, normalRough;
    [branch] if (projection.weights.x > 0.0)
    {
        SampleTerrainProjection(projection.topUv * uvScale, projection.topDx * uvScale,
            projection.topDy * uvScale, slice, sampleNormal, projection.hexAmount,
            albedoHeight, normalRough);
        // Beyond the hex-tiled range one plain sample repeats every few
        // metres, and from 40-500 m away the repeats read as a grid. Blend
        // in the same texture at 0.37 of the scale, turned 37 degrees: two
        // tilings that never line up hide each other's period (albedo only;
        // the normal and roughness keep the first sample).
        [branch] if (projection.dualScale > 0.0)
        {
            const float2x2 turn = float2x2(0.7986, -0.6018, 0.6018, 0.7986);
            const float scale = 0.37 * uvScale;
            const float3 second = terrainAlbedoHeight.SampleGrad(materialSampler,
                float3(mul(turn, projection.topUv) * scale + float2(0.31, 0.67), slice),
                mul(turn, projection.topDx) * scale, mul(turn, projection.topDy) * scale).rgb;
            albedoHeight.rgb = lerp(albedoHeight.rgb, second, 0.5 * projection.dualScale);
        }
        float3 tn = UnpackTerrainNormal(normalRough.rg);
        tn.xy *= normalStrength;
        const float w = projection.weights.x;
        result.albedo += albedoHeight.rgb * w;
        result.height += albedoHeight.a * w;
        result.roughness += normalRough.b * w;
        result.occlusion += normalRough.a * w;
        result.normal += (projection.tangent * tn.x + projection.bitangent * tn.y +
            n * tn.z) * w;
    }
    // Cliffs: world-aligned projections, normals reoriented with a UDN blend
    // (Golus, "Normal Mapping for a Triplanar Shader"). No hex here; rock
    // faces vary enough and the side bands are narrow.
    [branch] if (projection.weights.y > 0.0)
    {
        SampleTerrainPlain(projection.sideXUv * uvScale, projection.sideXDx * uvScale,
            projection.sideXDy * uvScale, slice, sampleNormal, albedoHeight, normalRough);
        float3 tn = UnpackTerrainNormal(normalRough.rg);
        tn.xy *= normalStrength;
        const float side = n.x >= 0.0 ? 1.0 : -1.0;
        tn.x *= side;
        const float w = projection.weights.y;
        result.albedo += albedoHeight.rgb * w;
        result.height += albedoHeight.a * w;
        result.roughness += normalRough.b * w;
        result.occlusion += normalRough.a * w;
        result.normal += float3(n.x, tn.y + n.y, tn.x + n.z) * w;
    }
    [branch] if (projection.weights.z > 0.0)
    {
        SampleTerrainPlain(projection.sideZUv * uvScale, projection.sideZDx * uvScale,
            projection.sideZDy * uvScale, slice, sampleNormal, albedoHeight, normalRough);
        float3 tn = UnpackTerrainNormal(normalRough.rg);
        tn.xy *= normalStrength;
        const float side = n.z >= 0.0 ? 1.0 : -1.0;
        tn.x *= -side;
        const float w = projection.weights.z;
        result.albedo += albedoHeight.rgb * w;
        result.height += albedoHeight.a * w;
        result.roughness += normalRough.b * w;
        result.occlusion += normalRough.a * w;
        result.normal += float3(tn.x + n.x, tn.y + n.y, n.z) * w;
    }
    return result;
}
