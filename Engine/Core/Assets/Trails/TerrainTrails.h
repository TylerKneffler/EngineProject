#pragma once

#include "Core/Components/Terrain/TerrainGroundOverlay.h"

#include <glm/glm.hpp>
#include <algorithm>
#include <cstdint>
#include <functional>
#include <optional>
#include <limits>
#include <memory>
#include <vector>

namespace Engine::Components
{
struct RoadCurbParts;

// Road paint: what a trail's surface carries when it is a road
// (RoadProfile.h). Drawn in road space by the
// terrain shader (Object.hlsl TerrainRoadPaint; CPU twin
// TerrainTrailNetwork::Evaluate): offset across the road (+ right, looking
// along it from its first point) and distance along it. Lines run the whole
// road and morph from their start offsets to their end offsets; where other
// roads cross or meet it (stations, found by TerrainTrailNetwork::Build) they
// stop short, with a crosswalk past the other road's curb and a stop line
// across the lanes approaching the junction.
struct TerrainRoadSurface
{
    struct Line
    {
        float offset0 = 0.f, offset1 = 0.f; // centre offset at the road's start and end
        float width = .12f;
        bool dashed = false;
        bool yellow = false;
    };
    std::vector<Line> lines;
    // Roadbed half-widths (curb to centre) at the start and end: the trail's
    // core along the road, and the reach of crosswalks and the clearance
    // other roads keep from it.
    float halfWidth0 = 3.f, halfWidth1 = 3.f;
    // Offsets of the lanes carrying traffic forward (toward the last point)
    // and backward, at the start and end: x low, y high (low > high: none).
    glm::vec2 forward0{1.f, -1.f}, forward1{1.f, -1.f};
    glm::vec2 backward0{1.f, -1.f}, backward1{1.f, -1.f};
    float dash = 3.f, gap = 9.f;           // dashed line: paint and gap, metres
    bool crosswalks = true, stopLines = true;
    float crosswalkOffset = .8f;           // from the crossing road's curb line
    float crosswalkDepth = 3.6f;           // along the road
    float barWidth = .6f, barSpacing = 1.2f;
    float stopGap = 1.2f, stopWidth = .45f;
    float wear = 0.f;                      // 0..1: share of the paint worn away (noise)
    bool curbs = true;                     // has curbs along it
    // Grade (road system phase 4): metres over which a shallower road's bed
    // sinks to this road's carve depth where they meet (0: a step at the
    // edge). At most TerrainTrailNetwork::BinMargin.
    float gradeLength = 6.f;
    // Gores: a junction corner sharper than goreAngle (radians; a Y's wedge
    // between two diverging roads) is painted as an island: a border line
    // along both road edges and chevrons pointing into the junction.
    bool gores = true;
    float goreAngle = .7f;
    float chevronSpacing = 3.f, chevronWidth = .45f, goreLineWidth = .2f;
    // Parking lanes at the curbs (the profile's P lane at either edge): their
    // widths on the left and right, at the start (0) and end (1); 0: none.
    glm::vec2 parking0{0.f}, parking1{0.f};
    // Parking stalls painted on those lanes (a road's parking stretches): metres along
    // the road (to < 0: its end), the side (-1 left, 0 both, +1 right) and the
    // stall length. A solid line along the lane's traffic edge and a tick
    // across the lane at every stall's end; none inside junctions.
    struct Stalls
    {
        float from = 0.f, to = -1.f;
        int side = 0;
        float length = 6.1f;
    };
    std::vector<Stalls> stalls;
    float stallLineWidth = .1f;
};

// Trails drawn on a TerrainManager's ground: polylines in the manager's
// space (x, z), each with its track shape. Scene objects publish them
// (TerrainTrail scripts: a SplinePath sampled into a polyline), the manager
// gathers them into one network, and the terrain shades them per pixel on
// every level (Object.hlsl TerrainTrailSample), carves them into procedural
// cells as they load, and ground cover and placement rules keep off them.
struct TerrainTrail
{
    std::vector<glm::vec2> points;
    // Half-widths from the centre line, metres: full track inside core,
    // none past edge. A road's core follows its surface's half-widths
    // (edge - core stays the soft edge).
    float core = 1.6f, edge = 4.2f;
    float strength = .9f;
    // Metres the track sinks into procedural cells at full share (0: none).
    float depth = .12f;
    // Paint layer the track shows, and the layers it may run over (bit mask;
    // the track fades out over the others, such as rock and snow).
    int layer = 1;
    uint32_t crossableLayers = 0xffffffffu;
    // Far tiles (no paint): the track's colour there; negative takes the
    // manager's far palette colour of the layer.
    glm::vec3 farColor{-1.f};
    // Set for roads: markings, crosswalks and stop lines (null: a plain trail).
    std::shared_ptr<const TerrainRoadSurface> road;
    // Sidewalks (a road's W lanes): metres past the roadbed's edge (core) on
    // each side (left, right looking along the trail), painted with
    // sidewalkLayer (-1: none). Not carved; they end where any roadbed
    // begins, so they wrap junction corners and stop at crossings.
    float sidewalkLeft = 0.f, sidewalkRight = 0.f;
    int sidewalkLayer = -1;
    // Stretches with other sidewalks ("no sidewalk" along a
    // highway's stretch, a wider one by a plaza): metres along the trail from
    // its first point, each side's width there (negative: the trail's own).
    // Later spans win where they overlap; segments are split at their ends.
    struct SidewalkSpan
    {
        float from = 0.f, to = 0.f;
        float left = -1.f, right = -1.f;
    };
    std::vector<SidewalkSpan> sidewalkSpans;
    // Decks (bridges): stretches, metres along the trail
    // from its first point, where it leaves the ground. There it is neither
    // shaded nor carved, ground cover and placements do not keep off it, it
    // makes no junction with what it passes over and the curbs stop; the
    // project builds the deck. heights: each point's height (manager space y), set
    // with decks: the deck's top runs through them.
    struct DeckSpan
    {
        float from = 0.f, to = 0.f;
    };
    std::vector<DeckSpan> decks;
    // Tunnels: stretches under the ground,
    // through a bore; off the ground network as decks are (the ground above
    // is not painted). The project builds the liner. Heights as for decks.
    std::vector<DeckSpan> tunnels;
    // The roofed parts of the tunnel stretches (same form; a stretch none of
    // them overlaps is roofed all through). The rest of a stretch is an open
    // trench between retaining walls, down from grade to the roof.
    std::vector<DeckSpan> tunnelRoofs;
    // The roofs are complete (a profile road's): a tunnel stretch none of them
    // overlaps is open all through. Off: such a stretch is roofed all through
    // (an authored stretch without Tunnel Roofs).
    bool roofsGiven = false;
    // Gaps: stretches not drawn at all (no shading, carve, curbs or kit): where
    // this road meets another road's open cut too shallow to bridge, it ends at
    // the cut's walls (TerrainTrailNetwork::DeriveCutCrossings; derived, not saved).
    std::vector<DeckSpan> gaps;
    // Metres of standing water over each tunnel's lowest roadbed point (the
    // setting's flooded tubes). 0: dry.
    float tunnelFlood = 0.f;
    std::vector<float> heights;
    bool OnDeck(float along) const
    {
        for (const auto& deck : decks)
            if (along > deck.from && along < deck.to) return true;
        return false;
    }
    bool InTunnel(float along) const
    {
        for (const auto& tunnel : tunnels)
            if (along > tunnel.from && along < tunnel.to) return true;
        return false;
    }
    bool InGap(float along) const
    {
        for (const auto& gap : gaps)
            if (along > gap.from && along < gap.to) return true;
        return false;
    }
    // On a deck, in a tunnel or in a gap: not on the ground there.
    bool OffGround(float along) const { return OnDeck(along) || InTunnel(along) || InGap(along); }
    // The height at a distance along the trail, from heights (NaN without them).
    float HeightAt(float along) const
    {
        if (heights.size() != points.size() || points.empty()) return std::numeric_limits<float>::quiet_NaN();
        float arc = 0.f;
        for (size_t i = 1; i < points.size(); ++i)
        {
            const float length = glm::length(points[i] - points[i - 1]);
            if (along <= arc + length)
            {
                const float t = length > 0.f ? std::clamp((along - arc) / length, 0.f, 1.f) : 0.f;
                return heights[i - 1] + (heights[i] - heights[i - 1]) * t;
            }
            arc += length;
        }
        return heights.back();
    }
    // The sidewalks at a distance along the trail (spans applied).
    void SidewalksAt(float along, float& left, float& right) const
    {
        left = sidewalkLeft;
        right = sidewalkRight;
        for (const auto& span : sidewalkSpans)
            if (along >= span.from && along <= span.to)
            {
                if (span.left >= 0.f) left = span.left;
                if (span.right >= 0.f) right = span.right;
            }
    }
};

// An immutable set of trails with a bin grid over their segments, shared by
// the main thread, streaming workers (carving) and the renderer.
class TerrainTrailNetwork final : public TerrainGroundCarve
{
public:
    struct Segment
    {
        glm::vec2 a{0.f}, b{0.f};
        uint32_t trail = 0;
        float core = 0.f, edge = 0.f; // the trail's, or a road's at this segment
        float arcStart = 0.f;         // metres along the trail at a
        int stations[2] = {-1, -1};   // a road's nearest junction stations (Stations())
        // Its sidewalks (the trail's, with its spans; TerrainTrail::SidewalksAt).
        float sidewalkLeft = 0.f, sidewalkRight = 0.f;
        // A junction fill (road system phase 4): the roadbed inside a
        // junction corner, the triangle a (where the road edges meet), b, c
        // (the curb arc's tangent points) less the arc's circle (`centre`,
        // radius |b - centre|); shaded, carved and kept clear as the road
        // (`trail`) is, without markings. core is 0 and edge its soft edge.
        bool fill = false;
        bool gore = false;            // a fill painted as a gore (TerrainRoadSurface::gores)
        glm::vec2 c{0.f}, centre{0.f};
    };
    // Where another road meets or crosses a road: s metres along it; the
    // lines stop within `clear` (the other road's half-width over the sine
    // of the crossing angle) plus the crosswalk and stop line; sides: 1 the
    // side before s, 2 the side after (a road ending at a junction has one).
    struct Station
    {
        uint32_t trail = 0;
        float s = 0.f, clear = 0.f;
        uint32_t sides = 3;
    };
    // Side of a bin, metres (at least; larger networks take larger bins so
    // the grid stays under MaxBins); each bin lists the segments within
    // reach of it.
    static constexpr float BinSize = 16.f;
    static constexpr int MaxBins = 1 << 22;
    // Reach past a segment's edge that its bins still list, so the far
    // tiles' widened soft edge (pixel footprint) keeps its tail.
    static constexpr float BinMargin = 8.f;
    // Roads are cut into segments no longer than this, so each holds its
    // nearest two stations.
    static constexpr float RoadSegmentLength = 24.f;
    // Road ends within this of another road join it.
    static constexpr float JoinDistance = 1.5f;
    // Soft edge of a junction fill, metres (its border is the curb's).
    static constexpr float FillEdge = .25f;

    // junctionRadius: the curb radius of junction corners (TerrainManager::
    // SetRoadJunctionRadius); the roadbed fills each corner out to it. 0: no fills.
    static std::shared_ptr<const TerrainTrailNetwork> Build(std::vector<TerrainTrail> trails,
        float junctionRadius = 0.f);
    // Roads crossing another road's open cut (the open parts of its tunnel
    // stretches: outside its roofs): bridged by a short deck at the ground's
    // height (the road's heights set there, points added at the deck's ends)
    // where the cut is headroom + slab or more deep under it, else given a gap
    // (the road ends at the cut's walls). wallReach: metres past the cut
    // road's edges its walls reach. groundAt: the ground's height at x, z.
    struct CutCrossing
    {
        float headroom = 4.3f, slab = 1.2f, wallReach = 1.6f;
    };
    static void DeriveCutCrossings(std::vector<TerrainTrail>& trails,
        const std::function<std::optional<float>(float x, float z)>& groundAt, const CutCrossing& settings);
    float JunctionRadius() const { return m_junctionRadius; }
    // The junction geometry the build computed for its fills (null without
    // a junction radius); BuildRoadCurbLines chains its curb pieces (RoadJunctions.h).
    const RoadCurbParts* CurbParts() const { return m_curbParts.get(); }
    // Metres a trail's bed sinks at p (manager space): its carve depth, or
    // deeper within a deeper road's gradeLength of that road's bed (roads
    // only). Carve and the curbs use it.
    float CarveDepthAt(uint32_t trail, glm::vec2 p) const;

    bool Empty() const { return m_segments.empty(); }
    uint64_t Signature() const override { return m_signature; }
    const std::vector<TerrainTrail>& Trails() const { return m_trails; }
    const std::vector<Segment>& Segments() const { return m_segments; }
    const std::vector<Station>& Stations() const { return m_stations; }
    // The junction stations before the paint merge (one per road per
    // junction node, sorted by trail and s): the curbs build their junctions
    // from these and merge overlapping ones by their own geometry. Merged
    // for paint, two Ts a few metres apart on a cross street (a street
    // jogging across it) became one station between them, and one T lost
    // its junction (city, 2026-12-03).
    const std::vector<Station>& JunctionStations() const { return m_junctionStations; }
    // A trail's stations: [first, last) in Stations() (they are grouped by trail).
    std::pair<size_t, size_t> StationRange(uint32_t trail) const
    {
        return trail < m_stationRanges.size() ? m_stationRanges[trail] : std::pair<size_t, size_t>{0, 0};
    }
    // Length of each trail's polyline, metres.
    const std::vector<float>& TrailLengths() const { return m_lengths; }

    struct Sample
    {
        float track = 0.f; // 0..1: 1 inside core, 0 past edge
        float share = 0.f; // track times the trail's strength
        float metres = std::numeric_limits<float>::infinity(); // to the nearest centre line
        int trail = -1;    // the trail giving the share
        // Road space of the winning segment (roads only): across + right of
        // the road's direction, along from its first point.
        float across = 0.f, along = 0.f;
        // Road paint at full resolution: 0..1 coverage and its colour
        // (0 white, 1 yellow).
        float paint = 0.f;
        int paintColour = 0;
        // Sidewalk (TerrainTrail::sidewalkLeft/Right): 0..1 past every
        // roadbed, and its paint layer (-1: none).
        float sidewalk = 0.f;
        int sidewalkLayer = -1;
    };
    // The track at a position (manager space), as the shader shades it at
    // full resolution (no paint rules, no pixel footprint, no wear).
    Sample Evaluate(float x, float z) const;
    float Distance(float x, float z) const { return Evaluate(x, z).metres; }
    // The ground a track or sidewalk takes (grass keeps off both).
    float Share(float x, float z) const
    {
        const Sample sample = Evaluate(x, z);
        return std::max(sample.share, sample.sidewalk);
    }

    // Sinks a cell's heights (vertex grid at origin, spacing cellWidth x
    // cellDepth) by each trail's depth times its share and the crossable
    // share of the vertex's paint (weights: layerCount per vertex). True when
    // a height changed.
    bool Carve(float originX, float originZ, int countX, int countY, float cellWidth, float cellDepth,
        const std::vector<float>& weights, size_t layerCount, std::vector<float>& heights) const override;
    // Whether any carving trail reaches the rectangle [low, high] (x, z).
    bool CarvesArea(glm::vec2 low, glm::vec2 high) const override;

    // The renderer's copy: one RGBA32F texture of `width` texels per row.
    // Texels [0, (bins + 4) / 4): each bin's first list entry, four bins per
    // texel, row-major, with one more start after the last bin (a bin's
    // entries run to the next bin's start); then the list (segment indices,
    // four per texel); then four texels per segment: (a.x, a.y, b.x, b.y),
    // (core, edge, strength, layer * 64 + crossable mask), (far colour, 0),
    // (arc start, road record texel, station texel, station texel; 0: none);
    // a junction fill has core -1, c.x in the far colour's w, (c.y, 0,
    // centre) in the last texel (no road record);
    // a gore fill has its road's record texel in place of 0;
    // then each road's record (RoadRecordTexels, one texel per line, one
    // per stall stretch: from, to, side, length) and the stations (s, clear, sides, 0). Integers are stored as float values.
    static constexpr uint32_t SegmentTexels = 4;
    // The 7th: parking widths (left0, right0, left1, right1); the 8th: gore
    // chevron spacing, chevron width, border line width.
    static constexpr uint32_t RoadRecordTexels = 8;
    struct GpuLayout
    {
        std::vector<float> texels; // RGBA per texel
        uint32_t width = 0, height = 0;
        glm::vec4 grid{0.f};       // origin x, origin z, 1 / bin size, bins x
        glm::uvec4 keys{0u};       // bins z, list offset, segment offset, texture width
    };
    GpuLayout PackGpu(const glm::vec3* layerFarColors, size_t layerColorCount) const;
    // Each trail's road record texel in PackGpu's layout (0: no road): what a
    // deck's mesh carries to draw its road's markings.
    std::vector<uint32_t> RecordTexels() const;

private:
    void FindStations();
    void BuildBins();

    std::vector<TerrainTrail> m_trails;
    std::vector<float> m_lengths;
    std::vector<Segment> m_segments;
    std::vector<Station> m_stations;
    std::vector<Station> m_junctionStations;
    std::vector<std::pair<size_t, size_t>> m_stationRanges;   // per trail (StationRange)
    glm::vec2 m_origin{0.f};
    float m_binSize = BinSize;
    int m_binsX = 0, m_binsZ = 0;
    std::vector<uint32_t> m_binStart; // binsX * binsZ + 1 offsets into m_binList
    std::vector<uint32_t> m_binList;
    uint64_t m_signature = 0;
    float m_junctionRadius = 0.f;
    std::shared_ptr<const RoadCurbParts> m_curbParts;
    bool m_gradedDepths = false;   // roads of different carve depths (CarveDepthAt grades)
};

// Road paint at a point in road space (CPU twin of Object.hlsl
// TerrainRoadPaint, without the pixel footprint and wear): coverage 0..1 and
// colour (0 white, 1 yellow). stations: up to two, null for none.
float TerrainRoadPaint(const TerrainRoadSurface& road, float length, float across, float along,
    const TerrainTrailNetwork::Station* stationA, const TerrainTrailNetwork::Station* stationB, int& colour);
// Gore paint at p in a gore fill (CPU twin of Object.hlsl TerrainGorePaint):
// the triangle meet, a, b (meet where the road edges join, a and b the curb
// arc's tangent points); 0..1 coverage, white.
float TerrainGorePaint(const TerrainRoadSurface& road, glm::vec2 meet, glm::vec2 a, glm::vec2 b, glm::vec2 p);
}
