#include "Scripts/Landscape/Road.h"
#include "Core/Components/Terrain/RoadProfile.h"
#include "Core/Serialization/SceneSerializer.h"
#include <algorithm>
#include <memory>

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

Road::Road()
{
    SetTypeName(COMPONENT_TYPE_NAME(Road));
    RegisterField("lanes", lanes, "Road");
    RegisterField("endLanes", endLanes, "Road");
    RegisterField("softEdge", softEdge, "Road");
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
        gapLength, wear, curbs ? 1.f : 0.f};
    Mix(hash, fields, sizeof(fields));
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
    trail.core = std::max(road->halfWidth0, road->halfWidth1);
    trail.edge = trail.core + std::max(softEdge, .01f);
    trail.road = std::move(road);
}
