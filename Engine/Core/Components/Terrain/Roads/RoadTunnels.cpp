#include "Core/Components/Terrain/Roads/RoadTunnels.h"

#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Physics/MeshObjectCollider.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Terrain/Editing/TerrainMeshStamp.h"
#include "Core/Components/Terrain/Volume/TerrainField.h"
#include "Core/Components/Terrain/Volume/TerrainVolumeBuild.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/Json.h"
#include "Core/Serialization/SceneSerializer.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <optional>

namespace Engine::Components
{
namespace
{
struct RoadTunnelsRegistration
{
    RoadTunnelsRegistration() { Engine::Serialization::RegisterComponentType<RoadTunnels>("RoadTunnels"); }
} registration;

glm::vec2 Unit(glm::vec2 v, glm::vec2 fallback = {1.f, 0.f})
{
    const float length = glm::length(v);
    return length > 1.e-6f ? v / length : fallback;
}

void Mix(uint64_t& hash, const void* data, size_t size)
{
    for (size_t i = 0; i < size; ++i)
        hash = (hash ^ static_cast<const uint8_t*>(data)[i]) * 1099511628211ull;
}

// A point along a polyline: position and direction at `along` metres.
void PointAt(const std::vector<glm::vec2>& points, float along, glm::vec2& position, glm::vec2& direction)
{
    float arc = 0.f;
    for (size_t i = 1; i < points.size(); ++i)
    {
        const float length = glm::length(points[i] - points[i - 1]);
        if (along <= arc + length || i + 1 == points.size())
        {
            const float t = length > 0.f ? std::clamp((along - arc) / length, 0.f, 1.f) : 0.f;
            position = glm::mix(points[i - 1], points[i], t);
            direction = Unit(points[i] - points[i - 1]);
            return;
        }
        arc += length;
    }
    position = points.empty() ? glm::vec2(0.f) : points.front();
    direction = {1.f, 0.f};
}

// Two triangles a0 a1 b0, a1 b1 b0 (a: this section, b: the next), each wound
// to face `outward`.
void Quad(std::vector<glm::vec3>& out, glm::vec3 a0, glm::vec3 a1, glm::vec3 b0, glm::vec3 b1, glm::vec3 outward)
{
    const auto triangle = [&](glm::vec3 x, glm::vec3 y, glm::vec3 z)
    {
        if (glm::dot(glm::cross(y - x, z - x), outward) >= 0.f) out.insert(out.end(), {x, y, z});
        else out.insert(out.end(), {x, z, y});
    };
    triangle(a0, b0, a1);
    triangle(a1, b0, b1);
}

// The ceiling across a section (x across, y up from the roadbed): from the
// left wall's top to the right wall's, flat or an arc rising `rise` in its
// middle.
std::vector<glm::vec2> CeilingLine(float left, float right, float height, float rise)
{
    if (rise < 1.e-3f || right - left < 1.e-3f) return {{left, height}, {right, height}};
    const float half = .5f * (right - left);
    const float radius = (half * half + rise * rise) / (2.f * rise);
    const glm::vec2 centre(.5f * (left + right), height + rise - radius);
    const float reach = std::asin(std::clamp(half / radius, 0.f, 1.f));
    constexpr int pieces = 10;
    std::vector<glm::vec2> line;
    for (int k = 0; k <= pieces; ++k)
    {
        const float angle = -reach + 2.f * reach * float(k) / pieces;
        line.push_back(centre + radius * glm::vec2(std::sin(angle), std::cos(angle)));
    }
    line.front() = {left, height};
    line.back() = {right, height};
    return line;
}

bool SameEdit(const TerrainVolumeEdit& x, const TerrainVolumeEdit& y)
{
    const auto same = [](glm::vec3 p, glm::vec3 q) { return glm::length(p - q) < 1.e-2f; };
    return x.shape == y.shape && x.subtract == y.subtract && same(x.a, y.a) && same(x.b, y.b) &&
        std::abs(x.radius - y.radius) < 1.e-2f && std::abs(x.yaw - y.yaw) < 1.e-2f;
}
}

RoadTunnels::RoadTunnels()
{
    SetTypeName(COMPONENT_TYPE_NAME(RoadTunnels));
    singlecomponent = true;
    RegisterField("terrainObjectName", terrainObjectName, "Tunnels");
    RegisterField("surfaceMaterial", surfaceMaterial, "Tunnels");
    RegisterField("wallMaterial", wallMaterial, "Tunnels");
    RegisterField("ceilingMaterial", ceilingMaterial, "Tunnels");
    RegisterField("structureMaterial", structureMaterial, "Tunnels");
    RegisterField("lightMaterial", lightMaterial, "Tunnels");
    RegisterField("waterMaterial", waterMaterial, "Tunnels");
    RegisterField("clearance", clearance, "Tunnels");
    RegisterField("catwalkSide", catwalkSide, "Tunnels");
    RegisterField("catwalkWidth", catwalkWidth, "Tunnels");
    RegisterField("catwalkHeight", catwalkHeight, "Tunnels");
    RegisterField("curbWidth", curbWidth, "Tunnels");
    RegisterField("curbHeight", curbHeight, "Tunnels");
    RegisterField("lightHeight", lightHeight, "Tunnels");
    RegisterField("lightDrop", lightDrop, "Tunnels");
    RegisterField("entranceFrame", entranceFrame, "Tunnels");
    RegisterField("crownRise", crownRise, "Tunnels");
    RegisterField("step", step, "Tunnels");
    RegisterField("colliders", colliders, "Tunnels");
    RegisterField("trenchWall", trenchWall, "Tunnels");
    RegisterField("trenchParapet", trenchParapet, "Tunnels");
    RegisterField("crossingHeadroom", crossingHeadroom, "Tunnels");
    RegisterField("crossingSlab", crossingSlab, "Tunnels");
    RegisterFieldTooltip("crossingHeadroom", "Metres of clearance a road crossing an open cut must leave under "
        "its deck to bridge it (else it ends at the cut, behind its walls).");
    RegisterFieldTooltip("crossingSlab", "Metres: thickness of the deck a crossing road gets over an open cut.");
    RegisterField("boreMargin", boreMargin, "Bore");
    RegisterField("boxSection", boxSection, "Bore");
    RegisterField("roundBore", roundBore, "Bore");
    RegisterField("cutWidening", cutWidening, "Bore");
    RegisterField("boreDetail", boreDetail, "Bore");
    RegisterFieldTooltip("terrainObjectName", "Object with the Terrain Manager whose roads' tunnels are lined. "
        "Empty: this object's, else the scene's first.");
    RegisterFieldTooltip("surfaceMaterial", "Material of the roadbed (with Road markings on, it draws the road's "
        "markings).");
    RegisterFieldTooltip("wallMaterial", "Material of the walls (glazed tile in the city's tubes).");
    RegisterFieldTooltip("ceilingMaterial", "Material of the ceiling.");
    RegisterFieldTooltip("structureMaterial", "Material of the curb, the catwalk and the entrance frames.");
    RegisterFieldTooltip("lightMaterial", "Material of the light strips under the ceiling (emissive).");
    RegisterFieldTooltip("waterMaterial", "Material of the standing water in a flooded tube (a Road's Tunnel Flood).");
    RegisterFieldTooltip("clearance", "Metres from the roadbed to the ceiling.");
    RegisterFieldTooltip("catwalkSide", "The raised walkway (the escape path): 1 right of the road looking along "
        "it, -1 left, 0 none (a curb on both sides).");
    RegisterFieldTooltip("catwalkWidth", "Metres: width of the catwalk.");
    RegisterFieldTooltip("catwalkHeight", "Metres the catwalk stands above the roadbed.");
    RegisterFieldTooltip("curbWidth", "Metres: width of the curb on the side without the catwalk.");
    RegisterFieldTooltip("curbHeight", "Metres the curb stands above the roadbed.");
    RegisterFieldTooltip("lightHeight", "Metres: height of the light strip along each wall.");
    RegisterFieldTooltip("lightDrop", "Metres from the ceiling down to the top of the light strip.");
    RegisterFieldTooltip("entranceFrame", "Metres: width of the concrete frame round each entrance's opening.");
    RegisterFieldTooltip("crownRise", "Metres the ceiling's middle rises over its edges (an arch); 0: flat, as in "
        "the city's river tubes, whose round top holds the exhaust duct over a flat ceiling.");
    RegisterFieldTooltip("trenchWall", "Metres: thickness of the open trench's retaining walls (a Road's Tunnel Roofs: "
        "outside the roofed part).");
    RegisterFieldTooltip("trenchParapet", "Metres the trench walls stand over the roadbed where the trench meets grade; "
        "they rise from there to the entrance frame's head.");
    RegisterFieldTooltip("step", "Metres between the liner's cross-sections (also one at each of the road's points).");
    RegisterFieldTooltip("boreMargin", "Bore tunnels: metres of rock cleared round the liner (a volume edit's soft "
        "edge leaves about a metre of rock inside its shape).");
    RegisterFieldTooltip("boxSection", "Bore tunnels: metres behind each entrance bored as a box (cut-and-cover, "
        "where the cover is thin); the round tube runs between.");
    RegisterFieldTooltip("roundBore", "Bore tunnels: a round tube between the box sections (shield-driven, as the "
        "river tunnels' cast-iron rings), the rock put back under the roadbed. Off: a box all through.");
    RegisterFieldTooltip("cutWidening", "Bore tunnels: metres the open cut to each entrance is wider than the box "
        "bore, each side.");
    RegisterFieldTooltip("boreDetail", "Bore tunnels: volume detail of the bore's edits (1, 2 or 4).");
}

TerrainManager* RoadTunnels::ResolveManager() const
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

void RoadTunnels::Clear()
{
    if (Owner && Owner->GetScene())
        for (const uint64_t id : m_objects) Owner->GetScene()->QueueRemoveObject(id);
    m_objects.clear();
    m_tunnelCount = 0;
}

void RoadTunnels::ClearCuts()
{
    if (m_cutManager) m_cutManager->ClearNearStitchCuts(TerrainManager::NearCutSource::Tunnels);
    m_cutManager = nullptr;
    m_cutHashes.clear();
}

void RoadTunnels::OnDestroy()
{
    Clear();
    ClearCuts();
}

glm::vec2 RoadTunnels::InsideHalfWidths(float roadHalfWidth) const
{
    const float walk = std::max(catwalkWidth, 0.f), curb = std::max(curbWidth, 0.f);
    const float left = roadHalfWidth + (catwalkSide < 0 ? walk : curb);
    const float right = roadHalfWidth + (catwalkSide > 0 ? walk : curb);
    return {left, right};
}

TerrainTrail::DeckSpan RoadTunnels::RoofOf(const TerrainTrail& trail, const TerrainTrail::DeckSpan& span,
    float length)
{
    const auto roofs = RoofsOf(trail, span, length);
    if (!roofs.empty()) return roofs.front();
    const float from = std::clamp(span.from, 0.f, length);
    return {from, from};
}

std::vector<TerrainTrail::DeckSpan> RoadTunnels::RoofsOf(const TerrainTrail& trail, const TerrainTrail::DeckSpan& span,
    float length)
{
    const float from = std::clamp(span.from, 0.f, length), to = std::clamp(span.to, 0.f, length);
    std::vector<TerrainTrail::DeckSpan> roofs;
    for (const auto& roof : trail.tunnelRoofs)
        if (roof.to > from && roof.from < to && roof.to - roof.from > 1.e-3f)
            roofs.push_back({std::max(roof.from, from), std::min(roof.to, to)});
    std::sort(roofs.begin(), roofs.end(), [](const auto& a, const auto& b) { return a.from < b.from; });
    // Overlapping roofs as one.
    std::vector<TerrainTrail::DeckSpan> merged;
    for (const auto& roof : roofs)
        if (!merged.empty() && roof.from <= merged.back().to) merged.back().to = std::max(merged.back().to, roof.to);
        else merged.push_back(roof);
    // An authored stretch without roofs is roofed all through.
    if (merged.empty() && !trail.roofsGiven) merged.push_back({from, to});
    return merged;
}

RoadTunnels::Geometry RoadTunnels::BuildTunnel(const TerrainTrail& trail, float length,
    const TerrainTrail::DeckSpan& span, const GroundQuery& groundAt, const GroundQuery& capAt) const
{
    Geometry geometry;
    if (!trail.road || trail.points.size() < 2 || trail.heights.size() != trail.points.size()) return geometry;
    const float from = std::clamp(span.from, 0.f, length), to = std::clamp(span.to, 0.f, length);
    if (to - from < .1f) return geometry;
    const auto& road = *trail.road;

    // The roofed parts; open cuts between them and at the ends.
    const std::vector<TerrainTrail::DeckSpan> roofs = RoofsOf(trail, span, length);
    struct Open { float a, b; bool roofBefore, roofAfter; };
    std::vector<Open> opens;
    {
        float cursor = from;
        bool afterRoof = false;
        for (const auto& roof : roofs)
        {
            if (roof.from - cursor > .1f) opens.push_back({cursor, roof.from, afterRoof, true});
            cursor = std::max(cursor, roof.to);
            afterRoof = true;
        }
        if (to - cursor > .1f) opens.push_back({cursor, to, afterRoof, false});
    }
    // Cross-sections: every `step` metres, at the road's points, at both ends
    // and at every roof's ends.
    std::vector<float> stations{from, to};
    for (const auto& roof : roofs) { stations.push_back(roof.from); stations.push_back(roof.to); }
    const float spacing = std::max(step, .5f);
    for (float s = from + spacing; s < to - .25f * spacing; s += spacing) stations.push_back(s);
    float arc = 0.f;
    for (size_t i = 1; i < trail.points.size(); ++i)
    {
        arc += glm::length(trail.points[i] - trail.points[i - 1]);
        if (arc > from + .05f && arc < to - .05f) stations.push_back(arc);
    }
    std::sort(stations.begin(), stations.end());
    stations.erase(std::unique(stations.begin(), stations.end(), [](float a, float b) { return b - a < .05f; }),
        stations.end());

    struct Section
    {
        glm::vec2 p{0.f}, right{1.f, 0.f};
        float s = 0.f, y = 0.f, half = 0.f;
        glm::vec2 inside{0.f};   // to the left wall, to the right wall
    };
    const auto sectionAtS = [&](float s)
    {
        Section section;
        glm::vec2 direction;
        PointAt(trail.points, s, section.p, direction);
        // Mitred between the two pieces meeting at a road point.
        glm::vec2 before, after, ignored;
        PointAt(trail.points, std::max(s - .05f, 0.f), ignored, before);
        PointAt(trail.points, std::min(s + .05f, length), ignored, after);
        direction = Unit(before + after, direction);
        section.right = glm::vec2(direction.y, -direction.x);   // clockwise (x east, z north)
        section.s = s;
        section.y = trail.HeightAt(s);
        section.half = glm::mix(road.halfWidth0, road.halfWidth1, length > 0.f ? s / length : 0.f);
        section.inside = InsideHalfWidths(section.half);
        return section;
    };
    std::vector<Section> sections;
    for (const float s : stations) sections.push_back(sectionAtS(s));
    const auto place = [](const Section& section, glm::vec2 q)
    {
        return glm::vec3(section.p.x + section.right.x * q.x, section.y + q.y, section.p.y + section.right.y * q.x);
    };
    const float ceiling = std::max(clearance, 1.f);
    const float walkHeight = std::max(catwalkHeight, 0.f), curb = std::max(curbHeight, 0.f);
    const float leftFoot = catwalkSide < 0 ? walkHeight : curb, rightFoot = catwalkSide > 0 ? walkHeight : curb;
    const float rise = std::max(crownRise, 0.f);
    const float lightTop = ceiling - std::clamp(lightDrop, 0.f, ceiling);
    const float lightBottom = std::max(lightTop - std::max(lightHeight, 0.f), std::max(leftFoot, rightFoot));
    using Profile = std::array<glm::vec2, 2>;
    enum class Part { All, Roofed, Open };
    const auto roofed = [&](const Section& a, const Section& b) {
        for (const auto& roof : roofs)
            if (a.s >= roof.from - .01f && b.s <= roof.to + .01f) return true;
        return false;
    };
    const auto sweep = [&](std::vector<glm::vec3>& out, const auto& piece, glm::vec2 n, Part part = Part::All)
    {
        for (size_t i = 0; i + 1 < sections.size(); ++i)
        {
            const Section& a = sections[i];
            const Section& b = sections[i + 1];
            if (part != Part::All && roofed(a, b) != (part == Part::Roofed)) continue;
            const Profile pa = piece(a), pb = piece(b);
            if (glm::length(pa[1] - pa[0]) < 1.e-4f && glm::length(pb[1] - pb[0]) < 1.e-4f) continue;
            const glm::vec2 right = Unit(a.right + b.right);
            Quad(out, place(a, pa[0]), place(a, pa[1]), place(b, pb[0]), place(b, pb[1]),
                glm::vec3(right.x * n.x, n.y, right.y * n.x));
        }
    };
    // The roadbed: up, with each corner's road-space position.
    for (size_t i = 0; i + 1 < sections.size(); ++i)
    {
        const Section& a = sections[i];
        const Section& b = sections[i + 1];
        const glm::vec3 corner[4] = {place(a, {-a.half, 0.f}), place(a, {a.half, 0.f}),
            place(b, {-b.half, 0.f}), place(b, {b.half, 0.f})};
        const glm::vec2 roadSpace[4] = {{a.s, -a.half}, {a.s, a.half}, {b.s, -b.half}, {b.s, b.half}};
        for (const auto& t : {std::array<int, 3>{0, 2, 1}, std::array<int, 3>{1, 2, 3}})
        {
            const bool up = glm::cross(corner[t[1]] - corner[t[0]], corner[t[2]] - corner[t[0]]).y >= 0.f;
            for (const int k : {t[0], up ? t[1] : t[2], up ? t[2] : t[1]})
            {
                geometry.surface.push_back(corner[k]);
                geometry.surfaceRoad.push_back(roadSpace[k]);
            }
        }
    }
    // Curb or catwalk on each side: its face toward the road and its top.
    sweep(geometry.structure, [&](const Section& c) { return Profile{{{-c.half, 0.f}, {-c.half, leftFoot}}}; },
        {1.f, 0.f});
    sweep(geometry.structure, [&](const Section& c) { return Profile{{{-c.half, leftFoot}, {-c.inside.x, leftFoot}}}; },
        {0.f, 1.f});
    sweep(geometry.structure, [&](const Section& c) { return Profile{{{c.half, 0.f}, {c.half, rightFoot}}}; },
        {-1.f, 0.f});
    sweep(geometry.structure, [&](const Section& c) { return Profile{{{c.half, rightFoot}, {c.inside.y, rightFoot}}}; },
        {0.f, 1.f});
    // Walls from the curb and catwalk tops to the ceiling, and the ceiling.
    sweep(geometry.walls, [&](const Section& c) { return Profile{{{-c.inside.x, leftFoot}, {-c.inside.x, ceiling}}}; },
        {1.f, 0.f}, Part::Roofed);
    sweep(geometry.walls, [&](const Section& c) { return Profile{{{c.inside.y, rightFoot}, {c.inside.y, ceiling}}}; },
        {-1.f, 0.f}, Part::Roofed);
    const size_t ceilingPieces = CeilingLine(-sections.front().inside.x, sections.front().inside.y, ceiling, rise).size() - 1;
    for (size_t k = 0; k < ceilingPieces; ++k)
    {
        const std::vector<glm::vec2> first = CeilingLine(-sections.front().inside.x, sections.front().inside.y,
            ceiling, rise);
        // Facing down and into the arch (its centre is under the middle).
        const glm::vec2 middle = .5f * (first[k] + first[k + 1]);
        const glm::vec2 inward = Unit(glm::vec2(.5f * (first.front().x + first.back().x), ceiling - 100.f) - middle,
            {0.f, -1.f});
        sweep(geometry.ceiling, [&](const Section& c) {
            const std::vector<glm::vec2> line = CeilingLine(-c.inside.x, c.inside.y, ceiling, rise);
            return Profile{{line[k], line[k + 1]}}; }, inward, Part::Roofed);
    }
    // The light strips, just off each wall.
    if (lightTop > lightBottom)
    {
        const float off = .03f;
        sweep(geometry.lights, [&](const Section& c) {
            return Profile{{{-c.inside.x + off, lightBottom}, {-c.inside.x + off, lightTop}}}; }, {1.f, 0.f},
            Part::Roofed);
        sweep(geometry.lights, [&](const Section& c) {
            return Profile{{{c.inside.y - off, lightBottom}, {c.inside.y - off, lightTop}}}; }, {-1.f, 0.f},
            Part::Roofed);
    }
    // Standing water: level over the stretch's lowest roadbed point, wall to
    // wall wherever the roadbed is under it (cut where the road rises out).
    if (trail.tunnelFlood > 0.f)
    {
        float lowest = std::numeric_limits<float>::infinity();
        for (const Section& c : sections) lowest = std::min(lowest, c.y);
        const float level = lowest + trail.tunnelFlood;
        const auto between = [](const Section& a, const Section& b, float t)
        {
            Section c;
            c.p = glm::mix(a.p, b.p, t);
            c.right = Unit(glm::mix(a.right, b.right, t), a.right);
            c.s = glm::mix(a.s, b.s, t);
            c.y = glm::mix(a.y, b.y, t);
            c.half = glm::mix(a.half, b.half, t);
            c.inside = glm::mix(a.inside, b.inside, t);
            return c;
        };
        for (size_t i = 0; i + 1 < sections.size(); ++i)
        {
            Section a = sections[i], b = sections[i + 1];
            if (a.y >= level && b.y >= level) continue;
            if (a.y >= level) a = between(a, b, (a.y - level) / (a.y - b.y));
            else if (b.y >= level) b = between(a, b, (level - a.y) / (b.y - a.y));
            const auto at = [&](const Section& c, float across) { return place(c, {across, level - c.y}); };
            Quad(geometry.water, at(a, -a.inside.x), at(a, a.inside.y), at(b, -b.inside.x), at(b, b.inside.y),
                {0.f, 1.f, 0.f});
        }
    }
    // The entrance frames reach at least as far round as an authored bore
    // (boreMargin and a box's rounding), so its edge never shows.
    const float frame = std::max(entranceFrame, 0.f);
    const float cover = std::max(frame, std::max(boreMargin, 0.f) + .4f);
    const float head = ceiling + rise + cover;
    const float thick = std::max(trenchWall, .05f);
    const float parapet = std::clamp(trenchParapet, std::max(leftFoot, rightFoot) + .05f, head);
    // The ground over the roadbed (metres) beside a section's walls (the
    // higher side): none without groundAt or where it is unknown.
    const auto groundOver = [&](const Section& c, float reach) -> std::optional<float>
    {
        if (!groundAt) return std::nullopt;
        std::optional<float> best;
        for (const float across : {-c.inside.x - reach, c.inside.y + reach})
        {
            const glm::vec2 q = c.p + c.right * across;
            if (const auto ground = groundAt(q.x, q.y))
                best = std::max(best.value_or(-std::numeric_limits<float>::infinity()), *ground - c.y);
        }
        return best;
    };
    // A portal's headwall top over the roadbed: the frame's head, or the
    // ground over the entrance (a few metres in, across the tube) plus the
    // parapet where that is higher. inward: +1 the roof runs on past s.
    // Per column: the ground just behind the portal's face at `across` (metres
    // right of the road's middle), so the headwall's top follows the bank it
    // stands in instead of standing over it where the ground falls away
    // (2026-12-10: flat headwalls stood as slabs in front of sloped banks).
    const float headReach = std::max(cover, thick);
    const auto headTopAcross = [&](float s, float inward, float across)
    {
        if (!groundAt) return head;
        const Section c = sectionAtS(std::clamp(s + .5f * inward, from, to));
        const glm::vec2 q = c.p + c.right * across;
        const auto ground = groundAt(q.x, q.y);
        return ground ? std::clamp(*ground - c.y + parapet, head, head + 40.f) : head;
    };
    const auto headTopAt = [&](float s, float inward)
    {
        const Section c = sectionAtS(std::clamp(s, from, to));
        float lowest = std::numeric_limits<float>::infinity();
        for (const float across : {-c.inside.x - headReach, -c.inside.x, 0.f, c.inside.y, c.inside.y + headReach})
            lowest = std::min(lowest, headTopAcross(s, inward, across));
        return lowest;
    };
    // The retaining walls' tops in an open part: holding back the ground
    // beside them, a parapet over it, no higher than the portal's headwall
    // next to them; without the ground, rising from the parapet at an open
    // end to the frame's head at a roof.
    const auto openOf = [&](float s) -> const Open* {
        for (const Open& open : opens)
            if (s >= open.a - .01f && s <= open.b + .01f) return &open;
        return nullptr;
    };
    // Under a deck over the cut the walls stop at its underside (both walls' lines).
    const auto capOver = [&](const Section& c) {
        float limit = std::numeric_limits<float>::infinity();
        if (!capAt) return limit;
        for (const float across : {-c.inside.x - thick * .5f, c.inside.y + thick * .5f})
        {
            const glm::vec2 q = c.p + c.right * across;
            if (const auto cap = capAt(q.x, q.y)) limit = std::min(limit, *cap - c.y);
        }
        return limit;
    };
    const auto wallTopFree = [&](const Section& c)
    {
        const Open* open = openOf(c.s);
        if (!open) return head;
        float limit = head + 40.f;
        if (open->roofBefore) limit = std::min(limit, headTopAt(open->a, -1.f));
        if (open->roofAfter) limit = std::min(limit, headTopAt(open->b, 1.f));
        if (const auto ground = groundOver(c, thick + 1.5f)) return std::clamp(*ground + parapet, parapet, limit);
        const float lowEnd = open->roofBefore ? head : parapet, highEnd = open->roofAfter ? head : parapet;
        const float t = open->b - open->a > 1.e-3f ? (c.s - open->a) / (open->b - open->a) : 0.f;
        return glm::mix(lowEnd, highEnd, t);
    };
    const auto wallTop = [&](const Section& c) { return std::max(std::min(wallTopFree(c), capOver(c)), .05f); };
    const float base = -.3f;   // the walls' foot, under the roadbed
    // The roofed liner's outside (top slab and outer sides, out to the ground cuts'
    // edges): where the ground over a tube dips below its top or is cut away (a
    // portal at a bank's foot) the tube shows as a closed box, not open from above.
    sweep(geometry.structure, [&](const Section& c) {
        return Profile{{{-c.inside.x - thick, head}, {c.inside.y + thick, head}}}; }, {0.f, 1.f}, Part::Roofed);
    sweep(geometry.structure, [&](const Section& c) {
        return Profile{{{-c.inside.x - thick, head}, {-c.inside.x - thick, base}}}; }, {-1.f, 0.f}, Part::Roofed);
    sweep(geometry.structure, [&](const Section& c) {
        return Profile{{{c.inside.y + thick, base}, {c.inside.y + thick, head}}}; }, {1.f, 0.f}, Part::Roofed);
    sweep(geometry.structure, [&](const Section& c) {
        return Profile{{{-c.inside.x, leftFoot}, {-c.inside.x, wallTop(c)}}}; }, {1.f, 0.f}, Part::Open);
    sweep(geometry.structure, [&](const Section& c) {
        return Profile{{{c.inside.y, rightFoot}, {c.inside.y, wallTop(c)}}}; }, {-1.f, 0.f}, Part::Open);
    sweep(geometry.structure, [&](const Section& c) {
        return Profile{{{-c.inside.x - thick, wallTop(c)}, {-c.inside.x - thick, base}}}; }, {-1.f, 0.f}, Part::Open);
    sweep(geometry.structure, [&](const Section& c) {
        return Profile{{{c.inside.y + thick, base}, {c.inside.y + thick, wallTop(c)}}}; }, {1.f, 0.f}, Part::Open);
    sweep(geometry.structure, [&](const Section& c) {
        return Profile{{{-c.inside.x - thick, wallTop(c)}, {-c.inside.x, wallTop(c)}}}; }, {0.f, 1.f}, Part::Open);
    sweep(geometry.structure, [&](const Section& c) {
        return Profile{{{c.inside.y, wallTop(c)}, {c.inside.y + thick, wallTop(c)}}}; }, {0.f, 1.f}, Part::Open);
    // The open ends of the stretch: the walls' ends closed.
    const auto endFace = [&](const Section& section, bool last, glm::vec2 low, glm::vec2 high)
    {
        if (high.x - low.x < 1.e-4f || high.y - low.y < 1.e-4f) return;
        const glm::vec2 forward(-section.right.y, section.right.x);
        const glm::vec3 outward = last ? glm::vec3(forward.x, 0.f, forward.y) : glm::vec3(-forward.x, 0.f, -forward.y);
        Quad(geometry.structure, place(section, low), place(section, {high.x, low.y}),
            place(section, {low.x, high.y}), place(section, high), outward);
    };
    for (const Open& open : opens)
        for (const bool last : {false, true})
        {
            if (last ? open.roofAfter : open.roofBefore) continue;   // a portal there
            const Section& section = last ? sections.back() : sections.front();
            const float top = wallTop(section);
            endFace(section, last, {-section.inside.x - thick, base}, {-section.inside.x, top});
            endFace(section, last, {section.inside.y, base}, {section.inside.y + thick, top});
        }
    // Portals: the frame round the opening at each roof end, facing out of
    // the tube, and the headwall over it up to the ground (so the ground
    // never shows over the frame), capped, its ends closed.
    const auto sectionAt = [&](float s) -> const Section& {
        size_t best = 0;
        for (size_t i = 1; i < sections.size(); ++i)
            if (std::abs(sections[i].s - s) < std::abs(sections[best].s - s)) best = i;
        return sections[best];
    };
    for (const auto& roof : roofs)
        for (const bool last : {false, true})
        {
            if (frame <= 0.f) break;
            const float at = last ? roof.to : roof.from;
            const Section& section = sectionAt(at);
            const glm::vec2 forward(-section.right.y, section.right.x);
            const glm::vec3 outward = last ? glm::vec3(forward.x, 0.f, forward.y) : glm::vec3(-forward.x, 0.f, -forward.y);
            const auto rectangle = [&](glm::vec2 low, glm::vec2 high)
            {
                if (high.x - low.x < 1.e-4f || high.y - low.y < 1.e-4f) return;
                Quad(geometry.structure, place(section, low), place(section, {high.x, low.y}),
                    place(section, {low.x, high.y}), place(section, high), outward);
            };
            const float left = -section.inside.x, right = section.inside.y, foot = -cover;
            rectangle({left - cover, foot}, {left, head});                 // left pier
            rectangle({right, foot}, {right + cover, head});               // right pier
            rectangle({-section.half, foot}, {section.half, 0.f});         // the sill under the roadbed
            // The lintel: from the ceiling's line up to the frame's head.
            const std::vector<glm::vec2> line = CeilingLine(left, right, ceiling, rise);
            for (size_t k = 0; k + 1 < line.size(); ++k)
                Quad(geometry.structure, place(section, line[k]), place(section, {line[k].x, head}),
                    place(section, line[k + 1]), place(section, {line[k + 1].x, head}), outward);
            rectangle({left, foot}, {-section.half, 0.f});                 // the curb's and catwalk's ends
            rectangle({left, 0.f}, {-section.half, leftFoot});
            rectangle({section.half, foot}, {right, 0.f});
            rectangle({section.half, 0.f}, {right, rightFoot});
            // The headwall over the frame, in columns that follow the bank behind it.
            const float inward = last ? -1.f : 1.f;
            const float l = left - headReach, r = right + headReach;
            constexpr int Columns = 8;
            std::array<float, Columns + 1> xs{}, tops{};
            // Level, at the lowest ground along its face (the bank shows over it,
            // the wall never stands clear of it), never under the frame's head.
            float lowest = std::numeric_limits<float>::infinity();
            for (int k = 0; k <= Columns; ++k)
            {
                xs[k] = l + (r - l) * float(k) / float(Columns);
                lowest = std::min(lowest, headTopAcross(at, inward, xs[k]));
            }
            tops.fill(lowest);
            const float highest = lowest;
            if (highest > head + .05f)
            {
                const glm::vec2 back = inward * forward;
                const float depth = .6f;
                const auto at3 = [&](glm::vec2 q, float in) {
                    return place(section, q) + glm::vec3(back.x, 0.f, back.y) * in; };
                for (int k = 0; k < Columns; ++k)
                {
                    if (tops[k] <= head + .05f && tops[k + 1] <= head + .05f) continue;
                    Quad(geometry.structure, place(section, {xs[k], head}), place(section, {xs[k + 1], head}),
                        place(section, {xs[k], tops[k]}), place(section, {xs[k + 1], tops[k + 1]}), outward);
                    Quad(geometry.structure, at3({xs[k], tops[k]}, 0.f), at3({xs[k + 1], tops[k + 1]}, 0.f),
                        at3({xs[k], tops[k]}, depth), at3({xs[k + 1], tops[k + 1]}, depth), {0.f, 1.f, 0.f});
                }
                for (const int k : {0, Columns})
                    if (tops[k] > head + .05f)
                        Quad(geometry.structure, at3({xs[k], head}, 0.f), at3({xs[k], tops[k]}, 0.f),
                            at3({xs[k], head}, depth), at3({xs[k], tops[k]}, depth),
                            k == 0 ? glm::vec3(-section.right.x, 0.f, -section.right.y)
                                   : glm::vec3(section.right.x, 0.f, section.right.y));
            }
        }
    // The ground each open part takes (TerrainManager::SetNearStitchCuts):
    // out to the retaining walls' outer faces, in pieces of at most 40 m (a
    // cut belongs to one cell and reaches only its neighbours). Its border
    // runs at the ground beside the walls, so the street meets their outer
    // faces; inside, the terrain draws nothing and the liner is the floor.
    for (const Open& open : opens)
    {
        std::vector<const Section*> run;
        for (const Section& c : sections)
            if (c.s >= open.a - .01f && c.s <= open.b + .01f) run.push_back(&c);
        // A short open part (under a section step, e.g. a portal at a bank's toe)
        // still cuts its ground: its two ends.
        std::array<Section, 2> ends;
        if (run.size() < 2)
        {
            if (open.b - open.a < .2f) continue;
            ends = {sectionAtS(open.a), sectionAtS(open.b)};
            run = {&ends[0], &ends[1]};
        }
        const auto groundAtSection = [&](const Section& c) {
            const auto ground = groundOver(c, thick + 1.5f);
            return c.y + (ground ? std::max(*ground, 0.f) : std::max(wallTop(c) - parapet, 0.f));
        };
        size_t first = 0;
        while (first + 1 < run.size())
        {
            size_t last = first + 1;
            while (last + 1 < run.size() && run[last + 1]->s - run[first]->s <= 40.f) ++last;
            // Overlapping the next piece a little, so no sliver of ground stays between them.
            const float back = first > 0 ? -.5f : 0.f, ahead = last + 1 < run.size() ? .5f : 0.f;
            const auto lift = [&](const Section& c, float across, float push, bool road = false) {
                const glm::vec2 forward(-c.right.y, c.right.x);
                const glm::vec2 q = c.p + c.right * across + forward * push;
                return glm::vec3(q.x, road ? c.y : groundAtSection(c), q.y);
            };
            // At an open end (the road comes in at grade) the border crosses the road at
            // its own height between the walls, so the ground meets the roadbed there
            // instead of rising to the walls' tops across it (a step at a bank's toe).
            const bool openStart = first == 0 && !open.roofBefore;
            const bool openEnd = last + 1 == run.size() && !open.roofAfter;
            std::vector<glm::vec3> border;
            for (size_t k = first; k <= last; ++k)
                border.push_back(lift(*run[k], -run[k]->inside.x - thick, k == first ? back : k == last ? ahead : 0.f));
            if (openEnd)
            {
                border.push_back(lift(*run[last], -run[last]->inside.x, ahead, true));
                border.push_back(lift(*run[last], run[last]->inside.y, ahead, true));
            }
            for (size_t k = last + 1; k-- > first;)
                border.push_back(lift(*run[k], run[k]->inside.y + thick, k == first ? back : k == last ? ahead : 0.f));
            if (openStart)
            {
                border.push_back(lift(*run[first], run[first]->inside.y, back, true));
                border.push_back(lift(*run[first], -run[first]->inside.x, back, true));
            }
            float low = std::numeric_limits<float>::infinity();
            for (size_t k = first; k <= last; ++k) low = std::min(low, run[k]->y);
            geometry.groundCuts.push_back(std::move(border));
            geometry.groundCutFloors.push_back(low);
            first = last;
        }
    }
    return geometry;
}

void RoadTunnels::PrepareGeometry(IGraphicsProvider* provider)
{
    auto* manager = ResolveManager();
    if (!manager || !Owner || !Owner->GetScene() || !provider) return;
    auto* scene = Owner->GetScene();
    if (scene->IsIncrementalRestoreActive()) return;   // the editor restoring: wait for all roads
    {
        TerrainTrailNetwork::CutCrossing crossing;
        crossing.headroom = std::max(crossingHeadroom, 0.f);
        crossing.slab = std::max(crossingSlab, 0.f);
        crossing.wallReach = std::max(std::max(catwalkWidth, curbWidth), 0.f) + std::max(trenchWall, .05f);
        manager->SetCutCrossing(crossing);
    }
    const auto network = manager->GetTrails();
    uint64_t settings = 1469598103934665603ull;
    const float fields[] = {clearance, float(catwalkSide), catwalkWidth, catwalkHeight, curbWidth, curbHeight,
        lightHeight, lightDrop, entranceFrame, crownRise, step, colliders ? 1.f : 0.f, trenchWall, trenchParapet};
    Mix(settings, fields, sizeof(fields));
    for (const std::string* material : {&surfaceMaterial, &wallMaterial, &ceilingMaterial, &structureMaterial,
            &lightMaterial, &waterMaterial})
    {
        Mix(settings, material->data(), material->size());
        Mix(settings, "|", 1);
    }
    // The ground shapes the walls, headwalls and cuts: build again once it is there.
    const float hasField = manager->PeekTerrainField() ? 1.f : 0.f;
    Mix(settings, &hasField, sizeof(hasField));
    const uint64_t signature = network ? network->Signature() : 0;
    if (signature == m_networkSignature && settings == m_settingsSignature) return;
    const auto buildStart = std::chrono::steady_clock::now();
    Clear();
    m_networkSignature = signature;
    m_settingsSignature = settings;
    if (!network || !Owner->IsEnabledInHierarchy()) { ClearCuts(); return; }

    using Vertex = Mesh::Vertex;
    GroundQuery ground;
    if (const auto field = manager->PeekTerrainField())
        ground = [field](float x, float z) -> std::optional<float>
        {
            const auto surface = field->SurfaceAt(x, z);
            return surface ? std::optional<float>(surface->height) : std::nullopt;
        };
    const auto& trails = network->Trails();
    const auto& lengths = network->TrailLengths();
    const std::vector<uint32_t> records = network->RecordTexels();
    // road: the roadbed's road-space positions (uv, metres) and its road's
    // record texel (uv1.x) for the markings (Material::roadMarkings).
    const auto addObject = [&](const std::string& name, const std::vector<glm::vec3>& triangles,
        const std::string& material, bool collide, const std::vector<glm::vec2>* road = nullptr, uint32_t record = 0)
    {
        if (triangles.size() < 3) return;
        std::vector<Vertex> vertices;
        vertices.reserve(triangles.size());
        for (size_t t = 0; t + 2 < triangles.size(); t += 3)
        {
            const glm::vec3 a = triangles[t], b = triangles[t + 1], c = triangles[t + 2];
            const glm::vec3 normal = glm::normalize(glm::cross(b - a, c - a) + glm::vec3(0.f, 1.e-9f, 0.f));
            glm::vec3 tangent = std::abs(glm::normalize(b - a).y) < std::abs(glm::normalize(c - a).y) ? b - a : c - a;
            tangent = glm::normalize(tangent - normal * glm::dot(tangent, normal) + glm::vec3(1.e-9f, 0.f, 0.f));
            for (int corner = 0; corner < 3; ++corner)
            {
                const glm::vec3 p = triangles[t + corner];
                Vertex v{};
                for (int k = 0; k < 3; ++k) { v.pos[k] = p[k]; v.normal[k] = normal[k]; v.tangent[k] = tangent[k]; }
                v.tangent[3] = 1.f;
                // Planar UVs (metres): the materials are triplanar. The
                // roadbed's are road space instead.
                v.uv[0] = p.x; v.uv[1] = p.z;
                if (road && road->size() == triangles.size())
                {
                    v.uv[0] = (*road)[t + corner].x; v.uv[1] = (*road)[t + corner].y;
                    v.uv1[0] = float(record);
                }
                for (int k = 0; k < 4; ++k) v.color[k] = 1.f;
                vertices.push_back(v);
            }
        }
        auto* object = scene->AddObject(name);
        object->runtimeOnly = true;
        if (manager->Owner) scene->SetParentLocal(object, manager->Owner);
        auto* mesh = object->AddComponent<Mesh>();
        if (!mesh->SetAuthoredVertices(std::move(vertices)))
        {
            scene->QueueRemoveObject(scene->GetObjectId(object));
            return;
        }
        mesh->CreateBuffer(provider->GetBufferFactory());
        auto* surface = object->AddComponent<Material>();
        auto json = Engine::Serialization::JsonValue::MakeObject();
        json.Set("materialAsset", Engine::Serialization::JsonValue(material));
        surface->Deserialize(json);
        surface->OnAfterDeserialize(provider);
        if (colliders && collide)
        {
            auto* collider = object->AddComponent<MeshObjectCollider>();
            collider->convex = false;
            auto* body = object->AddComponent<RigidBody>();
            body->bodyType = "Static";
            body->useGravity = false;
        }
        m_objects.push_back(scene->GetObjectId(object));
    };
    // The undersides of other roads' decks over a cut (derived crossings): the cut's
    // walls stop under them.
    const auto deckCap = [&](uint32_t own) -> GroundQuery {
        struct DeckPiece { glm::vec2 a, b; float ya, yb, reach; };
        std::vector<DeckPiece> pieces;
        for (uint32_t index = 0; index < trails.size(); ++index)
        {
            const auto& other = trails[index];
            if (index == own || other.decks.empty() || other.heights.size() != other.points.size()) continue;
            const float reach = (other.road ? std::max(other.road->halfWidth0, other.road->halfWidth1) : other.core) + 1.f;
            float arc = 0.f;
            for (size_t i = 1; i < other.points.size(); ++i)
            {
                const float length = glm::length(other.points[i] - other.points[i - 1]);
                const float middle = arc + .5f * length;
                if (other.OnDeck(middle))
                    pieces.push_back({other.points[i - 1], other.points[i], other.heights[i - 1], other.heights[i], reach});
                arc += length;
            }
        }
        if (pieces.empty()) return {};
        const float slab = std::max(crossingSlab, 0.f);
        return [pieces, slab](float x, float z) -> std::optional<float> {
            std::optional<float> lowest;
            const glm::vec2 p(x, z);
            for (const auto& piece : pieces)
            {
                const glm::vec2 d = piece.b - piece.a;
                const float t = std::clamp(glm::dot(p - piece.a, d) / std::max(glm::dot(d, d), 1.e-6f), 0.f, 1.f);
                if (glm::length(p - (piece.a + d * t)) > piece.reach) continue;
                const float under = glm::mix(piece.ya, piece.yb, t) - slab;
                lowest = std::min(lowest.value_or(under), under);
            }
            return lowest;
        };
    };
    // The open parts' ground cuts, by the cell holding each one's middle.
    std::map<TerrainManager::Cell, std::vector<TerrainStampCut>> cuts;
    const float cellSpanX = float(manager->cellsX) * manager->cellWidth;
    const float cellSpanZ = float(manager->cellsY) * manager->cellDepth;
    for (uint32_t index = 0; index < trails.size(); ++index)
        for (size_t k = 0; k < trails[index].tunnels.size(); ++k)
        {
            const Geometry geometry = BuildTunnel(trails[index], lengths[index], trails[index].tunnels[k], ground,
                deckCap(index));
            if (geometry.surface.empty()) continue;
            const std::string name = "Tunnel " + std::to_string(index) + "." + std::to_string(k);
            addObject(name + " roadbed", geometry.surface, surfaceMaterial, true, &geometry.surfaceRoad,
                index < records.size() ? records[index] : 0u);
            addObject(name + " walls", geometry.walls, wallMaterial, true);
            addObject(name + " ceiling", geometry.ceiling, ceilingMaterial, true);
            addObject(name + " structure", geometry.structure, structureMaterial, true);
            addObject(name + " lights", geometry.lights, lightMaterial, false);
            addObject(name + " water", geometry.water, waterMaterial, false);
            ++m_tunnelCount;
            for (size_t c = 0; c < geometry.groundCuts.size() && cellSpanX > 0.f && cellSpanZ > 0.f; ++c)
            {
                TerrainStampCut cut;
                if (!MakeTerrainStampCut(geometry.groundCuts[c], .3f, false, cut)) continue;
                // Down past the roadbed, up past the street beside it.
                cut.yLow = std::min(cut.yLow, geometry.groundCutFloors[c] - 3.f);
                cut.yHigh += 2.f;
                const glm::vec2 middle = .5f * (cut.low + cut.high);
                cuts[{int(std::floor(middle.x / cellSpanX)), int(std::floor(middle.y / cellSpanZ))}].push_back(
                    std::move(cut));
            }
        }
    // Hand over only the cells whose cuts changed (by content), and clear the ones that have none now.
    if (m_cutManager && m_cutManager != manager) ClearCuts();
    std::map<std::pair<int, int>, uint64_t> hashes;
    for (const auto& [cell, list] : cuts)
    {
        uint64_t hash = 1469598103934665603ull;
        for (const auto& cut : list)
        {
            Mix(hash, cut.inner.data(), cut.inner.size() * sizeof(glm::vec3));
            Mix(hash, &cut.yLow, sizeof(cut.yLow));
            Mix(hash, &cut.yHigh, sizeof(cut.yHigh));
        }
        hashes[cell] = hash;
    }
    for (const auto& [cell, hash] : m_cutHashes)
        if (!hashes.count(cell)) manager->SetNearStitchCuts(cell, nullptr, TerrainManager::NearCutSource::Tunnels);
    for (auto& [cell, list] : cuts)
    {
        const auto previous = m_cutHashes.find(cell);
        if (previous != m_cutHashes.end() && previous->second == hashes[cell]) continue;
        manager->SetNearStitchCuts(cell, std::make_shared<const std::vector<TerrainStampCut>>(std::move(list)),
            TerrainManager::NearCutSource::Tunnels);
    }
    m_cutHashes = std::move(hashes);
    m_cutManager = m_cutHashes.empty() ? nullptr : manager;
    std::printf("[RoadTunnels] built %zu tunnel(s), %zu cut cell(s), ground %s, %.0f ms\n", m_tunnelCount,
        m_cutHashes.size(), ground ? "yes" : "no", std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - buildStart).count());
}

std::vector<TerrainVolumeEdit> RoadTunnels::BoreEdits(const TerrainTrail& trail, float length,
    const TerrainTrail::DeckSpan& span, const GroundQuery& groundAt) const
{
    using Edit = TerrainVolumeEdit;
    std::vector<Edit> edits;
    if (!trail.road || trail.points.size() < 2 || trail.heights.size() != trail.points.size()) return edits;
    const float from = std::clamp(span.from, 0.f, length), to = std::clamp(span.to, 0.f, length);
    if (to - from < .1f) return edits;
    const auto& road = *trail.road;
    const float margin = std::max(boreMargin, 0.f);
    const float height = std::max(clearance, 1.f) + std::max(crownRise, 0.f);   // roadbed to the crown
    const int detail = boreDetail >= 4 ? 4 : boreDetail >= 2 ? 2 : 1;

    // Across the road at s: the tube's middle (offset to the right of the
    // road's centre, the catwalk side being wider) and its inside half width.
    struct Frame
    {
        glm::vec2 middle{0.f}, direction{1.f, 0.f};
        float y = 0.f, half = 0.f;
    };
    const auto frameAt = [&](float s)
    {
        Frame frame;
        glm::vec2 p;
        PointAt(trail.points, s, p, frame.direction);
        const glm::vec2 right(frame.direction.y, -frame.direction.x);
        const glm::vec2 inside = InsideHalfWidths(glm::mix(road.halfWidth0, road.halfWidth1,
            length > 0.f ? s / length : 0.f));
        frame.middle = p + right * (.5f * (inside.y - inside.x));
        frame.half = .5f * (inside.x + inside.y);
        frame.y = trail.HeightAt(s);
        return frame;
    };
    // [a, b] cut at the road's points and into pieces of at most 16 m (an
    // edit must stay well under a cell across).
    const auto pieces = [&](float a, float b)
    {
        std::vector<float> cuts{a, b};
        float arc = 0.f;
        for (size_t i = 1; i < trail.points.size(); ++i)
        {
            arc += glm::length(trail.points[i] - trail.points[i - 1]);
            if (arc > std::min(a, b) + .5f && arc < std::max(a, b) - .5f) cuts.push_back(arc);
        }
        std::sort(cuts.begin(), cuts.end());
        std::vector<std::pair<float, float>> out;
        for (size_t i = 0; i + 1 < cuts.size(); ++i)
        {
            const int parts = std::max(1, int(std::ceil((cuts[i + 1] - cuts[i]) / 16.f)));
            for (int k = 0; k < parts; ++k)
                out.push_back({cuts[i] + (cuts[i + 1] - cuts[i]) * k / parts,
                    cuts[i] + (cuts[i + 1] - cuts[i]) * (k + 1) / parts});
        }
        return out;
    };
    // A box from a to b along the road, `widen` wider than the tube's
    // inside each side, between heights low and high.
    const auto box = [&](float a, float b, float low, float high, float widen, float reach, bool subtract)
    {
        const Frame fa = frameAt(a), fb = frameAt(b);
        const glm::vec2 along = Unit(fb.middle - fa.middle, fa.direction);
        const glm::vec2 middle = .5f * (fa.middle + fb.middle);
        Edit edit;
        edit.shape = Edit::Shape::Box;
        edit.subtract = subtract;
        edit.a = {middle.x, .5f * (low + high), middle.y};
        // Past the piece's ends by `reach`: the tube's by the margin, so a
        // joint between two boxes is cleared as deep as their sides (a soft
        // edge loses the rest); the cut's barely (its lip into the ridge).
        edit.b = {.5f * glm::length(fb.middle - fa.middle) + reach, .5f * (high - low),
            std::max(fa.half, fb.half) + widen};
        edit.yaw = glm::degrees(std::atan2(-along.y, along.x));   // the box's x along the road
        edit.radius = .3f;
        edit.blend = .5f;
        edit.detail = detail;
        edits.push_back(edit);
    };

    // The tube over the roofed part: box sections at its entrances, round
    // between. Where an open trench leads in, the first box starts a margin
    // inside so that its reach ends at the entrance (not past the trench's
    // walls into the ground beside them).
    const TerrainTrail::DeckSpan roof = RoofOf(trail, span, length);
    const bool trenchIn = roof.from - from > .1f, trenchOut = to - roof.to > .1f;
    const float tubeFrom = std::min(roof.from + (trenchIn ? margin : 0.f), roof.to);
    const float tubeTo = std::max(roof.to - (trenchOut ? margin : 0.f), tubeFrom);
    const float boxLength = std::max(boxSection, 0.f);
    const float roundFrom = std::min(roof.from + boxLength, tubeTo), roundTo = std::max(roof.to - boxLength, roundFrom);
    const bool round = roundBore && roundTo - roundFrom > 1.f;
    const auto boxBore = [&](float a, float b)
    {
        if (b - a < .05f) return;
        for (const auto& [p, q] : pieces(a, b))
        {
            const float ya = frameAt(p).y, yb = frameAt(q).y;
            box(p, q, std::min(ya, yb) - margin, std::max(ya, yb) + height + margin, margin, std::max(margin, .25f),
                true);
        }
    };
    if (!round) boxBore(tubeFrom, tubeTo);
    else
    {
        boxBore(tubeFrom, roundFrom);
        boxBore(roundTo, tubeTo);
        for (const auto& [p, q] : pieces(roundFrom, roundTo))
        {
            const Frame fa = frameAt(p), fb = frameAt(q);
            const float half = std::max(fa.half, fb.half);
            Edit tube;
            tube.shape = Edit::Shape::Capsule;
            tube.subtract = true;
            tube.a = {fa.middle.x, fa.y + .5f * height, fa.middle.y};
            tube.b = {fb.middle.x, fb.y + .5f * height, fb.middle.y};
            tube.radius = std::sqrt(half * half + .25f * height * height) + margin;
            tube.blend = .5f;
            tube.detail = detail;
            edits.push_back(tube);
            // The rock back under the roadbed: the capsule's bounds across,
            // centred on it (so the same cell owns both, this one after it).
            const glm::vec2 along = Unit(fb.middle - fa.middle, fa.direction);
            const glm::vec2 middle = .5f * (fa.middle + fb.middle);
            const float top = std::min(fa.y, fb.y) - margin;
            Edit floor;
            floor.shape = Edit::Shape::Box;
            floor.subtract = false;
            floor.a = {middle.x, top - tube.radius, middle.y};
            floor.b = {.5f * glm::length(fb.middle - fa.middle) + tube.radius + tube.blend, tube.radius,
                tube.radius + tube.blend};
            floor.yaw = glm::degrees(std::atan2(-along.y, along.x));
            floor.radius = .3f;
            floor.blend = .3f;
            floor.detail = detail;
            edits.push_back(floor);
        }
    }

    // The open trench: from just under the roadbed up past the ground (or
    // the frame's head without it), its edge inside the retaining walls, a
    // little into the tube's mouth.
    const float head = std::max(clearance, 1.f) + std::max(crownRise, 0.f) +
        std::max(std::max(entranceFrame, 0.f), margin + .4f);
    for (const bool end : {false, true})
    {
        if (end ? !trenchOut : !trenchIn) continue;
        const float a = end ? roof.to - .6f : from, b = end ? to : roof.from + .6f;
        float highest = -std::numeric_limits<float>::infinity();
        for (float s = a; s <= b + 1.f; s += 2.f)
        {
            const Frame frame = frameAt(std::min(s, b));
            highest = std::max(highest, frame.y + head);
            if (groundAt)
                if (const auto ground = groundAt(frame.middle.x, frame.middle.y)) highest = std::max(highest, *ground);
        }
        for (const auto& [p, q] : pieces(a, b))
        {
            const float ya = frameAt(p).y, yb = frameAt(q).y;
            box(p, q, std::min(ya, yb) - .3f, highest + 2.f, std::max(trenchWall, .05f) - .1f, .25f, true);
        }
    }

    // The open cuts: from each entrance out along the road while the ground
    // stands over it, from the road up past the highest ground, a little
    // into the tube's mouth.
    if (groundAt)
        for (const bool end : {false, true})
        {
            const float entrance = end ? to : from, out = end ? 1.f : -1.f;
            if (end ? entrance > length - .5f : entrance < .5f) continue;   // the road starts in the tunnel
            float reach = entrance, highest = -std::numeric_limits<float>::infinity();
            for (float s = entrance; end ? s <= length : s >= 0.f; s += out * 2.f)
            {
                if (std::abs(s - entrance) > 400.f) break;
                const Frame frame = frameAt(s);
                const std::optional<float> ground = groundAt(frame.middle.x, frame.middle.y);
                if (!ground || *ground <= frame.y + .5f) break;
                highest = std::max(highest, *ground);
                reach = s;
            }
            if (reach == entrance) continue;
            reach = std::clamp(reach + out * 2.f, 0.f, length);
            const float lip = entrance - out * .6f;
            for (const auto& [p, q] : pieces(std::min(lip, reach), std::max(lip, reach)))
            {
                const float ya = frameAt(p).y, yb = frameAt(q).y;
                box(p, q, std::min(ya, yb), highest + 2.f, margin + std::max(cutWidening, 0.f), .25f, true);
            }
        }
    return edits;
}

size_t RoadTunnels::BoreTunnels()
{
    auto* manager = ResolveManager();
    if (!manager) return 0;
    const auto network = manager->GetTrails();
    if (!network) return 0;
    const auto field = manager->GetTerrainField();
    GroundQuery ground;
    if (field)
        ground = [field](float x, float z) -> std::optional<float>
        {
            const auto surface = field->SurfaceAt(x, z);
            return surface ? std::optional<float>(surface->height) : std::nullopt;
        };
    const double spanX = double(manager->cellsX) * manager->cellWidth;
    const double spanZ = double(manager->cellsY) * manager->cellDepth;
    // Whether the cell that would own an edit already holds it (bored before).
    const auto held = [&](const TerrainVolumeEdit& edit)
    {
        if (spanX <= 0. || spanZ <= 0.) return false;
        const glm::vec3 centre = .5f * (edit.Minimum() + edit.Maximum());
        const TerrainManager::Cell owner{int(std::floor(centre.x / spanX)), int(std::floor(centre.z / spanZ))};
        const TerrainVolumeEdit local = edit.Shifted(-glm::vec3(float(owner.first * spanX), 0.f,
            float(owner.second * spanZ)));
        for (const auto& existing : manager->GetVolumeEdits(owner))
            if (SameEdit(existing, local)) return true;
        return false;
    };
    const auto& trails = network->Trails();
    const auto& lengths = network->TrailLengths();
    size_t added = 0;
    for (size_t index = 0; index < trails.size(); ++index)
        for (const auto& span : trails[index].tunnels)
        {
            const std::vector<TerrainVolumeEdit> edits = BoreEdits(trails[index], lengths[index], span, ground);
            // Its tube comes first and does not depend on the ground: bored
            // already when that is held (the ground then shows the cuts, so
            // they would not come out the same).
            if (edits.empty() || held(edits.front())) continue;
            for (const auto& edit : edits)
                if (manager->AddVolumeEdit(edit, true)) ++added;
        }
    return added;
}

bool RoadTunnels::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    bool changed = Component::DrawProperties(ui);
    if (ui.Button("Bore tunnels"))
    {
        const size_t added = BoreTunnels();
        char text[96];
        std::snprintf(text, sizeof(text), added ? "Bored: %zu volume edits added." :
            "Nothing to bore (no tunnel stretch, or bored already).", added);
        m_boreStatus = text;
        changed = changed || added > 0;
    }
    ui.Tooltip("Cuts the volume terrain for every tunnel stretch (Bore settings): saved with the terrain's cells "
        "as volume edits, as the volume brush saves them; undo takes them back. A tunnel bored already is "
        "skipped: after moving a road, undo the bore or remove its edits first.");
    if (!m_boreStatus.empty()) ui.DisabledLabel(m_boreStatus.c_str());
    return changed;
}
}
