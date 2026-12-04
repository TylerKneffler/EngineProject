// Part of Object.hlsl: included in order from there, not standalone.
// Meadow colour and ground-shell helpers shared by grass and the terrain
// under ground cover.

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
