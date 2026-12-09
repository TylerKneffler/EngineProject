// Part of Object.hlsl: included in order from there, not standalone.
// Prepass coverage test and the shadow / foliage-ID pixel entry points.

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
