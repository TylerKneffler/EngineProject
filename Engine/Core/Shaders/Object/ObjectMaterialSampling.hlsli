// Part of Object.hlsl: included in order from there, not standalone.
// Texture/alpha LOD, alpha coverage, base colour, normal unpacking,
// triplanar sampling and parallax occlusion.

// Explicit quality policy adds bias to the hardware's derivative-based mip selection.
float TextureLodBlend(ObjectData data, float3 worldPosition)
{
    if (data.textureLodParams.w < 0.5) return 0.0;
    return smoothstep(data.textureLodParams.x, data.textureLodParams.y,
        distance(worldPosition, data.viewPositionAlphaCutoff.xyz));
}
float TextureLodBias(ObjectData data, float3 worldPosition)
{
    return TextureLodBlend(data, worldPosition) * data.textureLodParams.z +
        data.viewTextureParams.x;
}

// Mip bias of alpha-tested coverage: the texture LOD's alpha bias plus the
// view's upscaling bias.
float AlphaLodBias(ObjectData data, float3 worldPosition)
{
    return TextureLodBlend(data, worldPosition) * data.alphaLodParams.x +
        data.viewTextureParams.x;
}

float AlphaCoverageHash(int2 cell, int level)
{
    uint hash = (uint)cell.x * 1664525u + (uint)cell.y * 1013904223u +
        (uint)level * 747796405u;
    hash ^= hash >> 16u;
    hash *= 2246822519u;
    hash ^= hash >> 13u;
    hash *= 3266489917u;
    hash ^= hash >> 16u;
    return (hash & 0x00ffffffu) * (1.0 / 16777216.0);
}

// Fractional leaf coverage without the sorted transparent pass, as hashed
// alpha testing (Wyman and McGuire 2017). The pattern is anchored to the
// surface's texture coordinates, so it rides along with wind-swayed cards and
// does not crawl as the camera moves, and its cells are sized to about one
// pixel at every distance. (A fixed 2 mm world-space pattern was subpixel on
// distant trees: any sway or camera motion resampled it, so low-LOD leaves
// sparkled every frame.) Two neighbouring power-of-two cell sizes blend as
// the footprint changes, and the blend is remapped through its CDF so the
// discarded fraction stays exact.
// uvDx/uvDy must be taken before any clip(): a discard may end quad lanes.
float AlphaCoverageThreshold(float2 uv, float2 uvDx, float2 uvDy)
{
    const float footprint = max(max(length(uvDx), length(uvDy)), 1.0e-7);
    const float level = -log2(footprint);
    const float lower = floor(level);
    const float t = level - lower;
    const float a = AlphaCoverageHash(int2(floor(uv * exp2(lower))), (int)lower);
    const float b = AlphaCoverageHash(int2(floor(uv * exp2(lower + 1.0))), (int)lower + 1);
    const float x = lerp(a, b, t);
    const float m = min(t, 1.0 - t);
    if (m < 1.0e-4) return x;
    const float spread = 2.0 * m * (1.0 - m);
    if (x < m) return x * x / spread;
    if (x < 1.0 - m) return (x - 0.5 * m) / (1.0 - m);
    return 1.0 - (1.0 - x) * (1.0 - x) / spread;
}

// The alpha an impostor's pixel must reach. Leaves: the hashed threshold, so a
// crown covers what its mesh does at any distance and its gaps stay gaps.
// Solid things (no leaf translucency) keep a clean edge at the cutoff the
// bake matched to their outline.
float ImpostorAlphaThreshold(ObjectData data, float2 uv, float2 uvDx, float2 uvDy)
{
    const float hashed = max(AlphaCoverageThreshold(uv, uvDx, uvDy), 0.02);
    return data.subsurfaceTransmission.y > 0.0 ? hashed : data.viewPositionAlphaCutoff.w;
}

// edgeFade is CardEdgeFade(): besides eroding alpha it dissolves coverage, so
// cards whose texels are fully opaque still fade smoothly as they turn
// edge-on instead of streaking until a hard cut. One hash serves both: a
// pixel survives when transmission <= h < transmission + edgeFade *
// (1 - transmission), so the two coverages multiply exactly.
void ApplyMaskedAlphaTransmission(ObjectData data, float2 uv, float2 uvDx, float2 uvDy,
    float edgeFade)
{
    const float transmission = saturate(data.alphaLodParams.z);
    [branch] if (transmission > 0.0 || edgeFade < 1.0)
    {
        const float h = AlphaCoverageThreshold(uv, uvDx, uvDy);
        clip(h - transmission);
        clip(transmission + saturate(edgeFade) * (1.0 - transmission) - h);
    }
}

// Flat triangle normal (unnormalized) from position derivatives. Take it
// before any clip(): a discard may end quad lanes and break derivatives.
float3 SurfaceFacet(float3 worldPosition)
{
    return cross(ddx(worldPosition), ddy(worldPosition));
}

// Masked cards seen edge-on smear their texels into streaks; low-LOD tree
// crosses and horizontal canopy planes are the worst case. Scaling alpha by
// how squarely the card faces the camera erodes its least opaque texels
// first, so a turning card thins out while the overlapping cards that face
// the viewer carry the silhouette. The flat triangle normal comes from
// position derivatives: authored card normals are often bent toward the
// canopy for lighting and would not reveal the card's real orientation.
// facet is SurfaceFacet(worldPosition), taken before any clip(). Shadow views
// leave the strength zero.
float CardEdgeFade(ObjectData data, float3 worldPosition, float3 facet)
{
    const float strength = data.alphaLodParams.w;
    [branch] if (strength <= 0.0 || ((uint)data.materialParams.w & 32u) == 0u)
        return 1.0;
    const float facetLength = length(facet);
    if (facetLength <= 1.0e-12) return 1.0;
    const float3 toCamera = normalize(data.viewPositionAlphaCutoff.xyz - worldPosition);
    const float facing = abs(dot(facet / facetLength, toCamera));
    return saturate((facing - 0.1 * strength) / (0.35 * strength));
}

void ApplyAlphaLod(inout ObjectData data, float3 worldPosition)
{
    if (data.alphaLodParams.y > 0.5 && TextureLodBlend(data, worldPosition) >= 1.0)
        data.materialParams.w = (float)((uint)data.materialParams.w & ~32u);
}

// Alpha quality is independent of color quality; zero bias preserves coverage.
// Color and shadow masks use the same distance-based alpha bias.
// Editor/capture Detail render mode (SceneRenderMode::Detail): the CPU writes
// morphParams.z = -100, or -1000 - (mean triangle edge, m) for meshes without
// instanced LOD bands. g_detailTexture is how well the resident base color
// texture covers this pixel: 1 at one texel per pixel or more, falling to 0
// at one texel per 8 pixels (blurred by streaming, distance mips or a
// texture too small for the view).
static float g_detailTexture = 1.0;
// Editor Triangles view (morphParams.z = -20000): every triangle gets its
// own colour, so triangle size and count read directly as geometric detail.
// The entry points record SV_PrimitiveID and the resolved object record.
static uint g_primitiveId = 0u;
// PRIMITIVE_ID_INPUT is that parameter, with the comma before it. NO_PRIMITIVE_ID leaves it out:
// Vulkan has it only on GPUs with geometry shaders, which most phones lack.
// (No macro with empty brackets: DirectX 11's compiler does not take them.)
#ifdef NO_PRIMITIVE_ID
#define PRIMITIVE_ID_INPUT
#define READ_PRIMITIVE_ID
#else
#define PRIMITIVE_ID_INPUT , uint primitiveId : SV_PrimitiveID
#define READ_PRIMITIVE_ID g_primitiveId = primitiveId
#endif
// Set by the entry points terrain never uses (foliage depth-equal, parallax
// depth), so that the compiler drops the terrain paths there: three full
// copies of the surface shader tripled fxc's (DX11) compile work.
static bool g_noTerrain = false;
// Terrain virtual texture fill: ObjectSurfacePS stops after the layered
// terrain material and leaves it here (set only by PSTerrainVirtualTexture,
// so every other entry point compiles the branch away).
static bool g_terrainVirtualTextureFill = false;
static float4 g_terrainVtAlbedo = 0.0;
static float4 g_terrainVtNormal = 0.0;
static float4 g_terrainVtMean = 0.0;
static bool g_terrainVtDebugMiss = false;
static uint g_triangleObject = 0u;
// This pixel shows an impostor's border (ImpostorBorder): drawn without fog.
static bool g_impostorBorder = false;
bool IsTriangleDraw(ObjectData data) { return data.morphParams.z < -15000.0; }
bool IsDetailHeatDraw(ObjectData data)
{
    return data.morphParams.z < -50.0 && !IsTriangleDraw(data);
}

// Material::textureFilter Nearest: the texel under the pixel, in the mip SampleBias would pick
// (rounded to one level), so pixel art stays hard up close and does not shimmer far away.
bool NearestMaterialTextures(ObjectData data) { return data.textureFilter.x > 0.5; }

float4 SampleMaterialMap(ObjectData data, Texture2D map, float2 uv, float bias)
{
    [branch] if (NearestMaterialTextures(data))
    {
        uint width, height, levels;
        map.GetDimensions(0, width, height, levels);
        const float lod = LEVEL_OF_DETAIL(map, materialSampler, uv) + bias;
        const uint level = (uint)clamp(round(lod), 0.0, (float)levels - 1.0);
        const float2 size = float2(max(width >> level, 1u), max(height >> level, 1u));
        return map.SampleLevel(materialSampler, (floor(uv * size) + 0.5) / size, (float)level);
    }
    return map.SampleBias(materialSampler, uv, bias);
}

float4 SampleObjectBaseColor(ObjectData data, float2 sourceUv, float textureBias,
    float alphaMultiplier, float alphaBias)
{
    [branch] if (IsDetailHeatDraw(data))
    {
        // Streamed textures are created from their resident mips, so level
        // 0 of the bound view is the finest resident level.
        uint width, height, levels;
        baseColorMap.GetDimensions(0, width, height, levels);
        const float2 size = float2(width, height);
        const float2 dx = ddx(sourceUv) * size, dy = ddy(sourceUv) * size;
        // Texels the finest resident level spans per screen pixel.
        const float texelsPerPixel = sqrt(max(max(dot(dx, dx), dot(dy, dy)), 1.0e-12));
        g_detailTexture = saturate(1.0 + log2(texelsPerPixel) / 3.0);
    }
    [branch] if ((uint)data.materialParams.w & 32u)
    {
        float4 color = SampleMaterialMap(data, baseColorMap, sourceUv, alphaBias);
        // Octahedral impostors: atlases cooked with --alpha-fill, alpha the
        // covered share.
        const bool impostor = IsImpostorFlags((uint)data.materialParams.w);
        const float threshold = impostor
            ? ImpostorAlphaThreshold(data, sourceUv, ddx(sourceUv), ddy(sourceUv))
            : data.viewPositionAlphaCutoff.w;
        clip(color.a * alphaMultiplier - threshold);
        // A surviving impostor pixel is wholly covered: its alpha was the
        // covered share, which shading must not read as thin leaf.
        if (impostor) color.a = 1.0;
        // Only surviving pixels fetch a separate color mip when needed.
        [branch] if (textureBias != alphaBias)
            color.rgb = SampleMaterialMap(data, baseColorMap, sourceUv, textureBias).rgb;
        return color;
    }
    return SampleMaterialMap(data, baseColorMap, sourceUv, textureBias);
}

// Height textures are white = raised unless the material marks them as depth
// maps (parallaxParams.w bit 0). The march below works in depth below the
// surface, so a raised texel has depth 0.
// Tangent-space normal from either a 3-channel map or a BC5 (two-channel)
// map. BC5 samples return blue = 0, which no valid tangent-space normal
// encodes (z >= 0), so Z is rebuilt from XY in that case.
float3 UnpackNormal(float3 encoded)
{
    float3 n = encoded * 2.0 - 1.0;
    if (encoded.z <= 0.0)
        n.z = sqrt(saturate(1.0 - dot(n.xy, n.xy)));
    return n;
}

// World-space triplanar sampling (Material::triplanarScale). p is the world
// position in texture repeats; dx/dy its screen derivatives, taken in uniform
// control flow by the caller so each projection can be fetched inside a
// branch. Projections: X faces map (z, -y), Y faces (x, z), Z faces (x, -y),
// so +v runs down the world on the side faces like the mesh importers' UVs.
float4 SampleTriplanar(Texture2D map, float3 p, float3 dx, float3 dy, float3 w)
{
    float4 result = 0.0;
    [branch] if (w.x > 0.0)
        result += map.SampleGrad(materialSampler, float2(p.z, -p.y),
            float2(dx.z, -dx.y), float2(dy.z, -dy.y)) * w.x;
    [branch] if (w.y > 0.0)
        result += map.SampleGrad(materialSampler, p.xz, dx.xz, dy.xz) * w.y;
    [branch] if (w.z > 0.0)
        result += map.SampleGrad(materialSampler, float2(p.x, -p.y),
            float2(dx.x, -dx.y), float2(dy.x, -dy.y)) * w.z;
    return result;
}

// Triplanar normal mapping: each projection's tangent-space normal is turned
// into a world-space offset along that projection's u and v axes (UDN blend)
// and added to the geometry normal.
float3 SampleTriplanarNormal(float3 p, float3 dx, float3 dy, float3 w,
    float3 geometryNormal, float strength)
{
    float3 offset = 0.0;
    [branch] if (w.x > 0.0)
    {
        const float3 t = UnpackNormal(normalMap.SampleGrad(materialSampler,
            float2(p.z, -p.y), float2(dx.z, -dx.y), float2(dy.z, -dy.y)).xyz);
        offset += w.x * float3(0.0, -t.y, t.x);
    }
    [branch] if (w.y > 0.0)
    {
        const float3 t = UnpackNormal(normalMap.SampleGrad(materialSampler,
            p.xz, dx.xz, dy.xz).xyz);
        offset += w.y * float3(t.x, 0.0, t.y);
    }
    [branch] if (w.z > 0.0)
    {
        const float3 t = UnpackNormal(normalMap.SampleGrad(materialSampler,
            float2(p.x, -p.y), float2(dx.x, -dx.y), float2(dy.x, -dy.y)).xyz);
        offset += w.z * float3(t.x, -t.y, 0.0);
    }
    // Keep only the part across the surface so the offset cannot flip it.
    offset -= geometryNormal * dot(offset, geometryNormal);
    return normalize(geometryNormal + offset * strength);
}

float SampleParallaxDepth(float2 uv, float2 uvDx, float2 uvDy, bool heightIsDepth)
{
    const float value = heightMap.SampleGrad(materialSampler, uv, uvDx, uvDy).r;
    return heightIsDepth ? value : 1.0 - value;
}

// parallaxParams.w packs the parallax flags in its integer part and the
// self-shadow strength (0..1, stored as 0..0.5) in its fraction.
static const uint ParallaxFlagHeightIsDepth = 1u;
static const uint ParallaxFlagSelfShadow = 2u;
static const uint ParallaxFlagClampUv = 4u;
static const uint ParallaxFlagDepthOffset = 8u;
static const uint ParallaxFlagCostView = 16u; // editor: fetch-count heat map

// Clip-space depth of the parallax hit, written by PSMain for
// PSParallaxDepthMain. Negative = no relief offset for this pixel.
static float g_parallaxClipDepth = -1.0;

struct ParallaxHit
{
    float2 uv;
    float depth;       // 0 = surface, 1 = heightScale below it
    float2 sampleDx;   // gradients every relief fetch uses
    float2 sampleDy;
    bool marched;      // false when the relief is below half a pixel
    float fetches;     // height-map samples taken (cost view)
};

// uvDx/uvDy are the screen derivatives of sourceUv, taken by the caller in
// uniform control flow. Every step samples with those gradients so the height
// fetches use the mip the surface footprint needs (plus the texture LOD bias)
// instead of the full-resolution level.
//
// A coarse linear march (half the authored step count) brackets the first
// intersection, then binary search plus a final secant step refines it.
// Refinement converges far faster than more linear steps, so edges stay
// smooth with fewer fetches (contact refinement).
ParallaxHit ParallaxOcclusion(
    float2 sourceUv, float2 uvDx, float2 uvDy, float3 viewDirectionTangent,
    float heightScale, float minimumSteps, float maximumSteps,
    float textureBias, bool heightIsDepth)
{
    ParallaxHit hit;
    hit.uv = sourceUv;
    hit.depth = 0.0;
    const float gradientScale = exp2(textureBias);
    hit.sampleDx = uvDx * gradientScale;
    hit.sampleDy = uvDy * gradientScale;
    hit.marched = false;
    hit.fetches = 0.0;

    float viewAngle = saturate(abs(viewDirectionTangent.z));
    float2 ray = viewDirectionTangent.xy /
        max(abs(viewDirectionTangent.z), 0.08) * heightScale;

    // Largest on-screen shift, in pixels, that the relief can produce. Below
    // about half a pixel parallax is invisible, so distant and grazing-far
    // surfaces skip the march entirely. With refinement, one linear step per
    // two traversed pixels is enough to find the right intersection.
    const float uvPerPixel = sqrt(max(abs(uvDx.x * uvDy.y - uvDx.y * uvDy.x),
        1e-14));
    const float parallaxPixels = length(ray) / uvPerPixel;
    [branch] if (parallaxPixels < 0.5)
        return hit;
    hit.marched = true;
    float layerCount = round(lerp(maximumSteps, minimumSteps, viewAngle) * 0.5);
    layerCount = clamp(min(layerCount, ceil(parallaxPixels * 0.5)), 4.0, 32.0);
    float layerDepth = 1.0 / layerCount;

    float currentLayerDepth = 0.0;
    float currentDepth = SampleParallaxDepth(sourceUv, hit.sampleDx,
        hit.sampleDy, heightIsDepth);
    float previousDepth = currentDepth;
    [loop]
    for (int step = 0; step < 32; ++step)
    {
        if (currentLayerDepth >= currentDepth || step >= (int)layerCount)
            break;
        previousDepth = currentDepth;
        currentLayerDepth += layerDepth;
        currentDepth = SampleParallaxDepth(sourceUv - ray * currentLayerDepth,
            hit.sampleDx, hit.sampleDy, heightIsDepth);
    }
    hit.fetches = 1.0 + round(currentLayerDepth * layerCount);
    [branch] if (currentLayerDepth <= 0.0)
        return hit; // raised texel right at the surface
    hit.fetches += 4.0;

    // f(t) = t - depth(t): negative above the relief, >= 0 inside it.
    float above = currentLayerDepth - layerDepth;
    float below = currentLayerDepth;
    float aboveError = above - previousDepth;
    float belowError = below - currentDepth;
    [unroll]
    for (int refine = 0; refine < 4; ++refine)
    {
        float middle = 0.5 * (above + below);
        float middleDepth = SampleParallaxDepth(sourceUv - ray * middle,
            hit.sampleDx, hit.sampleDy, heightIsDepth);
        float middleError = middle - middleDepth;
        if (middleError >= 0.0) { below = middle; belowError = middleError; }
        else { above = middle; aboveError = middleError; }
    }
    float errorRange = belowError - aboveError;
    float t = errorRange > 0.00001
        ? lerp(above, below, saturate(-aboveError / errorRange)) : below;
    hit.uv = sourceUv - ray * t;
    hit.depth = t;
    return hit;
}

// Soft self-shadow from the relief toward one light (Tatarchuk 2006): march
// from the hit point up to the surface and keep the largest blocker height,
// weighted so near blockers cast harder shadows than distant ones.
// Returns 1 = lit, 0 = fully occluded.
float ParallaxSelfShadow(ParallaxHit hit, float3 lightDirectionTangent,
    float heightScale, bool heightIsDepth, float steps)
{
    [branch] if (hit.depth <= 0.001 || lightDirectionTangent.z <= 0.0)
        return 1.0;
    // UV shift per unit of depth climbed toward the light.
    const float2 ray = lightDirectionTangent.xy /
        max(lightDirectionTangent.z, 0.08) * heightScale;
    const float stepDepth = hit.depth / steps;
    float occlusion = 0.0;
    [loop]
    for (float i = 1.0; i <= steps; i += 1.0)
    {
        const float rayDepth = hit.depth - stepDepth * i;
        const float surfaceDepth = SampleParallaxDepth(
            hit.uv + ray * (stepDepth * i), hit.sampleDx, hit.sampleDy,
            heightIsDepth);
        // Positive when the relief rises above the ray toward the light.
        occlusion = max(occlusion,
            (rayDepth - surfaceDepth) * (1.0 - (i - 1.0) / steps));
    }
    return 1.0 - saturate(occlusion * 8.0);
}
