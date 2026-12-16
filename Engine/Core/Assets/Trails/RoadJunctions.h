#pragma once

#include "Trails/TerrainTrails.h"

#include <array>
#include <unordered_set>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

// The edge geometry of a trail network's roads: the lines along their roadbeds
// and round their junction corners, and the roadbed each corner's arc adds
// (which the network build paves).
namespace Engine::Components
{
// A curb line: a connected polyline along
// road edges and around junction corners (manager space x, z), with the
// direction toward the sidewalk at each point, and the road's carve depth
// and soft edge there (the curb's face spans the carve, its top apron the
// soft edge's ramp). Closed lines go round a block.
struct RoadCurbLine
{
    std::vector<glm::vec2> points;
    std::vector<glm::vec2> toSidewalk; // unit, per point
    std::vector<float> depth, apron;   // per point
    bool closed = false;
};

// The curb lines of every road in a trail network: each road side along its
// roadbed edge, stopping at junctions, where neighbouring arms join with an
// arc of cornerRadius tangent to both edges (arms nearly opposite, the far
// side of a T, and bends where two roads meet end to end join straight).
// Junction nodes whose areas overlap are merged into one junction. Free road
// ends (capEnds) get a half circle round the roadbed's rounded end. Pieces
// meeting end to end are chained into one line.
std::vector<RoadCurbLine> BuildRoadCurbLines(const TerrainTrailNetwork& network, float cornerRadius = 3.f,
    float arcStep = .5f, bool capEnds = true);

// The roadbed inside each junction corner: the
// triangle from where the two road edges meet to the curb arc's two tangent
// points, less the arc's circle (centre, radius), as BuildRoadCurbLines
// places the corner; with the road it belongs to.
struct RoadJunctionFill
{
    std::array<glm::vec2, 3> triangle;
    glm::vec2 centre{0.f};
    float radius = 0.f;
    uint32_t trail = 0;
    float angle = 0.f;   // radians between the corner's two road edges (a Y's gore is acute)
};
std::vector<RoadJunctionFill> BuildRoadJunctionFills(const TerrainTrailNetwork& network, float cornerRadius = 3.f,
    float arcStep = .5f);

// The junction geometry both of the above come from, computed once: the
// network build keeps it (TerrainTrailNetwork::CurbParts, for its junction
// radius and the default arc step), and BuildRoadCurbLines only chains its
// pieces when the radius and step match.
struct RoadCurbParts
{
    float cornerRadius = 0.f, arcStep = 0.f;
    std::vector<RoadCurbLine> corners, caps, edges;   // unchained pieces (closed false)
    std::vector<RoadJunctionFill> fills;
};
RoadCurbParts BuildRoadCurbParts(const TerrainTrailNetwork& network, float cornerRadius = 3.f, float arcStep = .5f);
// The parts' pieces chained into curb lines (caps included with capEnds).
std::vector<RoadCurbLine> ChainRoadCurbLines(const RoadCurbParts& parts, bool capEnds = true);
// Joins open curb ends within reach of each other (BuildRoadCurbLines does it;
// reach is under half the narrowest roadbed, so no road runs through a joined gap): what is left of
// junctions whose corners do not quite meet (a median's nose between two
// roadways, a corner past a bend), sub-metre gaps in the city. Gaps up to
// alongReach join when the gap runs along a curbed roadbed's edge (within
// alongTolerance of it, not into an uncurbed bed): curbs cut a few metres apart
// on another road's edge at a busy junction. caps: free-end caps whose half
// circles count as roadbed (as for CutRoadCurbsInRoadbeds).
void HealRoadCurbGaps(const TerrainTrailNetwork& network, std::vector<RoadCurbLine>& lines, float reach = 2.5f,
    const std::vector<RoadCurbLine>* caps = nullptr, float alongReach = 8.f, float alongTolerance = .5f);
// Cuts curb lines where they run more than margin metres into another curbed
// road's roadbed (roadways overlapping: a narrow street drawn over an
// avenue, two roads sharing a stretch), so each road's curb ends on the
// other's edge and HealRoadCurbGaps joins them round the union of the beds.
// Uncurbed roads (highways, ramps) cut nothing: curbs end at them.
// BuildRoadCurbLines does it between chaining and healing. sources: each
// result line's line index; cutEnds: each cut end made, with its cut's key
// (line index << 32 | the cut's ordinal along the line); caps: free-end caps
// (RoadCurbParts::caps) whose half circles count as roadbed; keepCuts: cuts
// (keys) left undone.
void CutRoadCurbsInRoadbeds(const TerrainTrailNetwork& network, std::vector<RoadCurbLine>& lines, float margin = .1f,
    std::vector<uint32_t>* sources = nullptr, std::vector<std::pair<glm::vec2, uint64_t>>* cutEnds = nullptr,
    const std::vector<RoadCurbLine>* caps = nullptr, const std::unordered_set<uint64_t>* keepCuts = nullptr);
}
