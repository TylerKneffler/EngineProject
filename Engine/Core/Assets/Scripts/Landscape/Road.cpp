#include "Scripts/Landscape/Road.h"
#include "Core/Components/Terrain/Roads/RoadKit.h"
#include "Core/Scene/Object.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Terrain/Roads/RoadProfile.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Serialization/Json.h"
#include "Core/Serialization/SceneSerializer.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <sstream>

using Engine::Components::RoadLane;
using Engine::Components::RoadLineSpec;
using Engine::Components::RoadProfile;
using Engine::Components::TerrainRoadSurface;

namespace
{
struct RoadRegistration
{
    RoadRegistration()
    {
        Engine::Serialization::RegisterComponentType<Road>("Road");
    }
} registration;

void Mix(uint64_t& hash, const void* data, size_t size)
{
    for (size_t i = 0; i < size; ++i)
        hash = (hash ^ static_cast<const uint8_t*>(data)[i]) * 1099511628211ull;
}

// The inspector's cross-section preview of a lanes spec: each lane a band in
// proportion to its width (sidewalks light, travel lanes dark, parking,
// bike, median and shoulder their own shades), the painted lines over them
// and the curbs at the roadbed's edges. False when the spec does not parse.
bool DrawCrossSection(Engine::Core::IInspectorUi& ui, const char* label, const std::string& spec, bool curbs)
{
    RoadProfile profile;
    if (!Engine::Components::ParseRoadProfile(spec, profile)) return false;
    using Band = Engine::Core::IInspectorUi::Band;
    using Mark = Engine::Core::IInspectorUi::Mark;
    std::vector<Band> bands;
    std::vector<std::string> labels, tips;
    labels.reserve(profile.lanes.size());
    tips.reserve(profile.lanes.size());
    float left = 0.f;   // sidewalks before the roadbed
    bool paved = false;
    for (const auto& lane : profile.lanes)
    {
        Band band;
        band.width = lane.width;
        std::string name, code;
        switch (lane.type)
        {
        case RoadLane::Type::Travel: band.color = {.24f, .24f, .26f, 1.f}; name = "travel"; code = "T"; break;
        case RoadLane::Type::Parking: band.color = {.32f, .32f, .36f, 1.f}; name = "parking"; code = "P"; break;
        case RoadLane::Type::Bike: band.color = {.2f, .45f, .26f, 1.f}; name = "bike"; code = "B"; break;
        case RoadLane::Type::Median: band.color = {.5f, .46f, .28f, 1.f}; name = "median"; code = "M"; break;
        case RoadLane::Type::Shoulder: band.color = {.38f, .36f, .34f, 1.f}; name = "shoulder"; code = "S"; break;
        case RoadLane::Type::Sidewalk: band.color = {.6f, .6f, .58f, 1.f}; name = "sidewalk"; code = "W"; break;
        }
        if (lane.type == RoadLane::Type::Sidewalk && !paved) left += lane.width;
        if (lane.type != RoadLane::Type::Sidewalk) paved = true;
        const char* arrow = lane.direction > 0 ? ">" : lane.direction < 0 ? "<" : "";
        labels.push_back(code + arrow);
        char tip[96];
        std::snprintf(tip, sizeof(tip), "%s lane, %.2f m%s", name.c_str(), lane.width,
            lane.direction > 0 ? ", forward" : lane.direction < 0 ? ", backward" : "");
        tips.push_back(tip);
        bands.push_back(band);
    }
    for (size_t i = 0; i < bands.size(); ++i)
    {
        bands[i].label = labels[i].c_str();
        bands[i].tooltip = tips[i].c_str();
    }
    // Lines are offsets from the roadbed's centre.
    const float centre = left + profile.RoadbedWidth() * .5f;
    std::vector<Mark> marks;
    const auto lines = profile.Lines();
    for (size_t i = 0; i < lines.size(); ++i)
    {
        Mark mark;
        mark.position = centre + lines[i].offset;
        const bool yellow = lines[i].colour == RoadLineSpec::Colour::Yellow;
        mark.color = yellow ? Engine::Core::InspectorColor{.95f, .75f, .15f, 1.f}
                            : Engine::Core::InspectorColor{.95f, .95f, .95f, 1.f};
        mark.dashed = lines[i].pattern == RoadLineSpec::Pattern::Dashed;
        marks.push_back(mark);
    }
    if (curbs)
        for (const float edge : {left, left + profile.RoadbedWidth()})
            marks.push_back({edge, {.82f, .8f, .74f, 1.f}, false, true});
    ui.BandStrip(label, bands.data(), bands.size(), marks.data(), marks.size());
    return true;
}
}

const std::vector<Road::Preset>& Road::Presets()
{
    static const std::vector<Preset> presets = []
    {
        std::vector<Preset> loaded;
        try
        {
            const auto document = Engine::Serialization::JsonParseFile(
                Engine::Components::Mesh::ResolveFilePath("Engine/Core/Assets/Roads/road_presets.json"));
            const auto& entries = document["presets"];
            for (size_t i = 0; i < entries.ArraySize(); ++i)
            {
                const auto& entry = entries.ArrayAt(i);
                Preset preset;
                preset.name = entry["name"].IsString() ? entry["name"].AsString() : std::string{};
                preset.lanes = entry["lanes"].IsString() ? entry["lanes"].AsString() : std::string{};
                preset.endLanes = entry["endLanes"].IsString() ? entry["endLanes"].AsString() : std::string{};
                preset.curbs = entry["curbs"].IsBool() ? entry["curbs"].AsBool() : true;
                if (!preset.name.empty() && !preset.lanes.empty()) loaded.push_back(std::move(preset));
            }
        }
        catch (...) {}
        return loaded;
    }();
    return presets;
}

void Road::ApplyPreset(const Preset& preset)
{
    lanes = preset.lanes;
    endLanes = preset.endLanes;
    curbs = preset.curbs;
}

int Road::CurrentPreset() const
{
    const auto& presets = Presets();
    for (size_t i = 0; i < presets.size(); ++i)
        if (presets[i].lanes == lanes && presets[i].endLanes == endLanes && presets[i].curbs == curbs)
            return static_cast<int>(i);
    return -1;
}

bool Road::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    bool changed = false;
    const auto& presets = Presets();
    if (!presets.empty())
    {
        std::vector<const char*> names;
        for (const auto& preset : presets) names.push_back(preset.name.c_str());
        names.push_back("Custom");
        const int current = CurrentPreset();
        int selected = current >= 0 ? current : static_cast<int>(presets.size());
        if (ui.Combo("Preset", &selected, names.data(), static_cast<int>(names.size())) &&
            selected >= 0 && selected < static_cast<int>(presets.size()))
        {
            ApplyPreset(presets[static_cast<size_t>(selected)]);
            changed = true;
        }
        ui.Tooltip("Sets the lanes, end lanes and curbs from a preset (Assets/Roads/road_presets.json). "
            "Custom: edited by hand.");
    }
    // Cross-section preview (looking along the path from its first point).
    DrawCrossSection(ui, endLanes.empty() ? "Cross-section##road" : "Cross-section at the start##road", lanes, curbs);
    if (!endLanes.empty()) DrawCrossSection(ui, "Cross-section at the end##road", endLanes, curbs);
    changed |= TerrainTrail::DrawProperties(ui);
    if (!m_profileError.empty())
        ui.ColoredLabel(("Lanes: " + m_profileError).c_str(), Engine::Core::InspectorColor{1.f, .45f, .4f, 1.f});
    return changed;
}

Road::Road()
{
    SetTypeName(COMPONENT_TYPE_NAME(Road));
    RegisterField("lanes", lanes, "Road");
    RegisterField("endLanes", endLanes, "Road");
    RegisterField("softEdge", softEdge, "Road");
    RegisterField("sidewalkLayer", sidewalkLayer, "Road");
    RegisterField("curbs", curbs, "Road");
    RegisterField("gradeLength", gradeLength, "Road");
    RegisterField("decks", decks, "Bridge");
    RegisterField("tunnels", tunnels, "Bridge");
    RegisterFieldTooltip("tunnels", "Tunnels: stretches as for decks (\"from-to\" metres along the path, \"end\" for "
        "its end) that run under the ground at the control points' heights, through a bore in the volume terrain. "
        "The terrain's Road Tunnels builds the liner (roadbed, walls, ceiling, catwalk, entrances).");
    RegisterField("tunnelRoofs", tunnelRoofs, "Bridge");
    RegisterFieldTooltip("tunnelRoofs", "The roofed parts of the tunnels (\"from-to\" metres as for Tunnels). The rest "
        "of a tunnel stretch is an open trench between retaining walls, from grade down to the roof's entrance. "
        "Empty: each tunnel is roofed all through.");
    RegisterField("tunnelFlood", tunnelFlood, "Bridge");
    RegisterFieldTooltip("tunnelFlood", "Metres of standing water over each tunnel's lowest roadbed point (a flooded "
        "tube: it pools where the road dips under the river). 0: dry.");
    RegisterField("crosswalks", crosswalks, "Markings");
    RegisterField("stopLines", stopLines, "Markings");
    RegisterField("lineWidth", lineWidth, "Markings");
    RegisterField("dashLength", dashLength, "Markings");
    RegisterField("gapLength", gapLength, "Markings");
    RegisterField("wear", wear, "Markings");
    RegisterField("gores", gores, "Markings");
    RegisterField("goreAngle", goreAngle, "Markings");
    RegisterField("chevronSpacing", chevronSpacing, "Markings");
    RegisterField("chevronWidth", chevronWidth, "Markings");
    RegisterField("goreLineWidth", goreLineWidth, "Markings");
    RegisterFieldTooltip("lanes", "Lanes from the left edge to the right, looking along the path: T travel, P parking, "
        "B bike, M median, S shoulder, W sidewalk, each with its width in metres; > or < the traffic's direction "
        "(none: both). Optional separators between lanes: | solid white, : dashed white, || double yellow, - none. "
        "e.g. P2.4 T3.3< T3.3> P2.4");
    RegisterFieldTooltip("endLanes", "Lanes at the path's end (same syntax); the road morphs toward them. Empty: the same as Lanes.");
    RegisterFieldTooltip("softEdge", "Metres past the curb over which the road fades into the ground.");
    RegisterFieldTooltip("sidewalkLayer", "Terrain paint layer of the sidewalks (the W lanes at either edge of Lanes), "
        "painted past the curb; they wrap junction corners and stop at crossing roads. -1: not painted.");
    RegisterFieldTooltip("curbs", "Curbs along its sides (RoadCurbs on the terrain). Off for highways and ramps.");
    RegisterFieldTooltip("decks", "Bridge decks: stretches, metres along the path, that leave the ground and run at "
        "the control points' own heights (drag the points up). from-to pairs separated by spaces, end for the "
        "path's end, e.g. 120-480 610-end. Not carved or painted there, no junction with roads below; the "
        "terrain's Road Decks builds the deck.");
    RegisterFieldTooltip("crosswalks", "Crosswalks where other roads cross or meet this one, past their curb.");
    RegisterFieldTooltip("stopLines", "Stop lines before crosswalks, across the lanes approaching the junction.");
    RegisterFieldTooltip("wear", "Share of the paint worn away (0 fresh, 1 gone).");
    RegisterFieldTooltip("gradeLength", "Metres over which a shallower road's bed sinks to this road's carve depth "
        "where they meet (0: a step at this road's edge).");
    RegisterFieldTooltip("gores", "Paint junction corners sharper than Gore Angle (a Y's wedge between diverging "
        "roads) as islands: border lines and chevrons.");
    RegisterFieldTooltip("goreAngle", "Degrees: corners between road edges sharper than this are gores.");
    RegisterFieldTooltip("chevronSpacing", "Metres between a gore's chevrons.");
    RegisterFieldTooltip("chevronWidth", "Width of a gore's chevron stripes, metres.");
    RegisterFieldTooltip("goreLineWidth", "Width of the border lines round a gore, metres.");
}

void Road::MixSettings(uint64_t& hash) const
{
    Mix(hash, lanes.data(), lanes.size());
    const char separator = '|';
    Mix(hash, &separator, 1);
    Mix(hash, endLanes.data(), endLanes.size());
    Mix(hash, &separator, 1);
    Mix(hash, decks.data(), decks.size());
    Mix(hash, &separator, 1);
    Mix(hash, tunnels.data(), tunnels.size());
    const float fields[] = {softEdge, crosswalks ? 1.f : 0.f, stopLines ? 1.f : 0.f, lineWidth, dashLength,
        gapLength, wear, curbs ? 1.f : 0.f, float(sidewalkLayer), gradeLength, gores ? 1.f : 0.f, goreAngle,
        chevronSpacing, chevronWidth, goreLineWidth, tunnelFlood};
    Mix(hash, fields, sizeof(fields));
    // The road kit's sections change the sidewalks along it, its parking the paint.
    if (Owner)
        if (const auto* kit = Owner->GetComponent<Engine::Components::RoadKit>()) kit->MixSections(hash);
}

bool Road::ParseDecks(const std::string& spec, float length,
    std::vector<Engine::Components::TerrainTrail::DeckSpan>& out, std::string* error)
{
    out.clear();
    std::istringstream words(spec);
    std::string word;
    const auto number = [&](const std::string& text, float& value) {
        if (text == "end") { value = length; return true; }
        char* stop = nullptr;
        value = std::strtof(text.c_str(), &stop);
        return !text.empty() && stop && *stop == 0 && std::isfinite(value);
    };
    while (words >> word)
    {
        const size_t dash = word.find('-', 1);
        Engine::Components::TerrainTrail::DeckSpan deck;
        if (dash == std::string::npos || !number(word.substr(0, dash), deck.from) ||
            !number(word.substr(dash + 1), deck.to) || deck.to <= deck.from)
        {
            if (error) *error = "decks: \"" + word + "\" is not from-to (metres, to past from; end for the path's end)";
            out.clear();
            return false;
        }
        deck.from = std::clamp(deck.from, 0.f, length);
        deck.to = std::clamp(deck.to, 0.f, length);
        if (deck.to > deck.from) out.push_back(deck);
    }
    return true;
}

bool Road::KeepsHeights() const
{
    return decks.find_first_not_of(" \t") != std::string::npos ||
        tunnels.find_first_not_of(" \t") != std::string::npos;
}

void Road::CustomizeTrail(Engine::Components::TerrainTrail& trail) const
{
    m_profileError.clear();
    {
        float length = 0.f;
        for (size_t i = 1; i < trail.points.size(); ++i) length += glm::length(trail.points[i] - trail.points[i - 1]);
        std::string error;
        if (!ParseDecks(decks, length, trail.decks, &error)) m_profileError = error;
        if (!ParseDecks(tunnels, length, trail.tunnels, &error))
            m_profileError = error.replace(0, 6, "tunnels:");   // "decks:" in ParseDecks' message
        if (!ParseDecks(tunnelRoofs, length, trail.tunnelRoofs, &error))
            m_profileError = error.replace(0, 6, "tunnelRoofs:");
        if (trail.tunnels.empty()) trail.tunnelRoofs.clear();
        if (trail.decks.empty() && trail.tunnels.empty()) trail.heights.clear();
        trail.tunnelFlood = trail.tunnels.empty() ? 0.f : std::max(tunnelFlood, 0.f);
    }
    RoadProfile start, end;
    std::string error;
    if (!Engine::Components::ParseRoadProfile(lanes, start, &error))
    {
        m_profileError = "lanes: " + error;
        trail.decks.clear();
        trail.tunnels.clear();
        trail.heights.clear();
        return; // drawn as a plain trail with its own widths
    }
    end = start;
    if (!endLanes.empty() && !Engine::Components::ParseRoadProfile(endLanes, end, &error))
    {
        m_profileError = "endLanes: " + error;
        end = start;
    }
    auto road = std::make_shared<TerrainRoadSurface>();
    road->halfWidth0 = start.RoadbedWidth() * .5f;
    road->halfWidth1 = end.RoadbedWidth() * .5f;
    const float width = std::clamp(lineWidth, .05f, 1.f);
    const auto startLines = start.Lines(width, width);
    auto endLines = end.Lines(width, width);
    if (endLines.size() != startLines.size())
    {
        // Lines cannot pair up: keep the start's, scaled to the end's width.
        if (!endLanes.empty() && m_profileError.empty())
            m_profileError = "endLanes: a different set of lines than lanes; the start's lines are kept";
        endLines = startLines;
        const float scale = road->halfWidth0 > 0.f ? road->halfWidth1 / road->halfWidth0 : 1.f;
        for (auto& line : endLines) line.offset *= scale;
    }
    for (size_t i = 0; i < startLines.size(); ++i)
    {
        TerrainRoadSurface::Line line;
        line.offset0 = startLines[i].offset;
        line.offset1 = endLines[i].offset;
        line.width = startLines[i].width;
        line.dashed = startLines[i].pattern == RoadLineSpec::Pattern::Dashed;
        line.yellow = startLines[i].colour == RoadLineSpec::Colour::Yellow;
        road->lines.push_back(line);
    }
    start.TrafficSpan(1, road->forward0.x, road->forward0.y);
    end.TrafficSpan(1, road->forward1.x, road->forward1.y);
    start.TrafficSpan(-1, road->backward0.x, road->backward0.y);
    end.TrafficSpan(-1, road->backward1.x, road->backward1.y);
    road->dash = std::max(dashLength, .1f);
    road->gap = std::max(gapLength, 0.f);
    road->crosswalks = crosswalks;
    road->stopLines = stopLines;
    road->wear = std::clamp(wear, 0.f, 1.f);
    road->curbs = curbs;
    road->gradeLength = std::clamp(gradeLength, 0.f, 8.f);
    road->gores = gores;
    road->goreAngle = glm::radians(std::clamp(goreAngle, 5.f, 90.f));
    road->chevronSpacing = std::max(chevronSpacing, .5f);
    road->chevronWidth = std::clamp(chevronWidth, .05f, road->chevronSpacing);
    road->goreLineWidth = std::clamp(goreLineWidth, 0.f, 1.f);
    // Parking lanes at the curbs (the first and last paved lanes), and the
    // road kit's stalls painted on them.
    const auto parkingWidths = [](const RoadProfile& profile) {
        glm::vec2 widths{0.f};
        const auto& lanes = profile.lanes;
        size_t first = 0, last = lanes.size();
        while (first < last && lanes[first].type == RoadLane::Type::Sidewalk) ++first;
        while (last > first && lanes[last - 1].type == RoadLane::Type::Sidewalk) --last;
        if (first < last && lanes[first].type == RoadLane::Type::Parking) widths.x = lanes[first].width;
        if (last > first + 1 && lanes[last - 1].type == RoadLane::Type::Parking) widths.y = lanes[last - 1].width;
        return widths;
    };
    road->parking0 = parkingWidths(start);
    road->parking1 = parkingWidths(end);
    if (Owner)
        if (const auto* kit = Owner->GetComponent<Engine::Components::RoadKit>()) road->stalls = kit->ParkingStalls();
    trail.core = std::max(road->halfWidth0, road->halfWidth1);
    trail.edge = trail.core + std::max(softEdge, .01f);
    trail.road = std::move(road);
    // Sidewalks: the W lanes before the first paved lane (left) and after
    // the last (right), at the road's start.
    if (sidewalkLayer >= 0)
    {
        float left = 0.f, right = 0.f;
        const auto& lanes = start.lanes;
        size_t first = 0;
        while (first < lanes.size() && lanes[first].type == RoadLane::Type::Sidewalk) left += lanes[first++].width;
        for (size_t i = lanes.size(); i > first && lanes[i - 1].type == RoadLane::Type::Sidewalk; --i)
            right += lanes[i - 1].width;
        trail.sidewalkLeft = left;
        trail.sidewalkRight = right;
        trail.sidewalkLayer = left > 0.f || right > 0.f ? sidewalkLayer : -1;
        // Stretches the road kit changes (no sidewalk along a highway, a wider one).
        if (Owner)
            if (const auto* kit = Owner->GetComponent<Engine::Components::RoadKit>())
            {
                trail.sidewalkSpans = kit->SidewalkSpans();
                if (!trail.sidewalkSpans.empty()) trail.sidewalkLayer = sidewalkLayer;
            }
    }
}
