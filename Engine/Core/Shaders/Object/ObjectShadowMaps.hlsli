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

// The same, for the sun's lighting: while the cascade fades in after a
// refresh (SceneRendererShadows refresh blend), its previous image, kept in
// another tile and reached through the new projection plus a clip offset,
// is blended out by the new image's weight. Only the lighting lookup blends
// (fog shafts and canopy taps do not): every call site is inlined, and
// blending them all more than doubled Object.hlsl's compile time.
// Where moving casters' shadows are, or were in the previous image, the new
// one shows at once: the fade would leave a second, still shadow beside them.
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
        const uint slot = (uint)(first ? info.x : info.y);
        const float previous = SampleDirectionalShadowTileBilinear(objectData,
            (slot >> 3u) & 7u, projected + blend.xyz);
        const uint packed = (uint)blend.w;
        const float4 exclusion = float4(packed & 63u, (packed >> 6u) & 63u,
            (packed >> 12u) & 63u, packed >> 18u) / 63.0 * 2.0 - 1.0;
        const bool moving = all(projected.xy >= exclusion.xy) && all(projected.xy <= exclusion.zw);
        shadow = lerp(previous, shadow, moving ? 1.0 : (float)(slot >> 6u) / 1023.0);
    }
    return shadow;
}
