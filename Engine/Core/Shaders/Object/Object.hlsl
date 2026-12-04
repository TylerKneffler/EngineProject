// Indexed object/material data and a scene-wide point-light list. Only the
// draw indices/count are push constants on Vulkan.

struct DrawConstants
{
    uint objectIndex;
    uint lightCount;
    uint drawFlags;
    // Instanced ground cover: this range's share of the placement fade and
    // thinning distances in 1/1024ths (0 = all of it).
    uint placementReach;
    // Terrain virtual texture fill (PSTerrainVirtualTexture, VSTerrainVirtualTexture):
    // the level region drawn, as world X/Z of texel (0,0) and 1 / extent
    // (TerrainVirtualTexture.cpp), and the height range mapped to depth.
    float4 virtualTextureRect;
    float4 virtualTextureDepth;
};

struct ObjectData
{
    float4x4 viewProjection;
    float4x4 sphereView;
    float4x4 world;
    float4 baseColor;
    float4 ambientUnlit;
    float4 emissiveOcclusion;
    float4 materialParams;
    float4 viewPositionAlphaCutoff;
    float4 bakedDirectional;
    float4 bakedLightDirection;
    float4 parallaxParams;
    float4 spriteUvRect;
    float4 textureUvSets0;
    float4 textureUvSets1;
    float4 skinParams;
    float4 morphParams; // target count, vertex count, editor bone, float4 stride
    float4 environmentParams;
    float4 environmentSH[9];
    float4 reflectionEnvironmentParams;
    float4 reflectionEnvironmentSH[9];
    float4x4 shadowViewProjections[4];
    float4 shadowParams;
    float4 shadowCascadeSplits;
    float4 shadowCascadeData;
    float4 shadowCameraData;
    float4 lightingClusterParams;
    float4 lightingCameraData;
    float4 portalClipPlane;
    float4 traversalClipPlane;
    uint4 lightingChannels;
    float4 subsurfaceColorWeight;
    float4 subsurfaceRadiusThickness;
    float4 subsurfaceTransmission;
    float4 blinnPhongSpecularShininess;
    float4 pmxTextureTint;
    float4 pmxSphereTint;
    float4 pmxToonTint;
    float4 pmxEdgeColor;
    float4 pmxParams;
    uint4 terrainMapMasks;
    float4 terrainLayerParams[6];
    float4 terrainMacroColors[6];
    float4 geometryFade; // dither interval, reserved, enabled
    float4 shadowCasterFade; // range, fade width, shadow pass enabled, reserved
    float4 grassAnimation; // scene time, grass enabled, reserved
    float4 textureLodParams; // near, far, maximum mip bias, enabled/shading tier
    float4 alphaLodParams; // max alpha mip bias, disable mask at far, masked coverage transmission, card edge fade
    float4 grassCapsules[8];
    // Height fog (see AtmosphereFog.hlsli); fog0.w = 0 disables it.
    float4 atmosphereFog0;
    float4 atmosphereFog1;
    float4 atmosphereFog2;
    float4 atmosphereFog3;
    float4 terrainSunShadow; // map corner x/z, 1 / extent x/z (texture slot 4)
    float4 terrainMacroMap; // map corner x/z, 1 / extent x/z (texture slot 5)
    float4 terrainMacroParams; // blend start, full distance, bound, reserved
    float4 placementFade; // start, end (instanced ground cover, see VSMain)
    float4 groundCoverColor; // terrain: cover colour, tint strength
    float4 groundCoverRange; // terrain: fade start, fade end, layer mask, root shade
    float4 placementThin; // start, end, minimum share kept (instanced ground cover)
    // Terrain trails (TerrainManager trails; TerrainTrailSample), texture slot 3.
    float4 terrainTrailGrid;   // bin grid origin x, z (manager space), 1 / bin size, bins x
    uint4 terrainTrailKeys;    // bins z, list offset, segment offset, texture width (0 = off)
    float4 terrainTrailOffset; // xy: the manager's world position x, z
    float4 terrainSteep;       // volume chunks on a paint map: steep start, end, layer, on
    float4 terrainTrailReserved; // terrain virtual texture: level-0 texel (m), levels, texels per side, on
    // x = the view's mip bias (<= 0) while TAA upscales it from a lower
    // render size, so textures keep the output's sharpness; yzw reserved.
    float4 viewTextureParams;
    // Shadow atlas tiles: x = each cascade's tile (3 bits per cascade); y, z
    // = refresh blend slots (cascade + 8 * previous tile, -1 idle); w = rows.
    float4 shadowAtlasTiles;
    // Per blend slot: clip offset to the previous image (xyz), new weight (w).
    float4 shadowRefreshBlend[2];
    // Near/far cell handover (Rendering/CellHandover.h): cells as packed uints;
    // grid and role in viewTextureParams.yzw.
    uint4 handoverCells[3];
};

struct SceneLightData
{
    float4 positionRange;
    float4 colorIntensity;
    float4 params;
    float4 directionCone;
    float4 attenuation;
    float4 cookieRight;
    float4 cookieUp;
    float4 photometry;
};

struct InstanceTransform { float4 row0; float4 row1; float4 row2; };
struct PersistentInstance { float4 row0; float4 row1; float4 row2; uint4 identity; };

#ifdef VULKAN
[[vk::push_constant]] DrawConstants draw;
[[vk::binding(7, 0)]] StructuredBuffer<SceneLightData> sceneLights;
[[vk::binding(8, 0)]] StructuredBuffer<ObjectData> objects;
[[vk::binding(9, 0)]] StructuredBuffer<float4x4> boneMatrices;
[[vk::binding(11, 0)]] StructuredBuffer<float4> morphDeltas;
[[vk::binding(12, 0)]] StructuredBuffer<float4> morphWeights;
[[vk::binding(46, 0)]] StructuredBuffer<InstanceTransform> meshInstances;
[[vk::binding(47, 0)]] StructuredBuffer<PersistentInstance> persistentInstances;
[[vk::binding(48, 0)]] StructuredBuffer<uint> screenOcclusion;
[[vk::binding(0, 0)]] Texture2D baseColorMap;
[[vk::binding(1, 0)]] Texture2D metallicRoughnessMap;
[[vk::binding(2, 0)]] Texture2D normalMap;
[[vk::binding(3, 0)]] Texture2D occlusionMap;
[[vk::binding(4, 0)]] Texture2D emissiveMap;
[[vk::binding(5, 0)]] Texture2D heightMap;
[[vk::binding(10, 0)]] Texture2D environmentMap;
[[vk::binding(13, 0)]] Texture2D<float> shadowMap;
[[vk::binding(14, 0)]] Texture2D brdfIntegrationLut;
[[vk::binding(15, 0)]] StructuredBuffer<uint2> clusteredLightGrid;
[[vk::binding(16, 0)]] StructuredBuffer<uint> clusteredLightIndices;
[[vk::binding(17, 0)]] Texture2D cookie0;
[[vk::binding(18, 0)]] Texture2D cookie1;
[[vk::binding(19, 0)]] Texture2D cookie2;
[[vk::binding(20, 0)]] Texture2D cookie3;
[[vk::binding(21, 0)]] Texture2D ies0;
[[vk::binding(22, 0)]] Texture2D ies1;
[[vk::binding(23, 0)]] Texture2D ies2;
[[vk::binding(24, 0)]] Texture2D ies3;
[[vk::binding(25, 0)]] Texture2D subsurfaceThicknessMap;
[[vk::binding(26, 0)]] Texture2D sphereMap;
[[vk::binding(27, 0)]] Texture2D toonMap;
// Terrain layer arrays (logical texture slots 12-14); slice = painted layer.
[[vk::binding(28, 0)]] Texture2DArray terrainAlbedoHeight;
[[vk::binding(29, 0)]] Texture2DArray terrainNormal;
[[vk::binding(30, 0)]] Texture2DArray terrainRoughAo;
// Paint map (logical slot 15): slice 0 = layer weights 0-3, slice 1 = 4-5.
[[vk::binding(31, 0)]] Texture2DArray terrainPaint;
[[vk::binding(6, 0)]] SamplerState materialSampler;
#else
cbuffer DrawBuffer : register(b0)
{
    DrawConstants draw;
};
Texture2D baseColorMap         : register(t0);
Texture2D metallicRoughnessMap : register(t1);
Texture2D normalMap            : register(t2);
Texture2D occlusionMap         : register(t3);
Texture2D emissiveMap          : register(t4);
Texture2D heightMap            : register(t5);
Texture2D environmentMap       : register(t9);
Texture2D<float> shadowMap      : register(t12);
Texture2D brdfIntegrationLut    : register(t13);
StructuredBuffer<uint2> clusteredLightGrid : register(t14);
StructuredBuffer<uint> clusteredLightIndices : register(t15);
Texture2D cookie0 : register(t16); Texture2D cookie1 : register(t17);
Texture2D cookie2 : register(t18); Texture2D cookie3 : register(t19);
Texture2D ies0 : register(t20); Texture2D ies1 : register(t21);
Texture2D ies2 : register(t22); Texture2D ies3 : register(t23);
Texture2D subsurfaceThicknessMap : register(t24);
Texture2D sphereMap : register(t25);
Texture2D toonMap : register(t26);
// Terrain layer arrays (logical texture slots 12-14); slice = painted layer.
Texture2DArray terrainAlbedoHeight : register(t27);
Texture2DArray terrainNormal : register(t28);
Texture2DArray terrainRoughAo : register(t29);
Texture2DArray terrainPaint : register(t30);
// Terrain virtual texture (logical slots 24-26, t31-t33; DX12): the blended
// layer material on a clipmap around the camera, slice = level.
Texture2DArray terrainVtAlbedo : register(t31);
Texture2DArray terrainVtNormal : register(t32);
Texture2DArray terrainVtMean : register(t33);
#define TERRAIN_VIRTUAL_TEXTURE 1
StructuredBuffer<SceneLightData> sceneLights : register(t6);
StructuredBuffer<ObjectData> objects : register(t7);
StructuredBuffer<float4x4> boneMatrices : register(t8);
StructuredBuffer<float4> morphDeltas : register(t10);
StructuredBuffer<float4> morphWeights : register(t11);
StructuredBuffer<InstanceTransform> meshInstances : register(t45);
StructuredBuffer<PersistentInstance> persistentInstances : register(t46);
StructuredBuffer<uint> screenOcclusion : register(t47);
SamplerState materialSampler : register(s0);
#endif

#include "../SkinDeformation.hlsli"

// Screen-space ambient occlusion (Shaders/AmbientOcclusion/AmbientOcclusion.hlsl,
// structured slot 47). The buffer holds the main view's previous-frame AO
// at half resolution behind a header with the camera it was computed from:
// project the surface through that camera, filter the four nearest texels
// whose stored view depth matches, and fall back to 1 (unoccluded) off
// screen, on disocclusion, or when the header is not valid (AO off or a
// one-element placeholder bound).
float ScreenAmbientOcclusion(float3 worldPos)
{
    [branch] if (asfloat(screenOcclusion[11]) < 0.5)
        return 1.0;
    const float3 offset = worldPos - asfloat(uint3(screenOcclusion[0], screenOcclusion[1],
        screenOcclusion[2]));
    const float w = dot(offset, asfloat(uint3(screenOcclusion[12], screenOcclusion[13],
        screenOcclusion[14])));
    if (w <= 0.05)
        return 1.0;
    const float2 ndc = float2(
        asfloat(screenOcclusion[3]) * dot(offset, asfloat(uint3(screenOcclusion[4],
            screenOcclusion[5], screenOcclusion[6]))),
        asfloat(screenOcclusion[7]) * dot(offset, asfloat(uint3(screenOcclusion[8],
            screenOcclusion[9], screenOcclusion[10])))) / w;
    const float2 uv = ndc * float2(0.5, -0.5) + 0.5;
    if (any(uv < 0.0) || any(uv > 1.0))
        return 1.0;
    const uint packedExtent = screenOcclusion[15];
    const int2 extent = int2(packedExtent & 0xFFFFu, packedExtent >> 16);
    // A depth-matched 3x3 tent around the nearest half-resolution texel. The
    // AO pass rotates its two slices per pixel with interleaved gradient
    // noise, which is only uniform over 3x3 neighbourhoods; a bilinear 2x2
    // lookup let its diagonal structure through as dark stripes wherever the
    // temporal history is rejected (wind-moved leaves and fronds).
    const float2 texel = uv * float2(extent) - 0.5;
    const int2 base = int2(floor(texel + 0.5));
    float occlusion = 0.0, weight = 0.0;
    [unroll] for (int dy = -1; dy <= 1; ++dy)
    [unroll] for (int dx = -1; dx <= 1; ++dx)
    {
        const int2 coordinate = clamp(base + int2(dx, dy), int2(0, 0), extent - 1);
        const uint packed = screenOcclusion[16u + uint(coordinate.y * extent.x + coordinate.x)];
        const float storedDepth = f16tof32(packed >> 16);
        const float tent = (dx == 0 ? 2.0 : 1.0) * (dy == 0 ? 2.0 : 1.0);
        const float match = abs(storedDepth - w) <= 0.04 * w + 0.1 ? tent : 0.0;
        occlusion += match * f16tof32(packed & 0xFFFFu);
        weight += match;
    }
    return weight > 0.05 ? saturate(occlusion / weight) : 1.0;
}

float SampleCookie(uint index, float2 uv)
{
    if (index == 1u) return cookie0.Sample(materialSampler, uv).r;
    if (index == 2u) return cookie1.Sample(materialSampler, uv).r;
    if (index == 3u) return cookie2.Sample(materialSampler, uv).r;
    if (index == 4u) return cookie3.Sample(materialSampler, uv).r;
    return 1.0;
}

// Directional light cookie (Light::cookieTexture): projected along the light
// over world space, scrolled by cookieRight.w / cookieUp.w (Light::
// cookieScrollSpeed). Cloud shadows (.md/todo.md Foliage Phase 3) are a tiling
// cookie on the sun. Every lighting path that takes the sun calls this, so
// terrain, grass, foliage and objects darken together.
float DirectionalCookie(SceneLightData light, float3 worldPos)
{
    const uint index = (uint)light.photometry.x;
    if (index == 0u) return 1.0;
    const float2 uv = float2(dot(worldPos, light.cookieRight.xyz),
        dot(worldPos, light.cookieUp.xyz)) / max(light.photometry.z, 0.001) + 0.5 +
        float2(light.cookieRight.w, light.cookieUp.w);
    return SampleCookie(index, uv);
}

// The sun's cookie for draws that light by objectData.bakedDirectional (the
// terrain paths): w is the sun's light index + 1.
float SunCookie(ObjectData objectData, float3 worldPos)
{
    return objectData.bakedDirectional.w > 0.5
        ? DirectionalCookie(sceneLights[(uint)objectData.bakedDirectional.w - 1u], worldPos) : 1.0;
}

float SampleIes(uint index, float cosine)
{
    float2 uv = float2(acos(clamp(cosine, -1.0, 1.0)) / 3.14159265, 0.5);
    if (index == 1u) return ies0.Sample(materialSampler, uv).r;
    if (index == 2u) return ies1.Sample(materialSampler, uv).r;
    if (index == 3u) return ies2.Sample(materialSampler, uv).r;
    if (index == 4u) return ies3.Sample(materialSampler, uv).r;
    return 1.0;
}

uint ResolveObjectIndex(uint instanceId)
{
    // Root SRVs for inactive paths can be a one-record placeholder. Do not
    // flatten these branches into speculative reads of instanceId+1/+2.
    [branch] if ((draw.drawFlags & 0x13080000u) == 0u)
        return draw.objectIndex;
    [branch] if ((draw.drawFlags & 0x00080000u) != 0u)
        return draw.objectIndex+asuint(meshInstances[instanceId+1].row0.x);
    [branch] if ((draw.drawFlags & 0x01000000u) != 0u)
        return draw.objectIndex + asuint(meshInstances[instanceId * 2 + 2].row0.x);
    [branch] if ((draw.drawFlags & 0x02000000u) != 0u)
        return draw.objectIndex + asuint(meshInstances[instanceId * 2 + 1].row0.x);
    return draw.objectIndex + asuint(meshInstances[instanceId + 1].row0.x);
}

// Occlusion debug mark written by InstanceCull.hlsl (ENGINE_OCCLUSION_DEBUG):
// row0.z of the same record ResolveObjectIndex reads. Explicit-mesh records
// carry other data there and are never marked.
bool ResolveOcclusionMark(uint instanceId)
{
    [branch] if ((draw.drawFlags & 0x00080000u) != 0u)
        return asuint(meshInstances[instanceId+1].row0.z) != 0u;
    [branch] if ((draw.drawFlags & 0x13080000u) == 0u ||
        (draw.drawFlags & 0x03000000u) != 0u)
        return false;
    return asuint(meshInstances[instanceId + 1].row0.z) != 0u;
}

#include "../GrassWind.hlsli"
#include "../AtmosphereFog.hlsli"
// ApplyObjectAtmosphereFog follows the directional shadow functions below.
#ifdef GRASS_CAPSULE_INTERACTION
#include "../GrassFootBend.hlsli"
#endif

// Shared by the grass surface shader and the terrain under ground cover
// (Terrain::GroundCover), so both carry the same dry/lush meadow pattern.
// How green a colour is: 1 for blades and leaves, 0 for petals, seed heads
// and straw tips, which keep their authored colour and flat shading.
float GrassLeafiness(float3 color)
{
    // Relative to the colour's brightness, so dark, realistic greens count as
    // leafy as much as bright ones (an absolute difference halved it when the
    // plant palette was darkened).
    return saturate((color.g - max(color.r, color.b)) / max(color.g, 1.0e-4) * 3.0);
}

// Broad dry/lush meadow patches (11 m period), without per-clump jitter.
float3 GrassPatchVariation(float3 color, float3 position)
{
    float leafy = GrassLeafiness(color);
    if (leafy <= 0.0) return color;
    float dry = saturate(GrassWindPerlin(position.xz / 11.0, 0x51ed270bu) * .9 + .05);
    float luminance = dot(color, float3(.2126, .7152, .0722));
    float3 straw = luminance * float3(1.3, 1.05, .4);
    return lerp(color, lerp(color, straw, dry * .35), leafy);
}

// Grass drawn into the terrain itself, for where the blades thin out and
// beyond them (.md/todo.md, Landscape demo expectations: grass cover). The
// ground is shaded as a layer of tufts ~0.3 m deep instead of a flat tint:
// four parallax shells through a procedural tuft height field. A view ray
// that reaches a shell inside a tuft stops there, so tufts hide the ground
// behind them at grazing angles and show dark gaps seen from above, the way
// the blade field does. Returns a multiplier on the cover colour: dark at
// the roots, lighter and a little yellower at the tips.
float GrassTuftHeight(float2 position, float bladeDetail)
{
    const float clump = GrassWindPerlin(position * 1.9, 0x2c9277b5u);       // ~0.5 m tufts
    const float blades = GrassWindPerlin(position * 9.0, 0x6a09e667u);      // blade-scale breakup
    return saturate(0.7 + 0.9 * clump + 0.3 * blades * bladeDetail);
}

float3 GrassGroundShells(float3 worldPos, float3 toCamera, float3 normal, float footprint)
{
    const float depth = 0.3;
    const float cosine = saturate(dot(toCamera, normal));
    // How far the view ray travels over the ground per metre it climbs; capped
    // so grazing pixels do not sample far outside their own patch.
    const float2 slide = toCamera.xz / max(cosine, 0.12) * depth;
    // Each octave fades out before it gets smaller than a pixel (no shimmer).
    const float bladeDetail = saturate(1.0 - footprint * 6.0);
    const float resolved = saturate(1.0 - footprint * 1.4);
    float level = 0.0;
    [unroll] for (int shell = 1; shell <= 4; ++shell)
    {
        const float height = shell * 0.25;
        // Higher shells are nearer the camera along the ray, so the last hit wins.
        if (GrassTuftHeight(worldPos.xz + slide * height, bladeDetail) >= height)
            level = height;
    }
    const float3 traced = lerp(float3(0.42, 0.45, 0.42), float3(1.22, 1.16, 0.92), level);
    // Unresolved, the shells average out: mostly tips at grazing angles,
    // roots and gaps from above.
    const float grazing = 1.0 - cosine;
    const float3 mean = lerp(float3(0.84, 0.85, 0.8), float3(1.14, 1.1, 0.9), grazing * sqrt(grazing));
    // A ray skimming the field always ends in the top of some tuft; four
    // samples miss most of them, so toward the horizon the result goes to
    // the tips (a meadow seen at eye level shows no ground at all).
    const float skim = smoothstep(0.8, 0.98, grazing);
    return lerp(lerp(mean, traced, resolved), float3(1.16, 1.12, 0.9) * (0.93 + 0.14 * level), skim);
}

// The wind over grass too far off for its blades to be seen, as the light
// changing on a leaning field: blades leaning toward the camera show their lit
// sides and tips (lighter, yellower), leaning away their roots (darker).
// Two scales of the same wind:
//  - the gust fronts of ApplyGrassWind (18 m along the wind, same field and
//    speed), which match the blades where they end but shrink below a pixel
//    and stop visibly moving a few hundred metres out, so they fade with the
//    pixel footprint (they would only shimmer there);
//  - gust patches (GrassWindPatchSize, much larger and faster, as gusts sweep
//    a field seen from afar), which also group the fronts. Seen at grazing
//    angles a lean shows more, so the far field's sheen is stronger.
// footprint: ground metres per pixel (geometric mean of the axes).
// Returns a multiplier on the cover colour.
static const float GrassWindPatchSize = 140.0;  // metres along the wind
static const float GrassWindPatchSpeed = 4.0;   // times the front speed

float3 GrassGroundWind(float3 worldPos, float sceneTime, float3 toCamera, float footprint)
{
    const float direction = radians(GrassWindDirectionDegrees);
    const float2 wind = float2(cos(direction), sin(direction));
    const float speed = sceneTime * max(0.0, GrassWindSpeed) * 2.0;
    // Gust patches: a broad, slower-varying field moving downwind faster.
    const float2 patchCoordinate = GrassWindFrontCoordinate(
        worldPos.xz - wind * (speed * GrassWindPatchSpeed), wind, GrassWindPatchSize) * float2(1.0, 2.5);
    const float patch = clamp(1.6 * GrassWindPerlin(patchCoordinate, GrassWindSeed ^ 0x6a09e667u), -1.0, 1.0);
    // Fronts, grouped by the patches (gusts come in groups), faded once a
    // front is only a few pixels deep.
    const float2 coordinate = GrassWindFrontCoordinate(worldPos.xz - wind * speed, wind, GrassWindWaveSize);
    const float fine = 1.0 - smoothstep(0.12 * GrassWindWaveSize, 0.45 * GrassWindWaveSize, footprint);
    const float front = clamp(2.1 * .85 * GrassWindPerlin(coordinate, GrassWindSeed), -1.0, 1.0) * .7 *
        fine * (0.65 + 0.35 * patch);
    // Patches take over where the fronts fade (near, the blades show them).
    const float far = smoothstep(0.5, 6.0, footprint);
    const float gust = front + patch * lerp(0.25, 0.75, far);
    const float2 view = toCamera.xz;
    const float viewLength = length(view);
    const float facing = viewLength > 1e-4 ? dot(wind, view / viewLength) : 0.0;
    const float grazing = lerp(1.0, 1.7, saturate(1.0 - abs(toCamera.y) * 4.0));
    const float lean = gust * facing * GrassWindStrength * grazing;
    const float light = .34 * lean + .12 * abs(gust) * grazing - .06;
    return float3(1.0 + light, 1.0 + light, 1.0 + light - .5 * max(light, 0.0));
}

#ifdef GRASS_SURFACE_SHADING
// Meadow colour variation keyed to the placement root (stable under wind):
// broad dry/lush patches plus a per-clump brightness and hue jitter.
float3 GrassColorVariation(float3 color, float3 root)
{
    float leafy = GrassLeafiness(color);
    if (leafy <= 0.0) return color;
    float dry = saturate(GrassWindPerlin(root.xz / 11.0, 0x51ed270bu) * .9 + .05);
    uint clumpHash = GrassWindHash(int2(floor(root.xz * 4.0)), 0x2545f491u);
    float brightness = lerp(.86, 1.14, (float)(clumpHash & 255u) / 255.0);
    float hue = (float)((clumpHash >> 8) & 255u) / 255.0 - .5;
    float luminance = dot(color, float3(.2126, .7152, .0722));
    float3 straw = luminance * float3(1.3, 1.05, .4);
    float3 varied = lerp(color, straw, dry * .35);
    varied *= brightness * float3(1.0 + hue * .16, 1.0, 1.0 - hue * .2);
    return lerp(color, varied, leafy);
}
#endif

// Near/far cell handover progress of a placement's cell (CellHandover.h);
// fallback when the cell is not listed. The vertex shader packs it into the
// instance LOD distance (ReadInstanceLodDistance).
static const float HandoverPackStep = 4096.0;
float HandoverProgress(ObjectData data, float3 worldPosition, float fallback)
{
    const int2 cell = int2(floor((worldPosition.xz - data.viewTextureParams.yz) *
        abs(data.viewTextureParams.w)));
    // CellHandover: an 11 x 11 grid of 3-bit cells around the camera's cell,
    // packed bit after bit (a cell may straddle two uints; CellHandover::Value).
    if (abs(cell.x) > 5 || abs(cell.y) > 5) return fallback;
    const uint index = uint((cell.y + 5) * 11 + cell.x + 5);
    const uint bit = index * 3u, word = bit >> 5u, shift = bit & 31u;
    uint value = data.handoverCells[word >> 2u][word & 3u] >> shift;
    [branch] if (shift > 29u)
        value |= data.handoverCells[(word + 1u) >> 2u][(word + 1u) & 3u] << (32u - shift);
    value &= 7u;
    return value == 7u ? fallback : (float)value / 6.0;
}
// Per-placement switch distance jitter, as a share (see VSMain). Keep in
// step with InstanceCull.hlsl and SceneRendering.cpp InstanceLodJitter.
#define InstanceLodJitter 0.08
float InstanceLodJitterHash(float3 root)
{
    const float3 cell = floor(root * 4.0);
    return frac(sin(dot(cell, float3(12.9898, 78.233, 37.719))) * 43758.5453);
}

// Review position (ObjectData skinParams.w packed as -(1 + position); C++
// ScreenCoverage.h ReviewLodPosition): the distance at which a placement with
// switches `first` and `second` shows that point of its level scale. A node
// (0, 1, 2) sits just outside a dissolve, so it shows one level whole; between
// two nodes the distance crosses that switch's dissolve (half-width
// ReviewLodFadeWidth, as InstanceLodFadeWidth uses in review), so the
// placement shows the real transition at that progress. Chains of two
// (second unused, >= 1e19) stop at their last level.
float ReviewLodFadeWidth(float switchDistance)
{
    return clamp(switchDistance * 0.06, 0.5, switchDistance * 0.5);
}
float ReviewLodDistance(float position, float first, float second)
{
    const float last = second >= 1.0e19 ? 1.0 : 2.0;
    const float p = clamp(position, 0.0, last);
    const float w1 = ReviewLodFadeWidth(first);
    if (p <= 1.0) return lerp(first - w1, first + w1, p);
    const float w2 = ReviewLodFadeWidth(second);
    return lerp(second - w2, second + w2, p - 1.0);
}


float3 TerrainSkyAmbient(ObjectData objectData, float3 normal);   // below (environment SH)

// Box facades (Material::facadeBays; texture flag 8388608, the grid in the
// PMX sphere tint lane: metres per repeat, bays and storeys per repeat, tint
// variation). The mesh is a unit box (pivot at its base centre) scaled per
// placement: the facade is laid out in the placement's own frame, a whole
// number of bays across each wall from its left corner and storeys up from
// its base, so window columns end at the box's edges and floors at the
// ground whatever the box's size or heading. Each building shifts the
// pattern by whole bays and storeys and takes its own brightness, so
// neighbours made from one texture differ.
void BoxFacadeMapping(float4 grid, float3 position, float3 normal, InstanceTransform instance,
    out float2 facadeUv, out float3 right, out float3 tint)
{
    const float3 scale = float3(length(float3(instance.row0.x, instance.row1.x, instance.row2.x)),
        length(float3(instance.row0.y, instance.row1.y, instance.row2.y)),
        length(float3(instance.row0.z, instance.row1.z, instance.row2.z)));
    const float repeatMetres = max(grid.x, 0.01);
    const float bays = max(grid.y, 1.0), storeys = max(grid.z > 0.0 ? grid.z : grid.y, 1.0);
    // Per building, not per box: a building's boxes (its footprint split
    // into rectangles, build_city_blockout.py) share their base and their
    // height, which carries a per-building roof jitter, so three hashes of
    // those give every part of one building the same variation.
    const float2 building = float2(instance.row1.w, scale.y);
    const float3 hash = frac(sin(float3(dot(building, float2(12.9898, 78.233)),
        dot(building, float2(39.3468, 11.1351)), dot(building, float2(73.156, 52.235)))) * 43758.5453);
    tint = 1.0 + (hash.z * 2.0 - 1.0) * grid.w;
    if (abs(normal.y) > 0.5)
    {
        // Roof and floor: plain metres (the walls' vertex alpha masks the
        // facade off them).
        right = float3(1.0, 0.0, 0.0);
        facadeUv = float2((position.x + 0.5) * scale.x, (position.z + 0.5) * scale.z) / repeatMetres;
        return;
    }
    // Looking at the wall: right along it, up the box.
    right = normalize(cross(float3(0.0, 1.0, 0.0), normal));
    const float across = saturate(dot(position, right) + 0.5);
    const float width = abs(right.x) * scale.x + abs(right.z) * scale.z;
    const float wallBays = max(1.0, round(width / (repeatMetres / bays)));
    const float u = (across * wallBays + floor(hash.x * bays)) / bays;
    const float v = (position.y * scale.y / (repeatMetres / storeys) + floor(hash.y * storeys)) / storeys;
    // Images run down from v = 0: up the wall is decreasing v.
    facadeUv = float2(u, -v);
}

// Octahedral tree impostors (Material::impostorBillboard): flag 1024 with the
// mask flag 32. 1024 alone is vertexAlphaMasksTextures (opaque materials).
bool IsImpostorFlags(uint flags)
{
    return (flags & 1056u) == 1056u;
}

void VSMain(
    float3 pos : POSITION,
    float3 normal : NORMAL,
    float2 uv : TEXCOORD,
    float4 tangent : TANGENT,
    float2 uv1 : TEXCOORD1,
    float4 color : COLOR,
    float4 joints0 : JOINTS0,
    float4 weights0 : WEIGHTS0,
    float4 joints1 : JOINTS1,
    float4 weights1 : WEIGHTS1,
    float4 uvChannels0 : TEXCOORD3,
    float4 uvChannels1 : TEXCOORD4,
    float4 uvChannels2 : TEXCOORD5,
    float4 uvChannels3 : TEXCOORD6,
    float4 uvChannels4 : TEXCOORD7,
    float4 sdefCenterAndMode : TEXCOORD8,
    float4 sdefRadius0 : TEXCOORD9,
    float4 sdefRadius1 : TEXCOORD10,
    uint vertexId : SV_VertexID,
    uint instanceId : SV_InstanceID,
    out float4 oPos : SV_POSITION,
    out float3 oWorldPos : TEXCOORD2,
    out float3 oNormal : NORMAL,
    out float2 oUv : TEXCOORD,
    out float2 oUv1 : TEXCOORD1,
    out float4 oColor : COLOR,
    out float4 oTangent : TANGENT,
    out float4 oUvChannels0 : TEXCOORD3,
    out float4 oUvChannels1 : TEXCOORD4,
    out float4 oUvChannels2 : TEXCOORD5,
    out float4 oUvChannels3 : TEXCOORD6,
    out float4 oUvChannels4 : TEXCOORD7,
    out nointerpolation uint oObjectIndex : TEXCOORD11,
    out float oInstanceLodDistance : TEXCOORD12,
    // Prepass visibility (PSFoliageIdMain): pool index + 1, 0 off the pool.
    out nointerpolation uint oPlacement : TEXCOORD13)
{
    oObjectIndex = ResolveObjectIndex(instanceId);
    ObjectData objectData = objects[oObjectIndex];
    oInstanceLodDistance = -1.0;
    oPlacement = 0u;
    float4 localPosition = float4(pos, 1.0);
    float3 localNormal = normal;
    float3 localTangent = tangent.xyz;
    float3 grassRoot = float3(0, 0, 0);
    float3 grassUp = float3(0, 1, 0);
    float3 grassScaleRow = float3(1, 0, 0);
    // Octahedral impostors (below): the crown centre (uvChannels2.xyz) and the
    // placement's own X axis, through the instance transform.
    float3 octahedralCenter = uvChannels2.xyz;
    float3 instanceAxisX = float3(1, 0, 0);
    bool facadeMapped = false;
    float2 facadeUv = 0.0;
    float3 facadeTint = 1.0;
    [branch] if ((draw.drawFlags & 0x20000000u) != 0u)
    {
        InstanceTransform instance = meshInstances[(draw.drawFlags & 0x01000000u) != 0u ? instanceId * 2 + 1 :
            ((draw.drawFlags & 0x02000000u) != 0u ? instanceId * 2 : instanceId)];
        [branch] if((draw.drawFlags & 0x00080000u) != 0u)
        {
            PersistentInstance placement=persistentInstances[asuint(meshInstances[instanceId+1].row0.y)];
            oPlacement = asuint(meshInstances[instanceId+1].row0.y) + 1u;
            instance.row0=placement.row0; instance.row1=placement.row1; instance.row2=placement.row2;
        }
        grassRoot = float3(instance.row0.w, instance.row1.w, instance.row2.w);
        grassUp = float3(instance.row0.y, instance.row1.y, instance.row2.y);
        grassScaleRow = instance.row0.xyz;
        instanceAxisX = float3(instance.row0.x, instance.row1.x, instance.row2.x);
        octahedralCenter = float3(dot(instance.row0, float4(octahedralCenter, 1.0)),
            dot(instance.row1, float4(octahedralCenter, 1.0)),
            dot(instance.row2, float4(octahedralCenter, 1.0)));
        [branch] if (((uint)objectData.materialParams.w & 8388608u) != 0u)
        {
            facadeMapped = true;
            BoxFacadeMapping(objectData.pmxSphereTint, pos, normal, instance, facadeUv, localTangent, facadeTint);
        }
        localPosition = float4(dot(instance.row0, localPosition),
            dot(instance.row1, localPosition), dot(instance.row2, localPosition), 1.0);
        // Normals by the cofactor matrix (det * inverse transpose), so they stay
        // perpendicular under a per-axis stretch; the sign of det keeps them
        // outward under a mirror. Made unit length here (morph deltas add to it).
        {
            const float3 c0 = float3(instance.row0.x, instance.row1.x, instance.row2.x);
            const float3 c1 = float3(instance.row0.y, instance.row1.y, instance.row2.y);
            const float3 c2 = float3(instance.row0.z, instance.row1.z, instance.row2.z);
            const float3 c12 = cross(c1, c2);
            const float detSign = dot(c0, c12) < 0.0 ? -1.0 : 1.0;
            localNormal = detSign * (c12 * localNormal.x + cross(c2, c0) * localNormal.y +
                cross(c0, c1) * localNormal.z);
            const float normalLengthSq = dot(localNormal, localNormal);
            localNormal = normalLengthSq > 1e-20 ? localNormal * rsqrt(normalLengthSq) : localNormal;
        }
        localTangent = float3(dot(instance.row0.xyz, localTangent),
            dot(instance.row1.xyz, localTangent), dot(instance.row2.xyz, localTangent));
    }
    float4 localUv = float4(uv, uv1);
    float4 fullUv0 = float4(uv, uvChannels0.zw);
    float4 fullUv1 = float4(uv1, uvChannels1.zw);
    float4 fullUv2 = uvChannels2;
    float4 fullUv3 = uvChannels3;
    float4 fullUv4 = uvChannels4;
    uint activeMorphCount = (uint)objectData.morphParams.x;
    uint morphVertexCount = (uint)objectData.morphParams.y;
    uint morphStride = (uint)objectData.morphParams.w;
    [loop] for (uint active = 0; active < activeMorphCount; ++active)
    {
        float2 morph = morphWeights[active].xy;
        uint target = (uint)morph.x;
        float weight = morph.y;
        uint base = (target * morphVertexCount + vertexId) * morphStride;
        localPosition.xyz += morphDeltas[base].xyz * weight;
        if (morphStride >= 3)
        {
            localNormal += morphDeltas[base + 1].xyz * weight;
            localTangent += morphDeltas[base + 2].xyz * weight;
        }
        if (morphStride >= 4)
            localUv += morphDeltas[base + 3] * weight;
        if (morphStride >= 9)
        {
            fullUv0.zw += morphDeltas[base + 4].zw * weight;
            fullUv1.zw += morphDeltas[base + 5].zw * weight;
            fullUv2 += morphDeltas[base + 6] * weight;
            fullUv3 += morphDeltas[base + 7] * weight;
            fullUv4 += morphDeltas[base + 8] * weight;
        }
    }
    // Terrain geomorph (VolumeTerrain ApplyGeomorphTargets): a volume chunk's
    // vertex moves to the next coarser level's surface over 60-88 % of its
    // level's range, so the level swap happens between matching shapes.
    // uvChannels3.z: height to the coarse surface; .w: the switch distance
    // (negative: coarse surface faces down); uvChannels0.xy: coarse normal x, z.
    [branch] if (objectData.terrainSteep.w > 0.5 && uvChannels3.w != 0.0)
    {
        const float switchDistance = abs(uvChannels3.w);
        const float3 placed = mul(objectData.world, localPosition).xyz;
        // Complete by 0.88 of the switch: the level swaps 10 % either side of
        // it (VolumeTerrain::LevelAt hysteresis), finer at 0.9.
        const float morph = smoothstep(switchDistance * 0.6, switchDistance * 0.88,
            length(placed - objectData.viewPositionAlphaCutoff.xyz));
        localPosition.y += uvChannels3.z * morph;
        const float coarseY = sqrt(saturate(1.0 - dot(uvChannels0.xy, uvChannels0.xy))) * sign(uvChannels3.w);
        localNormal = lerp(localNormal, float3(uvChannels0.x, coarseY, uvChannels0.y), morph);
    }
    if (dot(localNormal, localNormal) > 0.000001)
        localNormal = normalize(localNormal);
    if (dot(localTangent, localTangent) > 0.000001)
        localTangent = normalize(localTangent);
    uint jointCount = (uint)objectData.skinParams.y;
    if (jointCount > 0)
    {
        uint paletteOffset = (uint)objectData.skinParams.x;
        SkinDeform(localPosition, localNormal, localTangent,
            joints0, weights0, joints1, weights1, sdefCenterAndMode,
            sdefRadius0, sdefRadius1, paletteOffset, jointCount);
        localNormal = normalize(localNormal);
        if (dot(localTangent, localTangent) > 0.0001)
            localTangent = normalize(localTangent);
    }
    // Resolve world space first, then use the shared view-projection matrix.
    // Adjacent terrain patches can own different transforms while still
    // producing bit-identical clip positions along their common border.
    float4 worldPosition = mul(objectData.world, localPosition);
    // Instanced LOD bands choose a band per placement (see ApplyGeometryFade):
    // every vertex of a placement carries the distance to its origin, so the
    // interpolated value is constant across it. With screen coverage
    // (geometryFade.w 5) a placement scaled by s covers s times the pixels,
    // so its distance counts as distance / s; InstanceCull.hlsl (bit 32)
    // divides the same way.
    if ((draw.drawFlags & 0x20000000u) != 0u && objectData.geometryFade.w >= 4.0)
    {
        const float3 placementRoot = mul(objectData.world, float4(grassRoot, 1.0)).xyz;
        oInstanceLodDistance = length(placementRoot - objectData.viewPositionAlphaCutoff.xyz);
        // Each placement switches at its own distance, up to InstanceLodJitter
        // either side of the layer's (a hash of where it stands), so a
        // forest's switches scatter through it instead of sweeping it as one
        // front the eye follows (user, 2026-11-27). InstanceCull.hlsl and
        // SceneRendering widen their tile tests by the same share.
        oInstanceLodDistance *= 1.0 + InstanceLodJitter * (InstanceLodJitterHash(placementRoot) * 2.0 - 1.0);
        // 5 and 7 are the screen-coverage variants of 4 (instanced bands)
        // and 6 (ground cover with a detail level per placement).
        if ((objectData.geometryFade.w >= 4.5 && objectData.geometryFade.w < 5.5) ||
            objectData.geometryFade.w >= 6.5)
            oInstanceLodDistance /= clamp(length(grassScaleRow), 0.25, 4.0);
        if (objectData.skinParams.w < 0.0)
            oInstanceLodDistance = ReviewLodDistance(-objectData.skinParams.w - 1.0,
                objectData.geometryFade.y, objectData.geometryFade.z);
    }
    // Near/far cell handover (Rendering/CellHandover.h): this placement's
    // cell's progress, packed into the LOD distance (ReadInstanceLodDistance).
    [branch] if ((draw.drawFlags & 0x20000000u) != 0u && objectData.viewTextureParams.w != 0.0 &&
        objectData.shadowCasterFade.z < 0.5)
    {
        const float3 root = mul(objectData.world, float4(grassRoot, 1.0)).xyz;
        const bool nearRole = objectData.viewTextureParams.w > 0.0;
        const float progress = HandoverProgress(objectData, root, nearRole ? 1.0 : 0.0);
        [branch] if (nearRole ? progress < 0.999 : progress > 0.001)
        {
            const float distance = oInstanceLodDistance >= 0.0 ? oInstanceLodDistance
                : length(root - objectData.viewPositionAlphaCutoff.xyz);
            oInstanceLodDistance = min(distance, 4095.0) + HandoverPackStep * (1.0 + round(progress * 62.0));
        }
    }
    // Detail view occlusion debug: -2 marks a placement the cull would hide.
    [branch] if (objectData.morphParams.z < -50.0 && ResolveOcclusionMark(instanceId))
        oInstanceLodDistance = -2.0;
    // Instanced ground cover fades out per placement (Mesh::placementFadeStart
    // /End): each plant shrinks toward its root along its own up axis (right
    // on slopes) and narrows a little, so the range edge has no tile squares
    // and no dither. A per-placement offset spreads the edge so it never
    // forms a ring; it only brings the fade forward, so every placement is
    // gone by the end distance.
    //
    // Distance thinning (Mesh::placementThin*): past placementThin.x the
    // share of plants kept falls toward placementThin.z by placementThin.y.
    // Each plant has a fixed random rank and shrinks away as the share drops
    // past it (no popping); survivors widen by 1 / sqrt(share) so the cover
    // stays as dense on screen while far fewer plants are drawn.
    float placementScale = 1.0;
    float placementWiden = 1.0;
    // Shrubs and bushes (placementReach bit 10) dissolve in at the range edge
    // at their full size instead of rising out of the ground: their range fade
    // goes to the pixel shader (uvChannels4.w, g_placementOpacity), which
    // clips it with the screen dither. Grass keeps the shrink.
    float placementOpacity = 1.0;
    const bool placementDissolve = (draw.drawFlags & 0x20000000u) != 0u && (draw.placementReach & 1024u) != 0u;
    const bool placementFadeOn = objectData.placementFade.y > objectData.placementFade.x;
    // start > end runs the thinning backwards: a fade-in (far grass ring).
    const bool placementThinOn = objectData.placementThin.z < 1.0 &&
        objectData.placementThin.y != objectData.placementThin.x;
    [branch] if ((draw.drawFlags & 0x20000000u) != 0u && (placementFadeOn || placementThinOn))
    {
        const float3 root = mul(objectData.world, float4(grassRoot, 1.0)).xyz;
        // Fine grass ends sooner than the shrubs of the same tile: measuring
        // its distance longer by 1 / reach is the same as scaling every fade
        // and thinning distance by reach. InstanceCull.hlsl scales to match.
        const float cameraDistance = length(root - objectData.viewPositionAlphaCutoff.xyz) *
            ((draw.placementReach & 1023u) != 0u ? 1024.0 / (float)(draw.placementReach & 1023u) : 1.0);
        if (placementFadeOn)
        {
            const float band = objectData.placementFade.y - objectData.placementFade.x;
            const uint hash = GrassWindHash(int2(floor(root.xz * 16.0)), 0x68e31da4u);
            const float advance = (float)(hash & 1023u) / 1023.0 * 0.35 * band;
            placementScale = 1.0 - smoothstep(objectData.placementFade.x, objectData.placementFade.y,
                cameraDistance + advance);
            if (placementDissolve) { placementOpacity = placementScale; placementScale = 1.0; }
        }
        // Bit 10: the range is not thinned (shrubs, bushes).
        if (placementThinOn && (draw.placementReach & 1024u) == 0u)
        {
            const float share = lerp(1.0, saturate(objectData.placementThin.z), smoothstep(
                objectData.placementThin.x, objectData.placementThin.y, cameraDistance));
            const uint rankHash = GrassWindHash(int2(floor(root.xz * 16.0)), 0x1b873593u);
            const float rank = (float)(rankHash & 4095u) / 4095.0;
            placementScale *= saturate((share - rank) / 0.06);
            placementWiden = objectData.placementThin.w > 0.5 ? 1.0 : rsqrt(max(share, 0.05));
        }
        const float3 placementUp = normalize(mul((float3x3)objectData.world, grassUp));
        const float3 offset = worldPosition.xyz - root;
        const float rise = dot(offset, placementUp);
        const float lateral = placementScale > 0.0 ? lerp(0.5, 1.0, placementScale) * placementWiden : 0.0;
        worldPosition.xyz = root + placementUp * (rise * placementScale) +
            (offset - placementUp * rise) * lateral;
    }
    float3 worldNormal = normalize(mul((float3x3)objectData.world, localNormal));
    float3 worldTangent = mul((float3x3)objectData.world, localTangent);
    float3 worldUp = mul((float3x3)objectData.world, grassUp);
    float upLength = max(length(worldUp), 0.0001);
    // Hemi-octahedral impostor (tools/bake_octahedral_impostors.py): N x N
    // views of the tree over the upper hemisphere, view (i, j) from the
    // direction that decodes from (i, j) / (N - 1). The mesh is three quads;
    // each takes one of the three views around the direction to the camera (or
    // the light, for shadows), lies in that view's image plane through the
    // crown centre, and draws the screen pixels of its weight's dither
    // interval, so the three views blend without overlapping. The view's
    // camera basis becomes the quad's tangent frame, so the baked normals
    // light as the tree's own. Drawn only far out (TerrainManager::
    // farImpostorDistance), where the change of view as the camera moves is
    // under a pixel or two.
    float billboardFade = 1.0;
    float billboardStart = 0.0;
    [branch] if (IsImpostorFlags((uint)objectData.materialParams.w) && fullUv3.x > 0.5)
    {
        const float3 axis = worldUp / upLength;
        const bool shadowView = objectData.shadowCasterFade.z > 0.5;
        const float gridSize = fullUv3.x;
        const uint quad = (uint)(fullUv3.y + 0.5);
        const float3 center = mul(objectData.world, float4(octahedralCenter, 1.0)).xyz;
        const float3 worldAxisX = mul((float3x3)objectData.world, instanceAxisX);
        const float radius = uvChannels2.w * length(worldAxisX);
        const float3 objectX = normalize(worldAxisX);
        const float3 objectZ = normalize(cross(objectX, axis));
        // Shadow views: the light axis (light-space depth is
        // dot(viewProjection[2], p)); either sign is the same line, take the
        // upper one.
        float3 toView = shadowView
            ? -objectData.viewProjection[2].xyz
            : objectData.viewPositionAlphaCutoff.xyz - center;
        if (shadowView && dot(toView, axis) < 0.0)
            toView = -toView;
        float3 local = float3(dot(toView, objectX), max(dot(toView, axis), 0.0),
            dot(toView, objectZ));
        local /= max(abs(local.x) + abs(local.y) + abs(local.z), 1.0e-6);
        const float2 encoded = float2(local.x + local.z, local.x - local.z) * 0.5 + 0.5;
        const float2 grid = saturate(encoded) * (gridSize - 1.0);
        const float2 base = clamp(floor(grid), 0.0, gridSize - 2.0);
        const float2 f = saturate(grid - base);
        float2 cells[3];
        float weights[3];
        if (f.x + f.y < 1.0)
        {
            cells[0] = base; cells[1] = base + float2(1, 0); cells[2] = base + float2(0, 1);
            weights[0] = 1.0 - f.x - f.y; weights[1] = f.x; weights[2] = f.y;
        }
        else
        {
            cells[0] = base + float2(1, 1); cells[1] = base + float2(1, 0); cells[2] = base + float2(0, 1);
            weights[0] = f.x + f.y - 1.0; weights[1] = 1.0 - f.y; weights[2] = 1.0 - f.x;
        }
        // Sharpened (weights^4, renormalized): the nearest view draws the
        // whole tree most of the time and the dither only runs near the
        // boundaries between views. Views under 5 % are dropped, and past
        // 600 m only the nearest view draws: a zero-weight quad collapses to
        // the centre and is not rasterized.
        [unroll] for (uint k = 0u; k < 3u; ++k)
            weights[k] = pow(saturate(weights[k]), 4.0);
        const bool singleView = length(objectData.viewPositionAlphaCutoff.xyz - center) > 600.0;
        const uint nearest = weights[0] >= weights[1] && weights[0] >= weights[2] ? 0u
            : (weights[1] >= weights[2] ? 1u : 2u);
        [unroll] for (uint d = 0u; d < 3u; ++d)
            weights[d] = singleView ? (d == nearest ? 1.0 : 0.0) : (weights[d] < 0.05 ? 0.0 : weights[d]);
        const float weightSum = max(weights[0] + weights[1] + weights[2], 1.0e-6);
        [unroll] for (uint m = 0u; m < 3u; ++m)
            weights[m] /= weightSum;
        const float2 cell = quad == 0u ? cells[0] : (quad == 1u ? cells[1] : cells[2]);
        const float weight = quad == 0u ? weights[0] : (quad == 1u ? weights[1] : weights[2]);
        const float start = quad == 0u ? 0.0 : (quad == 1u ? weights[0] : weights[0] + weights[1]);
        // The view's direction and camera basis (as the baker's).
        const float2 centered = cell / (gridSize - 1.0) - 0.5;
        const float px = centered.x + centered.y, pz = centered.x - centered.y;
        const float3 viewLocal = normalize(float3(px, max(1.0 - abs(px) - abs(pz), 0.0), pz));
        const float3 forward = normalize(objectX * viewLocal.x + axis * viewLocal.y +
            objectZ * viewLocal.z);
        const float3 referenceUp = viewLocal.y > 0.999 ? -objectZ : axis;
        const float3 right = normalize(cross(referenceUp, forward));
        const float3 up = cross(forward, right);
        const float2 corner = localUv.xy; // 0..1, v down
        worldPosition.xyz = weight > 0.0 ? center + (right * (corner.x * 2.0 - 1.0) +
            up * (1.0 - corner.y * 2.0)) * radius : center;
        localUv.xy = (cell + corner) / gridSize;
        worldNormal = forward;
        worldTangent = right;
        // Interval mode for ApplyGeometryFade: w = 3 + end, z = start.
        billboardFade = 3.0 + start + weight;
        billboardStart = start;
    }
#ifdef GRASS_CAPSULE_INTERACTION
    float3 restWorldPosition = worldPosition.xyz;
    float3 restWorldNormal = worldNormal;
    float3 restWorldTangent = worldTangent;
#endif
    // Wind must not deform shadow casters; otherwise shadow maps redraw for
    // every shader-driven vertex change while the mesh is still static in the
    // light pass.
    // grassAnimation.y: 1 grass bend, 2 tree wind (Mesh::foliageWindTree).
    const bool useTreeWind = objectData.grassAnimation.y > 1.5 &&
        objectData.shadowCasterFade.z <= 0.5;
    const bool useGrassWind = objectData.grassAnimation.y > 0.5 && !useTreeWind &&
        objectData.shadowCasterFade.z <= 0.5;
    float windHeight = max(0.0, pos.y) * upLength * placementScale;
#ifdef GRASS_SURFACE_SHADING
    // Instanced meadow meshes carry a wind response in vertex alpha: 1 for
    // grass blades (the default), lower for woody shrubs, which then sway
    // and give way underfoot as if they were shorter.
    if ((draw.drawFlags & 0x20000000u) != 0u)
        windHeight *= saturate(color.a);
#endif
    // Tree wind moves what is rasterized, but shading keeps the rest position:
    // shadow casters stay static, and a swaying leaf or trunk compared
    // against its own unmoved caster shadows itself in diagonal acne bands.
    float3 shadingPosition = 0.0;
    bool shadeAtRest = false;
    // All vertex wind fades out from WindFadeStart to WindFadeEnd from the
    // camera: farther off the sway is under a pixel, and TAA (which follows
    // only the camera's motion) cannot settle moving edges, so swaying
    // distant foliage edges crawled (2026-11-29). The ground's wind sheen
    // (GrassGroundWind) still shows gusts out there.
    static const float WindFadeStart = 60.0, WindFadeEnd = 100.0;
    [branch] if (useTreeWind)
    {
        shadingPosition = worldPosition.xyz;
        shadeAtRest = true;
        // Far crowns are too small to show it and skip the work. Cooked leaf
        // meshes carry their canopy shell in uv1.
        const float3 treeRoot = mul(objectData.world, float4(grassRoot, 1)).xyz;
        const float fade = 1.0 - smoothstep(WindFadeStart, WindFadeEnd,
            distance(treeRoot, objectData.viewPositionAlphaCutoff.xyz));
        const float leafShell = uv1.y > 3.5 ? saturate(uv1.x) : 0.0;
        if (fade > 0.0)
            ApplyTreeWind(objectData.grassAnimation.x, objectData.grassAnimation.z * fade,
                treeRoot, worldUp / upLength, leafShell, worldPosition.xyz, worldNormal);
    }
    if (useGrassWind)
    {
        const float3 windRoot = mul(objectData.world, float4(grassRoot, 1)).xyz;
        const float windDistance = distance(windRoot, objectData.viewPositionAlphaCutoff.xyz);
        const float fade = 1.0 - smoothstep(WindFadeStart, WindFadeEnd, windDistance);
        if (fade > 0.0)
            ApplyGrassWind(objectData.grassAnimation.x, objectData.grassAnimation.z * fade,
                windRoot, worldUp / upLength,
                windHeight, GrassBladePhase(pos),
                worldPosition.xyz, worldNormal, worldTangent,
                GrassWindBladeDetail(windDistance));
    }
#ifdef GRASS_CAPSULE_INTERACTION
    if (objectData.shadowCasterFade.z <= 0.5)
        ApplyGrassFootBend(objectData.grassCapsules, (uint)objectData.grassAnimation.w,
            mul(objectData.world, float4(grassRoot, 1)).xyz, worldUp / upLength,
            windHeight, restWorldPosition, restWorldNormal, restWorldTangent,
            worldPosition.xyz, worldNormal, worldTangent);
#endif
#ifdef GRASS_SURFACE_SHADING
    // Grass minimum width (RenderingEffects): a blade thinner than
    // placementFade.z pixels widens across itself (its UV u axis, the vertex
    // tangent) until it is that wide, so distant blades stay solid strokes
    // instead of breaking into sparkling dots. Centre-line vertices (u = 0.5:
    // midribs, tips) stay put. Blade widths are not stored per vertex; 1.2 cm
    // (scaled with the placement) is the generators' typical blade width.
    [branch] if ((draw.drawFlags & 0x20000000u) != 0u && objectData.placementFade.z > 0.0 &&
        objectData.shadowCasterFade.z <= 0.5)
    {
        const float tangentLength = length(worldTangent);
        if (tangentLength > 1e-5)
        {
            const float depth = distance(worldPosition.xyz, objectData.viewPositionAlphaCutoff.xyz);
            const float minimumWidth = objectData.placementFade.z * objectData.placementFade.w * depth;
            const float bladeWidth = 0.012 * clamp(length(grassScaleRow), 0.25, 4.0);
            // Plants shrinking at the range edge (placementScale) thin out too.
            const float extra = max(0.0, minimumWidth - bladeWidth) * placementScale;
            worldPosition.xyz += worldTangent / tangentLength * ((saturate(uv.x) - 0.5) * extra);
        }
    }
#endif
    oPos = mul(objectData.viewProjection, worldPosition);
    // Portal apertures are stencil masks rather than visible surfaces. Keep a
    // mask in front of the near plane rasterizable while the camera approaches
    // it, otherwise the connected view abruptly disappears before crossing.
    if ((draw.drawFlags & 0x40000000u) != 0u && oPos.w > 0.0)
        oPos.z = min(oPos.z, oPos.w); // reverse-Z: the near plane is z = w
    // Portal depth reset draws reuse the procedural aperture geometry but
    // place it at the far plane, clearing local-scene depth only inside the
    // aperture's stencil mask before the connected view is rendered.
    if ((draw.drawFlags & 0x80000000u) != 0u)
        oPos.z = 0.0; // reverse-Z far plane
    oWorldPos = shadeAtRest ? shadingPosition : worldPosition.xyz;
    oNormal = worldNormal;
    oUv = objectData.spriteUvRect.xy + localUv.xy * objectData.spriteUvRect.zw;
    oUv1 = localUv.zw;
    oUvChannels0 = float4(localUv.xy, fullUv0.zw);
    oUvChannels1 = float4(localUv.zw, fullUv1.zw);
    oUvChannels2 = fullUv2;
    oUvChannels3 = fullUv3;
    oUvChannels4 = fullUv4;
    oColor = color;
    if (facadeMapped)
    {
        oUv = facadeUv;
        oUvChannels0.xy = facadeUv;
        oColor.rgb *= facadeTint;
    }
    // Impostor views carry their dither interval in the spare z, w of UV
    // set 4 (their materials never sample that set).
    if (IsImpostorFlags((uint)objectData.materialParams.w))
    {
        oUvChannels4.z = billboardStart;
        oUvChannels4.w = billboardFade;
    }
    // Shrubs and bushes: their range-edge opacity (see placementDissolve).
    // Ground-cover materials never sample UV set 4.
    else if (placementDissolve)
        oUvChannels4.w = placementOpacity;
#ifdef GRASS_SURFACE_SHADING
    if ((draw.drawFlags & 0x20000000u) != 0u)
    {
        oColor.rgb = GrassColorVariation(oColor.rgb,
            mul(objectData.world, float4(grassRoot, 1)).xyz);
        oColor.a = 1.0; // the wind response above, not coverage
    }
#endif
    // Distant tiles are lit here only when the pixel shader has neither the
    // long-range shadow map nor the macro color map to light them with.
    if (((uint)objectData.materialParams.w & 16384u) != 0u &&
        objectData.terrainSunShadow.z <= 0.0 && objectData.terrainMacroParams.z <= 0.5)
    {
        float sunFacing = saturate(dot(oNormal,
            objectData.bakedLightDirection.xyz));
        const float3 sunLight = objectData.bakedDirectional.rgb *
            (sunFacing * 0.31830988618);
        const float3 light = TerrainSkyAmbient(objectData, oNormal) + sunLight;
        oColor.rgb *= light;
        // Alpha carries the sun's share of the light (distant tiles are
        // opaque), so the pixel shader can remove it where shadowed.
        const float3 luma = float3(0.2126, 0.7152, 0.0722);
        oColor.a = saturate(dot(sunLight, luma) / max(dot(light, luma), 1.0e-4));
    }
    if (objectData.morphParams.z > 0.0)
    {
        uint selectedJoint = (uint)objectData.morphParams.z - 1u;
        float weight = 0.0;
        [unroll] for (uint influence = 0; influence < 4; ++influence)
        {
            if ((uint)joints0[influence] == selectedJoint)
                weight += weights0[influence];
            if ((uint)joints1[influence] == selectedJoint)
                weight += weights1[influence];
        }
        weight = saturate(weight);
        float3 heat = weight < 0.3333
            ? lerp(float3(0.70, 0.70, 0.70), float3(0.13, 0.45, 1.0),
                weight * 3.0)
            : (weight < 0.6667
                ? lerp(float3(0.13, 0.45, 1.0), float3(1.0, 0.92, 0.12),
                    (weight - 0.3333) * 3.0)
                : lerp(float3(1.0, 0.92, 0.12), float3(1.0, 0.12, 0.08),
                    (weight - 0.6667) * 3.0));
        oColor = float4(heat, 1.0);
    }
    // Box facades: the bitangent runs down the image (increasing v), down the wall.
    oTangent = float4(normalize(worldTangent), facadeMapped ? -1.0 : tangent.w);
}

// Lean static input (Model::SurfaceVertex, 72 bytes; Mesh::CreateBuffer
// uploads it for meshes whose skin, SDEF and extra UV channels are all zero):
// VSMain with those inputs zero, so the result is identical. Shaders that
// rename VSMain (GrassBlades.hlsl) define their own.
#ifndef VSMain
void VSSurfaceMain(
    float3 pos : POSITION,
    float3 normal : NORMAL,
    float2 uv : TEXCOORD,
    float4 tangent : TANGENT,
    float2 uv1 : TEXCOORD1,
    float4 color : COLOR,
    uint vertexId : SV_VertexID,
    uint instanceId : SV_InstanceID,
    out float4 oPos : SV_POSITION,
    out float3 oWorldPos : TEXCOORD2,
    out float3 oNormal : NORMAL,
    out float2 oUv : TEXCOORD,
    out float2 oUv1 : TEXCOORD1,
    out float4 oColor : COLOR,
    out float4 oTangent : TANGENT,
    out float4 oUvChannels0 : TEXCOORD3,
    out float4 oUvChannels1 : TEXCOORD4,
    out float4 oUvChannels2 : TEXCOORD5,
    out float4 oUvChannels3 : TEXCOORD6,
    out float4 oUvChannels4 : TEXCOORD7,
    out nointerpolation uint oObjectIndex : TEXCOORD11,
    out float oInstanceLodDistance : TEXCOORD12,
    out nointerpolation uint oPlacement : TEXCOORD13)
{
    const float4 none = 0.0;
    VSMain(pos, normal, uv, tangent, uv1, color, none, none, none, none,
        float4(uv, 0.0, 0.0), float4(uv1, 0.0, 0.0), none, none, none, none, none, none,
        vertexId, instanceId, oPos, oWorldPos, oNormal, oUv, oUv1, oColor, oTangent,
        oUvChannels0, oUvChannels1, oUvChannels2, oUvChannels3, oUvChannels4,
        oObjectIndex, oInstanceLodDistance, oPlacement);
}
#endif

// Compact indexed terrain input. Terrain has no skin, morph target, secondary
// UV, or authored tangent stream. Its UVs are planar X/Z coordinates, so
// reconstruct a tangent aligned with +X and project it onto the surface.
void VSTerrainMain(
    uint instanceId : SV_InstanceID,
    float3 pos : POSITION,
    float3 normal : NORMAL,
    float2 uv : TEXCOORD,
    float4 color : COLOR,
    out float4 oPos : SV_POSITION,
    out float3 oWorldPos : TEXCOORD2,
    out float3 oNormal : NORMAL,
    out float2 oUv : TEXCOORD,
    out float2 oUv1 : TEXCOORD1,
    out float4 oColor : COLOR,
    out float4 oTangent : TANGENT,
    out float4 oUvChannels0 : TEXCOORD3,
    out float4 oUvChannels1 : TEXCOORD4,
    out float4 oUvChannels2 : TEXCOORD5,
    out float4 oUvChannels3 : TEXCOORD6,
    out float4 oUvChannels4 : TEXCOORD7,
    out nointerpolation uint oObjectIndex : TEXCOORD11,
    out float oInstanceLodDistance : TEXCOORD12)
{
    oObjectIndex = ResolveObjectIndex(instanceId);
    ObjectData objectData = objects[oObjectIndex];
    oInstanceLodDistance = -1.0;
    const float3 localNormal = normalize(normal);
    float3 localTangent = float3(1.0, 0.0, 0.0) -
        localNormal * localNormal.x;
    if (dot(localTangent, localTangent) < 0.000001)
    {
        localTangent = float3(0.0, 0.0, 1.0) -
            localNormal * localNormal.z;
    }
    localTangent = normalize(localTangent);
    float3 morphed = pos;
    // Distant tiles' per-vertex morph (TerrainManagerFarVolume, todo.md
    // "Unified terrain LOD" Phase 3): uv = (metres to the parent's surface,
    // -switch distance, the morph distance / 0.88). At and past the morph
    // distance the vertex lies on the parent's surface, so a split or merge
    // swaps identical shapes. The near leaves' curve (VSMain geomorph), so a
    // vertex a near leaf and a distant tile share moves alike: no crack.
    [branch] if ((((uint)objectData.materialParams.w) & 16384u) != 0u && uv.y < 0.0)
    {
        const float3 placed = mul(objectData.world, float4(pos, 1.0)).xyz;
        const float switchDistance = -uv.y;
        morphed.y += uv.x * smoothstep(switchDistance * 0.6, switchDistance * 0.88,
            length(placed - objectData.viewPositionAlphaCutoff.xyz));
    }
    const float4 worldPosition = mul(objectData.world, float4(morphed, 1.0));
    oPos = mul(objectData.viewProjection, worldPosition);
    if ((draw.drawFlags & 0x40000000u) != 0u && oPos.w > 0.0)
        oPos.z = min(oPos.z, oPos.w); // reverse-Z: the near plane is z = w
    if ((draw.drawFlags & 0x80000000u) != 0u)
        oPos.z = 0.0; // reverse-Z far plane
    oWorldPos = worldPosition.xyz;
    oNormal = normalize(mul((float3x3)objectData.world, localNormal));
    oUv = objectData.spriteUvRect.xy + uv * objectData.spriteUvRect.zw;
    oUv1 = uv;
    oUvChannels0 = float4(uv, 0.0, 0.0);
    oUvChannels1 = float4(uv, 0.0, 0.0);
    oUvChannels2 = 0.0;
    oUvChannels3 = 0.0;
    oUvChannels4 = 0.0;
    oColor = color;
    // cross(+Y, +X) points toward -Z, while terrain V increases toward +Z.
    oTangent = float4(normalize(mul((float3x3)objectData.world,
        localTangent)), -1.0);
}

static const float PI = 3.14159265359;

float DistributionGGX(float3 n, float3 h, float roughness)
{
    float alpha = roughness * roughness;
    float alpha2 = alpha * alpha;
    float nDotH = saturate(dot(n, h));
    float denominator = nDotH * nDotH * (alpha2 - 1.0) + 1.0;
    return alpha2 / max(PI * denominator * denominator, 0.000001);
}

float GeometrySchlickGGX(float nDotDirection, float roughness)
{
    float r = roughness + 1.0;
    float k = r * r / 8.0;
    return nDotDirection /
        max(nDotDirection * (1.0 - k) + k, 0.000001);
}

float GeometrySmith(float3 n, float3 v, float3 l, float roughness)
{
    return GeometrySchlickGGX(saturate(dot(n, v)), roughness) *
        GeometrySchlickGGX(saturate(dot(n, l)), roughness);
}

float3 FresnelSchlick(float cosine, float3 f0)
{
    return f0 + (1.0 - f0) * pow(saturate(1.0 - cosine), 5.0);
}

float3 RotateEnvironmentDirection(float3 direction, float radians)
{
    float sine = sin(-radians);
    float cosine = cos(-radians);
    direction.xz = float2(
        cosine * direction.x - sine * direction.z,
        sine * direction.x + cosine * direction.z);
    return direction;
}

void EnvironmentBasis(float3 direction, out float basis[9])
{
    basis[0] = 0.282095;
    basis[1] = 0.488603 * direction.y;
    basis[2] = 0.488603 * direction.z;
    basis[3] = 0.488603 * direction.x;
    basis[4] = 1.092548 * direction.x * direction.y;
    basis[5] = 1.092548 * direction.y * direction.z;
    basis[6] = 0.315392 * (3.0 * direction.z * direction.z - 1.0);
    basis[7] = 1.092548 * direction.x * direction.z;
    basis[8] = 0.546274 * (direction.x * direction.x - direction.y * direction.y);
}

float3 EvaluateEnvironmentRadiance(ObjectData objectData, float3 direction)
{
    float basis[9];
    EnvironmentBasis(RotateEnvironmentDirection(direction,
        objectData.environmentParams.y), basis);
    float3 radiance = 0.0;
    [unroll]
    for (uint coefficient = 0; coefficient < 9; ++coefficient)
        radiance += objectData.environmentSH[coefficient].rgb * basis[coefficient];
    return max(radiance, 0.0);
}

float3 EvaluateCustomReflectionRadiance(ObjectData objectData, float3 direction)
{
    float basis[9];
    EnvironmentBasis(RotateEnvironmentDirection(direction,
        objectData.reflectionEnvironmentParams.y), basis);
    float3 radiance = 0.0;
    [unroll]
    for (uint coefficient = 0; coefficient < 9; ++coefficient)
        radiance += objectData.reflectionEnvironmentSH[coefficient].rgb *
            basis[coefficient];
    return max(radiance, 0.0) * objectData.reflectionEnvironmentParams.x;
}

float2 CubeAtlasUv(float3 direction, float lod, uint atlasWidth)
{
    float3 absoluteDirection = abs(direction);
    float2 local;
    uint face;
    if (absoluteDirection.x >= absoluteDirection.y &&
        absoluteDirection.x >= absoluteDirection.z)
    {
        if (direction.x >= 0.0)
        {
            face = 0;
            local = float2(-direction.z, direction.y) / absoluteDirection.x;
        }
        else
        {
            face = 1;
            local = float2(direction.z, direction.y) / absoluteDirection.x;
        }
    }
    else if (absoluteDirection.y >= absoluteDirection.z)
    {
        if (direction.y >= 0.0)
        {
            face = 2;
            local = float2(direction.x, -direction.z) / absoluteDirection.y;
        }
        else
        {
            face = 3;
            local = float2(direction.x, direction.z) / absoluteDirection.y;
        }
    }
    else if (direction.z >= 0.0)
    {
        face = 4;
        local = float2(direction.x, direction.y) / absoluteDirection.z;
    }
    else
    {
        face = 5;
        local = float2(-direction.x, direction.y) / absoluteDirection.z;
    }
    local = float2(local.x * 0.5 + 0.5, 0.5 - local.y * 0.5);
    const float baseFaceSize = max((float)atlasWidth / 3.0, 1.0);
    const float faceSize = max(baseFaceSize / exp2(floor(lod)), 1.0);
    const float inset = 0.5 / faceSize;
    local = clamp(local, inset, 1.0 - inset);
    return (float2((float)(face % 3), (float)(face / 3)) + local) /
        float2(3.0, 2.0);
}

float3 EvaluateDirectReflectionRadiance(
    ObjectData objectData, float3 direction, float roughness)
{
    const bool customEnvironment =
        objectData.reflectionEnvironmentParams.z > 0.5;
    const float rotation = customEnvironment
        ? objectData.reflectionEnvironmentParams.y
        : objectData.environmentParams.y;
    direction = RotateEnvironmentDirection(direction, rotation);
    uint width = 0, height = 0, mipLevels = 1;
    environmentMap.GetDimensions(0, width, height, mipLevels);
    // The cached 3x2 cubemap atlas stores one GGX convolution per mip.
    const float lod = roughness * max((float)mipLevels - 1.0, 0.0);
    const float2 uv = CubeAtlasUv(direction, lod, width);
    const float exposure = customEnvironment
        ? objectData.reflectionEnvironmentParams.x
        : objectData.environmentParams.x;
    return max(environmentMap.SampleLevel(materialSampler, uv, lod).rgb, 0.0) *
        exposure;
}

float3 EvaluateEnvironmentIrradiance(ObjectData objectData, float3 normal)
{
    float basis[9];
    EnvironmentBasis(RotateEnvironmentDirection(normal,
        objectData.environmentParams.y), basis);
    const float bandScale[9] = {
        PI, 2.0943951, 2.0943951, 2.0943951,
        0.7853982, 0.7853982, 0.7853982, 0.7853982, 0.7853982 };
    float3 irradiance = 0.0;
    [unroll]
    for (uint coefficient = 0; coefficient < 9; ++coefficient)
        irradiance += objectData.environmentSH[coefficient].rgb *
            basis[coefficient] * bandScale[coefficient];
    return max(irradiance, 0.0);
}

// Terrain's ambient per unit albedo: the scene's flat ambient plus the sky's
// irradiance, scaled as objects' environment diffuse is (ambient + diffuse
// environment in the object path). Terrain had the flat ambient alone, so
// ground in shadow got a fraction of the light objects beside it did and
// shaded city streets came out nearly black (2026-12-02).
float3 TerrainSkyAmbient(ObjectData objectData, float3 normal)
{
    float3 light = objectData.ambientUnlit.rgb;
    [branch] if (objectData.environmentParams.x > 0.0 && objectData.environmentParams.z > 0.0)
        light += EvaluateEnvironmentIrradiance(objectData, normal) *
            (objectData.environmentParams.z * objectData.environmentParams.x / PI);
    return light;
}

float3 EvaluatePbrBrdf(
    float3 baseColor, float metallic, float roughness, float3 f0,
    float3 n, float3 v, float3 l, float materialDetail)
{
    // Use the base tint for rough metals too when distant reflections are omitted.
    const float3 distantDiffuse = baseColor / PI;
    [branch] if (materialDetail <= 0.0) return distantDiffuse;
    float3 h = normalize(v + l);
    float3 fresnel = FresnelSchlick(saturate(dot(h, v)), f0);
    float distribution = DistributionGGX(n, h, roughness);
    float geometry = GeometrySmith(n, v, l, roughness);
    float denominator = max(
        4.0 * saturate(dot(n, v)) * saturate(dot(n, l)), 0.0001);
    float3 specular = distribution * geometry * fresnel / denominator;
    float3 diffuseWeight = (1.0 - fresnel) * (1.0 - metallic);
    return lerp(distantDiffuse, diffuseWeight * baseColor / PI + specular, materialDetail);
}

// Explicit quality policy adds bias to the hardware's derivative-based mip selection.
float TextureLodBlend(ObjectData data, float3 worldPosition)
{
    if (data.textureLodParams.w < 0.5) return 0.0;
    return smoothstep(data.textureLodParams.x, data.textureLodParams.y,
        distance(worldPosition, data.viewPositionAlphaCutoff.xyz));
}
float TextureLodBias(ObjectData data, float3 worldPosition)
{
    return TextureLodBlend(data, worldPosition) * data.textureLodParams.z +
        data.viewTextureParams.x;
}

// Mip bias of alpha-tested coverage: the texture LOD's alpha bias plus the
// view's upscaling bias.
float AlphaLodBias(ObjectData data, float3 worldPosition)
{
    return TextureLodBlend(data, worldPosition) * data.alphaLodParams.x +
        data.viewTextureParams.x;
}

float AlphaCoverageHash(int2 cell, int level)
{
    uint hash = (uint)cell.x * 1664525u + (uint)cell.y * 1013904223u +
        (uint)level * 747796405u;
    hash ^= hash >> 16u;
    hash *= 2246822519u;
    hash ^= hash >> 13u;
    hash *= 3266489917u;
    hash ^= hash >> 16u;
    return (hash & 0x00ffffffu) * (1.0 / 16777216.0);
}

// Fractional leaf coverage without the sorted transparent pass, as hashed
// alpha testing (Wyman and McGuire 2017). The pattern is anchored to the
// surface's texture coordinates, so it rides along with wind-swayed cards and
// does not crawl as the camera moves, and its cells are sized to about one
// pixel at every distance. (A fixed 2 mm world-space pattern was subpixel on
// distant trees: any sway or camera motion resampled it, so low-LOD leaves
// sparkled every frame.) Two neighbouring power-of-two cell sizes blend as
// the footprint changes, and the blend is remapped through its CDF so the
// discarded fraction stays exact.
// uvDx/uvDy must be taken before any clip(): a discard may end quad lanes.
float AlphaCoverageThreshold(float2 uv, float2 uvDx, float2 uvDy)
{
    const float footprint = max(max(length(uvDx), length(uvDy)), 1.0e-7);
    const float level = -log2(footprint);
    const float lower = floor(level);
    const float t = level - lower;
    const float a = AlphaCoverageHash(int2(floor(uv * exp2(lower))), (int)lower);
    const float b = AlphaCoverageHash(int2(floor(uv * exp2(lower + 1.0))), (int)lower + 1);
    const float x = lerp(a, b, t);
    const float m = min(t, 1.0 - t);
    if (m < 1.0e-4) return x;
    const float spread = 2.0 * m * (1.0 - m);
    if (x < m) return x * x / spread;
    if (x < 1.0 - m) return (x - 0.5 * m) / (1.0 - m);
    return 1.0 - (1.0 - x) * (1.0 - x) / spread;
}

// edgeFade is CardEdgeFade(): besides eroding alpha it dissolves coverage, so
// cards whose texels are fully opaque still fade smoothly as they turn
// edge-on instead of streaking until a hard cut. One hash serves both: a
// pixel survives when transmission <= h < transmission + edgeFade *
// (1 - transmission), so the two coverages multiply exactly.
void ApplyMaskedAlphaTransmission(ObjectData data, float2 uv, float2 uvDx, float2 uvDy,
    float edgeFade)
{
    const float transmission = saturate(data.alphaLodParams.z);
    [branch] if (transmission > 0.0 || edgeFade < 1.0)
    {
        const float h = AlphaCoverageThreshold(uv, uvDx, uvDy);
        clip(h - transmission);
        clip(transmission + saturate(edgeFade) * (1.0 - transmission) - h);
    }
}

// Flat triangle normal (unnormalized) from position derivatives. Take it
// before any clip(): a discard may end quad lanes and break derivatives.
float3 SurfaceFacet(float3 worldPosition)
{
    return cross(ddx(worldPosition), ddy(worldPosition));
}

// Masked cards seen edge-on smear their texels into streaks; low-LOD tree
// crosses and horizontal canopy planes are the worst case. Scaling alpha by
// how squarely the card faces the camera erodes its least opaque texels
// first, so a turning card thins out while the overlapping cards that face
// the viewer carry the silhouette. The flat triangle normal comes from
// position derivatives: authored card normals are often bent toward the
// canopy for lighting and would not reveal the card's real orientation.
// facet is SurfaceFacet(worldPosition), taken before any clip(). Shadow views
// leave the strength zero.
float CardEdgeFade(ObjectData data, float3 worldPosition, float3 facet)
{
    const float strength = data.alphaLodParams.w;
    [branch] if (strength <= 0.0 || ((uint)data.materialParams.w & 32u) == 0u)
        return 1.0;
    const float facetLength = length(facet);
    if (facetLength <= 1.0e-12) return 1.0;
    const float3 toCamera = normalize(data.viewPositionAlphaCutoff.xyz - worldPosition);
    const float facing = abs(dot(facet / facetLength, toCamera));
    return saturate((facing - 0.1 * strength) / (0.35 * strength));
}

void ApplyAlphaLod(inout ObjectData data, float3 worldPosition)
{
    if (data.alphaLodParams.y > 0.5 && TextureLodBlend(data, worldPosition) >= 1.0)
        data.materialParams.w = (float)((uint)data.materialParams.w & ~32u);
}

// Alpha quality is independent of color quality; zero bias preserves coverage.
// Color and shadow masks use the same distance-based alpha bias.
// Editor/capture Detail render mode (SceneRenderMode::Detail): the CPU writes
// morphParams.z = -100, or -1000 - (mean triangle edge, m) for meshes without
// instanced LOD bands. g_detailTexture is how well the resident base color
// texture covers this pixel: 1 at one texel per pixel or more, falling to 0
// at one texel per 8 pixels (blurred by streaming, distance mips or a
// texture too small for the view).
static float g_detailTexture = 1.0;
// Editor Triangles view (morphParams.z = -20000): every triangle gets its
// own colour, so triangle size and count read directly as geometric detail.
// The entry points record SV_PrimitiveID and the resolved object record.
static uint g_primitiveId = 0u;
// Terrain virtual texture fill: ObjectSurfacePS stops after the layered
// terrain material and leaves it here (set only by PSTerrainVirtualTexture,
// so every other entry point compiles the branch away).
static bool g_terrainVirtualTextureFill = false;
static float4 g_terrainVtAlbedo = 0.0;
static float4 g_terrainVtNormal = 0.0;
static float4 g_terrainVtMean = 0.0;
static bool g_terrainVtDebugMiss = false;
static uint g_triangleObject = 0u;
bool IsTriangleDraw(ObjectData data) { return data.morphParams.z < -15000.0; }
bool IsDetailHeatDraw(ObjectData data)
{
    return data.morphParams.z < -50.0 && !IsTriangleDraw(data);
}

float4 SampleObjectBaseColor(ObjectData data, float2 sourceUv, float textureBias,
    float alphaMultiplier, float alphaBias)
{
    [branch] if (IsDetailHeatDraw(data))
    {
        // Streamed textures are created from their resident mips, so level
        // 0 of the bound view is the finest resident level.
        uint width, height, levels;
        baseColorMap.GetDimensions(0, width, height, levels);
        const float2 size = float2(width, height);
        const float2 dx = ddx(sourceUv) * size, dy = ddy(sourceUv) * size;
        // Texels the finest resident level spans per screen pixel.
        const float texelsPerPixel = sqrt(max(max(dot(dx, dx), dot(dy, dy)), 1.0e-12));
        g_detailTexture = saturate(1.0 + log2(texelsPerPixel) / 3.0);
    }
    [branch] if ((uint)data.materialParams.w & 32u)
    {
        float4 color = baseColorMap.SampleBias(materialSampler, sourceUv, alphaBias);
        // Octahedral impostors (atlases cooked with --alpha-fill, alpha the
        // covered share): the leaves' hashed threshold, so a crown covers
        // what its mesh does at any distance and its gaps stay gaps.
        const bool impostor = IsImpostorFlags((uint)data.materialParams.w);
        const float threshold = impostor
            ? max(AlphaCoverageThreshold(sourceUv, ddx(sourceUv), ddy(sourceUv)), 0.02)
            : data.viewPositionAlphaCutoff.w;
        clip(color.a * alphaMultiplier - threshold);
        // A surviving impostor pixel is wholly covered: its alpha was the
        // covered share, which shading must not read as thin leaf.
        if (impostor) color.a = 1.0;
        // Only surviving pixels fetch a separate color mip when needed.
        [branch] if (textureBias != alphaBias)
            color.rgb = baseColorMap.SampleBias(materialSampler, sourceUv, textureBias).rgb;
        return color;
    }
    return baseColorMap.SampleBias(materialSampler, sourceUv, textureBias);
}

// Height textures are white = raised unless the material marks them as depth
// maps (parallaxParams.w bit 0). The march below works in depth below the
// surface, so a raised texel has depth 0.
// Tangent-space normal from either a 3-channel map or a BC5 (two-channel)
// map. BC5 samples return blue = 0, which no valid tangent-space normal
// encodes (z >= 0), so Z is rebuilt from XY in that case.
float3 UnpackNormal(float3 encoded)
{
    float3 n = encoded * 2.0 - 1.0;
    if (encoded.z <= 0.0)
        n.z = sqrt(saturate(1.0 - dot(n.xy, n.xy)));
    return n;
}

// World-space triplanar sampling (Material::triplanarScale). p is the world
// position in texture repeats; dx/dy its screen derivatives, taken in uniform
// control flow by the caller so each projection can be fetched inside a
// branch. Projections: X faces map (z, -y), Y faces (x, z), Z faces (x, -y),
// so +v runs down the world on the side faces like the mesh importers' UVs.
float4 SampleTriplanar(Texture2D map, float3 p, float3 dx, float3 dy, float3 w)
{
    float4 result = 0.0;
    [branch] if (w.x > 0.0)
        result += map.SampleGrad(materialSampler, float2(p.z, -p.y),
            float2(dx.z, -dx.y), float2(dy.z, -dy.y)) * w.x;
    [branch] if (w.y > 0.0)
        result += map.SampleGrad(materialSampler, p.xz, dx.xz, dy.xz) * w.y;
    [branch] if (w.z > 0.0)
        result += map.SampleGrad(materialSampler, float2(p.x, -p.y),
            float2(dx.x, -dx.y), float2(dy.x, -dy.y)) * w.z;
    return result;
}

// Triplanar normal mapping: each projection's tangent-space normal is turned
// into a world-space offset along that projection's u and v axes (UDN blend)
// and added to the geometry normal.
float3 SampleTriplanarNormal(float3 p, float3 dx, float3 dy, float3 w,
    float3 geometryNormal, float strength)
{
    float3 offset = 0.0;
    [branch] if (w.x > 0.0)
    {
        const float3 t = UnpackNormal(normalMap.SampleGrad(materialSampler,
            float2(p.z, -p.y), float2(dx.z, -dx.y), float2(dy.z, -dy.y)).xyz);
        offset += w.x * float3(0.0, -t.y, t.x);
    }
    [branch] if (w.y > 0.0)
    {
        const float3 t = UnpackNormal(normalMap.SampleGrad(materialSampler,
            p.xz, dx.xz, dy.xz).xyz);
        offset += w.y * float3(t.x, 0.0, t.y);
    }
    [branch] if (w.z > 0.0)
    {
        const float3 t = UnpackNormal(normalMap.SampleGrad(materialSampler,
            float2(p.x, -p.y), float2(dx.x, -dx.y), float2(dy.x, -dy.y)).xyz);
        offset += w.z * float3(t.x, -t.y, 0.0);
    }
    // Keep only the part across the surface so the offset cannot flip it.
    offset -= geometryNormal * dot(offset, geometryNormal);
    return normalize(geometryNormal + offset * strength);
}

float SampleParallaxDepth(float2 uv, float2 uvDx, float2 uvDy, bool heightIsDepth)
{
    const float value = heightMap.SampleGrad(materialSampler, uv, uvDx, uvDy).r;
    return heightIsDepth ? value : 1.0 - value;
}

// parallaxParams.w packs the parallax flags in its integer part and the
// self-shadow strength (0..1, stored as 0..0.5) in its fraction.
static const uint ParallaxFlagHeightIsDepth = 1u;
static const uint ParallaxFlagSelfShadow = 2u;
static const uint ParallaxFlagClampUv = 4u;
static const uint ParallaxFlagDepthOffset = 8u;
static const uint ParallaxFlagCostView = 16u; // editor: fetch-count heat map

// Clip-space depth of the parallax hit, written by PSMain for
// PSParallaxDepthMain. Negative = no relief offset for this pixel.
static float g_parallaxClipDepth = -1.0;

struct ParallaxHit
{
    float2 uv;
    float depth;       // 0 = surface, 1 = heightScale below it
    float2 sampleDx;   // gradients every relief fetch uses
    float2 sampleDy;
    bool marched;      // false when the relief is below half a pixel
    float fetches;     // height-map samples taken (cost view)
};

// uvDx/uvDy are the screen derivatives of sourceUv, taken by the caller in
// uniform control flow. Every step samples with those gradients so the height
// fetches use the mip the surface footprint needs (plus the texture LOD bias)
// instead of the full-resolution level.
//
// A coarse linear march (half the authored step count) brackets the first
// intersection, then binary search plus a final secant step refines it.
// Refinement converges far faster than more linear steps, so edges stay
// smooth with fewer fetches (contact refinement).
ParallaxHit ParallaxOcclusion(
    float2 sourceUv, float2 uvDx, float2 uvDy, float3 viewDirectionTangent,
    float heightScale, float minimumSteps, float maximumSteps,
    float textureBias, bool heightIsDepth)
{
    ParallaxHit hit;
    hit.uv = sourceUv;
    hit.depth = 0.0;
    const float gradientScale = exp2(textureBias);
    hit.sampleDx = uvDx * gradientScale;
    hit.sampleDy = uvDy * gradientScale;
    hit.marched = false;
    hit.fetches = 0.0;

    float viewAngle = saturate(abs(viewDirectionTangent.z));
    float2 ray = viewDirectionTangent.xy /
        max(abs(viewDirectionTangent.z), 0.08) * heightScale;

    // Largest on-screen shift, in pixels, that the relief can produce. Below
    // about half a pixel parallax is invisible, so distant and grazing-far
    // surfaces skip the march entirely. With refinement, one linear step per
    // two traversed pixels is enough to find the right intersection.
    const float uvPerPixel = sqrt(max(abs(uvDx.x * uvDy.y - uvDx.y * uvDy.x),
        1e-14));
    const float parallaxPixels = length(ray) / uvPerPixel;
    [branch] if (parallaxPixels < 0.5)
        return hit;
    hit.marched = true;
    float layerCount = round(lerp(maximumSteps, minimumSteps, viewAngle) * 0.5);
    layerCount = clamp(min(layerCount, ceil(parallaxPixels * 0.5)), 4.0, 32.0);
    float layerDepth = 1.0 / layerCount;

    float currentLayerDepth = 0.0;
    float currentDepth = SampleParallaxDepth(sourceUv, hit.sampleDx,
        hit.sampleDy, heightIsDepth);
    float previousDepth = currentDepth;
    [loop]
    for (int step = 0; step < 32; ++step)
    {
        if (currentLayerDepth >= currentDepth || step >= (int)layerCount)
            break;
        previousDepth = currentDepth;
        currentLayerDepth += layerDepth;
        currentDepth = SampleParallaxDepth(sourceUv - ray * currentLayerDepth,
            hit.sampleDx, hit.sampleDy, heightIsDepth);
    }
    hit.fetches = 1.0 + round(currentLayerDepth * layerCount);
    [branch] if (currentLayerDepth <= 0.0)
        return hit; // raised texel right at the surface
    hit.fetches += 4.0;

    // f(t) = t - depth(t): negative above the relief, >= 0 inside it.
    float above = currentLayerDepth - layerDepth;
    float below = currentLayerDepth;
    float aboveError = above - previousDepth;
    float belowError = below - currentDepth;
    [unroll]
    for (int refine = 0; refine < 4; ++refine)
    {
        float middle = 0.5 * (above + below);
        float middleDepth = SampleParallaxDepth(sourceUv - ray * middle,
            hit.sampleDx, hit.sampleDy, heightIsDepth);
        float middleError = middle - middleDepth;
        if (middleError >= 0.0) { below = middle; belowError = middleError; }
        else { above = middle; aboveError = middleError; }
    }
    float errorRange = belowError - aboveError;
    float t = errorRange > 0.00001
        ? lerp(above, below, saturate(-aboveError / errorRange)) : below;
    hit.uv = sourceUv - ray * t;
    hit.depth = t;
    return hit;
}

// Soft self-shadow from the relief toward one light (Tatarchuk 2006): march
// from the hit point up to the surface and keep the largest blocker height,
// weighted so near blockers cast harder shadows than distant ones.
// Returns 1 = lit, 0 = fully occluded.
float ParallaxSelfShadow(ParallaxHit hit, float3 lightDirectionTangent,
    float heightScale, bool heightIsDepth, float steps)
{
    [branch] if (hit.depth <= 0.001 || lightDirectionTangent.z <= 0.0)
        return 1.0;
    // UV shift per unit of depth climbed toward the light.
    const float2 ray = lightDirectionTangent.xy /
        max(lightDirectionTangent.z, 0.08) * heightScale;
    const float stepDepth = hit.depth / steps;
    float occlusion = 0.0;
    [loop]
    for (float i = 1.0; i <= steps; i += 1.0)
    {
        const float rayDepth = hit.depth - stepDepth * i;
        const float surfaceDepth = SampleParallaxDepth(
            hit.uv + ray * (stepDepth * i), hit.sampleDx, hit.sampleDy,
            heightIsDepth);
        // Positive when the relief rises above the ray toward the light.
        occlusion = max(occlusion,
            (rayDepth - surfaceDepth) * (1.0 - (i - 1.0) / steps));
    }
    return 1.0 - saturate(occlusion * 8.0);
}

// Gather returns the same four depths as a bilinear comparison footprint.
// Clamp its origin inside the cascade tile; swizzles replicate edge texels
// without allowing adjacent atlas tiles (or a wrapping material sampler) in.
float4 GatherShadowDepths(int2 origin, int2 tileMinimum, int2 tileMaximum,
    float2 atlasSize)
{
    int2 safeOrigin = clamp(origin, tileMinimum, tileMaximum - 1);
    float4 depths = shadowMap.GatherRed(materialSampler,
        (float2(safeOrigin) + 1.0) / atlasSize).wzxy;
    if (origin.x < tileMinimum.x) depths = depths.xxzz;
    else if (origin.x >= tileMaximum.x) depths = depths.yyww;
    if (origin.y < tileMinimum.y) depths = depths.xyxy;
    else if (origin.y >= tileMaximum.y) depths = depths.zwzw;
    return depths;
}

// One atlas tile's filtered shadow at a light clip-space position. Tiles are
// square: 2 x 2 of them, or 2 x 3 with the refresh blend's spares
// (ObjectData::shadowAtlasTiles); a single cascade uses the whole map.
float SampleDirectionalShadowTile(ObjectData objectData,
    uint tile, float3 projected, int pcfRadius)
{
    float2 shadowUv = float2(projected.x * 0.5 + 0.5,
        0.5 - projected.y * 0.5);
    if (projected.z <= 0.0 || projected.z >= 1.0 ||
        any(shadowUv <= 0.0) || any(shadowUv >= 1.0))
        return 1.0;

    uint width = 0, height = 0;
    shadowMap.GetDimensions(width, height);
    uint cascadeCount = clamp((uint)objectData.shadowCascadeData.x, 1u, 4u);
    uint tileWidth = cascadeCount > 1u ? width / 2u : width;
    uint tileHeight = cascadeCount > 1u ? tileWidth : height;
    int2 tileOrigin = cascadeCount > 1u
        ? int2((tile & 1u) * tileWidth, (tile >> 1u) * tileHeight)
        : int2(0, 0);
    int radius = clamp(pcfRadius, 0, 4);
    // Interpolate the comparison result between neighboring texels. Snapping
    // the PCF kernel to an integer center makes shadow edges visibly blocky.
    float2 texelPosition = shadowUv * float2(tileWidth, tileHeight) - 0.5;
    int2 center = tileOrigin + int2(floor(texelPosition));
    float2 texelFraction = frac(texelPosition);
    int2 tileMaximum = tileOrigin + int2(
        (int)tileWidth - 1, (int)tileHeight - 1);
    // Shadow maps are reverse-Z (near the light = 1): a receiver is lit when
    // its biased depth is at least the stored caster depth.
    // Terrain asks for a single bilinear shadow tap. Keep that path to four
    // depth reads instead of entering the general PCF loop for every pixel.
    [branch] if (radius == 0)
    {
        float receiverDepth = projected.z + objectData.shadowParams.x;
        float4 comparisons = float4(receiverDepth.xxxx >= GatherShadowDepths(
            center, tileOrigin, tileMaximum, float2(width, height)));
        float s00 = comparisons.x, s10 = comparisons.y;
        float s01 = comparisons.z, s11 = comparisons.w;
        return lerp(lerp(s00, s10, texelFraction.x),
            lerp(s01, s11, texelFraction.x), texelFraction.y);
    }
    float receiverDepth = projected.z + objectData.shadowParams.x;
    float litSamples = 0.0;
    [branch] if (radius == 1)
    {
        // Four gathers cover the existing weighted 4x4 footprint exactly.
        [unroll] for (int y = -1; y <= 1; y += 2)
        [unroll] for (int x = -1; x <= 1; x += 2)
        {
            float2 weightsX = x == -1 ? float2(1.0 - texelFraction.x, 1.0)
                : float2(1.0, texelFraction.x);
            float2 weightsY = y == -1 ? float2(1.0 - texelFraction.y, 1.0)
                : float2(1.0, texelFraction.y);
            float4 comparisons = float4(receiverDepth.xxxx >= GatherShadowDepths(
                center + int2(x, y), tileOrigin, tileMaximum, float2(width, height)));
            litSamples += dot(comparisons, weightsX.xyxy * weightsY.xxyy);
        }
        return litSamples / 9.0;
    }
    [branch] if (radius == 2)
    {
        [unroll] for (int y = -2; y <= 3; ++y)
        [unroll] for (int x = -2; x <= 3; ++x)
        {
            float weightX = x == -2 ? 1.0 - texelFraction.x :
                (x == 3 ? texelFraction.x : 1.0);
            float weightY = y == -2 ? 1.0 - texelFraction.y :
                (y == 3 ? texelFraction.y : 1.0);
            int2 coordinate = clamp(center + int2(x, y),
                tileOrigin, tileMaximum);
            float storedDepth = shadowMap.Load(int3(coordinate, 0));
            litSamples += (receiverDepth >= storedDepth ? 1.0 : 0.0) *
                weightX * weightY;
        }
        return litSamples / 25.0;
    }
    const int minimumOffset = -radius;
    const int maximumOffset = radius + 1;
    [loop] for (int y = minimumOffset; y <= maximumOffset; ++y)
    [loop] for (int x = minimumOffset; x <= maximumOffset; ++x)
    {
        float weightX = x == minimumOffset ? 1.0 - texelFraction.x :
            (x == maximumOffset ? texelFraction.x : 1.0);
        float weightY = y == minimumOffset ? 1.0 - texelFraction.y :
            (y == maximumOffset ? texelFraction.y : 1.0);
        int2 coordinate = clamp(center + int2(x, y),
            tileOrigin, tileMaximum);
        float storedDepth = shadowMap.Load(int3(coordinate, 0));
        litSamples += (receiverDepth >= storedDepth ? 1.0 : 0.0) *
            weightX * weightY;
    }
    float diameter = 2.0 * radius + 1.0;
    return litSamples / (diameter * diameter);
}

// The previous image during a refresh blend: one bilinear comparison (four
// depths), not the full PCF kernel. Every shadow call site is inlined, so a
// second full kernel per site made Object.hlsl take many minutes to compile;
// the image being faded out needs no more than this for ~20 frames.
float SampleDirectionalShadowTileBilinear(ObjectData objectData,
    uint tile, float3 projected)
{
    float2 shadowUv = float2(projected.x * 0.5 + 0.5,
        0.5 - projected.y * 0.5);
    if (projected.z <= 0.0 || projected.z >= 1.0 ||
        any(shadowUv <= 0.0) || any(shadowUv >= 1.0))
        return 1.0;
    uint width = 0, height = 0;
    shadowMap.GetDimensions(width, height);
    uint tileSize = width / 2u;
    int2 tileOrigin = int2((tile & 1u) * tileSize, (tile >> 1u) * tileSize);
    int2 tileMaximum = tileOrigin + int2((int)tileSize - 1, (int)tileSize - 1);
    float2 texelPosition = shadowUv * float(tileSize) - 0.5;
    float2 texelFraction = frac(texelPosition);
    float receiverDepth = projected.z + objectData.shadowParams.x;
    float4 comparisons = float4(receiverDepth.xxxx >= GatherShadowDepths(
        tileOrigin + int2(floor(texelPosition)), tileOrigin, tileMaximum,
        float2(width, height)));
    return lerp(lerp(comparisons.x, comparisons.y, texelFraction.x),
        lerp(comparisons.z, comparisons.w, texelFraction.x), texelFraction.y);
}

// A cascade's filtered shadow, from the tile that holds its image
// (ObjectData::shadowAtlasTiles).
float SampleDirectionalShadowCascade(ObjectData objectData,
    uint cascade, float3 biasedPosition, int pcfRadius)
{
    float4 lightClip = mul(objectData.shadowViewProjections[cascade],
        float4(biasedPosition, 1.0));
    if (lightClip.w <= 0.0)
        return 1.0;
    const uint tiles = (uint)objectData.shadowAtlasTiles.x;
    return SampleDirectionalShadowTile(objectData,
        (tiles >> (3u * cascade)) & 7u, lightClip.xyz / lightClip.w, pcfRadius);
}

// The same, for the sun's lighting: while the cascade fades in after a
// refresh (SceneRendererShadows refresh blend), its previous image, kept in
// another tile and reached through the new projection plus a clip offset,
// is blended out by the new image's weight. Only the lighting lookup blends
// (fog shafts and canopy taps do not): every call site is inlined, and
// blending them all more than doubled Object.hlsl's compile time.
float SampleDirectionalShadowCascadeBlended(ObjectData objectData,
    uint cascade, float3 biasedPosition, int pcfRadius)
{
    float4 lightClip = mul(objectData.shadowViewProjections[cascade],
        float4(biasedPosition, 1.0));
    if (lightClip.w <= 0.0)
        return 1.0;
    const float3 projected = lightClip.xyz / lightClip.w;
    const uint tiles = (uint)objectData.shadowAtlasTiles.x;
    float shadow = SampleDirectionalShadowTile(objectData,
        (tiles >> (3u * cascade)) & 7u, projected, pcfRadius);
    // The blend slot of this cascade, if one is active.
    const float2 info = objectData.shadowAtlasTiles.yz;
    const bool first = info.x >= 0.0 && ((uint)info.x & 7u) == cascade;
    const bool second = info.y >= 0.0 && ((uint)info.y & 7u) == cascade;
    [branch] if (first || second)
    {
        const float4 blend = first ? objectData.shadowRefreshBlend[0]
            : objectData.shadowRefreshBlend[1];
        const float previous = SampleDirectionalShadowTileBilinear(objectData,
            (uint)(first ? info.x : info.y) >> 3u, projected + blend.xyz);
        shadow = lerp(previous, shadow, saturate(blend.w));
    }
    return shadow;
}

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

// Terrain trails (TerrainManager trails, TerrainTrails.h): polylines the
// scene's trail objects publish, packed by TerrainTrailNetwork::PackGpu into
// an RGBA32F texture in slot 3 (occlusionMap, unused by terrain): a bin grid
// of list starts, the list of segments within reach of each bin, and three
// texels per segment. The track is the distance to the nearest segment, so
// it is the same sharp line on every terrain level, near cell or far tile.
// Past the pixel footprint the soft edge widens and the strength falls by the
// same share, so a track narrower than a pixel stays a faint continuous line
// instead of breaking into spots. The footprint is measured across each
// segment (the pixel's ground derivatives on its normal): with the longest
// axis instead, a road running away from an eye-level camera was blurred
// across by the tens of metres a pixel spans along it and faded into the
// grass. CPU twin: TerrainTrailNetwork::Evaluate.
struct TerrainTrailHit
{
    float share;     // 0..1, strength included
    uint layer;      // paint layer the track shows
    uint crossable;  // layers it may run over (bit mask)
    float3 farColor; // its colour on far tiles
    uint segmentTexel; // the winning segment's first texel (TerrainTrailRoadPaint)
    float2 position;   // the sample point in the network's space
    float2 spread;     // pixel footprint across and along the winning segment, metres
    // Sidewalks (TerrainTrail::sidewalkLeft/Right): 0..1 past every roadbed,
    // and the layer they show.
    float sidewalk;
    uint sidewalkLayer;
};

float4 TerrainTrailTexel(uint index, uint width)
{
    return occlusionMap.Load(int3(int(index % width), int(index / width), 0));
}

// Metres from p to the triangle a, b, c (0 inside). CPU twin:
// TerrainTrails.cpp TriangleDistance.
float TerrainTrailTriangleDistance(float2 p, float2 a, float2 b, float2 c)
{
    const float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    const float s0 = (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
    const float s1 = (c.x - b.x) * (p.y - b.y) - (c.y - b.y) * (p.x - b.x);
    const float s2 = (a.x - c.x) * (p.y - c.y) - (a.y - c.y) * (p.x - c.x);
    const bool inside = area >= 0.0 ? (s0 >= 0.0 && s1 >= 0.0 && s2 >= 0.0) : (s0 <= 0.0 && s1 <= 0.0 && s2 <= 0.0);
    [branch] if (inside) return 0.0;
    const float2 ab = b - a, bc = c - b, ca = a - c;
    const float2 pa = p - a, pb = p - b, pc = p - c;
    const float dab = length(pa - ab * saturate(dot(pa, ab) / max(dot(ab, ab), 1e-8)));
    const float dbc = length(pb - bc * saturate(dot(pb, bc) / max(dot(bc, bc), 1e-8)));
    const float dca = length(pc - ca * saturate(dot(pc, ca) / max(dot(ca, ca), 1e-8)));
    return min(dab, min(dbc, dca));
}

// dx, dy: the pixel's ground derivatives (x, z), metres. Junction fills
// (core -1: TerrainTrails.h Segment::fill) are triangles of roadbed in
// junction corners; they lose ties to the roads (whose markings show) and
// carry no road record.
TerrainTrailHit TerrainTrailSample(ObjectData objectData, float3 worldPos, float2 dx, float2 dy)
{
    TerrainTrailHit hit;
    hit.share = 0.0; hit.layer = 0u; hit.crossable = 0u; hit.farColor = 0.0;
    hit.segmentTexel = 0u; hit.position = 0.0; hit.spread = 0.0;
    hit.sidewalk = 0.0; hit.sidewalkLayer = 0u;
    // Any roadbed's coverage (cores, junction fills): sidewalks end there.
    float bed = 0.0;
    const uint4 keys = objectData.terrainTrailKeys;
    [branch] if (keys.w == 0u) return hit;
    const float4 grid = objectData.terrainTrailGrid;
    const float2 position = worldPos.xz - objectData.terrainTrailOffset.xy;
    const int2 bin = int2(floor((position - grid.xy) * grid.z));
    const uint binsX = uint(grid.w);
    [branch] if (any(bin < 0) || uint(bin.x) >= binsX || uint(bin.y) >= keys.x) return hit;
    const uint binIndex = uint(bin.y) * binsX + uint(bin.x);
    const float4 starts = TerrainTrailTexel(binIndex >> 2u, keys.w);
    const uint lane = binIndex & 3u;
    const uint first = uint(starts[lane]);
    const uint last = lane < 3u ? uint(starts[lane + 1u])
        : uint(TerrainTrailTexel((binIndex >> 2u) + 1u, keys.w).x);
    float bestRank = 0.0, bestTrack = 0.0, bestMetres = 1e30;
    [loop] for (uint entry = first; entry < min(last, first + 48u); ++entry)
    {
        const uint segment = uint(TerrainTrailTexel(keys.y + (entry >> 2u), keys.w)[entry & 3u]);
        const uint texel = keys.z + segment * 4u;
        const float4 ends = TerrainTrailTexel(texel, keys.w);
        const float4 shape = TerrainTrailTexel(texel + 1u, keys.w);
        const float2 ab = ends.zw - ends.xy;
        const float2 along = ab * rsqrt(max(dot(ab, ab), 1e-8));
        const float2 across = float2(-along.y, along.x);
        float metres, spread, track, fade = 1.0;
        [branch] if (shape.x < 0.0)
        {
            // The triangle less the curb arc's circle (centre in the last
            // texel's zw, radius to b). CPU twin: TerrainTrails.cpp FillDistance.
            const float4 last = TerrainTrailTexel(texel + 3u, keys.w);
            const float2 c = float2(TerrainTrailTexel(texel + 2u, keys.w).w, last.x);
            const float d = max(max(TerrainTrailTriangleDistance(position, ends.xy, ends.zw, c),
                length(ends.zw - last.zw) - length(position - last.zw)), 0.0);
            spread = min(max(length(dx), length(dy)), 16.0);
            [branch] if (d >= shape.y + 0.5 * spread) continue;
            bed = max(bed, 1.0 - smoothstep(-0.5 * spread, 0.5 * spread, d));
            track = 1.0 - smoothstep(-0.5 * spread, shape.y + 0.5 * spread, d);
            metres = 1e3 + d;
        }
        else
        {
            const float t = saturate(dot(position - ends.xy, ab) / max(dot(ab, ab), 1e-8));
            metres = length(position - (ends.xy + ab * t));
            spread = min(max(abs(dot(dx, across)), abs(dot(dy, across))), 16.0);
            const float core = shape.x, edge = shape.y;
            // Sidewalks past the core on either side (widths in centimetres,
            // left * 4096 + right; the layer + 1 above bit 12 of shape.w).
            const uint sidewalkPlus = uint(shape.w) >> 12u;
            float reach = edge;
            [branch] if (sidewalkPlus != 0u)
            {
                const uint widths = uint(TerrainTrailTexel(texel + 2u, keys.w).w);
                // + right of the segment's direction (TerrainTrails.cpp Across).
                const float2 v = position - ends.xy;
                const bool right = along.y * v.x - along.x * v.y >= 0.0;
                const float width = float(right ? (widths & 4095u) : (widths >> 12u)) * 0.01;
                const float outer = core + width;
                reach = max(edge, outer);
                [branch] if (width > 0.0 && metres < outer + 0.5 * spread)
                {
                    const float s = smoothstep(core - 0.5 * spread, core + 0.5 * spread, metres) *
                        (1.0 - smoothstep(outer - 0.5 * spread, outer + 0.5 * spread, metres));
                    [branch] if (s > hit.sidewalk)
                    {
                        hit.sidewalk = s;
                        hit.sidewalkLayer = sidewalkPlus - 1u;
                    }
                }
            }
            [branch] if (metres >= reach + 0.5 * spread) continue;
            bed = max(bed, 1.0 - smoothstep(core - 0.5 * spread, core + 0.5 * spread, metres));
            track = 1.0 - smoothstep(core - 0.5 * spread, edge + 0.5 * spread, metres);
            fade = (core + edge) / (core + edge + spread);
        }
        // The winner as the CPU twin picks it: by share without the footprint
        // fade, ties (inside the cores of neighbouring segments) to the
        // nearest segment. With the fade, measured across each segment's own
        // direction, the segments of a bending road never tied: past a bend
        // the segment that ends there could win, its road space clamped to
        // its end inside the junction's clear zone, and crosswalk bars and
        // lane lines vanished in patches that moved with the view
        // (city, 2026-12-02). The tolerance covers the core's soft edge,
        // which each segment widens by its own footprint.
        const float rank = track * shape.z;
        const float tie = 1e-4;
        [branch] if (track > 0.0 && (rank > bestRank + tie || (rank >= bestRank - tie &&
            (track > bestTrack + tie || (track >= bestTrack - tie && metres < bestMetres)))))
        {
            bestRank = rank;
            bestTrack = track;
            bestMetres = metres;
            hit.share = rank * fade;
            const uint packed = uint(shape.w);
            hit.layer = (packed >> 6u) & 63u;
            hit.crossable = packed & 63u;
            hit.farColor = TerrainTrailTexel(texel + 2u, keys.w).rgb;
            hit.segmentTexel = texel;
            hit.spread = float2(spread, min(max(abs(dot(dx, along)), abs(dot(dy, along))), 16.0));
        }
    }
    hit.position = position;
    hit.sidewalk *= 1.0 - bed;
    return hit;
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

// Road paint (TerrainTrails.h TerrainRoadSurface; CPU twin TerrainRoadPaint,
// keep in step): a road's markings in road space, across (+ right, looking
// along the road) and along it from its first point. Lane lines morph from
// their start to their end offsets and stop short of junction stations,
// where crosswalk bars (along the road, repeated across it) lie past the
// other road's curb and a stop line crosses the approaching lanes. Bands
// thinner than a pixel widen and fade by the same share (no shimmer, no
// vanishing lines far away); wear removes paint in value-noise patches.
float RoadBand(float distance, float halfWidth, float footprint)
{
    const float spread = max(footprint, 1e-4);
    const float effective = max(halfWidth, 0.5 * spread);
    return saturate((effective - abs(distance)) / spread + 0.5) * (halfWidth / max(effective, 1e-5));
}

// Coverage of the bands [0, on] repeating every period.
float RoadPeriodic(float position, float period, float on, float footprint)
{
    float d = position - floor(position / period) * period - 0.5 * on;
    if (d > 0.5 * period) d -= period;
    return RoadBand(d, 0.5 * on, footprint);
}

// Metres from p to the segment a, b.
float RoadSegmentDistance(float2 p, float2 a, float2 b)
{
    const float2 ab = b - a;
    return length(p - (a + ab * saturate(dot(p - a, ab) / max(dot(ab, ab), 1e-8))));
}

// A gore (TerrainTrails.h TerrainRoadSurface::gores; CPU twin
// TerrainGorePaint): in a junction fill's triangle meet, a, b, border lines
// inside both road edges and chevrons at 45 degrees to the bisector, pointing
// at meet. gore: chevron spacing, chevron width, border line width.
float TerrainGorePaint(float2 p, float2 meet, float2 a, float2 b, float4 gore, float footprint)
{
    const float2 toA = a - meet, toB = b - meet;
    const float lengthA = length(toA), lengthB = length(toB);
    [branch] if (lengthA < 1e-4 || lengthB < 1e-4) return 0.0;
    const float lineWidth = max(gore.z, 0.0);
    const float border = max(RoadBand(RoadSegmentDistance(p, meet, a) - 0.5 * lineWidth, 0.5 * lineWidth, footprint),
        RoadBand(RoadSegmentDistance(p, meet, b) - 0.5 * lineWidth, 0.5 * lineWidth, footprint));
    const float2 bisector = normalize(toA / lengthA + toB / lengthB);
    const float2 v = p - meet;
    const float x = dot(v, bisector), y = bisector.x * v.y - bisector.y * v.x;
    const float period = max(gore.x, 0.5);
    // Stripes cross q at 45 degrees: the footprint along q is ~1.4 times wider.
    const float chevrons = RoadPeriodic(x - abs(y), period, clamp(gore.y, 0.0, period), 1.4142 * footprint);
    return max(border, chevrons);
}

// Bands across the road filter by the footprint across it, bands along it
// (dashes, crosswalk depth, stop lines) by the footprint along it.
float TerrainTrailRoadPaint(ObjectData objectData, TerrainTrailHit hit, out float3 colour)
{
    const float acrossFootprint = hit.spread.x, alongFootprint = hit.spread.y;
    colour = float3(0.62, 0.62, 0.6);
    [branch] if (hit.segmentTexel == 0u || hit.share <= 0.0) return 0.0;
    const uint width = objectData.terrainTrailKeys.w;
    const float4 extra = TerrainTrailTexel(hit.segmentTexel + 3u, width);
    const uint record = uint(extra.y);
    [branch] if (record == 0u) return 0.0;
    const float4 ends = TerrainTrailTexel(hit.segmentTexel, width);
    // A gore fill (core -1, its road's record): the triangle meet (a), b, c.
    [branch] if (TerrainTrailTexel(hit.segmentTexel + 1u, width).x < 0.0)
    {
        const float2 c = float2(TerrainTrailTexel(hit.segmentTexel + 2u, width).w, extra.x);
        const float4 g0 = TerrainTrailTexel(record, width);
        const float4 gore = TerrainTrailTexel(record + 7u, width);
        float gorePaint = TerrainGorePaint(hit.position, ends.xy, ends.zw, c, gore, max(acrossFootprint, alongFootprint));
        [branch] if (g0.z > 0.0 && gorePaint > 0.0)
        {
            const float worn = CanopyValueNoise(hit.position * 1.3) * 0.6 + CanopyValueNoise(hit.position * 5.1 + 17.3) * 0.4;
            gorePaint *= smoothstep(g0.z - 0.1, g0.z + 0.1, worn);
        }
        return gorePaint * hit.share;
    }
    const float2 ab = ends.zw - ends.xy;
    const float segmentLength = max(length(ab), 1e-5);
    const float2 direction = ab / segmentLength;
    const float2 offset = hit.position - ends.xy;
    const float along = extra.x + clamp(dot(offset, direction), 0.0, segmentLength);
    const float across = direction.y * offset.x - direction.x * offset.y;

    const float4 r0 = TerrainTrailTexel(record, width);       // length, lines, wear, flags
    const float4 r1 = TerrainTrailTexel(record + 1u, width);  // half-widths, crosswalk offset, depth
    const float4 r2 = TerrainTrailTexel(record + 2u, width);  // bar width, spacing, stop gap, stop width
    const float4 forward = TerrainTrailTexel(record + 3u, width);
    const float4 backward = TerrainTrailTexel(record + 4u, width);
    const float4 r5 = TerrainTrailTexel(record + 5u, width);  // dash, gap, stall stretches, stall line width
    const uint flags = uint(r0.w);
    const float u = saturate(along / max(r0.x, 1e-3));
    const float halfWidth = lerp(r1.x, r1.y, u);
    const float inside = RoadBand(across, halfWidth, acrossFootprint);
    [branch] if (inside <= 0.0) return 0.0;

    float paint = 0.0, clearOfLines = 0.0;
    [unroll] for (uint k = 0u; k < 2u; ++k)
    {
        const uint stationTexel = uint(k == 0u ? extra.z : extra.w);
        [branch] if (stationTexel == 0u) continue;
        const float4 station = TerrainTrailTexel(stationTexel, width);
        const float d = along - station.x;
        const float distance = abs(d);
        // Inside the junction no lane lines, on either side: a side without
        // a crosswalk or stop line used to keep its lines, which ran on
        // through the junction (city, 2026-12-01).
        if (distance < station.y) { clearOfLines = 1.0; continue; }
        if ((uint(station.z) & (d < 0.0 ? 1u : 2u)) == 0u) continue;
        const float crosswalk0 = station.y + r1.z, crosswalk1 = crosswalk0 + r1.w;
        const float stop0 = crosswalk1 + r2.z, stop1 = stop0 + r2.w;
        if (distance >= stop1 + alongFootprint) continue;
        if (distance < stop1) clearOfLines = 1.0;
        [branch] if ((flags & 1u) != 0u)
        {
            const float margin = 0.3;
            const float bars = RoadBand(distance - 0.5 * (crosswalk0 + crosswalk1), 0.5 * r1.w, alongFootprint) *
                RoadPeriodic(across + halfWidth - margin - 0.5 * (r2.y - r2.x), r2.y, r2.x, acrossFootprint) *
                RoadBand(across, halfWidth - margin, acrossFootprint);
            paint = max(paint, bars);
        }
        [branch] if ((flags & 2u) != 0u)
        {
            const float4 spans = d < 0.0 ? forward : backward;
            const float2 span = lerp(spans.xy, spans.zw, u);
            [branch] if (span.x <= span.y)
                paint = max(paint, RoadBand(distance - 0.5 * (stop0 + stop1), 0.5 * r2.w, alongFootprint) *
                    RoadBand(across - 0.5 * (span.x + span.y), 0.5 * (span.y - span.x), acrossFootprint));
        }
    }
    [branch] if (clearOfLines < 1.0)
    {
        const uint lines = min(uint(r0.y), 16u);
        [loop] for (uint i = 0u; i < lines; ++i)
        {
            const float4 marking = TerrainTrailTexel(record + 8u + i, width);
            float coverage = RoadBand(across - lerp(marking.x, marking.y, u), 0.5 * marking.z, acrossFootprint);
            const uint kind = uint(marking.w);
            [branch] if ((kind & 1u) != 0u && coverage > 0.0)
                coverage *= RoadPeriodic(along, max(r5.x + r5.y, 0.01), r5.x, alongFootprint);
            [branch] if (coverage > paint)
            {
                paint = coverage;
                colour = (kind & 2u) != 0u ? float3(0.6, 0.42, 0.06) : float3(0.62, 0.62, 0.6);
            }
        }
        // Parking stalls: a line along the parking lane's traffic edge, a
        // tick across it at every stall's end (white).
        const uint stallCount = min(uint(r5.z), 16u);
        [branch] if (stallCount > 0u)
        {
            const float4 r6 = TerrainTrailTexel(record + 6u, width);   // parking widths: left0, right0, left1, right1
            const float2 parking = lerp(r6.xy, r6.zw, u);
            const float half = 0.5 * r5.w;
            float stallPaint = 0.0;
            [loop] for (uint j = 0u; j < stallCount; ++j)
            {
                const float4 stalls = TerrainTrailTexel(record + 8u + uint(r0.y) + j, width);   // from, to, side, length
                [branch] if (along < stalls.x - half - alongFootprint || along > stalls.y + half + alongFootprint) continue;
                const float alongBand = RoadBand(along - 0.5 * (stalls.x + stalls.y), 0.5 * (stalls.y - stalls.x) + half,
                    alongFootprint);
                const float ticks = max(RoadPeriodic(along - stalls.x + half, max(stalls.w, 1.0), 2.0 * half, alongFootprint),
                    RoadBand(along - stalls.y, half, alongFootprint));
                [unroll] for (int k = 0; k < 2; ++k)
                {
                    const float side = k == 0 ? -1.0 : 1.0;
                    [branch] if (stalls.z != 0.0 && stalls.z != side) continue;
                    const float lane = k == 0 ? parking.x : parking.y;
                    [branch] if (lane < 0.5) continue;
                    const float fromCurb = halfWidth - across * side;
                    const float edge = RoadBand(fromCurb - lane, half, acrossFootprint);
                    const float tick = RoadBand(fromCurb - 0.5 * lane, 0.5 * lane, acrossFootprint) * ticks;
                    stallPaint = max(stallPaint, max(edge, tick) * alongBand);
                }
            }
            [branch] if (stallPaint > paint)
            {
                paint = stallPaint;
                colour = float3(0.62, 0.62, 0.6);
            }
        }
    }
    [branch] if (r0.z > 0.0 && paint > 0.0)
    {
        const float worn = CanopyValueNoise(hit.position * 1.3) * 0.6 + CanopyValueNoise(hit.position * 5.1 + 17.3) * 0.4;
        paint *= smoothstep(r0.z - 0.1, r0.z + 0.1, worn);
    }
    return paint * inside * hit.share;
}

// Facade grime (Material::weathering): vertical rain streaks (narrow across
// the wall, long down it) and blotches at two scales, in world space so any
// wall of any building shares them. Walls only for the streaks; 0..1.
float WeatheringGrime(float3 worldPos, float3 normal, float amount)
{
    const float along = abs(normal.x) > abs(normal.z) ? worldPos.z : worldPos.x;
    const float wall = 1.0 - smoothstep(0.5, 0.8, abs(normal.y));
    float streak = CanopyValueNoise(float2(along * 1.7, worldPos.y * 0.06)) * 0.7 +
        CanopyValueNoise(float2(along * 4.3 + 3.1, worldPos.y * 0.12)) * 0.3;
    streak = smoothstep(0.55, 0.9, streak) * wall;
    float blotch = CanopyValueNoise(float2(along, worldPos.y) * 0.09 + worldPos.xz * 0.02) * 0.6 +
        CanopyValueNoise(float2(along, worldPos.y) * 0.37 + 7.1) * 0.4;
    blotch = smoothstep(0.4, 0.85, blotch);
    return saturate(amount * (0.6 * streak + 0.4 * blotch));
}

// Decay (Material::weathering above 1, the part over 1): what years without
// upkeep add to the grime. x: moss and algae, in large patches that favour
// ledges and other upward faces and thin out on bare wall; y: heavy dark
// staining, broad washes down the wall. World space, 0..1 each.
float2 WeatheringDecay(float3 worldPos, float3 normal, float decay)
{
    const float along = abs(normal.x) > abs(normal.z) ? worldPos.z : worldPos.x;
    const float2 face = float2(along, worldPos.y);
    // Ledges and sills collect it; a flat roof (straight up) is not all moss.
    const float ledge = smoothstep(0.25, 0.7, normal.y) * (1.0 - 0.75 * smoothstep(0.9, 0.99, normal.y));
    float patch = CanopyValueNoise(face * 0.045 + worldPos.xz * 0.013) * 0.55 +
        CanopyValueNoise(face * 0.21 + 11.3) * 0.3 + CanopyValueNoise(face * 1.3 + 4.7) * 0.15;
    const float moss = smoothstep(0.5 - 0.2 * ledge, 0.66 - 0.2 * ledge, patch) * decay;
    float wash = CanopyValueNoise(float2(along * 0.33, worldPos.y * 0.035) + 23.9) * 0.65 +
        CanopyValueNoise(float2(along * 1.1, worldPos.y * 0.1) + 5.3) * 0.35;
    const float stain = smoothstep(0.42, 0.78, wash) * decay * (1.0 - 0.6 * ledge);
    return float2(moss, stain);
}

// Foliage colour variation (Material::foliageColorVariation, carried in
// textureUvSets1.w): world-space noise at crown (~9 m) and stand (~70 m)
// scales trades red against blue around the green (yellow-green to
// blue-green) and scales the value, so a forest is not one flat green.
// World-anchored, so near leaf cards and card crowns that
// share the amount agree as LODs change.
float3 ApplyFoliageVariation(float3 color, float3 worldPosition, float amount)
{
    const float crown = CanopyValueNoise(worldPosition.xz * (1.0 / 9.0)) - 0.5;
    const float stand = CanopyValueNoise(worldPosition.xz * (1.0 / 70.0) + 31.7) - 0.5;
    const float hue = clamp(stand * 1.3 + crown * 0.7, -0.75, 0.75);
    const float value = 1.0 + amount * (crown * 0.32 + stand * 0.24);
    const float3 tint = float3(1.0 + 0.28 * hue, 1.0 - 0.04 * abs(hue), 1.0 - 0.28 * hue);
    return color * lerp(1.0, tint, amount) * value;
}

// Leaf lighting for masked foliage (Material::foliageTranslucency, carried in
// subsurfaceTransmission.y; .md/todo.md Foliage Phase 1). Meshes cooked by
// tools/cook_foliage_lighting.py carry crown data in uv1: x = canopy
// occlusion (1 on the crown's outer shell, ~0.2 deep inside), y = 4 + depth
// into the crown. Real UVs never reach 3.5, so that marks a cooked mesh.
// Cooked vertex normals are bent toward the crown surface and point outward,
// so they are kept on both card faces instead of flipping with the face.
struct FoliageLeaf
{
    bool on;
    bool cooked;
    float translucency;
    float occlusion;
    float crownScatter; // Material::foliageCrownScatter
    float specular;     // Material::foliageSpecular (sun highlight strength)
};

FoliageLeaf GetFoliageLeaf(ObjectData data, uint flags, float2 uv1)
{
    FoliageLeaf leaf;
    leaf.translucency = data.subsurfaceTransmission.y;
    leaf.crownScatter = saturate(data.subsurfaceTransmission.z);
    leaf.specular = 1.0 - saturate(data.subsurfaceTransmission.w);
    leaf.on = leaf.translucency > 0.0 && (flags & 32u) != 0u;
    leaf.cooked = leaf.on && uv1.y > 3.5;
    leaf.occlusion = leaf.cooked ? saturate(uv1.x) : 1.0;
    return leaf;
}

// The normal a cooked leaf offsets its shadow lookup along: the real card
// (triangle) normal turned toward the light. Its shading normal is bent toward
// the crown, which no longer says how edge-on the card is to the sun, so the
// normal-offset bias built from it left grazing cards self-shadowing in
// diagonal bands.
float3 FoliageShadowNormal(FoliageLeaf leaf, float3 facet, float3 shadingNormal,
    float3 lightDirection)
{
    const float facetLength = length(facet);
    if (!leaf.cooked || facetLength <= 1.0e-12)
        return shadingNormal;
    const float3 card = facet / facetLength;
    return dot(card, lightDirection) < 0.0 ? -card : card;
}

// Extra diffuse that wraps a leaf's lighting past the terminator: light
// scatters inside a crown, so its shadow side is not a hard Lambert edge.
// Added on top of the regular n.l term, so it is zero where n.l = 1.
float FoliageWrapExtra(float nDotLRaw)
{
    return saturate((nDotLRaw + 0.5) / 1.5) - saturate(nDotLRaw);
}

// Sunlight through a thin leaf: a diffuse back term on the side away from
// the light plus forward scattering when looking toward it. The light is
// filtered by the leaf (brighter, yellower green). A leaf inside the crown's
// shadow transmits little, and the canopy shell scales it so outer leaves
// glow while the crown interior stays dark. radiance excludes 1 / PI.
float3 FoliageTransmission(float3 albedo, float3 radiance, float3 n, float3 v,
    float3 l, float shadow, FoliageLeaf leaf)
{
    const float back = saturate(-dot(n, l));
    const float forward = pow(saturate(dot(-v, l)), 4.0);
    const float shell = leaf.occlusion * leaf.occlusion;
    const float3 filtered = albedo * float3(1.05, 1.2, 0.5);
    // Light that already passed through the leaves above: a shaded leaf under
    // a sunlit canopy is lit from every side by green, scattered light, so
    // crown undersides are dark but not black (they were ~5x darker than the
    // reference frames' crowns once the sky fill was no longer over-bright).
    // It follows the leaf's shadow, so a whole tree in terrain shade keeps a
    // little of it too; small enough not to read as sunlight.
    // Scaled by the material's crown scatter, as is the 8 % of forward light
    // kept in full shadow: plants standing in another tree's shade (the
    // woodland pack's bushes and tall grass cards) were lit with 30 % of the
    // sun through their own leaf colour under the canopy, while the rocks,
    // ferns and ground beside them had sky light only (yellow-orange blades
    // glowing at ForestFloor, 2026-11-22). Those materials set it to 0.
    const float crown = leaf.crownScatter;
    const float scattered = 0.3 * (1.0 - shadow) * lerp(0.5, 1.0, leaf.occlusion) * crown;
    return filtered * radiance * (leaf.translucency / PI) *
        ((0.35 * back + 0.9 * forward) * lerp(0.08 * crown, 1.0, shadow) * shell + scattered);
}

// Forest canopy painted on distant terrain past the real trees' draw
// distance (TerrainManager::farCanopyDistance, in terrainMacroParams.z): the
// canopy colour (.030, .052, .020 at the macro map's .85 brightness).
static const float3 TerrainCanopyColor = float3(0.0255, 0.0442, 0.017);

// Bumpy canopy over forested distant terrain (macro map alpha = cover):
// tree-crown, clump and stand-scale height noise tilts the normal, and its
// hollows darken (crown occlusion). Each octave fades out once a pixel spans
// half its period, so far hills do not shimmer. Returns the occlusion; the
// normal is updated in place.
float ApplyDistantCanopy(inout float3 surfaceNormal, float3 worldPosition,
    float footprint, float cover, float strength)
{
    if (cover <= 0.0 || strength <= 0.0) return 1.0;
    const float periods[3] = { 14.0, 42.0, 130.0 };
    const float amplitudes[3] = { 0.30, 0.22, 0.14 };
    float2 slope = 0.0;
    float occlusion = 0.0;
    [unroll] for (uint octave = 0u; octave < 3u; ++octave)
    {
        const float period = periods[octave];
        const float fade = 1.0 - smoothstep(0.25 * period, 0.5 * period, footprint);
        if (fade <= 0.0) continue;
        const float2 p = worldPosition.xz / period + float(octave) * 17.3;
        const float step = 0.2;
        const float h = CanopyValueNoise(p);
        const float2 gradient = float2(CanopyValueNoise(p + float2(step, 0.0)),
            CanopyValueNoise(p + float2(0.0, step))) - h;
        // Relief height = amplitude * period, so its slope is amplitude-scaled.
        slope += gradient / step * amplitudes[octave] * fade;
        occlusion += (1.0 - h) * amplitudes[octave] * fade;
    }
    const float amount = cover * strength;
    surfaceNormal = normalize(surfaceNormal - float3(slope.x, 0.0, slope.y) * amount);
    return 1.0 - saturate(occlusion * 0.9 * amount);
}

// Terrain-scale sun visibility from the far height grid (see
// TerrainManager::GetSunShadowMap), bound in the emissive slot, which terrain
// does not use. Outside the map, and when disabled, the sun is unoccluded.
float TerrainLongRangeShadow(ObjectData objectData, float3 worldPosition)
{
    [branch] if (objectData.terrainSunShadow.z <= 0.0)
        return 1.0;
    const float2 uv = (worldPosition.xz - objectData.terrainSunShadow.xy) *
        objectData.terrainSunShadow.zw;
    if (any(uv < 0.0) || any(uv > 1.0))
        return 1.0;
    return emissiveMap.SampleLevel(materialSampler, uv, 0.0).r;
}

float EvaluateDirectionalShadow(ObjectData objectData, SceneLightData light,
    float3 worldPosition, float3 surfaceNormal, float3 lightDirection,
    int pcfRadius)
{
    // Skip filtering for disabled shadows. Backends still bind a valid null
    // descriptor for empty texture slots, including this shader's atlas.
    [branch] if (light.params.z < 0.0 || light.params.w <= 0.0)
        return 1.0;

    // An impostor's camera-facing views lie inside its own caster (the views
    // turned toward the light). Test from a point beyond the crown toward the
    // light, so hills and other trees still shade it but its own caster cannot.
    if (IsImpostorFlags((uint)objectData.materialParams.w))
        worldPosition += lightDirection * 14.0;
    float normalFacing = saturate(dot(surfaceNormal, lightDirection));
    // Normal offset in world units, grown with each cascade's extent: far
    // cascades have proportionally larger texels, and a fixed offset that
    // suits the first one leaves grazing-lit ground (terrain at a low sun)
    // banded with self-shadowing acne farther out. It follows the sine of the
    // angle to the light: (1 - cos) left facades half turned to a low sun
    // (N.L 0.5-0.8) almost unbiased, striped in the far cascades and crawling
    // as the cascades follow the camera (city towers, 2026-12-01).
    const float normalOffset = objectData.shadowParams.y *
        sqrt(saturate(1.0 - normalFacing * normalFacing));
    const float firstExtent = max(objectData.shadowCascadeSplits.x, 0.001);
    uint cascadeCount = clamp((uint)objectData.shadowCascadeData.x, 1u, 4u);
    // Radial bands keep a fixed receiver in the same cascade when the player
    // turns in place. Camera-forward depth makes shadows change with look.
    float viewDistance = distance(worldPosition,
        objectData.viewPositionAlphaCutoff.xyz);
    if (viewDistance >= objectData.shadowCascadeData.w)
        return 1.0;
    uint cascade = 0u;
    if (cascadeCount > 1u && viewDistance > objectData.shadowCascadeSplits.x)
        cascade = 1u;
    if (cascadeCount > 2u && viewDistance > objectData.shadowCascadeSplits.y)
        cascade = 2u;
    if (cascadeCount > 3u && viewDistance > objectData.shadowCascadeSplits.z)
        cascade = 3u;

    const float cascadeExtent = cascade == 0u ? firstExtent :
        max(objectData.shadowCascadeSplits[cascade], firstExtent);
    float3 biasedPosition = worldPosition + surfaceNormal *
        normalOffset * (cascadeExtent / firstExtent);
    float filtered = SampleDirectionalShadowCascadeBlended(
        objectData, cascade, biasedPosition, pcfRadius);
    if (cascade + 1u < cascadeCount)
    {
        float previousSplit = cascade == 0u ? objectData.shadowCameraData.w :
            objectData.shadowCascadeSplits[cascade - 1u];
        float boundary = objectData.shadowCascadeSplits[cascade];
        float blendWidth = max((boundary - previousSplit) *
            objectData.shadowCascadeData.z, 0.0001);
        float cascadeBlend = saturate(
            (viewDistance - (boundary - blendWidth)) / blendWidth);
        if (cascadeBlend > 0.0)
        {
            const float nextExtent = max(cascade + 1u < 4u ?
                objectData.shadowCascadeSplits[cascade + 1u] : cascadeExtent, cascadeExtent);
            float nextFiltered = SampleDirectionalShadowCascadeBlended(
                objectData, cascade + 1u, worldPosition + surfaceNormal *
                    normalOffset * (nextExtent / firstExtent), pcfRadius);
            filtered = lerp(filtered, nextFiltered, cascadeBlend);
        }
    }
    float farFadeWidth = max(objectData.shadowCascadeData.w *
        objectData.shadowCascadeData.z, 0.0001);
    float farFade = saturate((viewDistance -
        (objectData.shadowCascadeData.w - farFadeWidth)) / farFadeWidth);
    filtered = lerp(filtered, 1.0, farFade);
    return lerp(1.0, filtered,
        saturate(light.params.w * objectData.shadowParams.z));
}

// Sun visibility of a point in the air for light shafts: one bilinear tap
// of the cascade covering `viewDistance`. Lit beyond the shadow range.
float FogShaftSunVisibility(ObjectData objectData, float3 position,
    float viewDistance, uint cascadeCount)
{
    if (viewDistance >= objectData.shadowCascadeSplits[cascadeCount - 1u])
        return 1.0;
    uint cascade = 0u;
    if (cascadeCount > 1u && viewDistance > objectData.shadowCascadeSplits.x)
        cascade = 1u;
    if (cascadeCount > 2u && viewDistance > objectData.shadowCascadeSplits.y)
        cascade = 2u;
    if (cascadeCount > 3u && viewDistance > objectData.shadowCascadeSplits.z)
        cascade = 3u;
    return SampleDirectionalShadowCascade(objectData, cascade, position, 0);
}

// Sky visibility under a canopy (.md/todo.md Foliage Phase 3). The sun's shadow
// map already records where tree crowns are: five taps on a 3 m disk, 2.5 m
// above the surface (so the surface itself and low plants do not count),
// average to how open the canopy is, and ambient (sky) light scales with it.
// Under a dense forest that is ~35 % of the open-sky ambient, which is most
// of why forest interiors read darker than meadows. No new textures: it
// reuses the cascades. The estimate sits a little downwind of the crowns
// (shadows fall away from the sun) and fades out toward the shadow range's
// end, where the cascades stop.
// One canopy tap: sun visibility at `position`, counting only casters nearer
// the light than `margin` (clip depth) beyond it.
float CanopyTap(ObjectData objectData, uint cascade, float3 position, float margin)
{
    float4 lightClip = mul(objectData.shadowViewProjections[cascade], float4(position, 1.0));
    if (lightClip.w <= 0.0)
        return 1.0;
    const uint tiles = (uint)objectData.shadowAtlasTiles.x;
    return SampleDirectionalShadowTile(objectData, (tiles >> (3u * cascade)) & 7u,
        lightClip.xyz / lightClip.w + float3(0.0, 0.0, margin), 0);
}

// The canopy taps' margin: how far the receiving surface itself comes toward
// the light across a texel of the cascade (its depth slope, from its normal
// carried into the cascade's orthographic clip space; reverse-Z, so the
// margin is added). Without it a flat roof or open ground under a low sun,
// steep to the light, hid its own taps 2.5 m above it in the coarse far
// cascades, and its sky light came out in bands. Limited at 84 degrees to
// the light.
float CanopySelfMargin(ObjectData objectData, uint cascade, float3 surfaceNormal)
{
    const float4x4 m = objectData.shadowViewProjections[cascade];
    const float3 r0 = m[0].xyz, r1 = m[1].xyz, r2 = m[2].xyz;
    const float3 clipNormal = float3(dot(surfaceNormal, cross(r1, r2)),
        dot(surfaceNormal, cross(r2, r0)), dot(surfaceNormal, cross(r0, r1)));
    const float3 lightAxis = normalize(cross(r0, r1));   // clip depth's world direction
    const float facing = abs(dot(surfaceNormal, lightAxis));
    const float tangent = sqrt(saturate(1.0 - facing * facing)) / max(facing, 1.0e-4);
    const float2 slope = abs(clipNormal.xy) / max(abs(clipNormal.z), 1.0e-20) *
        min(1.0, 9.5 / max(tangent, 1.0e-4));   // clip depth per clip x, y
    uint width = 0, height = 0;
    shadowMap.GetDimensions(width, height);
    const uint cascadeCount = clamp((uint)objectData.shadowCascadeData.x, 1u, 4u);
    const float tile = cascadeCount > 1u ? width / 2u : width;
    return (slope.x + slope.y) * 2.0 / tile;   // one texel each way
}

// Sky visibility under a canopy (.md/todo.md Foliage Phase 3). The sun's shadow
// map already records where tree crowns are: five taps on a 3 m disk, 2.5 m
// above the surface (so the surface itself and low plants do not count),
// average to how open the canopy is, and ambient (sky) light scales with it.
// Under a dense forest that is ~35 % of the open-sky ambient, which is most
// of why forest interiors read darker than meadows. No new textures: it
// reuses the cascades. The estimate sits a little downwind of the crowns
// (shadows fall away from the sun) and fades out toward the shadow range's
// end, where the cascades stop.
// surfaceNormal (geometric): the taps ignore the surface's own depth across a
// texel (CanopySelfMargin).
float CanopySkyVisibility(ObjectData objectData, float3 worldPos, float3 surfaceNormal)
{
    [branch] if (objectData.shadowCascadeData.x < 0.5 || objectData.shadowParams.z <= 0.0 ||
        objectData.shadowCascadeData.y <= 0.0)
        return 1.0;
    const uint cascadeCount = clamp((uint)objectData.shadowCascadeData.x, 1u, 4u);
    const float range = objectData.shadowCascadeSplits[cascadeCount - 1u];
    const float viewDistance = distance(worldPos, objectData.viewPositionAlphaCutoff.xyz);
    [branch] if (viewDistance >= range)
        return 1.0;
    uint cascade = 0u;
    if (cascadeCount > 1u && viewDistance > objectData.shadowCascadeSplits.x)
        cascade = 1u;
    if (cascadeCount > 2u && viewDistance > objectData.shadowCascadeSplits.y)
        cascade = 2u;
    if (cascadeCount > 3u && viewDistance > objectData.shadowCascadeSplits.z)
        cascade = 3u;
    const float3 center = worldPos + float3(0.0, 2.5, 0.0);
    const float margin = CanopySelfMargin(objectData, cascade, surfaceNormal);
    float lit = CanopyTap(objectData, cascade, center, margin);
    lit += CanopyTap(objectData, cascade, center + float3(3.0, 0.0, 0.0), margin);
    lit += CanopyTap(objectData, cascade, center - float3(3.0, 0.0, 0.0), margin);
    lit += CanopyTap(objectData, cascade, center + float3(0.0, 0.0, 3.0), margin);
    lit += CanopyTap(objectData, cascade, center - float3(0.0, 0.0, 3.0), margin);
    const float visibility = lerp(0.35, 1.0, smoothstep(0.0, 0.65, lit * 0.2));
    // shadowCascadeData.y: the scene's strength (SceneSettings::canopySkyShade).
    return lerp(1.0, lerp(visibility, 1.0, saturate((viewDistance - 0.7 * range) / (0.3 * range))),
        saturate(objectData.shadowCascadeData.y));
}

float CanopySkyVisibility(ObjectData objectData, float3 worldPos)
{
    return CanopySkyVisibility(objectData, worldPos, float3(0.0, 1.0, 0.0));
}

// Opacity-weighted sun visibility along the fogged view ray, for
// ApplyAtmosphereFogShadowed. The ray is cut into segments spaced
// quadratically (finer near the camera, where shafts are resolved); each
// segment's analytic fog opacity is weighted by the shadow at one point
// inside it, offset by a per-pixel dither. The range uses the view-wide
// cascade splits, not the per-object shadowCascadeData.w, so shafts do not
// break at object edges. pixel.x < 0 samples segment centers.
float ObjectFogSunVisibility(ObjectData objectData, float3 worldPos,
    float2 pixel)
{
    const float4 fog0 = objectData.atmosphereFog0;
    const float4 fog1 = objectData.atmosphereFog1;
    const uint sampleCount = min(AtmosphereShaftSampleCount(fog0), 32u);
    [branch] if (sampleCount == 0u || objectData.shadowCascadeData.x < 0.5 ||
        all(objectData.atmosphereFog3.rgb <= 0.0))
        return 1.0;
    const float4 fog3 = objectData.atmosphereFog3;
    const float3 cameraPos = objectData.viewPositionAlphaCutoff.xyz;
    const float3 toSurface = worldPos - cameraPos;
    const float distanceToSurface = length(toSurface);
    const float startDistance = AtmosphereStartDistance(fog0, fog1);
    const float rayLength = max(distanceToSurface - startDistance, 0.0);
    const uint cascadeCount =
        clamp((uint)objectData.shadowCascadeData.x, 1u, 4u);
    const float marchLength = min(rayLength, objectData.shadowCascadeSplits[
        cascadeCount - 1u] - startDistance);
    [branch] if (marchLength <= 0.0)
        return 1.0;
    const float3 viewDirection = toSurface / max(distanceToSurface, 1e-4);
    const float totalOpacity = 1.0 - exp(-AtmosphereScalarOpticalDepth(cameraPos,
        viewDirection, rayLength, fog0, fog1, fog3));
    [branch] if (totalOpacity < 1e-5)
        return 1.0;
    // Interleaved gradient noise: a stable screen-space dither. There is no
    // temporal resolve, so it is not animated.
    const float jitter = pixel.x < 0.0 ? 0.5 : frac(52.9829189 *
        frac(dot(pixel, float2(0.06711056, 0.00583715))));
    const float3 rayStart = cameraPos + viewDirection * startDistance;
    const float inverseCount = 1.0 / (float)sampleCount;
    float previousTransmittance = 1.0;
    float litOpacity = 0.0;
    [loop] for (uint i = 0u; i < sampleCount; ++i)
    {
        const float segmentEnd = (float)(i + 1u) * inverseCount;
        const float transmittance = exp(-AtmosphereScalarOpticalDepth(cameraPos,
            viewDirection, marchLength * segmentEnd * segmentEnd, fog0, fog1, fog3));
        const float sampleFraction = ((float)i + jitter) * inverseCount;
        const float sampleDistance = marchLength * sampleFraction *
            sampleFraction;
        const float visibility = FogShaftSunVisibility(objectData,
            rayStart + viewDirection * sampleDistance,
            startDistance + sampleDistance, cascadeCount);
        litOpacity += (previousTransmittance - transmittance) * visibility;
        previousTransmittance = transmittance;
    }
    // Fog past the shadow range is sunlit.
    litOpacity += previousTransmittance - (1.0 - totalOpacity);
    return saturate(litOpacity / totalOpacity);
}

// Applies the scene height fog to a final surface color. Entry points call
// this once on their output; material shaders that wrap the surface function
// (Water, Foliage) call it after their own shading. `pixel` (SV_POSITION.xy)
// dithers the light-shaft samples; the overload without it samples segment
// centers, which bands slightly but stays correct.
float4 ApplyObjectAtmosphereFog(float4 color, float3 worldPos,
    uint objectIndex, float2 pixel)
{
    const ObjectData fogObject = objects[(draw.drawFlags & 0x13080000u) != 0u
        ? objectIndex : draw.objectIndex];
    [branch] if (fogObject.atmosphereFog0.w < 0.5)
        return color;
    return float4(ApplyAtmosphereFogShadowed(color.rgb, worldPos,
        fogObject.viewPositionAlphaCutoff.xyz, fogObject.atmosphereFog0,
        fogObject.atmosphereFog1, fogObject.atmosphereFog2,
        fogObject.atmosphereFog3,
        ObjectFogSunVisibility(fogObject, worldPos, pixel)), color.a);
}

float4 ApplyObjectAtmosphereFog(float4 color, float3 worldPos, uint objectIndex)
{
    return ApplyObjectAtmosphereFog(color, worldPos, objectIndex,
        float2(-1.0, -1.0));
}

float EvaluateSubsurfaceShadowChannel(ObjectData objectData,
    SceneLightData light, float3 position, float3 geometryNormal,
    float3 lightDirection, float3 tangent, float radius,
    float centerShadow)
{
    if (radius <= 0.00001)
        return centerShadow;
    float3 offset = tangent * radius;
    return (centerShadow * 2.0 +
        EvaluateDirectionalShadow(objectData, light, position + offset,
            geometryNormal, lightDirection, 0) +
        EvaluateDirectionalShadow(objectData, light, position - offset,
            geometryNormal, lightDirection, 0)) * 0.25;
}

// Integrate incident directional light at neighboring points on a local
// tangent plane. Each RGB channel samples its authored scene-unit radius.
float3 EvaluateSubsurfaceShadow(ObjectData objectData,
    SceneLightData light, float3 position, float3 geometryNormal,
    float3 lightDirection, float3 scatteringRadius, float centerShadow)
{
    if (abs(light.params.y - 1.0) >= 0.25 ||
        light.params.z < 0.0 || light.params.w <= 0.0)
        return centerShadow.xxx;
    float3 axis = abs(geometryNormal.z) < 0.9
        ? float3(0.0, 0.0, 1.0) : float3(0.0, 1.0, 0.0);
    float3 projectedLight = lightDirection - geometryNormal *
        dot(geometryNormal, lightDirection);
    float3 tangent = dot(projectedLight, projectedLight) > 0.0001
        ? normalize(projectedLight) : normalize(cross(geometryNormal, axis));
    return float3(
        EvaluateSubsurfaceShadowChannel(objectData, light, position,
            geometryNormal, lightDirection, tangent,
            scatteringRadius.r, centerShadow),
        EvaluateSubsurfaceShadowChannel(objectData, light, position,
            geometryNormal, lightDirection, tangent,
            scatteringRadius.g, centerShadow),
        EvaluateSubsurfaceShadowChannel(objectData, light, position,
            geometryNormal, lightDirection, tangent,
            scatteringRadius.b, centerShadow));
}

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

// World-anchored coverage is stable as the camera moves. Both LODs and their
// shadows use the same intervals, so transitioning surfaces do not alpha-blend
// or require transparent sorting.
// Distance from the camera to the origin of the instanced placement being
// shaded, or negative when unknown. Pixel-shader entry points set it from the
// vertex shader's TEXCOORD12 before any shading function runs.
static float g_instanceLodDistance = -1.0;
// Shrub and bush range-edge opacity (VSMain placementDissolve), read from
// TEXCOORD7.w by the pixel entry points; 1 for everything else.
static float g_placementOpacity = 1.0;
// Impostor view dither interval (VSMain, billboardFade): w = 3 + end of the
// view's interval, z its start; only read for impostor materials.
static float g_billboardFade = 1.0;
static float g_billboardStart = 0.0;
void ReadPlacementOpacity(float4 uvChannels4)
{
    g_billboardFade = uvChannels4.w;
    g_billboardStart = uvChannels4.z;
    g_placementOpacity = (draw.drawFlags & 0x20000000u) != 0u && (draw.placementReach & 1024u) != 0u
        ? saturate(uvChannels4.w) : 1.0;
}

// Visibility (tile fade-in) carried in geometryFade.w: 2 + visibility for tile
// levels, 6 + 0.4 * (1 - visibility) for per-placement ground cover
// (SceneRendering.cpp perPlacementFade), 1 for the other modes (bands 4-5,
// screen coverage 7).
float GroundCoverVisibility(float w)
{
    if (w >= 5.5 && w < 6.45) return saturate(1.0 - (w - 6.0) / 0.4);
    return w >= 4.0 ? 1.0 : saturate(w - 2.0);
}

// Near/far cell handover (Rendering/CellHandover.h). The vertex shader packs
// the placement's progress into the instance LOD distance as
// distance + HandoverPackStep * (1 + round(62 p)): handover cells lie within
// the loaded cells, far under 4096 m. g_handover is -1 when none.
static float g_handover = -1.0;
// Ground standing in for grass blades (past the blade field, and the distant
// tiles' grass share) is lit as the blades light a field (PSGrassMain): a
// normal leaned toward the sky and wrapped diffuse. Plain n.l on the slope
// made the ground past the blades darker than the field on slopes away from
// the sun and brighter on flat sunlit ground: a line where the blades end
// (user, 2026-11-28). g_fieldShare: how much of the pixel is such ground.
static float g_fieldShare = 0.0;
float FieldSunFacing(float3 normal, float3 sunDirection, float share)
{
    const float plain = saturate(dot(normal, sunDirection));
    [branch] if (share <= 0.0) return plain;
    const float3 leaned = normalize(lerp(normal, float3(0.0, 1.0, 0.0), 0.55));
    return lerp(plain, saturate((dot(leaned, sunDirection) + 0.35) / 1.35), saturate(share));
}
void ReadInstanceLodDistance(float packed)
{
    g_handover = -1.0;
    if (packed >= HandoverPackStep)
    {
        const float step = floor(packed / HandoverPackStep);
        g_handover = saturate((step - 1.0) / 62.0);
        packed -= step * HandoverPackStep;
    }
    g_instanceLodDistance = packed;
}
// The handover's own dither (interleaved gradient noise, rotating with the TAA
// frame): independent of the Bayer thresholds the LOD bands split
// pixels with, so stacked dissolves keep their proportions.
float HandoverThreshold(float2 screenPosition, float frame)
{
    const float2 p = floor(screenPosition);
    return frac(52.9829189 * frac(0.06711056 * p.x + 0.00583715 * p.y) + frame * 0.61803399);
}

// Half-width of the dissolve at an instanced LOD switch distance: half of
// SceneSettings::lodTransitionFraction (ObjectData skinParams.w) of the
// switch distance, so both levels draw across that share of it centred on
// the switch, whatever the camera's speed. Must match InstanceCull.hlsl.
// packed: integer part the half-width the camera's speed asks for (metres),
// fraction the band's share of the switch distance; the larger wins.
float InstanceLodFadeWidth(float switchDistance, float packed)
{
    if (packed < 0.0) return ReviewLodFadeWidth(switchDistance);   // review position
    return clamp(max(switchDistance * frac(packed) * 0.5, floor(packed)), 0.5, switchDistance * 0.5);
}

// A fixed threshold per screen pixel for complementary dissolves (LOD bands,
// runtime level swaps): an 8x8 Bayer matrix. Interleaved gradient noise
// was used before; without TAA its diagonal line structure showed through as
// dark bottom-left-to-top-right stripes across dissolving crowns (the forest
// behind showing between them). The ordered matrix has no line structure: at
// 50 % it is a fine checkerboard that reads as an even tone.
// frame (ObjectData skinParams.z): 0 without TAA (a fixed pattern), 1..8 while
// TAA jitters the view; every pixel's threshold then rotates by the golden
// ratio each frame (the pattern itself stays put: shifting it moved it along
// a diagonal, which survived in the history as faint hatching), so the
// history resolves the dissolve to a smooth blend.
float ScreenDitherThreshold(float2 screenPosition, float frame)
{
    const uint2 p = uint2(floor(screenPosition)) & 7u;
    const uint x = p.x ^ p.y;
    const uint bayer = ((x & 1u) << 5) | ((p.y & 1u) << 4) | ((x & 2u) << 2) |
        ((p.y & 2u) << 1) | ((x & 4u) >> 1) | ((p.y & 4u) >> 2);
    return frac((float(bayer) + 0.5) / 64.0 + frame * 0.61803399);
}

// Cutout foliage (leaves, ferns, bushes, grass: material flag 32) dissolves
// as it nears the camera, so walking through or past a plant never fills the
// view with a leaf card that pops between frames. Per pixel, from
// NearFoliageFadeEnd (fully drawn) to NearFoliageFadeStart (gone), with the
// rotating screen dither the LOD dissolves use (TAA resolves it to a blend).
// Camera records only: shadow records (shadowCasterFade.z) keep the plant.
// The foliage depth pre-pass runs PSShadowMain on camera records, so it clips
// the same pixels as the lighting pass.
static const float NearFoliageFadeStart = 0.35;
static const float NearFoliageFadeEnd = 1.25;
void ApplyNearFoliageFade(ObjectData data, float3 worldPosition, float2 screenPosition)
{
    [branch] if ((((uint)data.materialParams.w) & 32u) != 0u && data.shadowCasterFade.z < 0.5)
    {
        const float distance = length(worldPosition - data.viewPositionAlphaCutoff.xyz);
        [branch] if (distance < NearFoliageFadeEnd)
            clip(smoothstep(NearFoliageFadeStart, NearFoliageFadeEnd, distance) -
                ScreenDitherThreshold(screenPosition, data.skinParams.z) - 1.0e-4);
    }
}

void ApplyGeometryFade(ObjectData data, float3 worldPosition, float2 screenPosition)
{
    // The fade mode before the band logic below rewrites geometryFade: w < 1.5
    // is a mesh's runtime level swap or visibility fade (Mesh::
    // GetRuntimeGeometryFade: terrain chunks, grass tiles), old and new
    // meshes on complementary intervals.
    const float fadeMode = data.geometryFade.w;
    ApplyNearFoliageFade(data, worldPosition, screenPosition);
    // Near/far cell handover, overlapped: over the first half the cell's own
    // objects dissolve in over its full far trees, over the second the
    // far trees dissolve out behind them. A plain split (near < p, far >= p)
    // left pixels only one of the two shapes covers at p or 1 - p: the
    // cell's forest thinned to see-through mid-fade (user, 2026-11-27).
    [branch] if (g_handover >= 0.0 && data.viewTextureParams.w != 0.0 && data.shadowCasterFade.z < 0.5)
    {
        const float threshold = HandoverThreshold(screenPosition, data.skinParams.z);
        clip(data.viewTextureParams.w > 0.0 ? min(1.0, 2.0 * g_handover) - threshold - 1.0e-4
            : threshold - max(0.0, 2.0 * g_handover - 1.0));
    }
    // Shrubs and bushes dissolving in at their range edge (whole plant, one
    // opacity, rotating screen dither: TAA resolves it to a blend).
    [branch] if (g_placementOpacity < 1.0)
        clip(g_placementOpacity - ScreenDitherThreshold(screenPosition, data.skinParams.z) - 1.0e-4);
    // Octahedral impostor views keep the pixels whose threshold falls in
    // their interval [start, end) of the three views' weights.
    [branch] if (IsImpostorFlags((uint)data.materialParams.w) && g_billboardFade >= 2.0)
    {
        const float threshold = ScreenDitherThreshold(screenPosition, data.skinParams.z);
        clip(min(threshold - g_billboardStart + 1.0e-4,
            (g_billboardFade - 3.0) - threshold - 1.0e-4));
    }
    // Screen LOD candidates were selected with per-view hysteresis. Preserve
    // appearance/range fade, but do not apply the authored distance LOD again.
    // Shadow records retain their independent distance/fixed-proxy policy.
    if ((draw.drawFlags & 0x00800000u) != 0u && data.shadowCasterFade.z < 0.5)
        data.geometryFade = float4(0, data.geometryFade.w >= 2.0 ? GroundCoverVisibility(data.geometryFade.w) :
            data.geometryFade.y, 0, 1);
    // Instanced LOD bands with a known placement distance: the whole
    // placement (a tree) takes one band and dissolves as a unit, with
    // screen-space thresholds so the outgoing and incoming LODs cover exactly
    // complementary pixels. Per-pixel distances would slice large objects
    // with a sphere around the camera that sweeps through them as it moves.
    const bool perPlacement = data.geometryFade.w >= 4.0 && g_instanceLodDistance >= 0.0;
    if (data.geometryFade.w >= 2.0)
    {
        const float distance=perPlacement ? g_instanceLodDistance :
            length((data.geometryFade.w>=4.0 ? worldPosition:mul(data.world,float4(0,0,0,1)).xyz)-data.viewPositionAlphaCutoff.xyz);
        const float widthFraction=data.geometryFade.w>=4.0 ? .25 : data.geometryFade.x;
        const float width=max(0.0,min(.5,(data.geometryFade.z-data.geometryFade.y)*widthFraction));
        const float widthFirst=perPlacement ? InstanceLodFadeWidth(data.geometryFade.y, data.skinParams.w) : width;
        const float widthSecond=perPlacement ? InstanceLodFadeWidth(data.geometryFade.z, data.skinParams.w) : width;
        const float first=widthFirst>0.0 ? smoothstep(data.geometryFade.y-widthFirst,data.geometryFade.y+widthFirst,distance) : step(data.geometryFade.y,distance);
        const float second=widthSecond>0.0 ? smoothstep(data.geometryFade.z-widthSecond,data.geometryFade.z+widthSecond,distance) : step(data.geometryFade.z,distance);
        // Bands (4, 5) carry their level in x; ground cover tiles (2-3 per
        // tile, 6-7 per placement) draw each level with the level in the flags.
        const uint lod=(data.geometryFade.w>=4.0 && data.geometryFade.w<5.5) ? (uint)data.geometryFade.x:(draw.drawFlags >> 21u) & 3u;
        const float visibility=GroundCoverVisibility(data.geometryFade.w);
        // Tree bands (4, 5) overlap their dissolves: the incoming level is
        // complete by the middle of the band, then the outgoing one leaves.
        // Split evenly, a tree mid-switch drew each of its two shapes at half
        // its pixels and looked thinned; a ring of forest did at once from a
        // hill crest (user, 2026-11-27). Ground cover keeps the even split
        // (its levels match and it is the larger pixel cost).
        // Ground cover overlaps too (user, 2026-11-27: bushes faded out and
        // back in at a switch instead of the new level covering first).
        const bool overlap=true;
        const float firstOut=overlap ? saturate(2.0*first-1.0):first, firstIn=overlap ? saturate(2.0*first):first;
        const float secondOut=overlap ? saturate(2.0*second-1.0):second, secondIn=overlap ? saturate(2.0*second):second;
        if(lod==0) data.geometryFade=float4(0,(1-firstOut)*visibility,0,1);
        else if(lod==1) data.geometryFade=distance<data.geometryFade.z-widthSecond ? float4((1-firstIn)*visibility,visibility,0,1):float4(0,(1-secondOut)*visibility,0,1);
        else data.geometryFade=float4((1-secondIn)*visibility,visibility,0,1);
    }
    if (data.shadowCasterFade.z > 0.5 && data.shadowCasterFade.x > 0.0)
    {
        const float range=data.shadowCasterFade.x;
        const float width=max(0.001,data.shadowCasterFade.y);
        const float distance=length(worldPosition-data.viewPositionAlphaCutoff.xyz);
        float opacity=1.0-smoothstep(max(0.0,range-width),range,distance);
        // A far caster (w: minimum distance) fades in over the window where
        // the near fixed-band caster fades out, so the two hand over.
        if(data.shadowCasterFade.w>0.0)
            opacity*=smoothstep(max(0.0,data.shadowCasterFade.w-width),
                data.shadowCasterFade.w,distance);
        // Scale complementary LOD intervals together, preserving their union.
        if(data.geometryFade.w>0.5) data.geometryFade.xy*=opacity;
        // A fully covered fixed proxy needs neither a dither hash nor clips.
        else if(opacity<1.0) data.geometryFade=float4(0,opacity,0,1);
    }
    if (data.geometryFade.w > 0.5)
    {
        if (data.geometryFade.y <= data.geometryFade.x) clip(-1.0);
        // The hash is in [0,1), so a fully covered interval cannot reject a
        // pixel. Most forest fragments are outside the narrow LOD crossfade.
        [branch] if (data.geometryFade.x <= 0.0 && data.geometryFade.y >= 1.0)
            return;
        // Complementary intervals only split pixels exactly when both sides
        // read the same threshold at a pixel: a screen threshold. Hashed by
        // world position, an old and a new terrain chunk (different surfaces,
        // different positions under one pixel) drew neither surface at about
        // a quarter of the pixels mid-swap: terrain went see-through while its
        // level changed (user, 2026-11-27). Runtime level swaps use the screen
        // threshold (rotating with TAA); other fades keep the world hash.
        float3 cell = floor(worldPosition * 96.0);
        float threshold = perPlacement || (fadeMode > 0.5 && fadeMode < 1.5)
            ? ScreenDitherThreshold(screenPosition, data.skinParams.z)
            : frac(sin(dot(cell, float3(12.9898, 78.233, 37.719))) * 43758.5453);
        clip(threshold - data.geometryFade.x);
        clip(data.geometryFade.y - threshold);
    }
}

// The prepass coverage test (alpha, fades, clip planes): the shadow
// casters' and the foliage depth prepass's, and the prepass ID target's
// (prepass visibility culling), identical by construction.
void ShadowCoverage(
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
    float instanceLodDistance : TEXCOORD12)
{
    ReadInstanceLodDistance(instanceLodDistance);
    ReadPlacementOpacity(uvChannels4);
    g_triangleObject = (draw.drawFlags & 0x13080000u) != 0u ? objectIndex : draw.objectIndex;
    ObjectData objectData = objects[g_triangleObject];
    // Derivatives before any clip() below.
    const float3 facet = SurfaceFacet(worldPos);
    const float2 baseUv = SelectMaterialUv(objectData.textureUvSets0.x,
        uv, uv1, uvChannels0, uvChannels1, uvChannels2,
        uvChannels3, uvChannels4);
    const float2 baseUvDx = ddx(baseUv), baseUvDy = ddy(baseUv);
    ApplyGeometryFade(objectData, worldPos, pos.xy);
    ApplyAlphaLod(objectData, worldPos);
    if (dot(objectData.traversalClipPlane.xyz,
        objectData.traversalClipPlane.xyz) > 0.0 &&
        dot(float4(worldPos, 1.0), objectData.traversalClipPlane) < 0.0)
        clip(-1.0);
    if (dot(objectData.portalClipPlane.xyz,
        objectData.portalClipPlane.xyz) > 0.0 &&
        dot(float4(worldPos, 1.0), objectData.portalClipPlane) < 0.0)
        clip(-1.0);
    float textureBias = TextureLodBias(objectData, worldPos);
    uint flags = (uint)objectData.materialParams.w;
    if (flags & 32u)
    {
        const float edgeFade = CardEdgeFade(objectData, worldPos, facet);
        float alpha = objectData.baseColor.a *
            ((flags & 4096u) ? 1.0 : vertexColor.a) * edgeFade;
        if (flags & 1u)
            alpha *= baseColorMap.SampleBias(materialSampler, baseUv, AlphaLodBias(objectData, worldPos)).a *
                objectData.pmxTextureTint.a;
        // Impostors: the same hashed threshold as their colour pass
        // (SampleObjectBaseColor); this is also the foliage depth prepass,
        // whose pixels the depth-equal colour pass then shades.
        clip(alpha - (IsImpostorFlags(flags)
            ? max(AlphaCoverageThreshold(baseUv, baseUvDx, baseUvDy), 0.02)
            : objectData.viewPositionAlphaCutoff.w));
        ApplyMaskedAlphaTransmission(objectData, baseUv, baseUvDx, baseUvDy, edgeFade);
    }
}

float4 PSShadowMain(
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
    float instanceLodDistance : TEXCOORD12) : SV_TARGET
{
    ShadowCoverage(pos, worldPos, normal, uv, uv1, vertexColor, tangent, uvChannels0, uvChannels1, uvChannels2, uvChannels3, uvChannels4, objectIndex, instanceLodDistance);
    return 0.0;
}

// Foliage depth prepass with an ID target (SceneRenderer prepass
// visibility culling): the winning placement of each pixel, pool index + 1.
uint PSFoliageIdMain(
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
    float instanceLodDistance : TEXCOORD12,
    nointerpolation uint placement : TEXCOORD13) : SV_TARGET
{
    ShadowCoverage(pos, worldPos, normal, uv, uv1, vertexColor, tangent, uvChannels0, uvChannels1, uvChannels2, uvChannels3, uvChannels4, objectIndex, instanceLodDistance);
    return placement;
}

// Opaque foliage keeps the shared instancing and LOD vertex path, but skips
// clustered lighting, specular BRDFs, reflections and the wide shadow kernel.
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

float4 PSFoliageMain(
    float4 pos : SV_POSITION,
    float3 worldPos : TEXCOORD2,
    float3 normal : NORMAL,
    float2 uv : TEXCOORD,
    float2 uv1 : TEXCOORD1,
    float4 vertexColor : COLOR,
    nointerpolation uint objectIndex : TEXCOORD11,
    bool frontFace : SV_IsFrontFace) : SV_TARGET
{
    // Called as a function by Foliage.hlsl, which records g_primitiveId.
    g_triangleObject = (draw.drawFlags & 0x13080000u) != 0u
        ? objectIndex : draw.objectIndex;
    ObjectData objectData = objects[g_triangleObject];
    // Derivatives before any clip() below.
    const float3 facet = SurfaceFacet(worldPos);
    const float2 uvDx = ddx(uv), uvDy = ddy(uv);
    ApplyGeometryFade(objectData, worldPos, pos.xy);
    ApplyAlphaLod(objectData, worldPos);
    if (dot(objectData.traversalClipPlane.xyz,
        objectData.traversalClipPlane.xyz) > 0.0 &&
        dot(float4(worldPos, 1.0), objectData.traversalClipPlane) < 0.0)
        clip(-1.0);
    if (dot(objectData.portalClipPlane.xyz,
        objectData.portalClipPlane.xyz) > 0.0 &&
        dot(float4(worldPos, 1.0), objectData.portalClipPlane) < 0.0)
        clip(-1.0);

    float textureBias = TextureLodBias(objectData, worldPos);
    uint flags = (uint)objectData.materialParams.w;
    float4 base = objectData.baseColor *
        ((flags & 4096u) ? float4(1.0, 1.0, 1.0, 1.0) : vertexColor);
    const float edgeFade = CardEdgeFade(objectData, worldPos, facet);
    base.a *= edgeFade;
    if (flags & 1u)
        base *= SampleObjectBaseColor(objectData, uv, textureBias,
            base.a * objectData.pmxTextureTint.a,
            AlphaLodBias(objectData, worldPos)) *
            objectData.pmxTextureTint;
    if (flags & 32u)
    {
        clip(base.a - objectData.viewPositionAlphaCutoff.w);
        ApplyMaskedAlphaTransmission(objectData, uv, uvDx, uvDy, edgeFade);
    }
    if (IsPerformanceHeatDraw(objectData))
        return PerformanceHeatColor(objectData, worldPos, normal, frontFace, base.a);
    if (objectData.ambientUnlit.w > 0.5)
        return float4(base.rgb + objectData.emissiveOcclusion.rgb, base.a);

    // Texture LOD's optional shading tier is also used by foliage as an
    // opt-in far-distance lighting simplification. Keep alpha sampling and
    // coverage above independent from this color-only transition. At the far
    // end, approximate average canopy shadowing without per-pixel shadow taps.
    const float shadingBlend = objectData.textureLodParams.w > 1.5
        ? TextureLodBlend(objectData, worldPos) : 0.0;
    const FoliageLeaf leaf = GetFoliageLeaf(objectData, flags, uv1);
    float3 n = normalize(frontFace || leaf.cooked ? normal : -normal);
    const float3 v = normalize(objectData.viewPositionAlphaCutoff.xyz - worldPos);
    const float leafDirect = lerp(0.45, 1.0, leaf.occlusion);
    float3 lit = objectData.ambientUnlit.rgb * ScreenAmbientOcclusion(worldPos) *
        leaf.occlusion * CanopySkyVisibility(objectData, worldPos);
    float3 transmitted = 0.0;
    [loop] for (uint i = 0u; i < draw.lightCount; ++i)
    {
        SceneLightData light = sceneLights[i];
        if (abs(light.params.y - 1.0) >= 0.25 ||
            (objectData.lightingChannels.x & asuint(light.attenuation.z)) == 0u)
            continue;
        float3 direction = normalize(light.positionRange.xyz);
        const float nDotLRaw = dot(n, direction);
        float diffuse = saturate(nDotLRaw);
        if (leaf.on)
            diffuse = (diffuse + FoliageWrapExtra(nDotLRaw)) * leafDirect;
        if (diffuse <= 0.0 && !leaf.on) continue;
        float shadow = 1.0;
        [branch] if (objectData.shadowParams.z > 0.0)
        {
            // Retain representative shadowing (0.75) in the simplified tier
            // to avoid a large brightness jump as detailed shadowing fades.
            // Branching lets fully distant foliage skip the shadow lookup.
            shadow = shadingBlend >= 1.0 ? 0.75 :
                EvaluateDirectionalShadow(objectData, light,
                    worldPos, FoliageShadowNormal(leaf, facet, n, direction), direction, 0);
            shadow = lerp(shadow, 0.75, shadingBlend);
        }
        shadow *= DirectionalCookie(light, worldPos);
        lit += light.colorIntensity.rgb *
            (light.colorIntensity.w * diffuse * shadow * 0.31830988618);
        [branch] if (leaf.on)
            transmitted += FoliageTransmission(base.rgb,
                light.colorIntensity.rgb * light.colorIntensity.w, n, v, direction,
                shadow, leaf);
    }
    return float4(base.rgb * lit + transmitted + objectData.emissiveOcclusion.rgb,
        base.a);
}

#ifdef GRASS_SURFACE_SHADING
// Grass and meadow plants shade as a pelt rather than as flat cards:
//  * normals lean toward the sky, so a field lights as one soft surface, and
//    green ribbons are rounded across u like a real blade;
//  * wrapped diffuse and root occlusion (uv.y runs root to tip);
//  * transmission when the sun is behind the blades;
//  * a Kajiya-Kay highlight along each blade, the anisotropic sheen of fur.
//    The blade direction comes from the wind-bent tangent frame, so passing
//    gusts sweep bright waves across the field.
// Petals and other non-green colours keep their own normals and skip the
// sheen, but still transmit light.
float4 PSGrassMain(
    float4 pos, float3 worldPos, float3 normal, float2 uv, float4 vertexColor,
    float4 tangent, uint objectIndex, bool frontFace)
{
    g_triangleObject = (draw.drawFlags & 0x13080000u) != 0u
        ? objectIndex : draw.objectIndex;
    ObjectData objectData = objects[g_triangleObject];
    // Derivatives before any clip() below.
    const float3 facet = SurfaceFacet(worldPos);
    const float2 uvDx = ddx(uv), uvDy = ddy(uv);
    ApplyGeometryFade(objectData, worldPos, pos.xy);
    ApplyAlphaLod(objectData, worldPos);
    if (dot(objectData.traversalClipPlane.xyz,
        objectData.traversalClipPlane.xyz) > 0.0 &&
        dot(float4(worldPos, 1.0), objectData.traversalClipPlane) < 0.0)
        clip(-1.0);
    if (dot(objectData.portalClipPlane.xyz,
        objectData.portalClipPlane.xyz) > 0.0 &&
        dot(float4(worldPos, 1.0), objectData.portalClipPlane) < 0.0)
        clip(-1.0);

    float textureBias = TextureLodBias(objectData, worldPos);
    uint flags = (uint)objectData.materialParams.w;
    float4 base = objectData.baseColor *
        ((flags & 4096u) ? float4(1.0, 1.0, 1.0, 1.0) : vertexColor);
    const float edgeFade = CardEdgeFade(objectData, worldPos, facet);
    base.a *= edgeFade;
    const bool textured = (flags & 1u) != 0u;
    if (textured)
        base *= SampleObjectBaseColor(objectData, uv, textureBias,
            base.a * objectData.pmxTextureTint.a,
            AlphaLodBias(objectData, worldPos)) *
            objectData.pmxTextureTint;
    if (flags & 32u)
    {
        clip(base.a - objectData.viewPositionAlphaCutoff.w);
        ApplyMaskedAlphaTransmission(objectData, uv, uvDx, uvDy, edgeFade);
    }
    if (IsPerformanceHeatDraw(objectData))
        return PerformanceHeatColor(objectData, worldPos, normal, frontFace, base.a);
    if (objectData.ambientUnlit.w > 0.5)
        return float4(base.rgb + objectData.emissiveOcclusion.rgb, base.a);

    const float shadingBlend = objectData.textureLodParams.w > 1.5
        ? TextureLodBlend(objectData, worldPos) : 0.0;
    // Textured grass cards carry atlas UVs, not a root-to-tip blade layout.
    const float height = textured ? 1.0 : saturate(uv.y);
    const float leafy = GrassLeafiness(base.rgb);
    // Fine mottling so blades and leaves are not flat vertex colour: two
    // octaves of world-space value noise (7 cm and 1.8 cm), +-14 % value with
    // a slight yellow/blue shift, fading out by 25 m where it is sub-pixel.
    {
        const float mottleFade = 1.0 - smoothstep(12.0, 25.0,
            distance(worldPos, objectData.viewPositionAlphaCutoff.xyz));
        [branch] if (mottleFade > 0.0 && !textured)
        {
            const float2 q = worldPos.xz + worldPos.y * float2(0.61, 0.37);
            const float mottle = (CanopyValueNoise(q * 14.0) - 0.5) * 0.6 +
                (CanopyValueNoise(q * 55.0 + 9.3) - 0.5) * 0.4;
            base.rgb *= 1.0 + mottle * 0.28 * mottleFade *
                float3(1.0 + 0.5 * mottle, 1.0, 1.0 - 0.5 * mottle);
        }
    }
    const float3 up = float3(0.0, 1.0, 0.0);
    float3 geometric = normalize(frontFace ? normal : -normal);
    float3 across = tangent.xyz - geometric * dot(tangent.xyz, geometric);
    const bool hasTangent = dot(across, across) > 1.0e-6;
    across = hasTangent ? normalize(across) : float3(0.0, 0.0, 0.0);
    // Sign does not matter: Kajiya-Kay uses the fibre axis only.
    float3 blade = hasTangent ? normalize(cross(geometric, across)) : up;
    float3 n = geometric;
    if (!textured)
        n = normalize(n + across * ((uv.x - 0.5) * 1.3 * leafy));
    // Textured plants (scanned bush cards, tools/scan_bush_cards.py) carry
    // volume normals of their own, so they keep most of their shaded side.
    n = normalize(lerp(n, up, (textured ? 0.15 : 0.55) * leafy));
    float3 v = normalize(objectData.viewPositionAlphaCutoff.xyz - worldPos);

    // Depth in the mass (uv.y runs root to tip): low on a blade it is shaded
    // by the blades around it, from the sky and the sun alike. The reference
    // meadows go from near-black between the stems to bright lit tips
    // (luminance 10th-90th percentile 0.005-0.15 against our 0.05-0.14 with
    // the earlier 0.6 / 0.82 floors). The upper quarter of a blade is in the
    // open: floors of 0.3 / 0.35 over the whole length darkened the tips too
    // (90th percentile 0.14 -> 0.10), and the meadow as a whole fell to a
    // quarter of the sky's brightness against about a half in the references.
    const float depthLight = smoothstep(0.0, 0.75, height);
    float ambientOcclusion = lerp(1.0, lerp(0.4, 1.0, depthLight), leafy);
    float directOcclusion = lerp(1.0, lerp(0.45, 1.0, depthLight), leafy);
    float3 lit = objectData.ambientUnlit.rgb * ambientOcclusion *
        ScreenAmbientOcclusion(worldPos) * CanopySkyVisibility(objectData, worldPos) *
        (0.9 + 0.1 * saturate(n.y));
    float3 transmitted = 0.0;
    float3 sheen = 0.0;
    [loop] for (uint i = 0u; i < draw.lightCount; ++i)
    {
        SceneLightData light = sceneLights[i];
        if (abs(light.params.y - 1.0) >= 0.25 ||
            (objectData.lightingChannels.x & asuint(light.attenuation.z)) == 0u)
            continue;
        float3 direction = normalize(light.positionRange.xyz);
        float wrapped = saturate((dot(n, direction) + 0.35) / 1.35);
        // Thin tissue lights the side away from the sun, most strongly when
        // looking toward it; tips are thinner than roots.
        float backlight = (saturate(-dot(geometric, direction)) * 0.35 +
            pow(saturate(dot(-v, direction)), 4.0) * 0.65) *
            lerp(0.35, 1.0, height);
        if (wrapped <= 0.0 && backlight <= 0.0) continue;
        float shadow = 1.0;
        [branch] if (objectData.shadowParams.z > 0.0)
        {
            // Same representative far-tier shadowing as PSFoliageMain.
            shadow = shadingBlend >= 1.0 ? 0.75 :
                EvaluateDirectionalShadow(objectData, light,
                    worldPos, geometric, direction, 0);
            shadow = lerp(shadow, 0.75, shadingBlend);
        }
        shadow *= DirectionalCookie(light, worldPos);
        float3 radiance = light.colorIntensity.rgb *
            (light.colorIntensity.w * shadow * 0.31830988618);
        lit += radiance * (wrapped * directOcclusion);
        // Light through the blades is shaded by the mass in front of it too.
        transmitted += radiance * (backlight * directOcclusion);
        float3 halfVector = normalize(direction + v);
        float alongBlade = dot(blade, halfVector);
        float sinAngle = sqrt(saturate(1.0 - alongBlade * alongBlade));
        sheen += radiance * (pow(sinAngle, 24.0) * wrapped);
    }
    float3 color = base.rgb * lit +
        base.rgb * transmitted * float3(0.55, 0.7, 0.33) +
        sheen * (0.07 * leafy * height * (1.0 - 0.6 * shadingBlend)) *
            float3(0.85, 1.0, 0.7);
    return float4(color + objectData.emissiveOcclusion.rgb, base.a);
}
#endif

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
    const float2 maskUv = SelectMaterialUv(objectData.textureUvSets0.x,
        uv, uv1, uvChannels0, uvChannels1, uvChannels2,
        uvChannels3, uvChannels4);
    const float2 maskUvDx = ddx(maskUv), maskUvDy = ddy(maskUv);
    if (!g_terrainVirtualTextureFill) ApplyGeometryFade(objectData, worldPos, pos.xy);
    ApplyAlphaLod(objectData, worldPos);
    float textureBias = TextureLodBias(objectData, worldPos);
    uint flags = (uint)objectData.materialParams.w;
    float materialDetail = objectData.textureLodParams.w > 1.5
        ? 1.0 - TextureLodBlend(objectData, worldPos) : 1.0;
    objectData.environmentParams.w *= materialDetail;

    // Split traversal instances retain their own chart clipping even while
    // they are drawn through another portal view. This must be separate from
    // the destination aperture plane below; overwriting either reveals both
    // halves of a crossing object or hides the connected scene.
    if (dot(objectData.traversalClipPlane.xyz, objectData.traversalClipPlane.xyz) > 0.0 &&
        dot(float4(worldPos, 1.0), objectData.traversalClipPlane) < 0.0)
        clip(-1.0);
    // Portal views keep only the connected side of the target aperture. This
    // avoids geometry from behind the destination plane appearing through a
    // stencil-correct but spatially invalid portal view.
    if (dot(objectData.portalClipPlane.xyz, objectData.portalClipPlane.xyz) > 0.0 &&
        dot(float4(worldPos, 1.0), objectData.portalClipPlane) < 0.0)
        clip(-1.0);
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
    if (flags & 32768u)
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
    if (flags & 16384u)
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
        // Trails (TerrainTrailSample) at the far tiles' own resolution. Far
        // tiles carry no paint: steep ground (where the near paint turns to
        // rock) keeps the track off. Only where the tile is lit per pixel
        // (base is albedo there; otherwise VSMain baked the light in).
        [branch] if (objectData.terrainTrailKeys.w != 0u && (sunMap || macroMap))
        {
            const float3 trailDx = ddx(worldPos), trailDy = ddy(worldPos);
            const TerrainTrailHit trail = TerrainTrailSample(objectData, worldPos, trailDx.xz, trailDy.xz);
            const float share = trail.share * smoothstep(0.62, 0.78, surfaceNormal.y);
            base.rgb = lerp(base.rgb, trail.farColor * objectData.baseColor.rgb, share);
            // Sidewalks: their layer's measured colour.
            // (Tiles without the layers' colours leave the ground as it is.)
            [branch] if (trail.sidewalk > 0.0 && trail.sidewalkLayer < 6u &&
                dot(objectData.terrainMacroColors[trail.sidewalkLayer].rgb, 1.0) > 0.0)
                base.rgb = lerp(base.rgb, objectData.terrainMacroColors[trail.sidewalkLayer].rgb *
                    objectData.baseColor.rgb, trail.sidewalk * smoothstep(0.62, 0.78, surfaceNormal.y));
        }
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
    // Authored terrain stores six painted weights in the spare UV channels.
    // Vertex color carries the contribution of layers without a texture.
    if (flags & 2048u)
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
        // Trails (TerrainTrailSample): the trail's layer takes over where the
        // track runs, on the layers it may cross (not rock, snow or shore),
        // as the CPU paint did at the vertices.
        float pathShare = 0.0;
        float3 pathFarColor = 0.0;
        float roadPaint = 0.0;
        float3 roadPaintColour = 0.0;
        [branch] if (!terrainVtUsed && objectData.terrainTrailKeys.w != 0u)
        {
            const TerrainTrailHit trail = TerrainTrailSample(objectData, worldPos,
                worldDx.xz / gradientScale, worldDy.xz / gradientScale);
            float crossable = 0.0, total = 0.0;
            [unroll] for (uint layer = 0u; layer < 6u; ++layer)
            {
                total += weights[layer];
                if (trail.crossable & (1u << layer)) crossable += weights[layer];
            }
            pathShare = total > 0.00001 ? trail.share * (crossable / total) : 0.0;
            pathFarColor = trail.farColor;
            // Road markings (TerrainTrailRoadPaint), over the crossable ground.
            roadPaint = TerrainTrailRoadPaint(objectData, trail, roadPaintColour) *
                (total > 0.00001 ? crossable / total : 0.0);
            [branch] if (pathShare > 0.0)
            {
                [unroll] for (uint layer = 0u; layer < 6u; ++layer)
                    weights[layer] = weights[layer] * (1.0 - pathShare) +
                        (layer == trail.layer ? pathShare * total : 0.0);
            }
            // Sidewalks past the curb (a road's W lanes) over the crossable
            // ground, after the roadbed: its soft edge stops at the curb on
            // a side with a sidewalk.
            const float sidewalkShare = total > 0.00001 ? trail.sidewalk * (crossable / total) : 0.0;
            [branch] if (sidewalkShare > 0.0)
            {
                [unroll] for (uint layer = 0u; layer < 6u; ++layer)
                    weights[layer] = weights[layer] * (1.0 - sidewalkShare) +
                        (layer == trail.sidewalkLayer ? sidewalkShare * total : 0.0);
            }
        }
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

            // Relief near the camera: march the dominant layer's height and
            // shift the top projection of every layer to the hit. Height
            // scale is in the layer's texture repeats (terrainMacroColors.w).
            [branch] if ((flags & 1048576u) && materialDetail > 0.0 &&
                projection.weights.x > 0.5 && selectedWeight[0] > 0.0 &&
                nearDistance < 15.0)
            {
                const uint layer = selected[0];
                const float layerScale = objectData.terrainLayerParams[layer].w > 0.0
                    ? objectData.terrainLayerParams[layer].w : 1.0;
                const float relief = objectData.terrainMacroColors[layer].w *
                    (1.0 - smoothstep(10.0, 15.0, nearDistance)) * materialDetail;
                [branch] if (relief > 0.0)
                {
                    const float3 viewDir = normalize(
                        objectData.viewPositionAlphaCutoff.xyz - worldPos);
                    const float3 viewTangent = float3(dot(viewDir, projection.tangent),
                        dot(viewDir, projection.bitangent), dot(viewDir, projection.normal));
                    const float2 shift = viewTangent.xy / max(viewTangent.z, 0.15) *
                        (relief / layerScale);
                    float hitDepth;
                    TerrainRelief terrainRelief = (TerrainRelief)0;
                    projection.topUv = TerrainParallax(projection.topUv, projection.topDx,
                        projection.topDy, layerScale, (float)layer,
                        projection.hexAmount >= 0.5, shift, hitDepth);
                    // Relief shadows are their own, costlier quality tier.
                    terrainRelief.weight = (flags & 2097152u)
                        ? (1.0 - smoothstep(8.0, 12.0, nearDistance)) *
                            materialDetail * projection.weights.x : 0.0;
                    terrainRelief.uv = projection.topUv;
                    terrainRelief.depth = hitDepth;
                    terrainRelief.depthToUv = relief / layerScale;
                    terrainRelief.layerScale = layerScale;
                    terrainRelief.slice = (float)layer;
                    terrainRelief.uvDx = projection.topDx;
                    terrainRelief.uvDy = projection.topDy;
                    terrainRelief.hex = projection.hexAmount >= 0.5;
                    terrainRelief.tangent = projection.tangent;
                    terrainRelief.bitangent = projection.bitangent;
                    terrainRelief.normal = projection.normal;
                    [branch] if (terrainRelief.weight > 0.0)
                    {
                        [loop] for (uint lightIndex = 0u; lightIndex < draw.lightCount; ++lightIndex)
                        {
                            const SceneLightData light = sceneLights[lightIndex];
                            if (abs(light.params.y - 1.0) >= 0.25) continue;
                            terrainReliefLight = lightIndex;
                            terrainReliefShadow = TerrainReliefShadow(terrainRelief,
                                normalize(light.positionRange.xyz));
                            break;
                        }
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
            const float heightBlend = materialDetail *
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
        // gives the same ground far away. Not on a trail's or road's share:
        // the default tint is green, and roads beside a lush park came out
        // olive (city, 2026-12-01).
        if (!terrainVtUsed && uvChannels1.w > 0.0)
            base.rgb *= lerp(float3(1.0, 1.0, 1.0), TerrainLushTint(objectData, weights),
                saturate(uvChannels1.w) * (1.0 - saturate(pathShare)));
        // Road markings over the road surface (after the weeds: paint stays paint).
        if (roadPaint > 0.0) base.rgb = lerp(base.rgb, roadPaintColour, saturate(roadPaint));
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
        const float rockBlend = (flags & 262144u) && macroBlend < 0.999 && uvChannels4.z < -0.5
            ? saturate(uvChannels4.w) : 0.0;
        terrainRockShare = rockBlend;
        [branch] if (rockBlend > 0.001)
        {
            const float slice = -uvChannels4.z - 1.0;
            const float scale = uvChannels4.x;
            const float3 surface = normalize(terrainNormalForLighting);
            float3 sideWeights = pow(abs(surface), 4.0);
            sideWeights /= max(sideWeights.x + sideWeights.y + sideWeights.z, 1.0e-4);
            const float2 uvX = worldPos.zy * scale, uvY = worldPos.xz * scale, uvZ = worldPos.xy * scale;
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
            // The macro map carries no trails (they are shaded per pixel).
            [branch] if (macroAmount > 0.0)
                base.rgb = lerp(base.rgb, lerp(SampleTerrainMacroColor(objectData,
                    worldPos, worldDx, worldDy).rgb, pathFarColor, pathShare),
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
    if ((flags & 8192u) && objectData.ambientUnlit.w < 0.5 && terrainRockShare < 0.5)
    {
        float3 terrainNormal = terrainNormalForLighting;
        // Canopy shade only on ground trees can stand on: on steep slopes the
        // estimate's taps land inside the hillside (and a mountain's own
        // shadow is not a canopy), which turned rock faces nearly black.
        float3 diffuseLight = TerrainSkyAmbient(objectData, terrainNormal) * terrainOcclusion *
            ScreenAmbientOcclusion(worldPos) * lerp(1.0, CanopySkyVisibility(objectData, worldPos, terrainNormal),
                smoothstep(0.72, 0.9, terrainNormal.y));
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
                    worldPos, terrainNormal, sunDirection, 0);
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
    [branch] if ((flags & (32u | 2048u | 32768u)) == 0u && objectData.textureUvSets1.w < 0.0)
    {
        const float weathering = -objectData.textureUvSets1.w;
        grime = WeatheringGrime(worldPos, geometryNormal, min(weathering, 1.0));
        base.rgb *= lerp(float3(1.0, 1.0, 1.0), float3(0.6, 0.58, 0.54), grime);
        [branch] if (weathering > 1.0)
        {
            const float decay = saturate(weathering - 1.0);
            const float2 worn = WeatheringDecay(worldPos, geometryNormal, decay);
            // Faded, then stained dark, then mossed over.
            const float grey = dot(base.rgb, float3(0.3, 0.55, 0.15));
            base.rgb = lerp(base.rgb, grey * float3(0.95, 0.92, 0.85), 0.35 * decay);
            base.rgb *= lerp(float3(1.0, 1.0, 1.0), float3(0.2, 0.19, 0.18), worn.y);
            base.rgb = lerp(base.rgb, float3(0.085, 0.135, 0.04) * (0.6 + 0.9 * grey), worn.x * 0.92);
            grime = saturate(grime + 0.6 * max(worn.x, worn.y));
        }
    }
    float subsurfaceThickness = objectData.subsurfaceRadiusThickness.w;
    if ((flags & 128u) && objectData.subsurfaceColorWeight.w > 0.0)
        subsurfaceThickness *= subsurfaceThicknessMap.SampleBias(
            materialSampler, baseUv, textureBias).r;
    [branch] if ((flags & 2u) && materialDetail > 0.0)
    {
        float4 mr;
        [branch] if (triplanar)
            mr = SampleTriplanar(metallicRoughnessMap, triplanarPos, triplanarDx, triplanarDy,
                triplanarWeights);
        else
            mr = metallicRoughnessMap.SampleBias(materialSampler, metallicRoughnessUv, textureBias);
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
            sampledOcclusion = occlusionMap.SampleBias(materialSampler, occlusionUv, textureBias).r;
        occlusion = lerp(1.0, sampledOcclusion, objectData.emissiveOcclusion.w * materialDetail * textureMask);
    }
    if (flags & 16u)
        emissive *= emissiveMap.SampleBias(materialSampler, emissiveUv, textureBias).rgb;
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
        float3 sampledNormal = UnpackNormal(normalMap.SampleBias(materialSampler, normalUv, textureBias).xyz);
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
        if (index == terrainReliefLight) centerShadow *= terrainReliefShadow;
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
    const float screenOcclusionFactor = ScreenAmbientOcclusion(worldPos);
    float3 ambient = objectData.ambientUnlit.rgb *
        (base.rgb * (1.0 - metallic) + f0 * 0.25) * occlusion * screenOcclusionFactor;
    float3 environment = 0.0;
    bool useEnvironmentDiffuse = objectData.environmentParams.x > 0.0 &&
        objectData.environmentParams.z > 0.0;
    bool useEnvironmentReflection = objectData.environmentParams.w > 0.0 &&
        (objectData.environmentParams.x > 0.0 ||
            objectData.reflectionEnvironmentParams.z > 0.5);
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
        if (useEnvironmentReflection)
        {
            float3 reflectionDirection = reflect(-v, n);
            float3 reflectedRadiance;
            if (objectData.reflectionEnvironmentParams.w > 0.5)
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
            float2 integratedBrdf = brdfIntegrationLut.SampleLevel(
                materialSampler,
                float2(saturate(dot(n, v)), roughness), 0.0).rg;
            specularEnvironment = reflectedRadiance *
                (f0 * integratedBrdf.x + integratedBrdf.y) *
                objectData.environmentParams.w;
        }
        environment = (diffuseEnvironment + specularEnvironment) * occlusion *
            screenOcclusionFactor;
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
    return float4(litColor + emissive, base.a);
}

#ifdef PSMain
// A material shader renamed PSMain before including this file to define its
// own entry point: give it the surface shader under that name. It sets
// g_instanceLodDistance itself if it reads TEXCOORD12.
float4 PSMain(
    float4 pos : SV_POSITION, float3 worldPos : TEXCOORD2,
    float3 normal : NORMAL, float2 uv : TEXCOORD, float2 uv1 : TEXCOORD1,
    float4 vertexColor : COLOR, float4 tangent : TANGENT,
    float4 uvChannels0 : TEXCOORD3, float4 uvChannels1 : TEXCOORD4,
    float4 uvChannels2 : TEXCOORD5, float4 uvChannels3 : TEXCOORD6,
    float4 uvChannels4 : TEXCOORD7,
    nointerpolation uint objectIndex : TEXCOORD11,
    bool frontFace : SV_IsFrontFace) : SV_TARGET
{
    return ObjectSurfacePS(pos, worldPos, normal, uv, uv1, vertexColor, tangent,
        uvChannels0, uvChannels1, uvChannels2, uvChannels3, uvChannels4,
        objectIndex, frontFace);
}
#else
float4 PSMain(
    float4 pos : SV_POSITION, float3 worldPos : TEXCOORD2,
    float3 normal : NORMAL, float2 uv : TEXCOORD, float2 uv1 : TEXCOORD1,
    float4 vertexColor : COLOR, float4 tangent : TANGENT,
    float4 uvChannels0 : TEXCOORD3, float4 uvChannels1 : TEXCOORD4,
    float4 uvChannels2 : TEXCOORD5, float4 uvChannels3 : TEXCOORD6,
    float4 uvChannels4 : TEXCOORD7,
    nointerpolation uint objectIndex : TEXCOORD11,
    float instanceLodDistance : TEXCOORD12,
    bool frontFace : SV_IsFrontFace,
    uint primitiveId : SV_PrimitiveID) : SV_TARGET
{
    g_primitiveId = primitiveId;
    ReadInstanceLodDistance(instanceLodDistance);
    ReadPlacementOpacity(uvChannels4);
    return ApplyObjectAtmosphereFog(ObjectSurfacePS(pos, worldPos, normal, uv,
        uv1, vertexColor, tangent, uvChannels0, uvChannels1, uvChannels2,
        uvChannels3, uvChannels4, objectIndex, frontFace), worldPos,
        objectIndex, pos.xy);
}
#endif

// Terrain virtual texture fill (TerrainVirtualTexture.cpp): the terrain draw
// seen from above, its clip position mapped from world X/Z onto the level
// region in draw.virtualTextureRect and its height onto depth (higher is
// nearer under reverse-Z, so overhangs keep their top surface).
void VSTerrainVirtualTexture(
    float3 pos : POSITION, float3 normal : NORMAL, float2 uv : TEXCOORD,
    float4 tangent : TANGENT, float2 uv1 : TEXCOORD1, float4 color : COLOR,
    float4 joints0 : JOINTS0, float4 weights0 : WEIGHTS0,
    float4 joints1 : JOINTS1, float4 weights1 : WEIGHTS1,
    float4 uvChannels0 : TEXCOORD3, float4 uvChannels1 : TEXCOORD4,
    float4 uvChannels2 : TEXCOORD5, float4 uvChannels3 : TEXCOORD6,
    float4 uvChannels4 : TEXCOORD7, float4 sdefCenterAndMode : TEXCOORD8,
    float4 sdefRadius0 : TEXCOORD9, float4 sdefRadius1 : TEXCOORD10,
    uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID,
    out float4 oPos : SV_POSITION, out float3 oWorldPos : TEXCOORD2,
    out float3 oNormal : NORMAL, out float2 oUv : TEXCOORD, out float2 oUv1 : TEXCOORD1,
    out float4 oColor : COLOR, out float4 oTangent : TANGENT,
    out float4 oUvChannels0 : TEXCOORD3, out float4 oUvChannels1 : TEXCOORD4,
    out float4 oUvChannels2 : TEXCOORD5, out float4 oUvChannels3 : TEXCOORD6,
    out float4 oUvChannels4 : TEXCOORD7,
    out nointerpolation uint oObjectIndex : TEXCOORD11,
    out float oInstanceLodDistance : TEXCOORD12,
    out nointerpolation uint oPlacement : TEXCOORD13)   // VSMain's prepass ID; unused
{
    VSMain(pos, normal, uv, tangent, uv1, color, joints0, weights0, joints1, weights1,
        uvChannels0, uvChannels1, uvChannels2, uvChannels3, uvChannels4,
        sdefCenterAndMode, sdefRadius0, sdefRadius1, vertexId, instanceId,
        oPos, oWorldPos, oNormal, oUv, oUv1, oColor, oTangent,
        oUvChannels0, oUvChannels1, oUvChannels2, oUvChannels3, oUvChannels4,
        oObjectIndex, oInstanceLodDistance, oPlacement);
    const float4 rect = draw.virtualTextureRect;
    const float2 v = (oWorldPos.xz - rect.xy) * rect.zw;
    oPos = float4(v.x * 2.0 - 1.0, 1.0 - v.y * 2.0,
        saturate((oWorldPos.y - draw.virtualTextureDepth.x) * draw.virtualTextureDepth.y), 1.0);
}

// The same for a terrain cell in the lean static format (VSSurfaceMain).
void VSTerrainVirtualTextureSurface(
    float3 pos : POSITION, float3 normal : NORMAL, float2 uv : TEXCOORD,
    float4 tangent : TANGENT, float2 uv1 : TEXCOORD1, float4 color : COLOR,
    uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID,
    out float4 oPos : SV_POSITION, out float3 oWorldPos : TEXCOORD2,
    out float3 oNormal : NORMAL, out float2 oUv : TEXCOORD, out float2 oUv1 : TEXCOORD1,
    out float4 oColor : COLOR, out float4 oTangent : TANGENT,
    out float4 oUvChannels0 : TEXCOORD3, out float4 oUvChannels1 : TEXCOORD4,
    out float4 oUvChannels2 : TEXCOORD5, out float4 oUvChannels3 : TEXCOORD6,
    out float4 oUvChannels4 : TEXCOORD7,
    out nointerpolation uint oObjectIndex : TEXCOORD11,
    out float oInstanceLodDistance : TEXCOORD12,
    out nointerpolation uint oPlacement : TEXCOORD13)
{
    const float4 none = 0.0;
    VSTerrainVirtualTexture(pos, normal, uv, tangent, uv1, color, none, none, none, none,
        float4(uv, 0.0, 0.0), float4(uv1, 0.0, 0.0), none, none, none, none, none, none,
        vertexId, instanceId, oPos, oWorldPos, oNormal, oUv, oUv1, oColor, oTangent,
        oUvChannels0, oUvChannels1, oUvChannels2, oUvChannels3, oUvChannels4,
        oObjectIndex, oInstanceLodDistance, oPlacement);
}

struct TerrainVirtualTextureOutput
{
    float4 albedo : SV_Target0;
    float4 normal : SV_Target1;
    float4 mean : SV_Target2;
};

TerrainVirtualTextureOutput PSTerrainVirtualTexture(
    float4 pos : SV_POSITION, float3 worldPos : TEXCOORD2,
    float3 normal : NORMAL, float2 uv : TEXCOORD, float2 uv1 : TEXCOORD1,
    float4 vertexColor : COLOR, float4 tangent : TANGENT,
    float4 uvChannels0 : TEXCOORD3, float4 uvChannels1 : TEXCOORD4,
    float4 uvChannels2 : TEXCOORD5, float4 uvChannels3 : TEXCOORD6,
    float4 uvChannels4 : TEXCOORD7,
    nointerpolation uint objectIndex : TEXCOORD11,
    float instanceLodDistance : TEXCOORD12,
    bool frontFace : SV_IsFrontFace,
    uint primitiveId : SV_PrimitiveID)
{
    g_terrainVirtualTextureFill = true;
    g_primitiveId = primitiveId;
    ReadInstanceLodDistance(instanceLodDistance);
    g_terrainVtAlbedo = 0.0;
    g_terrainVtNormal = 0.0;
    g_terrainVtMean = 0.0;
    ObjectSurfacePS(pos, worldPos, normal, uv, uv1, vertexColor, tangent,
        uvChannels0, uvChannels1, uvChannels2, uvChannels3, uvChannels4,
        objectIndex, frontFace);
    TerrainVirtualTextureOutput output;
    output.albedo = g_terrainVtAlbedo;
    output.normal = g_terrainVtNormal;
    output.mean = g_terrainVtMean;
    return output;
}

// Only used with depth-equal testing and depth writes disabled, after the
// matching alpha/LOD coverage pass. Early rejection avoids lighting hidden
// leaf layers; discards cannot write depth through transparent leaf holes.
[earlydepthstencil]
float4 PSDepthEqualMain(
    float4 pos : SV_POSITION, float3 worldPos : TEXCOORD2,
    float3 normal : NORMAL, float2 uv : TEXCOORD, float2 uv1 : TEXCOORD1,
    float4 vertexColor : COLOR, float4 tangent : TANGENT,
    float4 uvChannels0 : TEXCOORD3, float4 uvChannels1 : TEXCOORD4,
    float4 uvChannels2 : TEXCOORD5, float4 uvChannels3 : TEXCOORD6,
    float4 uvChannels4 : TEXCOORD7,
    nointerpolation uint objectIndex : TEXCOORD11,
    float instanceLodDistance : TEXCOORD12,
    bool frontFace : SV_IsFrontFace,
    uint primitiveId : SV_PrimitiveID) : SV_TARGET
{
    g_primitiveId = primitiveId;
    ReadInstanceLodDistance(instanceLodDistance);
    ReadPlacementOpacity(uvChannels4);
    return ApplyObjectAtmosphereFog(ObjectSurfacePS(pos, worldPos, normal, uv,
        uv1, vertexColor, tangent, uvChannels0, uvChannels1, uvChannels2,
        uvChannels3, uvChannels4, objectIndex, frontFace), worldPos,
        objectIndex, pos.xy);
}

// Opaque parallax materials with parallaxDepthOffset. Depth only moves away
// from the camera, which under reverse-Z is toward 0, so SV_DepthLessEqual
// keeps early-Z rejection against geometry already in front of the flat
// surface.
float4 PSParallaxDepthMain(
    noperspective centroid float4 pos : SV_POSITION, float3 worldPos : TEXCOORD2,
    float3 normal : NORMAL, float2 uv : TEXCOORD, float2 uv1 : TEXCOORD1,
    float4 vertexColor : COLOR, float4 tangent : TANGENT,
    float4 uvChannels0 : TEXCOORD3, float4 uvChannels1 : TEXCOORD4,
    float4 uvChannels2 : TEXCOORD5, float4 uvChannels3 : TEXCOORD6,
    float4 uvChannels4 : TEXCOORD7,
    nointerpolation uint objectIndex : TEXCOORD11,
    float instanceLodDistance : TEXCOORD12,
    bool frontFace : SV_IsFrontFace,
    uint primitiveId : SV_PrimitiveID,
    out float depth : SV_DepthLessEqual) : SV_TARGET
{
    g_primitiveId = primitiveId;
    ReadInstanceLodDistance(instanceLodDistance);
    ReadPlacementOpacity(uvChannels4);
    float4 color = ObjectSurfacePS(pos, worldPos, normal, uv, uv1, vertexColor,
        tangent, uvChannels0, uvChannels1, uvChannels2, uvChannels3,
        uvChannels4, objectIndex, frontFace);
    color = ApplyObjectAtmosphereFog(color, worldPos, objectIndex, pos.xy);
    depth = g_parallaxClipDepth >= 0.0
        ? clamp(g_parallaxClipDepth, 0.0, pos.z) : pos.z;
    return color;
}
