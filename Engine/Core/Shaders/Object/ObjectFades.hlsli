// Part of Object.hlsl: included in order from there, not standalone.
// Per-pixel state from the vertex stage, instance LOD handover and
// dithered distance/geometry fades.

// World-anchored coverage is stable as the camera moves. Both LODs and their
// shadows use the same intervals, so transitioning surfaces do not alpha-blend
// or require transparent sorting.
// Distance from the camera to the origin of the instanced placement being
// shaded, or negative when unknown. Pixel-shader entry points set it from the
// vertex shader's TEXCOORD12 before any shading function runs.
static float g_instanceLodDistance = -1.0;
// Shrub and bush range-edge opacity (VSMain placementDissolve), read from
// TEXCOORD7.w by the pixel entry points; 1 for everything else.
static float g_placementOpacity = 1.0;
// Impostor view dither interval (VSMain, billboardFade): w = 3 + end of the
// view's interval, z its start; only read for impostor materials.
static float g_billboardFade = 1.0;
static float g_billboardStart = 0.0;
// Impostor borders (debug, C++ ImpostorBorders(): texture flag 256, which only
// PMX materials use otherwise): the outline of the view's square, about a
// pixel wide. Such a pixel skips the alpha test and the views'
// dither. Where views blend, only those with over a third of the pixels.
bool ImpostorBorder(ObjectData data, float4 uvChannels0, float4 uvChannels3)
{
    const bool on = ((uint)data.materialParams.w & 1312u) == 1312u;
    const float views = uvChannels3.x, layout = uvChannels3.z;
    const float cells = views < 0.5 ? 2.0 : layout < 1.5 ? views : layout < 2.5 ? ceil(sqrt(views) - 1.0e-4) : 1.0;
    const float2 position = uvChannels0.xy * cells;
    const float2 pixel = max(fwidth(position), 1.0e-6);
    const float2 corner = frac(position);
    const float2 edge = min(corner, 1.0 - corner) / pixel;
    if (!on || min(edge.x, edge.y) >= 1.0 ||
        (g_billboardFade >= 2.0 && g_billboardFade - 3.0 - g_billboardStart < 0.34))
        return false;
    g_billboardFade = 1.0;
    return true;
}
void ReadPlacementOpacity(float4 uvChannels4)
{
    g_billboardFade = uvChannels4.w;
    g_billboardStart = uvChannels4.z;
    g_placementOpacity = (draw.drawFlags & 0x20000000u) != 0u && (draw.placementReach & 1024u) != 0u
        ? saturate(uvChannels4.w) : 1.0;
}

// Visibility (tile fade-in) carried in geometryFade.w: 2 + visibility for tile
// levels, 6 + 0.4 * (1 - visibility) for per-placement ground cover
// (SceneRendering.cpp perPlacementFade), 1 for the other modes (bands 4-5,
// screen coverage 7).
float GroundCoverVisibility(float w)
{
    if (w >= 5.5 && w < 6.45) return saturate(1.0 - (w - 6.0) / 0.4);
    return w >= 4.0 ? 1.0 : saturate(w - 2.0);
}

// Near/far cell handover (Rendering/CellHandover.h). The vertex shader packs
// the placement's progress into the instance LOD distance as
// distance + HandoverPackStep * (1 + round(62 p)): handover cells lie within
// the loaded cells, far under 4096 m. g_handover is -1 when none.
static float g_handover = -1.0;
// Ground standing in for grass blades (past the blade field, and the distant
// tiles' grass share) is lit as the blades light a field (PSGrassMain): a
// normal leaned toward the sky and wrapped diffuse. Plain n.l on the slope
// made the ground past the blades darker than the field on slopes away from
// the sun and brighter on flat sunlit ground: a line where the blades end
// (user, 2026-11-28). g_fieldShare: how much of the pixel is such ground.
static float g_fieldShare = 0.0;
float FieldSunFacing(float3 normal, float3 sunDirection, float share)
{
    const float plain = saturate(dot(normal, sunDirection));
    [branch] if (share <= 0.0) return plain;
    const float3 leaned = normalize(lerp(normal, float3(0.0, 1.0, 0.0), 0.55));
    return lerp(plain, saturate((dot(leaned, sunDirection) + 0.35) / 1.35), saturate(share));
}
void ReadInstanceLodDistance(float packed)
{
    g_handover = -1.0;
    if (packed >= HandoverPackStep)
    {
        const float step = floor(packed / HandoverPackStep);
        g_handover = saturate((step - 1.0) / 62.0);
        packed -= step * HandoverPackStep;
    }
    g_instanceLodDistance = packed;
}
// The handover's own dither (interleaved gradient noise, rotating with the TAA
// frame): independent of the Bayer thresholds the LOD bands split
// pixels with, so stacked dissolves keep their proportions.
float HandoverThreshold(float2 screenPosition, float frame)
{
    const float2 p = floor(screenPosition);
    return frac(52.9829189 * frac(0.06711056 * p.x + 0.00583715 * p.y) + frame * 0.61803399);
}

// Half-width of the dissolve at an instanced LOD switch distance: half of
// SceneSettings::lodTransitionFraction (ObjectData skinParams.w) of the
// switch distance, so both levels draw across that share of it centred on
// the switch, whatever the camera's speed. Must match InstanceCull.hlsl.
// packed: integer part the half-width the camera's speed asks for (metres),
// fraction the band's share of the switch distance; the larger wins.
float InstanceLodFadeWidth(float switchDistance, float packed)
{
    if (packed < 0.0) return ReviewLodFadeWidth(switchDistance);   // review position
    return clamp(max(switchDistance * frac(packed) * 0.5, floor(packed)), 0.5, switchDistance * 0.5);
}

// A fixed threshold per screen pixel for complementary dissolves (LOD bands,
// runtime level swaps): an 8x8 Bayer matrix. Interleaved gradient noise
// was used before; without TAA its diagonal line structure showed through as
// dark bottom-left-to-top-right stripes across dissolving crowns (the forest
// behind showing between them). The ordered matrix has no line structure: at
// 50 % it is a fine checkerboard that reads as an even tone.
// frame (ObjectData skinParams.z): 0 without TAA (a fixed pattern), 1..8 while
// TAA jitters the view; every pixel's threshold then rotates by the golden
// ratio each frame (the pattern itself stays put: shifting it moved it along
// a diagonal, which survived in the history as faint hatching), so the
// history resolves the dissolve to a smooth blend.
float ScreenDitherThreshold(float2 screenPosition, float frame)
{
    const uint2 p = uint2(floor(screenPosition)) & 7u;
    const uint x = p.x ^ p.y;
    const uint bayer = ((x & 1u) << 5) | ((p.y & 1u) << 4) | ((x & 2u) << 2) |
        ((p.y & 2u) << 1) | ((x & 4u) >> 1) | ((p.y & 4u) >> 2);
    return frac((float(bayer) + 0.5) / 64.0 + frame * 0.61803399);
}

// Cutout foliage (leaves, ferns, bushes, grass: material flag 32) dissolves
// as it nears the camera, so walking through or past a plant never fills the
// view with a leaf card that pops between frames. Per pixel, from
// NearFoliageFadeEnd (fully drawn) to NearFoliageFadeStart (gone), with the
// rotating screen dither the LOD dissolves use (TAA resolves it to a blend).
// Camera records only: shadow records (shadowCasterFade.z) keep the plant.
// The foliage depth pre-pass runs PSShadowMain on camera records, so it clips
// the same pixels as the lighting pass.
static const float NearFoliageFadeStart = 0.35;
static const float NearFoliageFadeEnd = 1.25;
void ApplyNearFoliageFade(ObjectData data, float3 worldPosition, float2 screenPosition)
{
    [branch] if ((((uint)data.materialParams.w) & 32u) != 0u && data.shadowCasterFade.z < 0.5)
    {
        const float distance = length(worldPosition - data.viewPositionAlphaCutoff.xyz);
        [branch] if (distance < NearFoliageFadeEnd)
            clip(smoothstep(NearFoliageFadeStart, NearFoliageFadeEnd, distance) -
                ScreenDitherThreshold(screenPosition, data.skinParams.z) - 1.0e-4);
    }
}

void ApplyGeometryFade(ObjectData data, float3 worldPosition, float2 screenPosition)
{
    // The fade mode before the band logic below rewrites geometryFade: w < 1.5
    // is a mesh's runtime level swap or visibility fade (Mesh::
    // GetRuntimeGeometryFade: terrain chunks, grass tiles), old and new
    // meshes on complementary intervals.
    const float fadeMode = data.geometryFade.w;
    ApplyNearFoliageFade(data, worldPosition, screenPosition);
    // Near/far cell handover, overlapped: over the first half the cell's own
    // objects dissolve in over its full far trees, over the second the
    // far trees dissolve out behind them. A plain split (near < p, far >= p)
    // left pixels only one of the two shapes covers at p or 1 - p: the
    // cell's forest thinned to see-through mid-fade (user, 2026-11-27).
    [branch] if (g_handover >= 0.0 && data.viewTextureParams.w != 0.0 && data.shadowCasterFade.z < 0.5)
    {
        const float threshold = HandoverThreshold(screenPosition, data.skinParams.z);
        clip(data.viewTextureParams.w > 0.0 ? min(1.0, 2.0 * g_handover) - threshold - 1.0e-4
            : threshold - max(0.0, 2.0 * g_handover - 1.0));
    }
    // Shrubs and bushes dissolving in at their range edge (whole plant, one
    // opacity, rotating screen dither: TAA resolves it to a blend).
    [branch] if (g_placementOpacity < 1.0)
        clip(g_placementOpacity - ScreenDitherThreshold(screenPosition, data.skinParams.z) - 1.0e-4);
    // Octahedral impostor views keep the pixels whose threshold falls in
    // their interval [start, end) of the three views' weights.
    [branch] if (IsImpostorFlags((uint)data.materialParams.w) && g_billboardFade >= 2.0)
    {
        const float threshold = ScreenDitherThreshold(screenPosition, data.skinParams.z);
        clip(min(threshold - g_billboardStart + 1.0e-4,
            (g_billboardFade - 3.0) - threshold - 1.0e-4));
    }
    // Screen LOD candidates were selected with per-view hysteresis. Preserve
    // appearance/range fade, but do not apply the authored distance LOD again.
    // Shadow records retain their independent distance/fixed-proxy policy.
    if ((draw.drawFlags & 0x00800000u) != 0u && data.shadowCasterFade.z < 0.5)
        data.geometryFade = float4(0, data.geometryFade.w >= 2.0 ? GroundCoverVisibility(data.geometryFade.w) :
            data.geometryFade.y, 0, 1);
    // Instanced LOD bands with a known placement distance: the whole
    // placement (a tree) takes one band and dissolves as a unit, with
    // screen-space thresholds so the outgoing and incoming LODs cover exactly
    // complementary pixels. Per-pixel distances would slice large objects
    // with a sphere around the camera that sweeps through them as it moves.
    const bool perPlacement = data.geometryFade.w >= 4.0 && g_instanceLodDistance >= 0.0;
    if (data.geometryFade.w >= 2.0)
    {
        const float distance=perPlacement ? g_instanceLodDistance :
            length((data.geometryFade.w>=4.0 ? worldPosition:mul(data.world,float4(0,0,0,1)).xyz)-data.viewPositionAlphaCutoff.xyz);
        const float widthFraction=data.geometryFade.w>=4.0 ? .25 : data.geometryFade.x;
        const float width=max(0.0,min(.5,(data.geometryFade.z-data.geometryFade.y)*widthFraction));
        const float widthFirst=perPlacement ? InstanceLodFadeWidth(data.geometryFade.y, data.skinParams.w) : width;
        const float widthSecond=perPlacement ? InstanceLodFadeWidth(data.geometryFade.z, data.skinParams.w) : width;
        const float first=widthFirst>0.0 ? smoothstep(data.geometryFade.y-widthFirst,data.geometryFade.y+widthFirst,distance) : step(data.geometryFade.y,distance);
        const float second=widthSecond>0.0 ? smoothstep(data.geometryFade.z-widthSecond,data.geometryFade.z+widthSecond,distance) : step(data.geometryFade.z,distance);
        // Bands (4, 5) carry their level in x; ground cover tiles (2-3 per
        // tile, 6-7 per placement) draw each level with the level in the flags.
        const uint lod=(data.geometryFade.w>=4.0 && data.geometryFade.w<5.5) ? (uint)data.geometryFade.x:(draw.drawFlags >> 21u) & 3u;
        const float visibility=GroundCoverVisibility(data.geometryFade.w);
        // Tree bands (4, 5) overlap their dissolves: the incoming level is
        // complete by the middle of the band, then the outgoing one leaves.
        // Split evenly, a tree mid-switch drew each of its two shapes at half
        // its pixels and looked thinned; a ring of forest did at once from a
        // hill crest (user, 2026-11-27). Ground cover keeps the even split
        // (its levels match and it is the larger pixel cost).
        // Ground cover overlaps too (user, 2026-11-27: bushes faded out and
        // back in at a switch instead of the new level covering first).
        const bool overlap=true;
        const float firstOut=overlap ? saturate(2.0*first-1.0):first, firstIn=overlap ? saturate(2.0*first):first;
        const float secondOut=overlap ? saturate(2.0*second-1.0):second, secondIn=overlap ? saturate(2.0*second):second;
        if(lod==0) data.geometryFade=float4(0,(1-firstOut)*visibility,0,1);
        else if(lod==1) data.geometryFade=distance<data.geometryFade.z-widthSecond ? float4((1-firstIn)*visibility,visibility,0,1):float4(0,(1-secondOut)*visibility,0,1);
        else data.geometryFade=float4((1-secondIn)*visibility,visibility,0,1);
    }
    if (data.shadowCasterFade.z > 0.5 && data.shadowCasterFade.x > 0.0)
    {
        const float range=data.shadowCasterFade.x;
        const float width=max(0.001,data.shadowCasterFade.y);
        const float distance=length(worldPosition-data.viewPositionAlphaCutoff.xyz);
        float opacity=1.0-smoothstep(max(0.0,range-width),range,distance);
        // A far caster (w: minimum distance) fades in over the window where
        // the near fixed-band caster fades out, so the two hand over.
        if(data.shadowCasterFade.w>0.0)
            opacity*=smoothstep(max(0.0,data.shadowCasterFade.w-width),
                data.shadowCasterFade.w,distance);
        // Scale complementary LOD intervals together, preserving their union.
        if(data.geometryFade.w>0.5) data.geometryFade.xy*=opacity;
        // A fully covered fixed proxy needs neither a dither hash nor clips.
        else if(opacity<1.0) data.geometryFade=float4(0,opacity,0,1);
    }
    if (data.geometryFade.w > 0.5)
    {
        if (data.geometryFade.y <= data.geometryFade.x) clip(-1.0);
        // The hash is in [0,1), so a fully covered interval cannot reject a
        // pixel. Most forest fragments are outside the narrow LOD crossfade.
        [branch] if (data.geometryFade.x <= 0.0 && data.geometryFade.y >= 1.0)
            return;
        // Complementary intervals only split pixels exactly when both sides
        // read the same threshold at a pixel: a screen threshold. Hashed by
        // world position, an old and a new terrain chunk (different surfaces,
        // different positions under one pixel) drew neither surface at about
        // a quarter of the pixels mid-swap: terrain went see-through while its
        // level changed (user, 2026-11-27). Runtime level swaps use the screen
        // threshold (rotating with TAA); other fades keep the world hash.
        float3 cell = floor(worldPosition * 96.0);
        float threshold = perPlacement || (fadeMode > 0.5 && fadeMode < 1.5)
            ? ScreenDitherThreshold(screenPosition, data.skinParams.z)
            : frac(sin(dot(cell, float3(12.9898, 78.233, 37.719))) * 43758.5453);
        clip(threshold - data.geometryFade.x);
        clip(data.geometryFade.y - threshold);
    }
}
