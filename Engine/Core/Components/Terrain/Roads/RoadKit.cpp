#include <cstdlib>
#include "Core/Components/Terrain/Roads/RoadKit.h"
#include "Core/Components/Terrain/Roads/RoadTunnels.h"

#include "Core/Components/Mesh/Impostor.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Terrain/Objects/SharedPrefabParts.h"
#include "Core/Components/Terrain/Volume/TerrainField.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Terrain/Data/TerrainSurfaceSample.h"
#include "Core/Components/Terrain/Roads/TerrainTrailSource.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/Json.h"

#include <atomic>
#include <limits>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <unordered_map>

namespace Engine::Components
{
using Engine::Serialization::JsonValue;

namespace
{
// Metres above the seed ground a placement's surface search starts.
constexpr float SurfaceSearchAbove = 4.f;
void Mix(uint64_t& hash, const void* data, size_t size)
{
    for (size_t i = 0; i < size; ++i) hash = (hash ^ static_cast<const uint8_t*>(data)[i]) * 1099511628211ull;
}
template<class T> void MixValue(uint64_t& hash, const T& value) { Mix(hash, &value, sizeof(value)); }
void MixText(uint64_t& hash, const std::string& text)
{
    MixValue(hash, text.size());
    Mix(hash, text.data(), text.size());
}

std::string Text(const JsonValue& value, const char* key, const std::string& fallback = {})
{
    const auto& entry = value[key];
    return entry.IsString() ? entry.AsString() : fallback;
}

float Number(const JsonValue& value, const char* key, float fallback)
{
    const auto& entry = value[key];
    return entry.IsNumber() ? entry.AsFloat() : fallback;
}

const char* SideName(int side) { return side < 0 ? "Left" : side > 0 ? "Right" : "Both"; }

glm::vec3 Vector3(const JsonValue& value, glm::vec3 fallback)
{
    if (value.ArraySize() < 3) return fallback;
    for (size_t i = 0; i < 3; ++i)
        if (!value.ArrayAt(i).IsNumber()) return fallback;
    return glm::vec3(value.ArrayAt(0).AsFloat(), value.ArrayAt(1).AsFloat(), value.ArrayAt(2).AsFloat());
}

RoadKitDefinition::Anchor AnchorFrom(const std::string& anchor)
{
    return anchor == "building" ? RoadKitDefinition::Anchor::Building
        : anchor == "parking" ? RoadKitDefinition::Anchor::Parking
        : anchor == "centre" ? RoadKitDefinition::Anchor::Centre : RoadKitDefinition::Anchor::Curb;
}

// A placement's footprint on the ground (manager x, z): a rectangle about centre with
// axes u, v (unit) and half extents.
struct Footprint
{
    glm::vec2 centre{0.f}, u{1.f, 0.f}, v{0.f, 1.f}, half{0.f};
};

// The rectangle round an item's box under a placement's transform (manager space),
// shrunk by `margin` so touching boxes do not count as overlapping.
Footprint FootprintOf(const glm::mat4& transform, glm::vec3 centre, glm::vec3 size, float margin)
{
    Footprint out;
    glm::vec2 u(transform[2].x, transform[2].z);
    if (glm::length(u) < .3f) u = glm::vec2(transform[0].x, transform[0].z);   // pitched upright
    out.u = glm::length(u) > 1e-6f ? glm::normalize(u) : glm::vec2(1.f, 0.f);
    out.v = glm::vec2(-out.u.y, out.u.x);
    glm::vec2 low(std::numeric_limits<float>::max()), high(-std::numeric_limits<float>::max());
    for (int corner = 0; corner < 8; ++corner)
    {
        const glm::vec3 local = centre + size * .5f *
            glm::vec3(corner & 1 ? 1.f : -1.f, corner & 2 ? 1.f : -1.f, corner & 4 ? 1.f : -1.f);
        const glm::vec4 world = transform * glm::vec4(local, 1.f);
        const glm::vec2 p(world.x, world.z);
        const glm::vec2 uv(glm::dot(p, out.u), glm::dot(p, out.v));
        low = glm::min(low, uv);
        high = glm::max(high, uv);
    }
    const glm::vec2 mid = (low + high) * .5f;
    out.centre = out.u * mid.x + out.v * mid.y;
    out.half = glm::max((high - low) * .5f - glm::vec2(margin), glm::vec2(.05f));
    return out;
}

bool Overlap(const Footprint& a, const Footprint& b)
{
    const glm::vec2 between = b.centre - a.centre;
    for (const glm::vec2 axis : {a.u, a.v, b.u, b.v})
    {
        const float ra = a.half.x * std::abs(glm::dot(a.u, axis)) + a.half.y * std::abs(glm::dot(a.v, axis));
        const float rb = b.half.x * std::abs(glm::dot(b.u, axis)) + b.half.y * std::abs(glm::dot(b.v, axis));
        if (std::abs(glm::dot(between, axis)) > ra + rb) return false;
    }
    return true;
}

// The footprints laid out on one road so far, binned on a grid for the overlap test.
class FootprintGrid
{
public:
    bool Overlaps(const Footprint& footprint) const
    {
        bool found = false;
        Visit(footprint, [&](int64_t key) {
            if (found) return;
            if (const auto cell = m_cells.find(key); cell != m_cells.end())
                for (const size_t index : cell->second)
                    if (Overlap(m_footprints[index], footprint)) { found = true; return; }
        });
        return found;
    }
    void Add(const Footprint& footprint)
    {
        const size_t index = m_footprints.size();
        m_footprints.push_back(footprint);
        Visit(footprint, [&](int64_t key) { m_cells[key].push_back(index); });
    }

private:
    static constexpr float Cell = 8.f;
    template<class F> static void Visit(const Footprint& footprint, F&& visit)
    {
        const glm::vec2 reach = glm::abs(footprint.u) * footprint.half.x + glm::abs(footprint.v) * footprint.half.y;
        const glm::ivec2 low(glm::floor((footprint.centre - reach) / Cell));
        const glm::ivec2 high(glm::floor((footprint.centre + reach) / Cell));
        for (int y = low.y; y <= high.y; ++y)
            for (int x = low.x; x <= high.x; ++x)
                visit((int64_t(x) << 32) ^ int64_t(uint32_t(y)));
    }
    std::vector<Footprint> m_footprints;
    std::unordered_map<int64_t, std::vector<size_t>> m_cells;
};

// Every road's junction stations (TerrainTrailNetwork::JunctionStations) by where they
// are, built once per network: a junction fill finds the other roads meeting it.
struct JunctionPoint
{
    glm::vec2 point{0.f}, direction{0.f, 1.f};
    uint32_t trail = 0;
    float s = 0.f;
};
class JunctionIndex
{
public:
    static std::shared_ptr<const JunctionIndex> For(const std::shared_ptr<const TerrainTrailNetwork>& network)
    {
        static std::mutex mutex;
        static std::weak_ptr<const TerrainTrailNetwork> builtFor;
        static std::shared_ptr<const JunctionIndex> index;
        std::lock_guard lock(mutex);
        if (index && builtFor.lock() == network) return index;
        auto made = std::make_shared<JunctionIndex>();
        const auto& trails = network->Trails();
        for (const auto& station : network->JunctionStations())
        {
            if (station.trail >= trails.size()) continue;
            const auto& points = trails[station.trail].points;
            if (points.size() < 2) continue;
            JunctionPoint entry;
            entry.trail = station.trail;
            entry.s = station.s;
            float walked = 0.f;
            for (size_t i = 1; i < points.size(); ++i)
            {
                const glm::vec2 d = points[i] - points[i - 1];
                const float length = glm::length(d);
                if (walked + length >= station.s || i + 1 == points.size())
                {
                    const float t = length > 1e-6f ? std::clamp((station.s - walked) / length, 0.f, 1.f) : 0.f;
                    entry.point = points[i - 1] + d * t;
                    entry.direction = length > 1e-6f ? d / length : glm::vec2(0.f, 1.f);
                    break;
                }
                walked += length;
            }
            made->m_cells[Key(entry.point)].push_back(made->m_points.size());
            made->m_points.push_back(entry);
        }
        builtFor = network;
        index = made;
        return index;
    }
    template<class F> void Near(glm::vec2 point, float radius, F&& visit) const
    {
        const glm::ivec2 low(glm::floor((point - radius) / Cell)), high(glm::floor((point + radius) / Cell));
        for (int y = low.y; y <= high.y; ++y)
            for (int x = low.x; x <= high.x; ++x)
                if (const auto cell = m_cells.find((int64_t(x) << 32) ^ int64_t(uint32_t(y))); cell != m_cells.end())
                    for (const size_t i : cell->second)
                        if (glm::length(m_points[i].point - point) <= radius) visit(m_points[i]);
    }

private:
    static constexpr float Cell = 16.f;
    static int64_t Key(glm::vec2 point)
    {
        const glm::ivec2 cell(glm::floor(point / Cell));
        return (int64_t(cell.x) << 32) ^ int64_t(uint32_t(cell.y));
    }
    std::vector<JunctionPoint> m_points;
    std::unordered_map<int64_t, std::vector<size_t>> m_cells;
};

// Lane centres across a road (metres right of its centre line) and whether each runs
// along it (true) or against it, from its surface at a fraction of its length; a
// plain trail or a road without lanes: one each way.
std::vector<std::pair<float, bool>> LanesOf(const TerrainRoadSurface* road, float fraction, float half)
{
    std::vector<std::pair<float, bool>> lanes;
    const auto add = [&](glm::vec2 span, int forward) {
        if (span.x > span.y) return;
        const int count = std::max(1, int(std::lround((span.y - span.x) / 3.3f)));
        for (int i = 0; i < count; ++i)
        {
            const float at = span.x + (float(i) + .5f) * (span.y - span.x) / float(count);
            lanes.push_back({at, forward < 0 ? at >= 0.f : forward > 0});   // undirected: by side
        }
    };
    if (road)
    {
        const glm::vec2 forward = glm::mix(road->forward0, road->forward1, fraction);
        const glm::vec2 backward = glm::mix(road->backward0, road->backward1, fraction);
        // Lanes without arrows count both ways (RoadProfile::TrafficSpan): split them by side.
        if (forward.x <= forward.y && backward.x <= backward.y && forward.x < backward.y - .1f &&
            backward.x < forward.y - .1f)
            add(glm::vec2(std::min(forward.x, backward.x), std::max(forward.y, backward.y)), -1);
        else
        {
            add(forward, 1);
            add(backward, 0);
        }
    }
    if (lanes.empty()) lanes = {{half * .5f, true}, {-half * .5f, false}};
    return lanes;
}
}

std::shared_ptr<const RoadKitDefinition> LoadRoadKit(const std::string& path, std::string* error, bool reload)
{
    static std::mutex mutex;
    static std::map<std::string, std::shared_ptr<const RoadKitDefinition>> cache;
    std::lock_guard lock(mutex);
    if (!reload)
        if (const auto found = cache.find(path); found != cache.end()) return found->second;
    JsonValue json;
    try
    {
        const std::string resolved = Mesh::ResolveFilePath(path);
        if (resolved.empty() || !std::filesystem::exists(resolved)) throw std::runtime_error("road kit not found: " + path);
        json = Engine::Serialization::JsonParseFile(resolved);
    }
    catch (const std::exception& failure)
    {
        if (error) *error = failure.what();
        cache.erase(path);
        return nullptr;
    }
    auto kit = std::make_shared<RoadKitDefinition>();
    kit->path = path;
    kit->name = Text(json, "name");
    kit->material = Text(json, "material");
    kit->mergeCell = std::max(Number(json, "mergeCell", kit->mergeCell), 0.f);
    kit->nearCell = std::max(Number(json, "nearCell", kit->nearCell), 0.f);
    kit->nearMargin = std::max(Number(json, "nearMargin", kit->nearMargin), 1.f);
    kit->shadowDistance = std::max(Number(json, "shadowDistance", 0.f), 0.f);
    kit->shadowLod = static_cast<int>(Number(json, "shadowLod", -1.f));
    const auto& items = json["items"];
    for (size_t i = 0; i < items.ObjectSize(); ++i)
    {
        const auto& entry = items.ObjectValue(i);
        RoadKitDefinition::Item item;
        if (const std::string mesh = Text(entry, "mesh"); !mesh.empty()) item.parts.push_back({kit->material, {mesh}});
        const auto& parts = entry["parts"];
        for (size_t k = 0; k < parts.ArraySize(); ++k)
        {
            RoadKitDefinition::Part part;
            part.material = Text(parts.ArrayAt(k), "material", kit->material);
            const auto& levels = parts.ArrayAt(k)["levels"];
            for (size_t l = 0; l < levels.ArraySize(); ++l)
                if (levels.ArrayAt(l).IsString() && !levels.ArrayAt(l).AsString().empty())
                    part.levels.push_back(levels.ArrayAt(l).AsString());
            if (!part.levels.empty()) item.parts.push_back(std::move(part));
        }
        if (const auto& distances = entry["lodDistances"]; distances.ArraySize() >= 2)
            item.lodDistances = glm::vec2(distances.ArrayAt(0).AsFloat(), distances.ArrayAt(1).AsFloat());
        item.anchor = AnchorFrom(Text(entry, "anchor", "curb"));
        item.offset = Number(entry, "offset", item.offset);
        item.yaw = Number(entry, "yaw", 0.f);
        item.spacing = Number(entry, "spacing", item.spacing);
        item.viewDistance = Number(entry, "viewDistance", 0.f);
        item.shadowDistance = std::max(Number(entry, "shadowDistance", kit->shadowDistance), 0.f);
        item.shadowLod = static_cast<int>(Number(entry, "shadowLod", float(kit->shadowLod)));
        if (const auto& impostor = entry["impostor"]; impostor.IsObject())
        {
            item.impostorPrefab = Text(impostor, "prefab");
            item.impostorDistance = std::max(Number(impostor, "distance", 0.f), 0.f);
            Impostor settings;
            if (!item.impostorPrefab.empty() && item.impostorDistance > 0.f &&
                Impostor::ReadPrefabImpostor(item.impostorPrefab, settings) && settings.show && settings.IsBaked())
            {
                item.impostorMesh = settings.MeshAsset();
                item.impostorMaterial = settings.MaterialAsset();
            }
        }
        if (const auto& bounds = entry["bounds"]; bounds.IsObject())
        {
            item.boundsCentre = Vector3(bounds["centre"], glm::vec3(0.f));
            item.boundsSize = glm::max(Vector3(bounds["size"], glm::vec3(0.f)), glm::vec3(0.f));
        }
        if (!item.parts.empty()) kit->items[items.ObjectKey(i)] = item;
    }
    const auto& scenes = json["scenes"];
    for (size_t i = 0; i < scenes.ObjectSize(); ++i)
    {
        const auto& entry = scenes.ObjectValue(i);
        RoadKitDefinition::Scene scene;
        scene.anchor = AnchorFrom(Text(entry, "anchor", "centre"));
        scene.offset = Number(entry, "offset", 0.f);
        scene.spacing = std::max(Number(entry, "spacing", scene.spacing), 1.f);
        const auto& members = entry["members"];
        for (size_t k = 0; k < members.ArraySize(); ++k)
        {
            const auto& member = members.ArrayAt(k);
            RoadKitDefinition::SceneMember out;
            out.item = Text(member, "item");
            if (!kit->items.count(out.item)) continue;   // scenes hold items, not scenes
            out.position = glm::vec2(Number(member, "x", 0.f), Number(member, "z", 0.f));
            out.yaw = Number(member, "yaw", 0.f);
            out.roll = Number(member, "roll", 0.f);
            out.pitch = Number(member, "pitch", 0.f);
            if (member["lift"].IsNumber()) out.lift = member["lift"].AsFloat();
            scene.members.push_back(std::move(out));
        }
        if (!scene.members.empty()) kit->scenes[scenes.ObjectKey(i)] = std::move(scene);
    }
    const auto& groups = json["groups"];
    for (size_t i = 0; i < groups.ObjectSize(); ++i)
    {
        const auto& entry = groups.ObjectValue(i);
        RoadKitDefinition::Group group;
        group.spacing = Number(entry, "spacing", 0.f);
        const auto& members = entry["items"];
        for (size_t k = 0; k < members.ObjectSize(); ++k)
            if ((kit->items.count(members.ObjectKey(k)) || kit->scenes.count(members.ObjectKey(k))) &&
                members.ObjectValue(k).IsNumber() && members.ObjectValue(k).AsFloat() > 0.f)
                group.items.emplace_back(members.ObjectKey(k), members.ObjectValue(k).AsFloat());
        if (!group.items.empty()) kit->groups[groups.ObjectKey(i)] = std::move(group);
    }
    const auto& junctions = json["junctions"];
    for (size_t i = 0; i < junctions.ObjectSize(); ++i)
    {
        auto& rules = kit->junctions[junctions.ObjectKey(i)];
        const auto& list = junctions.ObjectValue(i);
        for (size_t k = 0; k < list.ArraySize(); ++k)
        {
            const auto& entry = list.ArrayAt(k);
            rules.push_back({Text(entry, "item"), Text(entry, "at", "approach") == "corner", Number(entry, "back", 1.f)});
        }
    }
    cache[path] = kit;
    if (error) error->clear();
    return kit;
}

RoadKit::RoadKit()
{
    SetTypeName(COMPONENT_TYPE_NAME(RoadKit));
    singlecomponent = true;
}

std::shared_ptr<const RoadKitDefinition> RoadKit::Kit() const { return LoadRoadKit(kitAsset); }

TerrainTrailSource* RoadKit::Source() const
{
    if (!Owner) return nullptr;
    for (auto* component : Owner->Components)
        if (auto* source = dynamic_cast<TerrainTrailSource*>(component)) return source;
    return nullptr;
}

std::vector<TerrainTrail::SidewalkSpan> RoadKit::SidewalkSpans() const
{
    std::vector<TerrainTrail::SidewalkSpan> spans;
    for (const auto& section : sections)
    {
        if (!(section.to > section.from)) continue;
        TerrainTrail::SidewalkSpan span;
        span.from = section.from;
        span.to = section.to;
        const float width = std::max(section.sidewalk, 0.f);
        if (section.side <= 0) span.left = width;
        if (section.side >= 0) span.right = width;
        spans.push_back(span);
    }
    return spans;
}

void RoadKit::MixSections(uint64_t& hash) const
{
    for (const auto& section : sections)
    {
        MixValue(hash, section.from);
        MixValue(hash, section.to);
        MixValue(hash, section.side);
        MixValue(hash, section.sidewalk);
    }
    MixValue(hash, sections.size());
    for (const auto& stretch : parking)
    {
        MixValue(hash, stretch.from);
        MixValue(hash, stretch.to);
        MixValue(hash, stretch.side);
        MixValue(hash, stretch.stall);
    }
    MixValue(hash, parking.size());
}

std::vector<TerrainRoadSurface::Stalls> RoadKit::ParkingStalls() const
{
    std::vector<TerrainRoadSurface::Stalls> stalls;
    for (const auto& stretch : parking)
    {
        if (stretch.to >= 0.f && !(stretch.to > stretch.from)) continue;
        stalls.push_back({std::max(stretch.from, 0.f), stretch.to, std::clamp(stretch.side, -1, 1),
            std::max(stretch.stall, 1.f)});
    }
    return stalls;
}

bool RoadKit::GetFrame(Frame& frame) const
{
    auto* source = Source();
    if (!source || !Owner) return false;
    frame.manager = source->GetTrailManager();
    if (!frame.manager) return false;
    frame.polyline = source->GetTrailPolyline();
    if (frame.polyline.size() < 2) return false;
    frame.distances.assign(frame.polyline.size(), 0.f);
    for (size_t i = 1; i < frame.polyline.size(); ++i)
        frame.distances[i] = frame.distances[i - 1] + glm::length(frame.polyline[i] - frame.polyline[i - 1]);
    frame.length = frame.distances.back();
    frame.managerToWorld = frame.manager->Owner ? frame.manager->Owner->transform.GetWorldMatrix() : glm::mat4(1.f);
    frame.managerToLocal = glm::inverse(Owner->transform.GetWorldMatrix()) * frame.managerToWorld;
    frame.network = frame.manager->GetTrails();
    frame.field = frame.manager->GetTerrainField();
    frame.trailIndex = frame.manager->GetTrailIndex(source->GetTrailKey());
    frame.trail = frame.network && frame.trailIndex >= 0 &&
        static_cast<size_t>(frame.trailIndex) < frame.network->Trails().size()
        ? &frame.network->Trails()[size_t(frame.trailIndex)] : nullptr;
    return true;
}

void RoadKit::PointAt(const Frame& frame, float along, glm::vec2& point, glm::vec2& direction)
{
    const auto& p = frame.polyline;
    along = std::clamp(along, 0.f, frame.length);
    size_t i = 1;
    while (i + 1 < p.size() && frame.distances[i] < along) ++i;
    const float span = std::max(frame.distances[i] - frame.distances[i - 1], 1e-6f);
    const float t = std::clamp((along - frame.distances[i - 1]) / span, 0.f, 1.f);
    point = glm::mix(p[i - 1], p[i], t);
    const glm::vec2 d = p[i] - p[i - 1];
    direction = glm::length(d) > 1e-6f ? glm::normalize(d) : glm::vec2(0.f, 1.f);
}

float RoadKit::NearestAlong(const Frame& frame, glm::vec2 position)
{
    float best = 1e30f, along = 0.f;
    for (size_t i = 1; i < frame.polyline.size(); ++i)
    {
        const glm::vec2 a = frame.polyline[i - 1], b = frame.polyline[i], ab = b - a;
        const float t = std::clamp(glm::dot(position - a, ab) / std::max(glm::dot(ab, ab), 1e-12f), 0.f, 1.f);
        const float d = glm::length(position - (a + ab * t));
        if (d < best) { best = d; along = frame.distances[i - 1] + t * glm::length(ab); }
    }
    return along;
}

std::vector<RoadKit::Placement> RoadKit::Layout() const
{
    Frame frame;
    if (!GetFrame(frame)) return {};
    return Layout(frame);
}

std::vector<RoadKit::Placement> RoadKit::Layout(const Frame& frame) const
{
    std::vector<Placement> out;
    const auto kit = Kit();
    if (!kit || !frame.manager) return out;
    const auto* trail = frame.trail;
    const auto field = frame.field;
    const float networkLength = trail && frame.network
        ? frame.network->TrailLengths()[size_t(frame.trailIndex)] : frame.length;
    // The roadbed's half-width and a side's sidewalk at a distance along.
    const auto halfWidthAt = [&](float along) {
        if (!trail) return 3.f;
        if (const auto* road = trail->road.get())
            return glm::mix(road->halfWidth0, road->halfWidth1,
                networkLength > 0.f ? std::clamp(along / networkLength, 0.f, 1.f) : 0.f);
        return trail->core;
    };
    const auto sidewalkAt = [&](float along, int side) {
        if (!trail || trail->sidewalkLayer < 0) return 0.f;
        float left = 0.f, right = 0.f;
        trail->SidewalksAt(along, left, right);
        return side > 0 ? right : left;
    };
    // A road with decks (bridges) or tunnels: the road's own height where the
    // point is on a deck or in a tunnel.
    const bool decked = trail && (!trail->decks.empty() || !trail->tunnels.empty()) &&
        trail->heights.size() == trail->points.size();
    // Metres along the road nearest a point, and the road's direction there.
    const auto alongOf = [&](glm::vec2 foot, glm::vec2& direction) {
        float best = std::numeric_limits<float>::max(), along = 0.f, arc = 0.f;
        for (size_t i = 1; i < trail->points.size(); ++i)
        {
            const glm::vec2 a = trail->points[i - 1], ab = trail->points[i] - a;
            const float length = glm::length(ab);
            const float t = length > 0.f ? std::clamp(glm::dot(foot - a, ab) / (length * length), 0.f, 1.f) : 0.f;
            const float distance = glm::length(foot - (a + ab * t));
            if (distance < best)
            {
                best = distance;
                along = arc + t * length;
                direction = length > 0.f ? ab / length : glm::vec2(1.f, 0.f);
            }
            arc += length;
        }
        return along;
    };
    const auto deckAt = [&](glm::vec2 foot, float& height) {
        glm::vec2 direction;
        const float along = alongOf(foot, direction);
        if (!trail->OffGround(along)) return false;
        height = trail->HeightAt(along);
        return std::isfinite(height);
    };
    // A vehicle on a deck's grade pitches with it (poles and lights stay upright).
    const auto pitchOnDeck = [&](glm::mat4& placed) {
        const glm::vec2 foot(placed[3].x, placed[3].z);
        glm::vec2 direction;
        const float along = alongOf(foot, direction);
        if (!trail->OffGround(along)) return;
        const float grade = .5f * (trail->HeightAt(along + 1.f) - trail->HeightAt(along - 1.f));
        if (!std::isfinite(grade) || std::abs(grade) < 1.e-4f) return;
        const glm::vec3 position(placed[3]);
        const glm::vec3 axis = glm::cross(glm::vec3(direction.x, 0.f, direction.y), glm::vec3(0.f, 1.f, 0.f));
        placed = glm::translate(glm::mat4(1.f), position) * glm::rotate(glm::mat4(1.f), std::atan(grade), axis) *
            glm::translate(glm::mat4(1.f), -position) * placed;
    };
    // The street surface under a point (manager space).
    const auto heightAt = [&](glm::vec2 foot) {
        float height = 0.f;
        if (decked && deckAt(foot, height)) return height;
        if (field)
        {
            // The street surface lies near the seed ground: march down from
            // just above it, not from the top of every volume edit on the
            // line (a building's reaches tens of metres up, at .25 m steps
            // over all its cell's edits: ~1.5 ms a placement in Manhattan).
            // Nothing found there (raised ground): the whole line.
            float from = std::numeric_limits<float>::infinity();
            const auto& layout = field->Layout();
            const auto cell = field->CellAt(foot.x, foot.y);
            if (const auto seed = field->SeedHeights(cell))
            {
                float ground = 0.f;
                if (SampleTerrainSurface(*seed, layout.cellsX, layout.cellsY, layout.cellWidth, layout.cellDepth,
                        foot.x - cell.first * layout.SpanX(), foot.y - cell.second * layout.SpanZ(), ground))
                    from = ground + SurfaceSearchAbove;
            }
            auto surface = field->SurfaceAt(foot.x, foot.y, from);
            if (!surface && std::isfinite(from)) surface = field->SurfaceAt(foot.x, foot.y);
            if (surface) height = surface->height;
        }
        return height;
    };
    // Vehicles' footprints laid out so far: later slots keep clear of them.
    FootprintGrid taken;
    constexpr float TouchMargin = .05f;   // boxes this far into each other still stand (a crash's members)
    // An item, or a scene's members, about a foot on the ground: +x along `heading`, +z to
    // its left (toward the road from a right-hand curb), turned `yaw` degrees. test: nothing
    // stands when a member's footprint overlaps one laid out before (false returned).
    const auto stand = [&](const std::string& name, glm::vec2 foot, glm::vec2 heading, float yaw, float along,
                           int side, int kind, int index, bool test) {
        struct Member
        {
            const std::string* name;
            const RoadKitDefinition::Item* item;
            const RoadKitDefinition::SceneMember* scene;
        };
        Member members[1];
        std::vector<Member> list;
        if (const auto found = kit->items.find(name); found != kit->items.end())
            members[0] = {&found->first, &found->second, nullptr};
        else if (const auto scene = kit->scenes.find(name); scene != kit->scenes.end())
        {
            for (const auto& member : scene->second.members)
                if (const auto item = kit->items.find(member.item); item != kit->items.end())
                    list.push_back({&item->first, &item->second, &member});
            if (list.empty()) return false;
        }
        else return false;
        const Member* begin = list.empty() ? members : list.data();
        const Member* end = list.empty() ? members + 1 : list.data() + list.size();
        const glm::vec3 x3(heading.x, 0.f, heading.y), z3(-heading.y, 0.f, heading.x);
        glm::mat4 basis(1.f);
        basis[0] = glm::vec4(x3, 0.f);
        basis[2] = glm::vec4(z3, 0.f);
        basis[3] = glm::vec4(foot.x, 0.f, foot.y, 1.f);
        struct Stood { std::string name; glm::mat4 manager; };
        std::vector<Stood> stood;
        std::vector<Footprint> footprints;
        // In this road's own tunnel only traffic stands (no street lights, signs or
        // hydrants down in the tube or its cut).
        const bool inOwnTunnel = trail && !trail->tunnels.empty() && trail->InTunnel(along);
        for (const Member* member = begin; member != end; ++member)
        {
            const auto& item = *member->item;
            if (inOwnTunnel && !item.HasBounds()) continue;
            glm::mat4 manager;
            if (!member->scene)
                manager = glm::rotate(basis, glm::radians(item.yaw + yaw), glm::vec3(0.f, 1.f, 0.f));
            else
            {
                const auto& placed = *member->scene;
                manager = glm::rotate(basis, glm::radians(yaw), glm::vec3(0.f, 1.f, 0.f));
                manager = glm::translate(manager, glm::vec3(placed.position.x, 0.f, placed.position.y));
                manager = glm::rotate(manager, glm::radians(item.yaw + placed.yaw), glm::vec3(0.f, 1.f, 0.f));
                if (placed.roll != 0.f || placed.pitch != 0.f || std::isfinite(placed.lift))
                {
                    glm::mat4 tilt = glm::rotate(glm::mat4(1.f), glm::radians(placed.roll), glm::vec3(0.f, 0.f, 1.f));
                    tilt = glm::rotate(tilt, glm::radians(placed.pitch), glm::vec3(1.f, 0.f, 0.f));
                    float lift = std::isfinite(placed.lift) ? placed.lift : 0.f;
                    if (!std::isfinite(placed.lift) && item.HasBounds())
                    {
                        // Rest the tilted box on the ground (on its roof, on its side).
                        float lowest = std::numeric_limits<float>::max();
                        for (int corner = 0; corner < 8; ++corner)
                        {
                            const glm::vec3 local = item.boundsCentre + item.boundsSize * .5f *
                                glm::vec3(corner & 1 ? 1.f : -1.f, corner & 2 ? 1.f : -1.f, corner & 4 ? 1.f : -1.f);
                            lowest = std::min(lowest, (tilt * glm::vec4(local, 1.f)).y);
                        }
                        lift = -lowest;
                    }
                    manager = glm::translate(manager, glm::vec3(0.f, lift, 0.f)) * tilt;
                }
            }
            manager[3].y += heightAt(glm::vec2(manager[3].x, manager[3].z));
            if (decked && item.HasBounds()) pitchOnDeck(manager);
            if (item.HasBounds())
            {
                const Footprint footprint = FootprintOf(manager, item.boundsCentre, item.boundsSize, TouchMargin);
                if (test && taken.Overlaps(footprint)) return false;
                footprints.push_back(footprint);
            }
            stood.push_back({*member->name, manager});
        }
        if (stood.empty()) return false;
        for (const auto& footprint : footprints) taken.Add(footprint);
        for (auto& member : stood)
        {
            Placement placement;
            placement.item = std::move(member.name);
            placement.along = along;
            placement.side = side;
            placement.local = frame.managerToLocal * member.manager;
            placement.manager = glm::vec3(member.manager[3]);
            placement.kind = kind;
            placement.index = index;
            out.push_back(std::move(placement));
        }
        return true;
    };
    // Where an item or scene stands across the road (its anchor and offset).
    const auto anchorOf = [&](const std::string& name, RoadKitDefinition::Anchor& anchor, float& offset) {
        if (const auto found = kit->items.find(name); found != kit->items.end())
        {
            anchor = found->second.anchor;
            offset = found->second.offset;
            return true;
        }
        if (const auto scene = kit->scenes.find(name); scene != kit->scenes.end())
        {
            anchor = scene->second.anchor;
            offset = scene->second.offset;
            return true;
        }
        return false;
    };
    const auto place = [&](const std::string& name, float along, int side, float offset, float yaw, int kind,
                           int index, float across = 0.f, bool test = false) {
        using Anchor = RoadKitDefinition::Anchor;
        Anchor anchor = Anchor::Curb;
        float own = 0.f;
        if (!anchorOf(name, anchor, own)) return false;
        side = side < 0 ? -1 : 1;
        along = std::clamp(along, 0.f, frame.length);
        glm::vec2 centre, direction;
        PointAt(frame, along, centre, direction);
        const glm::vec2 right(direction.y, -direction.x);   // TerrainTrails.cpp Across
        const float half = halfWidthAt(along), walk = sidewalkAt(along, side);
        const float off = offset >= 0.f ? offset : own;
        float lateral = half + off;
        if (anchor == Anchor::Building && walk > 0.f) lateral = half + std::max(walk - off, 0.f);
        else if (anchor == Anchor::Centre) lateral = off;
        else if (anchor == Anchor::Parking)
        {
            // The parking lane's middle; a road without one on this side: its curb lane's.
            float lane = 0.f;
            if (const auto* road = trail ? trail->road.get() : nullptr)
            {
                const glm::vec2 widths = glm::mix(road->parking0, road->parking1,
                    networkLength > 0.f ? std::clamp(along / networkLength, 0.f, 1.f) : 0.f);
                lane = side > 0 ? widths.y : widths.x;
            }
            if (lane <= 0.f) lane = std::min(2.4f, half);
            lateral = std::max(half - lane * .5f - off, 0.f);
        }
        lateral += across;
        // +z toward the road, +x along it on the right-hand side (turned half round on the left).
        const glm::vec2 foot = centre + right * (float(side) * lateral);
        return stand(name, foot, direction * float(side), yaw, along, side, kind, index, test);
    };
    // The road's junctions: stations along it, each kept clear of rows.
    struct Junction { float s, clear; uint32_t sides; };
    std::vector<Junction> junctionList;
    if (trail && frame.network)
    {
        const float crosswalk = trail->road ? trail->road->crosswalkOffset + trail->road->crosswalkDepth : 0.f;
        const auto [first, last] = frame.network->StationRange(uint32_t(frame.trailIndex));
        for (size_t k = first; k < last; ++k)
        {
            const auto& station = frame.network->Stations()[k];
            junctionList.push_back({station.s, station.clear + crosswalk, station.sides});
        }
    }
    // Single items first: rows keep clear of them.
    for (size_t i = 0; i < items.size(); ++i)
        place(items[i].item, items[i].along, items[i].side, items[i].offset, items[i].yaw, 0, int(i));
    for (size_t i = 0; i < rows.size(); ++i)
    {
        const auto& row = rows[i];
        const auto group = kit->groups.find(row.item);
        const RoadKitDefinition::Group* members = group != kit->groups.end() ? &group->second : nullptr;
        const std::string& first = members ? members->items.front().first : row.item;
        float own = 0.f;
        if (const auto item = kit->items.find(first); item != kit->items.end()) own = item->second.spacing;
        else if (const auto scene = kit->scenes.find(first); scene != kit->scenes.end()) own = scene->second.spacing;
        else continue;
        if (members && members->spacing > 0.f) own = members->spacing;
        const float spacing = std::max(row.spacing > 0.f ? row.spacing : own, 1.f);
        const float to = row.to < 0.f ? frame.length : std::min(row.to, frame.length);
        float total = 0.f;
        if (members) for (const auto& member : members->items) total += member.second;
        // A slot's random numbers (0..1): the road (its first point), the row, the slot and the side.
        const auto random = [&](int slot, int side, int which) {
            uint64_t hash = 1469598103934665603ull;
            MixValue(hash, frame.polyline.front());
            MixValue(hash, i);
            MixValue(hash, slot);
            MixValue(hash, side);
            MixValue(hash, which);
            hash ^= hash >> 29; hash *= 0xbf58476d1ce4e5b9ull; hash ^= hash >> 32;
            return float(hash & 0xffffffull) / float(0x1000000);
        };
        int slot = 0;
        for (float s = std::max(row.from, 0.f) + spacing * .5f; s <= to; s += spacing, ++slot)
            for (const int side : {-1, 1})
            {
                if (row.side != 0 && row.side != side) continue;
                if (row.chance < 1.f && random(slot, side, 0) >= row.chance) continue;
                const float at = s + (random(slot, side, 1) * 2.f - 1.f) * row.jitter;
                const bool inJunction = std::any_of(junctionList.begin(), junctionList.end(),
                    [&](const Junction& j) { return std::abs(at - j.s) < j.clear + 2.f; });
                if (inJunction || at < 0.f || at > frame.length) continue;
                const std::string* name = &row.item;
                if (members)
                {
                    float pick = random(slot, side, 2) * total;
                    name = &members->items.back().first;
                    for (const auto& member : members->items)
                        if ((pick -= member.second) < 0.f) { name = &member.first; break; }
                }
                // Overlapping a vehicle laid out before: once more straight in its lane, then none.
                if (!place(*name, at, side, row.offset, row.yaw + (random(slot, side, 3) * 2.f - 1.f) * row.yawJitter, 1,
                        int(i), (random(slot, side, 4) * 2.f - 1.f) * row.across, true) &&
                    (row.across > 0.f || row.yawJitter > 0.f))
                    place(*name, at, side, row.offset, row.yaw, 1, int(i), 0.f, true);
            }
    }
    LayOutJunctionFill(frame, *kit, [&](const std::string& name, glm::vec2 foot, glm::vec2 heading, float along,
                                        int index) { return stand(name, foot, heading, 0.f, along, 1, 3, index, true); });
    if (const auto rules = kit->junctions.find(junctions); !junctions.empty() && rules != kit->junctions.end())
        for (const auto& junction : junctionList)
            for (const auto& rule : rules->second)
            {
                const float before = junction.s - junction.clear - rule.back;
                const float after = junction.s + junction.clear + rule.back;
                // Before the junction traffic comes in on the right; after it, on the left.
                if ((junction.sides & 1u) && before > 0.f)
                    for (const int side : {1, -1})
                        if (rule.corner || side == 1) place(rule.item, before, side, -1.f, 0.f, 2, -1);
                if ((junction.sides & 2u) && after < frame.length)
                    for (const int side : {-1, 1})
                        if (rule.corner || side == -1) place(rule.item, after, side, -1.f, 0.f, 2, -1);
            }
    // Nothing of this road stands over another road's open cut (RoadTunnels cuts its
    // ground out to the walls' outer faces, so an item there would float); its own
    // items on a deck over one stay.
    if (frame.network && !out.empty())
    {
        struct Piece { glm::vec2 a, b; float reach; };
        std::vector<Piece> pieces;
        const auto& trails = frame.network->Trails();
        const auto& lengths = frame.network->TrailLengths();
        for (size_t index = 0; index < trails.size(); ++index)
        {
            const auto& other = trails[index];
            if (int(index) == frame.trailIndex || other.tunnels.empty() || !other.road) continue;
            // Road, catwalk or curb and the wall (RoadTunnels' defaults), and a margin.
            const float reach = std::max(other.road->halfWidth0, other.road->halfWidth1) + 2.f;
            for (const auto& span : other.tunnels)
            {
                // The open parts: the stretch less its roofs.
                std::vector<std::pair<float, float>> open;
                float cursor = span.from;
                for (const auto& roof : RoadTunnels::RoofsOf(other, span, lengths[index]))
                {
                    if (roof.from > cursor) open.push_back({cursor, roof.from});
                    cursor = std::max(cursor, roof.to);
                }
                if (span.to > cursor) open.push_back({cursor, span.to});
                for (const auto& [from, to] : open)
                {
                    float arc = 0.f;
                    for (size_t i = 1; i < other.points.size(); ++i)
                    {
                        const float length = glm::length(other.points[i] - other.points[i - 1]);
                        const float a = std::max(from, arc), b = std::min(to, arc + length);
                        if (b > a && length > 0.f)
                            pieces.push_back({glm::mix(other.points[i - 1], other.points[i], (a - arc) / length),
                                glm::mix(other.points[i - 1], other.points[i], (b - arc) / length), reach});
                        arc += length;
                    }
                }
            }
        }
        if (!pieces.empty())
            out.erase(std::remove_if(out.begin(), out.end(), [&](const Placement& placement) {
                if (trail && trail->OnDeck(placement.along)) return false;
                const glm::vec2 p(placement.manager.x, placement.manager.z);
                for (const auto& piece : pieces)
                {
                    const glm::vec2 d = piece.b - piece.a;
                    const float t = std::clamp(glm::dot(p - piece.a, d) / std::max(glm::dot(d, d), 1.e-6f), 0.f, 1.f);
                    if (glm::length(p - (piece.a + d * t)) < piece.reach) return true;
                }
                return false; }), out.end());
    }
    return out;
}

void RoadKit::LayOutJunctionFill(const Frame& frame, const RoadKitDefinition& kit,
    const std::function<bool(const std::string&, glm::vec2, glm::vec2, float, int)>& stand) const
{
    const auto& fill = junctionFill;
    const auto* trail = frame.trail;
    if (!(fill.chance > 0.f) || !trail || !frame.network || frame.trailIndex < 0) return;
    // A name drawn from a group by weight, or the name itself (an item or scene); "" none.
    const auto draw = [&](const std::string& from, float random) -> const std::string* {
        if (from.empty()) return nullptr;
        if (const auto group = kit.groups.find(from); group != kit.groups.end())
        {
            float total = 0.f;
            for (const auto& member : group->second.items) total += member.second;
            float pick = random * total;
            for (const auto& member : group->second.items)
                if ((pick -= member.second) < 0.f) return &member.first;
            return &group->second.items.back().first;
        }
        return kit.items.count(from) || kit.scenes.count(from) ? &from : nullptr;
    };
    const bool vehicles = draw(fill.vehicles, 0.f) != nullptr, scenes = draw(fill.scenes, 0.f) != nullptr;
    if (!vehicles && !scenes) return;
    const auto& network = *frame.network;
    const auto index = JunctionIndex::For(frame.network);
    const uint32_t own = uint32_t(frame.trailIndex);
    const float networkLength = network.TrailLengths()[own];
    const auto halfOf = [](const TerrainTrail& road, float fraction) {
        return road.road ? glm::mix(road.road->halfWidth0, road.road->halfWidth1, fraction) : road.core;
    };
    const auto turn = [](glm::vec2 v, float degrees) {
        const float c = std::cos(glm::radians(degrees)), s = std::sin(glm::radians(degrees));
        return glm::vec2(v.x * c - v.y * s, v.x * s + v.y * c);
    };
    const auto [first, last] = network.StationRange(own);
    for (size_t k = first; k < last; ++k)
    {
        const auto& station = network.Stations()[k];
        // A junction's random numbers: where it is, so whichever road fills it lays it out alike.
        glm::vec2 p, d;
        PointAt(frame, station.s, p, d);
        const glm::ivec2 cell(glm::floor(p / 4.f));
        int counter = 0;
        const auto random = [&](int which) {
            uint64_t hash = 1469598103934665603ull;
            MixValue(hash, cell);
            MixValue(hash, which);
            hash ^= hash >> 29; hash *= 0xbf58476d1ce4e5b9ull; hash ^= hash >> 32;
            return float(hash & 0xffffffull) / float(0x1000000);
        };
        const auto next = [&] { return random(100 + counter++); };
        if (random(0) >= fill.chance) continue;
        // One road fills a junction: the lowest trail index of those meeting there. The
        // most crossing of the others is the cross road.
        bool owner = true;
        const JunctionPoint* cross = nullptr;
        float sharpest = .25f;
        index->Near(p, std::max(6.f, std::min(station.clear, 20.f)), [&](const JunctionPoint& other) {
            if (other.trail == own) return;
            if (other.trail < own) owner = false;
            const float sine = std::abs(d.x * other.direction.y - d.y * other.direction.x);
            if (sine > sharpest) { sharpest = sine; cross = &other; }
        });
        if (!owner) continue;
        const float fraction = networkLength > 0.f ? std::clamp(station.s / networkLength, 0.f, 1.f) : 0.f;
        const float half = halfOf(*trail, fraction);
        const float reach = std::max(station.clear, 3.f);   // the cross road's half-width along this road
        const glm::vec2 right(d.y, -d.x);
        // The cross road through the junction: its point, direction and lanes.
        glm::vec2 q = p, cd = right;
        const TerrainTrail* crossTrail = nullptr;
        float crossFraction = 0.f;
        if (cross)
        {
            q = cross->point;
            cd = cross->direction;
            crossTrail = &network.Trails()[cross->trail];
            const float length = network.TrailLengths()[cross->trail];
            crossFraction = length > 0.f ? std::clamp(cross->s / length, 0.f, 1.f) : 0.f;
        }
        const glm::vec2 crossRight(cd.y, -cd.x);
        const float crossHalf = crossTrail ? halfOf(*crossTrail, crossFraction) : reach;
        // Queues reach through the crosswalks (gridlock spills over them), short of where
        // the roads' rows begin (clear + crosswalk + 2 m from the junction; the cross road's
        // rows belong to its own kit, which this one cannot test against).
        const auto crosswalkOf = [](const TerrainTrail* road) {
            return road && road->road ? road->road->crosswalkOffset + road->road->crosswalkDepth : 0.f;
        };
        const float ownRange = reach + crosswalkOf(trail) + 1.f;
        const float crossRange = half + crosswalkOf(crossTrail) - 1.f;
        const auto ownLanes = LanesOf(trail->road.get(), fraction, half);
        const auto crossLanes = LanesOf(crossTrail ? crossTrail->road.get() : nullptr, crossFraction, crossHalf);
        // Queued vehicles along a road's lanes through the junction: a slot every 6.5 m
        // within `range` of its point. sense: +1 or -1 only lanes running that way (+1
        // along the road), 0 all; evacuate: every lane faces `sense`.
        struct Slot { glm::vec2 foot, heading; };
        const auto column = [&](std::vector<Slot>& slots, const std::vector<std::pair<float, bool>>& lanes,
                                glm::vec2 origin, glm::vec2 along, glm::vec2 across, float range, int sense,
                                bool evacuate) {
            for (const auto& [offset, forward] : lanes)
            {
                const int runs = forward ? 1 : -1;
                if (sense != 0 && !evacuate && runs != sense) continue;
                const glm::vec2 heading = along * float(evacuate ? sense : runs);
                for (float a = -range + 2.6f + next() * 1.5f; a <= range - 2.4f; a += 6.5f)
                    if (next() < fill.density)
                        slots.push_back({origin + along * (a + (next() - .5f) * .6f) + across * (offset + (next() - .5f) * .5f),
                            turn(heading, (next() - .5f) * 14.f)});
            }
        };
        float weights[4] = {vehicles ? fill.lockup : 0.f, vehicles ? fill.column : 0.f, vehicles ? fill.stalled : 0.f,
                            scenes ? fill.scene : 0.f};
        float total = 0.f;
        for (const float weight : weights) total += std::max(weight, 0.f);
        if (!(total > 0.f)) continue;
        float pick = random(1) * total;
        int kind = 3;
        for (int i = 0; i < 4; ++i)
            if ((pick -= std::max(weights[i], 0.f)) < 0.f) { kind = i; break; }
        const auto vehicle = [&]() { return draw(fill.vehicles, next()); };
        // A heading along one of the roads, either way.
        const auto anyHeading = [&]() {
            const float r = next();
            return r < .25f ? d : r < .5f ? -d : r < .75f ? cd : -cd;
        };
        const int at = int(k);
        if (kind == 0 || kind == 1)
        {
            std::vector<Slot> slots;
            if (kind == 0)
            {
                // Lockup: both roads' lanes queued into the box, each blocking the other.
                column(slots, ownLanes, p, d, right, ownRange, 0, false);
                column(slots, crossLanes, q, cd, crossRight, crossRange, 0, false);
                // In random order, so neither road's queue wins every slot.
                std::vector<std::pair<float, Slot>> order;
                for (const auto& slot : slots) order.push_back({next(), slot});
                std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
                slots.clear();
                for (const auto& entry : order) slots.push_back(entry.second);
                // A car or two caught mid-turn.
                const int turning = int(next() * 3.f);
                for (int t = 0; t < turning; ++t)
                {
                    const glm::vec2 foot = p + d * ((next() * 2.f - 1.f) * reach * .5f) +
                        right * ((next() * 2.f - 1.f) * half * .5f);
                    slots.insert(slots.begin(), Slot{foot, turn(anyHeading(), (next() < .5f ? -1.f : 1.f) * (30.f + next() * 30.f))});
                }
            }
            else
            {
                // Column: one road's traffic running through, one way or the other;
                // now and then every lane fleeing the same way.
                const bool along = !cross || next() < .5f;
                const int sense = next() < .5f ? 1 : -1;
                const bool evacuate = next() < .35f;
                if (along) column(slots, ownLanes, p, d, right, ownRange, sense, evacuate);
                else column(slots, crossLanes, q, cd, crossRight, crossRange, sense, evacuate);
            }
            for (const auto& slot : slots)
                if (const auto* name = vehicle()) stand(*name, slot.foot, slot.heading, station.s, at);
        }
        else if (kind == 2)
        {
            // Stalled: a car or two left mid-junction, turned part way.
            const int count = 1 + (next() < .4f);
            for (int c = 0; c < count; ++c)
            {
                const glm::vec2 foot = p + d * ((next() * 2.f - 1.f) * reach * .6f) +
                    right * ((next() * 2.f - 1.f) * half * .6f);
                if (const auto* name = vehicle())
                    stand(*name, foot, turn(anyHeading(), (next() * 2.f - 1.f) * 60.f), station.s, at);
            }
        }
        else
            // A scene (a crash) near the middle, along one of the roads give or take; one that
            // does not fit (a bus crash beside parked cars) makes way for another draw.
            for (int attempt = 0; attempt < 4; ++attempt)
                if (const auto* name = draw(fill.scenes, next()))
                {
                    const glm::vec2 foot = p + d * ((next() * 2.f - 1.f) * std::min(reach * .3f, 2.f)) +
                        right * ((next() * 2.f - 1.f) * std::min(half * .3f, 2.f));
                    if (stand(*name, foot, turn(anyHeading(), (next() * 2.f - 1.f) * 25.f), station.s, at)) break;
                }
    }
}

namespace
{
// The terrain field's revision under a road (its polyline, widened past the
// widest roadbed and sidewalk a kit places on): cells streaming in elsewhere
// leave its furniture's heights alone.
uint64_t FieldRevisionUnder(const TerrainManager& manager, const std::vector<glm::vec2>& polyline)
{
    if (polyline.empty()) return manager.GetTerrainFieldRevision();
    glm::vec2 low = polyline.front(), high = polyline.front();
    for (const auto& point : polyline) low = glm::min(low, point), high = glm::max(high, point);
    constexpr float Reach = 50.f;
    return manager.GetTerrainFieldRevision(low - glm::vec2(Reach), high + glm::vec2(Reach));
}

std::atomic<uint64_t>& KitChanges()
{
    static std::atomic<uint64_t> changes{1};
    return changes;
}
}

uint64_t RoadKit::ChangeSerial() { return KitChanges().load(std::memory_order_relaxed); }

void RoadKit::Enabled() { ++KitChanges(); }

void RoadKit::Changed()
{
    ++KitChanges();
    ++m_revision;
    MarkConfigurationDirty();
    // The sections are the road's sidewalks: its trail publishes again.
    if (auto* source = Source()) source->RepublishTrail();
}

namespace
{
double Seconds()
{
    using Clock = std::chrono::steady_clock;
    static const auto start = Clock::now();
    return std::chrono::duration<double>(Clock::now() - start).count();
}
}

// Shared prefab parts: while playing, and in Edit mode unless the scene keeps per-kit
// objects there (SceneSettings::editorSharedRoadKits).
bool RoadKit::SharedParts() const
{
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    return SharedPrefabParts::Enabled() && scene && (scene->HasStarted() || scene->settings.editorSharedRoadKits);
}

uint64_t RoadKit::QuickSignature(IGraphicsProvider* provider) const
{
    auto* source = Source();
    auto* manager = source ? source->GetTrailManager() : nullptr;
    uint64_t signature = 1469598103934665603ull;
    MixValue(signature, m_revision);
    MixValue(signature, Kit().get());
    MixValue(signature, manager);
    if (manager)
    {
        MixValue(signature, manager->GetTrails()->Signature());
        MixValue(signature, FieldRevisionUnder(*manager, source->GetTrailPolyline()));
        MixValue(signature, manager->Owner ? manager->Owner->transform.GetWorldMatrix() : glm::mat4(1.f));
    }
    MixValue(signature, Owner ? Owner->transform.GetWorldMatrix() : glm::mat4(1.f));
    MixValue(signature, Owner && Owner->IsEnabledInHierarchy());
    MixValue(signature, SharedParts());
    MixValue(signature, provider);
    return signature;
}

uint64_t RoadKit::ContentSignature(const Frame& frame) const
{
    uint64_t hash = 1469598103934665603ull;
    MixValue(hash, m_revision);
    MixValue(hash, Kit().get());
    MixValue(hash, frame.managerToLocal);
    if (!frame.polyline.empty()) Mix(hash, frame.polyline.data(), frame.polyline.size() * sizeof(glm::vec2));
    MixValue(hash, frame.manager ? FieldRevisionUnder(*frame.manager, frame.polyline) : 0ull);
    if (const auto* trail = frame.trail)
    {
        MixValue(hash, trail->core);
        MixValue(hash, trail->sidewalkLeft);
        MixValue(hash, trail->sidewalkRight);
        MixValue(hash, trail->sidewalkLayer);
        for (const auto& span : trail->sidewalkSpans) MixValue(hash, span);
        // Decks: the kit stands on them.
        for (const auto& deck : trail->decks) MixValue(hash, deck);
        for (const auto& tunnel : trail->tunnels) MixValue(hash, tunnel);
        for (const float height : trail->heights) MixValue(hash, height);
        if (const auto* road = trail->road.get())
        {
            MixValue(hash, road->halfWidth0);
            MixValue(hash, road->halfWidth1);
            MixValue(hash, road->crosswalkOffset);
            MixValue(hash, road->crosswalkDepth);
        }
        // Its own junctions only: other roads' changes elsewhere leave it.
        const auto [first, last] = frame.network->StationRange(uint32_t(frame.trailIndex));
        for (size_t k = first; k < last; ++k)
        {
            const auto& station = frame.network->Stations()[k];
            MixValue(hash, station.s);
            MixValue(hash, station.clear);
            MixValue(hash, station.sides);
        }
        // A junction fill depends on the roads meeting its junctions (which one fills it,
        // the cross road's lanes): their indices and positions there.
        if (junctionFill.chance > 0.f && frame.trailIndex >= 0)
        {
            MixValue(hash, frame.trailIndex);
            const auto index = JunctionIndex::For(frame.network);
            for (size_t k = first; k < last; ++k)
            {
                glm::vec2 point, direction;
                PointAt(frame, frame.network->Stations()[k].s, point, direction);
                index->Near(point, 20.f, [&](const JunctionPoint& other) {
                    MixValue(hash, other.trail);
                    MixValue(hash, other.point);
                    MixValue(hash, other.direction);
                    const auto& road = frame.network->Trails()[other.trail].road;
                    if (road)
                    {
                        MixValue(hash, road->halfWidth0);
                        MixValue(hash, road->halfWidth1);
                        MixValue(hash, road->forward0);
                        MixValue(hash, road->backward0);
                        MixValue(hash, road->forward1);
                        MixValue(hash, road->backward1);
                    }
                });
            }
        }
    }
    MixValue(hash, SharedParts());
    return hash;
}

bool RoadKit::Pending(IGraphicsProvider* provider, bool* waiting)
{
    if (waiting) *waiting = false;
    if (!Owner || !Owner->GetScene() || !provider) return false;
    if (Owner->GetScene()->IsIncrementalRestoreActive()) return false;
    const uint64_t quick = QuickSignature(provider);
    if (quick == m_checked && !m_draws.Missing(*Owner)) return false;
    // Wait for the network to settle after a change.
    auto* source = Source();
    auto* manager = source ? source->GetTrailManager() : nullptr;
    const uint64_t network = manager ? manager->GetTrails()->Signature() : 0;
    const double now = Seconds();
    if (network != m_seenNetwork)
    {
        m_seenNetwork = network;
        m_networkChangedAt = now;
    }
    const bool settled = now - m_networkChangedAt >= SettleSeconds;
    if (waiting) *waiting = !settled;
    return settled;
}

void RoadKit::PrepareGeometry(IGraphicsProvider* provider)
{
    auto build = BeginBuild(provider);
    if (build.needed) LayOut(build);
    FinishBuild(provider, build);
}

RoadKit::Build RoadKit::BeginBuild(IGraphicsProvider* provider)
{
    Build build;
    if (!Owner || !Owner->GetScene() || !provider) return build;
    if (Owner->GetScene()->IsIncrementalRestoreActive()) return build;   // the editor restoring: wait for all roads
    m_checked = QuickSignature(provider);
    auto* source = Source();
    auto* manager = source ? source->GetTrailManager() : nullptr;
    if (!Owner->IsEnabledInHierarchy() || !manager || !GetFrame(build.frame))
    {
        build.clear = true;
        return build;
    }
    build.signature = ContentSignature(build.frame);
    build.needed = build.signature != m_built || m_draws.Missing(*Owner);
    return build;
}

void RoadKit::LayOut(Build& build) const
{
    try { build.placements = Layout(build.frame); }
    catch (const std::exception& failure) { build.error = failure.what(); }
    // TEMP-DIAG: ENGINE_DUMP_ROADKIT=file appends every placement: item, manager-space foot, local x axis.
    if (static const char* dump = std::getenv("ENGINE_DUMP_ROADKIT"); dump)
    {
        static std::mutex mutex;
        std::lock_guard<std::mutex> lock(mutex);
        if (std::FILE* file = std::fopen(dump, "ab"))
        {
            for (const auto& p : build.placements)
                std::fprintf(file, "%s|%.2f|%.2f|%.2f|%.3f|%.3f\n", p.item.c_str(), p.manager.x, p.manager.y, p.manager.z,
                    p.local[0].x, p.local[0].z);
            std::fclose(file);
        }
    }
}

void RoadKit::FinishBuild(IGraphicsProvider* provider, Build& build)
{
    if (!Owner || !Owner->GetScene() || !provider) return;
    if (build.clear)
    {
        if (m_draws.Count()) m_draws.Clear(Owner);
        m_built = 0;
        return;
    }
    if (!build.needed) return;
    auto* scene = Owner->GetScene();
    const bool shared = SharedParts();
    m_built = build.signature;
    try
    {
        const auto kit = Kit();
        if (!kit)
        {
            std::string error;
            LoadRoadKit(kitAsset, &error);
            m_error = error.empty() ? "no road kit" : error;
            m_draws.Clear(Owner);
            return;
        }
        if (!build.error.empty()) throw std::runtime_error(build.error);
        m_error.clear();
        const auto& placements = build.placements;
        m_placementCount = placements.size();
        std::map<std::string, std::vector<glm::mat4>> byItem;
        for (const auto& placement : placements) byItem[placement.item].push_back(placement.local);
        std::vector<InstancedPartDraws::Part> parts;
        for (const auto& [name, transforms] : byItem)
        {
            const auto& item = kit->items.at(name);
            const auto add = [&](const std::string& mesh, const std::string& material, int band, int bands,
                glm::vec2 distances) {
                // One block per kit per mesh: merged per cell (thousands of
                // roads would otherwise be thousands of blocks every pass walks).
                InstancedPartDraws::Part draw{mesh, material, bands > 1 ? band : -1, bands,
                    distances, &transforms, item.viewDistance, kit->mergeCell};
                draw.nearCell = kit->nearCell;
                draw.nearMargin = kit->nearMargin;
                draw.shadowDistance = item.shadowDistance;
                draw.shadowBand = bands > 1 && item.shadowLod >= 0 ? std::min(item.shadowLod, bands - 1) : -1;
                parts.push_back(std::move(draw));
            };
            if (!item.impostorMesh.empty())
            {
                // Three levels for the whole item: each part's LOD 0 and 1 (its
                // only mesh twice), then the impostor in place of every part.
                const glm::vec2 distances(std::min(item.lodDistances.x, item.impostorDistance), item.impostorDistance);
                for (const auto& part : item.parts)
                    for (int band = 0; band < 2; ++band)
                        add(part.levels[std::min(size_t(band), part.levels.size() - 1)], part.material, band, 3, distances);
                add(item.impostorMesh, item.impostorMaterial, 2, 3, distances);
                continue;
            }
            for (const auto& part : item.parts)
            {
                const int bands = static_cast<int>(part.levels.size());
                for (int band = 0; band < bands; ++band)
                    add(part.levels[size_t(band)], part.material, band, bands, item.lodDistances);
            }
        }
        m_draws.Build(*Owner, provider, parts, shared, "RoadKit");
    }
    catch (const std::exception& failure)
    {
        m_draws.Clear(Owner);
        m_error = failure.what();
    }
}

bool RoadKit::Anchor(glm::vec3& world) const
{
    auto* source = Source();
    auto* manager = source ? source->GetTrailManager() : nullptr;
    if (!manager) return false;
    const auto& polyline = source->GetTrailPolyline();
    if (polyline.empty()) return false;
    const glm::vec2 middle = polyline[polyline.size() / 2];
    const glm::mat4 toWorld = manager->Owner ? manager->Owner->transform.GetWorldMatrix() : glm::mat4(1.f);
    world = glm::vec3(toWorld * glm::vec4(middle.x, 0.f, middle.y, 1.f));
    return true;
}

void RoadKit::OnDestroy() { ++KitChanges(); m_draws.Clear(Owner); }

void RoadKit::Disabled()
{
    ++KitChanges();
    m_draws.Clear(Owner);
    m_built = 0;
}

JsonValue RoadKit::Serialize() const
{
    JsonValue out = Component::Serialize();
    out.Set("kit", JsonValue(kitAsset));
    if (!junctions.empty()) out.Set("junctions", JsonValue(junctions));
    if (junctionFill.chance > 0.f || !junctionFill.vehicles.empty() || !junctionFill.scenes.empty())
    {
        // Flat, so a scene file carries them as RoadKit attributes.
        out.Set("junctionVehicles", JsonValue(junctionFill.vehicles));
        out.Set("junctionScenes", JsonValue(junctionFill.scenes));
        out.Set("junctionChance", JsonValue(junctionFill.chance));
        out.Set("junctionLockup", JsonValue(junctionFill.lockup));
        out.Set("junctionColumn", JsonValue(junctionFill.column));
        out.Set("junctionStalled", JsonValue(junctionFill.stalled));
        out.Set("junctionScene", JsonValue(junctionFill.scene));
        out.Set("junctionDensity", JsonValue(junctionFill.density));
    }
    if (!sections.empty())
    {
        JsonValue list = JsonValue::MakeArray(sections.size());
        for (const auto& section : sections)
            list.Push(JsonValue::MakeObject().Set("from", JsonValue(section.from)).Set("to", JsonValue(section.to))
                .Set("side", JsonValue(section.side)).Set("sidewalk", JsonValue(section.sidewalk)));
        out.Set("sections", std::move(list));
    }
    if (!parking.empty())
    {
        JsonValue list = JsonValue::MakeArray(parking.size());
        for (const auto& stretch : parking)
            list.Push(JsonValue::MakeObject().Set("from", JsonValue(stretch.from)).Set("to", JsonValue(stretch.to))
                .Set("side", JsonValue(stretch.side)).Set("stall", JsonValue(stretch.stall)));
        out.Set("parking", std::move(list));
    }
    if (!rows.empty())
    {
        JsonValue list = JsonValue::MakeArray(rows.size());
        for (const auto& row : rows)
            list.Push(JsonValue::MakeObject().Set("item", JsonValue(row.item)).Set("from", JsonValue(row.from))
                .Set("to", JsonValue(row.to)).Set("side", JsonValue(row.side)).Set("spacing", JsonValue(row.spacing))
                .Set("offset", JsonValue(row.offset)).Set("chance", JsonValue(row.chance))
                .Set("jitter", JsonValue(row.jitter)).Set("across", JsonValue(row.across))
                .Set("yawJitter", JsonValue(row.yawJitter)).Set("yaw", JsonValue(row.yaw)));
        out.Set("rows", std::move(list));
    }
    if (!items.empty())
    {
        JsonValue list = JsonValue::MakeArray(items.size());
        for (const auto& item : items)
            list.Push(JsonValue::MakeObject().Set("item", JsonValue(item.item)).Set("along", JsonValue(item.along))
                .Set("side", JsonValue(item.side)).Set("offset", JsonValue(item.offset)).Set("yaw", JsonValue(item.yaw)));
        out.Set("items", std::move(list));
    }
    return out;
}

void RoadKit::Deserialize(const JsonValue& value)
{
    Component::Deserialize(value);
    if (value.Has("kit")) kitAsset = Text(value, "kit");
    junctions = Text(value, "junctions");
    junctionFill = {};
    junctionFill.vehicles = Text(value, "junctionVehicles");
    junctionFill.scenes = Text(value, "junctionScenes");
    junctionFill.chance = std::clamp(Number(value, "junctionChance", 0.f), 0.f, 1.f);
    junctionFill.lockup = std::max(Number(value, "junctionLockup", junctionFill.lockup), 0.f);
    junctionFill.column = std::max(Number(value, "junctionColumn", junctionFill.column), 0.f);
    junctionFill.stalled = std::max(Number(value, "junctionStalled", junctionFill.stalled), 0.f);
    junctionFill.scene = std::max(Number(value, "junctionScene", junctionFill.scene), 0.f);
    junctionFill.density = std::clamp(Number(value, "junctionDensity", junctionFill.density), 0.f, 1.f);
    sections.clear();
    const auto& sectionList = value["sections"];
    for (size_t i = 0; i < sectionList.ArraySize(); ++i)
    {
        const auto& entry = sectionList.ArrayAt(i);
        sections.push_back({Number(entry, "from", 0.f), Number(entry, "to", 0.f),
            entry["side"].IsNumber() ? entry["side"].AsInt() : 0, Number(entry, "sidewalk", 0.f)});
    }
    parking.clear();
    const auto& parkingList = value["parking"];
    for (size_t i = 0; i < parkingList.ArraySize(); ++i)
    {
        const auto& entry = parkingList.ArrayAt(i);
        parking.push_back({Number(entry, "from", 0.f), Number(entry, "to", -1.f),
            entry["side"].IsNumber() ? entry["side"].AsInt() : 0, Number(entry, "stall", 6.1f)});
    }
    rows.clear();
    const auto& rowList = value["rows"];
    for (size_t i = 0; i < rowList.ArraySize(); ++i)
    {
        const auto& entry = rowList.ArrayAt(i);
        rows.push_back({Text(entry, "item"), Number(entry, "from", 0.f), Number(entry, "to", -1.f),
            entry["side"].IsNumber() ? entry["side"].AsInt() : 0, Number(entry, "spacing", 0.f),
            Number(entry, "offset", -1.f), Number(entry, "chance", 1.f), Number(entry, "jitter", 0.f),
            Number(entry, "across", 0.f), Number(entry, "yawJitter", 0.f), Number(entry, "yaw", 0.f)});
    }
    items.clear();
    const auto& itemList = value["items"];
    for (size_t i = 0; i < itemList.ArraySize(); ++i)
    {
        const auto& entry = itemList.ArrayAt(i);
        items.push_back({Text(entry, "item"), Number(entry, "along", 0.f),
            entry["side"].IsNumber() ? entry["side"].AsInt() : 1, Number(entry, "offset", -1.f),
            Number(entry, "yaw", 0.f)});
    }
    ++m_revision;
    ++KitChanges();
    if (Owner)
        if (auto* source = Source()) source->RepublishTrail();
}

bool RoadKit::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    bool changed = Component::DrawProperties(ui);
    const auto kit = Kit();
    if (!kit)
    {
        ui.ColoredLabel(("Road kit: " + (m_error.empty() ? kitAsset : m_error)).c_str(),
            Engine::Core::InspectorColor{1.f, .45f, .4f, 1.f});
        return changed;
    }
    std::vector<std::string> itemNames;
    for (const auto& [name, item] : kit->items) itemNames.push_back(name);
    // Scenes stand wherever an item does; rows may also name a group.
    for (const auto& [name, scene] : kit->scenes) itemNames.push_back(name);
    std::vector<std::string> rowNames = itemNames;
    for (const auto& [name, group] : kit->groups) rowNames.push_back(name);
    const auto nameCombo = [&](const char* label, std::string& item, const std::vector<std::string>& names) {
        std::vector<const char*> labels;
        for (const auto& name : names) labels.push_back(name.c_str());
        int current = 0;
        for (size_t i = 0; i < names.size(); ++i) if (names[i] == item) current = int(i);
        if (!ui.Combo(label, &current, labels.data(), int(labels.size()))) return false;
        item = names[size_t(current)];
        return true;
    };
    const auto itemCombo = [&](const char* label, std::string& item) { return nameCombo(label, item, itemNames); };
    static const char* sideLabels[] = {"Left", "Both", "Right"};
    const auto sideCombo = [&](const char* label, int& side, bool allowBoth) {
        int current = side + 1;
        if (!allowBoth)
        {
            static const char* two[] = {"Left", "Right"};
            int pick = side < 0 ? 0 : 1;
            if (!ui.Combo(label, &pick, two, 2)) return false;
            side = pick == 0 ? -1 : 1;
            return true;
        }
        if (!ui.Combo(label, &current, sideLabels, 3)) return false;
        side = current - 1;
        return true;
    };
    // Junction rules.
    {
        std::vector<std::string> names{""};
        for (const auto& [name, rules] : kit->junctions) names.push_back(name);
        std::vector<const char*> labels;
        for (const auto& name : names) labels.push_back(name.empty() ? "None" : name.c_str());
        int current = 0;
        for (size_t i = 0; i < names.size(); ++i) if (names[i] == junctions) current = int(i);
        if (ui.Combo("Junctions", &current, labels.data(), int(labels.size())))
        {
            junctions = names[size_t(current)];
            changed = true;
        }
        ui.Tooltip("Items placed where the road meets a junction (traffic signals on the approaches, name signs at the corners).");
    }
    if (ui.CollapsingHeader("Junction fill", false))
    {
        // "None", then the kit's names (rowNames: items, scenes, groups).
        const auto optionalCombo = [&](const char* label, std::string& value) {
            std::vector<std::string> names{""};
            names.insert(names.end(), rowNames.begin(), rowNames.end());
            std::vector<const char*> labels;
            for (const auto& name : names) labels.push_back(name.empty() ? "None" : name.c_str());
            int current = 0;
            for (size_t i = 0; i < names.size(); ++i) if (names[i] == value) current = int(i);
            if (!ui.Combo(label, &current, labels.data(), int(labels.size()))) return false;
            value = names[size_t(current)];
            return true;
        };
        auto& fill = junctionFill;
        changed |= optionalCombo("Vehicles", fill.vehicles);
        ui.Tooltip("Item or group the lockups, columns and stalled cars draw from.");
        changed |= optionalCombo("Scenes", fill.scenes);
        ui.Tooltip("Scene or group of scenes (crashes, rollovers) a junction may hold.");
        changed |= ui.DragFloat("Chance", &fill.chance, .01f, 0.f, 1.f);
        ui.Tooltip("Share of the junctions this road fills that hold anything (0: all empty). One road fills each "
                   "junction: the lowest trail index of those meeting there.");
        changed |= ui.DragFloat("Lockup weight", &fill.lockup, .05f, 0.f, 10.f);
        ui.Tooltip("Both roads' lanes queued into the junction, blocking each other.");
        changed |= ui.DragFloat("Column weight", &fill.column, .05f, 0.f, 10.f);
        ui.Tooltip("One road's traffic running through, one way or the other.");
        changed |= ui.DragFloat("Stalled weight", &fill.stalled, .05f, 0.f, 10.f);
        ui.Tooltip("A car or two left mid-junction, turned part way.");
        changed |= ui.DragFloat("Scene weight", &fill.scene, .05f, 0.f, 10.f);
        changed |= ui.DragFloat("Density", &fill.density, .01f, 0.f, 1.f);
        ui.Tooltip("Share of lane slots filled in a lockup or column.");
    }
    if (ui.CollapsingHeader("Sections (sidewalks)", true))
    {
        int remove = -1;
        for (size_t i = 0; i < sections.size(); ++i)
        {
            auto& section = sections[i];
            ui.PushId(static_cast<const void*>(&section));
            ui.Separator();
            changed |= ui.DragFloat("From (m)", &section.from, .5f, 0.f, 100000.f);
            changed |= ui.DragFloat("To (m)", &section.to, .5f, 0.f, 100000.f);
            changed |= sideCombo("Side", section.side, true);
            changed |= ui.DragFloat("Sidewalk (m, 0 none)", &section.sidewalk, .1f, 0.f, 40.f);
            if (ui.Button("Remove section")) remove = int(i);
            ui.PopId();
        }
        if (remove >= 0) { sections.erase(sections.begin() + remove); changed = true; }
        if (ui.Button("Add no-sidewalk section"))
        {
            Frame frame;
            const float length = GetFrame(frame) ? frame.length : 50.f;
            sections.push_back({0.f, length, 0, 0.f});
            changed = true;
        }
    }
    if (ui.CollapsingHeader("Parking stalls", true))
    {
        int remove = -1;
        for (size_t i = 0; i < parking.size(); ++i)
        {
            auto& stretch = parking[i];
            ui.PushId(static_cast<const void*>(&stretch));
            ui.Separator();
            changed |= ui.DragFloat("From (m)", &stretch.from, .5f, 0.f, 100000.f);
            changed |= ui.DragFloat("To (m, -1 end)", &stretch.to, .5f, -1.f, 100000.f);
            changed |= sideCombo("Side", stretch.side, true);
            changed |= ui.DragFloat("Stall length (m)", &stretch.stall, .1f, 1.f, 20.f);
            ui.Tooltip("Metres between the ticks across the parking lane (6.1 m: 20 ft, a parallel stall).");
            if (ui.Button("Remove parking")) remove = int(i);
            ui.PopId();
        }
        if (remove >= 0) { parking.erase(parking.begin() + remove); changed = true; }
        if (ui.Button("Add parking stalls"))
        {
            parking.push_back({0.f, -1.f, 0, 6.1f});
            changed = true;
        }
        ui.DisabledLabel("Marks the parking lane at the curb (P in the road's lanes) into stalls; none inside junctions.");
    }
    if (ui.CollapsingHeader("Rows", true))
    {
        int remove = -1;
        for (size_t i = 0; i < rows.size(); ++i)
        {
            auto& row = rows[i];
            ui.PushId(static_cast<const void*>(&row));
            ui.Separator();
            changed |= nameCombo("Item or group", row.item, rowNames);
            changed |= sideCombo("Side", row.side, true);
            changed |= ui.DragFloat("From (m)", &row.from, .5f, 0.f, 100000.f);
            changed |= ui.DragFloat("To (m, -1 end)", &row.to, .5f, -1.f, 100000.f);
            changed |= ui.DragFloat("Spacing (m, 0 item's)", &row.spacing, .5f, 0.f, 1000.f);
            changed |= ui.DragFloat("Offset (m, -1 item's)", &row.offset, .05f, -1.f, 40.f);
            changed |= ui.DragFloat("Chance", &row.chance, .01f, 0.f, 1.f);
            ui.Tooltip("Share of the row's slots that are filled (1: every one).");
            changed |= ui.DragFloat("Jitter along (m)", &row.jitter, .05f, 0.f, 100.f);
            changed |= ui.DragFloat("Jitter across (m)", &row.across, .05f, 0.f, 20.f);
            changed |= ui.DragFloat("Jitter yaw (degrees)", &row.yawJitter, .5f, 0.f, 180.f);
            changed |= ui.DragFloat("Yaw (degrees)", &row.yaw, 1.f, -180.f, 180.f);
            ui.Tooltip("Turns every item of the row about its foot (180: cars in a lane facing along the path on the left side).");
            if (ui.Button("Remove row")) remove = int(i);
            ui.PopId();
        }
        if (remove >= 0) { rows.erase(rows.begin() + remove); changed = true; }
        if (!itemNames.empty() && ui.Button("Add row"))
        {
            rows.push_back({kit->items.count("Street light") ? "Street light" : itemNames.front(), 0.f, -1.f, 0, 0.f, -1.f});
            changed = true;
        }
    }
    if (ui.CollapsingHeader("Items", true))
    {
        int remove = -1;
        for (size_t i = 0; i < items.size(); ++i)
        {
            auto& item = items[i];
            ui.PushId(static_cast<const void*>(&item));
            ui.Separator();
            changed |= itemCombo("Item", item.item);
            changed |= sideCombo("Side", item.side, false);
            changed |= ui.DragFloat("Along (m)", &item.along, .25f, 0.f, 100000.f);
            changed |= ui.DragFloat("Offset (m, -1 item's)", &item.offset, .05f, -1.f, 40.f);
            changed |= ui.DragFloat("Yaw", &item.yaw, 1.f, -180.f, 180.f);
            if (ui.Button("Remove item")) remove = int(i);
            ui.PopId();
        }
        if (remove >= 0) { items.erase(items.begin() + remove); changed = true; }
        if (!itemNames.empty() && ui.Button("Add item"))
        {
            items.push_back({itemNames.front(), 10.f, 1, -1.f, 0.f});
            changed = true;
        }
    }
    char status[96];
    std::snprintf(status, sizeof(status), "%zu placed", m_placementCount);
    ui.ValueLabel("Road kit", status);
    ui.DisabledLabel("Drag items and section ends along the road with the Scene View road kit tool (K).");
    if (!m_error.empty()) ui.ColoredLabel(m_error.c_str(), Engine::Core::InspectorColor{1.f, .45f, .4f, 1.f});
    if (ui.Button("Reload kit"))
    {
        LoadRoadKit(kitAsset, nullptr, true);
        changed = true;
    }
    if (changed) Changed();
    return changed;
}
}
