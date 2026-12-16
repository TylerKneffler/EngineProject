// Part of Object.hlsl: included in order from there, not standalone.
// Trails and roads in the terrain's ground (Assets/Trails/TerrainTrails.h):
// their lookup, sidewalks and road paint. Replaces the engine's empty file.

// The ground overlay's part of a pixel on loaded terrain (GroundOverlayLayers).
struct GroundOverlayHit
{
    float share;        // 0..1 of the ground taken by the overlay's surface
    float3 farColor;    // that surface's colour where the macro map shows
    float paint;        // 0..1 paint over the finished ground
    float3 paintColour;
};

// Terrain trails (TerrainManager trails, TerrainTrails.h): polylines the
// scene's trail objects publish, packed by TerrainTrailNetwork::PackGpu into
// an RGBA32F texture in slot 3 (occlusionMap, unused by terrain): a bin grid
// of list starts, the list of segments within reach of each bin, and three
// texels per segment. The track is the distance to the nearest segment, so
// it is the same sharp line on every terrain level, near cell or far tile.
// Past the pixel footprint the soft edge widens and the strength falls by the
// same share, so a track narrower than a pixel stays a faint continuous line
// instead of breaking into spots. The footprint is measured across each
// segment (the pixel's ground derivatives on its normal): with the longest
// axis instead, a road running away from an eye-level camera was blurred
// across by the tens of metres a pixel spans along it and faded into the
// grass. CPU twin: TerrainTrailNetwork::Evaluate.
struct TerrainTrailHit
{
    float share;     // 0..1, strength included
    uint layer;      // paint layer the track shows
    uint crossable;  // layers it may run over (bit mask)
    float3 farColor; // its colour on far tiles
    uint segmentTexel; // the winning segment's first texel (TerrainTrailRoadPaint)
    float2 position;   // the sample point in the network's space
    float2 spread;     // pixel footprint across and along the winning segment, metres
    // Sidewalks (TerrainTrail::sidewalkLeft/Right): 0..1 past every roadbed,
    // and the layer they show.
    float sidewalk;
    uint sidewalkLayer;
};

float4 TerrainTrailTexel(uint index, uint width)
{
    return occlusionMap.Load(int3(int(index % width), int(index / width), 0));
}

// Metres from p to the triangle a, b, c (0 inside). CPU twin:
// TerrainTrails.cpp TriangleDistance.
float TerrainTrailTriangleDistance(float2 p, float2 a, float2 b, float2 c)
{
    const float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    const float s0 = (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
    const float s1 = (c.x - b.x) * (p.y - b.y) - (c.y - b.y) * (p.x - b.x);
    const float s2 = (a.x - c.x) * (p.y - c.y) - (a.y - c.y) * (p.x - c.x);
    const bool inside = area >= 0.0 ? (s0 >= 0.0 && s1 >= 0.0 && s2 >= 0.0) : (s0 <= 0.0 && s1 <= 0.0 && s2 <= 0.0);
    [branch] if (inside) return 0.0;
    const float2 ab = b - a, bc = c - b, ca = a - c;
    const float2 pa = p - a, pb = p - b, pc = p - c;
    const float dab = length(pa - ab * saturate(dot(pa, ab) / max(dot(ab, ab), 1e-8)));
    const float dbc = length(pb - bc * saturate(dot(pb, bc) / max(dot(bc, bc), 1e-8)));
    const float dca = length(pc - ca * saturate(dot(pc, ca) / max(dot(ca, ca), 1e-8)));
    return min(dab, min(dbc, dca));
}

// dx, dy: the pixel's ground derivatives (x, z), metres. Junction fills
// (core -1: TerrainTrails.h Segment::fill) are triangles of roadbed in
// junction corners; they lose ties to the roads (whose markings show) and
// carry no road record.
TerrainTrailHit TerrainTrailSample(ObjectData objectData, float3 worldPos, float2 dx, float2 dy)
{
    TerrainTrailHit hit;
    hit.share = 0.0; hit.layer = 0u; hit.crossable = 0u; hit.farColor = 0.0;
    hit.segmentTexel = 0u; hit.position = 0.0; hit.spread = 0.0;
    hit.sidewalk = 0.0; hit.sidewalkLayer = 0u;
    // Any roadbed's coverage (cores, junction fills): sidewalks end there.
    float bed = 0.0;
    const uint4 keys = objectData.terrainTrailKeys;
    [branch] if (keys.w == 0u) return hit;
    const float4 grid = objectData.terrainTrailGrid;
    const float2 position = worldPos.xz - objectData.terrainTrailOffset.xy;
    const int2 bin = int2(floor((position - grid.xy) * grid.z));
    const uint binsX = uint(grid.w);
    [branch] if (any(bin < 0) || uint(bin.x) >= binsX || uint(bin.y) >= keys.x) return hit;
    const uint binIndex = uint(bin.y) * binsX + uint(bin.x);
    const float4 starts = TerrainTrailTexel(binIndex >> 2u, keys.w);
    const uint lane = binIndex & 3u;
    const uint first = uint(starts[lane]);
    const uint last = lane < 3u ? uint(starts[lane + 1u])
        : uint(TerrainTrailTexel((binIndex >> 2u) + 1u, keys.w).x);
    float bestRank = 0.0, bestTrack = 0.0, bestMetres = 1e30;
    [loop] for (uint entry = first; entry < min(last, first + 48u); ++entry)
    {
        const uint segment = uint(TerrainTrailTexel(keys.y + (entry >> 2u), keys.w)[entry & 3u]);
        const uint texel = keys.z + segment * 4u;
        const float4 ends = TerrainTrailTexel(texel, keys.w);
        const float4 shape = TerrainTrailTexel(texel + 1u, keys.w);
        const float2 ab = ends.zw - ends.xy;
        const float2 along = ab * rsqrt(max(dot(ab, ab), 1e-8));
        const float2 across = float2(-along.y, along.x);
        float metres, spread, track, fade = 1.0;
        [branch] if (shape.x < 0.0)
        {
            // The triangle less the curb arc's circle (centre in the last
            // texel's zw, radius to b). CPU twin: TerrainTrails.cpp FillDistance.
            const float4 last = TerrainTrailTexel(texel + 3u, keys.w);
            const float2 c = float2(TerrainTrailTexel(texel + 2u, keys.w).w, last.x);
            const float d = max(max(TerrainTrailTriangleDistance(position, ends.xy, ends.zw, c),
                length(ends.zw - last.zw) - length(position - last.zw)), 0.0);
            spread = min(max(length(dx), length(dy)), 16.0);
            [branch] if (d >= shape.y + 0.5 * spread) continue;
            bed = max(bed, 1.0 - smoothstep(-0.5 * spread, 0.5 * spread, d));
            track = 1.0 - smoothstep(-0.5 * spread, shape.y + 0.5 * spread, d);
            metres = 1e3 + d;
        }
        else
        {
            const float t = saturate(dot(position - ends.xy, ab) / max(dot(ab, ab), 1e-8));
            metres = length(position - (ends.xy + ab * t));
            spread = min(max(abs(dot(dx, across)), abs(dot(dy, across))), 16.0);
            const float core = shape.x, edge = shape.y;
            // Sidewalks past the core on either side (widths in centimetres,
            // left * 4096 + right; the layer + 1 above bit 12 of shape.w).
            const uint sidewalkPlus = uint(shape.w) >> 12u;
            float reach = edge;
            [branch] if (sidewalkPlus != 0u)
            {
                const uint widths = uint(TerrainTrailTexel(texel + 2u, keys.w).w);
                // + right of the segment's direction (TerrainTrails.cpp Across).
                const float2 v = position - ends.xy;
                const bool right = along.y * v.x - along.x * v.y >= 0.0;
                const float width = float(right ? (widths & 4095u) : (widths >> 12u)) * 0.01;
                const float outer = core + width;
                reach = max(edge, outer);
                [branch] if (width > 0.0 && metres < outer + 0.5 * spread)
                {
                    const float s = smoothstep(core - 0.5 * spread, core + 0.5 * spread, metres) *
                        (1.0 - smoothstep(outer - 0.5 * spread, outer + 0.5 * spread, metres));
                    [branch] if (s > hit.sidewalk)
                    {
                        hit.sidewalk = s;
                        hit.sidewalkLayer = sidewalkPlus - 1u;
                    }
                }
            }
            [branch] if (metres >= reach + 0.5 * spread) continue;
            bed = max(bed, 1.0 - smoothstep(core - 0.5 * spread, core + 0.5 * spread, metres));
            track = 1.0 - smoothstep(core - 0.5 * spread, edge + 0.5 * spread, metres);
            fade = (core + edge) / (core + edge + spread);
        }
        // The winner as the CPU twin picks it: by share without the footprint
        // fade, ties (inside the cores of neighbouring segments) to the
        // nearest segment. With the fade, measured across each segment's own
        // direction, the segments of a bending road never tied: past a bend
        // the segment that ends there could win, its road space clamped to
        // its end inside the junction's clear zone, and crosswalk bars and
        // lane lines vanished in patches that moved with the view
        // (city, 2026-12-02). The tolerance covers the core's soft edge,
        // which each segment widens by its own footprint.
        const float rank = track * shape.z;
        const float tie = 1e-4;
        [branch] if (track > 0.0 && (rank > bestRank + tie || (rank >= bestRank - tie &&
            (track > bestTrack + tie || (track >= bestTrack - tie && metres < bestMetres)))))
        {
            bestRank = rank;
            bestTrack = track;
            bestMetres = metres;
            hit.share = rank * fade;
            const uint packed = uint(shape.w);
            hit.layer = (packed >> 6u) & 63u;
            hit.crossable = packed & 63u;
            hit.farColor = TerrainTrailTexel(texel + 2u, keys.w).rgb;
            hit.segmentTexel = texel;
            hit.spread = float2(spread, min(max(abs(dot(dx, along)), abs(dot(dy, along))), 16.0));
        }
    }
    hit.position = position;
    hit.sidewalk *= 1.0 - bed;
    return hit;
}

// Road paint (TerrainTrails.h TerrainRoadSurface; CPU twin TerrainRoadPaint,
// keep in step): a road's markings in road space, across (+ right, looking
// along the road) and along it from its first point. Lane lines morph from
// their start to their end offsets and stop short of junction stations,
// where crosswalk bars (along the road, repeated across it) lie past the
// other road's curb and a stop line crosses the approaching lanes. Bands
// thinner than a pixel widen and fade by the same share (no shimmer, no
// vanishing lines far away); wear removes paint in value-noise patches.
float RoadBand(float distance, float halfWidth, float footprint)
{
    const float spread = max(footprint, 1e-4);
    const float effective = max(halfWidth, 0.5 * spread);
    return saturate((effective - abs(distance)) / spread + 0.5) * (halfWidth / max(effective, 1e-5));
}

// Coverage of the bands [0, on] repeating every period.
float RoadPeriodic(float position, float period, float on, float footprint)
{
    float d = position - floor(position / period) * period - 0.5 * on;
    if (d > 0.5 * period) d -= period;
    return RoadBand(d, 0.5 * on, footprint);
}

// Metres from p to the segment a, b.
float RoadSegmentDistance(float2 p, float2 a, float2 b)
{
    const float2 ab = b - a;
    return length(p - (a + ab * saturate(dot(p - a, ab) / max(dot(ab, ab), 1e-8))));
}

// A gore (TerrainTrails.h TerrainRoadSurface::gores; CPU twin
// TerrainGorePaint): in a junction fill's triangle meet, a, b, border lines
// inside both road edges and chevrons at 45 degrees to the bisector, pointing
// at meet. gore: chevron spacing, chevron width, border line width.
float TerrainGorePaint(float2 p, float2 meet, float2 a, float2 b, float4 gore, float footprint)
{
    const float2 toA = a - meet, toB = b - meet;
    const float lengthA = length(toA), lengthB = length(toB);
    [branch] if (lengthA < 1e-4 || lengthB < 1e-4) return 0.0;
    const float lineWidth = max(gore.z, 0.0);
    const float border = max(RoadBand(RoadSegmentDistance(p, meet, a) - 0.5 * lineWidth, 0.5 * lineWidth, footprint),
        RoadBand(RoadSegmentDistance(p, meet, b) - 0.5 * lineWidth, 0.5 * lineWidth, footprint));
    const float2 bisector = normalize(toA / lengthA + toB / lengthB);
    const float2 v = p - meet;
    const float x = dot(v, bisector), y = bisector.x * v.y - bisector.y * v.x;
    const float period = max(gore.x, 0.5);
    // Stripes cross q at 45 degrees: the footprint along q is ~1.4 times wider.
    const float chevrons = RoadPeriodic(x - abs(y), period, clamp(gore.y, 0.0, period), 1.4142 * footprint);
    return max(border, chevrons);
}

// A road's paint at road-space (along, across): record, its texel; stations,
// the junction stations' texels around it (0: none); footprint, the pixel's
// across and along the road, metres; wearPosition, where the wear noise is
// read. Used by the terrain (TerrainTrailRoadPaint) and by meshes with
// Material::groundOverlayPaint (bridge decks). The trails texture is in slot 3.
float TerrainRoadPaintAt(uint width, uint record, float along, float across, float2 stations, float2 footprint,
    float2 wearPosition, float share, out float3 colour)
{
    const float acrossFootprint = footprint.x, alongFootprint = footprint.y;
    colour = float3(0.62, 0.62, 0.6);
    const float4 r0 = TerrainTrailTexel(record, width);       // length, lines, wear, flags
    const float4 r1 = TerrainTrailTexel(record + 1u, width);  // half-widths, crosswalk offset, depth
    const float4 r2 = TerrainTrailTexel(record + 2u, width);  // bar width, spacing, stop gap, stop width
    const float4 forward = TerrainTrailTexel(record + 3u, width);
    const float4 backward = TerrainTrailTexel(record + 4u, width);
    const float4 r5 = TerrainTrailTexel(record + 5u, width);  // dash, gap, stall stretches, stall line width
    const uint flags = uint(r0.w);
    const float u = saturate(along / max(r0.x, 1e-3));
    const float halfWidth = lerp(r1.x, r1.y, u);
    const float inside = RoadBand(across, halfWidth, acrossFootprint);
    [branch] if (inside <= 0.0) return 0.0;

    float paint = 0.0, clearOfLines = 0.0;
    [unroll] for (uint k = 0u; k < 2u; ++k)
    {
        const uint stationTexel = uint(k == 0u ? stations.x : stations.y);
        [branch] if (stationTexel == 0u) continue;
        const float4 station = TerrainTrailTexel(stationTexel, width);
        const float d = along - station.x;
        const float distance = abs(d);
        // Inside the junction no lane lines, on either side: a side without
        // a crosswalk or stop line used to keep its lines, which ran on
        // through the junction (city, 2026-12-01).
        if (distance < station.y) { clearOfLines = 1.0; continue; }
        if ((uint(station.z) & (d < 0.0 ? 1u : 2u)) == 0u) continue;
        const float crosswalk0 = station.y + r1.z, crosswalk1 = crosswalk0 + r1.w;
        const float stop0 = crosswalk1 + r2.z, stop1 = stop0 + r2.w;
        if (distance >= stop1 + alongFootprint) continue;
        if (distance < stop1) clearOfLines = 1.0;
        [branch] if ((flags & 1u) != 0u)
        {
            const float margin = 0.3;
            const float bars = RoadBand(distance - 0.5 * (crosswalk0 + crosswalk1), 0.5 * r1.w, alongFootprint) *
                RoadPeriodic(across + halfWidth - margin - 0.5 * (r2.y - r2.x), r2.y, r2.x, acrossFootprint) *
                RoadBand(across, halfWidth - margin, acrossFootprint);
            paint = max(paint, bars);
        }
        [branch] if ((flags & 2u) != 0u)
        {
            const float4 spans = d < 0.0 ? forward : backward;
            const float2 span = lerp(spans.xy, spans.zw, u);
            [branch] if (span.x <= span.y)
                paint = max(paint, RoadBand(distance - 0.5 * (stop0 + stop1), 0.5 * r2.w, alongFootprint) *
                    RoadBand(across - 0.5 * (span.x + span.y), 0.5 * (span.y - span.x), acrossFootprint));
        }
    }
    [branch] if (clearOfLines < 1.0)
    {
        const uint lines = min(uint(r0.y), 16u);
        [loop] for (uint i = 0u; i < lines; ++i)
        {
            const float4 marking = TerrainTrailTexel(record + 8u + i, width);
            float coverage = RoadBand(across - lerp(marking.x, marking.y, u), 0.5 * marking.z, acrossFootprint);
            const uint kind = uint(marking.w);
            [branch] if ((kind & 1u) != 0u && coverage > 0.0)
                coverage *= RoadPeriodic(along, max(r5.x + r5.y, 0.01), r5.x, alongFootprint);
            [branch] if (coverage > paint)
            {
                paint = coverage;
                colour = (kind & 2u) != 0u ? float3(0.6, 0.42, 0.06) : float3(0.62, 0.62, 0.6);
            }
        }
        // Parking stalls: a line along the parking lane's traffic edge, a
        // tick across it at every stall's end (white).
        const uint stallCount = min(uint(r5.z), 16u);
        [branch] if (stallCount > 0u)
        {
            const float4 r6 = TerrainTrailTexel(record + 6u, width);   // parking widths: left0, right0, left1, right1
            const float2 parking = lerp(r6.xy, r6.zw, u);
            const float half = 0.5 * r5.w;
            float stallPaint = 0.0;
            [loop] for (uint j = 0u; j < stallCount; ++j)
            {
                const float4 stalls = TerrainTrailTexel(record + 8u + uint(r0.y) + j, width);   // from, to, side, length
                [branch] if (along < stalls.x - half - alongFootprint || along > stalls.y + half + alongFootprint) continue;
                const float alongBand = RoadBand(along - 0.5 * (stalls.x + stalls.y), 0.5 * (stalls.y - stalls.x) + half,
                    alongFootprint);
                const float ticks = max(RoadPeriodic(along - stalls.x + half, max(stalls.w, 1.0), 2.0 * half, alongFootprint),
                    RoadBand(along - stalls.y, half, alongFootprint));
                [unroll] for (int k = 0; k < 2; ++k)
                {
                    const float side = k == 0 ? -1.0 : 1.0;
                    [branch] if (stalls.z != 0.0 && stalls.z != side) continue;
                    const float lane = k == 0 ? parking.x : parking.y;
                    [branch] if (lane < 0.5) continue;
                    const float fromCurb = halfWidth - across * side;
                    const float edge = RoadBand(fromCurb - lane, half, acrossFootprint);
                    const float tick = RoadBand(fromCurb - 0.5 * lane, 0.5 * lane, acrossFootprint) * ticks;
                    stallPaint = max(stallPaint, max(edge, tick) * alongBand);
                }
            }
            [branch] if (stallPaint > paint)
            {
                paint = stallPaint;
                colour = float3(0.62, 0.62, 0.6);
            }
        }
    }
    [branch] if (r0.z > 0.0 && paint > 0.0)
    {
        const float worn = CanopyValueNoise(wearPosition * 1.3) * 0.6 + CanopyValueNoise(wearPosition * 5.1 + 17.3) * 0.4;
        paint *= smoothstep(r0.z - 0.1, r0.z + 0.1, worn);
    }
    return paint * inside * share;
}

// Bands across the road filter by the footprint across it, bands along it
// (dashes, crosswalk depth, stop lines) by the footprint along it.
float TerrainTrailRoadPaint(ObjectData objectData, TerrainTrailHit hit, out float3 colour)
{
    const float acrossFootprint = hit.spread.x, alongFootprint = hit.spread.y;
    colour = float3(0.62, 0.62, 0.6);
    [branch] if (hit.segmentTexel == 0u || hit.share <= 0.0) return 0.0;
    const uint width = objectData.terrainTrailKeys.w;
    const float4 extra = TerrainTrailTexel(hit.segmentTexel + 3u, width);
    const uint record = uint(extra.y);
    [branch] if (record == 0u) return 0.0;
    const float4 ends = TerrainTrailTexel(hit.segmentTexel, width);
    // A gore fill (core -1, its road's record): the triangle meet (a), b, c.
    [branch] if (TerrainTrailTexel(hit.segmentTexel + 1u, width).x < 0.0)
    {
        const float2 c = float2(TerrainTrailTexel(hit.segmentTexel + 2u, width).w, extra.x);
        const float4 g0 = TerrainTrailTexel(record, width);
        const float4 gore = TerrainTrailTexel(record + 7u, width);
        float gorePaint = TerrainGorePaint(hit.position, ends.xy, ends.zw, c, gore, max(acrossFootprint, alongFootprint));
        [branch] if (g0.z > 0.0 && gorePaint > 0.0)
        {
            const float worn = CanopyValueNoise(hit.position * 1.3) * 0.6 + CanopyValueNoise(hit.position * 5.1 + 17.3) * 0.4;
            gorePaint *= smoothstep(g0.z - 0.1, g0.z + 0.1, worn);
        }
        return gorePaint * hit.share;
    }
    const float2 ab = ends.zw - ends.xy;
    const float segmentLength = max(length(ab), 1e-5);
    const float2 direction = ab / segmentLength;
    const float2 offset = hit.position - ends.xy;
    const float along = extra.x + clamp(dot(offset, direction), 0.0, segmentLength);
    const float across = direction.y * offset.x - direction.x * offset.y;
    return TerrainRoadPaintAt(width, record, along, across, extra.zw, hit.spread, hit.position, hit.share, colour);
}

// Distant tiles. They carry no paint: steep ground (where the near paint
// turns to rock) keeps the track off.
void GroundOverlayFar(ObjectData objectData, float3 worldPos, float3 surfaceNormal, inout float3 colour)
{
    const float3 trailDx = ddx(worldPos), trailDy = ddy(worldPos);
    const TerrainTrailHit trail = TerrainTrailSample(objectData, worldPos, trailDx.xz, trailDy.xz);
    const float share = trail.share * smoothstep(0.62, 0.78, surfaceNormal.y);
    colour = lerp(colour, trail.farColor * objectData.baseColor.rgb, share);
    // Sidewalks: their layer's measured colour.
    // (Tiles without the layers' colours leave the ground as it is.)
    [branch] if (trail.sidewalk > 0.0 && trail.sidewalkLayer < 6u &&
        dot(objectData.terrainMacroColors[trail.sidewalkLayer].rgb, 1.0) > 0.0)
        colour = lerp(colour, objectData.terrainMacroColors[trail.sidewalkLayer].rgb *
            objectData.baseColor.rgb, trail.sidewalk * smoothstep(0.62, 0.78, surfaceNormal.y));
    // Road markings (TerrainTrailRoadPaint) as on the loaded cells:
    // antialiased over the pixel footprint, so lines thin and fade
    // with distance while crosswalks and wide bands stay (far tiles
    // drew the bare roadbed past the loaded cells' edge).
    float3 paintColour;
    const float paint = TerrainTrailRoadPaint(objectData, trail, paintColour) *
        smoothstep(0.62, 0.78, surfaceNormal.y);
    [branch] if (paint > 0.0)
        colour = lerp(colour, paintColour * objectData.baseColor.rgb, saturate(paint));
}

// Loaded cells: the trail's layer takes over where the track runs, on the
// layers it may cross (not rock, snow or shore), as the CPU paint did at the
// vertices.
GroundOverlayHit GroundOverlayLayers(ObjectData objectData, float3 worldPos, float2 dx, float2 dy,
    inout float weights[6])
{
    GroundOverlayHit hit;
    hit.paintColour = 0.0;
    const TerrainTrailHit trail = TerrainTrailSample(objectData, worldPos, dx, dy);
    float crossable = 0.0, total = 0.0;
    [unroll] for (uint i = 0u; i < 6u; ++i)
    {
        total += weights[i];
        if (trail.crossable & (1u << i)) crossable += weights[i];
    }
    hit.share = total > 0.00001 ? trail.share * (crossable / total) : 0.0;
    hit.farColor = trail.farColor;
    // Road markings (TerrainTrailRoadPaint), over the crossable ground.
    hit.paint = TerrainTrailRoadPaint(objectData, trail, hit.paintColour) *
        (total > 0.00001 ? crossable / total : 0.0);
    [branch] if (hit.share > 0.0)
    {
        [unroll] for (uint j = 0u; j < 6u; ++j)
            weights[j] = weights[j] * (1.0 - hit.share) + (j == trail.layer ? hit.share * total : 0.0);
    }
    // Sidewalks past the curb (a road's W lanes) over the crossable ground,
    // after the roadbed: its soft edge stops at the curb on a side with a
    // sidewalk.
    const float sidewalkShare = total > 0.00001 ? trail.sidewalk * (crossable / total) : 0.0;
    [branch] if (sidewalkShare > 0.0)
    {
        [unroll] for (uint k = 0u; k < 6u; ++k)
            weights[k] = weights[k] * (1.0 - sidewalkShare) +
                (k == trail.sidewalkLayer ? sidewalkShare * total : 0.0);
    }
    return hit;
}

// Meshes (bridge decks' and tunnels' roadbeds): the road's paint at the
// mesh's road-space UV (metres along the road, across it) for the record in
// uv1.x (TerrainTrailNetwork::RecordTexels).
void GroundOverlayMesh(ObjectData objectData, float3 worldPos, float2 uv, float2 uv1, float2 uvDx, float2 uvDy,
    inout float3 colour)
{
    const float2 footprint = min(float2(max(abs(uvDx.y), abs(uvDy.y)), max(abs(uvDx.x), abs(uvDy.x))), 16.0);
    float3 paintColour;
    const float paint = TerrainRoadPaintAt(objectData.terrainTrailKeys.w, uint(uv1.x + 0.5), uv.x, uv.y,
        float2(0.0, 0.0), footprint, worldPos.xz, 1.0, paintColour);
    colour = lerp(colour, paintColour, saturate(paint));
}
