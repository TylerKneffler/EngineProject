// Object shader: meshes, terrain, foliage and grass, with their shadow,
// prepass and debug passes. The implementation is split into Object*.hlsli
// beside this file; they are included in dependency order and are not
// standalone. Material shaders include this file, optionally renaming
// VSMain/PSMain first to wrap the entry points defined below.

#include "ObjectResources.hlsli"
#include "ObjectGrass.hlsli"
#include "ObjectVertex.hlsli"
#include "ObjectBrdf.hlsli"
#include "ObjectMaterialSampling.hlsli"
#include "ObjectShadowMaps.hlsli"
#include "ObjectTerrainMacro.hlsli"
#include "ObjectGroundOverlay.hlsli"
#include "ObjectWeatheringFoliage.hlsli"
#include "ObjectVisibility.hlsli"
#include "ObjectTerrainLayers.hlsli"
#include "ObjectRelief.hlsli"
#include "ObjectFades.hlsli"
#include "ObjectPrepass.hlsli"
#include "ObjectDebugViews.hlsli"
#include "ObjectFoliageSurface.hlsli"
#include "ObjectSurface.hlsli"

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
    bool frontFace : SV_IsFrontFace
    PRIMITIVE_ID_INPUT) : SV_TARGET
{
    READ_PRIMITIVE_ID;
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
    bool frontFace : SV_IsFrontFace
    PRIMITIVE_ID_INPUT)
{
    g_terrainVirtualTextureFill = true;
    READ_PRIMITIVE_ID;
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
#ifndef WEBGPU   // WGSL has no such attribute; the image is the same
[earlydepthstencil]
#endif
float4 PSDepthEqualMain(
    float4 pos : SV_POSITION, float3 worldPos : TEXCOORD2,
    float3 normal : NORMAL, float2 uv : TEXCOORD, float2 uv1 : TEXCOORD1,
    float4 vertexColor : COLOR, float4 tangent : TANGENT,
    float4 uvChannels0 : TEXCOORD3, float4 uvChannels1 : TEXCOORD4,
    float4 uvChannels2 : TEXCOORD5, float4 uvChannels3 : TEXCOORD6,
    float4 uvChannels4 : TEXCOORD7,
    nointerpolation uint objectIndex : TEXCOORD11,
    float instanceLodDistance : TEXCOORD12,
    bool frontFace : SV_IsFrontFace
    PRIMITIVE_ID_INPUT) : SV_TARGET
{
    g_noTerrain = true;
    READ_PRIMITIVE_ID;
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
#ifndef WEBGPU   // Tint does not take them on the position, which has both anyway
    noperspective centroid
#endif
    float4 pos : SV_POSITION, float3 worldPos : TEXCOORD2,
    float3 normal : NORMAL, float2 uv : TEXCOORD, float2 uv1 : TEXCOORD1,
    float4 vertexColor : COLOR, float4 tangent : TANGENT,
    float4 uvChannels0 : TEXCOORD3, float4 uvChannels1 : TEXCOORD4,
    float4 uvChannels2 : TEXCOORD5, float4 uvChannels3 : TEXCOORD6,
    float4 uvChannels4 : TEXCOORD7,
    nointerpolation uint objectIndex : TEXCOORD11,
    float instanceLodDistance : TEXCOORD12,
    bool frontFace : SV_IsFrontFace
    PRIMITIVE_ID_INPUT,
#ifdef WEBGPU
    out float depth : SV_Depth) : SV_TARGET
#else
    out float depth : SV_DepthLessEqual) : SV_TARGET
#endif
{
    g_noTerrain = true;
    READ_PRIMITIVE_ID;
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
