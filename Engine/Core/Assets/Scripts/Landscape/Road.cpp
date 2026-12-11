#include "Scripts/Landscape/Road.h"
#include "Core/Components/Terrain/Roads/RoadKit.h"
#include "Core/Scene/Object.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Terrain/Roads/RoadProfile.h"
#include "Core/Components/Terrain/Data/TerrainSurfaceSample.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Terrain/Volume/TerrainField.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Serialization/Json.h"
#include "Core/Serialization/SceneSerializer.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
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
    RegisterField("profileHeights", profileHeights, "Profile");
    RegisterFieldTooltip("profileHeights", "Profile road: it runs at its control points' own heights (Shift-drag a "
        "point to raise or lower it), and its stretches come from the ground under it: at grade, an open cut (walls, "
        "the ground cut out), covered (a tunnel) or a deck (a bridge). Moving a point reshapes them. Decks, Tunnels "
        "and Tunnel Roofs are then ignored.");
    RegisterField("cutBelow", cutBelow, "Profile");
    RegisterFieldTooltip("cutBelow", "Profile road: metres under the ground (at its centre) where it leaves grade into "
        "an open cut.");
    RegisterField("roofCover", roofCover, "Profile");
    RegisterFieldTooltip("roofCover", "Profile road: metres of ground over it, across its whole width, where it is "
        "covered (a tunnel; a portal where the cover begins). Keep it over the tunnel's height and frame.");
    RegisterField("deckAbove", deckAbove, "Profile");
    RegisterFieldTooltip("deckAbove", "Profile road: metres over the ground where it runs on a deck.");
    RegisterField("minCovered", minCovered, "Profile");
    RegisterFieldTooltip("minCovered", "Profile road: covered parts shorter than this stay open cut.");
    RegisterField("minOpen", minOpen, "Profile");
    RegisterFieldTooltip("minOpen", "Profile road: open parts shorter than this between two covered ones stay "
        "covered (a dip in the ground over a tunnel makes no pair of portals inside it).");
    RegisterField("profileMargin", profileMargin, "Profile");
    RegisterFieldTooltip("profileMargin", "Profile road: metres past the road's edges where the ground is read too "
        "(the cut's walls and catwalk stand there).");
    RegisterField("profileStep", profileStep, "Profile");
    RegisterFieldTooltip("profileStep", "Profile road: metres between the ground samples along it.");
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
    Mix(hash, &separator, 1);
    Mix(hash, tunnelRoofs.data(), tunnelRoofs.size());
    const float fields[] = {softEdge, crosswalks ? 1.f : 0.f, stopLines ? 1.f : 0.f, lineWidth, dashLength,
        gapLength, wear, curbs ? 1.f : 0.f, float(sidewalkLayer), gradeLength, gores ? 1.f : 0.f, goreAngle,
        chevronSpacing, chevronWidth, goreLineWidth, tunnelFlood, profileHeights ? 1.f : 0.f, cutBelow, roofCover,
        deckAbove, minCovered, profileMargin, profileStep, minOpen};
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
    return profileHeights || decks.find_first_not_of(" \t") != std::string::npos ||
        tunnels.find_first_not_of(" \t") != std::string::npos;
}

void Road::ClassifyProfile(Engine::Components::TerrainTrail& trail, const GroundAt& groundAt,
    const ProfileSettings& settings)
{
    using Span = Engine::Components::TerrainTrail::DeckSpan;
    trail.decks.clear();
    trail.tunnels.clear();
    trail.tunnelRoofs.clear();
    if (trail.points.size() < 2 || trail.heights.size() != trail.points.size() || !groundAt) return;
    float length = 0.f;
    for (size_t i = 1; i < trail.points.size(); ++i) length += glm::length(trail.points[i] - trail.points[i - 1]);
    if (length < 1.e-3f) return;
    const auto* road = trail.road.get();
    const float step = std::max(settings.step, .25f);
    enum State : uint8_t { Grade, Cut, Covered, Deck };
    std::vector<float> at;
    for (float s = 0.f; s < length; s += step) at.push_back(s);
    at.push_back(length);
    std::vector<State> state(at.size(), Grade);
    for (size_t k = 0; k < at.size(); ++k)
    {
        const float s = at[k];
        // Point and direction at s.
        glm::vec2 p = trail.points.back(), direction{1.f, 0.f};
        float arc = 0.f;
        for (size_t i = 1; i < trail.points.size(); ++i)
        {
            const float piece = glm::length(trail.points[i] - trail.points[i - 1]);
            if (s <= arc + piece || i + 1 == trail.points.size())
            {
                const float t = piece > 0.f ? std::clamp((s - arc) / piece, 0.f, 1.f) : 0.f;
                p = glm::mix(trail.points[i - 1], trail.points[i], t);
                if (piece > 0.f) direction = (trail.points[i] - trail.points[i - 1]) / piece;
                break;
            }
            arc += piece;
        }
        const glm::vec2 right(direction.y, -direction.x);
        const float half = (road ? glm::mix(road->halfWidth0, road->halfWidth1, s / length) : trail.core) +
            std::max(settings.margin, 0.f);
        const float y = trail.HeightAt(s);
        const auto centre = groundAt(p.x, p.y);
        if (!centre || !std::isfinite(y)) continue;
        float lowest = *centre;
        for (const float f : {-1.f, -.5f, .5f, 1.f})
        {
            const glm::vec2 q = p + right * (half * f);
            if (const auto ground = groundAt(q.x, q.y)) lowest = std::min(lowest, *ground);
        }
        if (y >= *centre + settings.deckAbove) state[k] = Deck;
        else if (lowest - y >= settings.roofCover) state[k] = Covered;
        else if (*centre - y >= settings.cutBelow) state[k] = Cut;
    }
    // Runs of one state: [first, last] sample indices.
    struct Run { State state; size_t first, last; };
    const auto runsOf = [&]() {
        std::vector<Run> runs;
        for (size_t k = 0; k < state.size(); ++k)
            if (runs.empty() || runs.back().state != state[k]) runs.push_back({state[k], k, k});
            else runs.back().last = k;
        return runs;
    };
    const auto extent = [&](const Run& run) { return at[run.last] - at[run.first] + step; };
    // Short covered parts stay open cut; a single grade sample between two
    // sunk parts is part of them (no flicker of the ground road in a cut);
    // a deck a few metres long is at grade.
    for (const Run& run : runsOf())
        if (run.state == Covered && extent(run) < settings.minCovered)
            for (size_t k = run.first; k <= run.last; ++k) state[k] = Cut;
    {
        const auto runs = runsOf();
        for (size_t r = 1; r + 1 < runs.size(); ++r)
            if (runs[r].state == Grade && extent(runs[r]) <= 2.f * step && runs[r - 1].state != Deck &&
                runs[r + 1].state != Deck && runs[r - 1].state != Grade && runs[r + 1].state != Grade)
                for (size_t k = runs[r].first; k <= runs[r].last; ++k) state[k] = Cut;
    }
    // A short open part between two covered ones: covered (no portals inside a tunnel).
    {
        const auto runs = runsOf();
        for (size_t r = 1; r + 1 < runs.size(); ++r)
            if (runs[r].state != Covered && runs[r].state != Deck && runs[r - 1].state == Covered &&
                runs[r + 1].state == Covered && extent(runs[r]) < settings.minOpen)
                for (size_t k = runs[r].first; k <= runs[r].last; ++k) state[k] = Covered;
    }
    for (const Run& run : runsOf())
        if (run.state == Deck && extent(run) < 4.f)
            for (size_t k = run.first; k <= run.last; ++k) state[k] = Grade;
    // Spans: a run's samples and half the step either side (clamped).
    const auto spanOf = [&](size_t first, size_t last) {
        const float from = first ? .5f * (at[first - 1] + at[first]) : 0.f;
        const float to = last + 1 < at.size() ? .5f * (at[last] + at[last + 1]) : length;
        return Span{from, to};
    };
    const auto runs = runsOf();
    for (size_t r = 0; r < runs.size(); ++r)
    {
        const Run& run = runs[r];
        if (run.state == Deck) trail.decks.push_back(spanOf(run.first, run.last));
        if (run.state == Covered) trail.tunnelRoofs.push_back(spanOf(run.first, run.last));
        if (run.state == Cut || run.state == Covered)
        {
            // One tunnel stretch over consecutive cut and covered runs.
            if (r > 0 && (runs[r - 1].state == Cut || runs[r - 1].state == Covered) && !trail.tunnels.empty())
                trail.tunnels.back().to = spanOf(run.first, run.last).to;
            else trail.tunnels.push_back(spanOf(run.first, run.last));
        }
    }
    // The roofs are the whole truth: a stretch none of them reaches is an
    // open cut all through (not roofed, as an authored stretch without roofs).
    trail.roofsGiven = true;
}

void Road::ClassifyTrail(Engine::Components::TerrainTrail& trail, Engine::Components::TerrainManager& manager) const
{
    if (!profileHeights || !m_profileError.empty()) return;
    // The field as it stands; made here only when there is none yet (a static road
    // publishes once: classified now or never). GetTerrainField flushes trail carving,
    // so it is not called on every publish.
    auto field = manager.PeekTerrainField();
    if (!field) field = manager.GetTerrainField();
    if (!field) return;
    // The seed ground (the height archive, or the cells' edited heights): what
    // streets stand on, untouched by the cuts the road itself makes.
    std::map<std::pair<int, int>, std::vector<float>> seeds;
    const auto& layout = field->Layout();
    const GroundAt ground = [&](float x, float z) -> std::optional<float> {
        const auto cell = field->CellAt(x, z);
        auto found = seeds.find(cell);
        if (found == seeds.end())
        {
            std::vector<float> heights;
            if (!field->ReadSeedHeights(cell, heights)) heights.clear();
            found = seeds.emplace(cell, std::move(heights)).first;
        }
        float height = 0.f;
        if (found->second.empty() || !Engine::Components::SampleTerrainSurface(found->second, layout.cellsX,
                layout.cellsY, layout.cellWidth, layout.cellDepth, x - cell.first * layout.SpanX(),
                z - cell.second * layout.SpanZ(), height))
            return std::nullopt;
        return height;
    };
    ProfileSettings settings{cutBelow, roofCover, deckAbove, minCovered, profileMargin, profileStep};
    settings.minOpen = minOpen;
    ClassifyProfile(trail, ground, settings);
    if (trail.tunnels.empty()) trail.tunnelFlood = 0.f;
    else trail.tunnelFlood = std::max(tunnelFlood, 0.f);
    if (trail.decks.empty() && trail.tunnels.empty()) trail.heights.clear();
    // ENGINE_PROFILE_BAKE=<file>: each classification appended as
    // "name<TAB>decks<TAB>tunnels<TAB>tunnelRoofs" (the authored forms), for a
    // one-off bake of profile roads into plain stretches (.md/bridges_plan.md).
    if (const char* bake = std::getenv("ENGINE_PROFILE_BAKE"); bake && *bake && Owner)
    {
        const auto spans = [](const std::vector<Engine::Components::TerrainTrail::DeckSpan>& list) {
            std::string text;
            char span[48];
            for (const auto& s : list)
            {
                std::snprintf(span, sizeof(span), "%s%.2f-%.2f", text.empty() ? "" : " ", s.from, s.to);
                text += span;
            }
            return text;
        };
        std::string roofs = spans(trail.tunnelRoofs);
        if (roofs.empty() && !trail.tunnels.empty()) roofs = "none";
        static std::mutex mutex;
        std::lock_guard lock(mutex);
        std::ofstream(bake, std::ios::app) << Owner->name << '\t' << spans(trail.decks) << '\t'
            << spans(trail.tunnels) << '\t' << roofs << '\n';
    }
}

void Road::MixManagerState(uint64_t& hash, const Engine::Components::TerrainManager& manager) const
{
    // The stretches are classified against the seed ground when the road is
    // published (its points or settings changed). The field's revision is not
    // mixed in: it changes as every cell streams in, and each change rebuilt
    // the whole road network (kits, curbs, liners) over and over while a city
    // loaded. A terrain edit under the road classifies it again on its next edit.
    // Once the field is there (it is made as the terrain starts): classified then.
    const bool field = profileHeights && manager.PeekTerrainField() != nullptr;
    Mix(hash, &field, sizeof(field));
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
        // Empty: roofed all through. Otherwise the spans are the only roofed parts
        // ("none": open cut all through).
        const bool roofsGiven = tunnelRoofs.find_first_not_of(" \t") != std::string::npos;
        if (tunnelRoofs.find("none") != std::string::npos) trail.tunnelRoofs.clear();
        else if (!ParseDecks(tunnelRoofs, length, trail.tunnelRoofs, &error))
            m_profileError = error.replace(0, 6, "tunnelRoofs:");
        trail.roofsGiven = roofsGiven;
        if (trail.tunnels.empty()) trail.tunnelRoofs.clear();
        // A profile road keeps its heights for ClassifyTrail (its stretches come from the ground).
        if (profileHeights) { trail.decks.clear(); trail.tunnels.clear(); trail.tunnelRoofs.clear(); }
        else if (trail.decks.empty() && trail.tunnels.empty()) trail.heights.clear();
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
