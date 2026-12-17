struct DrawConstants
{
    uint objectIndex;
    uint lightCount;
    uint drawFlags;
    uint padding;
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
    float4 morphParams;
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
    float4 reservedLayout; // unused; keeps the ObjectGPUData offsets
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
    float4 shadowCasterFade;
    float4 grassAnimation;
    float4 textureLodParams; // near, far, maximum mip bias, enabled/shading tier
    float4 alphaLodParams; // maximum alpha mip bias, disable mask at far distance
    float4 grassCapsules[8];
    float4 atmosphereFog[4];
    float4 terrainSunShadow; // map corner x/z, 1 / extent x/z (texture slot 4)
    float4 terrainMacroMap; // map corner x/z, 1 / extent x/z (texture slot 5)
    float4 terrainMacroParams; // blend start, full distance, bound, reserved
    float4 placementFade; // start, end (instanced ground cover)
    float4 groundCoverColor;
    float4 groundCoverRange;
    float4 placementThin; // start, end, minimum share kept (instanced ground cover)
    float4 terrainTrailGrid; // terrain trails (Object.hlsl)
    uint4 terrainTrailKeys;
    float4 terrainTrailOffset;
    float4 terrainSteep;
    float4 terrainTrailReserved;
    float4 viewTextureParams;
    float4 shadowAtlasTiles;
    float4 shadowRefreshBlend[2];
    uint4 handoverCells[3];
};

struct InstanceTransform { float4 row0; float4 row1; float4 row2; };
#ifdef VULKAN
[[vk::push_constant]] DrawConstants draw;
[[vk::binding(8, 0)]] StructuredBuffer<ObjectData> objects;
[[vk::binding(9, 0)]] StructuredBuffer<float4x4> boneMatrices;
// Per-draw buffers in set 1, as Object/ObjectResources.hlsli.
[[vk::binding(11, 1)]] StructuredBuffer<float4> morphDeltas;
[[vk::binding(12, 1)]] StructuredBuffer<float4> morphWeights;
[[vk::binding(46, 1)]] StructuredBuffer<InstanceTransform> meshInstances;
#else
cbuffer DrawBuffer : register(b0) { DrawConstants draw; };
StructuredBuffer<ObjectData> objects : register(t7);
StructuredBuffer<float4x4> boneMatrices : register(t8);
StructuredBuffer<float4> morphDeltas : register(t10);
StructuredBuffer<float4> morphWeights : register(t11);
StructuredBuffer<InstanceTransform> meshInstances : register(t45);
#endif

#include "../SkinDeformation.hlsli"
#include "../AtmosphereFog.hlsli"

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
    out float4 oPos : SV_POSITION)
{
    ObjectData objectData = objects[draw.objectIndex];
    // Only the level of detail that is drawn at this distance (bands, ObjectFades.hlsli
    // ApplyGeometryFade): the full tree covered its far picture in yellow.
    [branch] if (objectData.geometryFade.w >= 4.0 && objectData.geometryFade.w < 5.5 &&
        (draw.drawFlags & 0x20000000u) != 0u)
    {
        const InstanceTransform at = meshInstances[instanceId];
        const float far = distance(mul(objectData.world, float4(at.row0.w, at.row1.w, at.row2.w, 1.0)).xyz,
            objectData.viewPositionAlphaCutoff.xyz);
        const uint level = far < objectData.geometryFade.y ? 0u : far < objectData.geometryFade.z ? 1u : 2u;
        if (level != (uint)objectData.geometryFade.x)
        {
            oPos = float4(0.0, 0.0, -1.0, 1.0);
            return;
        }
    }
    // An impostor (Object/ObjectVertex.hlsli): its mesh is three stand-in squares.
    // They become the left, right and lower bar of a frame round its sphere,
    // facing the camera and in front of the sphere, so neighbours do not hide it.
    [branch] if (((uint)objectData.materialParams.w & 1024u) != 0u && uvChannels3.x > 0.5)
    {
        float4 center = float4(uvChannels2.xyz, 1.0);
        float3 side = float3(1.0, 0.0, 0.0);
        if ((draw.drawFlags & 0x20000000u) != 0u)
        {
            const InstanceTransform placed = meshInstances[instanceId];
            side = float3(placed.row0.x, placed.row1.x, placed.row2.x);
            center = float4(dot(placed.row0, center), dot(placed.row1, center),
                dot(placed.row2, center), 1.0);
        }
        const float3 middle = mul(objectData.world, center).xyz;
        const float radius = uvChannels2.w * length(mul((float3x3)objectData.world, side));
        const float3 toCamera = objectData.viewPositionAlphaCutoff.xyz - middle;
        const float range = max(length(toCamera), 0.001);
        const float3 forward = toCamera / range;
        const float3 right = normalize(cross(abs(forward.y) > 0.999
            ? float3(0.0, 0.0, 1.0) : float3(0.0, 1.0, 0.0), forward));
        const float3 up = cross(forward, right);
        // 0..1 over the square; the bar's width never under about two pixels.
        const float2 corner = uv;
        const float bar = min(max(radius * 0.03, range * 0.002), radius);
        const uint quad = (uint)(uvChannels3.y + 0.5);
        float2 offset;
        if (quad == 2u)
            offset = float2((corner.x * 2.0 - 1.0) * radius, corner.y * bar - radius);
        else
            offset = float2(quad == 0u ? corner.x * bar - radius : radius - corner.x * bar,
                (corner.y * 2.0 - 1.0) * radius);
        oPos = mul(objectData.viewProjection, float4(middle + right * offset.x +
            up * offset.y + forward * min(radius, range * 0.5), 1.0));
        return;
    }
    float4 localPosition = float4(pos, 1.0);
    uint activeMorphCount = (uint)objectData.morphParams.x;
    uint morphVertexCount = (uint)objectData.morphParams.y;
    uint morphStride = (uint)objectData.morphParams.w;
    [loop] for (uint active = 0; active < activeMorphCount; ++active)
    {
        float2 morph = morphWeights[active].xy;
        uint target = (uint)morph.x;
        localPosition.xyz += morphDeltas[
            (target * morphVertexCount + vertexId) * morphStride].xyz * morph.y;
    }
    uint jointCount = (uint)objectData.skinParams.y;
    if (jointCount > 0)
    {
        uint paletteOffset = (uint)objectData.skinParams.x;
        float3 skinNormal = normal, skinTangent = tangent.xyz;
        SkinDeform(localPosition, skinNormal, skinTangent,
            joints0, weights0, joints1, weights1, sdefCenterAndMode,
            sdefRadius0, sdefRadius1, paletteOffset, jointCount);
    }
    // Inflate about the mesh pivot. For instanced batches this must happen
    // before the instance transform: afterwards the position is in layer
    // space, and scaling there shifts every outline away from the layer
    // origin (3% of each placement's distance from it).
    localPosition.xyz *= 1.03;
    if ((draw.drawFlags & 0x20000000u) != 0u)
    {
        InstanceTransform instance = meshInstances[instanceId];
        localPosition = float4(dot(instance.row0, localPosition),
            dot(instance.row1, localPosition), dot(instance.row2, localPosition), 1.0);
    }
    const float4 worldPosition = mul(objectData.world, localPosition);
    oPos = mul(objectData.viewProjection, worldPosition);
}

// Lean static input (Model::SurfaceVertex; Object.hlsl VSSurfaceMain).
void VSSurfaceMain(
    float3 pos : POSITION,
    float3 normal : NORMAL,
    float2 uv : TEXCOORD,
    float4 tangent : TANGENT,
    float2 uv1 : TEXCOORD1,
    float4 color : COLOR,
    uint vertexId : SV_VertexID,
    uint instanceId : SV_InstanceID,
    out float4 oPos : SV_POSITION)
{
    const float4 none = 0.0;
    VSMain(pos, normal, uv, tangent, uv1, color, none, none, none, none,
        float4(uv, 0.0, 0.0), float4(uv1, 0.0, 0.0), none, none, none, none, none, none,
        vertexId, instanceId, oPos);
}

void VSTerrainMain(
    float3 pos : POSITION,
    float3 normal : NORMAL,
    float2 uv : TEXCOORD,
    float4 color : COLOR,
    out float4 oPos : SV_POSITION)
{
    ObjectData objectData = objects[draw.objectIndex];
    float4 localPosition = float4(pos * 1.03, 1.0);
    const float4 worldPosition = mul(objectData.world, localPosition);
    oPos = mul(objectData.viewProjection, worldPosition);
}

float4 PSMain(float4 pos : SV_POSITION) : SV_TARGET
{
    return float4(1.0, 0.85, 0.1, 1.0);
}

void VSMmdMain(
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
    out float4 oPos : SV_POSITION,
    out float3 oWorld : TEXCOORD0)
{
    ObjectData objectData = objects[draw.objectIndex];
    float4 localPosition = float4(pos, 1.0);
    float3 outlineNormal = normal;
    uint activeMorphCount = (uint)objectData.morphParams.x;
    uint morphVertexCount = (uint)objectData.morphParams.y;
    uint morphStride = (uint)objectData.morphParams.w;
    [loop] for (uint active = 0; active < activeMorphCount; ++active)
    {
        float2 morph = morphWeights[active].xy;
        uint target = (uint)morph.x;
        uint base = (target * morphVertexCount + vertexId) * morphStride;
        localPosition.xyz += morphDeltas[base].xyz * morph.y;
        if (morphStride >= 3)
            outlineNormal += morphDeltas[base + 1].xyz * morph.y;
    }
    uint jointCount = (uint)objectData.skinParams.y;
    if (jointCount > 0)
    {
        uint paletteOffset = (uint)objectData.skinParams.x;
        float3 skinTangent = tangent.xyz;
        SkinDeform(localPosition, outlineNormal, skinTangent,
            joints0, weights0, joints1, weights1, sdefCenterAndMode,
            sdefRadius0, sdefRadius1, paletteOffset, jointCount);
    }
    localPosition.xyz += normalize(outlineNormal) *
        max(objectData.pmxParams.x, 0.0) * 0.01;
    const float4 worldPosition = mul(objectData.world, localPosition);
    oWorld = worldPosition.xyz;
    oPos = mul(objectData.viewProjection, worldPosition);
}

// Edges take the same height fog as the model they outline (unshadowed: the
// edge is a few pixels wide and the model's fog already carries the shafts).
float4 PSMmdMain(float4 pos : SV_POSITION, float3 world : TEXCOORD0) : SV_TARGET
{
    const ObjectData objectData = objects[draw.objectIndex];
    const float4 edge = objectData.pmxEdgeColor;
    return float4(ApplyAtmosphereFog(edge.rgb, world,
        objectData.viewPositionAlphaCutoff.xyz, objectData.atmosphereFog[0],
        objectData.atmosphereFog[1], objectData.atmosphereFog[2],
        objectData.atmosphereFog[3]), edge.a);
}
