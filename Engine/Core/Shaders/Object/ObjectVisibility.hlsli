// Part of Object.hlsl: included in order from there, not standalone.
// Sun visibility (directional shadows, long-range terrain shadow, canopy),
// fog shafts, object atmosphere fog and subsurface shadowing.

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

// pcfRadius: the hard filter's radius in texels. A constant 0 (grass, foliage,
// distant terrain) is one bilinear tap and never soft; -1 is one tap unless
// the light has soft shadows (near terrain).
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
    // Toward the cascade's far boundary it blends into the next one.
    float cascadeBlend = 0.0;
    float3 nextPosition = biasedPosition;
    if (cascade + 1u < cascadeCount)
    {
        float previousSplit = cascade == 0u ? objectData.shadowCameraData.w :
            objectData.shadowCascadeSplits[cascade - 1u];
        float boundary = objectData.shadowCascadeSplits[cascade];
        float blendWidth = max((boundary - previousSplit) *
            objectData.shadowCascadeData.z, 0.0001);
        cascadeBlend = saturate(
            (viewDistance - (boundary - blendWidth)) / blendWidth);
        const float nextExtent = max(cascade + 1u < 4u ?
            objectData.shadowCascadeSplits[cascade + 1u] : cascadeExtent, cascadeExtent);
        nextPosition = worldPosition + surfaceNormal *
            normalOffset * (nextExtent / firstExtent);
    }
    float filtered = 0.0;
    const bool soft = pcfRadius != 0 && objectData.softShadow.x > 0.0;
    const float facetLength = length(g_softShadowFacet);
    const float3 receiverNormal = facetLength > 1.0e-12
        ? g_softShadowFacet / facetLength : surfaceNormal;
    const float phase = SoftShadowPhase();
    // A loop, so that the filters are compiled once for both cascades: fxc
    // (DX11) takes minutes on this shader and every copy adds to it.
    [loop] for (uint step = 0u; step < 2u; ++step)
    {
        const float share = step == 0u ? 1.0 - cascadeBlend : cascadeBlend;
        const float3 position = step == 0u ? biasedPosition : nextPosition;
        [branch] if (share > 0.0)
        {
            [branch] if (soft)
                filtered += share * SampleSoftShadowCascade(objectData,
                    cascade + step, position, receiverNormal, phase);
            else
                filtered += share * SampleDirectionalShadowCascadeBlended(objectData,
                    cascade + step, position, pcfRadius);
        }
    }
    float farFadeWidth = max(objectData.shadowCascadeData.w *
        objectData.shadowCascadeData.z, 0.0001);
    float farFade = saturate((viewDistance -
        (objectData.shadowCascadeData.w - farFadeWidth)) / farFadeWidth);
    filtered = lerp(filtered, 1.0, farFade);
    // Ray-traced contact shadows add the detail finer than the shadow map's
    // texels (within the shadow range; beyond it the rays are sub-pixel).
    // Skipped where the shadow map already shades fully.
    [branch] if (filtered > 0.001)
        filtered *= ScreenContactShadow(worldPosition, lightDirection);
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
    const float4x4 m = MATRIX_ROWS(objectData.shadowViewProjections[cascade]);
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
    [branch] if (fogObject.atmosphereFog0.w < 0.5 || g_impostorBorder)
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
    // One loop body for both sides of the three channels: six inlined copies
    // of the shadow lookup made the shader much slower to compile.
    float3 sides = 0.0;
    [loop] for (uint tap = 0u; tap < 6u; ++tap)
    {
        const uint channel = tap >> 1u;
        const float radius = scatteringRadius[channel];
        [branch] if (radius > 0.00001)
            sides += float3(channel == 0u, channel == 1u, channel == 2u) *
                EvaluateDirectionalShadow(objectData, light,
                    position + tangent * ((tap & 1u) != 0u ? -radius : radius),
                    geometryNormal, lightDirection, 0);
    }
    return lerp(centerShadow.xxx, (centerShadow * 2.0 + sides) * 0.25,
        float3(scatteringRadius > 0.00001));
}
