#include "Core/Components/Terrain/Roads/RoadCurbs.h"

#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Physics/MeshObjectCollider.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/Json.h"
#include "Core/Serialization/SceneSerializer.h"

#include <algorithm>
#include <chrono>
#include <climits>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <glm/gtc/constants.hpp>
#include <unordered_map>
#include <unordered_set>

namespace Engine::Components
{
namespace
{
struct RoadComponentRegistration
{
    RoadComponentRegistration() { Engine::Serialization::RegisterComponentType<RoadCurbs>("RoadCurbs"); }
} registration;

glm::vec2 Unit(glm::vec2 v, glm::vec2 fallback = {1.f, 0.f})
{
    const float length = glm::length(v);
    return length > 1.e-6f ? v / length : fallback;
}
glm::vec2 Left(glm::vec2 u) { return {-u.y, u.x}; }   // counter-clockwise (x east, z north)
float Cross(glm::vec2 a, glm::vec2 b) { return a.x * b.y - a.y * b.x; }

// A road's polyline with arc lengths.
struct Polyline
{
    const std::vector<glm::vec2>* points = nullptr;
    std::vector<float> arcs;
    float length = 0.f;
    explicit Polyline(const std::vector<glm::vec2>& p) : points(&p)
    {
        arcs.assign(p.size(), 0.f);
        for (size_t i = 1; i < p.size(); ++i) arcs[i] = arcs[i - 1] + glm::length(p[i] - p[i - 1]);
        length = arcs.empty() ? 0.f : arcs.back();
    }
    // Position and direction at s (segment direction; at a vertex, the
    // segment after it, or before it at the end).
    void At(float s, glm::vec2& position, glm::vec2& direction) const
    {
        const auto& p = *points;
        const size_t count = p.size();
        size_t i = std::upper_bound(arcs.begin(), arcs.end(), s) - arcs.begin();
        i = std::clamp<size_t>(i, 1, count - 1);
        const float span = arcs[i] - arcs[i - 1];
        const float t = span > 0.f ? std::clamp((s - arcs[i - 1]) / span, 0.f, 1.f) : 0.f;
        position = glm::mix(p[i - 1], p[i], t);
        direction = Unit(p[i] - p[i - 1]);
    }
};

struct Piece
{
    std::vector<glm::vec2> points, toSidewalk;
    std::vector<float> depth, apron;
    void Add(glm::vec2 p, glm::vec2 w, float d, float a)
    {
        if (!points.empty() && glm::length(points.back() - p) < 1.e-3f) return;
        points.push_back(p); toSidewalk.push_back(w); depth.push_back(d); apron.push_back(a);
    }
    void Reverse()
    {
        std::reverse(points.begin(), points.end()); std::reverse(toSidewalk.begin(), toSidewalk.end());
        std::reverse(depth.begin(), depth.end()); std::reverse(apron.begin(), apron.end());
    }
};

// A road arm at a node: the road leaving the node in direction u from its
// centre line point origin, half-width h; sign +1 the part after s, -1 before.
struct Arm
{
    uint32_t trail = 0;
    float s = 0.f;
    int sign = 1;
    glm::vec2 origin{0.f}, u{0.f};
    float h = 0.f;
    float angle = 0.f;
    bool pseudo = false;   // another road's edge a corner runs along (not an arm of its own)
};

// Points by grid cell, for finding the ones near a point (nodes, chain ends).
class PointGrid
{
public:
    explicit PointGrid(float cell) : m_cell(cell) {}
    void Add(glm::vec2 p, uint32_t value) { m_cells[Key(Cell(p.x), Cell(p.y))].push_back({p, value}); }
    // Calls visit(value, point) for points within radius (radius <= cell);
    // stops when it returns true.
    template<typename Visit> bool Near(glm::vec2 p, float radius, Visit&& visit) const
    {
        const int cx = Cell(p.x), cz = Cell(p.y);
        for (int z = cz - 1; z <= cz + 1; ++z)
            for (int x = cx - 1; x <= cx + 1; ++x)
                if (auto it = m_cells.find(Key(x, z)); it != m_cells.end())
                    for (const auto& [q, value] : it->second)
                        if (glm::length(q - p) <= radius && visit(value, q)) return true;
        return false;
    }
private:
    int Cell(float v) const { return int(std::floor(v / m_cell)); }
    static int64_t Key(int x, int z) { return (int64_t(x) << 32) ^ int64_t(uint32_t(z)); }
    float m_cell;
    std::unordered_map<int64_t, std::vector<std::pair<glm::vec2, uint32_t>>> m_cells;
};
}

namespace
{
RoadCurbLine ToLine(Piece&& piece)
{
    RoadCurbLine line;
    line.points = std::move(piece.points);
    line.toSidewalk = std::move(piece.toSidewalk);
    line.depth = std::move(piece.depth);
    line.apron = std::move(piece.apron);
    return line;
}

Piece ToPiece(const RoadCurbLine& line)
{
    Piece piece;
    piece.points = line.points; piece.toSidewalk = line.toSidewalk;
    piece.depth = line.depth; piece.apron = line.apron;
    return piece;
}
}

RoadCurbParts BuildRoadCurbParts(const TerrainTrailNetwork& network, float cornerRadius, float arcStep)
{
    RoadCurbParts parts;
    parts.cornerRadius = cornerRadius;
    parts.arcStep = arcStep;
    std::vector<RoadJunctionFill>* fillsOut = &parts.fills;
    const auto& trails = network.Trails();
    std::vector<std::unique_ptr<Polyline>> lines(trails.size());
    for (size_t i = 0; i < trails.size(); ++i)
        if (trails[i].road && trails[i].points.size() >= 2) lines[i] = std::make_unique<Polyline>(trails[i].points);
    const auto halfWidth = [&](uint32_t trail, float s)
    {
        const auto& road = *trails[trail].road;
        const float u = lines[trail]->length > 0.f ? std::clamp(s / lines[trail]->length, 0.f, 1.f) : 0.f;
        return glm::mix(road.halfWidth0, road.halfWidth1, u);
    };
    // The carve depth at a curb point: the road's, or deeper where it grades
    // toward a deeper road (TerrainTrailNetwork::CarveDepthAt).
    const auto depthAt = [&](uint32_t trail, glm::vec2 p) { return network.CarveDepthAt(trail, p); };
    const auto apronOf = [&](uint32_t trail) { return std::max(trails[trail].edge - trails[trail].core, 0.f); };
    const auto makeArm = [&](uint32_t trail, float s, int sign)
    {
        Arm arm;
        arm.trail = trail; arm.s = s; arm.sign = sign;
        glm::vec2 direction;
        lines[trail]->At(s, arm.origin, direction);
        arm.h = halfWidth(trail, s);
        arm.u = direction * float(sign);
        arm.angle = std::atan2(arm.u.y, arm.u.x);
        return arm;
    };

    // Nodes: junction stations clustered by position, then road ends that meet
    // other road ends (bends, a road in pieces).
    struct Node { glm::vec2 position; std::vector<Arm> arms; };
    std::vector<Node> nodes;
    const float nodeReach = TerrainTrailNetwork::JoinDistance + 1.f;
    PointGrid nodeGrid(nodeReach);
    const auto nodeAt = [&](glm::vec2 p) -> Node&
    {
        uint32_t found = 0;
        if (nodeGrid.Near(p, nodeReach, [&](uint32_t index, glm::vec2) { found = index; return true; }))
            return nodes[found];
        nodeGrid.Add(p, static_cast<uint32_t>(nodes.size()));
        nodes.push_back({p, {}});
        return nodes.back();
    };
    std::vector<std::vector<bool>> endTaken(trails.size(), std::vector<bool>(2, false));
    for (const auto& station : network.JunctionStations())
    {
        if (!lines[station.trail]) continue;
        glm::vec2 p, d;
        lines[station.trail]->At(station.s, p, d);
        Node& node = nodeAt(p);
        if (station.sides & 1u) node.arms.push_back(makeArm(station.trail, station.s, -1));
        if (station.sides & 2u) node.arms.push_back(makeArm(station.trail, station.s, 1));
        if (station.s < TerrainTrailNetwork::JoinDistance) endTaken[station.trail][0] = true;
        if (station.s > lines[station.trail]->length - TerrainTrailNetwork::JoinDistance) endTaken[station.trail][1] = true;
    }
    // Junction nodes whose areas overlap are one junction (a shallow crossing
    // of two avenues with a street through it a few metres off: each pair of
    // roads meets at its own station, and corners built per pair cut across
    // the third road). Merged, each road keeps its outermost arm each way;
    // between them its edges lie inside the junction.
    {
        // A road with an end at each of two nodes (a connector between
        // parallel roadways, a cross street's piece over a median) links
        // them; its width is not either junction's reach toward the other.
        // Counted, a 12 m wide connector merged its two ends' junctions, and
        // its arms pointed into the merged one from both sides (city,
        // 2026-12-03).
        const auto atRoadEnd = [&](const Arm& arm)
        {
            return arm.s < TerrainTrailNetwork::JoinDistance ||
                arm.s > lines[arm.trail]->length - TerrainTrailNetwork::JoinDistance;
        };
        const auto widest = [&](const Node& node, const Node* other = nullptr)
        {
            float h = 0.f;
            for (const auto& arm : node.arms)
            {
                bool link = false;
                if (other && atRoadEnd(arm))
                    for (const auto& distant : other->arms)
                        link = link || (distant.trail == arm.trail && atRoadEnd(distant) &&
                            std::abs(distant.s - arm.s) > 2.f * TerrainTrailNetwork::JoinDistance);
                if (!link) h = std::max(h, arm.h);
            }
            return h;
        };
        constexpr float MergeReach = 32.f;
        std::vector<uint32_t> parent(nodes.size());
        for (uint32_t i = 0; i < parent.size(); ++i) parent[i] = i;
        const auto root = [&](uint32_t i)
        {
            while (parent[i] != i) i = parent[i] = parent[parent[i]];
            return i;
        };
        PointGrid grid(MergeReach);
        for (uint32_t i = 0; i < nodes.size(); ++i)
        {
            grid.Near(nodes[i].position, MergeReach, [&](uint32_t j, glm::vec2 q)
            {
                const float reach = widest(nodes[i], &nodes[j]) + widest(nodes[j], &nodes[i]);
                if (glm::length(q - nodes[i].position) < std::min(reach, MergeReach))
                    parent[root(i)] = root(j);
                return false;
            });
            grid.Add(nodes[i].position, i);
        }
        std::vector<Node> merged;
        std::unordered_map<uint32_t, uint32_t> mergedIndex;
        std::vector<int> members;
        for (uint32_t i = 0; i < nodes.size(); ++i)
        {
            const uint32_t r = root(i);
            auto [it, added] = mergedIndex.try_emplace(r, static_cast<uint32_t>(merged.size()));
            if (added) { merged.push_back({glm::vec2(0.f), {}}); members.push_back(0); }
            Node& target = merged[it->second];
            target.position += nodes[i].position;
            ++members[it->second];
            for (const Arm& arm : nodes[i].arms)
            {
                // The road's arm this way already there: keep the outer one.
                auto same = std::find_if(target.arms.begin(), target.arms.end(),
                    [&](const Arm& other) { return other.trail == arm.trail && other.sign == arm.sign; });
                if (same == target.arms.end()) target.arms.push_back(arm);
                else if ((arm.s - same->s) * float(arm.sign) > 0.f) *same = arm;
            }
        }
        for (size_t k = 0; k < merged.size(); ++k) merged[k].position /= float(members[k]);
        nodes = std::move(merged);
    }
    // Road ends at no junction and meeting no other road end: the curb goes
    // round the roadbed's rounded end.
    std::vector<Arm> freeEnds;
    {
        std::vector<Node> ends;
        PointGrid endGrid(TerrainTrailNetwork::JoinDistance);
        for (uint32_t trail = 0; trail < trails.size(); ++trail)
        {
            if (!lines[trail]) continue;
            for (int end = 0; end < 2; ++end)
            {
                if (endTaken[trail][end]) continue;
                const float s = end ? lines[trail]->length : 0.f;
                const Arm arm = makeArm(trail, s, end ? -1 : 1);
                uint32_t found = 0;
                if (endGrid.Near(arm.origin, TerrainTrailNetwork::JoinDistance,
                        [&](uint32_t index, glm::vec2) { found = index; return true; }))
                    ends[found].arms.push_back(arm);
                else
                {
                    endGrid.Add(arm.origin, static_cast<uint32_t>(ends.size()));
                    ends.push_back({arm.origin, {arm}});
                }
            }
        }
        for (auto& node : ends)
        {
            if (node.arms.size() >= 2) nodes.push_back(std::move(node));
            else freeEnds.push_back(node.arms.front());
        }
    }

    // Cuts along each road side (0 right, 1 left): excluded [from, to] ranges.
    std::vector<std::array<std::vector<std::pair<float, float>>, 2>> cuts(trails.size());
    const auto edgeSide = [](const Arm& arm, bool leftOfArm)
    {
        // An arm along the road (after): its left is the road's left (1).
        // Against it (before): its left is the road's right (0).
        return (arm.sign > 0) == leftOfArm ? 1 : 0;
    };
    // Where each road side's curb stops at a node: the corner's tangent point
    // on the arm after the node (the curb resumes past it) and on the arm
    // before it (the curb runs up to it). A corner may lie behind its arm's
    // start (an obtuse corner, or an arm of a merged junction that starts
    // past the corner), so t may be negative.
    struct Stops
    {
        bool before = false, after = false;
        float sBefore = 0.f, sAfter = 0.f;
    };
    std::map<std::pair<uint32_t, int>, Stops> stops;
    const auto stop = [&](const Arm& arm, bool leftOfArm, float t)
    {
        Stops& entry = stops[{arm.trail, edgeSide(arm, leftOfArm)}];
        const float s = arm.s + float(arm.sign) * t;
        if (arm.sign > 0) { entry.after = true; entry.sAfter = s; }
        else { entry.before = true; entry.sBefore = s; }
    };
    // A road side's curb point at s (clamped to the road), as the edge pieces
    // place it: the polyline point plus the half-width across, mitred at an
    // inner vertex. Corners end on it, so they chain with the edge pieces
    // even where the road bends within a corner's reach of the node.
    const auto edgeAt = [&](uint32_t trail, int side, float s, glm::vec2& toSidewalk)
    {
        const auto& line = *lines[trail];
        s = std::clamp(s, 0.f, line.length);
        glm::vec2 p, d;
        line.At(s, p, d);
        glm::vec2 right(d.y, -d.x);
        float scale = 1.f;
        for (size_t i = 1; i + 1 < line.arcs.size(); ++i)
            if (std::abs(line.arcs[i] - s) < 1.e-3f)
            {
                const glm::vec2 d0 = Unit((*line.points)[i] - (*line.points)[i - 1]);
                const glm::vec2 d1 = Unit((*line.points)[i + 1] - (*line.points)[i]);
                const glm::vec2 r0(d0.y, -d0.x), r1(d1.y, -d1.x);
                right = Unit(r0 + r1, r1);
                scale = 1.f / std::max(glm::dot(right, r1), .3f);
                break;
            }
        const float sign = side == 0 ? 1.f : -1.f;   // right: +across
        toSidewalk = right * sign;
        return p + right * sign * halfWidth(trail, s) * scale;
    };
    const float radius = std::max(cornerRadius, 0.f);
    // Metres a point lies inside a road's bed (negative outside).
    const auto inside = [&](uint32_t trail, glm::vec2 p)
    {
        const auto& line = *lines[trail];
        const auto& points = *line.points;
        float best = 1.e30f, bestS = 0.f;
        for (size_t i = 1; i < points.size(); ++i)
        {
            const glm::vec2 ab = points[i] - points[i - 1];
            const float span = glm::dot(ab, ab);
            const float t = span > 0.f ? std::clamp(glm::dot(p - points[i - 1], ab) / span, 0.f, 1.f) : 0.f;
            const float distance = glm::length(p - (points[i - 1] + ab * t));
            if (distance < best) { best = distance; bestS = line.arcs[i - 1] + t * std::sqrt(span); }
        }
        return halfWidth(trail, bestS) - best;
    };
    // Metres p lies off a road's edge (either way), from its nearest point on
    // the centre line; when that is the road's end, 0 within its half-width
    // and a corner's radius (the junction round it), else the distance.
    const auto offEdge = [&](uint32_t trail, glm::vec2 p)
    {
        const auto& line = *lines[trail];
        const auto& points = *line.points;
        float best = 1.e30f, bestS = 0.f;
        bool pastEnd = false;
        for (size_t i = 1; i < points.size(); ++i)
        {
            const glm::vec2 ab = points[i] - points[i - 1];
            const float span = glm::dot(ab, ab);
            if (span <= 0.f) continue;
            const float raw = glm::dot(p - points[i - 1], ab) / span, t = std::clamp(raw, 0.f, 1.f);
            const float distance = glm::length(p - (points[i - 1] + ab * t));
            if (distance < best)
            {
                best = distance;
                bestS = line.arcs[i - 1] + t * std::sqrt(span);
                pastEnd = (raw < 0.f && i == 1) || (raw > 1.f && i + 1 == points.size());
            }
        }
        if (best >= 1.e29f) return 0.f;
        if (pastEnd) return best <= halfWidth(trail, bestS) + radius ? 0.f : best;
        return std::abs(halfWidth(trail, bestS) - best);
    };
    const auto ccw = [](glm::vec2 from, glm::vec2 to)
    {
        float angle = std::atan2(Cross(from, to), glm::dot(from, to));
        return angle < 0.f ? angle + glm::two_pi<float>() : angle;
    };
    // A corner from a's left edge to b's right edge (alpha: b's direction
    // counter-clockwise from a's): an arc of `radius` tangent to both, its
    // tangent points ta and tb along the arms. Where the edges meet inside a
    // third road of the junction (a shallow crossing: the boundary runs along
    // that road's edge between them), two corners round that road's facing
    // edge instead, joined along it.
    // Metres from an arm's node to the next junction station along its road
    // in the arm's direction (no limit without one).
    const auto roomTo = [&](const Arm& arm)
    {
        float room = 1.e9f;
        const auto& stations = network.JunctionStations();
        auto k = std::lower_bound(stations.begin(), stations.end(), arm.trail,
            [](const TerrainTrailNetwork::Station& station, uint32_t trail) { return station.trail < trail; });
        for (; k != stations.end() && k->trail == arm.trail; ++k)
        {
            const float d = (k->s - arm.s) * float(arm.sign);
            if (d > TerrainTrailNetwork::JoinDistance) room = std::min(room, d);
        }
        return room;
    };
    // A corner with a road without curbs: the fill keeps its arc, but the
    // curbed road's curb runs on to where the two edges meet (the highway's
    // edge) instead of stopping at the arc's tangent point, metres short.
    bool sharpStops = false;
    const auto corner = [&](auto&& self, const auto& node, const Arm& a, const Arm& b, float alpha, int level,
        float apron, Piece& piece, float& ta, float& tb) -> void
    {
        const glm::vec2 na = Left(a.u), nb = Left(b.u);
        const glm::vec2 edgeA = a.origin + na * a.h, edgeB = b.origin - nb * b.h;
        const float denominator = Cross(a.u, b.u);
        const glm::vec2 w = edgeB - edgeA;
        const float tA = Cross(w, b.u) / denominator;
        const float tB = Cross(w, a.u) / denominator;
        if (level < 2)
        {
            const glm::vec2 meet = edgeA + a.u * tA;
            const Arm* deepest = nullptr;
            float depthInside = .01f;
            for (const Arm& c : node.arms)
            {
                if (c.trail == a.trail || c.trail == b.trail) continue;
                const float d = inside(c.trail, meet);
                if (d > depthInside) { depthInside = d; deepest = &c; }
            }
            if (deepest)
            {
                // c's edge facing the corner's sidewalk.
                const glm::vec2 out = Unit(na - nb, na);
                const glm::vec2 m = glm::dot(Left(deepest->u), out) >= 0.f ? Left(deepest->u) : -Left(deepest->u);
                Arm asB = *deepest, asA = *deepest;
                asB.pseudo = asA.pseudo = true;
                asB.u = Left(m);    // its right edge: origin + m * h
                asA.u = -Left(m);   // its left edge: origin + m * h
                const float alpha1 = ccw(a.u, asB.u), alpha2 = ccw(asA.u, b.u);
                const float limit = glm::radians(5.f);
                if (alpha1 > limit && alpha1 < glm::pi<float>() - limit && alpha2 > limit &&
                    alpha2 < glm::pi<float>() - limit)
                {
                    // Only where both touch c's edge near the node: the edge
                    // is taken straight from there, and two roads running
                    // nearly along c met it tens of metres out, where c had
                    // curved away (a 97 m join along c's centre line; city,
                    // 2026-12-10). Else the plain corner below, and the curb
                    // it leaves in c's bed is cut there.
                    Piece both = piece;
                    const size_t fills = fillsOut ? fillsOut->size() : 0;
                    float t1 = 0.f, t2 = 0.f, bothA = ta, bothB = tb;
                    self(self, node, a, asB, alpha1, level + 1, apron, both, bothA, t1);
                    self(self, node, asA, b, alpha2, level + 1, apron, both, t2, bothB);
                    // The join between the touch points, on c's real edge
                    // (within 1 m: 0.5 and 2 m left more curb in beds).
                    const glm::vec2 from = asB.origin - Left(asB.u) * asB.h + asB.u * t1;
                    const glm::vec2 to = asA.origin + Left(asA.u) * asA.h + asA.u * t2;
                    const int samples = std::max(2, int(std::ceil(glm::length(to - from) / 2.f)));
                    bool onEdge = true;
                    for (int k = 0; k <= samples && onEdge; ++k)
                        onEdge = offEdge(deepest->trail, glm::mix(from, to, float(k) / float(samples))) <= 1.f;
                    if (onEdge)
                    {
                        piece = std::move(both);
                        ta = bothA;
                        tb = bothB;
                        return;
                    }
                    if (fillsOut) fillsOut->resize(fills);
                }
            }
        }
        // The radius, smaller where a road reaches its next junction within
        // the corner's reach: each corner keeps to the first half of the way
        // (a cross street over a divided avenue's median: the two corners on
        // the median's end meet in a round nose instead of crossing).
        float r = radius;
        const float half = std::tan(alpha * .5f);
        if (!a.pseudo) r = std::min(r, std::max(roomTo(a) * .5f - tA, 0.f) * half);
        if (!b.pseudo) r = std::min(r, std::max(roomTo(b) * .5f - tB, 0.f) * half);
        r = std::max(r, .05f);
        const float tangent = r / half;
        ta = sharpStops ? std::max(tA, 0.f) : tA + tangent;
        tb = sharpStops ? std::max(tB, 0.f) : tB + tangent;
        const glm::vec2 pa = edgeA + a.u * (tA + tangent), pb = edgeB + b.u * (tB + tangent);
        const glm::vec2 centre = pa + na * r;
        // The ends on the roads' real edges (see edgeAt).
        // Only a near one: a tangent point past a short road's end clamps to
        // its end, far from the arc, and drew long spikes.
        glm::vec2 unused;
        glm::vec2 endA = a.pseudo ? pa : edgeAt(a.trail, edgeSide(a, true), a.s + float(a.sign) * (tA + tangent), unused);
        glm::vec2 endB = b.pseudo ? pb : edgeAt(b.trail, edgeSide(b, false), b.s + float(b.sign) * (tB + tangent), unused);
        if (glm::length(endA - pa) > 12.f) endA = pa;
        if (glm::length(endB - pb) > 12.f) endB = pb;
        const float angleA = std::atan2(pa.y - centre.y, pa.x - centre.x);
        float angleB = std::atan2(pb.y - centre.y, pb.x - centre.x);
        // From pa to pb the short way round.
        float sweep = angleB - angleA;
        while (sweep > glm::pi<float>()) sweep -= glm::two_pi<float>();
        while (sweep < -glm::pi<float>()) sweep += glm::two_pi<float>();
        const int steps = std::max(2, int(std::ceil(std::abs(sweep) * r / std::max(arcStep, .05f))));
        for (int i = 0; i <= steps; ++i)
        {
            const float angle = angleA + sweep * float(i) / steps;
            const glm::vec2 p = i == 0 ? endA : i == steps ? endB
                : centre + glm::vec2(std::cos(angle), std::sin(angle)) * r;
            piece.Add(p, Unit(centre - p, na), std::max(depthAt(a.trail, p), depthAt(b.trail, p)), apron);
        }
        // The roadbed between the arc and where the two edges meet: that
        // point and the tangent points, less the arc's circle (none for a
        // corner so shallow that the point lies far off).
        if (fillsOut)
        {
            const glm::vec2 meet = edgeA + a.u * tA;
            if (glm::length(meet - centre) < 60.f)
                fillsOut->push_back({{meet, pa, pb}, centre, r, a.pseudo ? b.trail : a.trail, alpha});
        }
    };
    for (auto& node : nodes)
    {
        stops.clear();
        auto& arms = node.arms;
        std::sort(arms.begin(), arms.end(), [](const Arm& a, const Arm& b) { return a.angle < b.angle; });
        // Arms leaving the same way side by side (a divided avenue's two
        // roadways at a merged junction): counter-clockwise, the right one
        // first. By a fraction of a degree either could come first, and the
        // wrong order gave the left one's outer side a stop with no partner,
        // which cut its curb from the road's start to here (city, 2026-12-03).
        for (int pass = 0; pass < 2; ++pass)
            for (size_t k = 0; k + 1 < arms.size(); ++k)
            {
                Arm& a = arms[k];
                Arm& b = arms[k + 1];
                if (b.angle - a.angle < glm::radians(5.f) && glm::dot(a.u, b.u) > 0.f &&
                    Cross(a.u, b.origin - a.origin) < 0.f)
                    std::swap(a, b);
            }
        for (size_t k = 0; k < arms.size(); ++k)
        {
            const Arm& a = arms[k];
            const Arm& b = arms[(k + 1) % arms.size()];
            float alpha = b.angle - a.angle;
            if (k + 1 == arms.size()) alpha += glm::two_pi<float>();
            if (arms.size() == 1) continue;
            const glm::vec2 na = Left(a.u), nb = Left(b.u);
            const glm::vec2 edgeA = a.origin + na * a.h;   // a's left edge, toward b
            const glm::vec2 edgeB = b.origin - nb * b.h;   // b's right edge, toward a
            Piece piece;
            const float apron = .5f * (apronOf(a.trail) + apronOf(b.trail));
            const bool curbed = trails[a.trail].road->curbs && trails[b.trail].road->curbs;
            // Each arm as it leaves the junction: the chord from the
            // node to where it is past the other roads' beds and the
            // corner, not the segment at the node (a centre line bending
            // inside the junction laid the corner along the bend's short
            // piece; city, 2026-12-03). Unchanged on a straight road.
            const auto leaving = [&](const Arm& arm)
            {
                float others = 0.f;
                for (const Arm& other : arms)
                    if (other.trail != arm.trail) others = std::max(others, other.h);
                const auto& line = *lines[arm.trail];
                const float ahead = std::clamp(arm.s + float(arm.sign) * (others + radius + 1.f), 0.f, line.length);
                Arm chord = arm;
                if (std::abs(ahead - arm.s) < 1.f) return chord;
                glm::vec2 p, unused;
                line.At(ahead, p, unused);
                chord.u = Unit(p - arm.origin, arm.u);
                chord.angle = std::atan2(chord.u.y, chord.u.x);
                return chord;
            };
            const Arm ca = leaving(a), cb = leaving(b);
            const float chordAlpha = ccw(ca.u, cb.u);
            // Same way by both the arms at the node and their chords: a road
            // bending at the node read 5 degrees from a road leaving 20
            // degrees off it, and the island between them lost its nose
            // (city, 2026-12-03). Only where a road bends at the node (its
            // chord off its segment).
            const float bendCos = std::cos(glm::radians(5.f));
            const bool bends = glm::dot(a.u, ca.u) < bendCos || glm::dot(b.u, cb.u) < bendCos;
            const bool chordSameWay = !bends || chordAlpha < glm::radians(15.f) ||
                chordAlpha > glm::two_pi<float>() - glm::radians(15.f);
            if ((alpha < glm::radians(8.f) && chordSameWay) ||
                std::abs(Cross(a.u, b.u)) < 1.e-4f && alpha < glm::pi<float>() && chordSameWay)
            {
                // Two arms leaving the same way (overlapping roads): no
                // sidewalk between them, no corner (its maths divides by zero).
                // Within 8 degrees: a corner's tangent runs radius / tan(alpha
                // / 2) along the arms, hundreds of metres at 1.3 degrees (a
                // road and the short piece continuing it across a wide
                // avenue), and cut the road's curb that far (city, 2026-12-03).
                stop(a, true, 0.f);
                stop(b, false, 0.f);
            }
            else if (alpha < glm::radians(170.f))
            {
                float ta = 0.f, tb = 0.f;
                sharpStops = !curbed;
                if (chordAlpha > glm::radians(1.f) && chordAlpha < glm::radians(170.f))
                    corner(corner, node, ca, cb, chordAlpha, 0, apron, piece, ta, tb);
                else if (alpha > glm::radians(1.f))
                    corner(corner, node, a, b, alpha, 0, apron, piece, ta, tb);
                // (Neither: parallel at the node, apart past it; no corner.)
                // A corner made only because the chords part (the arms leave
                // within 8 degrees) stands only if it fits before both roads'
                // next junctions; else they leave the same way as before (a
                // corner along a cross road to its next junction cut that
                // stretch's curb).
                if (alpha < glm::radians(8.f) && (ta > roomTo(a) || tb > roomTo(b)))
                {
                    piece = Piece{};
                    ta = tb = 0.f;
                }
                stop(a, true, ta);
                stop(b, false, tb);
            }
            else
            {
                // Nearly opposite or wider apart: a straight join between the
                // two edges where they reach the node.
                const float depth = std::max(depthAt(a.trail, edgeA), depthAt(b.trail, edgeB));
                piece.Add(edgeA, na, depth, apron);
                piece.Add(edgeB, Unit(-nb), depth, apron);
                stop(a, true, 0.f);
                stop(b, false, 0.f);
            }
            // A corner with a road without curbs (a highway or ramp) stops
            // the other road's curb there without a piece.
            if (curbed && piece.points.size() >= 2) parts.corners.push_back(ToLine(std::move(piece)));
        }
        // Each side's curb is cut between its stops (from the road's start
        // when it begins at the node, to its end when it ends there).
        for (const auto& [key, entry] : stops)
        {
            const float low = entry.before ? entry.sBefore : -1.f;
            const float high = entry.after ? entry.sAfter : lines[key.first]->length + 1.f;
            if (low < high) cuts[key.first][key.second].push_back({low, high});
        }
    }

    // Decks (bridges) and tunnels carry no curbs: the deck's parapets and the
    // tunnel's liner edge them (RoadDecks, RoadTunnels).
    for (uint32_t trail = 0; trail < trails.size(); ++trail)
        for (const auto* spans : {&trails[trail].decks, &trails[trail].tunnels, &trails[trail].gaps})
            for (const auto& deck : *spans)
                for (int side = 0; side < 2; ++side) cuts[trail][side].push_back({deck.from, deck.to});

    // Caps round free road ends: a half circle round the end point, from the
    // road's right edge to its left (the roadbed's own rounded end).
    for (const Arm& arm : freeEnds)
    {
        if (!trails[arm.trail].road->curbs) continue;
        const auto within = [&](const std::vector<TerrainTrail::DeckSpan>& spans) {
            return std::any_of(spans.begin(), spans.end(),
                [&](const auto& deck) { return arm.s >= deck.from - .01f && arm.s <= deck.to + .01f; });
        };
        if (within(trails[arm.trail].decks) || within(trails[arm.trail].tunnels))
            continue;   // a deck's or tunnel's free end: the deck or liner closes it
        const glm::vec2 n = Left(arm.u), outward = -arm.u;
        const int steps = std::max(4, int(std::ceil(glm::pi<float>() * arm.h / std::max(arcStep, .05f))));
        Piece piece;
        for (int i = 0; i <= steps; ++i)
        {
            const float angle = glm::pi<float>() * float(i) / float(steps);
            const glm::vec2 radial = n * std::cos(angle) + outward * std::sin(angle);
            const glm::vec2 p = arm.origin + radial * arm.h;
            piece.Add(p, radial, depthAt(arm.trail, p), apronOf(arm.trail));
        }
        parts.caps.push_back(ToLine(std::move(piece)));
    }

    // Edge pieces: each road side minus its cuts.
    for (uint32_t trail = 0; trail < trails.size(); ++trail)
    {
        if (!lines[trail] || !trails[trail].road->curbs) continue;
        const auto& line = *lines[trail];
        for (int side = 0; side < 2; ++side)
        {
            auto ranges = cuts[trail][side];
            std::sort(ranges.begin(), ranges.end());
            float from = 0.f;
            std::vector<std::pair<float, float>> keep;
            for (const auto& [low, high] : ranges)
            {
                if (low > from) keep.push_back({from, low});
                from = std::max(from, high);
            }
            if (from < line.length) keep.push_back({from, line.length});
            for (const auto& [low, high] : keep)
            {
                if (high - low < .02f) continue;
                std::vector<float> stations{low};
                for (float arc : line.arcs)
                    if (arc > low + 1.e-3f && arc < high - 1.e-3f) stations.push_back(arc);
                // A point every 4 m at least: the curb follows the ground
                // between them (and a piece off the loaded ground holds back
                // only its own few metres).
                for (float s = std::ceil(low / 4.f) * 4.f; s < high; s += 4.f) stations.push_back(s);
                stations.push_back(high);
                std::sort(stations.begin(), stations.end());
                Piece piece;
                for (float s : stations)
                {
                    glm::vec2 toSidewalk;
                    const glm::vec2 p = edgeAt(trail, side, s, toSidewalk);
                    piece.Add(p, toSidewalk, depthAt(trail, p), apronOf(trail));
                }
                if (piece.points.size() >= 2) parts.edges.push_back(ToLine(std::move(piece)));
            }
        }
    }
    return parts;
}

std::vector<RoadCurbLine> ChainRoadCurbLines(const RoadCurbParts& parts, bool capEnds)
{
    // Corners, caps, then edges (the order chains start from).
    std::vector<Piece> pieces;
    pieces.reserve(parts.corners.size() + parts.caps.size() + parts.edges.size());
    for (const auto& line : parts.corners) pieces.push_back(ToPiece(line));
    if (capEnds)
        for (const auto& line : parts.caps) pieces.push_back(ToPiece(line));
    for (const auto& line : parts.edges) pieces.push_back(ToPiece(line));

    // Chain pieces meeting end to end (within 3 cm).
    const float join = .03f;
    std::vector<bool> used(pieces.size(), false);
    // Piece ends by position: value = piece * 2 + (1 at its back).
    PointGrid pieceEnds(.5f);
    for (size_t i = 0; i < pieces.size(); ++i)
    {
        pieceEnds.Add(pieces[i].points.front(), static_cast<uint32_t>(i * 2));
        pieceEnds.Add(pieces[i].points.back(), static_cast<uint32_t>(i * 2 + 1));
    }
    const auto findNext = [&](glm::vec2 p, size_t& index, bool& reversed)
    {
        return pieceEnds.Near(p, join, [&](uint32_t value, glm::vec2)
        {
            if (used[value / 2]) return false;
            index = value / 2;
            reversed = (value & 1u) != 0u;
            return true;
        });
    };
    std::vector<RoadCurbLine> result;
    for (size_t start = 0; start < pieces.size(); ++start)
    {
        if (used[start]) continue;
        used[start] = true;
        Piece chain = pieces[start];
        // Grow forward, then backward.
        for (int direction = 0; direction < 2; ++direction)
        {
            size_t index; bool reversed;
            while (findNext(chain.points.back(), index, reversed))
            {
                used[index] = true;
                Piece next = pieces[index];
                if (reversed) next.Reverse();
                for (size_t i = 1; i < next.points.size(); ++i)
                    chain.Add(next.points[i], next.toSidewalk[i], next.depth[i], next.apron[i]);
            }
            chain.Reverse();
        }
        RoadCurbLine line;
        line.closed = chain.points.size() > 2 && glm::length(chain.points.front() - chain.points.back()) <= join;
        if (line.closed)
        {
            chain.points.pop_back(); chain.toSidewalk.pop_back(); chain.depth.pop_back(); chain.apron.pop_back();
        }
        line.points = std::move(chain.points);
        line.toSidewalk = std::move(chain.toSidewalk);
        line.depth = std::move(chain.depth);
        line.apron = std::move(chain.apron);
        result.push_back(std::move(line));
    }
    return result;
}

namespace
{
// How far points lie inside roadbeds (metres past the edge, negative
// outside): the roads' segments (not fills) in a grid of 16 m cells, each
// listing those whose roadbed reaches it, and with curbed, free-end caps (a
// cap as segments.size() + its index). curbed: the curbed roads, else the
// uncurbed ones (highways, ramps).
class RoadbedDepth
{
public:
    RoadbedDepth(const TerrainTrailNetwork& network, const std::vector<RoadCurbLine>* caps, bool curbed)
        : m_network(network)
    {
        const auto& trails = network.Trails();
        const auto& segments = network.Segments();
        std::vector<uint32_t> items;
        glm::vec2 high(-std::numeric_limits<float>::max());
        for (uint32_t i = 0; i < segments.size(); ++i)
        {
            const auto& segment = segments[i];
            if (segment.fill || segment.core <= 0.f) continue;
            const auto& trail = trails[segment.trail];
            if (!trail.road || trail.road->curbs != curbed) continue;
            items.push_back(i);
            m_low = glm::min(m_low, glm::min(segment.a, segment.b) - Reach(segment));
            high = glm::max(high, glm::max(segment.a, segment.b) + Reach(segment));
        }
        if (items.empty()) return;
        if (caps && curbed)
            for (const auto& cap : *caps)
                if (cap.points.size() >= 2)
                    m_discs.push_back({(cap.points.front() + cap.points.back()) * .5f,
                        glm::length(cap.points.back() - cap.points.front()) * .5f});
        m_discBase = uint32_t(segments.size());
        for (uint32_t d = 0; d < m_discs.size(); ++d) items.push_back(m_discBase + d);
        m_countX = int(std::floor((high.x - m_low.x) / kCell)) + 1;
        m_countZ = int(std::floor((high.y - m_low.y) / kCell)) + 1;
        // Cells first counted, then filled (offsets into one list).
        m_start.assign(size_t(m_countX) * m_countZ + 1, 0u);
        for (int pass = 0; pass < 2; ++pass)
        {
            if (pass == 1)
            {
                for (size_t c = 1; c < m_start.size(); ++c) m_start[c] += m_start[c - 1];
                m_list.resize(m_start.back());
            }
            for (uint32_t i : items)
            {
                glm::vec2 a, b;
                float reach;
                if (i >= m_discBase) { a = b = m_discs[i - m_discBase].first; reach = m_discs[i - m_discBase].second; }
                else { a = segments[i].a; b = segments[i].b; reach = Reach(segments[i]); }
                const glm::ivec2 from(glm::max(glm::min(a, b) - reach - m_low, glm::vec2(0.f)) / kCell);
                const glm::ivec2 to((glm::max(a, b) + reach - m_low) / kCell);
                for (int z = from.y; z <= std::min(to.y, m_countZ - 1); ++z)
                    for (int x = from.x; x <= std::min(to.x, m_countX - 1); ++x)
                    {
                        const size_t c = size_t(z) * m_countX + x;
                        if (pass == 0) ++m_start[c + 1];
                        else m_list[m_start[c]++] = i;
                    }
            }
        }
        // (Filling advanced each start to the next cell's: shift back.)
        for (size_t c = m_start.size() - 1; c > 0; --c) m_start[c] = m_start[c - 1];
        m_start[0] = 0;
    }

    bool Empty() const { return m_countX == 0; }

    // Across a segment only (a road's flat end at its node, not a round cap
    // reaching over the road it meets), at the road's half-width there (a
    // tapering road's own curb stays on its edge).
    float operator()(glm::vec2 p) const
    {
        float best = -1.e9f;
        const int x = int(std::floor((p.x - m_low.x) / kCell)), z = int(std::floor((p.y - m_low.y) / kCell));
        if (x < 0 || z < 0 || x >= m_countX || z >= m_countZ) return best;
        const auto& trails = m_network.Trails();
        const auto& lengths = m_network.TrailLengths();
        const auto& segments = m_network.Segments();
        const size_t c = size_t(z) * m_countX + x;
        for (uint32_t k = m_start[c]; k < m_start[c + 1]; ++k)
        {
            const uint32_t i = m_list[k];
            if (i >= m_discBase)
            {
                // A capped free end's bed is its half circle (centre between
                // the cap's ends, radius half that; its inner half lies in
                // the road's own bed anyway).
                const auto& [centre, radius] = m_discs[i - m_discBase];
                best = std::max(best, radius - glm::length(p - centre));
                continue;
            }
            const auto& segment = segments[i];
            const glm::vec2 d = segment.b - segment.a;
            const float l2 = glm::dot(d, d);
            if (l2 <= 1.e-8f) continue;
            // Strictly across at the road's ends: a join or step piece on its
            // end line (a wider road continuing a narrower one) is not inside.
            const float length = segment.trail < lengths.size() ? lengths[segment.trail] : 0.f;
            const float l = std::sqrt(l2), t = glm::dot(p - segment.a, d) / l2;
            const float before = segment.arcStart <= 1.e-3f ? 1.e-3f / l : 0.f;
            const float after = segment.arcStart + l >= length - 1.e-3f ? 1.e-3f / l : 0.f;
            if (t < before || t > 1.f - after) continue;
            const float across = glm::length(p - (segment.a + d * t));
            const auto& road = *trails[segment.trail].road;
            const float u = length > 0.f ? std::clamp((segment.arcStart + std::sqrt(l2) * t) / length, 0.f, 1.f) : 0.f;
            best = std::max(best, glm::mix(road.halfWidth0, road.halfWidth1, u) - across);
        }
        return best;
    }

private:
    float Reach(const TerrainTrailNetwork::Segment& segment) const
    {
        const auto& road = *m_network.Trails()[segment.trail].road;
        return std::max(road.halfWidth0, road.halfWidth1);
    }

    static constexpr float kCell = 16.f;
    const TerrainTrailNetwork& m_network;
    std::vector<uint32_t> m_start, m_list;
    std::vector<std::pair<glm::vec2, float>> m_discs;
    uint32_t m_discBase = 0;
    glm::vec2 m_low{std::numeric_limits<float>::max()};
    int m_countX = 0, m_countZ = 0;
};
}

std::vector<RoadCurbLine> BuildRoadCurbLines(const TerrainTrailNetwork& network, float cornerRadius, float arcStep,
    bool capEnds)
{
    // The network build's parts when they match (it computes them once for
    // its fills); else made here.
    std::vector<RoadCurbLine> lines;
    RoadCurbParts built;
    const RoadCurbParts* parts = network.CurbParts();
    if (!parts || parts->cornerRadius != cornerRadius || parts->arcStep != arcStep)
    {
        built = BuildRoadCurbParts(network, cornerRadius, arcStep);
        parts = &built;
    }
    lines = ChainRoadCurbLines(*parts, capEnds);
    // Cut where curbs run into other curbed roadbeds, then heal; a cut
    // whose ends stay open (the other road's curb ends too far off to join)
    // is undone on a second pass: that stretch of curb stays.
    std::vector<RoadCurbLine> cut = lines;
    std::vector<std::pair<glm::vec2, uint64_t>> cutEnds;
    std::vector<uint32_t> sources;
    const std::vector<RoadCurbLine>* caps = capEnds ? &parts->caps : nullptr;
    CutRoadCurbsInRoadbeds(network, cut, .1f, &sources, &cutEnds, caps);
    std::vector<RoadCurbLine> healed = cut;
    HealRoadCurbGaps(network, healed, 2.5f, caps);
    // Lines with cuts to undo, and those cuts (line << 32 | its cut's ordinal).
    std::unordered_set<uint64_t> undo;
    std::vector<bool> recut(lines.size(), false);
    {
        PointGrid ends(.5f);
        for (uint32_t i = 0; i < cutEnds.size(); ++i) ends.Add(cutEnds[i].first, i);
        for (const auto& line : healed)
            if (!line.closed && line.points.size() >= 2)
                for (glm::vec2 p : {line.points.front(), line.points.back()})
                    ends.Near(p, 1.e-3f, [&](uint32_t i, glm::vec2)
                    {
                        undo.insert(cutEnds[i].second);
                        recut[uint32_t(cutEnds[i].second >> 32)] = true;
                        return false;
                    });
    }
    if (undo.empty()) return healed;
    // Those lines cut again without the undone cuts (keys renumbered to the
    // subset), the rest as cut.
    std::vector<RoadCurbLine> again;
    std::unordered_set<uint64_t> undoAgain;
    std::vector<uint32_t> index(lines.size(), UINT32_MAX);
    for (uint32_t i = 0; i < lines.size(); ++i)
        if (recut[i])
        {
            index[i] = uint32_t(again.size());
            again.push_back(std::move(lines[i]));
        }
    for (uint64_t key : undo) undoAgain.insert(uint64_t(index[uint32_t(key >> 32)]) << 32 | (key & 0xffffffffu));
    CutRoadCurbsInRoadbeds(network, again, .1f, nullptr, nullptr, caps, &undoAgain);
    std::vector<RoadCurbLine> result = std::move(again);
    for (uint32_t i = 0; i < cut.size(); ++i)
        if (!recut[sources[i]]) result.push_back(std::move(cut[i]));
    HealRoadCurbGaps(network, result, 2.5f, caps);
    return result;
}

void CutRoadCurbsInRoadbeds(const TerrainTrailNetwork& network, std::vector<RoadCurbLine>& lines, float margin,
    std::vector<uint32_t>* sources, std::vector<std::pair<glm::vec2, uint64_t>>* cutEnds,
    const std::vector<RoadCurbLine>* caps, const std::unordered_set<uint64_t>* keepCuts)
{
    if (sources) sources->clear();
    const RoadbedDepth inside(network, caps, true);
    if (inside.Empty()) return;
    const auto isInside = [&](glm::vec2 p) { return inside(p) > margin; };

    std::vector<RoadCurbLine> result;
    result.reserve(lines.size());
    const float step = .5f;
    for (uint32_t source = 0; source < lines.size(); ++source)
    {
        auto& line = lines[source];
        const size_t n = line.points.size();
        if (n < 2) continue;
        // Samples along the line (its points, and every half metre between),
        // with what each is between: point index and fraction.
        struct At { size_t i; float f; bool in; };
        std::vector<At> samples;
        const size_t spans = line.closed ? n : n - 1;
        bool any = false;
        for (size_t i = 0; i < spans; ++i)
        {
            const glm::vec2 a = line.points[i], b = line.points[(i + 1) % n];
            const int count = std::max(1, int(std::ceil(glm::length(b - a) / step)));
            for (int k = 0; k < count; ++k)
            {
                const float f = float(k) / float(count);
                const bool in = isInside(glm::mix(a, b, f));
                any = any || in;
                samples.push_back({i, f, in});
            }
        }
        if (!line.closed) samples.push_back({n - 2, 1.f, isInside(line.points[n - 1])});
        // Each inside run (a cut) gets an ordinal in sample order, from the
        // first inside sample on a closed line; cuts in keepCuts are undone.
        size_t first = 0;
        if (line.closed && any)
            while (!samples[first].in) ++first;
        const size_t count = samples.size();
        std::vector<uint32_t> runOf(count, 0u);
        if (any)
        {
            uint32_t run = 0;
            for (size_t k = 0; k < count; ++k)
            {
                const size_t at = (first + k) % count;
                const bool startsRun = samples[at].in && (k == 0 || !samples[(at + count - 1) % count].in);
                if (startsRun && k > 0) ++run;
                runOf[at] = run;
            }
            if (keepCuts && !keepCuts->empty())
            {
                any = false;
                for (size_t k = 0; k < count; ++k)
                {
                    if (samples[k].in && keepCuts->count(uint64_t(source) << 32 | runOf[k])) samples[k].in = false;
                    any = any || samples[k].in;
                }
                if (line.closed && any)
                {
                    first = 0;
                    while (!samples[first].in) ++first;
                }
            }
        }
        const auto keyOf = [&](const At& s) { return uint64_t(source) << 32 | runOf[size_t(&s - samples.data())]; };
        if (!any)
        {
            { result.push_back(std::move(line)); if (sources) sources->push_back(source); }
            continue;
        }
        const auto pointAt = [&](size_t i, float f, RoadCurbLine& out)
        {
            const size_t j = (i + 1) % n;
            out.points.push_back(glm::mix(line.points[i], line.points[j], f));
            out.toSidewalk.push_back(glm::normalize(glm::mix(line.toSidewalk[i], line.toSidewalk[j], f) + glm::vec2(1.e-6f, 0.f)));
            out.depth.push_back(glm::mix(line.depth[i], line.depth[j], f));
            out.apron.push_back(glm::mix(line.apron[i], line.apron[j], f));
        };
        // The edge between an outside sample and the next inside one (or
        // back), by bisection along the line.
        const auto boundary = [&](const At& out, const At& in, size_t& i, float& f)
        {
            // Position as a single parameter: i + f (spans wrap on closed lines).
            float lo = float(out.i) + out.f, hi = float(in.i) + in.f;
            if (line.closed && std::abs(hi - lo) > float(spans) / 2.f) hi += hi < lo ? float(spans) : -float(spans);
            for (int k = 0; k < 12; ++k)
            {
                const float mid = (lo + hi) / 2.f;
                float wrapped = std::fmod(mid + float(spans), float(spans));
                const size_t mi = std::min(size_t(wrapped), spans - 1);
                if (isInside(glm::mix(line.points[mi], line.points[(mi + 1) % n], wrapped - float(mi)))) hi = mid;
                else lo = mid;
            }
            float wrapped = line.closed ? std::fmod(lo + float(spans), float(spans)) : std::clamp(lo, 0.f, float(n - 1));
            i = std::min(size_t(wrapped), (line.closed ? spans : n - 1) - 1);
            f = wrapped - float(i);
        };
        // A closed line starts at an inside sample, so each kept run is open.
        RoadCurbLine piece;
        bool open = false, cutStart = false;
        const auto Length = [](const RoadCurbLine& l)
        {
            float total = 0.f;
            for (size_t i = 1; i < l.points.size(); ++i) total += glm::length(l.points[i] - l.points[i - 1]);
            return total;
        };
        for (size_t k = 0; k < count; ++k)
        {
            const At& s = samples[(first + k) % count];
            const At& previous = samples[(first + k + count - 1) % count];
            const bool hasPrevious = line.closed || k > 0;
            if (!s.in)
            {
                if (!open)
                {
                    piece = RoadCurbLine{};
                    open = true;
                    cutStart = hasPrevious && previous.in;
                    if (cutStart)
                    {
                        size_t i; float f;
                        boundary(s, previous, i, f);
                        pointAt(i, f, piece);
                        if (cutEnds) cutEnds->push_back({piece.points.back(), keyOf(previous)});
                    }
                }
                // The line's own points in this run (a sample at f 0 is one).
                if (s.f == 0.f) pointAt(s.i, 0.f, piece);
                else if (s.f == 1.f) pointAt(s.i, 1.f, piece);
            }
            else if (open)
            {
                size_t i; float f;
                boundary(previous, s, i, f);
                pointAt(i, f, piece);
                if (cutEnds) cutEnds->push_back({piece.points.back(), keyOf(s)});
                // A sliver between two cuts (a curb grazing another bed's
                // edge) goes.
                if (piece.points.size() >= 2 && !(cutStart && Length(piece) < 1.f)) { result.push_back(std::move(piece)); if (sources) sources->push_back(source); }
                open = false;
            }
        }
        if (open && line.closed)
        {
            // The last run ends where the line wraps into its first sample.
            size_t i; float f;
            boundary(samples[(first + count - 1) % count], samples[first], i, f);
            pointAt(i, f, piece);
            if (cutEnds) cutEnds->push_back({piece.points.back(), keyOf(samples[first])});
        }
        if (open && piece.points.size() >= 2 && !(line.closed && cutStart && Length(piece) < 1.f))
        { result.push_back(std::move(piece)); if (sources) sources->push_back(source); }
    }
    lines = std::move(result);
}

void HealRoadCurbGaps(const TerrainTrailNetwork& network, std::vector<RoadCurbLine>& lines, float reach,
    const std::vector<RoadCurbLine>* caps, float alongReach, float alongTolerance)
{
    const auto end = [&](uint32_t value) { const auto& line = lines[value / 2];
        return (value & 1u) ? line.points.back() : line.points.front(); };
    std::vector<bool> gone(lines.size(), false);
    // Joins open ends within reach whose gap passes clear(from, to), nearest
    // first, growing each line's back, then its front. A line closes on
    // itself only when at least loopRatio times the gap long (not a straight
    // curb folded back on itself).
    const auto join = [&](float within, float loopRatio, const auto& clear)
    {
        // Open ends (line * 2 + 1 at its back) by position.
        PointGrid ends(std::max(within, .1f));
        for (uint32_t l = 0; l < lines.size(); ++l)
            if (!gone[l] && !lines[l].closed && lines[l].points.size() >= 2)
            {
                ends.Add(lines[l].points.front(), l * 2);
                ends.Add(lines[l].points.back(), l * 2 + 1);
            }
        for (uint32_t l = 0; l < lines.size(); ++l)
        {
            auto& line = lines[l];
            if (gone[l] || line.closed || line.points.size() < 2) continue;
            for (int side = 0; side < 2 && !line.closed; ++side)
            {
                for (;;)
                {
                    const glm::vec2 at = line.points.back();
                    // Its own front first: a line closing on itself.
                    const float gap = glm::length(line.points.front() - at);
                    if (gap <= within && line.points.size() > 3 && (loopRatio <= 0.f || [&]
                        {
                            float length = 0.f;
                            for (size_t i = 1; i < line.points.size(); ++i)
                                length += glm::length(line.points[i] - line.points[i - 1]);
                            return length >= loopRatio * gap;
                        }()) && clear(at, line.points.front()))
                    {
                        line.closed = true;
                        break;
                    }
                    float best = within;
                    uint32_t found = UINT32_MAX;
                    ends.Near(at, within, [&](uint32_t value, glm::vec2 q)
                    {
                        const uint32_t other = value / 2;
                        if (other == l || gone[other] || lines[other].closed) return false;
                        if (glm::length(end(value) - q) > 1.e-4f) return false;   // that end moved on
                        const float d = glm::length(q - at);
                        if (d < best && clear(at, q)) { best = d; found = value; }
                        return false;
                    });
                    if (found == UINT32_MAX) break;
                    RoadCurbLine next = std::move(lines[found / 2]);
                    gone[found / 2] = true;
                    if (found & 1u)
                    {
                        std::reverse(next.points.begin(), next.points.end());
                        std::reverse(next.toSidewalk.begin(), next.toSidewalk.end());
                        std::reverse(next.depth.begin(), next.depth.end());
                        std::reverse(next.apron.begin(), next.apron.end());
                    }
                    line.points.insert(line.points.end(), next.points.begin(), next.points.end());
                    line.toSidewalk.insert(line.toSidewalk.end(), next.toSidewalk.begin(), next.toSidewalk.end());
                    line.depth.insert(line.depth.end(), next.depth.begin(), next.depth.end());
                    line.apron.insert(line.apron.end(), next.apron.begin(), next.apron.end());
                    lines[found / 2].points.clear();
                }
                if (line.closed) break;
                std::reverse(line.points.begin(), line.points.end());
                std::reverse(line.toSidewalk.begin(), line.toSidewalk.end());
                std::reverse(line.depth.begin(), line.depth.end());
                std::reverse(line.apron.begin(), line.apron.end());
            }
        }
    };
    // Any gap within reach joins: a roadbed is at least 6 m wide, so no road
    // runs through one (curb ends lie on roadbed edges, so a roadbed test
    // rejected them all).
    join(reach, 0.f, [](glm::vec2, glm::vec2) { return true; });
    // Longer gaps join only along a curbed roadbed's edge: every point between
    // within alongTolerance of the edge and none inside an uncurbed bed. Two
    // curbs cut a few metres apart on another road's edge (a narrow sidewalk
    // island between them at a busy junction) meet along it; a gap across a
    // road (deep inside its bed) or across a sidewalk (off every edge) stays.
    if (alongReach > reach)
    {
        const RoadbedDepth curbed(network, caps, true), uncurbed(network, nullptr, false);
        if (!curbed.Empty())
            join(alongReach, 4.f, [&](glm::vec2 from, glm::vec2 to)
            {
                const int count = std::max(2, int(std::ceil(glm::length(to - from) / .5f)));
                for (int k = 1; k < count; ++k)
                {
                    const glm::vec2 p = glm::mix(from, to, float(k) / float(count));
                    if (std::abs(curbed(p)) > alongTolerance || uncurbed(p) > alongTolerance) return false;
                }
                return true;
            });
    }
    lines.erase(std::remove_if(lines.begin(), lines.end(), [](const RoadCurbLine& line) { return line.points.empty(); }),
        lines.end());
}

std::vector<RoadJunctionFill> BuildRoadJunctionFills(const TerrainTrailNetwork& network, float cornerRadius,
    float arcStep)
{
    if (const auto* parts = network.CurbParts(); parts && parts->cornerRadius == cornerRadius &&
        parts->arcStep == arcStep)
        return parts->fills;
    return BuildRoadCurbParts(network, cornerRadius, arcStep).fills;
}

RoadCurbs::RoadCurbs()
{
    SetTypeName(COMPONENT_TYPE_NAME(RoadCurbs));
    singlecomponent = true;
    RegisterField("terrainObjectName", terrainObjectName, "Curbs");
    RegisterField("material", material, "Curbs");
    RegisterField("cornerRadius", cornerRadius, "Curbs");
    RegisterField("curbWidth", curbWidth, "Curbs");
    RegisterField("reveal", reveal, "Curbs");
    RegisterField("bury", bury, "Curbs");
    RegisterField("colliders", colliders, "Curbs");
    RegisterField("capEnds", capEnds, "Curbs");
    RegisterField("viewDistance", viewDistance, "Curbs");
    RegisterField("fadeWidth", fadeWidth, "Curbs");
    RegisterField("chunkSize", chunkSize, "Curbs");
    RegisterField("stitch", stitch, "Curbs");
    RegisterField("stitchBand", stitchBand, "Curbs");
    RegisterFieldTooltip("stitch", "Cut the ground to the curb: it meets the face's foot at the roadbed and the "
        "top's back edge at the sidewalk exactly (the distant terrain's near tiles).");
    RegisterFieldTooltip("stitchBand", "Metres over which the ground ramps to meet the curb's edges.");
    RegisterFieldTooltip("cornerRadius", "Metres: the curb's arc round junction corners.");
    RegisterFieldTooltip("reveal", "Metres the curb's top stands above the sidewalk.");
    RegisterFieldTooltip("bury", "Metres the curb's face reaches below the roadbed.");
    RegisterFieldTooltip("capEnds", "Close free road ends (dead ends) with a curb round the roadbed's end.");
    RegisterFieldTooltip("viewDistance", "Metres from the camera past which curbs are not drawn (0: any distance). "
        "Far curbs are thinner than a pixel and flicker against the coarser far terrain.");
    RegisterFieldTooltip("fadeWidth", "Metres over which curbs dissolve out before the view distance.");
    RegisterFieldTooltip("chunkSize", "Metres: curbs are built and faded in square pieces of this size.");
}

size_t RoadCurbs::GetBuiltCellCount() const
{
    size_t count = 0;
    const ChunkKey* previous = nullptr;
    for (const auto& [key, chunk] : m_built)
    {
        if (!previous || (*previous)[0] != key[0] || (*previous)[1] != key[1]) ++count;
        previous = &key;
    }
    return count;
}

float RoadCurbs::VisibilityAt(float distance) const
{
    if (!(viewDistance > 0.f)) return 1.f;
    const float width = std::clamp(fadeWidth, 0.f, viewDistance);
    if (distance >= viewDistance) return 0.f;
    if (width <= 0.f || distance <= viewDistance - width) return 1.f;
    const float t = (viewDistance - distance) / width;
    return t * t * (3.f - 2.f * t);
}

std::vector<glm::vec2> RoadCurbs::Profile(float depth, float apron) const
{
    const float top = std::max(reveal, 0.f);
    // Stitched: the ground meets the face's foot and the top's back edge.
    if (stitch)
        return {{0.f, -depth - std::max(bury, 0.f)}, {0.f, top - .015f}, {.015f, top},
            {std::max(curbWidth, .02f), top}};
    const float width = std::max(curbWidth, .02f) + std::max(apron, 0.f);
    return {{0.f, -depth - std::max(bury, 0.f)}, {0.f, top - .015f}, {.015f, top}, {width, top},
        {width, -.3f}};
}

TerrainManager* RoadCurbs::ResolveManager() const
{
    if (!Owner) return nullptr;
    if (!terrainObjectName.empty())
    {
        auto* object = Owner->FindObjectInSceneByName(terrainObjectName);
        return object ? object->GetComponent<TerrainManager>() : nullptr;
    }
    if (auto* own = Owner->GetComponent<TerrainManager>()) return own;
    if (auto* scene = Owner->GetScene())
        for (const auto& object : scene->GetObjects())
            if (object)
                if (auto* manager = object->GetComponentInChildren<TerrainManager>(true)) return manager;
    return nullptr;
}

void RoadCurbs::Clear(TerrainManager* manager)
{
    if (Owner && Owner->GetScene())
        for (const auto& [key, chunk] : m_built)
            if (chunk.id) Owner->GetScene()->QueueRemoveObject(chunk.id);
    m_built.clear();
    m_cutCellsChanged.clear();
    if (!manager) manager = ResolveManager();
    if (manager) manager->ClearNearStitchCuts();
}

void RoadCurbs::PublishCuts(TerrainManager& manager)
{
    for (const Cell& cell : m_cutCellsChanged)
    {
        auto cuts = std::make_shared<std::vector<TerrainStampCut>>();
        const ChunkKey first{cell.first, cell.second, INT_MIN, INT_MIN};
        for (auto it = m_built.lower_bound(first); it != m_built.end() && it->first[0] == cell.first &&
             it->first[1] == cell.second; ++it)
            cuts->insert(cuts->end(), it->second.cuts.begin(), it->second.cuts.end());
        manager.SetNearStitchCuts(cell, std::move(cuts));
    }
    m_cutCellsChanged.clear();
}

void RoadCurbs::OnDestroy()
{
    Clear();
}

void RoadCurbs::PrepareGeometry(IGraphicsProvider* provider)
{
    auto* manager = ResolveManager();
    if (!manager || !Owner || !Owner->GetScene()) return;
    // The editor restoring a scene: wait for all its roads.
    if (Owner->GetScene()->IsIncrementalRestoreActive()) return;
    // The roadbed fills each junction corner out to the curb's radius.
    manager->SetRoadJunctionRadius(cornerRadius);
    const auto network = manager->GetTrails();
    uint64_t settings = 1469598103934665603ull;
    const float fields[] = {cornerRadius, curbWidth, reveal, bury, colliders ? 1.f : 0.f, chunkSize,
        capEnds ? 1.f : 0.f, stitch ? 1.f : 0.f, stitchBand};
    for (size_t i = 0; i < sizeof(fields); ++i)
        settings = (settings ^ reinterpret_cast<const uint8_t*>(fields)[i]) * 1099511628211ull;
    for (char c : material) settings = (settings ^ uint8_t(c)) * 1099511628211ull;
    const uint64_t signature = network ? network->Signature() : 0;
    if (signature != m_networkSignature || settings != m_settingsSignature)
    {
        Clear(manager);
        m_networkSignature = signature;
        m_settingsSignature = settings;
        m_lines = network ? BuildRoadCurbLines(*network, cornerRadius, .5f, capEnds) : std::vector<RoadCurbLine>{};
        m_segmentsByChunk.clear();
        m_pendingRevision = 0;
        const float spanX = float(manager->cellsX) * manager->cellWidth;
        const float spanZ = float(manager->cellsY) * manager->cellDepth;
        const float chunk = std::max(chunkSize, 4.f);
        for (uint32_t l = 0; l < m_lines.size(); ++l)
        {
            const auto& line = m_lines[l];
            const size_t count = line.points.size();
            const size_t segments = line.closed ? count : count - 1;
            for (uint32_t i = 0; i < segments; ++i)
            {
                const glm::vec2 middle = .5f * (line.points[i] + line.points[(i + 1) % count]);
                const int cx = int(std::floor(middle.x / spanX)), cz = int(std::floor(middle.y / spanZ));
                const ChunkKey key{cx, cz, int(std::floor((middle.x - float(cx) * spanX) / chunk)),
                    int(std::floor((middle.y - float(cz) * spanZ) / chunk))};
                m_segmentsByChunk[key].push_back({l, i});
            }
        }
    }
    // Cells that unloaded drop their curbs; loaded ones build theirs. Both
    // only when the loaded cells (or the network) changed.
    auto* scene = Owner->GetScene();
    const uint64_t loadedRevision = manager->GetLoadedCellsRevision();
    if (loadedRevision != m_pendingRevision)
    {
        m_pendingRevision = loadedRevision;
        for (auto it = m_built.begin(); it != m_built.end();)
        {
            if (!manager->GetLoadedCell(it->first[0], it->first[1]))
            {
                if (it->second.id) scene->QueueRemoveObject(it->second.id);
                if (!it->second.cuts.empty()) m_cutCellsChanged.insert({it->first[0], it->first[1]});
                it = m_built.erase(it);
            }
            else ++it;
        }
        m_pending.clear();
        for (const auto& [key, segments] : m_segmentsByChunk)
            if (!m_built.count(key) && manager->GetLoadedCell(key[0], key[1])) m_pending.push_back(key);
        // Built from the back: keep the map's order (cell by cell).
        std::reverse(m_pending.begin(), m_pending.end());
    }
    // About 1.5 ms of chunk building a frame (at least one): 32 chunks at
    // once, each an object with a mesh buffer and a material, made streaming
    // frames hitch (2026-12-02).
    const auto buildStart = std::chrono::steady_clock::now();
    int built = 0;
    while (!m_pending.empty() && (built == 0 ||
        std::chrono::steady_clock::now() - buildStart < std::chrono::microseconds(1500)))
    {
        const ChunkKey key = m_pending.back();
        m_pending.pop_back();
        if (m_built.count(key)) continue;
        if (BuildChunk(*manager, key, provider)) ++built;
    }
    if (!m_cutCellsChanged.empty()) PublishCuts(*manager);
    UpdateVisibility();
}

void RoadCurbs::UpdateVisibility()
{
    m_visibleChunks = m_fadingChunks = 0;
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    if (!scene) return;
    // The camera the frame is drawn from: the game camera once the scene
    // runs, else the editor's.
    glm::dvec3 eye = glm::dvec3(scene->editorCamera.transform.GetWorldPosition());
    if (scene->HasStarted())
        if (auto* camera = scene->FindGameCamera(); camera && camera->Owner)
            eye = camera->Owner->transform.GetWorldPositionD();
    for (auto& [key, chunk] : m_built)
    {
        if (!chunk.id) continue;
        auto* object = scene->FindObjectById(chunk.id);
        if (!object) continue;
        const float distance = float(std::max(0.0, glm::length(chunk.centre - eye) - chunk.radius));
        const float visibility = VisibilityAt(distance);
        object->enabled = visibility > 0.f;
        if (visibility <= 0.f) continue;
        ++m_visibleChunks;
        if (visibility < 1.f) ++m_fadingChunks;
        if (auto* mesh = object->GetComponent<Mesh>()) mesh->SetRuntimeVisibility(visibility);
    }
}

bool RoadCurbs::BuildChunk(TerrainManager& manager, const ChunkKey& key, IGraphicsProvider* provider)
{
    using Vertex = Mesh::Vertex;
    const auto& segments = m_segmentsByChunk[key];
    const glm::dmat4 world = manager.Owner ? manager.Owner->transform.GetWorldMatrixD() : glm::dmat4(1.0);
    const glm::dmat4 toLocal = glm::inverse(world);
    // Ground beside the curb (past its apron), in manager space; false when
    // that ground is not loaded yet.
    const auto groundAt = [&](glm::vec2 p, float& height)
    {
        const glm::dvec3 position = glm::dvec3(world * glm::dvec4(p.x, 0.0, p.y, 1.0));
        double worldHeight = 0.0;
        if (!manager.TryGetHeightAtWorldPosition(position, worldHeight)) return false;
        height = float((toLocal * glm::dvec4(position.x, worldHeight, position.z, 1.0)).y);
        return true;
    };
    // Cross-sections of a line's point: position, mitred direction toward
    // the sidewalk, ground height.
    struct Section { glm::vec2 p, w; float y; float along; };
    std::map<std::pair<uint32_t, uint32_t>, Section> sections;
    const auto sectionOf = [&](uint32_t l, uint32_t i, Section& out)
    {
        if (auto it = sections.find({l, i}); it != sections.end()) { out = it->second; return true; }
        const auto& line = m_lines[l];
        const size_t count = line.points.size();
        const glm::vec2 p = line.points[i];
        const glm::vec2 w0 = line.toSidewalk[i];
        // Neighbour segments' normals on the sidewalk side.
        const auto normalOf = [&](glm::vec2 a, glm::vec2 b)
        {
            const glm::vec2 d = Unit(b - a);
            glm::vec2 n(-d.y, d.x);
            return glm::dot(n, w0) < 0.f ? -n : n;
        };
        const bool hasPrevious = line.closed || i > 0, hasNext = line.closed || i + 1 < count;
        glm::vec2 w = w0;
        float scale = 1.f;
        if (hasPrevious && hasNext)
        {
            const glm::vec2 n0 = normalOf(line.points[(i + count - 1) % count], p);
            const glm::vec2 n1 = normalOf(p, line.points[(i + 1) % count]);
            w = Unit(n0 + n1, n1);
            scale = 1.f / std::max(glm::dot(w, n1), .3f);
        }
        else if (hasNext) w = normalOf(p, line.points[i + 1]);
        else if (hasPrevious) w = normalOf(line.points[i - 1], p);
        Section section;
        section.p = p;
        section.w = w * scale;
        // The sidewalk's level: the higher of the ground just behind the curb
        // and 3 m further, past the carve (the height grid and the volume
        // mesh smear the roadbed's carve outward; the curb's top and apron
        // must stand over that ramp).
        float behind = 0.f, beyond = 0.f;
        if (!groundAt(p + Unit(w) * (curbWidth + line.apron[i] + .4f), behind)) return false;
        section.y = groundAt(p + Unit(w) * (curbWidth + line.apron[i] + 3.f), beyond) ? std::max(behind, beyond)
                                                                                       : behind;
        section.along = 0.f;
        sections[{l, i}] = section;
        out = section;
        return true;
    };

    std::vector<Vertex> vertices;
    vertices.reserve(segments.size() * 4 * 6);
    std::vector<TerrainStampCut> cuts;
    const auto vertex = [](glm::vec3 p, glm::vec3 n, glm::vec3 t, glm::vec2 uv)
    {
        Vertex v{};
        for (int a = 0; a < 3; ++a) { v.pos[a] = p[a]; v.normal[a] = n[a]; v.tangent[a] = t[a]; }
        v.tangent[3] = 1.f; v.uv[0] = uv.x; v.uv[1] = uv.y;
        for (int c = 0; c < 4; ++c) v.color[c] = 1.f;
        return v;
    };
    for (const auto& [l, i] : segments)
    {
        const auto& line = m_lines[l];
        const uint32_t j = static_cast<uint32_t>((i + 1) % line.points.size());
        Section a, b;
        if (!sectionOf(l, i, a) || !sectionOf(l, j, b)) return false;   // ground not loaded yet
        const auto profileA = Profile(line.depth[i], line.apron[i]);
        const auto profileB = Profile(line.depth[j], line.apron[j]);
        const glm::vec2 along2 = Unit(b.p - a.p);
        const glm::vec3 along(along2.x, 0.f, along2.y);
        const float length = glm::length(b.p - a.p);
        float v0 = 0.f;
        for (size_t k = 0; k + 1 < profileA.size(); ++k)
        {
            const auto place = [](const Section& s, glm::vec2 q)
            { return glm::vec3(s.p.x + s.w.x * q.x, s.y + q.y, s.p.y + s.w.y * q.x); };
            const glm::vec3 a0 = place(a, profileA[k]), a1 = place(a, profileA[k + 1]);
            const glm::vec3 b0 = place(b, profileB[k]), b1 = place(b, profileB[k + 1]);
            // Outward: counter-clockwise of the profile's direction (x toward the
            // sidewalk, y up), taken into the section's frame.
            const glm::vec2 q = profileA[k + 1] - profileA[k];
            const glm::vec2 outward2 = Unit(glm::vec2(-q.y, q.x));
            const glm::vec2 w = Unit(.5f * (a.w + b.w));
            const glm::vec3 normal = glm::normalize(glm::vec3(w.x * outward2.x, outward2.y, w.y * outward2.x));
            const float v1 = v0 + glm::length(q);
            const Vertex va0 = vertex(a0, normal, along, {0.f, v0}), va1 = vertex(a1, normal, along, {0.f, v1});
            const Vertex vb0 = vertex(b0, normal, along, {length, v0}), vb1 = vertex(b1, normal, along, {length, v1});
            // Wind each triangle to face its normal.
            const auto triangle = [&](const Vertex& x, const Vertex& y, const Vertex& z)
            {
                const glm::vec3 px(x.pos[0], x.pos[1], x.pos[2]), py(y.pos[0], y.pos[1], y.pos[2]),
                    pz(z.pos[0], z.pos[1], z.pos[2]);
                if (glm::dot(glm::cross(py - px, pz - px), normal) >= 0.f)
                { vertices.push_back(x); vertices.push_back(y); vertices.push_back(z); }
                else { vertices.push_back(x); vertices.push_back(z); vertices.push_back(y); }
            };
            triangle(va0, vb0, va1);
            triangle(va1, vb0, vb1);
            v0 = v1;
        }
    }
    // The ground's footprints (stitch): each run of consecutive segments of a
    // line in this chunk is one, from the face's foot at the roadbed to the
    // top's back edge, filled by the terrain itself. One per run, not per
    // segment: the stitcher closes the gap where two footprints meet with a
    // fan that showed as a lit notch every 4 m.
    if (stitch)
    {
        const float top = std::max(reveal, 0.f), width = std::max(curbWidth, .02f);
        const auto at = [](const Section& s, float x, float y)
        { return glm::vec3(s.p.x + s.w.x * x, s.y + y, s.p.y + s.w.y * x); };
        std::vector<glm::vec3> road, side;
        const auto flush = [&]() {
            if (road.size() >= 2)
            {
                std::vector<glm::vec3> border = road;
                border.insert(border.end(), side.rbegin(), side.rend());
                TerrainStampCut cut;
                if (MakeTerrainStampCut(std::move(border), stitchBand, false, cut))
                {
                    cut.fill = cut.fillStrip = true;
                    cuts.push_back(std::move(cut));
                }
            }
            road.clear();
            side.clear();
        };
        uint32_t lastLine = UINT32_MAX, lastPoint = 0;
        for (const auto& [l, i] : segments)
        {
            const auto& line = m_lines[l];
            const uint32_t j = static_cast<uint32_t>((i + 1) % line.points.size());
            Section a, b;
            if (!sectionOf(l, i, a) || !sectionOf(l, j, b)) return false;
            if (l != lastLine || i != lastPoint || road.empty())
            {
                flush();
                road.push_back(at(a, 0.f, -line.depth[i]));
                side.push_back(at(a, width, top));
            }
            road.push_back(at(b, 0.f, -line.depth[j]));
            side.push_back(at(b, width, top));
            lastLine = l;
            lastPoint = j;
            // A closed line's run ends where it started (its loop goes round once).
            if (line.closed && j == 0) flush();
        }
        flush();
    }
    auto* scene = Owner->GetScene();
    Chunk chunk;
    chunk.cuts = std::move(cuts);
    if (!chunk.cuts.empty()) m_cutCellsChanged.insert({key[0], key[1]});
    if (!vertices.empty())
    {
        // Bounds for the distance fade, in world space.
        glm::vec3 low(vertices.front().pos[0], vertices.front().pos[1], vertices.front().pos[2]), high = low;
        for (const auto& v : vertices)
        {
            const glm::vec3 p(v.pos[0], v.pos[1], v.pos[2]);
            low = glm::min(low, p); high = glm::max(high, p);
        }
        chunk.centre = glm::dvec3(world * glm::dvec4(glm::dvec3(.5f * (low + high)), 1.0));
        chunk.radius = glm::length(glm::dvec3(world * glm::dvec4(glm::dvec3(.5f * (high - low)), 0.0)));
        auto* object = scene->AddObject("Curbs " + std::to_string(key[0]) + "," + std::to_string(key[1]) + " " +
            std::to_string(key[2]) + "," + std::to_string(key[3]));
        object->runtimeOnly = true;
        if (manager.Owner) scene->SetParentLocal(object, manager.Owner);
        auto* mesh = object->AddComponent<Mesh>();
        if (!mesh->SetAuthoredVertices(std::move(vertices)))
        {
            scene->QueueRemoveObject(scene->GetObjectId(object));
            m_built[key] = Chunk{};
            return true;
        }
        if (provider) mesh->CreateBuffer(provider->GetBufferFactory());
        auto* surface = object->AddComponent<Material>();
        auto settings = JsonValue::MakeObject();
        settings.Set("materialAsset", JsonValue(material));
        surface->Deserialize(settings);
        surface->OnAfterDeserialize(provider);
        if (colliders)
        {
            auto* collider = object->AddComponent<MeshObjectCollider>();
            collider->convex = false;
            auto* body = object->AddComponent<RigidBody>();
            body->bodyType = "Static";
            body->useGravity = false;
        }
        chunk.id = scene->GetObjectId(object);
    }
    m_built[key] = chunk;
    return true;
}
}
