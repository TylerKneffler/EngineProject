#include "Core/Components/Terrain/Roads/TerrainTrails.h"

#include "Core/Components/Terrain/Roads/RoadCurbs.h"

#include <algorithm>
#include <limits>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

// CPU twin of Object.hlsl TerrainTrailSample and TerrainRoadPaint (without
// the pixel footprint): keep them in step.
namespace Engine::Components
{
namespace
{
float SmoothStep(float a, float b, float x)
{
    const float t = std::clamp((x - a) / (b - a), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

float SegmentParameter(glm::vec2 p, glm::vec2 a, glm::vec2 b)
{
    const glm::vec2 ab = b - a;
    const float lengthSquared = glm::dot(ab, ab);
    return lengthSquared > 0.f ? std::clamp(glm::dot(p - a, ab) / lengthSquared, 0.f, 1.f) : 0.f;
}

float SegmentDistance(glm::vec2 p, glm::vec2 a, glm::vec2 b)
{
    return glm::length(p - (a + (b - a) * SegmentParameter(p, a, b)));
}

// Metres from p to the triangle a, b, c (0 inside). Object.hlsl
// TerrainTrailTriangleDistance is its twin.
float TriangleDistance(glm::vec2 p, glm::vec2 a, glm::vec2 b, glm::vec2 c)
{
    const auto cross = [](glm::vec2 u, glm::vec2 v) { return u.x * v.y - u.y * v.x; };
    const float area = cross(b - a, c - a);
    const float s0 = cross(b - a, p - a), s1 = cross(c - b, p - b), s2 = cross(a - c, p - c);
    const bool inside = area >= 0.f ? (s0 >= 0.f && s1 >= 0.f && s2 >= 0.f) : (s0 <= 0.f && s1 <= 0.f && s2 <= 0.f);
    if (inside) return 0.f;
    return std::min({SegmentDistance(p, a, b), SegmentDistance(p, b, c), SegmentDistance(p, c, a)});
}

// A junction fill: the triangle less the arc's circle (b lies on it).
// Object.hlsl TerrainTrailFillDistance is its twin.
float FillDistance(glm::vec2 p, const TerrainTrailNetwork::Segment& segment)
{
    const float radius = glm::length(segment.b - segment.centre);
    return std::max(TriangleDistance(p, segment.a, segment.b, segment.c), radius - glm::length(p - segment.centre));
}

float SegmentReachDistance(glm::vec2 p, const TerrainTrailNetwork::Segment& segment)
{
    return segment.fill ? TriangleDistance(p, segment.a, segment.b, segment.c) : SegmentDistance(p, segment.a, segment.b);
}

// + to the right of a, b's direction (seen from above: x east, z north).
float Across(glm::vec2 p, glm::vec2 a, glm::vec2 b)
{
    const glm::vec2 ab = b - a;
    const float length = glm::length(ab);
    if (length <= 0.f) return 0.f;
    const glm::vec2 d = ab / length, v = p - a;
    return d.y * v.x - d.x * v.y;
}

void Mix(uint64_t& hash, const void* data, size_t size)
{
    for (size_t i = 0; i < size; ++i)
        hash = (hash ^ static_cast<const uint8_t*>(data)[i]) * 1099511628211ull;
}

float EdgeOf(const TerrainTrail& trail) { return std::max(trail.edge, trail.core + .01f); }

float RoadHalfWidth(const TerrainRoadSurface& road, float along, float length)
{
    const float u = length > 0.f ? std::clamp(along / length, 0.f, 1.f) : 0.f;
    return glm::mix(road.halfWidth0, road.halfWidth1, u);
}

// Reach of a station along its road: clearance, crosswalk, gap, stop line.
float StationReach(const TerrainRoadSurface& road, float clear)
{
    return clear + road.crosswalkOffset + road.crosswalkDepth + road.stopGap + road.stopWidth + 1.f;
}
}

float TerrainRoadPaint(const TerrainRoadSurface& road, float length, float across, float along,
    const TerrainTrailNetwork::Station* stationA, const TerrainTrailNetwork::Station* stationB, int& colour)
{
    colour = 0;
    const float u = length > 0.f ? std::clamp(along / length, 0.f, 1.f) : 0.f;
    const float halfWidth = glm::mix(road.halfWidth0, road.halfWidth1, u);
    if (std::abs(across) > halfWidth) return 0.f;
    bool clearOfLines = false;
    for (const auto* station : {stationA, stationB})
    {
        if (!station) continue;
        const float d = along - station->s;
        const float distance = std::abs(d);
        // No lane lines inside the junction, whichever sides are marked.
        if (distance < station->clear) { clearOfLines = true; continue; }
        if (!(station->sides & (d < 0.f ? 1u : 2u))) continue;
        const float crosswalk0 = station->clear + road.crosswalkOffset;
        const float crosswalk1 = crosswalk0 + road.crosswalkDepth;
        const float stop0 = crosswalk1 + road.stopGap, stop1 = stop0 + road.stopWidth;
        if (distance >= stop1) continue;
        clearOfLines = true;
        if (distance < station->clear) continue;
        if (road.crosswalks && distance >= crosswalk0 && distance <= crosswalk1)
        {
            // Bars along the road, repeated across it from the left curb.
            const float margin = .3f;
            if (std::abs(across) <= halfWidth - margin)
            {
                const float x = across + halfWidth - margin;
                const float phase = x - std::floor(x / road.barSpacing) * road.barSpacing;
                if (std::abs(phase - road.barSpacing * .5f) <= road.barWidth * .5f) return 1.f;
            }
        }
        if (road.stopLines && distance >= stop0 && distance <= stop1)
        {
            // The lanes approaching the station: forward ones before it,
            // backward ones after it.
            const glm::vec2 span = d < 0.f ? glm::mix(road.forward0, road.forward1, u)
                                           : glm::mix(road.backward0, road.backward1, u);
            if (span.x <= span.y && across >= span.x && across <= span.y) return 1.f;
        }
    }
    if (clearOfLines) return 0.f;
    // Parking stalls: a line along the parking lane's traffic edge, a tick
    // across it at every stall's end.
    if (!road.stalls.empty())
    {
        const glm::vec2 parking = glm::mix(road.parking0, road.parking1, u);
        const float half = road.stallLineWidth * .5f;
        for (const auto& stalls : road.stalls)
        {
            const float to = stalls.to < 0.f ? length : stalls.to;
            if (along < stalls.from - half || along > to + half) continue;
            for (const int side : {-1, 1})
            {
                if (stalls.side != 0 && stalls.side != side) continue;
                const float lane = side < 0 ? parking.x : parking.y;
                if (lane < .5f) continue;
                // Across from the curb inward.
                const float fromCurb = halfWidth - across * float(side);
                if (fromCurb < 0.f || fromCurb > lane + half) continue;
                if (std::abs(fromCurb - lane) <= half) return 1.f;
                const float period = std::max(stalls.length, 1.f);
                const float x = along - stalls.from + half;
                if (x - std::floor(x / period) * period <= 2.f * half || std::abs(along - to) <= half) return 1.f;
            }
        }
    }
    for (const auto& line : road.lines)
    {
        const float offset = glm::mix(line.offset0, line.offset1, u);
        if (std::abs(across - offset) > line.width * .5f) continue;
        if (line.dashed)
        {
            const float period = std::max(road.dash + road.gap, .01f);
            const float phase = along - std::floor(along / period) * period;
            if (phase > road.dash) continue;
        }
        colour = line.yellow ? 1 : 0;
        return 1.f;
    }
    return 0.f;
}

float TerrainGorePaint(const TerrainRoadSurface& road, glm::vec2 meet, glm::vec2 a, glm::vec2 b, glm::vec2 p)
{
    const glm::vec2 toA = a - meet, toB = b - meet;
    const float lengthA = glm::length(toA), lengthB = glm::length(toB);
    if (lengthA < 1.e-4f || lengthB < 1.e-4f) return 0.f;
    // Border lines inside both road edges (meet to a, meet to b).
    const float line = std::max(road.goreLineWidth, 0.f);
    if (SegmentDistance(p, meet, a) <= line || SegmentDistance(p, meet, b) <= line) return 1.f;
    // Chevrons: stripes at 45 degrees to the wedge's bisector, their points
    // toward the meeting point (into the junction).
    const glm::vec2 bisector = glm::normalize(toA / lengthA + toB / lengthB);
    const glm::vec2 v = p - meet;
    const float x = glm::dot(v, bisector), y = bisector.x * v.y - bisector.y * v.x;
    const float period = std::max(road.chevronSpacing, .5f);
    const float q = x - std::abs(y);
    const float phase = q - std::floor(q / period) * period;
    return phase <= std::clamp(road.chevronWidth, 0.f, period) ? 1.f : 0.f;
}

void TerrainTrailNetwork::DeriveCutCrossings(std::vector<TerrainTrail>& trails,
    const std::function<std::optional<float>(float x, float z)>& groundAt, const CutCrossing& settings)
{
    using Span = TerrainTrail::DeckSpan;
    const auto lengthOf = [](const TerrainTrail& trail) {
        float length = 0.f;
        for (size_t i = 1; i < trail.points.size(); ++i) length += glm::length(trail.points[i] - trail.points[i - 1]);
        return length;
    };
    // The open cuts: pieces (a, b, s at a, s at b) of each cut road outside its roofs.
    struct Piece { uint32_t trail; glm::vec2 a, b; float sa, sb, reach; };
    std::vector<Piece> pieces;
    for (uint32_t index = 0; index < trails.size(); ++index)
    {
        const auto& trail = trails[index];
        if (trail.tunnels.empty() || !trail.road || trail.heights.size() != trail.points.size()) continue;
        const float reach = std::max(trail.road->halfWidth0, trail.road->halfWidth1) + std::max(settings.wallReach, 0.f);
        for (const Span& tunnel : trail.tunnels)
        {
            std::vector<Span> roofs;
            for (const Span& roof : trail.tunnelRoofs)
                if (roof.to > tunnel.from && roof.from < tunnel.to) roofs.push_back(roof);
            if (roofs.empty() && !trail.roofsGiven) continue;   // authored: roofed all through
            std::sort(roofs.begin(), roofs.end(), [](const Span& x, const Span& y) { return x.from < y.from; });
            std::vector<Span> open;
            float cursor = tunnel.from;
            for (const Span& roof : roofs)
            {
                if (roof.from > cursor) open.push_back({cursor, std::min(roof.from, tunnel.to)});
                cursor = std::max(cursor, roof.to);
            }
            if (tunnel.to > cursor) open.push_back({cursor, tunnel.to});
            for (const Span& part : open)
            {
                float arc = 0.f;
                for (size_t i = 1; i < trail.points.size(); ++i)
                {
                    const float length = glm::length(trail.points[i] - trail.points[i - 1]);
                    const float a = std::max(part.from, arc), b = std::min(part.to, arc + length);
                    if (b > a && length > 0.f)
                        pieces.push_back({index, glm::mix(trail.points[i - 1], trail.points[i], (a - arc) / length),
                            glm::mix(trail.points[i - 1], trail.points[i], (b - arc) / length), a, b, reach});
                    arc += length;
                }
            }
        }
    }
    if (pieces.empty() || !groundAt) return;
    // Every cut's bounds (with its reach): roads nowhere near one are skipped at once.
    glm::vec2 low(std::numeric_limits<float>::max()), high(std::numeric_limits<float>::lowest());
    for (const Piece& piece : pieces)
    {
        low = glm::min(low, glm::min(piece.a, piece.b) - glm::vec2(piece.reach));
        high = glm::max(high, glm::max(piece.a, piece.b) + glm::vec2(piece.reach));
    }
    for (uint32_t index = 0; index < trails.size(); ++index)
    {
        auto& trail = trails[index];
        if (!trail.road || !trail.tunnels.empty() || trail.points.empty()) continue;
        glm::vec2 tLow(trail.points.front()), tHigh(trail.points.front());
        for (const auto& p : trail.points) { tLow = glm::min(tLow, p); tHigh = glm::max(tHigh, p); }
        if (tHigh.x < low.x || tLow.x > high.x || tHigh.y < low.y || tLow.y > high.y) continue;
        std::vector<Span> decks, gaps;
        float arc = 0.f;
        for (size_t i = 1; i < trail.points.size(); ++i)
        {
            const glm::vec2 p = trail.points[i - 1], d1 = trail.points[i] - trail.points[i - 1];
            const float length = glm::length(d1);
            const glm::vec2 sLow = glm::min(p, trail.points[i]), sHigh = glm::max(p, trail.points[i]);
            for (const Piece& piece : pieces)
            {
                if (piece.trail == index || length < 1.e-6f) continue;
                if (sHigh.x < std::min(piece.a.x, piece.b.x) || sLow.x > std::max(piece.a.x, piece.b.x) ||
                    sHigh.y < std::min(piece.a.y, piece.b.y) || sLow.y > std::max(piece.a.y, piece.b.y)) continue;
                const glm::vec2 d2 = piece.b - piece.a;
                const float den = d1.x * d2.y - d1.y * d2.x;
                if (std::abs(den) < 1.e-9f) continue;
                const float t = ((piece.a.x - p.x) * d2.y - (piece.a.y - p.y) * d2.x) / den;
                const float u = ((piece.a.x - p.x) * d1.y - (piece.a.y - p.y) * d1.x) / den;
                if (t < 0.f || t > 1.f || u < 0.f || u > 1.f) continue;
                const float at = arc + t * length;
                if (trail.OffGround(at)) continue;   // its own deck or gap already
                const float sin = std::abs(den) / std::max(length * glm::length(d2), 1.e-9f);
                const float half = piece.reach / std::max(sin, .2f) + 1.f;
                // How deep the cut is under this road: the ground at the crossing over the cut road's bed.
                const glm::vec2 q = p + d1 * t;
                const auto ground = groundAt(q.x, q.y);
                const float cutY = trails[piece.trail].HeightAt(glm::mix(piece.sa, piece.sb, u));
                const float depth = ground && std::isfinite(cutY) ? *ground - cutY : 0.f;
                // A road keeping heights of its own (its own decks) is not re-levelled: a gap.
                const bool bridge = depth >= settings.headroom + settings.slab && trail.heights.empty();
                (bridge ? decks : gaps).push_back({at - half, at + half});
            }
            arc += length;
        }
        if (decks.empty() && gaps.empty()) continue;
        const float total = lengthOf(trail);
        // Clamped to the road, overlapping ones as one (a crossing where two pieces of a cut meet
        // is found by both).
        const auto tidy = [&](std::vector<Span>& spans) {
            for (Span& span : spans) { span.from = std::max(span.from, 0.f); span.to = std::min(span.to, total); }
            std::sort(spans.begin(), spans.end(), [](const Span& x, const Span& y) { return x.from < y.from; });
            std::vector<Span> merged;
            for (const Span& span : spans)
                if (!merged.empty() && span.from <= merged.back().to) merged.back().to = std::max(merged.back().to, span.to);
                else merged.push_back(span);
            spans = std::move(merged);
        };
        tidy(decks);
        tidy(gaps);
        // A gap where a deck also is: the deck (the cut under it is deep there).
        gaps.erase(std::remove_if(gaps.begin(), gaps.end(), [&](const Span& gap) {
            return std::any_of(decks.begin(), decks.end(), [&](const Span& deck) {
                return gap.from < deck.to && gap.to > deck.from; }); }), gaps.end());
        trail.gaps.insert(trail.gaps.end(), gaps.begin(), gaps.end());
        if (decks.empty()) continue;
        // The road's heights: the ground at its points (it keeps them only on its decks),
        // with points at each deck's ends, the deck level between them.
        std::vector<float> cuts;
        for (const Span& deck : decks) { cuts.push_back(deck.from); cuts.push_back(deck.to); }
        std::sort(cuts.begin(), cuts.end());
        std::vector<glm::vec2> points;
        std::vector<float> along;
        float s = 0.f;
        size_t next = 0;
        points.push_back(trail.points.front());
        along.push_back(0.f);
        for (size_t i = 1; i < trail.points.size(); ++i)
        {
            const float length = glm::length(trail.points[i] - trail.points[i - 1]);
            while (next < cuts.size() && cuts[next] < s + length - .05f)
            {
                if (cuts[next] > s + .05f)
                {
                    points.push_back(glm::mix(trail.points[i - 1], trail.points[i], (cuts[next] - s) / length));
                    along.push_back(cuts[next]);
                }
                ++next;
            }
            s += length;
            points.push_back(trail.points[i]);
            along.push_back(s);
        }
        std::vector<float> heights(points.size(), 0.f);
        for (size_t k = 0; k < points.size(); ++k)
            heights[k] = groundAt(points[k].x, points[k].y).value_or(0.f);
        for (const Span& deck : decks)
        {
            float ya = 0.f, yb = 0.f;
            for (size_t k = 0; k < points.size(); ++k)
            {
                if (std::abs(along[k] - deck.from) < .06f) ya = heights[k];
                if (std::abs(along[k] - deck.to) < .06f) yb = heights[k];
            }
            for (size_t k = 0; k < points.size(); ++k)
                if (along[k] > deck.from + .05f && along[k] < deck.to - .05f)
                    heights[k] = glm::mix(ya, yb, (along[k] - deck.from) / std::max(deck.to - deck.from, 1.e-3f));
        }
        trail.points = std::move(points);
        trail.heights = std::move(heights);
        trail.decks.insert(trail.decks.end(), decks.begin(), decks.end());
    }
}

std::shared_ptr<const TerrainTrailNetwork> TerrainTrailNetwork::Build(std::vector<TerrainTrail> trails,
    float junctionRadius)
{
    auto network = std::make_shared<TerrainTrailNetwork>();
    network->m_trails = std::move(trails);
    network->m_junctionRadius = std::max(junctionRadius, 0.f);
    // Order-independent: publishers register in any order (keyed by
    // address), and the signature is part of the cell cache key.
    uint64_t signature = 0;
    network->m_lengths.assign(network->m_trails.size(), 0.f);
    for (uint32_t index = 0; index < network->m_trails.size(); ++index)
    {
        const auto& trail = network->m_trails[index];
        uint64_t hash = 1469598103934665603ull;
        Mix(hash, &trail.core, sizeof(trail.core)); Mix(hash, &trail.edge, sizeof(trail.edge));
        Mix(hash, &trail.strength, sizeof(trail.strength)); Mix(hash, &trail.depth, sizeof(trail.depth));
        Mix(hash, &trail.layer, sizeof(trail.layer));
        Mix(hash, &trail.crossableLayers, sizeof(trail.crossableLayers));
        Mix(hash, &trail.farColor, sizeof(trail.farColor));
        Mix(hash, &trail.sidewalkLeft, sizeof(trail.sidewalkLeft));
        Mix(hash, &trail.sidewalkRight, sizeof(trail.sidewalkRight));
        Mix(hash, &trail.sidewalkLayer, sizeof(trail.sidewalkLayer));
        if (!trail.sidewalkSpans.empty())
            Mix(hash, trail.sidewalkSpans.data(), trail.sidewalkSpans.size() * sizeof(TerrainTrail::SidewalkSpan));
        if (!trail.gaps.empty())
            Mix(hash, trail.gaps.data(), trail.gaps.size() * sizeof(TerrainTrail::DeckSpan));
        if (!trail.decks.empty() || !trail.tunnels.empty())
        {
            Mix(hash, trail.decks.data(), trail.decks.size() * sizeof(TerrainTrail::DeckSpan));
            const uint32_t tunnelCount = uint32_t(trail.tunnels.size());
            Mix(hash, &tunnelCount, sizeof(tunnelCount));
            Mix(hash, trail.tunnels.data(), trail.tunnels.size() * sizeof(TerrainTrail::DeckSpan));
            Mix(hash, &trail.tunnelFlood, sizeof(trail.tunnelFlood));
            const uint32_t roofCount = uint32_t(trail.tunnelRoofs.size());
            Mix(hash, &roofCount, sizeof(roofCount));
            Mix(hash, trail.tunnelRoofs.data(), trail.tunnelRoofs.size() * sizeof(TerrainTrail::DeckSpan));
            Mix(hash, &trail.roofsGiven, sizeof(trail.roofsGiven));
            if (!trail.heights.empty()) Mix(hash, trail.heights.data(), trail.heights.size() * sizeof(float));
        }
        if (!trail.points.empty())
            Mix(hash, trail.points.data(), trail.points.size() * sizeof(glm::vec2));
        if (const auto* road = trail.road.get())
        {
            // Width morphs change the carve; the paint changes the texture.
            const float fields[] = {road->halfWidth0, road->halfWidth1, road->dash, road->gap,
                road->crosswalkOffset, road->crosswalkDepth, road->barWidth, road->barSpacing, road->stopGap,
                road->stopWidth, road->wear, road->forward0.x, road->forward0.y, road->forward1.x,
                road->forward1.y, road->backward0.x, road->backward0.y, road->backward1.x, road->backward1.y,
                road->crosswalks ? 1.f : 0.f, road->stopLines ? 1.f : 0.f, road->curbs ? 1.f : 0.f,
                road->parking0.x, road->parking0.y, road->parking1.x, road->parking1.y, road->stallLineWidth,
                road->gradeLength, road->gores ? 1.f : 0.f, road->goreAngle, road->chevronSpacing,
                road->chevronWidth, road->goreLineWidth};
            Mix(hash, fields, sizeof(fields));
            for (const auto& stalls : road->stalls)
            {
                const float stallFields[] = {stalls.from, stalls.to, float(stalls.side), stalls.length};
                Mix(hash, stallFields, sizeof(stallFields));
            }
            for (const auto& line : road->lines)
            {
                const float lineFields[] = {line.offset0, line.offset1, line.width, line.dashed ? 1.f : 0.f,
                    line.yellow ? 1.f : 0.f};
                Mix(hash, lineFields, sizeof(lineFields));
            }
        }
        hash ^= hash >> 29; hash *= 0xbf58476d1ce4e5b9ull; hash ^= hash >> 32;
        signature += hash;
        float length = 0.f;
        for (size_t i = 1; i < trail.points.size(); ++i) length += glm::length(trail.points[i] - trail.points[i - 1]);
        network->m_lengths[index] = length;
        if (trail.strength <= 0.f && trail.depth <= 0.f) continue;
        const float softEdge = EdgeOf(trail) - trail.core;
        float arc = 0.f;
        for (size_t i = 1; i < trail.points.size(); ++i)
        {
            const glm::vec2 a = trail.points[i - 1], b = trail.points[i];
            const float pieceLength = glm::length(b - a);
            // Roads: short segments (each holds its nearest stations), their
            // width from the road's at the segment's middle.
            const int pieces = trail.road && pieceLength > RoadSegmentLength
                ? static_cast<int>(std::ceil(pieceLength / RoadSegmentLength)) : 1;
            // Cut points along the piece (0..1): the even pieces, and where
            // sidewalk spans and decks begin or end.
            std::vector<float> cuts;
            for (int k = 0; k <= pieces; ++k) cuts.push_back(float(k) / pieces);
            if (pieceLength > 1e-6f)
                for (const auto& span : trail.sidewalkSpans)
                    for (const float at : {span.from, span.to})
                    {
                        const float t = (at - arc) / pieceLength;
                        if (t > 1e-4f && t < 1.f - 1e-4f) cuts.push_back(t);
                    }
            if (pieceLength > 1e-6f)
                for (const auto* spans : {&trail.decks, &trail.tunnels, &trail.gaps})
                for (const auto& deck : *spans)
                    for (const float at : {deck.from, deck.to})
                    {
                        const float t = (at - arc) / pieceLength;
                        if (t > 1e-4f && t < 1.f - 1e-4f) cuts.push_back(t);
                    }
            std::sort(cuts.begin(), cuts.end());
            cuts.erase(std::unique(cuts.begin(), cuts.end(),
                [](float l, float r) { return r - l < 1e-5f; }), cuts.end());
            for (size_t k = 0; k + 1 < cuts.size(); ++k)
            {
                Segment segment;
                segment.a = glm::mix(a, b, cuts[k]);
                segment.b = glm::mix(a, b, cuts[k + 1]);
                segment.trail = index;
                segment.arcStart = arc + pieceLength * cuts[k];
                const float middle = segment.arcStart + pieceLength * (cuts[k + 1] - cuts[k]) * .5f;
                // A deck or a tunnel is off the ground: no segment (nothing
                // shades, carves or meets it there).
                if (trail.OffGround(middle)) continue;
                trail.SidewalksAt(middle, segment.sidewalkLeft, segment.sidewalkRight);
                if (trail.road)
                {
                    segment.core = RoadHalfWidth(*trail.road, middle, length);
                    segment.edge = segment.core + softEdge;
                }
                else
                {
                    segment.core = trail.core;
                    segment.edge = EdgeOf(trail);
                }
                network->m_segments.push_back(segment);
            }
            arc += pieceLength;
        }
    }
    if (network->m_junctionRadius > 0.f)
    {
        uint64_t hash = 0x9e3779b97f4a7c15ull;
        Mix(hash, &network->m_junctionRadius, sizeof(float));
        signature += hash;
    }
    network->m_signature = signature | 1ull;
    // Roads of different carve depths grade into each other (CarveDepthAt).
    {
        float low = std::numeric_limits<float>::max(), high = 0.f;
        for (const auto& trail : network->m_trails)
            if (trail.road)
            {
                low = std::min(low, std::max(trail.depth, 0.f));
                if (trail.road->gradeLength > 0.f) high = std::max(high, trail.depth);
            }
        network->m_gradedDepths = high > low;
    }
    if (network->m_segments.empty()) return network;
    network->BuildBins();
    network->FindStations();
    // Junction fills: the roadbed inside each junction corner's curb arc.
    // The curb geometry is computed once here and kept for RoadCurbs.
    if (network->m_junctionRadius > 0.f)
    {
        auto parts = std::make_shared<RoadCurbParts>(BuildRoadCurbParts(*network, network->m_junctionRadius));
        const auto& fills = parts->fills;
        network->m_curbParts = std::move(parts);
        for (const auto& fill : fills)
        {
            Segment segment;
            segment.fill = true;
            if (const auto* road = network->m_trails[fill.trail].road.get())
                segment.gore = road->gores && fill.angle < road->goreAngle;
            segment.a = fill.triangle[0]; segment.b = fill.triangle[1]; segment.c = fill.triangle[2];
            segment.centre = fill.centre;
            segment.trail = fill.trail;
            segment.core = 0.f;
            segment.edge = FillEdge;
            network->m_segments.push_back(segment);
        }
        if (!fills.empty()) network->BuildBins();
    }
    return network;
}

void TerrainTrailNetwork::BuildBins()
{
    auto* network = this;
    glm::vec2 low(std::numeric_limits<float>::max()), high(std::numeric_limits<float>::lowest());
    const auto bounds = [](const Segment& segment, glm::vec2& lo, glm::vec2& hi)
    {
        lo = glm::min(segment.a, segment.b);
        hi = glm::max(segment.a, segment.b);
        if (segment.fill) { lo = glm::min(lo, segment.c); hi = glm::max(hi, segment.c); }
    };
    // A segment's reach: its soft edge, or its sidewalks past the core.
    const auto reachOf = [&](const Segment& segment) {
        const auto& trail = m_trails[segment.trail];
        const float sidewalk = trail.sidewalkLayer >= 0 && !segment.fill
            ? segment.core + std::max(segment.sidewalkLeft, segment.sidewalkRight) : 0.f;
        return std::max(segment.edge, sidewalk) + BinMargin;
    };
    for (const auto& segment : m_segments)
    {
        glm::vec2 lo, hi;
        bounds(segment, lo, hi);
        const float reach = reachOf(segment);
        low = glm::min(low, lo - reach);
        high = glm::max(high, hi + reach);
    }

    // Bins: grow the side until the grid fits MaxBins.
    float binSize = BinSize;
    const glm::vec2 extent = high - low;
    while (std::ceil(extent.x / binSize) * std::ceil(extent.y / binSize) > MaxBins) binSize *= 2.f;
    network->m_binSize = binSize;
    network->m_origin = low;
    network->m_binsX = std::max(1, static_cast<int>(std::ceil(extent.x / binSize)));
    network->m_binsZ = std::max(1, static_cast<int>(std::ceil(extent.y / binSize)));
    const size_t binCount = static_cast<size_t>(network->m_binsX) * network->m_binsZ;
    const auto visit = [&](const Segment& segment, auto&& add)
    {
        const float reach = reachOf(segment);
        glm::vec2 lo, hi;
        bounds(segment, lo, hi);
        const glm::vec2 a = (lo - reach - low) / binSize;
        const glm::vec2 b = (hi + reach - low) / binSize;
        const int x0 = std::clamp(static_cast<int>(std::floor(a.x)), 0, network->m_binsX - 1);
        const int x1 = std::clamp(static_cast<int>(std::floor(b.x)), 0, network->m_binsX - 1);
        const int z0 = std::clamp(static_cast<int>(std::floor(a.y)), 0, network->m_binsZ - 1);
        const int z1 = std::clamp(static_cast<int>(std::floor(b.y)), 0, network->m_binsZ - 1);
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x)
            {
                // Only bins the segment's reach touches (long diagonal
                // segments cross few of their bounding box's bins).
                const glm::vec2 centre = low + (glm::vec2(x, z) + .5f) * binSize;
                if (SegmentReachDistance(centre, segment) <= reach + binSize * .7072f)
                    add(static_cast<size_t>(z) * network->m_binsX + x);
            }
    };
    std::vector<uint32_t> counts(binCount + 1, 0);
    for (const auto& segment : network->m_segments) visit(segment, [&](size_t bin) { ++counts[bin]; });
    network->m_binStart.assign(binCount + 1, 0);
    for (size_t bin = 0; bin < binCount; ++bin)
        network->m_binStart[bin + 1] = network->m_binStart[bin] + counts[bin];
    network->m_binList.resize(network->m_binStart[binCount]);
    std::vector<uint32_t> fill(network->m_binStart.begin(), network->m_binStart.end() - 1);
    for (uint32_t index = 0; index < network->m_segments.size(); ++index)
        visit(network->m_segments[index], [&](size_t bin) { network->m_binList[fill[bin]++] = index; });
}

// Junctions between roads: where a road crosses another, ends on it, or
// three or more road ends meet. Two roads meeting end to end (a road drawn
// in two pieces, or a bend) are no junction.
void TerrainTrailNetwork::FindStations()
{
    struct Contact
    {
        uint32_t trail = 0, other = 0;
        float s = 0.f;
        bool atEnd = false;
        float clear = 0.f; // the other road's half-width over the crossing's sine
    };
    struct Node
    {
        glm::vec2 position{0.f};
        std::vector<Contact> contacts;
    };
    std::vector<Node> nodes;
    std::unordered_map<int64_t, std::vector<uint32_t>> nodeGrid;
    constexpr float NodeCell = 4.f;
    const auto cellKey = [](int x, int z) { return (int64_t(x) << 32) ^ int64_t(uint32_t(z)); };
    const auto nodeAt = [&](glm::vec2 p) -> Node&
    {
        const int cx = int(std::floor(p.x / NodeCell)), cz = int(std::floor(p.y / NodeCell));
        for (int z = cz - 1; z <= cz + 1; ++z)
            for (int x = cx - 1; x <= cx + 1; ++x)
                if (auto it = nodeGrid.find(cellKey(x, z)); it != nodeGrid.end())
                    for (uint32_t index : it->second)
                        if (glm::length(nodes[index].position - p) <= JoinDistance + .5f) return nodes[index];
        nodeGrid[cellKey(cx, cz)].push_back(static_cast<uint32_t>(nodes.size()));
        nodes.push_back({p, {}});
        return nodes.back();
    };
    const auto halfWidthAt = [&](uint32_t trail, float s)
    {
        const auto& road = *m_trails[trail].road;
        return RoadHalfWidth(road, s, m_lengths[trail]);
    };

    std::unordered_set<uint64_t> tested;
    const size_t binCount = static_cast<size_t>(m_binsX) * m_binsZ;
    for (size_t bin = 0; bin < binCount; ++bin)
        for (uint32_t e1 = m_binStart[bin]; e1 < m_binStart[bin + 1]; ++e1)
        {
            const uint32_t i = m_binList[e1];
            const Segment& si = m_segments[i];
            if (!m_trails[si.trail].road) continue;
            for (uint32_t e2 = e1 + 1; e2 < m_binStart[bin + 1]; ++e2)
            {
                const uint32_t j = m_binList[e2];
                const Segment& sj = m_segments[j];
                if (sj.trail == si.trail || !m_trails[sj.trail].road) continue;
                const uint64_t pair = (uint64_t(std::min(i, j)) << 32) | std::max(i, j);
                if (!tested.insert(pair).second) continue;
                // Intersection of the two lines, each segment extended by
                // JoinDistance (ends a little short of the other road).
                const glm::vec2 r = si.b - si.a, q = sj.b - sj.a;
                const float lengthI = glm::length(r), lengthJ = glm::length(q);
                const float denominator = r.x * q.y - r.y * q.x;
                if (lengthI <= 0.f || lengthJ <= 0.f || std::abs(denominator) < 1.e-6f * lengthI * lengthJ) continue;
                const glm::vec2 w = sj.a - si.a;
                const float t = (w.x * q.y - w.y * q.x) / denominator;
                const float v = (w.x * r.y - w.y * r.x) / denominator;
                // A road's end reaches the other road anywhere in its bed, or
                // JoinDistance short of its edge: the city's T ends often stop
                // at the cross street's curb or a few metres into it, not on
                // its centre line, and found no junction (no corners, the
                // cross street's curb running on across them; 2026-12-03).
                const float reachI = JoinDistance + std::max(sj.core, 0.f);
                const float reachJ = JoinDistance + std::max(si.core, 0.f);
                const float slackI = reachI / lengthI, slackJ = reachJ / lengthJ;
                if (t < -slackI || t > 1.f + slackI || v < -slackJ || v > 1.f + slackJ) continue;
                float sI = std::clamp(si.arcStart + std::clamp(t, 0.f, 1.f) * lengthI, 0.f, m_lengths[si.trail]);
                float sJ = std::clamp(sj.arcStart + std::clamp(v, 0.f, 1.f) * lengthJ, 0.f, m_lengths[sj.trail]);
                // Extended past a segment's end only at the road's own end; a
                // road crossing the other within its reach of its own end ends
                // there (no stub of a few metres through the junction).
                const auto atEnd = [&](float& s, uint32_t trail, float reach)
                {
                    const float length = m_lengths[trail];
                    // Roads too short for both ends to differ keep the old rule.
                    reach = std::min(reach, .4f * length);
                    reach = std::max(reach, std::min(JoinDistance, .5f * length));
                    if (s < reach) { s = 0.f; return true; }
                    if (s > length - reach) { s = length; return true; }
                    return false;
                };
                const bool endI = atEnd(sI, si.trail, reachI);
                const bool endJ = atEnd(sJ, sj.trail, reachJ);
                if (((t < 0.f || t > 1.f) && !endI) || ((v < 0.f || v > 1.f) && !endJ)) continue;
                const float rawSine = std::abs(denominator) / (lengthI * lengthJ);
                const float sine = std::max(rawSine, .3f);
                // Two road ends meeting nearly in line (within 30 degrees: one
                // street drawn in pieces, e.g. a road per block) continue each
                // other: no clearance. Counted as a shallow crossing, the
                // lines stopped and the crosswalks lay ~25 m short of every
                // junction on the city's avenues.
                const bool continuation = endI && endJ && rawSine < .5f;
                Node& node = nodeAt(si.a + r * t);
                node.contacts.push_back({si.trail, sj.trail, sI, endI,
                    continuation ? 0.f : halfWidthAt(sj.trail, sJ) / sine});
                node.contacts.push_back({sj.trail, si.trail, sJ, endJ,
                    continuation ? 0.f : halfWidthAt(si.trail, sI) / sine});
            }
        }

    // Per node: arms (an end 1, a road passing through 2); fewer than three
    // is no junction. Each road there gets one station.
    for (const auto& node : nodes)
    {
        std::unordered_map<uint32_t, Station> byTrail;
        std::unordered_map<uint32_t, bool> through;
        for (const auto& contact : node.contacts)
        {
            auto [it, added] = byTrail.try_emplace(contact.trail, Station{contact.trail, contact.s, contact.clear, 3u});
            if (!added) it->second.clear = std::max(it->second.clear, contact.clear);
            through[contact.trail] = through[contact.trail] || !contact.atEnd;
        }
        int arms = 0;
        for (const auto& [trail, passes] : through) arms += passes ? 2 : 1;
        if (arms < 3) continue;
        for (auto& [trail, station] : byTrail)
        {
            if (station.s < JoinDistance) station.sides = 2u;
            else if (station.s > m_lengths[trail] - JoinDistance) station.sides = 1u;
            station.clear = std::min(station.clear, 60.f);
            m_stations.push_back(station);
        }
    }
    m_junctionStations = m_stations;
    std::sort(m_junctionStations.begin(), m_junctionStations.end(),
        [](const Station& a, const Station& b) { return a.trail != b.trail ? a.trail < b.trail : a.s < b.s; });
    // Merge a road's stations whose painted zones overlap: each clears its
    // lines over [s - clear, s + clear] and paints a crosswalk and stop line
    // past that, so stations a few metres apart (several nodes of one
    // junction, a shallow crossing with a street through it) drew crosswalks
    // across each other. The merged station spans all of them; one at a
    // road's end stays at that end.
    std::sort(m_stations.begin(), m_stations.end(),
        [](const Station& a, const Station& b) { return a.trail != b.trail ? a.trail < b.trail : a.s < b.s; });
    struct Group
    {
        Station station;
        float low = 0.f, high = 0.f;
        bool atStart = false, atEnd = false;
        bool whole = false;   // clears the whole road (a short road between two junctions)
    };
    const auto paintedReach = [&](uint32_t trail)
    {
        const auto& road = *m_trails[trail].road;
        return (road.crosswalks ? road.crosswalkOffset + road.crosswalkDepth : 0.f) +
            (road.stopLines ? road.stopGap + road.stopWidth : 0.f);
    };
    std::vector<Group> groups;
    for (const auto& station : m_stations)
    {
        const float low = station.s - station.clear, high = station.s + station.clear;
        const bool atStart = station.s < JoinDistance, atEnd = station.s > m_lengths[station.trail] - JoinDistance;
        const bool overlaps = !groups.empty() && groups.back().station.trail == station.trail &&
            (station.s - groups.back().station.s < JoinDistance ||
             low - paintedReach(station.trail) <= groups.back().high + paintedReach(station.trail));
        // A short road with a junction at each end (a cross street's piece
        // over a divided avenue's median) keeps both: merged into one, its
        // other end was no junction, and the curbs capped it there and ran
        // the avenue's curb straight across it (city, 2026-12-03). Both
        // clear the whole road, as the merged one did.
        if (overlaps && groups.back().atStart && !groups.back().atEnd && atEnd && !atStart)
        {
            groups.back().whole = true;
            groups.push_back({station, low, high, false, true, true});
            continue;
        }
        if (overlaps)
        {
            Group& group = groups.back();
            group.low = std::min(group.low, low);
            group.high = std::max(group.high, high);
            group.atStart = group.atStart || atStart;
            group.atEnd = group.atEnd || atEnd;
            group.station.sides |= station.sides;
            continue;
        }
        groups.push_back({station, low, high, atStart, atEnd});
    }
    std::vector<Station> merged;
    merged.reserve(groups.size());
    for (auto& group : groups)
    {
        Station station = group.station;
        const float length = m_lengths[station.trail];
        if (group.atStart && !group.atEnd)
        {
            station.s = 0.f;
            station.clear = std::max(group.high, 0.f);
            station.sides = 2u;
        }
        else if (group.atEnd && !group.atStart)
        {
            station.s = length;
            station.clear = std::max(length - group.low, 0.f);
            station.sides = 1u;
        }
        else if (!group.atStart && !group.atEnd)
        {
            station.s = .5f * (group.low + group.high);
            station.clear = .5f * (group.high - group.low);
        }
        // (A short road with a junction at both ends merged into one: kept
        // at its first station's place, the widest clearance.)
        else station.clear = std::max(station.s - group.low, group.high - station.s);
        if (group.whole) station.clear = std::max(station.clear, length);
        merged.push_back(station);
    }
    m_stations = std::move(merged);

    // Each road segment keeps the two stations nearest its stretch (within
    // their reach).
    std::unordered_map<uint32_t, std::pair<size_t, size_t>> ranges; // trail: [first, last) in m_stations
    for (size_t k = 0; k < m_stations.size(); ++k)
    {
        auto [it, added] = ranges.try_emplace(m_stations[k].trail, k, k + 1);
        if (!added) it->second.second = k + 1;
    }
    m_stationRanges.assign(m_trails.size(), {0, 0});
    for (const auto& [trail, range] : ranges)
        if (trail < m_stationRanges.size()) m_stationRanges[trail] = range;
    for (auto& segment : m_segments)
    {
        const auto it = ranges.find(segment.trail);
        if (it == ranges.end()) continue;
        const auto& road = *m_trails[segment.trail].road;
        const float a0 = segment.arcStart, a1 = a0 + glm::length(segment.b - segment.a);
        float best[2] = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
        for (size_t k = it->second.first; k < it->second.second; ++k)
        {
            const auto& station = m_stations[k];
            const float distance = std::max({0.f, a0 - station.s, station.s - a1});
            if (distance > StationReach(road, station.clear)) continue;
            if (distance < best[0])
            {
                best[1] = best[0]; segment.stations[1] = segment.stations[0];
                best[0] = distance; segment.stations[0] = static_cast<int>(k);
            }
            else if (distance < best[1])
            {
                best[1] = distance; segment.stations[1] = static_cast<int>(k);
            }
        }
    }
}

TerrainTrailNetwork::Sample TerrainTrailNetwork::Evaluate(float x, float z) const
{
    Sample result;
    if (m_segments.empty()) return result;
    const int bx = static_cast<int>(std::floor((x - m_origin.x) / m_binSize));
    const int bz = static_cast<int>(std::floor((z - m_origin.y) / m_binSize));
    if (bx < 0 || bz < 0 || bx >= m_binsX || bz >= m_binsZ) return result;
    const size_t bin = static_cast<size_t>(bz) * m_binsX + bx;
    const glm::vec2 p(x, z);
    int bestSegment = -1;
    float bestMetres = std::numeric_limits<float>::infinity();
    // Sidewalks end where any roadbed (a core or a junction fill) begins.
    float bed = 0.f;
    for (uint32_t entry = m_binStart[bin]; entry < m_binStart[bin + 1]; ++entry)
    {
        const auto& segment = m_segments[m_binList[entry]];
        const auto& trail = m_trails[segment.trail];
        // A junction fill: its distance (0 inside); it loses ties to the
        // roads, whose road space and markings the point keeps.
        const float metres = segment.fill ? 1.e3f + std::max(FillDistance(p, segment), 0.f)
                                          : SegmentDistance(p, segment.a, segment.b);
        if (!segment.fill) result.metres = std::min(result.metres, metres);
        if (segment.fill) bed = std::max(bed, metres <= 1.e3f ? 1.f : 0.f);
        else
        {
            bed = std::max(bed, metres <= segment.core ? 1.f : 0.f);
            if (trail.sidewalkLayer >= 0)
            {
                const float width = Across(p, segment.a, segment.b) >= 0.f ? segment.sidewalkRight
                                                                            : segment.sidewalkLeft;
                if (width > 0.f && metres > segment.core && metres <= segment.core + width &&
                    result.sidewalk < 1.f)
                {
                    result.sidewalk = 1.f;
                    result.sidewalkLayer = trail.sidewalkLayer;
                }
            }
        }
        const float track = 1.f - SmoothStep(segment.core, segment.edge, segment.fill ? metres - 1.e3f : metres);
        const float share = track * std::clamp(trail.strength, 0.f, 1.f);
        // Ties (inside the cores of neighbouring segments) go to the nearest
        // segment, whose road space is the point's.
        if (track > 0.f && (share > result.share || (share == result.share && (track > result.track ||
            (track == result.track && metres < bestMetres)))))
        {
            bestMetres = metres;
            result.share = share;
            result.track = track;
            result.trail = static_cast<int>(segment.trail);
            bestSegment = static_cast<int>(m_binList[entry]);
        }
    }
    if (bed > 0.f) result.sidewalk = 0.f;
    if (result.sidewalk <= 0.f) result.sidewalkLayer = -1;
    if (bestSegment >= 0 && m_segments[bestSegment].gore)
        if (const auto* road = m_trails[result.trail].road.get())
        {
            const auto& segment = m_segments[bestSegment];
            result.paint = TerrainGorePaint(*road, segment.a, segment.b, segment.c, p) * result.share;
            result.paintColour = 0;
        }
    if (bestSegment >= 0 && !m_segments[bestSegment].fill)
        if (const auto* road = m_trails[result.trail].road.get())
        {
            const auto& segment = m_segments[bestSegment];
            const float t = SegmentParameter(p, segment.a, segment.b);
            result.along = segment.arcStart + t * glm::length(segment.b - segment.a);
            result.across = Across(p, segment.a, segment.b);
            const Station* a = segment.stations[0] >= 0 ? &m_stations[segment.stations[0]] : nullptr;
            const Station* b = segment.stations[1] >= 0 ? &m_stations[segment.stations[1]] : nullptr;
            result.paint = TerrainRoadPaint(*road, m_lengths[result.trail], result.across, result.along, a, b,
                result.paintColour) * result.share;
        }
    return result;
}

bool TerrainTrailNetwork::CarvesArea(glm::vec2 low, glm::vec2 high) const
{
    for (const auto& segment : m_segments)
    {
        const auto& trail = m_trails[segment.trail];
        if (trail.depth == 0.f) continue;
        const float reach = segment.edge;
        glm::vec2 lo = glm::min(segment.a, segment.b), hi = glm::max(segment.a, segment.b);
        if (segment.fill) { lo = glm::min(lo, segment.c); hi = glm::max(hi, segment.c); }
        if (hi.x + reach >= low.x && lo.x - reach <= high.x && hi.y + reach >= low.y && lo.y - reach <= high.y)
            return true;
    }
    return false;
}

float TerrainTrailNetwork::CarveDepthAt(uint32_t trail, glm::vec2 p) const
{
    if (trail >= m_trails.size()) return 0.f;
    const auto& own = m_trails[trail];
    const float ownDepth = std::max(own.depth, 0.f);
    float depth = ownDepth;
    if (!m_gradedDepths || !own.road || m_segments.empty()) return depth;
    const int bx = static_cast<int>(std::floor((p.x - m_origin.x) / m_binSize));
    const int bz = static_cast<int>(std::floor((p.y - m_origin.y) / m_binSize));
    if (bx < 0 || bz < 0 || bx >= m_binsX || bz >= m_binsZ) return depth;
    const size_t bin = static_cast<size_t>(bz) * m_binsX + bx;
    for (uint32_t entry = m_binStart[bin]; entry < m_binStart[bin + 1]; ++entry)
    {
        const auto& segment = m_segments[m_binList[entry]];
        if (segment.fill || segment.trail == trail) continue;
        const auto& other = m_trails[segment.trail];
        if (!other.road || other.depth <= ownDepth) continue;
        // The bins list segments within their soft edge plus BinMargin.
        const float grade = std::clamp(other.road->gradeLength, 0.f, BinMargin);
        const float metres = SegmentDistance(p, segment.a, segment.b);
        const float ramp = grade > 0.f ? 1.f - SmoothStep(segment.core, segment.core + grade, metres)
                                       : (metres <= segment.core ? 1.f : 0.f);
        depth = std::max(depth, ownDepth + (other.depth - ownDepth) * ramp);
    }
    return depth;
}

bool TerrainTrailNetwork::Carve(float originX, float originZ, int countX, int countY, float cellWidth,
    float cellDepth, const std::vector<float>& weights, size_t layerCount, std::vector<float>& heights) const
{
    if (m_segments.empty() || heights.size() != static_cast<size_t>(countX + 1) * (countY + 1) ||
        !CarvesArea({originX, originZ}, {originX + countX * cellWidth, originZ + countY * cellDepth}))
        return false;
    const bool painted = layerCount > 0 && weights.size() == heights.size() * layerCount;
    bool changed = false;
    for (int row = 0; row <= countY; ++row)
        for (int col = 0; col <= countX; ++col)
        {
            const size_t i = static_cast<size_t>(row) * (countX + 1) + col;
            const Sample sample = Evaluate(originX + col * cellWidth, originZ + row * cellDepth);
            if (sample.trail < 0) continue;
            const auto& trail = m_trails[static_cast<size_t>(sample.trail)];
            const float depth = CarveDepthAt(static_cast<uint32_t>(sample.trail),
                {originX + col * cellWidth, originZ + row * cellDepth});
            if (depth == 0.f) continue;
            // Only over the layers the track may cross (as it is shaded).
            float crossable = 1.f;
            if (painted)
            {
                float total = 0.f, allowed = 0.f;
                for (size_t layer = 0; layer < layerCount; ++layer)
                {
                    const float w = weights[i * layerCount + layer];
                    total += w;
                    if (layer < 32 && (trail.crossableLayers & (1u << layer))) allowed += w;
                }
                crossable = total > 1.e-5f ? allowed / total : 0.f;
            }
            const float sink = depth * sample.track * crossable;
            if (sink == 0.f) continue;
            heights[i] -= sink;
            changed = true;
        }
    return changed;
}

std::vector<uint32_t> TerrainTrailNetwork::RecordTexels() const
{
    std::vector<uint32_t> texels(m_trails.size(), 0);
    if (m_segments.empty()) return texels;
    const size_t binCount = static_cast<size_t>(m_binsX) * m_binsZ;
    size_t next = (binCount + 1 + 3) / 4 + (m_binList.size() + 3) / 4 + m_segments.size() * SegmentTexels;
    for (size_t trail = 0; trail < m_trails.size(); ++trail)
        if (const auto* road = m_trails[trail].road.get())
        {
            texels[trail] = static_cast<uint32_t>(next);
            next += RoadRecordTexels + road->lines.size() + road->stalls.size();
        }
    return texels;
}

TerrainTrailNetwork::GpuLayout TerrainTrailNetwork::PackGpu(const glm::vec3* layerFarColors,
    size_t layerColorCount) const
{
    GpuLayout layout;
    if (m_segments.empty()) return layout;
    const size_t binCount = static_cast<size_t>(m_binsX) * m_binsZ;
    const size_t binTexels = (binCount + 1 + 3) / 4;
    const size_t listTexels = (m_binList.size() + 3) / 4;
    const size_t segmentTexels = m_segments.size() * SegmentTexels;
    // Road records, then stations.
    const std::vector<uint32_t> recordTexel = RecordTexels();
    size_t next = binTexels + listTexels + segmentTexels;
    for (size_t trail = 0; trail < m_trails.size(); ++trail)
        if (const auto* road = m_trails[trail].road.get())
            next += RoadRecordTexels + road->lines.size() + road->stalls.size();
    const size_t stationTexel = next;
    const size_t total = next + m_stations.size();
    layout.width = 2048;
    layout.height = static_cast<uint32_t>((total + layout.width - 1) / layout.width);
    layout.texels.assign(static_cast<size_t>(layout.width) * layout.height * 4, 0.f);
    float* texels = layout.texels.data();
    for (size_t bin = 0; bin <= binCount; ++bin)
        texels[bin] = static_cast<float>(m_binStart[bin]);
    float* list = texels + binTexels * 4;
    for (size_t entry = 0; entry < m_binList.size(); ++entry)
        list[entry] = static_cast<float>(m_binList[entry]);
    float* segments = texels + (binTexels + listTexels) * 4;
    for (size_t index = 0; index < m_segments.size(); ++index)
    {
        const auto& segment = m_segments[index];
        const auto& trail = m_trails[segment.trail];
        float* out = segments + index * SegmentTexels * 4;
        out[0] = segment.a.x; out[1] = segment.a.y; out[2] = segment.b.x; out[3] = segment.b.y;
        const int layer = std::clamp(trail.layer, 0, 5);
        out[4] = segment.core; out[5] = segment.edge; out[6] = std::clamp(trail.strength, 0.f, 1.f);
        // w: crossable layers (6 bits), the layer (6 bits), the sidewalk layer + 1.
        const int sidewalkLayer = trail.sidewalkLayer >= 0 ? std::clamp(trail.sidewalkLayer, 0, 5) + 1 : 0;
        out[7] = static_cast<float>(sidewalkLayer * 4096 + layer * 64 + static_cast<int>(trail.crossableLayers & 63u));
        glm::vec3 farColor = trail.farColor;
        if (farColor.x < 0.f || farColor.y < 0.f || farColor.z < 0.f)
            farColor = layerFarColors && static_cast<size_t>(layer) < layerColorCount
                ? layerFarColors[layer] : glm::vec3(.4f);
        // w: sidewalk widths, centimetres (left * 4096 + right, each up to 40.95 m).
        const auto centimetres = [](float metres) { return std::clamp(int(std::lround(metres * 100.f)), 0, 4095); };
        out[8] = farColor.x; out[9] = farColor.y; out[10] = farColor.z;
        out[11] = sidewalkLayer ? static_cast<float>(centimetres(segment.sidewalkLeft) * 4096 +
            centimetres(segment.sidewalkRight)) : 0.f;
        out[12] = segment.arcStart;
        out[13] = static_cast<float>(recordTexel[segment.trail]);
        out[14] = segment.stations[0] >= 0 ? static_cast<float>(stationTexel + segment.stations[0]) : 0.f;
        out[15] = segment.stations[1] >= 0 ? static_cast<float>(stationTexel + segment.stations[1]) : 0.f;
        if (segment.fill)
        {
            out[4] = -1.f;
            out[11] = segment.c.x; out[12] = segment.c.y;
            out[13] = segment.gore ? static_cast<float>(recordTexel[segment.trail]) : 0.f;
            out[14] = segment.centre.x; out[15] = segment.centre.y;
        }
    }
    for (size_t trail = 0; trail < m_trails.size(); ++trail)
    {
        const auto* road = m_trails[trail].road.get();
        if (!road) continue;
        float* out = texels + static_cast<size_t>(recordTexel[trail]) * 4;
        const float flags = (road->crosswalks ? 1.f : 0.f) + (road->stopLines ? 2.f : 0.f);
        const float record[RoadRecordTexels * 4] = {
            m_lengths[trail], static_cast<float>(road->lines.size()), std::clamp(road->wear, 0.f, 1.f), flags,
            road->halfWidth0, road->halfWidth1, road->crosswalkOffset, road->crosswalkDepth,
            road->barWidth, road->barSpacing, road->stopGap, road->stopWidth,
            road->forward0.x, road->forward0.y, road->forward1.x, road->forward1.y,
            road->backward0.x, road->backward0.y, road->backward1.x, road->backward1.y,
            road->dash, road->gap, static_cast<float>(road->stalls.size()), road->stallLineWidth,
            road->parking0.x, road->parking0.y, road->parking1.x, road->parking1.y,
            road->chevronSpacing, road->chevronWidth, road->goreLineWidth, 0.f};
        std::memcpy(out, record, sizeof(record));
        out += RoadRecordTexels * 4;
        for (const auto& line : road->lines)
        {
            out[0] = line.offset0; out[1] = line.offset1; out[2] = line.width;
            out[3] = (line.dashed ? 1.f : 0.f) + (line.yellow ? 2.f : 0.f);
            out += 4;
        }
        for (const auto& stalls : road->stalls)
        {
            out[0] = stalls.from; out[1] = stalls.to < 0.f ? m_lengths[trail] : stalls.to;
            out[2] = static_cast<float>(stalls.side); out[3] = std::max(stalls.length, 1.f);
            out += 4;
        }
    }
    for (size_t k = 0; k < m_stations.size(); ++k)
    {
        float* out = texels + (stationTexel + k) * 4;
        out[0] = m_stations[k].s; out[1] = m_stations[k].clear; out[2] = static_cast<float>(m_stations[k].sides);
    }
    layout.grid = {m_origin.x, m_origin.y, 1.f / m_binSize, static_cast<float>(m_binsX)};
    layout.keys = {static_cast<uint32_t>(m_binsZ), static_cast<uint32_t>(binTexels),
        static_cast<uint32_t>(binTexels + listTexels), layout.width};
    return layout;
}
}
