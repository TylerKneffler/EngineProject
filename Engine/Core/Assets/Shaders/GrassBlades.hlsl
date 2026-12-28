// Material shader for GPU grass blades (Assets/Grass/GrassBlades.h). The
// carrier mesh is one blade template (uv.x across 0..1, uv.y root to tip); each
// instance is a blade record written by Shaders/GrassBlades/GrassBlades.hlsl.
// The vertex shader shapes the blade (a bent quadratic curve with the meadow
// generator's leaf outline), widens it when seen edge-on (Ghost of Tsushima's
// view-space widening) and to the grass minimum width in pixels, colours it
// with the generator's palettes and bends it in the shared grass wind. The
// pixel shader is the meadow's (PSGrassMain), so shading, depth in the mass
// and colour variation stay identical to the mesh grass.
#define GRASS_SURFACE_SHADING 1
#define VSMain VSObjectMain
#include "Shaders/Foliage.hlsl"
#undef VSMain

// tools/generate_meadow_grass.py palettes (BLADE_*, TALL_*, DRY_TIP).
static const float3 BladeRoot = float3(0.03, 0.065, 0.018);
static const float3 BladeMid = float3(0.065, 0.125, 0.032);
static const float3 BladeTip = float3(0.115, 0.175, 0.055);
static const float3 TallRoot = float3(0.016, 0.036, 0.011);
static const float3 TallMid = float3(0.05, 0.10, 0.026);
static const float3 TallTip = float3(0.16, 0.22, 0.07);
static const float3 DryTip = float3(0.30, 0.26, 0.13);

// generate_meadow_grass.py blade_width: a narrow sheath, widest a fifth of
// the way up, parallel margins, then a long tapering tip.
float BladeWidthProfile(float t)
{
    const float sheath = 0.55 + 0.45 * smoothstep(0.0, 0.2, t);
    const float taper = t < 0.55 ? 1.0 : pow(max(0.0, (1.0 - t) / 0.45), 0.75);
    return sheath * taper;
}

uint BladeHash(uint value)
{
    value ^= value >> 16; value *= 0x7feb352du;
    value ^= value >> 15; value *= 0x846ca68bu;
    return value ^ (value >> 16);
}
float BladeRandom(uint value) { return (float)(BladeHash(value) & 0xffffu) / 65535.0; }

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
    out float4 oPos : SV_POSITION,
    out float3 oWorldPos : TEXCOORD2,
    out float3 oNormal : NORMAL,
    out float2 oUv : TEXCOORD,
    out float2 oUv1 : TEXCOORD1,
    out float4 oColor : COLOR,
    out float4 oTangent : TANGENT,
    out float4 oUvChannels0 : TEXCOORD3,
    out float4 oUvChannels1 : TEXCOORD4,
    out float4 oUvChannels2 : TEXCOORD5,
    out float4 oUvChannels3 : TEXCOORD6,
    out float4 oUvChannels4 : TEXCOORD7,
    out nointerpolation uint oObjectIndex : TEXCOORD11,
    out float oInstanceLodDistance : TEXCOORD12)
{
    const InstanceTransform record = meshInstances[instanceId + 1];
    const uint4 r0 = asuint(record.row0), r1 = asuint(record.row1), r2 = asuint(record.row2);
    oObjectIndex = draw.objectIndex + r0.x;
    const ObjectData objectData = objects[oObjectIndex];
    float3 root = asfloat(r0.yzw);
    float height = f16tof32(r1.x & 0xffffu), width = f16tof32(r1.x >> 16);
    float yaw = f16tof32(r1.y & 0xffffu), bend = f16tof32(r1.y >> 16);
    const bool tall = (r1.z & 0xffu) > 127u;
    // A far blade stands for many: it takes their mean colour more than its own.
    const float merged = saturate(asfloat(r2.w));
    const float shade = lerp((float)((r1.z >> 8) & 0xffu) / 255.0, 0.5, merged);
    const float dry = lerp(((r1.z >> 16) & 0xffu) > 127u ? 1.0 : 0.0, 0.12, merged);
    const float hue = lerp((float)(r1.z >> 24) / 255.0, 0.5, merged);
    const float2 lean = float2(f16tof32(r1.w & 0xffffu), f16tof32(r1.w >> 16));
    const float phase = asfloat(r2.x);
    const float3 terrainNormal = float3(f16tof32(r2.y & 0xffffu), 0.0, f16tof32(r2.y >> 16));

#ifndef GRASS_CARDS
    // A clump (uv1.x: 1 + the blade's number, 0 for single blades): its blades
    // stand round the record's root, the outer ones shorter and arching out, as
    // far apart as single blades would (6.3 widths: 8 blades at the kept share).
    [branch] if (uv1.x > 0.5)
    {
        const uint seed = r2.x ^ ((uint)uv1.x * 0x9e3779b9u);
        const float angle = BladeRandom(seed) * 6.2831853, out01 = sqrt(BladeRandom(seed ^ 0x51u));
        const float radius = max(0.12, 6.3 * width) * out01;
        const float2 offset = float2(sin(angle), cos(angle)) * radius;
        const float upward = sqrt(saturate(1.0 - dot(terrainNormal, terrainNormal)));
        root += float3(offset.x, -dot(terrainNormal.xz, offset) / max(upward, 0.3), offset.y);
        height *= (1.12 - 0.42 * out01) * (0.85 + 0.3 * BladeRandom(seed ^ 0x52u));
        yaw = angle + (BladeRandom(seed ^ 0x53u) - 0.5) * 1.6;
        bend = bend * 0.4 + out01 * 0.6;
    }
#endif
    const float t = saturate(uv.y);
    const float side = uv.x - 0.5;
    // Blades stand mostly upright, a little with the ground's slope.
    const float3 up = normalize(float3(0.0, 1.0, 0.0) + terrainNormal * 0.3);
    float3 facing = float3(sin(yaw), 0.0, cos(yaw));
    facing = normalize(facing - up * dot(facing, up));
    // A quadratic curve: upright core, tip bent out by `bend` and the clump's lean.
    const float3 tipDirection = normalize(up * cos(bend) + facing * sin(bend) +
        float3(lean.x, 0.0, lean.y));
    const float3 control = root + up * (height * 0.55);
    const float3 tip = root + tipDirection * height;
    const float3 a = lerp(root, control, t), b = lerp(control, tip, t);
    const float3 centre = lerp(a, b, t);
    float3 along = b - a;
    along = dot(along, along) > 1.0e-10 ? normalize(along) : up;
    float3 across = normalize(cross(up, facing));
    // Edge-on blades turn their width toward the screen and widen a little,
    // so a field seen side-on does not thin to lines.
    float3 toCamera = objectData.viewPositionAlphaCutoff.xyz - centre;
    const float cameraDistance = max(length(toCamera), 1.0e-3);
    toCamera /= cameraDistance;
    const float3 bladeNormal = normalize(cross(across, along));
    const float edgeOn = 1.0 - abs(dot(bladeNormal, toCamera));
    float3 screenAcross = cross(toCamera, along);
    if (dot(screenAcross, screenAcross) > 1.0e-8)
    {
        screenAcross = normalize(screenAcross);
        if (dot(screenAcross, across) < 0.0) screenAcross = -screenAcross;
        across = normalize(lerp(across, screenAcross, saturate(edgeOn * 0.7)));
    }
    float bladeWidth = width * (1.0 + 0.25 * edgeOn);
    // Grass minimum width in pixels (as the mesh grass, Object.hlsl VSMain).
    if (objectData.placementFade.z > 0.0)
        bladeWidth = max(bladeWidth, objectData.placementFade.z * objectData.placementFade.w * cameraDistance);
    float3 worldPosition = centre + across * (side * bladeWidth * BladeWidthProfile(t));
    float3 worldNormal = normalize(cross(across, along));
    float3 worldTangent = across;
#ifdef GRASS_CARDS
    // A card stands for CardBlades blades side by side, turned toward the
    // camera (each a little off), its foot along the ground; the picture's part
    // is the record's own. Lit as the field, not as a card.
    const float3 ground = float3(terrainNormal.x, sqrt(saturate(1.0 - dot(terrainNormal, terrainNormal))), terrainNormal.z);
    const float2 away = normalize(root.xz - objectData.viewPositionAlphaCutoff.xz + 1.0e-4);
    const float turn = (frac(phase * 0.159) - 0.5) * 1.3, turnSin = sin(turn), turnCos = cos(turn);
    const float2 flat = float2(away.y * turnCos - away.x * turnSin, -away.x * turnCos - away.y * turnSin);
    const float3 foot = normalize(float3(flat.x, -dot(ground.xz, flat) / max(ground.y, 0.3), flat.y));
    const float cardWidth = width * CardBlades * CardSpread;
    worldPosition = root + foot * (side * cardWidth) + up * (height * 1.1 * t - 0.03) +
        float3(lean.x, 0.0, lean.y) * (height * t);
    worldNormal = ground;
    worldTangent = foot;
#endif
    // The shared grass wind, root-pinned, with a phase per blade. Gone by
    // 100 m, as for all foliage (ObjectVertex.hlsli WindFadeEnd): far edges
    // moving by less than a pixel crawl under TAA. The gust sheen stays.
    const bool useGrassWind = objectData.grassAnimation.y > 0.5 && objectData.shadowCasterFade.z <= 0.5;
    if (useGrassWind)
        ApplyGrassWind(objectData.grassAnimation.x, objectData.grassAnimation.z *
            (1.0 - smoothstep(60.0, 100.0, distance(root, objectData.viewPositionAlphaCutoff.xyz))), root, up,
            height * t, phase, worldPosition, worldNormal, worldTangent);

    oPos = mul(objectData.viewProjection, float4(worldPosition, 1.0));
    oWorldPos = worldPosition;
    oNormal = worldNormal;
#ifdef GRASS_CARDS
    oUv = float2(uv.x * CardPicture + frac(phase * 7.31), 1.0 - t);
#else
    oUv = float2(uv.x, t);
#endif
    oUv1 = 0.0;
    float3 colour = tall
        ? (t < 0.5 ? lerp(TallRoot, TallMid, t * 2.0) : lerp(TallMid, lerp(TallTip, DryTip, dry), t * 2.0 - 1.0))
        : (t < 0.5 ? lerp(BladeRoot, BladeMid, t * 2.0) : lerp(BladeMid, lerp(BladeTip, DryTip, dry), t * 2.0 - 1.0));
    colour *= 0.88 + 0.24 * shade;
    colour *= float3(1.0 + (hue - 0.5) * 0.16, 1.0, 1.0 - (hue - 0.5) * 0.2);
    // Pockets between clumps (GrassBlades.hlsl), darkest at the roots.
    const float pocketShade = asfloat(r2.z);
    colour *= lerp(pocketShade, 1.0, 0.5 * t);
#ifdef GRASS_CARDS
    // The picture has the blades' colours: only what varies over the field.
    const float3 leaf = tall ? TallMid : BladeMid;
    oColor = float4(GrassColorVariation(leaf, root) / leaf * (0.88 + 0.24 * shade) * pocketShade, 1.0);
#else
    oColor = float4(GrassColorVariation(colour, root), 1.0);
#endif
    oTangent = float4(worldTangent, 1.0);
    oUvChannels0 = float4(oUv, 0.0, 0.0);
    oUvChannels1 = 0.0;
    oUvChannels2 = 0.0;
    oUvChannels3 = 0.0;
    oUvChannels4 = 0.0;
    oInstanceLodDistance = -1.0;
}

// The carrier mesh in the lean static vertex format (Object.hlsl VSSurfaceMain).
void VSSurfaceMain(
    float3 pos : POSITION,
    float3 normal : NORMAL,
    float2 uv : TEXCOORD,
    float4 tangent : TANGENT,
    float2 uv1 : TEXCOORD1,
    float4 color : COLOR,
    uint vertexId : SV_VertexID,
    uint instanceId : SV_InstanceID,
    out float4 oPos : SV_POSITION,
    out float3 oWorldPos : TEXCOORD2,
    out float3 oNormal : NORMAL,
    out float2 oUv : TEXCOORD,
    out float2 oUv1 : TEXCOORD1,
    out float4 oColor : COLOR,
    out float4 oTangent : TANGENT,
    out float4 oUvChannels0 : TEXCOORD3,
    out float4 oUvChannels1 : TEXCOORD4,
    out float4 oUvChannels2 : TEXCOORD5,
    out float4 oUvChannels3 : TEXCOORD6,
    out float4 oUvChannels4 : TEXCOORD7,
    out nointerpolation uint oObjectIndex : TEXCOORD11,
    out float oInstanceLodDistance : TEXCOORD12)
{
    const float4 none = 0.0;
    VSMain(pos, normal, uv, tangent, uv1, color, none, none, none, none,
        float4(uv, 0.0, 0.0), float4(uv1, 0.0, 0.0), none, none, none, none, none, none,
        vertexId, instanceId, oPos, oWorldPos, oNormal, oUv, oUv1, oColor, oTangent,
        oUvChannels0, oUvChannels1, oUvChannels2, oUvChannels3, oUvChannels4,
        oObjectIndex, oInstanceLodDistance);
}
