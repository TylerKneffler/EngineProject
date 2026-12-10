#include "Core/Components/Terrain/Roads/RoadKit.h"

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
        const std::string anchor = Text(entry, "anchor", "curb");
        item.anchor = anchor == "building" ? RoadKitDefinition::Anchor::Building
            : anchor == "parking" ? RoadKitDefinition::Anchor::Parking
            : anchor == "centre" ? RoadKitDefinition::Anchor::Centre : RoadKitDefinition::Anchor::Curb;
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
        if (!item.parts.empty()) kit->items[items.ObjectKey(i)] = item;
    }
    const auto& groups = json["groups"];
    for (size_t i = 0; i < groups.ObjectSize(); ++i)
    {
        const auto& entry = groups.ObjectValue(i);
        RoadKitDefinition::Group group;
        group.spacing = Number(entry, "spacing", 0.f);
        const auto& members = entry["items"];
        for (size_t k = 0; k < members.ObjectSize(); ++k)
            if (kit->items.count(members.ObjectKey(k)) && members.ObjectValue(k).IsNumber() &&
                members.ObjectValue(k).AsFloat() > 0.f)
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
    const auto place = [&](const std::string& name, float along, int side, float offset, float yaw, int kind,
                           int index, float across = 0.f) {
        const auto found = kit->items.find(name);
        if (found == kit->items.end()) return;
        const auto& item = found->second;
        side = side < 0 ? -1 : 1;
        along = std::clamp(along, 0.f, frame.length);
        glm::vec2 centre, direction;
        PointAt(frame, along, centre, direction);
        const glm::vec2 right(direction.y, -direction.x);   // TerrainTrails.cpp Across
        const float half = halfWidthAt(along), walk = sidewalkAt(along, side);
        const float off = offset >= 0.f ? offset : item.offset;
        float lateral = half + off;
        using Anchor = RoadKitDefinition::Anchor;
        if (item.anchor == Anchor::Building && walk > 0.f) lateral = half + std::max(walk - off, 0.f);
        else if (item.anchor == Anchor::Centre) lateral = off;
        else if (item.anchor == Anchor::Parking)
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
        const glm::vec2 foot = centre + right * (float(side) * lateral);
        float height = 0.f;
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
        // +z toward the road, +x along it on the right-hand side (turned half round on the left).
        const glm::vec3 x3(direction.x * float(side), 0.f, direction.y * float(side));
        const glm::vec3 z3(-right.x * float(side), 0.f, -right.y * float(side));
        glm::mat4 manager(1.f);
        manager[0] = glm::vec4(x3, 0.f);
        manager[1] = glm::vec4(0.f, 1.f, 0.f, 0.f);
        manager[2] = glm::vec4(z3, 0.f);
        manager[3] = glm::vec4(foot.x, height, foot.y, 1.f);
        manager = glm::rotate(manager, glm::radians(item.yaw + yaw), glm::vec3(0.f, 1.f, 0.f));
        Placement placement;
        placement.item = name;
        placement.along = along;
        placement.side = side;
        placement.local = frame.managerToLocal * manager;
        placement.manager = glm::vec3(foot.x, height, foot.y);
        placement.kind = kind;
        placement.index = index;
        out.push_back(std::move(placement));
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
    for (size_t i = 0; i < items.size(); ++i)
        place(items[i].item, items[i].along, items[i].side, items[i].offset, items[i].yaw, 0, int(i));
    for (size_t i = 0; i < rows.size(); ++i)
    {
        const auto& row = rows[i];
        const auto group = kit->groups.find(row.item);
        const RoadKitDefinition::Group* members = group != kit->groups.end() ? &group->second : nullptr;
        const auto found = kit->items.find(members ? members->items.front().first : row.item);
        if (found == kit->items.end()) continue;
        const float own = members && members->spacing > 0.f ? members->spacing : found->second.spacing;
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
                place(*name, at, side, row.offset, row.yaw + (random(slot, side, 3) * 2.f - 1.f) * row.yawJitter, 1, int(i),
                    (random(slot, side, 4) * 2.f - 1.f) * row.across);
            }
    }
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
    return out;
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
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    MixValue(signature, SharedPrefabParts::Enabled() && scene && scene->HasStarted());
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
    }
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    MixValue(hash, SharedPrefabParts::Enabled() && scene && scene->HasStarted());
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
    const bool shared = SharedPrefabParts::Enabled() && scene->HasStarted();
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
    // Rows may also name a group.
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
