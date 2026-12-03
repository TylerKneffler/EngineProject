#include "Scripts/Landscape/Road.h"
#include "Core/Components/Terrain/Roads/RoadKit.h"
#include "Core/Scene/Object.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Terrain/Roads/RoadProfile.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Serialization/Json.h"
#include "Core/Serialization/SceneSerializer.h"
#include <algorithm>
#include <memory>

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
    RegisterField("crosswalks", crosswalks, "Markings");
    RegisterField("stopLines", stopLines, "Markings");
    RegisterField("lineWidth", lineWidth, "Markings");
    RegisterField("dashLength", dashLength, "Markings");
    RegisterField("gapLength", gapLength, "Markings");
    RegisterField("wear", wear, "Markings");
    RegisterFieldTooltip("lanes", "Lanes from the left edge to the right, looking along the path: T travel, P parking, "
        "B bike, M median, S shoulder, W sidewalk, each with its width in metres; > or < the traffic's direction "
        "(none: both). Optional separators between lanes: | solid white, : dashed white, || double yellow, - none. "
        "e.g. P2.4 T3.3< T3.3> P2.4");
    RegisterFieldTooltip("endLanes", "Lanes at the path's end (same syntax); the road morphs toward them. Empty: the same as Lanes.");
    RegisterFieldTooltip("softEdge", "Metres past the curb over which the road fades into the ground.");
    RegisterFieldTooltip("sidewalkLayer", "Terrain paint layer of the sidewalks (the W lanes at either edge of Lanes), "
        "painted past the curb; they wrap junction corners and stop at crossing roads. -1: not painted.");
    RegisterFieldTooltip("curbs", "Curbs along its sides (RoadCurbs on the terrain). Off for highways and ramps.");
    RegisterFieldTooltip("crosswalks", "Crosswalks where other roads cross or meet this one, past their curb.");
    RegisterFieldTooltip("stopLines", "Stop lines before crosswalks, across the lanes approaching the junction.");
    RegisterFieldTooltip("wear", "Share of the paint worn away (0 fresh, 1 gone).");
}

void Road::MixSettings(uint64_t& hash) const
{
    Mix(hash, lanes.data(), lanes.size());
    const char separator = '|';
    Mix(hash, &separator, 1);
    Mix(hash, endLanes.data(), endLanes.size());
    const float fields[] = {softEdge, crosswalks ? 1.f : 0.f, stopLines ? 1.f : 0.f, lineWidth, dashLength,
        gapLength, wear, curbs ? 1.f : 0.f, float(sidewalkLayer)};
    Mix(hash, fields, sizeof(fields));
    // The road kit's sections change the sidewalks along it, its parking the paint.
    if (Owner)
        if (const auto* kit = Owner->GetComponent<Engine::Components::RoadKit>()) kit->MixSections(hash);
}

void Road::CustomizeTrail(Engine::Components::TerrainTrail& trail) const
{
    m_profileError.clear();
    RoadProfile start, end;
    std::string error;
    if (!Engine::Components::ParseRoadProfile(lanes, start, &error))
    {
        m_profileError = "lanes: " + error;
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
