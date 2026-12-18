// Part of Object.hlsl: included in order from there, not standalone.
// Shared data layouts, resource bindings, screen AO, light cookies/IES,
// instance resolution, and the shared Shaders/*.hlsli headers.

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
    float4 softShadow; // tan(half light angle) or 0, blocker taps, filter taps, largest radius (m)
    float4 textureFilter; // x: 1 = Nearest (Material::textureFilter); yzw unused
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
    // The terrain's ground overlay (ObjectGroundOverlay.hlsli), texture slot 3.
    float4 terrainTrailGrid;   // the overlay's own
    uint4 terrainTrailKeys;    // the overlay's own (w 0: none)
    float4 terrainTrailOffset; // xy: the manager's world position x, z
    float4 terrainSteep;       // volume chunks on a paint map: steep start, end, layer, on
    float4 terrainTrailReserved; // terrain virtual texture: level-0 texel (m), levels, texels per side, on
    // x = the view's mip bias (<= 0) while TAA upscales it from a lower
    // render size, so textures keep the output's sharpness; yzw reserved.
    float4 viewTextureParams;
    // Shadow atlas tiles: x = each cascade's tile (3 bits per cascade); y, z
    // = refresh blend slots (cascade + 8 * previous tile + 64 * the
    // new image's weight in 1/1023, -1 idle); w = rows.
    float4 shadowAtlasTiles;
    // Per blend slot: clip offset to the previous image (xyz), the part of the
    // tile that does not fade (w: x0, y0, x1, y1 in 1/63 of the tile, 6 bits each; 0 = none).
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
// Per-draw buffers in set 1 (VulkanTextureSystem::GetDrawSetLayout), pushed with every draw:
// set 0 (textures, scene buffers) then stays bound across a run of instance draws.
[[vk::binding(11, 1)]] StructuredBuffer<float4> morphDeltas;
[[vk::binding(12, 1)]] StructuredBuffer<float4> morphWeights;
[[vk::binding(46, 1)]] StructuredBuffer<InstanceTransform> meshInstances;
[[vk::binding(47, 1)]] StructuredBuffer<PersistentInstance> persistentInstances;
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

// Screen-space ray-traced contact shadows (AmbientOcclusion.hlsl, the plane
// after the AO): the previous frame's sun visibility at half resolution,
// looked up like ScreenAmbientOcclusion. 1 (lit) for any light other than
// the sun they were traced toward, off screen, on disocclusion, or when
// contact shadows are off (contact intensity 0, or the AO buffer invalid).
float ScreenContactShadow(float3 worldPos, float3 lightDirection)
{
    [branch] if (asfloat(screenOcclusion[11]) < 0.5)
        return 1.0;
    const uint packedExtent = screenOcclusion[15];
    const int2 extent = int2(packedExtent & 0xFFFFu, packedExtent >> 16);
    const uint contactBase = 16u + uint(extent.x * extent.y);
    const float intensity = asfloat(screenOcclusion[contactBase + 3u]);
    [branch] if (!(intensity > 0.0))
        return 1.0;
    const float3 sun = asfloat(uint3(screenOcclusion[contactBase], screenOcclusion[contactBase + 1u],
        screenOcclusion[contactBase + 2u]));
    if (dot(sun, lightDirection) < 0.999)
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
    // Depth-matched bilinear 2x2 (the trace is accumulated over frames, so
    // it needs no wider tent against noise as the AO does).
    const float2 texel = uv * float2(extent) - 0.5;
    const int2 base = int2(floor(texel));
    const float2 f = texel - float2(base);
    float visibility = 0.0, weight = 0.0;
    [unroll] for (uint tap = 0u; tap < 4u; ++tap)
    {
        const int2 corner = int2(tap & 1u, tap >> 1);
        const int2 coordinate = clamp(base + corner, int2(0, 0), extent - 1);
        const uint index = uint(coordinate.y * extent.x + coordinate.x);
        const float storedDepth = f16tof32(screenOcclusion[16u + index] >> 16);
        const float bilinear = (corner.x ? f.x : 1.0 - f.x) * (corner.y ? f.y : 1.0 - f.y);
        const float match = abs(storedDepth - w) <= 0.04 * w + 0.1 ? bilinear : 0.0;
        visibility += match * f16tof32(screenOcclusion[contactBase + 4u + index] & 0xFFFFu);
        weight += match;
    }
    const float lit = weight > 0.01 ? saturate(visibility / weight) : 1.0;
    return lerp(1.0, lit, saturate(intensity));
}

// Screen-space reflections (ReflectionColor.hlsl writes the colour plane and
// its header after the contact plane). The reflection ray from worldPos is
// projected through the camera stored in the header and marched in screen
// space over the previous frame's half-resolution view depth: passing behind
// a stored surface by less than the thickness (plus the step's own depth
// span) is a hit, refined by bisection, and the colour there is the reflected
// radiance. Returns the colour and its weight (0 = no hit: keep the
// environment reflection), faded toward the screen edges, the ray's end, the
// roughness limit and rays turned toward the camera (their hits lie behind it).
float3 DecodeRgb9e5(uint packed)
{
    const float scale = exp2((float)(packed >> 27) - 24.0);
    return float3((float)(packed & 511u), (float)((packed >> 9) & 511u),
        (float)((packed >> 18) & 511u)) * scale;
}

float StoredViewDepth(int2 coordinate, int2 extent)
{
    coordinate = clamp(coordinate, int2(0, 0), extent - 1);
    return f16tof32(screenOcclusion[16u + uint(coordinate.y * extent.x + coordinate.x)] >> 16);
}

// Whether the bound buffer carries screen-space reflections this frame.
bool ScreenReflectionsActive()
{
    [branch] if (asfloat(screenOcclusion[11]) < 0.5)
        return false;
    const uint packedExtent = screenOcclusion[15];
    const uint count = (packedExtent & 0xFFFFu) * (packedExtent >> 16);
    return asfloat(screenOcclusion[20u + 2u * count]) > 0.0;
}

float4 ScreenSpaceReflection(float3 worldPos, float3 n, float3 v, float roughness, float noise)
{
    [branch] if (asfloat(screenOcclusion[11]) < 0.5)
        return 0.0;
    const uint packedExtent = screenOcclusion[15];
    const int2 extent = int2(packedExtent & 0xFFFFu, packedExtent >> 16);
    const uint count = uint(extent.x * extent.y);
    const uint headerBase = 20u + 2u * count;
    const float intensity = asfloat(screenOcclusion[headerBase]);
    const float maxRoughness = asfloat(screenOcclusion[headerBase + 1u]);
    [branch] if (!(intensity > 0.0) || roughness >= maxRoughness)
        return 0.0;
    const float maxDistance = asfloat(screenOcclusion[headerBase + 2u]);
    const float thickness = asfloat(screenOcclusion[headerBase + 3u]);
    const float steps = asfloat(screenOcclusion[headerBase + 4u]);
    const float edgeFade = asfloat(screenOcclusion[headerBase + 5u]);

    const float3 cameraPosition = asfloat(uint3(screenOcclusion[0], screenOcclusion[1], screenOcclusion[2]));
    const float scaleX = asfloat(screenOcclusion[3]);
    const float3 right = asfloat(uint3(screenOcclusion[4], screenOcclusion[5], screenOcclusion[6]));
    const float scaleY = asfloat(screenOcclusion[7]);
    const float3 up = asfloat(uint3(screenOcclusion[8], screenOcclusion[9], screenOcclusion[10]));
    const float3 forward = asfloat(uint3(screenOcclusion[12], screenOcclusion[13], screenOcclusion[14]));

    const float3 direction = reflect(-v, n);
    const float towardForward = dot(direction, forward);
    // Rays turned back toward the camera reflect what lies behind it.
    const float facing = smoothstep(-0.6, -0.2, towardForward);
    [branch] if (facing <= 0.0)
        return 0.0;
    const float3 offset0 = worldPos - cameraPosition;
    const float w0 = dot(offset0, forward);
    if (w0 <= 0.1)
        return 0.0;
    // Keep the ray's end in front of the camera.
    float rayLength = maxDistance;
    if (towardForward < 0.0)
        rayLength = min(rayLength, (w0 - 0.1) / -towardForward);
    if (rayLength < 0.05)
        return 0.0;
    const float3 offset1 = offset0 + direction * rayLength;
    const float w1 = dot(offset1, forward);
    const float2 ndc0 = float2(scaleX * dot(offset0, right), scaleY * dot(offset0, up)) / w0;
    const float2 ndc1 = float2(scaleX * dot(offset1, right), scaleY * dot(offset1, up)) / w1;
    const float2 uv0 = ndc0 * float2(0.5, -0.5) + 0.5;
    const float2 uv1 = ndc1 * float2(0.5, -0.5) + 0.5;
    if (any(uv0 < 0.0) || any(uv0 > 1.0))
        return 0.0;
    const float2 texelSpan = (uv1 - uv0) * float2(extent);
    const float pixelLength = length(texelSpan);
    if (pixelLength < 2.0)
        return 0.0;
    // At most one sample per half-resolution texel; the first sample 1.5
    // texels out, clear of the surface's own depth.
    const float sampleCount = clamp(min(steps, pixelLength), 1.0, 192.0);
    const float startT = min(1.5 / pixelLength, 0.5);
    const float stepT = (1.0 - startT) / sampleCount;
    const float invW0 = 1.0 / w0;
    const float invW1 = 1.0 / w1;

    // A hit is where the ray crosses from in front of the stored surface to
    // behind it between two samples: the crossing is bisected to the surface
    // and kept when the ray there lies within the thickness behind it (a long
    // stride often lands deep behind a face it just entered; a ray passing
    // behind a thin object's silhouette stays deep and is not a hit).
    float previousT = startT;
    float hitT = -1.0;
    [loop] for (float i = 0.0; i < sampleCount; i += 1.0)
    {
        const float t = startT + (i + noise) * stepT;
        const float2 uv = lerp(uv0, uv1, t);
        if (any(uv < 0.0) || any(uv > 1.0))
            break;
        const float rayW = 1.0 / lerp(invW0, invW1, t);
        const float stored = StoredViewDepth(int2(uv * float2(extent)), extent);
        if (stored > 0.0 && rayW - stored > 0.005 * rayW)
        {
            hitT = t;
            break;
        }
        previousT = t;
    }
    [branch] if (hitT < 0.0)
        return 0.0;
    float low = previousT, high = hitT;
    [unroll] for (int refine = 0; refine < 6; ++refine)
    {
        const float middle = 0.5 * (low + high);
        const float rayW = 1.0 / lerp(invW0, invW1, middle);
        const float stored = StoredViewDepth(int2(lerp(uv0, uv1, middle) * float2(extent)), extent);
        if (stored > 0.0 && rayW - stored > 0.005 * rayW)
            high = middle;
        else
            low = middle;
    }
    const float2 hitUv = lerp(uv0, uv1, high);
    // Hit confidence. Where the ray ends behind the stored surface by close
    // to the thickness, the surface it passes may be a thin front face with
    // nothing behind it (the mirror image below an object's base needs its
    // unseen underside): fade over the last half of the tolerance instead of
    // cutting off, which showed as bands. A hit on a depth edge (the stored
    // depth jumps across the texel's neighbours) is equally unsure.
    float confidence;
    {
        const float rayW = 1.0 / lerp(invW0, invW1, high);
        const int2 hitTexel = int2(hitUv * float2(extent));
        const float stored = StoredViewDepth(hitTexel, extent);
        const float tolerance = thickness + 0.02 * rayW;
        const float behind = rayW - stored;
        if (!(stored > 0.0) || behind > tolerance)
            return 0.0;
        confidence = 1.0 - smoothstep(0.5 * tolerance, tolerance, behind);
        const float spanX = abs(StoredViewDepth(hitTexel + int2(1, 0), extent) -
            StoredViewDepth(hitTexel - int2(1, 0), extent));
        const float spanY = abs(StoredViewDepth(hitTexel + int2(0, 1), extent) -
            StoredViewDepth(hitTexel - int2(0, 1), extent));
        confidence *= 1.0 - smoothstep(0.1, 0.3, max(spanX, spanY) / max(stored, 0.1));
    }
    // Colour from the half-resolution plane, blurred by roughness: a glossy
    // lobe of angle ~ roughness^2 spreads over a disc that grows with the
    // distance the ray travelled on screen. Four bilinear taps on a disc
    // rotated by the per-frame noise (TAA averages the rotations) plus the
    // centre; a mirror (radius under a texel) takes the centre only.
    const float coneRadius = min(roughness * roughness * 1.5 * high * pixelLength, 12.0);
    float3 color = 0.0;
    float colorWeight = 0.0;
    const uint tapCount = coneRadius > 0.75 ? 5u : 1u;
    for (uint tap = 0u; tap < tapCount; ++tap)
    {
        float2 tapOffset = 0.0;
        if (tap > 0u)
        {
            const float angle = (float(tap) + noise) * 1.5707963;
            tapOffset = float2(cos(angle), sin(angle)) * coneRadius * 0.7;
        }
        const float2 texel = hitUv * float2(extent) - 0.5 + tapOffset;
        const int2 base = int2(floor(texel));
        const float2 f = texel - float2(base);
        [unroll] for (uint corner4 = 0u; corner4 < 4u; ++corner4)
        {
            const int2 corner = int2(corner4 & 1u, corner4 >> 1);
            const int2 coordinate = clamp(base + corner, int2(0, 0), extent - 1);
            const float bilinear = (corner.x ? f.x : 1.0 - f.x) * (corner.y ? f.y : 1.0 - f.y);
            color += bilinear * DecodeRgb9e5(
                screenOcclusion[headerBase + 8u + uint(coordinate.y * extent.x + coordinate.x)]);
        }
        colorWeight += 1.0;
    }
    color /= colorWeight;
    const float2 edgeDistance = min(hitUv, 1.0 - hitUv);
    const float edge = smoothstep(0.0, edgeFade, min(edgeDistance.x, edgeDistance.y));
    const float rayEnd = 1.0 - smoothstep(0.8, 1.0, high);
    const float roughFade = 1.0 - smoothstep(maxRoughness * 0.8, maxRoughness, roughness);
    return float4(color, saturate(intensity * edge * rayEnd * roughFade * facing * confidence));
}

// Screen-space indirect light (ScreenSpaceGI.hlsl, the plane after the
// reflection colour): light arriving from surfaces on screen, divided by pi, so
// callers add albedo * this. A depth-matched 3x3 tent like
// ScreenAmbientOcclusion (the same slice noise); 0 off screen, on
// disocclusion, or when the effect is off.
float3 ScreenIndirectLight(float3 worldPos)
{
    [branch] if (asfloat(screenOcclusion[11]) < 0.5)
        return 0.0;
    const uint packedExtent = screenOcclusion[15];
    const int2 extent = int2(packedExtent & 0xFFFFu, packedExtent >> 16);
    const uint indirectBase = 28u + 3u * uint(extent.x * extent.y);
    const float intensity = asfloat(screenOcclusion[indirectBase]);
    [branch] if (!(intensity > 0.0))
        return 0.0;
    const float3 offset = worldPos - asfloat(uint3(screenOcclusion[0], screenOcclusion[1],
        screenOcclusion[2]));
    const float w = dot(offset, asfloat(uint3(screenOcclusion[12], screenOcclusion[13],
        screenOcclusion[14])));
    if (w <= 0.05)
        return 0.0;
    const float2 ndc = float2(
        asfloat(screenOcclusion[3]) * dot(offset, asfloat(uint3(screenOcclusion[4],
            screenOcclusion[5], screenOcclusion[6]))),
        asfloat(screenOcclusion[7]) * dot(offset, asfloat(uint3(screenOcclusion[8],
            screenOcclusion[9], screenOcclusion[10])))) / w;
    const float2 uv = ndc * float2(0.5, -0.5) + 0.5;
    if (any(uv < 0.0) || any(uv > 1.0))
        return 0.0;
    const int2 base = int2(floor(uv * float2(extent)));
    float3 light = 0.0;
    float weight = 0.0;
    [unroll] for (int dy = -1; dy <= 1; ++dy)
    [unroll] for (int dx = -1; dx <= 1; ++dx)
    {
        const int2 coordinate = clamp(base + int2(dx, dy), int2(0, 0), extent - 1);
        const uint index = uint(coordinate.y * extent.x + coordinate.x);
        const float storedDepth = f16tof32(screenOcclusion[16u + index] >> 16);
        const float tent = (dx == 0 ? 2.0 : 1.0) * (dy == 0 ? 2.0 : 1.0);
        const float match = abs(storedDepth - w) <= 0.04 * w + 0.1 ? tent : 0.0;
        light += match * DecodeRgb9e5(screenOcclusion[indirectBase + 4u + index]);
        weight += match;
    }
    return weight > 0.05 ? light * (intensity / weight) : 0.0;
}

// How much of the environment's reflection reaches a surface whose ambient
// occlusion is `occlusion`: the plain occlusion by default, or with
// AmbientOcclusionSettings::specularOcclusion the share of the reflection lobe
// that is open (Lagarde and de Rousiers 2014), which follows the view angle
// and the roughness.
float ScreenSpecularOcclusion(float occlusion, float nDotV, float roughness)
{
    [branch] if (asfloat(screenOcclusion[11]) < 0.5)
        return occlusion;
    const uint packedExtent = screenOcclusion[15];
    const uint count = (packedExtent & 0xFFFFu) * (packedExtent >> 16);
    const float strength = asfloat(screenOcclusion[26u + 2u * count]);
    const float lobe = saturate(pow(max(saturate(nDotV) + occlusion, 1e-4),
        exp2(-16.0 * roughness - 1.0)) - 1.0 + occlusion);
    return lerp(occlusion, lobe, saturate(strength));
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
#ifdef MATERIAL_VERTEX_OFFSET
// Implemented by a material shader that defines MATERIAL_VERTEX_OFFSET: moves and
// tints a vertex in world space by its uv1 and the mesh's range fades
// (Mesh::placementFade*, placementThin*). It applies the grass wind itself.
void MaterialVertexOffset(ObjectData object, float2 uv1, inout float3 position, inout float4 color);
#endif
#ifdef MATERIAL_VERTEX_BEND
// Implemented by a material shader that defines MATERIAL_VERTEX_BEND: bends a
// vertex from its rest pose by the scene's bend data (VertexBendData; count
// pairs used). root, up: the instance's foot and up axis; height above it, metres.
void MaterialVertexBend(float4 data[8], uint count, float3 root, float3 up,
    float height, float3 restPosition, float3 restNormal, float3 restTangent,
    inout float3 position, inout float3 normal, inout float3 tangent);
#endif
