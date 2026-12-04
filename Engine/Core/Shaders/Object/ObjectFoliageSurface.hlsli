// Part of Object.hlsl: included in order from there, not standalone.
// Simplified foliage and grass surface pixel shaders.

// Opaque foliage keeps the shared instancing and LOD vertex path, but skips
// clustered lighting, specular BRDFs, reflections and the wide shadow kernel.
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
