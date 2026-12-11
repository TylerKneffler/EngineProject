// Road system phases 1 and 2 (.md/todo.md "Road system"): lane profiles,
// their marking lines, junction stations in the trail network, road paint in
// road space (the CPU twin of Object.hlsl TerrainTrailRoadPaint), the GPU
// packing, and the Road script publishing through a TerrainManager.
#include "Core/Components/Path/SplinePath.h"
#include "Core/Components/Terrain/Roads/BridgeCable.h"
#include "Core/Components/Terrain/Roads/BridgePier.h"
#include "Core/Components/Terrain/Roads/BridgeTower.h"
#include "Core/Components/Terrain/Roads/BridgeTruss.h"
#include "Core/Components/Terrain/Roads/RoadCurbs.h"
#include "Core/Components/Terrain/Roads/RoadDecks.h"
#include "Core/Components/Terrain/Roads/RoadTunnels.h"
#include "Core/Components/Terrain/Roads/RoadKit.h"
#include "Core/Components/Terrain/Roads/RoadProfile.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Terrain/Objects/TerrainObjectLayer.h"
#include "Core/Components/Terrain/Water/WaterBody.h"
#include "Core/Components/Terrain/Roads/TerrainTrails.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Scripts/Landscape/Road.h"
#include "Engine/Editor/Core/View/Views/Scene/SceneRoadTool.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace Engine::Components;
using TrailData = Engine::Components::TerrainTrail;

namespace
{
int g_failures = 0;
void RequireAt(bool condition, const char* text, int line)
{
    if (condition) return;
    std::cerr << "RoadSystem failed at line " << line << ": " << text << '\n';
    ++g_failures;
}
#define Require(condition) RequireAt((condition), #condition, __LINE__)

bool Near(double a, double b, double tolerance = 1e-4) { return std::abs(a - b) <= tolerance; }

void TestProfiles()
{
    RoadProfile street;
    Require(ParseRoadProfile("P2.4 T3.3< T3.3> P2.4", street));
    Require(street.lanes.size() == 4 && Near(street.RoadbedWidth(), 11.4));
    Require(street.lanes[1].direction == -1 && street.lanes[2].direction == 1);
    // Two-way: a double yellow centre line, nothing beside the parking.
    auto lines = street.Lines(.12f, .12f);
    Require(lines.size() == 2);
    Require(lines[0].colour == RoadLineSpec::Colour::Yellow && lines[1].colour == RoadLineSpec::Colour::Yellow);
    Require(Near(lines[0].offset, -.12) && Near(lines[1].offset, .12));
    float low = 0.f, high = 0.f;
    street.TrafficSpan(1, low, high);
    Require(Near(low, 0.0) && Near(high, 3.3));   // forward lanes on the right
    street.TrafficSpan(-1, low, high);
    Require(Near(low, -3.3) && Near(high, 0.0));

    // One-way avenue: dashed white between its travel lanes.
    RoadProfile avenue;
    Require(ParseRoadProfile("P2.4 T3> T3> T3> P2.4", avenue));
    lines = avenue.Lines();
    Require(lines.size() == 2);
    Require(lines[0].pattern == RoadLineSpec::Pattern::Dashed && lines[0].colour == RoadLineSpec::Colour::White);
    Require(Near(lines[0].offset, -1.5) && Near(lines[1].offset, 1.5));

    // Bike lane: solid white; median: yellow; separators override.
    RoadProfile mixed;
    Require(ParseRoadProfile("W3 B1.5 T3.3> | T3.3> M2 T3.3< - T3.3< W3", mixed));
    Require(Near(mixed.RoadbedWidth(), 1.5 + 3.3 * 4 + 2));
    lines = mixed.Lines();
    // bike|travel solid white, override |, median both sides yellow, override - (none).
    Require(lines.size() == 4);
    Require(lines[0].pattern == RoadLineSpec::Pattern::Solid && lines[0].colour == RoadLineSpec::Colour::White);
    Require(lines[1].pattern == RoadLineSpec::Pattern::Solid && lines[1].colour == RoadLineSpec::Colour::White);
    Require(lines[2].colour == RoadLineSpec::Colour::Yellow && lines[3].colour == RoadLineSpec::Colour::Yellow);
    Require(FormatRoadProfile(mixed) == "W3 B1.5 T3.3> | T3.3> M2 T3.3< - T3.3< W3");

    std::string error;
    RoadProfile bad;
    Require(!ParseRoadProfile("X3", bad, &error) && !error.empty());
    Require(!ParseRoadProfile("T", bad, &error));
    Require(!ParseRoadProfile("| T3", bad, &error));
    Require(!ParseRoadProfile("W3 W3", bad, &error));  // nothing paved
    Require(!ParseRoadProfile("", bad, &error));
}

std::shared_ptr<TerrainRoadSurface> Surface(const std::string& spec)
{
    RoadProfile profile;
    ParseRoadProfile(spec, profile);
    auto road = std::make_shared<TerrainRoadSurface>();
    road->halfWidth0 = road->halfWidth1 = profile.RoadbedWidth() * .5f;
    for (const auto& spec : profile.Lines())
    {
        TerrainRoadSurface::Line line;
        line.offset0 = line.offset1 = spec.offset;
        line.width = spec.width;
        line.dashed = spec.pattern == RoadLineSpec::Pattern::Dashed;
        line.yellow = spec.colour == RoadLineSpec::Colour::Yellow;
        road->lines.push_back(line);
    }
    profile.TrafficSpan(1, road->forward0.x, road->forward0.y);
    road->forward1 = road->forward0;
    profile.TrafficSpan(-1, road->backward0.x, road->backward0.y);
    road->backward1 = road->backward0;
    return road;
}

TrailData RoadTrail(std::vector<glm::vec2> points, const std::string& spec)
{
    TrailData trail;
    trail.points = std::move(points);
    trail.road = Surface(spec);
    trail.core = trail.road->halfWidth0;
    trail.edge = trail.core + .5f;
    trail.strength = 1.f;
    trail.depth = .15f;
    trail.layer = 2;
    return trail;
}

void TestJunctionsAndPaint()
{
    // A: two-way street north (+z) through the origin; B: one-way avenue
    // east (+x) through it; C: a street ending on B at x = 50 (a T);
    // D and E: one street drawn in two pieces end to end (no junction).
    std::vector<TrailData> trails;
    trails.push_back(RoadTrail({{0.f, -100.f}, {0.f, 100.f}}, "P2.4 T3.3< T3.3> P2.4"));       // A, half 5.7
    trails.push_back(RoadTrail({{-100.f, 0.f}, {100.f, 0.f}}, "P2.4 T3> T3> T3> P2.4"));     // B, half 6.9
    trails.push_back(RoadTrail({{50.f, -100.f}, {50.f, 0.f}}, "P2.4 T3.3< T3.3> P2.4"));     // C
    trails.push_back(RoadTrail({{-60.f, 40.f}, {-60.f, 70.f}}, "T3.3< T3.3>"));              // D
    trails.push_back(RoadTrail({{-60.f, 70.f}, {-60.f, 95.f}}, "T3.3< T3.3>"));              // E
    TrailData path; // a plain trail crossing A: no junction
    path.points = {{-30.f, -60.f}, {30.f, -60.f}};
    path.core = 1.f; path.edge = 1.5f; path.strength = 1.f;
    trails.push_back(path);
    const auto network = TerrainTrailNetwork::Build(trails);

    // Stations: A at 100 (both sides), B at 100 (A crossing) and 150 (C's
    // end on it), C at its end (before side only); none on D, E or the path.
    const auto& stations = network->Stations();
    Require(stations.size() == 4);
    const auto find = [&](uint32_t trail, float s) -> const TerrainTrailNetwork::Station*
    {
        for (const auto& station : stations)
            if (station.trail == trail && Near(station.s, s, .05)) return &station;
        return nullptr;
    };
    const auto* a = find(0, 100.f);
    const auto* b1 = find(1, 100.f);
    const auto* b2 = find(1, 150.f);
    const auto* c = find(2, 100.f);
    Require(a && b1 && b2 && c);
    if (!a || !b1 || !b2 || !c) return;
    Require(a->sides == 3u && b1->sides == 3u && b2->sides == 3u && c->sides == 1u);
    Require(Near(a->clear, 6.9, 1e-3) && Near(b1->clear, 5.7, 1e-3) && Near(c->clear, 6.9, 1e-3));
    // Segments: roads cut to 24 m or less.
    for (const auto& segment : network->Segments())
        if (network->Trails()[segment.trail].road)
            Require(glm::length(segment.b - segment.a) <= TerrainTrailNetwork::RoadSegmentLength + 1e-3f);

    // On A (heading +z, across = +x): the double yellow at +-0.12, its gap at 0.
    auto sample = network->Evaluate(.12f, -50.f);
    Require(sample.trail == 0 && Near(sample.along, 50.0, 1e-3) && Near(sample.across, .12, 1e-4));
    Require(sample.paint > .99f && sample.paintColour == 1);
    Require(network->Evaluate(-.12f, -50.f).paint > .99f);
    Require(network->Evaluate(0.f, -50.f).paint == 0.f);
    Require(network->Evaluate(2.f, -50.f).paint == 0.f);  // inside a lane

    // On B (heading +x, across = -z): dashed white at across +-1.5, 3 m on, 9 m off.
    sample = network->Evaluate(-48.f, -1.5f);       // along 52: 52 mod 12 = 4, off
    Require(sample.trail == 1 && Near(sample.across, 1.5, 1e-4) && sample.paint == 0.f);
    sample = network->Evaluate(-50.f, -1.5f);       // along 50: 2, on
    Require(sample.paint > .99f && sample.paintColour == 0);
    Require(network->Evaluate(-50.f, 1.5f).paint > .99f);

    // Junction A x B: nothing inside it; A's lines stop short of it.
    Require(network->Evaluate(.12f, -3.f).paint == 0.f);
    const float crosswalkMid = 6.9f + .8f + 1.8f;     // from the crossing, along A
    Require(network->Evaluate(.12f, -(crosswalkMid + 2.4f)).paint == 0.f);  // in the stop gap: no centre line
    // Crosswalk bars on A before the junction: bars centred at
    // across = -5.7 + 0.3 + 0.6 + k 1.2.
    sample = network->Evaluate(-5.7f + .3f + .6f + 1.2f * 2.f, -crosswalkMid);
    Require(sample.trail == 0 && sample.paint > .99f && sample.paintColour == 0);
    Require(network->Evaluate(-5.7f + .3f + .6f + 1.2f * 2.f + .6f, -crosswalkMid).paint == 0.f); // between bars
    // Stop line before the junction (A heading +z approaches it): forward
    // lanes only (right, across > 0); after it (south side of B is before,
    // north side after) the backward lanes.
    const float stopMid = 6.9f + .8f + 3.6f + 1.2f + .225f;
    Require(network->Evaluate(1.5f, -stopMid).paint > .99f);
    Require(network->Evaluate(-1.5f, -stopMid).paint == 0.f);
    Require(network->Evaluate(-1.5f, stopMid).paint > .99f);
    Require(network->Evaluate(1.5f, stopMid).paint == 0.f);
    // Far from any junction the centre line is back.
    Require(network->Evaluate(.12f, -40.f).paint > .99f);

    // C ends on B: its crosswalk before its end; nothing past it on B's far side.
    Require(network->Evaluate(50.f - 5.7f + .3f + .6f, -crosswalkMid).paint > .99f);
    // B's one-way stop lines: forward lanes (all three) before each station.
    const float stopB = 5.7f + .8f + 3.6f + 1.2f + .225f;
    Require(network->Evaluate(-stopB, 0.f).paint > .99f);
    Require(network->Evaluate(stopB, 0.f).paint == 0.f);   // after A: no lane approaches from there
    // D and E meet end to end: the centre line runs through.
    Require(network->Evaluate(-60.f + .12f, 70.f).paint > .99f);
    // The plain path crossing A is no junction: A's centre line runs on beside it.
    Require(network->Evaluate(.12f, -60.f + 2.f).paint > .99f);

    // GPU packing: four texels per segment, road segments point at their
    // record, the plain path at none.
    const auto layout = network->PackGpu(nullptr, 0);
    Require(layout.width == 2048 && layout.height >= 1);
    size_t roadSegments = 0, plain = 0;
    for (size_t i = 0; i < network->Segments().size(); ++i)
    {
        const float* extra = layout.texels.data() + (layout.keys.z + i * 4 + 3) * 4;
        const bool road = network->Trails()[network->Segments()[i].trail].road != nullptr;
        if (road) { roadSegments += extra[1] > 0.f; }
        else plain += extra[1] == 0.f;
        if (road && extra[1] > 0.f)
        {
            const float* record = layout.texels.data() + static_cast<size_t>(extra[1]) * 4;
            const auto& trail = network->Trails()[network->Segments()[i].trail];
            Require(Near(record[0], network->TrailLengths()[network->Segments()[i].trail], 1e-3));
            Require(static_cast<size_t>(record[1]) == trail.road->lines.size());
            Require(Near(record[4], trail.road->halfWidth0));
        }
    }
    Require(plain == 1);
    Require(roadSegments + plain == network->Segments().size());
}

void TestMorph()
{
    // A road widening from 2 to 4 lanes: its core follows; lines pair up.
    auto road = Surface("T3.3< T3.3>");
    auto wide = Surface("T3.3< T3.3< T3.3> T3.3>");
    Require(road->lines.size() == 2 && wide->lines.size() == 4);
    TrailData trail;
    trail.points = {{0.f, 0.f}, {0.f, 100.f}};
    auto morph = std::make_shared<TerrainRoadSurface>(*road);
    morph->halfWidth1 = wide->halfWidth0;
    trail.road = morph;
    trail.core = 6.6f; trail.edge = 7.f; trail.strength = 1.f;
    const auto network = TerrainTrailNetwork::Build({trail});
    const auto& segments = network->Segments();
    Require(segments.size() == 5);
    Require(segments.front().core < segments.back().core);
    Require(Near(segments.front().core, 3.3 + 3.3 * .1, 1e-3));   // middle of the first 20 m
    // The share follows the width: 5 m out is off the road at the start, on it at the end.
    Require(network->Evaluate(5.f, 5.f).share == 0.f && network->Evaluate(5.f, 95.f).share > .99f);
}

void TestRoadScript()
{
    Engine::Scene::Scene scene;
    auto* manager = scene.AddObject("Terrain")->AddComponent<TerrainManager>();
    auto* object = scene.AddObject("Road");
    auto* path = object->AddComponent<SplinePath>();
    path->interpolation = static_cast<int>(SplinePath::Interpolation::Linear);
    for (int i = 0; i < 3; ++i)
    {
        auto* point = scene.AddObject("Point " + std::to_string(i + 1));
        scene.SetParentLocal(point, object);
        point->transform.position = glm::dvec3(0.0, 0.0, 50.0 * i);
    }
    auto* road = object->AddComponent<Road>();
    road->lanes = "P2.4 T3.3< T3.3> P2.4";
    road->endLanes = "P2.4 T3.6< T3.6> P2.4";
    road->wear = .3f;
    road->Publish();
    Require(road->GetProfileError().empty());
    auto network = manager->GetTrails();
    Require(network->Trails().size() == 1 && network->Trails()[0].road);
    if (network->Trails().size() == 1 && network->Trails()[0].road)
    {
        const auto& surface = *network->Trails()[0].road;
        Require(Near(surface.halfWidth0, 5.7) && Near(surface.halfWidth1, 6.0));
        Require(surface.lines.size() == 2 && surface.lines[0].yellow && Near(surface.wear, .3));
        Require(Near(network->Trails()[0].core, 6.0) && Near(network->Trails()[0].edge, 6.5));
    }
    // Sidewalks from the W lanes at either edge, painted only with a layer.
    road->lanes = "W4.5 P2.4 T3.3< T3.3> P2.4 W3";
    road->endLanes.clear();
    road->Publish();
    network = manager->GetTrails();
    Require(network->Trails().size() == 1 && network->Trails()[0].sidewalkLayer == -1);
    road->sidewalkLayer = 0;
    road->Publish();
    network = manager->GetTrails();
    if (network->Trails().size() == 1)
    {
        const auto& trail = network->Trails()[0];
        Require(trail.sidewalkLayer == 0 && Near(trail.sidewalkLeft, 4.5) && Near(trail.sidewalkRight, 3.0));
        Require(Near(trail.core, 5.7));   // sidewalks are not roadbed
    }
    road->sidewalkLayer = -1;
    // A bad spec reports and falls back to a plain trail.
    road->lanes = "T3.3 X";
    road->Publish();
    Require(!road->GetProfileError().empty());
    Require(manager->GetTrails()->Trails().size() == 1 && !manager->GetTrails()->Trails()[0].road);
    // Saved and loaded with the scene.
    road->lanes = "P2.4 T3> T3> P2.4";
    const auto json = road->Serialize();
    Require(json.Has("lanes") && json.Has("endLanes") && json.Has("wear") && json.Has("halfWidth"));
    Engine::Scene::Scene other;
    auto* copy = other.AddObject("Copy")->AddComponent<Road>();
    copy->Deserialize(json);
    Require(copy->lanes == "P2.4 T3> T3> P2.4" && Near(copy->wear, .3));
}

// Phase 5, the editor's road tools (Engine/Editor/.../SceneRoadTool.h): a new
// road on the scene's terrain with the first preset, presets applied and
// recognised, and road ends snapping to another road's end or centre line.
void TestEditorRoadTools()
{
    namespace RoadTool = Engine::Editor::RoadTool;
    Require(Road::Presets().size() >= 5);
    {
        Engine::Scene::Scene empty;
        Require(RoadTool::CreateRoad(empty) == nullptr);   // no Terrain Manager
    }
    Engine::Scene::Scene scene;
    auto* manager = scene.AddObject("City ground")->AddComponent<TerrainManager>();
    auto* created = RoadTool::CreateRoad(scene);
    Require(created && created->name == "Road 1");
    if (!created) return;
    auto* road = created->GetComponent<Road>();
    auto* path = created->GetComponent<SplinePath>();
    Require(road && path && RoadTool::IsRoad(*path));
    if (!road || !path) return;
    Require(road->terrainObjectName == "City ground" && path->groundObjectName == "City ground");
    Require(road->CurrentPreset() == 0 && road->lanes == Road::Presets()[0].lanes);
    // Points placed as the path tool places them: it publishes and joins the network.
    path->interpolation = static_cast<int>(SplinePath::Interpolation::Linear);
    path->InsertControlPoint(0, glm::dvec3(0.0, 0.0, 0.0));
    path->InsertControlPoint(1, glm::dvec3(0.0, 0.0, 100.0));
    road->Publish();
    Require(manager->GetTrails()->Trails().size() == 1);
    // Presets: a highway has no curbs; a hand edit is Custom.
    int highway = -1;
    for (size_t i = 0; i < Road::Presets().size(); ++i)
        if (!Road::Presets()[i].curbs) { highway = static_cast<int>(i); break; }
    Require(highway >= 0);
    if (highway >= 0)
    {
        road->ApplyPreset(Road::Presets()[size_t(highway)]);
        Require(!road->curbs && road->CurrentPreset() == highway);
    }
    road->ApplyPreset(Road::Presets()[0]);
    road->lanes += " P2.4";
    Require(road->CurrentPreset() == -1);
    road->ApplyPreset(Road::Presets()[0]);   // half-width 5.7
    road->Publish();

    // A second road: its ends snap to the first road's end (within its
    // half-width), else onto its centre line, else stay.
    auto* second = RoadTool::CreateRoad(scene);
    Require(second && second->name == "Road 2");
    if (!second) return;
    auto* secondPath = second->GetComponent<SplinePath>();
    glm::dvec3 nearEnd(2.0, 0.0, 103.0);
    Require(RoadTool::SnapEnd(scene, *secondPath, nearEnd) && glm::length(nearEnd - glm::dvec3(0, 0, 100)) < 1e-6);
    glm::dvec3 onRoad(4.0, 0.0, 50.0);
    Require(RoadTool::SnapEnd(scene, *secondPath, onRoad) && std::abs(onRoad.x) < 1e-6 && std::abs(onRoad.z - 50.0) < 1e-6);
    glm::dvec3 away(20.0, 0.0, 50.0);
    Require(!RoadTool::SnapEnd(scene, *secondPath, away) && away.x == 20.0);
    // A road never snaps to itself.
    glm::dvec3 self(1.0, 0.0, 99.0);
    Require(!RoadTool::SnapEnd(scene, *path, self));
    // The snapped T: the second road ends on the first, a junction station.
    secondPath->interpolation = static_cast<int>(SplinePath::Interpolation::Linear);
    secondPath->InsertControlPoint(0, glm::dvec3(60.0, 0.0, 50.0));
    secondPath->InsertControlPoint(1, onRoad);
    second->GetComponent<Road>()->Publish();
    Require(manager->GetTrails()->Trails().size() == 2 && manager->GetTrails()->Stations().size() == 2);

    // Dragging a junction: a third road continues the first from its end
    // (snapped onto it); dragging that end carries the third road's end, and
    // the T road's end follows the first road's curve (its middle).
    auto* third = RoadTool::CreateRoad(scene);
    if (!third) { Require(false); return; }
    auto* thirdPath = third->GetComponent<SplinePath>();
    thirdPath->interpolation = static_cast<int>(SplinePath::Interpolation::Linear);
    glm::dvec3 start(1.0, 0.0, 101.0);
    Require(RoadTool::SnapEnd(scene, *thirdPath, start));
    thirdPath->InsertControlPoint(0, start);
    thirdPath->InsertControlPoint(1, glm::dvec3(0.0, 0.0, 180.0));
    auto* end = path->GetControlPointObjects().back();
    const auto attachments = RoadTool::FindAttachments(scene, *path, *end);
    Require(attachments.size() == 2);
    size_t onPoint = 0, onCurve = 0;
    for (const auto& attachment : attachments)
    {
        onPoint += !attachment.onCurve;
        // Dragging the last point: anchored to the first, 50 m along.
        if (attachment.onCurve) { ++onCurve; Require(attachment.fromStart && Near(attachment.metres, 50.0, .5)); }
    }
    Require(onPoint == 1 && onCurve == 1);
    // Snapping while dragged skips the roads moving along (it pinned the drag).
    std::vector<const Engine::Core::Object*> ignore;
    for (const auto& attachment : attachments) ignore.push_back(attachment.road);
    glm::dvec3 dragged(20.0, 0.0, 100.0);
    Require(!RoadTool::SnapEnd(scene, *path, dragged, &ignore) && dragged.x == 20.0);
    SplinePath::SetPointWorldPosition(*end, dragged);
    RoadTool::MoveAttachments(scene, *path, attachments, dragged);
    const glm::dvec3 thirdStart = thirdPath->GetControlPointObjects().front()->transform.GetWorldPositionD();
    const glm::dvec3 tEnd = secondPath->GetControlPointObjects().back()->transform.GetWorldPositionD();
    Require(glm::length(thirdStart - dragged) < 1e-4);
    // Still 50 m from the first point on the longer road (not half its length).
    Require(glm::length(tEnd - glm::dvec3(20.0, 0.0, 100.0) * (50.0 / std::sqrt(20.0 * 20.0 + 100.0 * 100.0))) < .05);
    // Their far ends stay.
    Require(glm::length(thirdPath->GetControlPointObjects().back()->transform.GetWorldPositionD() -
        glm::dvec3(0.0, 0.0, 180.0)) < 1e-4);
    Require(glm::length(secondPath->GetControlPointObjects().front()->transform.GetWorldPositionD() -
        glm::dvec3(60.0, 0.0, 50.0)) < 1e-4);
}

// Curbs (phase 3): lines along the road edges that stop at junctions, arcs
// round the corners, straight through the far side of a T, joined at bends.
void TestCurbLines()
{
    std::vector<TrailData> trails;
    trails.push_back(RoadTrail({{0.f, -100.f}, {0.f, 100.f}}, "P2.4 T3.3< T3.3> P2.4"));       // A, half 5.7
    trails.push_back(RoadTrail({{-100.f, 0.f}, {100.f, 0.f}}, "P2.4 T3> T3> T3> P2.4"));     // B, half 6.9
    trails.push_back(RoadTrail({{50.f, -100.f}, {50.f, 0.f}}, "P2.4 T3.3< T3.3> P2.4"));     // C ends on B
    trails.push_back(RoadTrail({{-60.f, 40.f}, {-60.f, 70.f}}, "T3.3< T3.3>"));              // D
    trails.push_back(RoadTrail({{-60.f, 70.f}, {-40.f, 95.f}}, "T3.3< T3.3>"));              // E: a bend
    const auto network = TerrainTrailNetwork::Build(trails);
    const auto lines = BuildRoadCurbLines(*network, 3.f, .25f);
    Require(!lines.empty());
    size_t points = 0;
    // No curb inside any roadbed.
    for (const auto& line : lines)
    {
        Require(line.points.size() == line.toSidewalk.size() && line.points.size() == line.depth.size());
        for (const auto& p : line.points)
        {
            ++points;
            for (const auto& trail : trails)
            {
                float best = 1e9f;
                for (size_t i = 1; i < trail.points.size(); ++i)
                {
                    const glm::vec2 a = trail.points[i - 1], b = trail.points[i], ab = b - a;
                    const float t = std::clamp(glm::dot(p - a, ab) / glm::dot(ab, ab), 0.f, 1.f);
                    best = std::min(best, glm::length(p - (a + ab * t)));
                }
                Require(best >= trail.road->halfWidth0 - .05f);
            }
        }
    }
    const auto curbNear = [&](glm::vec2 q, float tolerance)
    {
        for (const auto& line : lines)
            for (const auto& p : line.points)
                if (glm::length(p - q) <= tolerance) return true;
        return false;
    };
    // A x B north-east corner: edges x = 5.7 and z = 6.9 meet at (5.7, 6.9);
    // a 3 m arc centred at (8.7, 9.9), tangent at (5.7, 9.9) and (8.7, 6.9).
    Require(curbNear({5.7f, 9.9f}, .02f) && curbNear({8.7f, 6.9f}, .02f));
    Require(curbNear({8.7f - 3.f * .70711f, 9.9f - 3.f * .70711f}, .2f));
    // B's north curb runs straight past C's mouth (the far side of the T):
    // one line spans x = 45..55 along z = 6.9.
    bool through = false;
    for (const auto& line : lines)
    {
        float low = 1e9f, high = -1e9f;
        for (const auto& p : line.points)
            if (std::abs(p.y - 6.9f) < .02f) { low = std::min(low, p.x); high = std::max(high, p.x); }
        through = through || (low < 45.f && high > 55.f);
    }
    Require(through);
    // ...and stops on its south side at C's corners.
    Require(curbNear({50.f - 5.7f - 3.f, -6.9f}, .02f) && curbNear({50.f + 5.7f + 3.f, -6.9f}, .02f));
    // The bend joins D and E's curbs into continuous lines (no gap at the knee);
    // with the free ends capped, both sides are one closed line.
    size_t bendLines = 0;
    for (const auto& line : lines)
    {
        bool d = false, e = false;
        for (const auto& p : line.points)
        {
            if (p.y >= 39.f && p.y < 50.f && p.x < -55.f && p.x > -65.f) d = true;   // D's start
            if (p.y > 85.f) e = true;                                  // E's end
        }
        bendLines += d && e && line.closed;
    }
    Require(bendLines == 1);
    // Without caps the two sides stay open lines.
    {
        const auto open = BuildRoadCurbLines(*network, 3.f, .25f, false);
        size_t sides = 0;
        for (const auto& line : open)
        {
            bool d = false, e = false;
            for (const auto& p : line.points)
            {
                if (p.y >= 39.f && p.y < 50.f && p.x < -55.f && p.x > -65.f) d = true;
                if (p.y > 85.f) e = true;
            }
            sides += d && e && !line.closed;
        }
        Require(sides == 2);
    }
    std::printf("Curbs: %zu lines, %zu points\n", lines.size(), points);
    if (g_failures)
        for (const auto& line : lines)
            std::printf("  line %zu points, closed %d: (%.2f, %.2f) -> (%.2f, %.2f)\n", line.points.size(),
                int(line.closed), line.points.front().x, line.points.front().y, line.points.back().x,
                line.points.back().y);
}

// An avenue drawn as a road per block (pieces meeting end to end with a 2
// degree bend, as the city's are) crossed by a street at the joint: the
// station's clearance is the street's half-width, not the near-parallel
// piece's half-width over the clamped sine (~25 m).
void TestPiecesContinue()
{
    std::vector<TrailData> trails;
    const float bend = std::tan(glm::radians(2.f)) * 80.f;
    trails.push_back(RoadTrail({{0.f, -80.f}, {0.f, 0.f}}, "P2.4 T3< T3< P2.4"));     // half 5.4
    trails.push_back(RoadTrail({{0.f, 0.f}, {bend, 80.f}}, "P2.4 T3< T3< P2.4"));
    trails.push_back(RoadTrail({{-60.f, 0.f}, {60.f, 0.f}}, "P2.4 T3.3> P2.4"));       // half 4.05
    const auto network = TerrainTrailNetwork::Build(trails);
    size_t onAvenue = 0;
    for (const auto& station : network->Stations())
        if (station.trail < 2)
        {
            ++onAvenue;
            Require(station.clear < 4.05f / std::cos(glm::radians(2.f)) + .05f);
        }
    Require(onAvenue == 2);
}

// Junction fills (phase 4): a crossroads' corner between the two road edges
// and the curb arc is roadbed (shaded, carved, kept clear), without markings;
// past the arc it is not.
void TestJunctionFills()
{
    std::vector<TrailData> trails;
    trails.push_back(RoadTrail({{0.f, -100.f}, {0.f, 100.f}}, "P2.4 T3.3< T3.3> P2.4"));   // half 5.7
    trails.push_back(RoadTrail({{-100.f, 0.f}, {100.f, 0.f}}, "P2.4 T3> T3> T3> P2.4"));   // half 6.9
    const auto plain = TerrainTrailNetwork::Build(trails);
    const auto filled = TerrainTrailNetwork::Build(trails, 3.f);
    Require(plain->Signature() != filled->Signature());
    // The north-east corner: edges meet at (5.7, 6.9), the arc's centre (8.7, 9.9).
    const glm::vec2 corner(6.4f, 7.6f), sidewalk(7.5f, 8.7f), beyond(12.f, 12.f);   // past both soft edges
    Require(plain->Share(corner.x, corner.y) < .05f);
    Require(filled->Share(corner.x, corner.y) > .95f);
    Require(filled->Evaluate(corner.x, corner.y).paint == 0.f);
    Require(filled->Share(sidewalk.x, sidewalk.y) < .05f && filled->Share(beyond.x, beyond.y) < .05f);
    // Every corner is filled, and the roads keep their shares and markings.
    for (const glm::vec2 sign : {glm::vec2(1, 1), glm::vec2(-1, 1), glm::vec2(1, -1), glm::vec2(-1, -1)})
        Require(filled->Share(corner.x * sign.x, corner.y * sign.y) > .95f);
    for (float x = -40.f; x <= 40.f; x += 1.3f)
        for (float z = -40.f; z <= 40.f; z += 1.7f)
        {
            const auto a = plain->Evaluate(x, z), b = filled->Evaluate(x, z);
            if (a.share > .99f) Require(b.share > .99f && a.paint == b.paint);
        }
    // The GPU copy carries each fill's third corner and the curb circle's
    // centre (radius |b - centre| = the corner radius), with no road record.
    {
        const auto layout = filled->PackGpu(nullptr, 0);
        size_t fills = 0;
        for (size_t index = 0; index < filled->Segments().size(); ++index)
        {
            const auto& segment = filled->Segments()[index];
            if (!segment.fill) continue;
            ++fills;
            const float* texel = layout.texels.data() +
                (size_t(layout.keys.z) + index * TerrainTrailNetwork::SegmentTexels) * 4;
            const glm::vec2 b(texel[2], texel[3]), c(texel[11], texel[12]), centre(texel[14], texel[15]);
            Require(texel[4] == -1.f && texel[13] == 0.f);
            Require(glm::length(c - segment.c) < 1.e-3f && glm::length(centre - segment.centre) < 1.e-3f);
            Require(Near(glm::length(b - centre), 3.f, .01));
        }
        Require(fills == 4);
    }
    // The carve follows: the corner sinks by the road's depth.
    std::vector<float> heights(3 * 3, 0.f), none;
    filled->Carve(6.f, 7.f, 2, 2, .5f, .5f, none, 0, heights);
    Require(heights[4] < -.1f);   // (6.5, 7.5): inside the fill
}

// A road trail with its surface changed (the surface is shared and const).
template<typename Change> void ChangeRoad(TrailData& trail, Change&& change)
{
    auto road = std::make_shared<TerrainRoadSurface>(*trail.road);
    change(*road);
    trail.road = road;
}

// Phase 4: the network keeps its curb parts (the curbs chain them, no second
// corner pass); a Y's acute corner is a painted gore; a shallow road grades
// down to a deeper one.
void TestGoresGradeAndParts()
{
    // A Y: a road north to the origin, two leaving it, one straight on, one
    // bearing 17 degrees right.
    std::vector<TrailData> trails;
    trails.push_back(RoadTrail({{0.f, -100.f}, {0.f, 0.f}}, "T3.3< T3.3>"));
    trails.push_back(RoadTrail({{0.f, 0.f}, {0.f, 100.f}}, "T3.3< T3.3>"));
    trails.push_back(RoadTrail({{0.f, 0.f}, {30.f, 100.f}}, "T3.3< T3.3>"));
    const auto plain = TerrainTrailNetwork::Build(trails);
    const auto filled = TerrainTrailNetwork::Build(trails, 3.f);
    Require(!plain->CurbParts() && filled->CurbParts() && filled->CurbParts()->cornerRadius == 3.f);
    // The kept parts chain into the same curbs as a fresh build.
    {
        const auto fresh = BuildRoadCurbLines(*plain, 3.f), kept = BuildRoadCurbLines(*filled, 3.f);
        Require(fresh.size() == kept.size());
        size_t freshPoints = 0, keptPoints = 0;
        for (const auto& line : fresh) freshPoints += line.points.size();
        for (const auto& line : kept) keptPoints += line.points.size();
        Require(freshPoints == keptPoints);
        Require(BuildRoadJunctionFills(*filled, 3.f).size() == filled->CurbParts()->fills.size());
    }
    const TerrainTrailNetwork::Segment* gore = nullptr;
    size_t gores = 0, gpuIndex = 0;
    for (size_t index = 0; index < filled->Segments().size(); ++index)
        if (filled->Segments()[index].gore) { gore = &filled->Segments()[index]; gpuIndex = index; ++gores; }
    Require(gores == 1 && gore && gore->fill);
    if (!gore) return;
    // Along the wedge's bisector: border-free middle crossing chevrons and gaps.
    const glm::vec2 bisector = glm::normalize(glm::normalize(gore->b - gore->a) + glm::normalize(gore->c - gore->a));
    const float reach = glm::length(gore->centre - gore->a) - glm::length(gore->b - gore->centre);
    size_t painted = 0, bare = 0;
    for (float t = 1.f; t < reach - .5f; t += .25f)
    {
        const glm::vec2 p = gore->a + bisector * t;
        const auto sample = filled->Evaluate(p.x, p.y);
        if (sample.share < .99f) continue;
        (sample.paint > .5f ? painted : bare) += 1;
    }
    Require(painted > 4 && bare > 4);
    // The GPU copy: the gore's road record; its 8th texel the chevrons.
    {
        const auto layout = filled->PackGpu(nullptr, 0);
        const float* texel = layout.texels.data() +
            (size_t(layout.keys.z) + gpuIndex * TerrainTrailNetwork::SegmentTexels) * 4;
        const size_t record = size_t(texel[13]);
        Require(texel[4] == -1.f && record > 0);
        if (record > 0)
        {
            const float* chevrons = layout.texels.data() + (record + 7) * 4;
            Require(chevrons[0] == 3.f && Near(chevrons[1], .45, 1e-6) && Near(chevrons[2], .2, 1e-6));
        }
    }
    // Gores off: a plain fill.
    for (auto& trail : trails) ChangeRoad(trail, [](TerrainRoadSurface& road) { road.gores = false; });
    const auto off = TerrainTrailNetwork::Build(trails, 3.f);
    for (const auto& segment : off->Segments()) Require(!segment.gore);

    // Grade: a 0.15 m street (A, east-west) and a 0.5 m road (B) leaving it north.
    std::vector<TrailData> graded;
    graded.push_back(RoadTrail({{-100.f, 0.f}, {100.f, 0.f}}, "T3.3< T3.3>"));
    graded.push_back(RoadTrail({{0.f, 0.f}, {0.f, 100.f}}, "T3.3< T3.3>"));
    graded[1].depth = .5f;
    const auto network = TerrainTrailNetwork::Build(graded, 3.f);
    Require(Near(network->CarveDepthAt(0, {20.f, 0.f}), .15, 1e-6));    // past B's grade
    Require(Near(network->CarveDepthAt(0, {2.f, -2.f}), .5, 1e-6));     // inside B's bed
    const float ramp = network->CarveDepthAt(0, {6.f, 0.f});
    Require(ramp > .16f && ramp < .49f);
    Require(Near(network->CarveDepthAt(1, {0.f, 50.f}), .5, 1e-6));
    // Carved along A's centre line from B outward: no step between samples.
    std::vector<float> heights(41 * 2, 0.f), none;
    network->Carve(0.f, -.25f, 40, 1, .5f, .5f, none, 0, heights);
    float step = 0.f;
    for (int i = 1; i <= 40; ++i) step = std::max(step, std::abs(heights[i] - heights[i - 1]));
    if (!(heights[0] < -.45f && heights[40] > -.16f && step < .05f))
        for (int i = 0; i <= 40; ++i) std::printf("  x %.1f height %.3f\n", i * .5f, heights[i]);
    Require(heights[0] < -.45f && heights[40] > -.16f && step < .05f);
    // gradeLength 0: the old step at B's edge.
    ChangeRoad(graded[1], [](TerrainRoadSurface& road) { road.gradeLength = 0.f; });
    const auto stepped = TerrainTrailNetwork::Build(graded, 3.f);
    Require(Near(stepped->CarveDepthAt(0, {6.f, 0.f}), .15, 1e-6));
    // Curbs follow the grade: A's curb points near B sit deeper than far ones.
    float nearDepth = 0.f, farDepth = 1.f;
    for (const auto& line : BuildRoadCurbLines(*network, 3.f))
        for (size_t i = 0; i < line.points.size(); ++i)
        {
            const glm::vec2 p = line.points[i];
            if (std::abs(p.y) > 3.4f) continue;   // A's edges (|z| = 3.3)
            if (std::abs(p.x) > 30.f) farDepth = std::min(farDepth, line.depth[i]);
            else if (std::abs(p.x) < 8.f) nearDepth = std::max(nearDepth, line.depth[i]);
        }
    Require(Near(farDepth, .15, 1e-6) && nearDepth > .2f);
}

// A divided avenue (city, 2026-12-03): two one-way roadways 17 m apart, not
// quite parallel (1.1 degrees, drawn opposite ways), a cross street ending on
// each from outside, and a 16 m piece over the median joining them. Both ends
// of the short piece are junctions (its stations were merged into one, the
// other end capped); the parallel arms of the merged junction are ordered
// right first (the wrong order cut a roadway's outer curb from its start); the
// median's corners fit its width (they crossed).
void TestDividedAvenue()
{
    const float tilt = std::tan(glm::radians(1.1f)) * 100.f;
    const auto build = [&](bool connector)
    {
        std::vector<TrailData> trails;
        trails.push_back(RoadTrail({{8.4f, 100.f}, {8.4f + tilt, -100.f}}, "P2.4 T3.67< T3.67< T3.67<"));   // east, drawn south
        trails.push_back(RoadTrail({{-8.4f, -100.f}, {-8.4f, 100.f}}, "T3.67< T3.67< T3.67< P2.4"));       // west, drawn north
        trails.push_back(RoadTrail({{-150.f, 0.f}, {-8.4f, 0.f}}, "P2.4 T4.3< P2.4"));
        trails.push_back(RoadTrail({{150.f, 0.f}, {8.4f, 0.f}}, "P2.4 T4.3> P2.4"));
        if (connector) trails.push_back(RoadTrail({{8.4f, 0.f}, {-8.4f, 0.f}}, "T3.2> T3.2> T3.2> T3.2>"));
        return TerrainTrailNetwork::Build(trails, 3.f);
    };
    // Each roadway's outer curb runs the whole way south of the junction.
    const auto outerCurbs = [tilt](const std::vector<RoadCurbLine>& lines)
    {
        int west = 0, east = 0;
        for (const auto& line : lines)
            for (const auto& p : line.points)
                if (p.y < -20.f && p.y > -90.f)
                {
                    if (std::abs(p.x - (-8.4f - 6.7f)) < .5f) ++west;
                    if (std::abs(p.x - (8.4f + 6.7f) - tilt * (-p.y / 100.f) * .5f) < 1.5f) ++east;
                }
        return std::pair<int, int>{west, east};
    };
    {
        const auto network = build(false);
        const auto [west, east] = outerCurbs(BuildRoadCurbLines(*network, 3.f));
        Require(west > 10 && east > 10);
    }
    const auto network = build(true);
    Require(network->Stations().size() >= 5);   // the connector keeps a station at each end
    const auto lines = BuildRoadCurbLines(*network, 3.f);
    const auto [west, east] = outerCurbs(lines);
    Require(west > 10 && east > 10);
    // Every curb closes: the median's noses meet (they crossed), the
    // connector's ends join (one was capped), the free ends cap.
    size_t open = 0;
    for (const auto& line : lines) open += !line.closed;
    if (open) std::printf("  divided avenue: %zu of %zu curb lines open\n", open, lines.size());
    Require(open == 0);
}

// Overlapping roadways (city, 2026-12-09): a narrow street drawn over an
// avenue's edge. Each curb is cut where it runs into the other's bed, and the
// ends join round both beds: no curb inside a roadbed, every line closed.
void TestOverlappingRoadways()
{
    std::vector<TrailData> trails;
    trails.push_back(RoadTrail({{-100.f, 0.f}, {100.f, 0.f}}, "T3.67< T3.67< T3.67>"));
    const float avenue = TerrainTrailNetwork::Build(trails, 3.f)->Trails()[0].road->halfWidth0;
    trails.push_back(RoadTrail({{-30.f, avenue - 1.f}, {30.f, avenue - 1.f}}, "T3.35> T3.35<"));
    const auto network = TerrainTrailNetwork::Build(trails, 3.f);
    const float street = network->Trails()[1].road->halfWidth0;
    const auto lines = BuildRoadCurbLines(*network, 3.f);
    size_t open = 0, inside = 0;
    for (const auto& line : lines)
    {
        open += !line.closed;
        for (const auto& p : line.points)
        {
            if (std::abs(p.x) < 99.f && std::abs(p.y) < avenue - .5f) ++inside;
            else if (std::abs(p.x) < 29.f && std::abs(p.y - (avenue - 1.f)) < street - .5f) ++inside;
        }
    }
    if (open || inside)
        std::printf("  overlapping roadways: %zu of %zu curb lines open, %zu points inside a bed\n", open, lines.size(),
            inside);
    if ((open || inside) && std::getenv("ROAD_OVERLAP_PRINT"))
        for (const auto& line : lines)
        {
            std::printf("  line closed %d:", int(line.closed));
            for (const auto& p : line.points) std::printf(" (%.1f %.1f)", p.x, p.y);
            std::printf("\n");
        }
    Require(open == 0 && inside == 0);
}

// Downtown curb cases (city, 2026-12-03): every curb closes (dead ends cap).
void TestDowntownCurbs()
{
    const auto openLines = [](const std::vector<TrailData>& trails)
    {
        const auto network = TerrainTrailNetwork::Build(trails, 3.f);
        size_t open = 0;
        for (const auto& line : BuildRoadCurbLines(*network, 3.f)) open += !line.closed;
        return open;
    };
    // A street jogging across a cross street: Ts from the south and the north
    // 12.8 m apart (their paint stations merge into one between them).
    {
        std::vector<TrailData> trails;
        trails.push_back(RoadTrail({{-100.f, 0.f}, {100.f, 0.f}}, "P2.4 T3.1< P2.4"));
        trails.push_back(RoadTrail({{6.4f, -60.f}, {6.4f, 0.f}}, "T3.05> T3.05> P2.4"));
        trails.push_back(RoadTrail({{-6.4f, 0.f}, {-6.4f, 60.f}}, "T3> T3>"));
        Require(openLines(trails) == 0);
    }
    // A T stopping 2.5 m short of the cross street's centre line (inside its
    // bed, past JoinDistance), and one 1.2 m past its far edge.
    {
        std::vector<TrailData> trails;
        trails.push_back(RoadTrail({{-100.f, 0.f}, {100.f, 0.f}}, "P2.4 T3.1< P2.4"));   // half 3.95
        trails.push_back(RoadTrail({{0.f, -60.f}, {0.f, -2.5f}}, "T3> T3>"));
        trails.push_back(RoadTrail({{40.f, 60.f}, {40.f, 5.15f}}, "T3> T3>"));
        Require(openLines(trails) == 0);
    }
    // A triangular island: a wide road (A) bending where a narrower one (B)
    // ends on it, 5 degrees apart at the node but 21 degrees apart past it,
    // and a link (C) across their far ends. Read as leaving the same way, the
    // island had no nose and its curbs crossed.
    {
        std::vector<TrailData> trails;
        const float bend = -2.f * std::tan(glm::radians(5.6f));
        trails.push_back(RoadTrail({{100.f, 0.f}, {0.f, 0.f}, {-2.f, bend},
            {-80.f, bend + 78.f * std::tan(glm::radians(10.4f))}}, "P2.4 T3.18< T3.18< T3.18< T3.18> T3.18> P2.4"));
        trails.push_back(RoadTrail({{-80.f, -80.f * std::tan(glm::radians(10.5f))}, {0.f, 0.f}}, "T4.3> P2.4"));
        trails.push_back(RoadTrail({{-80.f, bend + 78.f * std::tan(glm::radians(10.4f))},
            {-80.f, -80.f * std::tan(glm::radians(10.5f))}}, "P2.4 T2.8> P2.4"));
        Require(openLines(trails) == 0);
    }
    // A road continued by an 18 m piece 1.3 degrees off line across a wide
    // avenue: no corner between the two (its tangent cut the road's curb
    // hundreds of metres back).
    {
        std::vector<TrailData> trails;
        const float rise = 18.7f * std::tan(glm::radians(1.3f));
        trails.push_back(RoadTrail({{300.f, 0.f}, {0.f, 0.f}}, "P2.4 T4.3> P2.4"));
        trails.push_back(RoadTrail({{0.f, 0.f}, {-18.7f, rise}}, "T3.27> T3.27> T3.27> P2.4"));
        trails.push_back(RoadTrail({{-9.2f, -200.f}, {-9.2f, 200.f}}, "P2.4 T3.38< T3.38< T3.38< T3.38< P2.4"));
        const auto network = TerrainTrailNetwork::Build(trails, 3.f);
        int north = 0, south = 0;
        for (const auto& line : BuildRoadCurbLines(*network, 3.f))
            for (const auto& p : line.points)
                if (p.x > 60.f && p.x < 250.f)
                {
                    north += std::abs(p.y - 4.55f) < .1f;
                    south += std::abs(p.y + 4.55f) < .1f;
                }
        Require(north > 20 && south > 20);
    }
}

// ROAD_CURB_DUMP=<folder>: the roads (centre lines, half-widths) and curb
// lines of a case as text, for tools that draw them.
void DumpCurbCase(const char* name, const std::vector<TrailData>& trails, const std::vector<RoadCurbLine>& lines)
{
    const char* folder = std::getenv("ROAD_CURB_DUMP");
    if (!folder || !*folder) return;
    std::ofstream out(std::string(folder) + "/" + name + ".txt");
    for (const auto& trail : trails)
    {
        out << "road " << (trail.road ? trail.road->halfWidth0 : trail.core);
        for (const auto& p : trail.points) out << ' ' << p.x << ' ' << p.y;
        out << '\n';
    }
    for (const auto& line : lines)
    {
        out << "curb " << int(line.closed);
        for (const auto& p : line.points) out << ' ' << p.x << ' ' << p.y;
        out << '\n';
    }
}

// Curb lines of a case: none inside any roadbed (beyond tolerance).
size_t CurbPointsInsideRoads(const std::vector<TrailData>& trails, const std::vector<RoadCurbLine>& lines,
    float tolerance = .05f)
{
    size_t inside = 0;
    for (const auto& line : lines)
        for (const auto& p : line.points)
            for (const auto& trail : trails)
            {
                float best = 1e9f;
                for (size_t i = 1; i < trail.points.size(); ++i)
                {
                    const glm::vec2 a = trail.points[i - 1], b = trail.points[i], ab = b - a;
                    const float t = std::clamp(glm::dot(p - a, ab) / glm::dot(ab, ab), 0.f, 1.f);
                    best = std::min(best, glm::length(p - (a + ab * t)));
                }
                if (best < trail.road->halfWidth0 - tolerance)
                {
                    if (inside++ < 4)
                        std::printf("  curb point (%.2f, %.2f) %.2f m inside a road of half-width %.2f\n", p.x, p.y,
                            trail.road->halfWidth0 - best, trail.road->halfWidth0);
                    break;
                }
            }
    return inside;
}

// A busy city node (2026-12-10, from the city at (1954.2, 3435.9)): an avenue
// (828) ends at a node where four more roads meet, one a highway; a street (9)
// meets it 17.5 m short of the node and another (3025) leaves the node north,
// leaving a 5.3 m sidewalk island between them. Their curbs are cut 5.3 m apart
// on the avenue's north edge, too far for the near heal: they join along the
// edge, so neither runs on to the avenue's centre line. A short curbed stub
// between two highways keeps its curbs open (not folded into rings).
void TestBusyNodeCurbs()
{
    std::vector<TrailData> trails;
    trails.push_back(RoadTrail({{0.f, 0.f}, {5.28f, 3.54f}, {11.75f, 10.51f}, {14.89f, 16.03f}, {16.96f, 22.03f},
        {21.26f, 83.59f}}, "W4.6 T3> T3> W4.6"));
    trails.push_back(RoadTrail({{-17.48f, .02f}, {-16.56f, 83.73f}}, "W3.4 P2.40 T5< P2.40 W4.6"));
    trails.push_back(RoadTrail({{0.f, 0.f}, {-.38f, -80.f}}, "W5.5 P2.40 T3.30< T3.30< T3.30< T3.30< T3.30< P2.40 W7.3"));
    trails.push_back(RoadTrail({{0.f, 0.f}, {-17.48f, .02f}, {-120.f, .1f}}, "W5.7 P2.40 T3.38< T3.38< T3.38> T3.38> P2.40 W6.1"));
    trails.push_back(RoadTrail({{0.f, 0.f}, {61.69f, 2.42f}}, "W4.6 T3> T3> W4.6"));
    trails.push_back(RoadTrail({{0.f, 0.f}, {.53f, 31.48f}}, "W4.6 T3.05> T3.05> T3.05> T3.05> P2.40 W4.6"));
    auto highway = std::make_shared<TerrainRoadSurface>(*trails[4].road);
    highway->curbs = false;
    trails[4].road = highway;
    const auto network = TerrainTrailNetwork::Build(trails, 3.f);
    const float avenue = network->Trails()[3].road->halfWidth0;
    const auto lines = BuildRoadCurbLines(*network, 3.f);
    DumpCurbCase("busy_node", trails, lines);
    size_t openNear = 0, inside = 0;
    for (const auto& line : lines)
    {
        if (!line.closed)
            for (glm::vec2 e : {line.points.front(), line.points.back()})
                openNear += glm::length(e - glm::vec2(-9.f, avenue + 4.f)) < 12.f;
        for (const auto& p : line.points)
            inside += p.x > -12.f && p.x < -6.f && p.y > .5f && p.y < avenue - .5f;
    }
    if (openNear || inside)
        std::printf("  busy node: %zu open curb ends at the island, %zu curb points inside the avenue\n", openNear,
            inside);
    Require(openNear == 0 && inside == 0);

    // The stub: a curbed street ending 5.6 m past a highway's bed.
    std::vector<TrailData> stub;
    stub.push_back(RoadTrail({{0.f, -60.f}, {0.f, 60.f}}, "T3.6> T3.6> T3.6>"));
    stub.push_back(RoadTrail({{0.f, 0.f}, {11.f, 0.f}}, "T3.3> T3.3<"));
    auto stubHighway = std::make_shared<TerrainRoadSurface>(*stub[0].road);
    stubHighway->curbs = false;
    stub[0].road = stubHighway;
    const auto stubNetwork = TerrainTrailNetwork::Build(stub, 3.f);
    size_t folded = 0;
    for (const auto& line : BuildRoadCurbLines(*stubNetwork, 3.f, .5f, false))
    {
        if (!line.closed) continue;
        float area = 0.f;
        for (size_t i = 0; i < line.points.size(); ++i)
        {
            const glm::vec2 a = line.points[i], b = line.points[(i + 1) % line.points.size()];
            area += a.x * b.y - a.y * b.x;
        }
        folded += std::abs(area) * .5f < 1.f;
    }
    if (folded) std::printf("  stub street: %zu curb lines folded into rings\n", folded);
    Require(folded == 0);
}

// Two roads running side by side and overlapping (551, 552; city node at
// (1751.8, -7751.0), 2026-12-10; the city's roads within 150 m) at a node of seven: a corner between them met
// inside 552 and rounded its edge with two sub-corners, taken straight from
// the node; they touched it ~50 m out on either side, where 552 had curved
// away, and the corner's join ran 97 m along 552's centre line. Sub-corners
// stand only where the join stays on the road's real edge.
void TestSideBySideCorner()
{
    std::vector<TrailData> trails;
    trails.push_back(RoadTrail({{0.83f, 120.46f}, {-10.21f, 119.50f}, {-98.27f, 113.32f}},
        "W4.6 P2.40 T3.10< P2.40 W3.8"));   // 309
    trails.push_back(RoadTrail({{-12.24f, 149.50f}, {-10.21f, 119.50f}, {-9.64f, 66.32f}, {-10.04f, -4.16f}},
        "W4.6 P2.40 T3.35> T3.35> W4.6"));   // 344
    trails.push_back(RoadTrail({{0.03f, -0.01f}, {1.83f, 68.81f}, {0.83f, 120.46f}, {-1.59f, 149.99f}},
        "W4.6 T3.57> T3.57> T3.57> W8.6"));   // 345
    trails.push_back(RoadTrail({{-4.52f, -2.23f}, {-0.35f, -6.63f}, {42.92f, -53.76f}, {91.89f, -109.34f}, {96.41f, -114.92f}},
        "W4.8 T3.70> P2.40 W3.2"));   // 463
    trails.push_back(RoadTrail({{-46.61f, -105.12f}, {-41.31f, -95.91f}, {-19.81f, -59.98f}, {-8.60f, -37.12f}, {-3.24f, -21.01f}, {-0.35f, -6.63f}, {0.03f, -0.01f}},
        "W4.6 T4> T4> P2.40 W4.6"));   // 551
    trails.push_back(RoadTrail({{-10.04f, -4.16f}, {-10.20f, -12.68f}, {-14.26f, -27.09f}, {-19.90f, -40.96f}, {-27.05f, -54.11f}, {-49.56f, -91.70f}, {-57.54f, -102.53f}},
        "W4.6 P2.40 T3.27> T3.27> T3.27> W4.6"));   // 552
    trails.push_back(RoadTrail({{-4.52f, -2.23f}, {0.03f, -0.01f}},
        "W4.6 P2.40 T3.10< T3.10> P2.40 W4.6"));   // 697
    trails.push_back(RoadTrail({{0.03f, -0.01f}, {96.39f, 61.68f}, {126.08f, 81.27f}},
        "W9.0 P2.40 T3.08< T3.08< T3.08< T3.08< P2.40 W1.5"));   // 698
    trails.push_back(RoadTrail({{-10.04f, -4.16f}, {-22.11f, -3.64f}, {-30.24f, -1.78f}, {-37.98f, 1.17f}, {-45.15f, 5.09f}, {-68.96f, 6.94f}, {-77.18f, 22.44f}, {-84.06f, 49.27f}},
        "W4.6 T3< T3> W6.2"));   // 705
    trails.push_back(RoadTrail({{-4.52f, -2.23f}, {-10.04f, -4.16f}},
        "W4.6 P2.40 T3.10< T3.10> P2.40 W4.6"));   // 706
    trails.push_back(RoadTrail({{148.60f, 20.44f}, {42.92f, -53.76f}, {17.15f, -71.39f}, {-1.95f, -67.68f}, {-19.81f, -59.98f}, {-27.05f, -54.11f}},
        "W4.7 P2.40 T5.50< T5.50> P2.40 W4.6"));   // 1085
    trails.push_back(RoadTrail({{-89.58f, 120.31f}, {-89.18f, 113.68f}},
        "W3.7 P2.30 T2.70< P2.30 W3.6"));   // 1133
    trails.push_back(RoadTrail({{-147.15f, -29.08f}, {-122.88f, -12.91f}},
        "W1.6 T3.60< P2.40 W4.6"));   // 1778
    trails.push_back(RoadTrail({{-148.23f, 23.00f}, {-122.88f, -12.91f}, {-66.30f, -91.53f}, {-57.54f, -102.53f}},
        "W4.7 P2.30 T2.70> P2.30 W9.0"));   // 1780
    trails.push_back(RoadTrail({{-13.60f, -111.53f}, {-1.80f, -113.61f}, {27.79f, -147.40f}},
        "W5.6 P2.40 T3.70< P2.40 W4.6"));   // 1821
    trails.push_back(RoadTrail({{-78.39f, -127.88f}, {-74.48f, -124.48f}, {-57.54f, -102.53f}},
        "W9.0 T3< T3< W4.6"));   // 1849
    trails.push_back(RoadTrail({{-68.18f, -133.61f}, {-66.07f, -131.69f}, {-52.61f, -114.79f}, {-46.61f, -105.12f}},
        "W4.6 T3> T3> W4.6"));   // 1850
    trails.push_back(RoadTrail({{-9.64f, 66.32f}, {-84.06f, 49.27f}, {-146.11f, 33.94f}},
        "W4.6 T3.60> P2.40 W4.6"));   // 1884
    trails.push_back(RoadTrail({{-19.58f, -148.72f}, {-13.60f, -111.53f}},
        "W4.6 P2.40 T4< T4> P2.40 W5.5"));   // 2097
    trails.push_back(RoadTrail({{-110.99f, -100.90f}, {-57.54f, -102.53f}},
        "W5.7 T2.60< T2.60< T2.60> T2.60> W4.6"));   // 3029
    trails.push_back(RoadTrail({{-57.54f, -102.53f}, {-13.60f, -111.53f}},
        "W6.1 T3.30< T3.30< T3.30< T3.30> T3.30> W6.1"));   // 3032
    const auto network = TerrainTrailNetwork::Build(trails, 3.f);
    const auto parts = BuildRoadCurbParts(*network, 3.f);
    float longest = 0.f;
    for (const auto& corner : parts.corners)
        for (size_t i = 1; i < corner.points.size(); ++i)
            longest = std::max(longest, glm::length(corner.points[i] - corner.points[i - 1]));
    if (longest > 25.f) std::printf("  side by side: a corner segment %.1f m long\n", longest);
    Require(longest <= 25.f);
}

// Junction cases from the city: a shallow crossing of two avenues with a
// street through it a few metres off (Broadway, 7th Avenue and 45th Street
// at Times Square), an acute Y off an avenue, a dead end.
void TestCurbJunctionCases()
{
    {
        // Seventh: x = 0; Broadway crosses it at (0, 12), 18 degrees off;
        // Cross street: z = 0.
        const float slope = std::tan(glm::radians(18.f));
        std::vector<TrailData> trails;
        trails.push_back(RoadTrail({{0.f, -120.f}, {0.f, 120.f}}, "P2.4 T3> T3> T3> T3> P2.4"));
        trails.push_back(RoadTrail({{-132.f * slope, -120.f}, {108.f * slope, 120.f}}, "P2.4 T3> T3> T3> P2.4"));
        trails.push_back(RoadTrail({{-120.f, 0.f}, {120.f, 0.f}}, "P2.4 T3.3< T3.3> P2.4"));
        const auto network = TerrainTrailNetwork::Build(trails);
        const auto lines = BuildRoadCurbLines(*network, 3.f, .25f);
        DumpCurbCase("shallow", trails, lines);
        Require(CurbPointsInsideRoads(trails, lines) == 0);
    }
    {
        std::vector<TrailData> trails;
        trails.push_back(RoadTrail({{0.f, -120.f}, {0.f, 160.f}}, "P2.4 T3> T3> T3> T3> P2.4"));
        trails.push_back(RoadTrail({{0.f, 0.f}, {60.f, 80.f}, {90.f, 200.f}}, "T3.3< T3.3>"));
        const auto network = TerrainTrailNetwork::Build(trails);
        const auto lines = BuildRoadCurbLines(*network, 3.f, .25f);
        DumpCurbCase("y", trails, lines);
        Require(CurbPointsInsideRoads(trails, lines) == 0);
    }
    {
        std::vector<TrailData> trails;
        trails.push_back(RoadTrail({{0.f, 0.f}, {0.f, 80.f}}, "P2.4 T3.3< T3.3> P2.4"));
        const auto network = TerrainTrailNetwork::Build(trails);
        const auto lines = BuildRoadCurbLines(*network, 3.f, .25f);
        DumpCurbCase("deadend", trails, lines);
    }
    {
        // A street crossing a highway (curbs off): no curb along the highway,
        // and the street's curbs stop at its edges (no corner pieces).
        std::vector<TrailData> trails;
        trails.push_back(RoadTrail({{0.f, -80.f}, {0.f, 80.f}}, "T3.6> T3.6> T3.6>"));   // highway, half 5.4
        auto highway = Surface("T3.6> T3.6> T3.6>");
        highway->curbs = false;
        trails[0].road = highway;
        trails.push_back(RoadTrail({{-60.f, 0.f}, {60.f, 0.f}}, "P2.4 T3.3< T3.3> P2.4"));   // half 5.7
        const auto network = TerrainTrailNetwork::Build(trails);
        const auto lines = BuildRoadCurbLines(*network, 3.f, .25f, false);
        DumpCurbCase("highway", trails, lines);
        size_t alongHighway = 0, nearCrossing = 0;
        for (const auto& line : lines)
            for (const auto& p : line.points)
            {
                if (std::abs(std::abs(p.x) - 5.4f) < .05f && std::abs(p.y) > 10.f) ++alongHighway;
                if (std::abs(p.x) < 5.3f) ++nearCrossing;   // inside the highway's bed
            }
        Require(alongHighway == 0 && nearCrossing == 0);
        Require(lines.size() == 4);   // the street's two sides on each side of the highway
        // Each runs up to the highway's edge (2026-12-09: they stopped the
        // corner radius short, 3 m, where an arc would have started).
        for (const auto& line : lines)
        {
            float closest = 1.e9f;
            for (const auto& p : line.points) closest = std::min(closest, std::abs(p.x));
            if (closest > 5.7f) std::printf("  highway: a curb stops %.2f m from the highway's edge\n", closest - 5.4f);
            Require(closest <= 5.7f);
        }
    }
}

// Curbs dissolve out over fadeWidth before viewDistance; 0 keeps them at any range.
void TestCurbFade()
{
    RoadCurbs curbs;
    curbs.viewDistance = 120.f;
    curbs.fadeWidth = 30.f;
    Require(curbs.VisibilityAt(0.f) == 1.f);
    Require(curbs.VisibilityAt(90.f) == 1.f);
    Require(curbs.VisibilityAt(105.f) > 0.f && curbs.VisibilityAt(105.f) < 1.f);
    Require(curbs.VisibilityAt(100.f) > curbs.VisibilityAt(110.f));
    Require(curbs.VisibilityAt(120.f) == 0.f);
    Require(curbs.VisibilityAt(500.f) == 0.f);
    curbs.fadeWidth = 0.f;
    Require(curbs.VisibilityAt(119.f) == 1.f && curbs.VisibilityAt(121.f) == 0.f);
    curbs.viewDistance = 0.f;
    Require(curbs.VisibilityAt(1.e5f) == 1.f);
}

// Build cost of a Manhattan-sized grid: 200 streets crossing 12 avenues.
void TimeCityGrid()
{
    std::vector<TrailData> trails;
    for (int i = 0; i < 200; ++i)
        trails.push_back(RoadTrail({{-1500.f, i * 80.f}, {1500.f, i * 80.f}}, "P2.4 T3.3< T3.3> P2.4"));
    for (int j = 0; j < 12; ++j)
        trails.push_back(RoadTrail({{-1400.f + j * 250.f, -50.f}, {-1400.f + j * 250.f, 16050.f}},
            "P2.4 T3> T3> T3> T3> P2.4"));
    const auto start = std::chrono::steady_clock::now();
    const auto network = TerrainTrailNetwork::Build(trails);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    const auto layout = network->PackGpu(nullptr, 0);
    std::printf("City grid: %zu roads, %zu segments, %zu stations, build %.1f ms, texture %ux%u\n", trails.size(),
        network->Segments().size(), network->Stations().size(), ms, layout.width, layout.height);
    Require(network->Stations().size() == 200 * 12 * 2);
    const auto curbStart = std::chrono::steady_clock::now();
    const auto curbs = BuildRoadCurbLines(*network);
    const double curbMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - curbStart).count();
    size_t curbPoints = 0;
    for (const auto& line : curbs) curbPoints += line.points.size();
    std::printf("City grid curbs: %zu lines, %zu points, %.1f ms\n", curbs.size(), curbPoints, curbMs);
    // Blocks between streets and avenues close round, and with the road ends
    // capped the outer edge of the grid is one more closed line.
    size_t closed = 0;
    for (const auto& line : curbs) closed += line.closed;
    Require(closed == 199 * 11 + 1 && closed == curbs.size());
}
}

// ROAD_TRAIL_DUMP=<file>: the trails exactly as the engine published them
// (ENGINE_TRAIL_DUMP), with its junction radius.
std::vector<TrailData> LoadTrailDump(const char* path, float& radius)
{
    std::vector<TrailData> trails;
    std::ifstream in(path);
    std::string word;
    while (in >> word)
    {
        if (word == "radius") { in >> radius; continue; }
        if (word != "T") break;
        TrailData t;
        size_t count = 0;
        in >> t.core >> t.edge >> t.strength >> t.depth >> t.layer >> t.crossableLayers >> t.sidewalkLeft >>
            t.sidewalkRight >> t.sidewalkLayer >> count;
        t.points.resize(count);
        for (auto& p : t.points) in >> p.x >> p.y;
        in >> count;
        t.sidewalkSpans.resize(count);
        for (auto& s : t.sidewalkSpans) in >> s.from >> s.to >> s.left >> s.right;
        in >> word;
        if (word == "R")
        {
            auto r = std::make_shared<Engine::Components::TerrainRoadSurface>();
            int crosswalks = 0, stops = 0, curbs = 0;
            in >> r->halfWidth0 >> r->halfWidth1 >> r->forward0.x >> r->forward0.y >> r->forward1.x >> r->forward1.y >>
                r->backward0.x >> r->backward0.y >> r->backward1.x >> r->backward1.y >> r->dash >> r->gap >>
                crosswalks >> stops >> r->crosswalkOffset >> r->crosswalkDepth >> r->barWidth >> r->barSpacing >>
                r->stopGap >> r->stopWidth >> r->wear >> curbs >> count;
            r->crosswalks = crosswalks; r->stopLines = stops; r->curbs = curbs;
            r->lines.resize(count);
            for (auto& l : r->lines)
            {
                int dashed = 0, yellow = 0;
                in >> l.offset0 >> l.offset1 >> l.width >> dashed >> yellow;
                l.dashed = dashed; l.yellow = yellow;
            }
            t.road = r;
        }
        trails.push_back(std::move(t));
    }
    return trails;
}

// ROAD_CITY_ROADS=<file>: roads as "lanes|x z x z ..." lines (exported from
// the city scene); times the network and curb build and checks the curbs.
void TimeCityRoads()
{
    const char* path = std::getenv("ROAD_CITY_ROADS");
    const char* dump = std::getenv("ROAD_TRAIL_DUMP");
    if ((!path || !*path) && (!dump || !*dump)) return;
    float radius = 3.f;
    std::vector<TrailData> trails;
    if (dump && *dump) trails = LoadTrailDump(dump, radius);
    std::ifstream in(path && *path && !(dump && *dump) ? path : "");
    std::string line;
    while (std::getline(in, line))
    {
        const auto bar = line.find('|');
        if (bar == std::string::npos) continue;
        std::vector<glm::vec2> points;
        std::istringstream values(line.substr(bar + 1));
        float x, z;
        while (values >> x >> z) points.push_back({x, z});
        if (points.size() < 2) continue;
        if (line.rfind("#trail", 0) == 0)
        {
            // A plain trail (footpath): "#trail core edge strength layer crossable|points".
            TrailData trail;
            std::istringstream spec(line.substr(6, bar - 6));
            uint32_t crossable = 0;
            spec >> trail.core >> trail.edge >> trail.strength >> trail.layer >> crossable;
            trail.crossableLayers = crossable;
            trail.points = std::move(points);
            trails.push_back(std::move(trail));
            continue;
        }
        // "#nocurbs lanes|points": a road with Road.curbs off (highways, ramps).
        const bool noCurbs = line.rfind("#nocurbs ", 0) == 0;
        trails.push_back(RoadTrail(std::move(points), line.substr(noCurbs ? 9 : 0, bar - (noCurbs ? 9 : 0))));
        if (noCurbs)
        {
            auto road = std::make_shared<TerrainRoadSurface>(*trails.back().road);
            road->curbs = false;
            trails.back().road = road;
        }
    }
    const auto start = std::chrono::steady_clock::now();
    const auto network = TerrainTrailNetwork::Build(trails, radius);
    const auto built = std::chrono::steady_clock::now();
    const auto curbs = BuildRoadCurbLines(*network);
    const auto done = std::chrono::steady_clock::now();
    {
        // The parts alone (what the network build adds for its fills).
        const auto t0 = std::chrono::steady_clock::now();
        const auto parts = BuildRoadCurbParts(*network, radius);
        const auto t1 = std::chrono::steady_clock::now();
        std::printf("City roads: curb parts %.0f ms (%zu corners, %zu caps, %zu edges)\n",
            std::chrono::duration<double, std::milli>(t1 - t0).count(), parts.corners.size(), parts.caps.size(),
            parts.edges.size());
    }
    size_t points = 0, closed = 0, fills = 0;
    for (const auto& curb : curbs) { points += curb.points.size(); closed += curb.closed; }
    size_t gores = 0;
    for (const auto& segment : network->Segments()) { fills += segment.fill; gores += segment.gore; }
    std::printf("City roads: %zu gores\n", gores);
    std::printf("City roads: %zu roads, %zu stations, %zu fill triangles, network %.0f ms; curbs %zu lines (%zu "
        "closed), %zu points, %.0f ms\n", trails.size(), network->Stations().size(), fills,
        std::chrono::duration<double, std::milli>(built - start).count(), curbs.size(), closed, points,
        std::chrono::duration<double, std::milli>(done - built).count());
    DumpCurbCase("city", trails, curbs);
    // ROAD_CURB_DUMP also gets the unchained parts (corner/cap/edge) and the
    // chained lines before cutting, for tracing a curb back to its source.
    if (const char* folder = std::getenv("ROAD_CURB_DUMP"); folder && *folder)
    {
        const auto parts = BuildRoadCurbParts(*network, radius);
        std::ofstream out(std::string(folder) + "/city_parts.txt");
        const auto write = [&](const char* kind, const std::vector<RoadCurbLine>& pieces)
        {
            for (const auto& piece : pieces)
            {
                out << kind;
                for (const auto& p : piece.points) out << ' ' << p.x << ' ' << p.y;
                out << '\n';
            }
        };
        write("corner", parts.corners);
        write("cap", parts.caps);
        write("edge", parts.edges);
        write("chained", ChainRoadCurbLines(parts, true));
    }
    if (std::getenv("ROAD_PRINT_STATIONS"))
        for (const auto& st : network->JunctionStations())
            std::printf("station trail %u s %.2f sides %u clear %.2f\n", st.trail, st.s, st.sides, st.clear);
    // ROAD_SHARE_MAP=x0,z0,x1,z1,<file.pgm>: the share (white) at 0.25 m, curbs black.
    if (const char* map = std::getenv("ROAD_SHARE_MAP"))
    {
        float x0, z0, x1, z1;
        char file[512] = {};
        if (std::sscanf(map, "%f,%f,%f,%f,%511s", &x0, &z0, &x1, &z1, file) == 5)
        {
            const int w = int((x1 - x0) / .25f), h = int((z1 - z0) / .25f);
            std::vector<unsigned char> pixels(size_t(w) * h);
            for (int j = 0; j < h; ++j)
                for (int i = 0; i < w; ++i)
                    pixels[size_t(j) * w + i] = static_cast<unsigned char>(
                        std::clamp(network->Share(x0 + (i + .5f) * .25f, z1 - (j + .5f) * .25f), 0.f, 1.f) * 200.f + 40.f);
            for (const auto& curb : curbs)
                for (const auto& p : curb.points)
                {
                    const int i = int((p.x - x0) / .25f), j = int((z1 - p.y) / .25f);
                    if (i >= 0 && j >= 0 && i < w && j < h) pixels[size_t(j) * w + i] = 0;
                }
            std::ofstream out(file, std::ios::binary);
            out << "P5\n" << w << ' ' << h << "\n255\n";
            out.write(reinterpret_cast<const char*>(pixels.data()), std::streamsize(pixels.size()));
        }
    }
    {
        const glm::vec3 colours[6]{};
        const auto layout = network->PackGpu(colours, 6);
        std::printf("GPU layout %u x %u texels (%.1f MB), keys %u %u %u %u\n", layout.width, layout.height,
            layout.texels.size() * 4.0 / 1048576.0, layout.keys.x, layout.keys.y, layout.keys.z, layout.keys.w);
    }
    // ROAD_PAINT_MAP=x0,z0,x1,z1,<file.ppm>: road paint at 0.1 m (white/yellow
    // lines), the winning road's tint under it (hashed per trail), and the
    // stations of every road that wins somewhere in the box.
    if (const char* map = std::getenv("ROAD_PAINT_MAP"))
    {
        float x0, z0, x1, z1;
        char file[512] = {};
        if (std::sscanf(map, "%f,%f,%f,%f,%511s", &x0, &z0, &x1, &z1, file) == 5)
        {
            const float step = .1f;
            const int w = int((x1 - x0) / step), h = int((z1 - z0) / step);
            std::vector<unsigned char> rgb(size_t(w) * h * 3, 0);
            std::set<int> winners;
            for (int j = 0; j < h; ++j)
                for (int i = 0; i < w; ++i)
                {
                    const auto sample = network->Evaluate(x0 + (i + .5f) * step, z1 - (j + .5f) * step);
                    unsigned char* px = &rgb[(size_t(j) * w + i) * 3];
                    if (sample.trail < 0 || sample.share <= 0.f) continue;
                    winners.insert(sample.trail);
                    const uint32_t hash = uint32_t(sample.trail) * 2654435761u;
                    for (int c = 0; c < 3; ++c) px[c] = static_cast<unsigned char>(30 + ((hash >> (8 * c)) & 63));
                    if (sample.paint > 0.f)
                    {
                        const unsigned char line[3] = {255, static_cast<unsigned char>(sample.paintColour ? 200 : 255),
                            static_cast<unsigned char>(sample.paintColour ? 40 : 255)};
                        for (int c = 0; c < 3; ++c)
                            px[c] = static_cast<unsigned char>(px[c] + (line[c] - px[c]) * std::min(sample.paint, 1.f));
                    }
                }
            std::ofstream out(file, std::ios::binary);
            out << "P6\n" << w << ' ' << h << "\n255\n";
            out.write(reinterpret_cast<const char*>(rgb.data()), std::streamsize(rgb.size()));
            for (const int t : winners)
            {
                std::printf("winner road %d: %zu points, half %.2f, lines %zu\n", t, trails[t].points.size(),
                    trails[t].road ? trails[t].road->halfWidth0 : -trails[t].core,
                    trails[t].road ? trails[t].road->lines.size() : size_t(0));
                for (const auto& p : trails[t].points)
                    if (p.x > x0 - 20.f && p.x < x1 + 20.f && p.y > z0 - 20.f && p.y < z1 + 20.f)
                        std::printf("  point %.3f %.3f\n", p.x, p.y);
                for (const auto& station : network->Stations())
                    if (int(station.trail) == t)
                        std::printf("  station s %.1f clear %.1f sides %u\n", station.s, station.clear, station.sides);
            }
        }
    }
    // The fullest bin (Object.hlsl reads at most 48 entries of one).
    for (const float radius : {0.f, 3.f})
    {
        const auto net = radius > 0.f ? network : TerrainTrailNetwork::Build(trails);
        const auto layout = net->PackGpu(nullptr, 0);
        const size_t bins = size_t(layout.grid.w) * layout.keys.x;
        size_t fullest = 0, over = 0;
        for (size_t bin = 0; bin < bins; ++bin)
        {
            const size_t count = size_t(layout.texels[bin + 1] - layout.texels[bin]);
            fullest = std::max(fullest, count);
            over += count > 48;
            if (count > 48 && radius > 0.f)
            {
                const float size = 1.f / layout.grid.z;
                const size_t bx = bin % size_t(layout.grid.w), bz = bin / size_t(layout.grid.w);
                std::printf("    bin over 48: %zu entries at x %.0f..%.0f z %.0f..%.0f\n", count,
                    layout.grid.x + bx * size, layout.grid.x + (bx + 1) * size,
                    layout.grid.y + bz * size, layout.grid.y + (bz + 1) * size);
            }
        }
        std::printf("  junction radius %.0f: fullest bin %zu entries, %zu bins over 48\n", radius, fullest, over);
    }
    // ROAD_PROBE=x,z: the stations of the roads starting within 3 m of a point.
    if (const char* probe = std::getenv("ROAD_PROBE"))
    {
        float px = 0.f, pz = 0.f;
        if (std::sscanf(probe, "%f,%f", &px, &pz) == 2)
            for (uint32_t t = 0; t < trails.size(); ++t)
            {
                if (glm::length(trails[t].points.front() - glm::vec2(px, pz)) > 3.f) continue;
                float length = 0.f;
                for (size_t i = 1; i < trails[t].points.size(); ++i)
                    length += glm::length(trails[t].points[i] - trails[t].points[i - 1]);
                std::printf("road %u: %zu points, %.1f m, %zu lines, wear %.2f, half %.2f\n", t,
                    trails[t].points.size(), length, trails[t].road->lines.size(), trails[t].road->wear,
                    trails[t].road->halfWidth0);
                for (const auto& station : network->Stations())
                    if (station.trail == t)
                        std::printf("  station s %.1f clear %.1f sides %u\n", station.s, station.clear, station.sides);
            }
    }
}

// Sidewalks (TerrainTrail::sidewalkLeft/Right, a Road's W lanes): a band past
// the roadbed's edge on each side, its own width per side; it wraps a
// junction's corner (two roads' bands meet) and stops where another road's
// roadbed or a junction fill begins; grass keeps off it (Share). GPU packing:
// the widths in centimetres and the layer above the crossable bits.
void TestSidewalks()
{
    std::vector<TrailData> trails;
    trails.push_back(RoadTrail({{0.f, -100.f}, {0.f, 100.f}}, "P2.4 T3.3< T3.3> P2.4"));   // half 5.7, north
    trails.push_back(RoadTrail({{-100.f, 0.f}, {100.f, 0.f}}, "P2.4 T3> T3> T3> P2.4"));   // half 6.9, east
    trails[0].sidewalkLeft = 4.5f; trails[0].sidewalkRight = 3.f; trails[0].sidewalkLayer = 0;
    trails[1].sidewalkLeft = trails[1].sidewalkRight = 6.f; trails[1].sidewalkLayer = 0;
    const auto network = TerrainTrailNetwork::Build(trails, 3.f);
    // Looking north along road 0, right is +x (TerrainTrails.cpp Across): 3 m there, 4.5 m at -x.
    const auto at = [&](float x, float z) { return network->Evaluate(x, z); };
    Require(at(5.7f + 1.f, 50.f).sidewalk == 1.f && at(5.7f + 1.f, 50.f).sidewalkLayer == 0);
    Require(at(5.7f + 2.9f, 50.f).sidewalk == 1.f && at(5.7f + 3.2f, 50.f).sidewalk == 0.f);
    Require(at(-5.7f - 4.4f, 50.f).sidewalk == 1.f && at(-5.7f - 4.7f, 50.f).sidewalk == 0.f);
    // Inside the roadbed: none; grass keeps off both.
    Require(at(2.f, 50.f).sidewalk == 0.f);
    Require(network->Share(5.7f + 1.5f, 50.f) >= 1.f && network->Share(30.f, 50.f) < .01f);
    // Across the crossing road: road 0's band stops at road 1's roadbed.
    Require(at(7.f, 0.f).sidewalk == 0.f && at(7.f, 3.f).sidewalk == 0.f);
    // The junction's corner (outside both roadbeds and the corner fill): sidewalk, wrapping round.
    Require(at(5.7f + 2.f, 6.9f + 2.f).sidewalk == 1.f);
    Require(at(-5.7f - 3.f, 6.9f + 4.f).sidewalk == 1.f);
    // The fill inside the curb arc is roadbed, not sidewalk.
    Require(at(6.f, 7.2f).sidewalk == 0.f);
    // Trails without sidewalks have none.
    std::vector<TrailData> plain{RoadTrail({{0.f, -50.f}, {0.f, 50.f}}, "T3.3< T3.3>")};
    Require(TerrainTrailNetwork::Build(plain)->Evaluate(5.f, 0.f).sidewalk == 0.f);
    // The GPU packing: widths and layer of road 0's first segment.
    const auto layout = network->PackGpu(nullptr, 0);
    bool found = false;
    for (size_t texel = 0; texel + 3 < layout.texels.size() / 4 && !found; ++texel)
    {
        const float* t = layout.texels.data() + texel * 4;
        if (t[0] == 0.f && t[1] == -100.f && t[4] > 0.f)
        {
            found = true;
            const uint32_t packed = static_cast<uint32_t>(t[7]);
            const uint32_t widths = static_cast<uint32_t>(t[11]);
            Require((packed >> 12u) == 1u && ((packed >> 6u) & 63u) == uint32_t(trails[0].layer));
            Require((widths >> 12u) == 450u && (widths & 4095u) == 300u);
        }
    }
    Require(found);
}

// The road kit (RoadKit.h): sections are sidewalk spans along the trail
// (segments split at their ends); rows repeat an item, skipping junctions;
// single items stand at a distance on a side; junction rules place signals on
// the approaches and name signs at the corners; items face the road from the
// sidewalk; the kit saves and loads with the scene.
void TestRoadKit()
{
    // Spans in the network: no sidewalk on the right from 20 to 40 m.
    {
        std::vector<TrailData> trails{RoadTrail({{0.f, 0.f}, {0.f, 100.f}}, "P2.4 T3.3< T3.3> P2.4")};
        trails[0].sidewalkLeft = trails[0].sidewalkRight = 4.f;
        trails[0].sidewalkLayer = 0;
        trails[0].sidewalkSpans.push_back({20.f, 40.f, -1.f, 0.f});
        const auto network = TerrainTrailNetwork::Build(trails);
        Require(network->Evaluate(7.f, 10.f).sidewalk == 1.f);    // right, before the span
        Require(network->Evaluate(7.f, 30.f).sidewalk == 0.f);    // right, in it
        Require(network->Evaluate(-7.f, 30.f).sidewalk == 1.f);   // left keeps its own
        Require(network->Evaluate(7.f, 60.f).sidewalk == 1.f);    // right, after it
    }
    Engine::Scene::Scene scene;
    auto* manager = scene.AddObject("Terrain")->AddComponent<TerrainManager>();
    (void)manager;
    const auto makeRoad = [&](const char* name, glm::dvec3 a, glm::dvec3 b, const char* lanes) {
        auto* object = scene.AddObject(name);
        auto* path = object->AddComponent<SplinePath>();
        path->interpolation = static_cast<int>(SplinePath::Interpolation::Linear);
        for (int i = 0; i < 2; ++i)
        {
            auto* point = scene.AddObject("Point " + std::to_string(i + 1));
            scene.SetParentLocal(point, object);
            point->transform.position = i ? b : a;
        }
        auto* road = object->AddComponent<Road>();
        road->lanes = lanes;
        road->sidewalkLayer = 0;
        return std::make_pair(object, road);
    };
    auto [object, road] = makeRoad("Avenue", {0.0, 0.0, 0.0}, {0.0, 0.0, 100.0}, "W4 P2.4 T3.3< T3.3> P2.4 W4");
    auto [crossObject, cross] = makeRoad("Street", {-60.0, 0.0, 50.0}, {60.0, 0.0, 50.0}, "W4 T3 T3 W4");
    auto* kit = object->AddComponent<RoadKit>();
    Require(kit->Kit() != nullptr);
    if (!kit->Kit()) return;
    road->Publish();
    cross->Publish();
    kit->rows.push_back({"Street light", 0.f, -1.f, 0, 30.f, -1.f});
    kit->items.push_back({"Hydrant", 20.f, 1, -1.f, 0.f});
    kit->junctions = "Signalized";
    kit->sections.push_back({60.f, 100.f, 1, 0.f});   // no sidewalk on the right past 60 m
    kit->Changed();
    const auto placements = kit->Layout();
    size_t lights = 0, signals = 0, names = 0, hydrants = 0;
    for (const auto& placement : placements)
    {
        if (placement.item == "Street light")
        {
            ++lights;
            Require(std::abs(placement.along - 50.f) > 6.f);   // not in the junction
        }
        signals += placement.item == "Traffic signal";
        names += placement.item == "Street name sign";
        if (placement.item == "Hydrant")
        {
            ++hydrants;
            // Right of the path (+x going north), past the curb (half 5.7) by its 0.5 m offset.
            Require(Near(placement.manager.x, 6.2, 1e-3) && Near(placement.manager.z, 20.0, 1e-3));
            // +z of the item faces the road (toward -x).
            const glm::vec3 facing = glm::vec3(placement.local * glm::vec4(0.f, 0.f, 1.f, 0.f));
            Require(facing.x < -.99f);
        }
    }
    std::printf("Road kit: %zu placed (%zu lights, %zu signals, %zu name signs)\n", placements.size(), lights,
        signals, names);
    Require(hydrants == 1);
    Require(lights >= 4 && lights % 2 == 0);
    Require(signals == 2);    // one approach each way
    Require(names == 4);      // the four corners
    // The section reached the road's trail: no sidewalk on the right past 60 m.
    const auto network = manager->GetTrails();
    const int index = manager->GetTrailIndex(road->GetTrailKey());
    Require(index >= 0 && !network->Trails()[size_t(index)].sidewalkSpans.empty());
    Require(network->Evaluate(7.f, 80.f).sidewalk == 0.f && network->Evaluate(7.f, 30.f).sidewalk == 1.f);
    // Parking stalls on the right from 10 to 37 m, 6 m each: the right P lane
    // spans across 3.3 to 5.7 (going north, + is east).
    kit->parking.push_back({10.f, 37.f, 1, 6.f});
    kit->Changed();
    {
        const auto stalled = manager->GetTrails();
        const auto& surface = *stalled->Trails()[size_t(manager->GetTrailIndex(road->GetTrailKey()))].road;
        Require(surface.stalls.size() == 1 && Near(surface.parking0.x, 2.4) && Near(surface.parking0.y, 2.4));
        Require(stalled->Evaluate(3.3f, 20.f).paint > .85f);    // the lane's traffic edge
        Require(stalled->Evaluate(3.3f, 5.f).paint == 0.f);     // before the stretch
        Require(stalled->Evaluate(-3.3f, 20.f).paint == 0.f);   // the left side has none
        Require(stalled->Evaluate(4.5f, 16.f).paint > .85f);    // a tick (10 + 6)
        Require(stalled->Evaluate(4.5f, 19.f).paint == 0.f);    // inside a stall
        Require(stalled->Evaluate(4.5f, 37.f).paint > .85f);    // the stretch's end
        Require(stalled->Evaluate(2.f, 16.f).paint == 0.f);     // the travel lane
        // (Paint is scaled by the road's track share, 0.9.)
        // The GPU record grows by one texel per stretch.
        const auto layout = stalled->PackGpu(nullptr, 0);
        Require(!layout.texels.empty());
    }
    // Saved and loaded with its settings.
    const auto json = kit->Serialize();
    Engine::Scene::Scene other;
    auto* copy = other.AddObject("Copy")->AddComponent<RoadKit>();
    copy->Deserialize(json);
    Require(copy->rows.size() == 1 && copy->items.size() == 1 && copy->sections.size() == 1 &&
        copy->junctions == "Signalized" && copy->items[0].item == "Hydrant" && Near(copy->sections[0].from, 60.0));
    Require(copy->parking.size() == 1 && Near(copy->parking[0].to, 37.0) && copy->parking[0].side == 1 &&
        Near(copy->parking[0].stall, 6.0));
}

// Abandoned traffic (RoadKit.h, 2026-12-10): vehicles with bounds never overlap (dense
// lanes with jitter beside parked cars and a single item); a junction is filled once, by
// the lowest-index road meeting it; a scene stands all its members, a rolled one on its
// roof resting on its box; the junction fill saves and loads.
void TestRoadKitTraffic()
{
    const auto path = (std::filesystem::temp_directory_path() / "road_kit_traffic_test.json").generic_string();
    {
        std::ofstream kit(path);
        const char* car = R"({"parts": [{"material": "m", "levels": ["car.mesh"]}], "anchor": "%s", "offset": %s,
            "yaw": 90, "spacing": 8, "bounds": {"centre": [0, 0.75, 0], "size": [2, 1.5, 4.8]}})";
        char parked[512], lane[512];
        std::snprintf(parked, sizeof(parked), car, "parking", "0");
        std::snprintf(lane, sizeof(lane), car, "centre", "1.7");
        kit << R"({"name": "test", "items": {"Car": )" << parked << R"(, "Car lane": )" << lane << R"(},
            "scenes": {"Crash": {"members": [{"item": "Car lane", "x": 0, "z": 0, "yaw": 0},
                                             {"item": "Car lane", "x": 0.4, "z": 3.3, "yaw": 80}]},
                       "Flipped": {"members": [{"item": "Car lane", "x": 0, "z": 0, "yaw": 0, "roll": 180}]}},
            "groups": {"Traffic": {"spacing": 6, "items": {"Car lane": 4, "Flipped": 1}}}})";
    }
    Engine::Scene::Scene scene;
    scene.AddObject("Terrain")->AddComponent<TerrainManager>();
    const auto makeRoad = [&](const char* name, glm::dvec3 a, glm::dvec3 b) {
        auto* object = scene.AddObject(name);
        auto* spline = object->AddComponent<SplinePath>();
        spline->interpolation = static_cast<int>(SplinePath::Interpolation::Linear);
        for (int i = 0; i < 2; ++i)
        {
            auto* point = scene.AddObject(std::string(name) + " point " + std::to_string(i + 1));
            scene.SetParentLocal(point, object);
            point->transform.position = i ? b : a;
        }
        auto* road = object->AddComponent<Road>();
        road->lanes = "W4 P2.4 T3.3< T3.3> P2.4 W4";
        road->sidewalkLayer = 0;
        auto* kit = object->AddComponent<RoadKit>();
        kit->kitAsset = path;
        road->Publish();
        return kit;
    };
    auto* avenue = makeRoad("Avenue", {0.0, 0.0, 0.0}, {0.0, 0.0, 200.0});
    auto* street = makeRoad("Street", {-100.0, 0.0, 100.0}, {100.0, 0.0, 100.0});
    Require(avenue->Kit() && avenue->Kit()->scenes.size() == 2);
    if (!avenue->Kit()) return;
    // Footprints of the placements (the test's own: yaw from the transform, the item's box).
    struct Box { glm::vec2 centre, u, v; };
    const auto boxOf = [](const RoadKit::Placement& placement) {
        const glm::vec3 nose = glm::vec3(placement.local * glm::vec4(0.f, 0.f, 1.f, 0.f));
        Box box;
        box.u = glm::normalize(glm::vec2(nose.x, nose.z));
        box.v = glm::vec2(-box.u.y, box.u.x);
        box.centre = glm::vec2(placement.manager.x, placement.manager.z);
        return box;
    };
    const auto overlap = [](const Box& a, const Box& b) {
        const glm::vec2 half(2.3f, .95f);   // the 4.8 x 2 box less a little
        for (const glm::vec2 axis : {a.u, a.v, b.u, b.v})
        {
            const float ra = half.x * std::abs(glm::dot(a.u, axis)) + half.y * std::abs(glm::dot(a.v, axis));
            const float rb = half.x * std::abs(glm::dot(b.u, axis)) + half.y * std::abs(glm::dot(b.v, axis));
            if (std::abs(glm::dot(b.centre - a.centre, axis)) > ra + rb) return false;
        }
        return true;
    };
    // Dense rows with wild jitter, a parked row and a single parked car at 30 m.
    avenue->items.push_back({"Car", 30.f, 1, -1.f, 0.f});
    avenue->rows.push_back({"Car", 0.f, -1.f, 0, 6.f, -1.f, 1.f, 1.5f, .3f, 6.f});
    for (const int side : {-1, 1})
        avenue->rows.push_back({"Traffic", 0.f, -1.f, side, 0.f, 1.65f, 1.f, 3.f, .8f, 35.f});
    avenue->Changed();
    const auto placements = avenue->Layout();
    size_t cars = 0, overlaps = 0, rowCars = 0, flipped = 0;
    for (size_t i = 0; i < placements.size(); ++i)
    {
        cars += 1;
        rowCars += placements[i].kind == 1;
        flipped += placements[i].local[1].y < -.9f;
        for (size_t j = i + 1; j < placements.size(); ++j)
            overlaps += overlap(boxOf(placements[i]), boxOf(placements[j]));
    }
    std::printf("Road kit traffic: %zu vehicles (%zu in rows, %zu flipped), %zu overlapping\n", cars, rowCars,
        flipped, overlaps);
    Require(overlaps == 0);
    Require(rowCars > 30);   // still dense: 200 m of three rows a side
    for (const auto& placement : placements)
        if (placement.local[1].y < -.9f)   // on its roof: lifted by its 1.5 m box
            Require(Near(placement.manager.y, 1.5, 1e-3));
    // Junction fill on both roads: one of them (the lowest trail index) fills the crossing.
    avenue->rows.clear();
    avenue->items.clear();
    for (auto* kit : {avenue, street})
    {
        kit->junctionFill.vehicles = "Traffic";
        kit->junctionFill.scenes = "Crash";
        kit->junctionFill.chance = 1.f;
        kit->junctionFill.lockup = 1.f;
        kit->junctionFill.column = kit->junctionFill.stalled = kit->junctionFill.scene = 0.f;
        kit->Changed();
    }
    const auto avenueFill = avenue->Layout(), streetFill = street->Layout();
    const auto filled = [](const std::vector<RoadKit::Placement>& list) {
        return std::count_if(list.begin(), list.end(), [](const RoadKit::Placement& p) { return p.kind == 3; });
    };
    std::printf("Junction fill: avenue %zu, street %zu\n", size_t(filled(avenueFill)), size_t(filled(streetFill)));
    Require((filled(avenueFill) > 0) != (filled(streetFill) > 0));
    for (const auto& list : {avenueFill, streetFill})
        for (const auto& placement : list)
            if (placement.kind == 3)
                // Inside the crossing (half-widths 9.3 m) and its crosswalks (4.4 m), short of the rows.
                Require(std::abs(placement.manager.x) < 16.f && std::abs(placement.manager.z - 100.f) < 16.f);
    // Only scenes: the crash's two members stand together.
    for (auto* kit : {avenue, street})
    {
        kit->junctionFill.lockup = 0.f;
        kit->junctionFill.scene = 1.f;
        kit->Changed();
    }
    Require(filled(avenue->Layout()) + filled(street->Layout()) == 2);
    // Saved and loaded.
    Engine::Scene::Scene other;
    auto* copy = other.AddObject("Copy")->AddComponent<RoadKit>();
    copy->Deserialize(avenue->Serialize());
    Require(copy->junctionFill.vehicles == "Traffic" && copy->junctionFill.scenes == "Crash" &&
        Near(copy->junctionFill.chance, 1.0) && Near(copy->junctionFill.lockup, 0.0) && Near(copy->junctionFill.scene, 1.0));
    std::filesystem::remove(path);
}

// Combining roads (RoadTool::FindEndJoin, JoinRoads): two roads meeting a
// street from opposite sides at one point become one road crossing it (a
// single 4-way junction, the street's crossing station with both sides); the
// joined path keeps every point in order; roads whose lanes differ stay two
// and say why.
// Bridges phase 1 (.md/bridges_plan.md): a road's deck stretches leave the
// ground: no segment, carve, curb or junction there; RoadDecks builds the
// deck at the road's heights; the Road script parses its Decks and keeps its
// points' heights.
void TestRoadDecks()
{
    // A: east along z = 0, sidewalks both sides, a deck over s 100..300 rising
    // to 12 m over B, a street north across it at x = 200.
    TrailData a = RoadTrail({{0.f, 0.f}, {100.f, 0.f}, {200.f, 0.f}, {300.f, 0.f}, {400.f, 0.f}},
        "W2 T3.3< T3.3> W2");
    a.sidewalkLeft = a.sidewalkRight = 2.f;
    a.sidewalkLayer = 0;
    a.heights = {0.f, 0.f, 12.f, 0.f, 0.f};
    a.decks = {{100.f, 300.f}};
    std::vector<TrailData> trails{a, RoadTrail({{200.f, -100.f}, {200.f, 100.f}}, "T3.3< T3.3>")};
    const auto network = TerrainTrailNetwork::Build(trails, 3.f);
    Require(network->Stations().empty());   // B passes under: no junction
    auto atGrade = trails;
    atGrade[0].decks.clear();
    Require(TerrainTrailNetwork::Build(atGrade, 3.f)->Stations().size() == 2);
    for (const auto& segment : network->Segments())
        if (segment.trail == 0 && !segment.fill)
        {
            const float middle = segment.arcStart + .5f * glm::length(segment.b - segment.a);
            Require(middle < 100.f || middle > 300.f);
        }
    Require(network->Evaluate(50.f, 0.f).trail == 0);
    Require(network->Evaluate(150.f, 0.f).trail == -1 && network->Share(150.f, 0.f) == 0.f);
    Require(network->Evaluate(200.f, 0.f).trail == 1);
    Require(network->CarvesArea({40.f, -3.f}, {60.f, 3.f}));
    Require(!network->CarvesArea({140.f, -3.f}, {160.f, 3.f}));
    // Curbs: none along the deck (B keeps its own; no cap under the deck's ends).
    for (const auto& line : BuildRoadCurbLines(*network, 3.f))
        for (const auto& p : line.points)
            Require(!((p.x > 101.f && p.x < 194.f) || (p.x > 206.f && p.x < 299.f)) || std::abs(p.y) > 12.f);
    // The deck: the roadbed at the heights (12 m over B), the slab under it,
    // the parapets over the raised sidewalks; the roadbed faces up.
    RoadDecks decks;
    const auto& deckTrail = network->Trails()[0];
    const auto geometry = decks.BuildDeck(deckTrail, network->TrailLengths()[0], deckTrail.decks[0]);
    Require(!geometry.surface.empty() && !geometry.structure.empty());
    Require(geometry.surface.size() % 3 == 0 && geometry.structure.size() % 3 == 0);
    float top = -1e9f, low = 1e9f, high = -1e9f, west = 1e9f, east = -1e9f;
    for (const auto& p : geometry.surface)
    {
        if (std::abs(p.x - 200.f) < .01f) top = std::max(top, p.y);
        west = std::min(west, p.x);
        east = std::max(east, p.x);
    }
    for (const auto& p : geometry.structure) { low = std::min(low, p.y); high = std::max(high, p.y); }
    Require(Near(top, 12.0, 1e-3) && Near(west, 100.0, 1e-3) && Near(east, 300.0, 1e-3));
    Require(Near(low, -decks.thickness - (decks.girders > 0 ? decks.girderDepth : 0.f), 1e-3) && Near(high, 12.f + decks.sidewalkRaise + decks.parapetHeight, 1e-3));
    for (size_t i = 0; i + 2 < geometry.surface.size(); i += 3)
    {
        const glm::vec3 n = glm::cross(geometry.surface[i + 1] - geometry.surface[i],
            geometry.surface[i + 2] - geometry.surface[i]);
        Require(n.y > 0.f);
    }
    // The roadbed's road space (its markings): along = x on this straight
    // road, across + right looking along it (east: right is -z).
    Require(geometry.surfaceRoad.size() == geometry.surface.size());
    for (size_t i = 0; i < geometry.surface.size(); ++i)
        Require(Near(geometry.surfaceRoad[i].x, geometry.surface[i].x, 1e-3) &&
            Near(geometry.surfaceRoad[i].y, -geometry.surface[i].z, 1e-3));
    // Each road's record texel as the packed segments name it.
    {
        const auto records = network->RecordTexels();
        const auto packed = network->PackGpu(nullptr, 0);
        Require(records.size() == 2 && records[0] != 0u && records[1] != 0u && records[0] != records[1]);
        for (size_t j = 0; j < network->Segments().size(); ++j)
        {
            const auto& segment = network->Segments()[j];
            if (segment.fill) continue;
            const size_t texel = packed.keys.z + j * TerrainTrailNetwork::SegmentTexels + 3;
            Require(uint32_t(packed.texels[texel * 4 + 1]) == records[segment.trail]);
        }
    }
    // Piers fit the deck: from below the ground to its underside, across its
    // width less the cap's inset (a river pier past it), centred under it.
    for (const char* style : {"Hammerhead", "Bent", "River"})
    {
        BridgePier pier;
        pier.style = style;
        const auto triangles = pier.BuildGeometry(6.f, 5.f, 7.f);
        Require(!triangles.empty() && triangles.size() % 3 == 0);
        glm::vec3 low(1e9f), high(-1e9f);
        for (const auto& p : triangles) { low = glm::min(low, p); high = glm::max(high, p); }
        Require(Near(low.y, -pier.bury, 1e-3) && Near(high.y, 6.0, 1e-3));
        const float reach = pier.style == "River" ? 7.f : 6.f - pier.capInset;
        Require(Near(high.x, 1.f + reach, 1e-3) && Near(low.x, 1.f - reach, 1e-3));
        Require(pier.BuildGeometry(.1f, 5.f, 7.f).empty());   // no room under the deck
    }
    // Water cut to the shore: a 4 x 4 cell (1 m) sloping east from -2 to +2
    // is water west of x = 2 (the threshold 0), merged rows there, none east.
    {
        std::vector<float> heights;
        for (int z = 0; z <= 4; ++z)
            for (int x = 0; x <= 4; ++x) heights.push_back(float(x) - 2.f);
        std::vector<glm::vec2> water;
        WaterBody::CellWater(heights, 4, 4, {1.f, 1.f}, {10.f, 20.f}, 0.f, 1, water);
        Require(!water.empty() && water.size() % 3 == 0);
        float area = 0.f, east = -1e9f;
        for (size_t i = 0; i + 2 < water.size(); i += 3)
        {
            const glm::vec2 u = water[i + 1] - water[i], v = water[i + 2] - water[i];
            area += .5f * std::abs(u.x * v.y - u.y * v.x);
            for (int k = 0; k < 3; ++k) east = std::max(east, water[i + k].x);
        }
        Require(Near(area, 8.0, 1e-3) && Near(east, 12.0, 1e-3));
        Require(water.size() <= 4 * (6 + 12));   // rows merged: a quad per row, and the clipped square (up to 4 triangles)
        std::vector<glm::vec2> none;
        WaterBody::CellWater(heights, 4, 4, {1.f, 1.f}, {0.f, 0.f}, -5.f, 2, none);
        Require(none.empty());
        std::vector<glm::vec2> whole;   // all under: one quad over the cell
        WaterBody::CellWater(heights, 4, 4, {1.f, 1.f}, {0.f, 0.f}, 5.f, 1, whole);
        Require(whole.size() == 6 && Near(whole[2].x, 4.0, 1e-4) && Near(whole[2].y, 4.0, 1e-4));
    }
    // Decks parsed: "end" is the path's end; bad pairs fail.
    std::vector<TrailData::DeckSpan> spans;
    Require(Road::ParseDecks("120-480 610-end", 700.f, spans) && spans.size() == 2 && Near(spans[1].to, 700.0));
    std::string error;
    Require(!Road::ParseDecks("120-480 x-5", 700.f, spans, &error) && spans.empty() && !error.empty());
    Require(!Road::ParseDecks("300-200", 700.f, spans));
    // The Road script: its points' heights published with the decks, kept by
    // the simplification (a straight road rising to 10 m and back).
    Engine::Scene::Scene scene;
    auto* manager = scene.AddObject("Terrain")->AddComponent<TerrainManager>();
    auto* object = scene.AddObject("Bridge");
    auto* path = object->AddComponent<SplinePath>();
    path->interpolation = static_cast<int>(SplinePath::Interpolation::Linear);
    for (int i = 0; i < 3; ++i)
    {
        auto* point = scene.AddObject("Point " + std::to_string(i + 1));
        scene.SetParentLocal(point, object);
        point->transform.position = glm::dvec3(0.0, i == 1 ? 10.0 : 0.0, 50.0 * i);
    }
    auto* road = object->AddComponent<Road>();
    road->lanes = "T3.3< T3.3>";
    road->Publish();
    Require(manager->GetTrails()->Trails().size() == 1 && manager->GetTrails()->Trails()[0].heights.empty());
    road->decks = "20-end";
    road->Publish();
    Require(road->GetProfileError().empty());
    if (manager->GetTrails()->Trails().size() == 1)
    {
        const auto& trail = manager->GetTrails()->Trails()[0];
        Require(trail.decks.size() == 1 && Near(trail.decks[0].from, 20.0) && trail.decks[0].to > 99.f);
        Require(trail.heights.size() == trail.points.size() && trail.points.size() >= 3);
        Require(Near(trail.HeightAt(50.f), 10.0, .05) && trail.OnDeck(50.f) && !trail.OnDeck(10.f));
    }
    road->decks = "20-x";
    road->Publish();
    Require(!road->GetProfileError().empty() && manager->GetTrails()->Trails()[0].decks.empty());
    Require(road->Serialize().Has("decks"));
}

// Tunnels (.md/bridges_plan.md "Tunnels"): a stretch off the ground network as
// a deck is, lined by RoadTunnels at the road's own heights.
// Profile roads (.md/bridges_plan.md "Profile roads"): a road's stretches from
// its heights against the ground, and a tunnel stretch with an open cut
// between two roofs lined as two tubes with portals and three cuts' ground.
void TestProfileRoads()
{
    // Flat ground at 10 m; east along z = 0 over 600 m. The road: at grade to
    // 100, down to 2 m by 200 (cover 8: covered), back up to 7 m at 300 (an
    // open cut, 3 m under), down to 2 m at 400, up to grade at 500.
    TrailData trail = RoadTrail({{0.f, 0.f}, {100.f, 0.f}, {200.f, 0.f}, {300.f, 0.f}, {400.f, 0.f},
        {500.f, 0.f}, {600.f, 0.f}}, "S0.5 T3.5< T3.5> S0.5");
    trail.heights = {10.f, 10.f, 2.f, 7.f, 2.f, 10.f, 10.f};
    Road::ProfileSettings settings;
    const auto flat = [](float, float) -> std::optional<float> { return 10.f; };
    Road::ClassifyProfile(trail, flat, settings);
    Require(trail.roofsGiven && trail.decks.empty() && trail.tunnels.size() == 1);
    if (trail.tunnels.size() == 1)
    {
        // Under the ground from just past 100 to just before 500.
        Require(trail.tunnels[0].from > 100.f && trail.tunnels[0].from < 106.f);
        Require(trail.tunnels[0].to > 494.f && trail.tunnels[0].to < 500.f);
    }
    // Covered where 6 m or more stands over it: y <= 4, two roofs round 200
    // and 400, the cut between them open.
    Require(trail.tunnelRoofs.size() == 2);
    if (trail.tunnelRoofs.size() == 2)
    {
        Require(Near(trail.tunnelRoofs[0].from, 175.0, 2.5) && Near(trail.tunnelRoofs[0].to, 240.0, 2.5));
        Require(Near(trail.tunnelRoofs[1].from, 360.0, 2.5) && Near(trail.tunnelRoofs[1].to, 425.0, 2.5));
    }
    // Ground that is high only across the road's edges still counts: cover
    // is the lowest ground across.
    {
        TrailData narrow = trail;
        const auto ditch = [](float, float z) -> std::optional<float> { return std::abs(z) < 1.f ? 10.f : 5.f; };
        Road::ClassifyProfile(narrow, ditch, settings);
        Require(narrow.tunnelRoofs.empty() && narrow.tunnels.size() == 1);
    }
    // Over the ground: a deck where the road is a metre or more above it.
    {
        TrailData bridge = RoadTrail({{0.f, 0.f}, {100.f, 0.f}, {200.f, 0.f}}, "T3.5< T3.5>");
        bridge.heights = {10.f, 20.f, 10.f};
        Road::ClassifyProfile(bridge, flat, settings);
        Require(bridge.tunnels.empty() && bridge.decks.size() == 1);
        if (bridge.decks.size() == 1) Require(Near(bridge.decks[0].from, 10.0, 2.5) && Near(bridge.decks[0].to, 190.0, 2.5));
    }

    // The liner over that stretch: walls and ceiling only under the roofs,
    // a portal frame at each of the four roof ends, the open parts' ground
    // (three: before, between, after) cut out to the walls' outer faces.
    const auto network = TerrainTrailNetwork::Build({trail}, 3.f);
    const auto& published = network->Trails()[0];
    RoadTunnels tunnels;
    const auto geometry = tunnels.BuildTunnel(published, network->TrailLengths()[0], published.tunnels[0], flat);
    const auto underRoof = [&](float x) {
        for (const auto& roof : published.tunnelRoofs) if (x > roof.from - .1f && x < roof.to + .1f) return true;
        return false;
    };
    for (const auto& p : geometry.ceiling) Require(underRoof(p.x));
    for (const auto& p : geometry.walls) Require(underRoof(p.x));
    Require(!geometry.ceiling.empty() && geometry.groundCuts.size() >= 3);
    for (const auto& border : geometry.groundCuts)
        for (const auto& p : border) Require(!(p.x > published.tunnelRoofs[0].from + .6f && p.x < published.tunnelRoofs[0].to - .6f));
    // The open parts' walls stand on the ground: their tops a parapet over
    // the 10 m ground (or the portal's headwall), never under it.
    for (size_t i = 0; i + 2 < geometry.structure.size(); i += 3)
        for (int k = 0; k < 3; ++k)
            Require(geometry.structure[i + k].y < 10.f + tunnels.trenchParapet + 30.f);
}

// Roads crossing another road's open cut: bridged where it is deep enough
// for headroom under a slab, else a gap (the road ends at the cut).
void TestCutCrossings()
{
    // The cut road east along z = 0, open (no roof) over 100..300, at 2 m
    // under ground at 10 m near x = 150 and 8 m under near x = 250.
    TrailData cut = RoadTrail({{0.f, 0.f}, {100.f, 0.f}, {150.f, 0.f}, {250.f, 0.f}, {300.f, 0.f}, {400.f, 0.f}},
        "T3.5< T3.5>");
    cut.heights = {10.f, 10.f, 8.f, 2.f, 10.f, 10.f};
    cut.tunnels = {{100.f, 300.f}};
    cut.roofsGiven = true;
    // Streets north across it at x = 150 (2 m deep: a gap) and x = 250 (8 m: a deck).
    TrailData shallow = RoadTrail({{150.f, -50.f}, {150.f, 50.f}}, "T3< T3>");
    TrailData deep = RoadTrail({{250.f, -50.f}, {250.f, 50.f}}, "T3< T3>");
    std::vector<TrailData> trails{cut, shallow, deep};
    const auto flat = [](float, float) -> std::optional<float> { return 10.f; };
    TerrainTrailNetwork::DeriveCutCrossings(trails, flat, {});
    Require(trails[1].decks.empty() && trails[1].gaps.size() == 1);
    if (trails[1].gaps.size() == 1) Require(trails[1].gaps[0].from < 50.f && trails[1].gaps[0].to > 50.f);
    Require(trails[2].gaps.empty() && trails[2].decks.size() == 1);
    if (trails[2].decks.size() == 1)
    {
        Require(trails[2].decks[0].from < 50.f && trails[2].decks[0].to > 50.f);
        Require(trails[2].heights.size() == trails[2].points.size());
        Require(Near(trails[2].HeightAt(50.f), 10.0, 1e-3));   // the deck at the ground's level
    }
    // The network leaves the gap undrawn; the deck goes to RoadDecks.
    const auto network = TerrainTrailNetwork::Build(trails, 3.f);
    Require(network->Evaluate(150.f, 0.f).trail != 1 && network->Evaluate(150.f, 30.f).trail == 1);
}

// Placed objects in an open road cut are hidden, not removed.
void TestHiddenObjects()
{
    Engine::Components::TerrainObjectLayer layer;
    layer.placements.push_back({0, "Assets/a.prefab", {5.f, 0.f, 5.f}});
    layer.placements.push_back({0, "Assets/a.prefab", {50.f, 0.f, 5.f}});
    Require(!layer.IsPlacementHidden(layer.placements[0]));
    const auto before = layer.GetPlacementSignature();
    auto areas = std::make_shared<std::vector<std::vector<glm::vec2>>>();
    areas->push_back({{0.f, 0.f}, {10.f, 0.f}, {10.f, 10.f}, {0.f, 10.f}});
    layer.SetHiddenAreas(areas);
    Require(layer.IsPlacementHidden(layer.placements[0]) && !layer.IsPlacementHidden(layer.placements[1]));
    Require(layer.placements.size() == 2 && layer.GetPlacementSignature() != before);
    layer.SetHiddenAreas(nullptr);
    Require(!layer.IsPlacementHidden(layer.placements[0]));
}

void TestRoadTunnels()
{
    // East along z = 0 at 2 m, a tunnel over s 100..300 under a hill.
    TrailData a = RoadTrail({{0.f, 0.f}, {100.f, 0.f}, {200.f, 0.f}, {300.f, 0.f}, {400.f, 0.f}}, "S0.5 T3.5< T3.5> S0.5");
    a.heights = {2.f, 2.f, 2.f, 2.f, 2.f};
    a.tunnels = {{100.f, 300.f}};
    const auto network = TerrainTrailNetwork::Build({a}, 3.f);
    Require(network->Evaluate(50.f, 0.f).trail == 0 && network->Evaluate(350.f, 0.f).trail == 0);
    Require(network->Evaluate(200.f, 0.f).trail == -1 && network->Share(200.f, 0.f) == 0.f);
    Require(!network->CarvesArea({190.f, -3.f}, {210.f, 3.f}));
    for (const auto& line : BuildRoadCurbLines(*network, 3.f))
        for (const auto& p : line.points) Require(p.x < 101.f || p.x > 299.f);
    const auto& trail = network->Trails()[0];
    Require(trail.InTunnel(200.f) && trail.OffGround(200.f) && !trail.OnDeck(200.f) && !trail.OffGround(50.f));

    // The liner: roadbed at the road's height, ceiling `clearance` over it,
    // walls at the inside half widths (catwalk right: looking east, -z), all
    // facing into the tube; the catwalk's top at its height on the right.
    RoadTunnels tunnels;
    const auto geometry = tunnels.BuildTunnel(trail, network->TrailLengths()[0], trail.tunnels[0]);
    Require(!geometry.surface.empty() && !geometry.walls.empty() && !geometry.ceiling.empty() &&
        !geometry.structure.empty() && !geometry.lights.empty());
    Require(geometry.surfaceRoad.size() == geometry.surface.size());
    const float half = trail.road->halfWidth0;
    const glm::vec2 inside = tunnels.InsideHalfWidths(half);
    Require(Near(inside.x, half + tunnels.curbWidth, 1e-4) && Near(inside.y, half + tunnels.catwalkWidth, 1e-4));
    for (const auto& p : geometry.surface) Require(Near(p.y, 2.0, 1e-4) && std::abs(p.z) <= half + 1e-3f);
    for (const auto& p : geometry.ceiling) Require(Near(p.y, 2.0 + tunnels.clearance, 1e-4));
    for (size_t i = 0; i + 2 < geometry.ceiling.size(); i += 3)
        Require(glm::cross(geometry.ceiling[i + 1] - geometry.ceiling[i], geometry.ceiling[i + 2] - geometry.ceiling[i]).y < 0.f);
    for (size_t i = 0; i + 2 < geometry.walls.size(); i += 3)
    {
        const glm::vec3 n = glm::cross(geometry.walls[i + 1] - geometry.walls[i], geometry.walls[i + 2] - geometry.walls[i]);
        const float z = geometry.walls[i].z;
        Require(Near(std::abs(z), z > 0.f ? inside.x : inside.y, 1e-3) && n.z * z < 0.f);   // facing the centre
    }
    bool catwalkTop = false;
    for (const auto& p : geometry.structure)
        if (Near(p.y, 2.0 + tunnels.catwalkHeight, 1e-4) && Near(p.z, -inside.y, 1e-3)) catwalkTop = true;
    Require(catwalkTop);
    float west = 1e9f, east = -1e9f;
    for (const auto& p : geometry.walls) { west = std::min(west, p.x); east = std::max(east, p.x); }
    Require(Near(west, 100.0, 1e-3) && Near(east, 300.0, 1e-3));

    // The bore: under a hill 14 m high from x 60 to 340 (the ground at the
    // road's 2 m elsewhere). Box sections behind the entrances, a round tube
    // between, each capsule followed by the box putting the floor back (same
    // bounds centre, so the same owning cell), open cuts out to the hill's foot.
    const auto hill = [](float x, float) -> std::optional<float> { return x > 60.f && x < 340.f ? 16.f : 2.f; };
    const auto bore = tunnels.BoreEdits(trail, network->TrailLengths()[0], trail.tunnels[0], hill);
    Require(!bore.empty() && bore.front().shape == TerrainVolumeEdit::Shape::Box && bore.front().subtract);
    size_t capsules = 0;
    float cutWest = 1e9f, cutEast = -1e9f;
    for (size_t i = 0; i < bore.size(); ++i)
    {
        const auto& edit = bore[i];
        if (edit.shape == TerrainVolumeEdit::Shape::Capsule)
        {
            ++capsules;
            Require(edit.a.x >= 112.f - 1e-3f && edit.b.x <= 288.f + 1e-3f);
            Require(i + 1 < bore.size() && !bore[i + 1].subtract);
            const glm::vec3 c0 = .5f * (edit.Minimum() + edit.Maximum());
            const glm::vec3 c1 = .5f * (bore[i + 1].Minimum() + bore[i + 1].Maximum());
            Require(Near(c0.x, c1.x, 1e-3) && Near(c0.z, c1.z, 1e-3));
            Require(bore[i + 1].Maximum().y <= 2.f - tunnels.boreMargin + bore[i + 1].blend + .01f);
        }
        if (edit.shape == TerrainVolumeEdit::Shape::Box && edit.subtract && edit.Maximum().y > 2.f + 10.f)
        {
            cutWest = std::min(cutWest, edit.a.x < 200.f ? edit.a.x - edit.b.x : cutWest);
            cutEast = std::max(cutEast, edit.a.x > 200.f ? edit.a.x + edit.b.x : cutEast);
        }
    }
    Require(capsules >= 11);
    Require(cutWest > 55.f && cutWest < 60.f && cutEast > 340.f && cutEast < 345.f);
    // Every wall and ceiling point lies boreMargin inside the bore.
    for (const auto* part : {&geometry.walls, &geometry.ceiling})
        for (const auto& p : *part)
        {
            float distance = 1e9f;
            for (const auto& edit : bore)
                if (edit.subtract) distance = std::min(distance, edit.Distance(p));
            Require(distance <= -tunnels.boreMargin + .05f);
        }
    // No round tube when it is off: boxes all through.
    RoadTunnels boxed;
    boxed.roundBore = false;
    for (const auto& edit : boxed.BoreEdits(trail, network->TrailLengths()[0], trail.tunnels[0]))
        Require(edit.shape == TerrainVolumeEdit::Shape::Box && edit.subtract);
    // An arched ceiling: rising crownRise in the middle, still facing down.
    RoadTunnels arched;
    arched.crownRise = 1.5f;
    const auto vault = arched.BuildTunnel(trail, network->TrailLengths()[0], trail.tunnels[0]);
    float lowest = 1e9f, highest = -1e9f;
    for (const auto& p : vault.ceiling) { lowest = std::min(lowest, p.y); highest = std::max(highest, p.y); }
    Require(Near(lowest, 2.0 + arched.clearance, 1e-3) && Near(highest, 2.0 + arched.clearance + 1.5, .02));
    for (size_t i = 0; i + 2 < vault.ceiling.size(); i += 3)
        Require(glm::cross(vault.ceiling[i + 1] - vault.ceiling[i], vault.ceiling[i + 2] - vault.ceiling[i]).y < 0.f);

    // An open trench either side of a roof over s 150..250: ceiling and
    // lights only under the roof; concrete walls rising from the parapet at
    // the trench's open end to the frame's head at the roof; the frames at
    // the roof's ends. The bore: no tube edit outside the roof (its first box
    // reaching exactly to the entrance), trench boxes over 100..150.
    {
        auto open = trail;
        open.tunnelRoofs = {{150.f, 250.f}};
        const auto trench = tunnels.BuildTunnel(open, network->TrailLengths()[0], open.tunnels[0]);
        for (const auto& p : trench.ceiling) Require(p.x > 149.9f && p.x < 250.1f);
        for (const auto& p : trench.lights) Require(p.x > 149.9f && p.x < 250.1f);
        for (const auto& p : trench.walls) Require(p.x > 149.9f && p.x < 250.1f);
        const float head = tunnels.clearance + std::max(tunnels.entranceFrame, tunnels.boreMargin + .4f);
        float openEnd = -1e9f, atRoof = -1e9f;
        bool frameAtRoof = false;
        for (size_t i = 0; i + 2 < trench.structure.size(); i += 3)
        {
            const glm::vec3* q = &trench.structure[i];
            const glm::vec3 n = glm::cross(q[1] - q[0], q[2] - q[0]);
            for (int k = 0; k < 3; ++k)
            {
                if (Near(q[k].x, 100.f, 1e-3)) openEnd = std::max(openEnd, q[k].y);
                if (Near(q[k].x, 150.f, 1e-3)) atRoof = std::max(atRoof, q[k].y);
            }
            // The frame at the roof's start faces west, out of the tube.
            if (Near(q[0].x, 150.f, 1e-3) && Near(q[1].x, 150.f, 1e-3) && Near(q[2].x, 150.f, 1e-3) && n.x < 0.f)
                frameAtRoof = true;
        }
        Require(Near(openEnd, 2.0 + tunnels.trenchParapet, 1e-3) && Near(atRoof, 2.0 + head, 1e-3) && frameAtRoof);
        const auto openBore = tunnels.BoreEdits(open, network->TrailLengths()[0], open.tunnels[0], hill);
        bool trenchCut = false;
        for (const auto& edit : openBore)
        {
            if (edit.shape == TerrainVolumeEdit::Shape::Capsule)
                Require(std::min(edit.a.x, edit.b.x) > 150.f && std::max(edit.a.x, edit.b.x) < 250.f);
            // A trench box: from under the roadbed, its middle west of the roof.
            if (edit.shape == TerrainVolumeEdit::Shape::Box && edit.subtract && edit.a.x < 150.f && edit.a.x > 100.f &&
                Near(edit.a.y - edit.b.y, 2.0 - .3, 1e-3))
                trenchCut = true;
            // The tube's boxes end at the roof's entrance (+ the soft rounding).
            if (edit.shape == TerrainVolumeEdit::Shape::Box && edit.subtract && edit.a.y - edit.b.y < 2.f - 1.f)
                Require(edit.a.x - edit.b.x > 150.f - .01f && edit.a.x + edit.b.x < 250.f + .01f);
        }
        Require(trenchCut);
    }

    // Flooded: a V-shaped tube (3 m lower in its middle) holds water 1 m over
    // its lowest point, only where the roadbed is under it, facing up.
    {
        auto dip = trail;
        dip.heights = {2.f, 2.f, -1.f, 2.f, 2.f};
        dip.tunnelFlood = 1.f;
        const auto wet = tunnels.BuildTunnel(dip, network->TrailLengths()[0], dip.tunnels[0]);
        Require(!wet.water.empty() && geometry.water.empty());
        float lowX = 1e9f, highX = -1e9f;
        for (const auto& p : wet.water) { Require(Near(p.y, 0.0, 1e-3)); lowX = std::min(lowX, p.x); highX = std::max(highX, p.x); }
        Require(Near(lowX, 200.f - 100.f / 3.f, .1) && Near(highX, 200.f + 100.f / 3.f, .1));
        for (size_t i = 0; i + 2 < wet.water.size(); i += 3)
            Require(glm::cross(wet.water[i + 1] - wet.water[i], wet.water[i + 2] - wet.water[i]).y > 0.f);
    }

    // The Road script: tunnels parsed as decks, heights kept, errors named.
    Engine::Scene::Scene scene;
    auto* manager = scene.AddObject("Terrain")->AddComponent<TerrainManager>();
    auto* object = scene.AddObject("Tunnel road");
    auto* path = object->AddComponent<SplinePath>();
    path->interpolation = static_cast<int>(SplinePath::Interpolation::Linear);
    for (int i = 0; i < 3; ++i)
    {
        auto* point = scene.AddObject("Point " + std::to_string(i + 1));
        scene.SetParentLocal(point, object);
        point->transform.position = glm::dvec3(0.0, i == 1 ? -6.0 : 0.0, 50.0 * i);
    }
    auto* road = object->AddComponent<Road>();
    road->lanes = "T3.3< T3.3>";
    road->tunnels = "30-70";
    road->Publish();
    Require(road->GetProfileError().empty());
    if (manager->GetTrails()->Trails().size() == 1)
    {
        const auto& published = manager->GetTrails()->Trails()[0];
        Require(published.tunnels.size() == 1 && published.decks.empty() && published.InTunnel(50.f));
        Require(published.heights.size() == published.points.size() && Near(published.HeightAt(50.f), -6.0, .1));
    }
    road->tunnels = "30-";
    road->Publish();
    Require(road->GetProfileError().rfind("tunnels:", 0) == 0 && manager->GetTrails()->Trails()[0].tunnels.empty());
    Require(road->Serialize().Has("tunnels"));
}

void TestJoinRoads()
{
    namespace RoadTool = Engine::Editor::RoadTool;
    Engine::Scene::Scene scene;
    auto* manager = scene.AddObject("City ground")->AddComponent<TerrainManager>();
    const auto make = [&](std::vector<glm::dvec3> points) {
        auto* object = RoadTool::CreateRoad(scene);
        auto* path = object->GetComponent<SplinePath>();
        path->interpolation = static_cast<int>(SplinePath::Interpolation::Linear);
        for (size_t i = 0; i < points.size(); ++i) path->InsertControlPoint(i, points[i]);
        object->GetComponent<Road>()->Publish();
        return object;
    };
    auto* street = make({{-60.0, 0.0, 0.0}, {60.0, 0.0, 0.0}});
    auto* south = make({{0.0, 0.0, -50.0}, {0.0, 0.0, 0.0}});   // ends on the street from the south
    auto* north = make({{0.0, 0.0, 50.0}, {0.0, 0.0, 0.0}});    // ...and from the north (drawn toward it)
    Require(manager->GetTrails()->Trails().size() == 3);
    auto* southPath = south->GetComponent<SplinePath>();
    const auto southPoints = southPath->GetControlPointObjects();
    std::string reason;
    const auto join = RoadTool::FindEndJoin(scene, *southPath, *southPoints.back(), &reason);
    Require(join.other == north && !join.ownStart && !join.otherStart && reason.empty());
    Require(RoadTool::JoinRoads(scene, *southPath, join));
    Require(scene.GetComponents<Road>().size() == 2);
    const auto joined = southPath->GetControlPointObjects();
    Require(joined.size() == 3);
    if (joined.size() == 3)
    {
        Require(Near(joined[0]->transform.GetWorldPositionD().z, -50.0) &&
            Near(joined[1]->transform.GetWorldPositionD().z, 0.0) && Near(joined[2]->transform.GetWorldPositionD().z, 50.0));
    }
    // One crossing: the joined road's station at the street has both sides (a 4-way).
    const auto network = manager->GetTrails();
    Require(network->Trails().size() == 2);
    const int index = manager->GetTrailIndex(south->GetComponent<Road>()->GetTrailKey());
    size_t crossings = 0;
    for (const auto& station : network->Stations())
        if (station.trail == uint32_t(index)) crossings += station.sides == 3u && Near(station.s, 50.0, .5);
    Require(crossings == 1);
    // Direction: a one-way road drawn the other way carries the same traffic
    // as the reversed spec; the join compares (and keeps) it so.
    Require(ReverseRoadSpec("P2.4 T3> T3> W4") == "W4 T3< T3< P2.4");
    Require(ReverseRoadSpec(ReverseRoadSpec("P2.4 T3.3< | T3.3> P2.4")) == "P2.4 T3.3< | T3.3> P2.4");
    {
        auto* a = make({{200.0, 0.0, 0.0}, {200.0, 0.0, 40.0}});     // northbound, drawn north
        auto* b = make({{200.0, 0.0, 80.0}, {200.0, 0.0, 40.0}});    // drawn south from the far end
        a->GetComponent<Road>()->lanes = "T3> T3>";
        b->GetComponent<Road>()->lanes = "T3< T3<";                  // northbound too, as drawn south
        auto* aPath = a->GetComponent<SplinePath>();
        const auto same = RoadTool::FindEndJoin(scene, *aPath, *aPath->GetControlPointObjects().back(), &reason);
        Require(same.other == b);
        b->GetComponent<Road>()->lanes = "T3> T3>";                  // southbound as drawn: opposite traffic
        const auto opposite = RoadTool::FindEndJoin(scene, *aPath, *aPath->GetControlPointObjects().back(), &reason);
        Require(opposite.other == nullptr);
    }
    // Lanes that differ: no join, and the reason.
    auto* other = make({{0.0, 0.0, 120.0}, {0.0, 0.0, 50.0}});
    other->GetComponent<Road>()->lanes = "T3 T3";
    other->GetComponent<Road>()->Publish();
    const auto refused = RoadTool::FindEndJoin(scene, *southPath, *southPath->GetControlPointObjects().back(), &reason);
    Require(refused.other == nullptr && reason.find("lanes differ") != std::string::npos);
}

// A main cable over a span (Brooklyn's numbers): the curve meets both ends and
// sags `sag` under the chord at mid-span; bands and suspenders every spacing
// where the cable clears the deck; stays fan from the ends down to the deck;
// handropes run over the cable's top; every triangle faces outward.
void TestBridgeCable()
{
    BridgeCable cable;
    cable.span = 486.3f;
    cable.rise = 0.f;
    cable.sag = 38.f;
    cable.deckHeight = 40.f;
    cable.startStays = 20;
    cable.endStays = 20;
    Require(Near(cable.CableHeightAt(0.f), 0.0) && Near(cable.CableHeightAt(cable.span), 0.0));
    Require(Near(cable.CableHeightAt(.5f * cable.span), -38.0, 1e-3));
    const auto geometry = cable.BuildGeometry();
    Require(geometry.cable.Triangles() > 0 && geometry.rigging.Triangles() > 0);
    Require(geometry.cable.positions.size() == geometry.cable.normals.size());
    // Mid-span the cable is 2 m over the deck: every suspender there clears 0.5 m.
    const size_t spaces = size_t(std::floor((cable.span - .5f * cable.suspenderSpacing) / cable.suspenderSpacing));
    Require(geometry.suspenders > 0 && geometry.suspenders <= spaces);
    Require(geometry.stays == 40);
    {   // stays leave a tower's face: none starts inside the first 9 m
        BridgeCable faced = cable;
        faced.stayOffset = 9.f;
        faced.handropes = false;
        faced.suspenderSpacing = 0.f;
        const auto rig = faced.BuildGeometry().rigging.positions;
        float nearest = 1e9f;
        for (const auto& p : rig) nearest = std::min(nearest, std::min(p.z, faced.span - p.z));
        Require(nearest > 9.f - .1f);
    }
    Require(geometry.stanchions == size_t(std::round(cable.span / cable.stanchionSpacing)) + 1);
    glm::vec3 low(1e9f), high(-1e9f);
    for (const auto& p : geometry.cable.positions) { low = glm::min(low, p); high = glm::max(high, p); }
    Require(Near(low.z, 0.0, .5) && Near(high.z, cable.span, .5));
    Require(high.y <= .5f * cable.diameter * 1.13f + 1e-3f && low.y >= -38.f - .5f * cable.diameter * 1.13f - .05f);
    glm::vec3 rigLow(1e9f), rigHigh(-1e9f);
    for (const auto& p : geometry.rigging.positions) { rigLow = glm::min(rigLow, p); rigHigh = glm::max(rigHigh, p); }
    Require(Near(rigLow.y, -cable.deckHeight, .05));   // suspenders and stays reach the deck
    Require(rigHigh.y > cable.handropeHeight);          // handropes over the cable at the ends
    Require(Near(rigHigh.x, cable.handropeSpread + .03 + .02, .02));
    // Outward-facing: the cable's triangles turn away from its centre line.
    size_t inward = 0;
    for (size_t t = 0; t + 2 < geometry.cable.positions.size(); t += 3)
    {
        const glm::vec3 a = geometry.cable.positions[t], b = geometry.cable.positions[t + 1],
                        c = geometry.cable.positions[t + 2];
        const glm::vec3 n = glm::cross(b - a, c - a);
        if (glm::length(n) < 1e-9f) continue;
        const glm::vec3 average = geometry.cable.normals[t] + geometry.cable.normals[t + 1] + geometry.cable.normals[t + 2];
        if (glm::dot(n, average) < 0.f) ++inward;
    }
    Require(inward == 0);
    // A low deck under the whole span: no suspender, and none without a span.
    cable.deckHeight = 0.f;
    Require(cable.BuildGeometry().suspenders == 0);
    cable.span = 0.f;
    Require(cable.BuildGeometry().cable.positions.empty());
    std::cout << "bridge cable: " << geometry.cable.Triangles() << " + " << geometry.rigging.Triangles()
              << " triangles, " << geometry.suspenders << " suspenders\n";
}

// Generated bridge steel: every triangle faces out of its member; towers keep
// the roadway's clearance open between the legs; trusses span their length at
// their profile's depth, arches spring under the deck and meet it mid-span.
void TestBridgeSteel()
{
    const auto bounds = [](const BridgeParts::Part& part, glm::vec3& low, glm::vec3& high)
    {
        low = glm::vec3(1e9f);
        high = glm::vec3(-1e9f);
        for (const auto& p : part.positions) { low = glm::min(low, p); high = glm::max(high, p); }
    };
    for (const char* style : {"Portal", "Lattice", "Lift"})
    {
        BridgeTower tower;
        tower.style = style;
        tower.height = 100.f;
        tower.width = 30.f;
        tower.deckHeight = 40.f;
        const auto part = tower.BuildGeometry();
        Require(part.Triangles() > 0 && part.positions.size() == part.normals.size());
        glm::vec3 low, high;
        bounds(part, low, high);
        if (!(low.y > -.6f && low.y <= 1e-3f && high.y >= 103.f - 1e-3f && high.y <= 107.6f))
            std::cout << style << " tower bounds y " << low.y << " to " << high.y << "\n";
        Require(low.y > -.6f && low.y <= 1e-3f && high.y >= 103.f - 1e-3f && high.y <= 107.6f);
        Require(high.x >= 15.f + .5f * tower.legWidth * (1.f - tower.taper) && Near(low.x, -high.x, 1e-3));
        // Nothing between the legs over the roadway (40 m to 47 m), well inside them.
        const float inside = 15.f - .5f * tower.legWidth - .5f;
        for (const auto& p : part.positions)
            Require(!(p.y > 40.5f && p.y < 46.5f && std::abs(p.x) < inside));
    }
    for (const char* profile : {"Flat", "Camelback", "Cantilever"})
    {
        BridgeTruss truss;
        truss.profile = profile;
        truss.span = 96.f;
        truss.height = 12.f;
        const auto part = truss.BuildGeometry();
        Require(part.Triangles() > 0);
        glm::vec3 low, high;
        bounds(part, low, high);
        Require(Near(low.z, 0.0, .6) && Near(high.z, 96.0, .6));
        Require(high.y > truss.DepthAt(.5f) - truss.deckDepth - .1f);
        Require(Near(high.x, .5 * truss.width, .6));
    }
    Require(BridgeTruss().DepthAt(0.f) == BridgeTruss().DepthAt(.5f));
    {
        BridgeTruss cantilever;
        cantilever.profile = "Cantilever";
        Require(cantilever.DepthAt(0.f) > 2.5f * cantilever.DepthAt(.5f));
        BridgeTruss arch;
        arch.placement = "Deck";
        arch.profile = "Arch";
        arch.span = 150.f;
        arch.height = 30.f;
        glm::vec3 low, high;
        bounds(arch.BuildGeometry(), low, high);
        Require(high.y < -arch.deckDepth + .01f && low.y < -arch.deckDepth - 30.f + .01f && low.y > -arch.deckDepth - 32.f);
    }
    std::cout << "bridge steel: towers, trusses and an arch built\n";
}

int main()
{
    TimeCityRoads();
    if (std::getenv("ROAD_CITY_ROADS")) return 0;
    TestProfiles();
    TestJunctionsAndPaint();
    TestMorph();
    TestRoadScript();
    TestEditorRoadTools();
    TestCurbLines();
    TestCurbFade();
    TestPiecesContinue();
    TestJunctionFills();
    TestGoresGradeAndParts();
    TestDividedAvenue();
    TestOverlappingRoadways();
    TestBusyNodeCurbs();
    TestSideBySideCorner();
    TestDowntownCurbs();
    TestCurbJunctionCases();
    TestSidewalks();
    TestRoadKit();
    TestRoadKitTraffic();
    TestRoadDecks();
    TestBridgeCable();
    TestBridgeSteel();
    TestProfileRoads();
    TestHiddenObjects();
    TestCutCrossings();
    TestRoadTunnels();
    TestJoinRoads();
    TimeCityGrid();
    if (g_failures)
    {
        std::cerr << "RoadSystem: " << g_failures << " failures\n";
        return 1;
    }
    std::cout << "RoadSystem passed\n";
    return 0;
}
