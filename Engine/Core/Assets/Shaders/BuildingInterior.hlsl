// Fake building interiors (city stage 7, interior mapping): a room drawn
// behind each window pane by parallax, no geometry. The pane's uv square is
// one room: whole numbers pick the room (a curtain wall's uv runs over many),
// the fraction is the point on its window wall; the room's width and height
// in metres come from the mesh (the uv's rate across the surface) and its
// depth from the material. A ray from the eye through the pane meets the
// room's back wall, side walls, floor or ceiling (and furniture shapes on the
// floor); blinds hang in the window. Rooms differ by a hash of the room and
// the object's position: lights on or off, wall and floor colours, blinds,
// furniture. Lit by the scene's daylight through the window (the
// environment's irradiance, fading toward the back) and, in rooms with their
// lights on, by ceiling lights.
//
// The glass on top is the engine surface (the material's colour, metallic
// and roughness: its reflection and sun glint); the room shows through it by
// interiorTransmission less the Fresnel reflection. Panes whose vertex colour
// is not white (spandrel glass, back-painted) show no room.
//
// Material | Interior properties, packed by SceneRendererDrawPreparation into
// pmxSphereTint (depth, lit share, light brightness, daylight) and
// pmxEdgeColor (blur, blind share, furniture, transmission).
#define PSMain EngineSurfacePS
#include "../../Shaders/Object/Object.hlsl"
#undef PSMain

float InteriorHash(float3 p)
{
    p = frac(p * 0.1031);
    p += dot(p, p.zyx + 31.32);
    return frac((p.x + p.y) * p.z);
}

// The room's colours and state.
struct InteriorRoom
{
    float3 wall;
    float3 floorColor;
    float3 ceiling;
    float3 lamp;      // 0: lights off
    float blind;      // share of the window covered from the top (0: none)
    float2 desk;      // furniture: x range on the floor (share of the width), 0 0: none
    float2 cabinet;
    float deskDepth, cabinetDepth, deskHeight, cabinetHeight;
};

InteriorRoom MakeRoom(float3 seed, float litShare, float blindShare, float furniture)
{
    InteriorRoom room;
    const float h0 = InteriorHash(seed + 0.11), h1 = InteriorHash(seed + 1.37), h2 = InteriorHash(seed + 2.71);
    const float h3 = InteriorHash(seed + 3.19), h4 = InteriorHash(seed + 4.53), h5 = InteriorHash(seed + 5.87);
    const float h6 = InteriorHash(seed + 6.29), h7 = InteriorHash(seed + 7.61);
    const float3 walls[5] = { float3(0.62, 0.58, 0.52), float3(0.55, 0.56, 0.55), float3(0.50, 0.53, 0.57),
                              float3(0.60, 0.52, 0.42), float3(0.66, 0.64, 0.60) };
    const float3 floors[3] = { float3(0.24, 0.17, 0.11), float3(0.26, 0.26, 0.28), float3(0.33, 0.27, 0.20) };
    room.wall = walls[min(uint(h0 * 5.0), 4u)];
    room.floorColor = floors[min(uint(h1 * 3.0), 2u)];
    room.ceiling = float3(0.72, 0.72, 0.70);
    room.lamp = h2 < litShare ? (h3 < 0.7 ? float3(1.0, 0.82, 0.60) : float3(0.86, 0.92, 1.0)) : 0.0;
    room.blind = h4 < blindShare ? lerp(0.15, 0.75, h5) : 0.0;
    const bool hasDesk = h6 < furniture, hasCabinet = h7 < furniture * 0.7;
    const float a = InteriorHash(seed + 8.3), b = InteriorHash(seed + 9.1);
    room.desk = hasDesk ? float2(a * 0.45, a * 0.45 + 0.30 + 0.20 * b) : 0.0;
    room.cabinet = hasCabinet ? (a < 0.5 ? float2(0.72, 0.95) : float2(0.05, 0.28)) : 0.0;
    room.deskDepth = lerp(0.45, 0.75, b);
    room.cabinetDepth = 0.92;
    room.deskHeight = 0.24;
    room.cabinetHeight = lerp(0.35, 0.6, a);
    return room;
}

float4 PSMain(
    float4 pos : SV_POSITION, float3 worldPos : TEXCOORD2,
    float3 normal : NORMAL, float2 uv : TEXCOORD, float2 uv1 : TEXCOORD1,
    float4 vertexColor : COLOR, float4 tangent : TANGENT,
    float4 uvChannels0 : TEXCOORD3, float4 uvChannels1 : TEXCOORD4,
    float4 uvChannels2 : TEXCOORD5, float4 uvChannels3 : TEXCOORD6,
    float4 uvChannels4 : TEXCOORD7, nointerpolation uint objectIndex : TEXCOORD11,
    bool frontFace : SV_IsFrontFace,
    uint primitiveId : SV_PrimitiveID) : SV_TARGET
{
    g_primitiveId = primitiveId; // editor Triangles view
    ObjectData objectData = objects[(draw.drawFlags & 0x13080000u) != 0u
        ? objectIndex : draw.objectIndex];
    const float4 surface = EngineSurfacePS(pos, worldPos, normal, uv, uv1,
        vertexColor, tangent, uvChannels0, uvChannels1, uvChannels2,
        uvChannels3, uvChannels4, objectIndex, frontFace);
    if (IsTriangleDraw(objects[g_triangleObject]))
        return surface;

    const float4 params0 = objectData.pmxSphereTint;   // depth, lit share, brightness, daylight
    const float4 params1 = objectData.pmxEdgeColor;    // blur, blinds, furniture, transmission
    const float vision = saturate((vertexColor.r - 0.7) / 0.25);
    const float3 n = normalize(normal);
    // The room frame from the surface's rates: u and v gradients across it.
    const float3 dp1 = ddx(worldPos), dp2 = ddy(worldPos);
    const float2 duv1 = ddx(uv), duv2 = ddy(uv);
    const float3 dp2perp = cross(dp2, n), dp1perp = cross(n, dp1);
    const float det = dot(dp2perp, dp1);
    if (!frontFace || vision <= 0.0 || abs(det) < 1e-12 || params0.x <= 0.0)
        return ApplyObjectAtmosphereFog(surface, worldPos, objectIndex, pos.xy);
    const float3 gu = (dp2perp * duv1.x + dp1perp * duv2.x) / det;
    const float3 gv = (dp2perp * duv1.y + dp1perp * duv2.y) / det;
    const float width = 1.0 / max(length(gu), 1e-4), height = 1.0 / max(length(gv), 1e-4);
    const float3 across = gu * width, up = gv * height;
    const float depth = params0.x;

    // The ray into the room, in room metres (x across, y up, z inward).
    const float3 eye = objectData.viewPositionAlphaCutoff.xyz;
    const float3 ray = normalize(worldPos - eye);
    float3 d = float3(dot(ray, across), dot(ray, up), -dot(ray, n));
    d.z = max(d.z, 1e-3);
    const float2 cell = floor(uv), local = uv - cell;
    const float3 start = float3(local.x * width, local.y * height, 0.0);
    const float tx = d.x > 0.0 ? (width - start.x) / d.x : (d.x < 0.0 ? -start.x / d.x : 1e9);
    const float ty = d.y > 0.0 ? (height - start.y) / d.y : (d.y < 0.0 ? -start.y / d.y : 1e9);
    const float tz = depth / d.z;
    const float t = min(tx, min(ty, tz));
    const float3 hit = start + d * t;

    const float3 origin = mul(objectData.world, float4(0.0, 0.0, 0.0, 1.0)).xyz;
    const float3 seed = float3(cell, 0.0) * 7.31 + origin * 0.173;
    const InteriorRoom room = MakeRoom(seed, params0.y, params1.y, params1.z);
    const float blur = params1.x;
    // A room's size on screen. Edges are at least 1.5 pixels wide and slats
    // fade under 4 pixels: sharper detail aliased, and under the TAA jitter
    // the panes of distant buildings flickered (city kit test, 2026-12-01).
    const float roomPixelsX = 1.0 / max(fwidth(uv.x), 1e-5);
    const float roomPixelsY = 1.0 / max(fwidth(uv.y), 1e-5);
    const float roomPixels = min(roomPixelsX, roomPixelsY);
    const float soft = max(0.01 + blur * 0.12, 1.5 / roomPixels);   // edge width, share of the room

    // Daylight through the window, fading toward the back; ceiling lights.
    // Indoors it has bounced off walls and floors: the sky's brightness, not
    // its blue (a little warm).
    const float sky = dot(EvaluateEnvironmentIrradiance(objectData, n) / PI, float3(0.2126, 0.7152, 0.0722));
    const float3 daylight = sky * float3(1.0, 0.95, 0.88) * params0.w;
    const float back = hit.z / depth;
    const float3 day = daylight * lerp(1.0, 0.25, saturate(back));
    const float3 lamp = room.lamp * params0.z;

    float3 albedo;
    float3 light;
    if (t == tz)
    {
        albedo = room.wall * 0.92;
        light = day + lamp * lerp(0.55, 0.9, hit.y / height);
    }
    else if (t == tx)
    {
        albedo = room.wall;
        light = day + lamp * lerp(0.55, 0.9, hit.y / height);
    }
    else if (d.y < 0.0)
    {
        albedo = room.floorColor;
        light = day * 1.2 + lamp * 0.8;
    }
    else
    {
        albedo = room.ceiling;
        // A light panel in the middle of the ceiling.
        const float2 c = float2(hit.x / width, back) - float2(0.5, 0.5);
        const float panel = 1.0 - smoothstep(0.12, 0.12 + soft * 2.0, max(abs(c.x), abs(c.y) * 0.8));
        light = day * 0.6 + lamp * (0.5 + 3.0 * panel);
    }
    float3 color = albedo * light;

    // Furniture: upright shapes standing on the floor at a depth, dark.
    [unroll] for (uint piece = 0u; piece < 2u; ++piece)
    {
        const float2 span = piece == 0u ? room.desk : room.cabinet;
        if (span.y <= span.x) continue;
        const float plane = (piece == 0u ? room.deskDepth : room.cabinetDepth) * depth;
        const float tall = (piece == 0u ? room.deskHeight : room.cabinetHeight) * height;
        const float tp = (plane - start.z) / d.z;
        if (tp >= t) continue;
        const float3 at = start + d * tp;
        const float sx = at.x / width;
        const float inside = smoothstep(span.x - soft, span.x + soft, sx) * (1.0 - smoothstep(span.y - soft, span.y + soft, sx)) *
            (1.0 - smoothstep(tall - soft * height, tall + soft * height, at.y));
        const float3 shade = (piece == 0u ? float3(0.20, 0.15, 0.11) : float3(0.17, 0.17, 0.18)) *
            (day * lerp(1.0, 0.3, plane / depth) + lamp * 0.6);
        color = lerp(color, shade, inside);
    }

    // Blinds from the top of the window, slatted, lit from both sides.
    if (room.blind > 0.0)
    {
        const float cover = smoothstep(1.0 - room.blind - soft, 1.0 - room.blind + soft, local.y);
        const float slatPixels = 6.2832 / (height * 60.0) * roomPixelsY;
        const float slats = lerp(0.85 + 0.15 * sin(local.y * height * 60.0), 1.0,
            saturate(blur * 1.5 + 1.0 - smoothstep(4.0, 8.0, slatPixels)));
        const float3 blind = float3(0.74, 0.71, 0.65) * slats * (daylight * 1.1 + lamp * 0.45);
        color = lerp(color, blind, cover);
    }

    // Blur: toward the room's average (dirty or tinted glass), and wholly
    // so once a room is a few pixels across (no shimmer far away).
    const float3 average = lerp(room.wall, room.floorColor, 0.3) * (day * 0.6 + lamp * 0.75);
    const float distant = 1.0 - smoothstep(6.0, 20.0, roomPixels);
    color = lerp(color, average, saturate(blur * 0.6 + distant));

    // Through the glass: its tint (the material colour's hue), less the
    // reflection the engine surface already has.
    const float3 base = objectData.baseColor.rgb;
    const float3 tint = lerp(1.0, base / max(max(base.r, max(base.g, base.b)), 0.05), 0.5);
    const float facing = saturate(dot(n, -ray));
    const float fresnel = 0.04 + 0.96 * pow(1.0 - facing, 5.0);
    const float3 through = color * tint * (params1.w * vision * (1.0 - fresnel));
    return ApplyObjectAtmosphereFog(float4(surface.rgb + through, surface.a), worldPos, objectIndex, pos.xy);
}
