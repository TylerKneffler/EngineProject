// Part of Object.hlsl: included in order from there, not standalone.
// Directional shadow map tile and cascade sampling.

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

// While a cascade fades in after a refresh (SceneRendererShadows refresh
// blend), its previous image is kept in another tile and reached through the
// new projection plus a clip offset. Returns the new image's weight (1 when
// no blend is active).
// Where moving casters' shadows are, or were in the previous image, the new
// one shows at once: the fade would leave a second, still shadow beside them.
float ShadowRefreshWeight(ObjectData objectData, uint cascade, float3 projected,
    out uint previousTile, out float3 previousOffset)
{
    previousTile = 0u;
    previousOffset = 0.0;
    // The blend slot of this cascade, if one is active.
    const float2 info = objectData.shadowAtlasTiles.yz;
    const bool first = info.x >= 0.0 && ((uint)info.x & 7u) == cascade;
    const bool second = info.y >= 0.0 && ((uint)info.y & 7u) == cascade;
    [branch] if (!first && !second)
        return 1.0;
    const float4 blend = first ? objectData.shadowRefreshBlend[0]
        : objectData.shadowRefreshBlend[1];
    const uint slot = (uint)(first ? info.x : info.y);
    previousTile = (slot >> 3u) & 7u;
    previousOffset = blend.xyz;
    const uint packed = (uint)blend.w;
    const float4 exclusion = float4(packed & 63u, (packed >> 6u) & 63u,
        (packed >> 12u) & 63u, packed >> 18u) / 63.0 * 2.0 - 1.0;
    const bool moving = all(projected.xy >= exclusion.xy) && all(projected.xy <= exclusion.zw);
    return moving ? 1.0 : (float)(slot >> 6u) / 1023.0;
}

// The same as SampleDirectionalShadowCascade, for the sun's lighting: blends
// the previous image out during a refresh. Only the lighting lookup blends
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
    uint previousTile;
    float3 previousOffset;
    const float weight = ShadowRefreshWeight(objectData, cascade, projected,
        previousTile, previousOffset);
    [branch] if (weight < 1.0)
        shadow = lerp(SampleDirectionalShadowTileBilinear(objectData,
            previousTile, projected + previousOffset), shadow, weight);
    return shadow;
}

// Contact-hardening (percentage-closer) soft shadows: Light::softShadows. The
// filter's radius follows the distance between the receiver and what shades
// it, so a shadow is sharp where the caster touches the ground and softens
// away from it. ObjectData::softShadow: tangent of half the light's angular
// size (0 off), blocker taps, filter taps, largest penumbra radius in metres.

// Set at the top of the surface pixel shader: the pixel and the temporal
// sample (rotate the taps), and the flat triangle normal (the taps follow
// its plane; zero uses the normal the caller passes).
static float3 g_softShadowPixel = 0.0;
static float3 g_softShadowFacet = 0.0;

// Interleaved gradient noise, shifted each frame only while TAA averages it.
float SoftShadowPhase()
{
    const float2 p = g_softShadowPixel.xy + 5.588238 * g_softShadowPixel.z;
    return 6.2831853 * frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715))));
}

// One atlas tile's soft shadow at a light clip-space position. Works in shadow
// texels (x right, y down).
float SampleSoftShadowTile(ObjectData objectData, uint cascade, uint tile,
    float3 projected, float3 receiverNormal, float phase)
{
    const float2 shadowUv = float2(projected.x * 0.5 + 0.5, 0.5 - projected.y * 0.5);
    if (projected.z <= 0.0 || projected.z >= 1.0 ||
        any(shadowUv <= 0.0) || any(shadowUv >= 1.0))
        return 1.0;
    uint width = 0, height = 0;
    shadowMap.GetDimensions(width, height);
    const float2 atlasSize = float2(width, height);
    const bool tiled = objectData.shadowCascadeData.x > 1.5;
    const int tileSize = (int)(tiled ? width / 2u : width);
    const int2 tileMinimum = tiled ? int2(tile & 1u, tile >> 1u) * tileSize : int2(0, 0);
    const int2 tileMaximum = tileMinimum + tileSize - 1;
    const float2 center = float2(tileMinimum) + shadowUv * float(tileSize) - 0.5;

    // The projection is orthographic: its rows give clip units per metre.
    const float4x4 m = MATRIX_ROWS(objectData.shadowViewProjections[cascade]);
    const float3 r0 = m[0].xyz, r1 = m[1].xyz, r2 = m[2].xyz;
    const float texelsPerMetre = length(r0) * 0.5 * tileSize;
    const float depthPerMetre = max(length(r2), 1.0e-9);
    // The receiver's plane as depth per texel, so a wide filter on a surface
    // tilted to the light does not shade itself. Limited near grazing.
    const float3 clipNormal = float3(dot(receiverNormal, cross(r1, r2)),
        dot(receiverNormal, cross(r2, r0)), dot(receiverNormal, cross(r0, r1)));
    const float facing = abs(dot(receiverNormal, r2)) / depthPerMetre;
    const float tangent = sqrt(saturate(1.0 - facing * facing)) / max(facing, 1.0e-4);
    const float2 slope = abs(clipNormal.z) > 1.0e-20
        ? float2(-clipNormal.x, clipNormal.y) / clipNormal.z * (2.0 / tileSize) *
            min(1.0, 9.5 / max(tangent, 1.0e-4))
        : float2(0.0, 0.0);
    // The plane takes the place of most of the depth bias, which would
    // otherwise cut the shadow off near the contact: two texels are left.
    const float bias = min(objectData.shadowParams.x, 2.0 / texelsPerMetre * depthPerMetre);

    const float spread = objectData.softShadow.x * texelsPerMetre; // texels per metre of caster distance
    const float largest = max(objectData.softShadow.w * texelsPerMetre, 1.0);
    const float2x2 golden = float2x2(-0.73736888, -0.67549029, 0.67549029, -0.73736888);

    // Mean distance of the casters that can reach this point: a caster's own
    // penumbra must be as wide as the tap is far. Taps are denser toward the
    // middle, where close casters are.
    float2 direction;
    sincos(phase, direction.y, direction.x);
    const uint blockerTaps = clamp((uint)objectData.softShadow.y, 1u, 64u);
    float blockers = 0.0, distances = 0.0;
    bool anyBlocker = false;
    [loop] for (uint i = 0u; i < blockerTaps; ++i)
    {
        const float reach = (i + 0.5) / blockerTaps * largest;
        const int2 origin = int2(floor(center + direction * reach));
        const float plane = projected.z + dot(slope, float2(origin) - center);
        const float4 above = GatherShadowDepths(origin, tileMinimum, tileMaximum, atlasSize) -
            (plane + float4(0.0, slope.x, slope.y, slope.x + slope.y));
        const float4 distance = above / depthPerMetre;
        const float4 blocked = float4(above > bias);
        const float4 counted = blocked * float4(distance * spread + 1.5 >= reach);
        anyBlocker = anyBlocker || any(blocked > 0.0);
        blockers += dot(counted, 1.0);
        distances += dot(counted, distance);
        direction = mul(golden, direction);
    }
    [branch] if (!anyBlocker)
        return 1.0;

    // Never narrower than a texel: that is the map's own sharpness.
    const float radius = clamp(distances / max(blockers, 1.0) * spread, 1.0, largest);
    const uint filterTaps = clamp((uint)objectData.softShadow.z, 1u, 64u);
    float lit = 0.0;
    [loop] for (uint j = 0u; j < filterTaps; ++j)
    {
        const float2 position = center + direction * (sqrt((j + 0.5) / filterTaps) * radius);
        const float2 origin = floor(position);
        const float2 fraction = position - origin;
        const float plane = projected.z + bias + dot(slope, origin - center);
        const float4 comparisons = float4(
            plane + float4(0.0, slope.x, slope.y, slope.x + slope.y) >=
            GatherShadowDepths(int2(origin), tileMinimum, tileMaximum, atlasSize));
        lit += lerp(lerp(comparisons.x, comparisons.y, fraction.x),
            lerp(comparisons.z, comparisons.w, fraction.x), fraction.y);
        direction = mul(golden, direction);
    }
    return lit / filterTaps;
}

// A cascade's soft shadow, with the previous image during a refresh blend as
// SampleDirectionalShadowCascadeBlended does. Both images take the soft
// filter (a hard previous image would flash at every refresh), in a loop so
// that the filter is compiled once.
float SampleSoftShadowCascade(ObjectData objectData, uint cascade,
    float3 biasedPosition, float3 receiverNormal, float phase)
{
    const float4 lightClip = mul(objectData.shadowViewProjections[cascade],
        float4(biasedPosition, 1.0));
    if (lightClip.w <= 0.0)
        return 1.0;
    const float3 projected = lightClip.xyz / lightClip.w;
    uint previousTile;
    float3 previousOffset;
    const float weight = ShadowRefreshWeight(objectData, cascade, projected,
        previousTile, previousOffset);
    const uint tile = ((uint)objectData.shadowAtlasTiles.x >> (3u * cascade)) & 7u;
    float shadow = 0.0;
    [loop] for (uint image = 0u; image < 2u; ++image)
    {
        const float share = image == 0u ? weight : 1.0 - weight;
        [branch] if (share > 0.0)
            shadow += share * SampleSoftShadowTile(objectData, cascade,
                image == 0u ? tile : previousTile,
                image == 0u ? projected : projected + previousOffset,
                receiverNormal, phase);
    }
    return shadow;
}
