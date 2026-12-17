// Part of Object.hlsl: included in order from there, not standalone.
// Facade weathering, foliage leaf shading and the distant terrain canopy.

// A weathering noise octave seen from afar: its value faded to the noise's mean (0.5) as a
// pixel's footprint (metres) nears the octave's cell (1 / frequency, its finest axis). Past
// ~1 km the 0.2-0.8 m octaves were sampled a few times a cell and drew the city's distant
// towers as vertical stripes (2026-12-08); near walls (footprint centimetres) keep them whole.
float WeatheringOctave(float value, float frequency, float footprint)
{
    return lerp(0.5, value, 1.0 - smoothstep(0.2, 0.8, footprint * frequency));
}

// The surface's own 2D coordinates for weathering noise: a wall's (along it, up it), a roof's or
// ledge's ground plane. (along, height) on an upward face varied along one axis only: flat
// roofs drew parallel moss and stain stripes (2026-12-08).
float2 WeatheringFace(float3 worldPos, float3 normal)
{
    const float along = abs(normal.x) > abs(normal.z) ? worldPos.z : worldPos.x;
    return abs(normal.y) > 0.7 ? worldPos.xz : float2(along, worldPos.y);
}

// Facade grime (Material::weathering): vertical rain streaks (narrow across
// the wall, long down it) and blotches at two scales, in world space so any
// wall of any building shares them. Walls only for the streaks; 0..1.
// footprint: metres a pixel covers (WeatheringOctave).
float WeatheringGrime(float3 worldPos, float3 normal, float amount, float footprint)
{
    const float along = abs(normal.x) > abs(normal.z) ? worldPos.z : worldPos.x;
    const float wall = 1.0 - smoothstep(0.5, 0.8, abs(normal.y));
    float streak = WeatheringOctave(CanopyValueNoise(float2(along * 1.7, worldPos.y * 0.06)), 1.7, footprint) * 0.7 +
        WeatheringOctave(CanopyValueNoise(float2(along * 4.3 + 3.1, worldPos.y * 0.12)), 4.3, footprint) * 0.3;
    streak = smoothstep(0.55, 0.9, streak) * wall;
    const float2 face = WeatheringFace(worldPos, normal);
    float blotch = WeatheringOctave(CanopyValueNoise(face * 0.09 + worldPos.xz * 0.02), 0.09,
            footprint) * 0.6 +
        WeatheringOctave(CanopyValueNoise(face * 0.37 + 7.1), 0.37, footprint) * 0.4;
    blotch = smoothstep(0.4, 0.85, blotch);
    return saturate(amount * (0.6 * streak + 0.4 * blotch));
}

// Decay (Material::weathering above 1, the part over 1): what years without
// upkeep add to the grime. x: moss and algae, in large patches that favour
// ledges and other upward faces and thin out on bare wall; y: heavy dark
// staining, broad washes down the wall. World space, 0..1 each.
float2 WeatheringDecay(float3 worldPos, float3 normal, float decay, float footprint)
{
    const float2 face = WeatheringFace(worldPos, normal);
    // The washes run down a wall (stretched in height); on a roof they are round patches.
    const bool up = abs(normal.y) > 0.7;
    const float2 washScale = up ? float2(0.1, 0.1) : float2(0.33, 0.035);
    const float2 washFine = up ? float2(0.3, 0.3) : float2(1.1, 0.1);
    // Ledges and sills collect it; a flat roof (straight up) is not all moss.
    const float ledge = smoothstep(0.25, 0.7, normal.y) * (1.0 - 0.75 * smoothstep(0.9, 0.99, normal.y));
    float patch = WeatheringOctave(CanopyValueNoise(face * 0.045 + worldPos.xz * 0.013), 0.045, footprint) * 0.55 +
        WeatheringOctave(CanopyValueNoise(face * 0.21 + 11.3), 0.21, footprint) * 0.3 +
        WeatheringOctave(CanopyValueNoise(face * 1.3 + 4.7), 1.3, footprint) * 0.15;
    const float moss = smoothstep(0.5 - 0.2 * ledge, 0.66 - 0.2 * ledge, patch) * decay;
    float wash = WeatheringOctave(CanopyValueNoise(face * washScale + 23.9), max(washScale.x, washScale.y),
            footprint) * 0.65 +
        WeatheringOctave(CanopyValueNoise(face * washFine + 5.3), max(washFine.x, washFine.y), footprint) * 0.35;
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
// subsurfaceTransmission.y; .md/todo.md Foliage Phase 1). Meshes with the lighting of
// `engine foliage bake-lighting` carry crown data in uv1: x = canopy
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
