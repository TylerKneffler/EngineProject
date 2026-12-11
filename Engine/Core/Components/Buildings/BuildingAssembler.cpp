#include "Core/Components/Buildings/BuildingAssembler.h"

#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Transform.h"
#include "Core/Serialization/Json.h"
#include "Core/Serialization/SceneSerializer.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <mutex>
#include <set>
#include <tuple>

namespace Engine::Components
{
using Engine::Serialization::JsonValue;

namespace
{
constexpr float Pi = 3.14159265358979323846f;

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

std::map<std::string, std::string> TextMap(const JsonValue& value)
{
    std::map<std::string, std::string> out;
    for (size_t i = 0; i < value.ObjectSize(); ++i)
        if (value.ObjectValue(i).IsString()) out[value.ObjectKey(i)] = value.ObjectValue(i).AsString();
    return out;
}

// Python's round(): halves go to the even neighbour (building_kit.py's bay counts).
int RoundHalfEven(double value)
{
    const double floor = std::floor(value), fraction = value - floor;
    if (fraction > .5) return int(floor) + 1;
    if (fraction < .5) return int(floor);
    return int(std::fmod(floor, 2.0) == 0.0 ? floor : floor + 1.0);
}

uint64_t Hash(uint64_t hash, const void* data, size_t size)
{
    for (size_t i = 0; i < size; ++i) hash = (hash ^ static_cast<const uint8_t*>(data)[i]) * 1099511628211ull;
    return hash;
}

uint64_t HashText(uint64_t hash, const std::string& text) { return Hash(hash, text.data(), text.size()); }

// The building's own random sequence (roof props): splitmix64 from the seed.
struct Random
{
    uint64_t state;
    explicit Random(uint64_t seed) : state(seed * 0x9E3779B97F4A7C15ull + 0x632BE59BD9B4E019ull) {}
    double Next()
    {
        uint64_t z = (state += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        z ^= z >> 31;
        return double(z >> 11) * (1.0 / 9007199254740992.0);
    }
};

const std::string& Empty()
{
    static const std::string empty;
    return empty;
}
}

const std::string& BuildingKitDefinition::Module(const std::string& role) const
{
    const auto found = modules.find(role);
    return found == modules.end() ? Empty() : found->second;
}

const std::string& BuildingKitDefinition::Prop(const std::string& prop) const
{
    const auto found = props.find(prop);
    return found == props.end() ? Empty() : found->second;
}

std::vector<BuildingKitDefinition::Option> BuildingKitDefinition::Choices(const std::string& role) const
{
    if (const auto found = options.find(role); found != options.end()) return found->second;
    if (const auto& module = Module(role); !module.empty()) return {{"Original", module}};
    return {};
}

std::shared_ptr<const BuildingKitDefinition> LoadBuildingKit(const std::string& path, std::string* error,
    bool reload)
{
    static std::mutex mutex;
    static std::map<std::string, std::shared_ptr<const BuildingKitDefinition>> cache;
    std::lock_guard lock(mutex);
    if (!reload)
        if (const auto found = cache.find(path); found != cache.end()) return found->second;
    JsonValue json;
    try
    {
        const std::string resolved = Mesh::ResolveFilePath(path);
        if (resolved.empty() || !std::filesystem::exists(resolved))
            throw std::runtime_error("kit file not found: " + path);
        json = Engine::Serialization::JsonParseFile(resolved);
    }
    catch (const std::exception& failure)
    {
        if (error) *error = failure.what();
        cache.erase(path);
        return nullptr;
    }
    auto kit = std::make_shared<BuildingKitDefinition>();
    kit->path = path;
    kit->name = Text(json, "name");
    kit->bay = std::max(.1f, Number(json, "bay", kit->bay));
    kit->ground = std::max(.1f, Number(json, "ground", kit->ground));
    kit->floor = std::max(.1f, Number(json, "floor", kit->floor));
    kit->crown = std::max(0.f, Number(json, "crown", kit->crown));
    kit->firstFloorRaise = Number(json, "firstFloorRaise", 0.f);
    kit->entrance = Text(json, "entrance", "centre");
    kit->groundDefault = Text(json, "groundDefault");
    kit->blockBays = std::max(0, json["blockBays"].IsNumber() ? json["blockBays"].AsInt() : 0);
    for (size_t i = 0; i < json["roof"].ArraySize(); ++i)
        if (json["roof"].ArrayAt(i).IsString()) kit->roof.push_back(json["roof"].ArrayAt(i).AsString());
    const auto& overlays = json["overlays"];
    for (size_t i = 0; i < overlays.ObjectSize(); ++i)
        if (overlays.ObjectValue(i).IsNumber())
            kit->overlays.emplace_back(overlays.ObjectKey(i), std::max(1, overlays.ObjectValue(i).AsInt()));
    const auto& overlayRules = json["overlayRules"];
    for (size_t i = 0; i < overlayRules.ObjectSize(); ++i)
    {
        BuildingKitDefinition::OverlayRule rule;
        rule.chance = std::clamp(Number(overlayRules.ObjectValue(i), "chance", rule.chance), 0.f, 1.f);
        rule.front = std::clamp(Number(overlayRules.ObjectValue(i), "front", rule.front), 0.f, 1.f);
        kit->overlayRules[overlayRules.ObjectKey(i)] = rule;
    }
    kit->modules = TextMap(json["modules"]);
    kit->slotNames = TextMap(json["slots"]);
    kit->props = TextMap(json["props"]);
    kit->glassParts = TextMap(json["glassParts"]);
    kit->trimParts = TextMap(json["trimParts"]);
    for (size_t i = 0; i < json["trimOnly"].ArraySize(); ++i)
        if (json["trimOnly"].ArrayAt(i).IsString()) kit->trimOnly.insert(json["trimOnly"].ArrayAt(i).AsString());
    const auto& doors = json["doors"];
    for (size_t i = 0; i < doors.ObjectSize(); ++i)
    {
        const auto& entries = doors.ObjectValue(i);
        for (size_t k = 0; k < entries.ArraySize(); ++k)
        {
            const auto& entry = entries.ArrayAt(k);
            BuildingKitDefinition::Door door;
            door.prefab = Text(entry, "prefab");
            if (entry["position"].ArraySize() >= 3)
                door.position = {entry["position"].ArrayAt(0).AsFloat(), entry["position"].ArrayAt(1).AsFloat(),
                    entry["position"].ArrayAt(2).AsFloat()};
            door.yaw = glm::radians(Number(entry, "yaw", 0.f));
            const std::string hinge = Text(entry, "hinge");
            door.swing = Number(entry, "swing", hinge == "left" ? 90.f : hinge == "right" ? -90.f : 0.f);
            if (hinge == "up")
                door.lift = Number(entry, "lift", entry["size"].ArraySize() >= 2 ? entry["size"].ArrayAt(1).AsFloat() : 2.5f);
            for (size_t p = 0; p < entry["parts"].ArraySize(); ++p)
            {
                const auto& source = entry["parts"].ArrayAt(p);
                BuildingKitDefinition::DoorPart part;
                part.mesh = Text(source, "mesh");
                part.material = Text(source, "material");
                glm::vec3 offset(0.f);
                if (source["offset"].ArraySize() >= 3)
                    offset = {source["offset"].ArrayAt(0).AsFloat(), source["offset"].ArrayAt(1).AsFloat(),
                        source["offset"].ArrayAt(2).AsFloat()};
                part.local = glm::rotate(glm::translate(glm::mat4(1.f), offset),
                    glm::radians(Number(source, "yaw", 0.f)), {0.f, 1.f, 0.f});
                if (!part.mesh.empty()) door.parts.push_back(std::move(part));
            }
            if (door.parts.empty() && !door.prefab.empty()) door.parts = BuildingKitDoorParts(door.prefab);
            if (!door.prefab.empty()) kit->doors[doors.ObjectKey(i)].push_back(door);
        }
    }
    const auto& options = json["options"];
    for (size_t i = 0; i < options.ObjectSize(); ++i)
    {
        auto& list = kit->options[options.ObjectKey(i)];
        const auto& entries = options.ObjectValue(i);
        for (size_t k = 0; k < entries.ArraySize(); ++k)
            list.push_back({Text(entries.ArrayAt(k), "name"), Text(entries.ArrayAt(k), "asset")});
    }
    const auto& lods = json["lods"];
    for (size_t i = 0; i < lods.ObjectSize(); ++i)
    {
        auto& chain = kit->lods[lods.ObjectKey(i)];
        for (size_t k = 0; k < lods.ObjectValue(i).ArraySize(); ++k)
        {
            const auto& entry = lods.ObjectValue(i).ArrayAt(k);
            chain.push_back(entry.IsString() ? entry.AsString() : std::string{});
        }
    }
    for (size_t i = 0; i < json["lodDistances"].ArraySize(); ++i)
        kit->lodDistances.push_back(json["lodDistances"].ArrayAt(i).AsFloat());
    const auto& overlayChoices = json["overlayChoices"];
    for (size_t i = 0; i < overlayChoices.ObjectSize(); ++i)
    {
        const auto& entry = overlayChoices.ObjectValue(i);
        BuildingKitDefinition::OverlayChoice choice;
        choice.mesh = Text(entry, "mesh");
        if (entry["size"].ArraySize() >= 2)
            choice.size = {entry["size"].ArrayAt(0).AsFloat(), entry["size"].ArrayAt(1).AsFloat()};
        choice.fromTop = Text(entry, "anchor") == "top";
        if (entry["offset"].ArraySize() >= 2)
            choice.offset = {entry["offset"].ArrayAt(0).AsFloat(), entry["offset"].ArrayAt(1).AsFloat()};
        if (!choice.mesh.empty()) kit->overlayChoices[overlayChoices.ObjectKey(i)] = choice;
    }
    kit->lodMaterials = TextMap(json["lodMaterials"]);
    kit->material = Text(json, "material");
    kit->glassMaterial = Text(json, "glassMaterial");
    kit->trimMaterial = Text(json, "trimMaterial");
    const auto& pieces = json["pieces"];
    kit->pieces.wall = std::max(.01f, Number(pieces, "wall", kit->pieces.wall));
    kit->pieces.crownDepth = std::max(0.f, Number(pieces, "crownDepth", kit->pieces.crownDepth));
    kit->pieces.pierHalf = std::max(0.f, Number(pieces, "pierHalf", kit->pieces.pierHalf));
    if (pieces["core"].ArraySize() >= 2)
        kit->pieces.core = {std::max(1.f, pieces["core"].ArrayAt(0).AsFloat()), std::max(1.f, pieces["core"].ArrayAt(1).AsFloat())};
    kit->clearGlassMaterial = Text(json, "clearGlassMaterial");
    kit->innerParts = TextMap(json["innerParts"]);
    const auto& plinth = json["plinth"];
    kit->plinth.mesh = Text(plinth, "mesh");
    kit->plinth.material = Text(plinth, "material");
    kit->plinth.height = std::max(0.f, Number(plinth, "height", kit->plinth.height));
    kit->plinth.depth = std::max(0.f, Number(plinth, "depth", kit->plinth.depth));
    kit->plinth.proud = std::max(0.f, Number(plinth, "proud", kit->plinth.proud));
    if (plinth["stoop"].ArraySize() >= 3)
        kit->plinth.stoop = {plinth["stoop"].ArrayAt(0).AsFloat(), plinth["stoop"].ArrayAt(1).AsFloat(),
            std::max(0.f, plinth["stoop"].ArrayAt(2).AsFloat())};
    const auto& frontRoom = json["frontRoom"];
    if (frontRoom["ground"].ArraySize() >= 2)
    {
        kit->frontRoom.groundReach = std::max(0.f, frontRoom["ground"].ArrayAt(0).AsFloat());
        kit->frontRoom.ground = frontRoom["ground"].ArrayAt(1).AsString();
    }
    if (frontRoom["entrance"].ArraySize() >= 2)
    {
        kit->frontRoom.entranceReach = std::max(0.f, frontRoom["entrance"].ArrayAt(0).AsFloat());
        kit->frontRoom.entrance = frontRoom["entrance"].ArrayAt(1).AsString();
    }
    const auto& ruin = json["ruin"];
    kit->ruin.endLeft = Text(ruin, "endLeft");
    kit->ruin.endRight = Text(ruin, "endRight");
    kit->ruin.innerMaterial = Text(ruin, "innerMaterial");
    kit->ruin.inner = TextMap(ruin["inner"]);
    kit->ruin.share = std::clamp(Number(ruin, "share", kit->ruin.share), .05f, 1.f);
    if (ruin["size"].ArraySize() >= 2)
        kit->ruin.size = {std::max(.1f, ruin["size"].ArrayAt(0).AsFloat()), std::max(.1f, ruin["size"].ArrayAt(1).AsFloat())};
    kit->groundFloorKit = Text(json["floorKits"], "ground");
    kit->upperFloorKit = Text(json["floorKits"], "upper");
    kit->interior = std::clamp(json["interior"].IsNumber() ? json["interior"].AsInt() : 0, 0, 3);
    if (kit->modules.empty())
    {
        if (error) *error = "kit has no modules: " + path;
        cache.erase(path);
        return nullptr;
    }
    cache[path] = kit;
    if (error) error->clear();
    return kit;
}

const BuildingFloorKitDefinition::Prop* BuildingFloorKitDefinition::FindProp(const std::string& prop) const
{
    const auto found = props.find(prop);
    return found == props.end() || found->second.mesh.empty() ? nullptr : &found->second;
}

std::shared_ptr<const BuildingFloorKitDefinition> LoadBuildingFloorKit(const std::string& path, std::string* error,
    bool reload)
{
    static std::mutex mutex;
    static std::map<std::string, std::shared_ptr<const BuildingFloorKitDefinition>> cache;
    if (path.empty())
    {
        if (error) *error = "no floor kit";
        return nullptr;
    }
    std::lock_guard lock(mutex);
    if (!reload)
        if (const auto found = cache.find(path); found != cache.end()) return found->second;
    JsonValue json;
    try
    {
        const std::string resolved = Mesh::ResolveFilePath(path);
        if (resolved.empty() || !std::filesystem::exists(resolved))
            throw std::runtime_error("floor kit file not found: " + path);
        json = Engine::Serialization::JsonParseFile(resolved);
    }
    catch (const std::exception& failure)
    {
        if (error) *error = failure.what();
        cache.erase(path);
        return nullptr;
    }
    const auto pair = [](const JsonValue& value, glm::vec2 fallback) {
        return value.ArraySize() >= 2 ? glm::vec2(value.ArrayAt(0).AsFloat(), value.ArrayAt(1).AsFloat()) : fallback;
    };
    auto kit = std::make_shared<BuildingFloorKitDefinition>();
    kit->path = path;
    kit->name = Text(json, "name");
    kit->use = Text(json, "use");
    kit->open = Text(json, "layout") == "open";
    kit->corridor = std::max(.8f, Number(json, "corridor", kit->corridor));
    kit->roomWidth = std::max(1.5f, Number(json, "roomWidth", kit->roomWidth));
    kit->minDepth = std::max(1.f, Number(json, "minDepth", kit->minDepth));
    kit->roomDepth = std::max(kit->minDepth * 1.5f, Number(json, "roomDepth", kit->roomDepth));
    kit->partition = std::max(.02f, Number(json, "partition", kit->partition));
    kit->door = glm::max(pair(json["door"], kit->door), glm::vec2(.5f, 1.8f));
    kit->partitionMesh = Text(json["modules"], "partition");
    kit->doorMesh = Text(json["modules"], "door");
    kit->ceilingMesh = Text(json["modules"], "ceiling");
    const auto& surfaces = json["surfaces"];
    kit->surfaces.floor = Text(surfaces, "floor");
    kit->surfaces.wall = Text(surfaces, "wall");
    kit->surfaces.ceiling = Text(surfaces, "ceiling");
    kit->surfaces.trim = Text(surfaces, "trim", kit->surfaces.wall);
    kit->surfaces.core = Text(surfaces, "core");
    kit->surfaceDistance = std::max(1.f, Number(surfaces, "distance", kit->surfaceDistance));
    // A drawn part: mesh, material, levels, glass (floorkit.json, as tools/apocalypse_interiors.py
    // writes a prop or a group's piece).
    const auto readPart = [&](const JsonValue& entry) {
        BuildingFloorKitDefinition::Part part;
        part.mesh = Text(entry, "mesh");
        part.material = Text(entry, "material");
        for (size_t k = 0; k < entry["lods"].ArraySize(); ++k)
            if (entry["lods"].ArrayAt(k).IsString()) part.lods.push_back(entry["lods"].ArrayAt(k).AsString());
        part.lodDistances = pair(entry["lodDistances"], part.lodDistances);
        const auto& glass = entry["glass"];
        part.glassMesh = Text(glass, "mesh");
        part.glassMaterial = Text(glass, "material");
        for (size_t k = 0; k < glass["lods"].ArraySize(); ++k)
            if (glass["lods"].ArrayAt(k).IsString()) part.glassLods.push_back(glass["lods"].ArrayAt(k).AsString());
        if (entry["offset"].ArraySize() >= 3)
            part.offset = {entry["offset"].ArrayAt(0).AsFloat(), entry["offset"].ArrayAt(1).AsFloat(),
                entry["offset"].ArrayAt(2).AsFloat()};
        part.yaw = glm::radians(Number(entry, "yaw", 0.f));
        return part;
    };
    const auto& props = json["props"];
    for (size_t i = 0; i < props.ObjectSize(); ++i)
    {
        const auto& entry = props.ObjectValue(i);
        BuildingFloorKitDefinition::Prop prop;
        prop.mesh = Text(entry, "mesh");
        prop.size = glm::max(pair(entry["size"], glm::vec2(1.f)), glm::vec2(.05f));
        prop.height = std::max(.05f, Number(entry, "height", 1.f));
        if (entry["parts"].ArraySize() > 0)
            for (size_t k = 0; k < entry["parts"].ArraySize(); ++k)
            {
                auto part = readPart(entry["parts"].ArrayAt(k));
                if (!part.mesh.empty()) prop.parts.push_back(std::move(part));
            }
        else if (!Text(entry, "material").empty())
            prop.parts.push_back(readPart(entry));
        kit->props[props.ObjectKey(i)] = std::move(prop);
    }
    const auto& leaf = json["doorLeaf"];
    kit->doorLeaf.prefab = Text(leaf, "prefab");
    for (size_t k = 0; k < leaf["parts"].ArraySize(); ++k)
    {
        auto part = readPart(leaf["parts"].ArrayAt(k));
        if (!part.mesh.empty()) kit->doorLeaf.parts.push_back(std::move(part));
    }
    if (leaf["hinge"].ArraySize() >= 3)
        kit->doorLeaf.hinge = {leaf["hinge"].ArrayAt(0).AsFloat(), leaf["hinge"].ArrayAt(1).AsFloat(),
            leaf["hinge"].ArrayAt(2).AsFloat()};
    kit->doorLeaf.swing = Number(leaf, "swing", kit->doorLeaf.swing);
    const auto& damage = json["damage"];
    for (int level = 0; level < 3; ++level)
    {
        const auto& entry = damage[level == 0 ? "damaged" : level == 1 ? "partlyCollapsed" : "abandoned"];
        auto& out = level < 2 ? kit->damage[level] : kit->abandoned;
        const auto share = [&](const char* key) { return std::clamp(Number(entry, key, 0.f), 0.f, 1.f); };
        out.removed = share("removed");
        out.tipped = share("tipped");
        out.shifted = share("shifted");
        out.walls = share("walls");
        out.doors = share("doors");
        out.debris = std::max(0.f, Number(entry, "debris", 0.f));
        out.shift = std::max(0.f, Number(entry, "shift", out.shift));
    }
    for (size_t k = 0; k < damage["props"].ArraySize(); ++k)
        if (damage["props"].ArrayAt(k).IsString()) kit->debris.push_back(damage["props"].ArrayAt(k).AsString());
    for (size_t k = 0; k < damage["litter"].ArraySize(); ++k)
        if (damage["litter"].ArrayAt(k).IsString()) kit->litter.push_back(damage["litter"].ArrayAt(k).AsString());
    const auto& rooms = json["rooms"];
    for (size_t i = 0; i < rooms.ArraySize(); ++i)
    {
        const auto& entry = rooms.ArrayAt(i);
        BuildingFloorKitDefinition::RoomType room;
        room.name = Text(entry, "name");
        room.weight = std::max(0.f, Number(entry, "weight", 1.f));
        room.minWidth = Number(entry, "minWidth", room.minWidth);
        room.minDepth = Number(entry, "minDepth", room.minDepth);
        for (size_t k = 0; k < entry["props"].ArraySize(); ++k)
        {
            const auto& item = entry["props"].ArrayAt(k);
            room.props.push_back({Text(item, "prop"), Text(item, "at", "back"), Number(item, "along", .5f)});
        }
        if (room.weight > 0.f) kit->rooms.push_back(std::move(room));
    }
    const auto& items = json["items"];
    for (size_t i = 0; i < items.ArraySize(); ++i)
    {
        const auto& entry = items.ArrayAt(i);
        BuildingFloorKitDefinition::Item item;
        item.prop = Text(entry, "prop");
        item.at = Text(entry, "at", "rows");
        item.offset = pair(entry["offset"], item.offset);
        item.spacing = glm::max(pair(entry["spacing"], item.spacing), glm::vec2(.5f));
        kit->items.push_back(std::move(item));
    }
    if (kit->partitionMesh.empty())
    {
        if (error) *error = "floor kit has no partition: " + path;
        cache.erase(path);
        return nullptr;
    }
    cache[path] = kit;
    if (error) error->clear();
    return kit;
}

glm::mat4 BuildingModulePlacement::Matrix() const
{
    if (hasMatrix) return matrix;
    glm::mat4 matrix = glm::translate(glm::mat4(1.f), position);
    matrix = glm::rotate(matrix, yaw, glm::vec3(0.f, 1.f, 0.f));
    return glm::scale(matrix, scale);
}

int ChosenBuildingOption(const BuildingKitDefinition& kit, const BuildingAssemblySpec& spec,
    const std::string& role)
{
    const auto found = kit.options.find(role);
    if (found == kit.options.end() || found->second.empty()) return -1;
    const int count = static_cast<int>(found->second.size());
    if (const auto chosen = spec.choices.find(role); chosen != spec.choices.end() && chosen->second >= 0)
        return std::min(chosen->second, count - 1);
    uint64_t hash = Hash(1469598103934665603ull, &spec.seed, sizeof(spec.seed));
    hash = HashText(hash, role);
    hash ^= hash >> 29;
    return static_cast<int>(hash % uint64_t(count));
}

namespace
{
using Placements = std::vector<BuildingModulePlacement>;

void Put(Placements& out, const std::string& mesh, const std::string& role, glm::vec3 position, float yaw,
    glm::vec3 scale, int face = FaceNone, int column = 0, int floor = 0, bool overlay = false,
    glm::vec2 size = glm::vec2(0.f))
{
    if (mesh.empty()) return;   // the kit has no module for the role
    BuildingModulePlacement placement;
    placement.mesh = mesh;
    placement.role = role;
    placement.position = position;
    placement.yaw = yaw;
    placement.scale = scale;
    placement.face = face;
    placement.column = column;
    placement.floor = floor;
    placement.overlay = overlay;
    placement.size = size;
    out.push_back(std::move(placement));
}

// The highest ground (BuildingAssemblySpec::groundLine, over the ground floor) along a wall's
// span: from `start` along the unit `direction` for `length` m. Only the line's segments lying on
// the wall count (both ends within half a metre of it). -1e30: none there.
float GroundOverSpan(const std::vector<glm::vec3>& line, glm::vec2 start, glm::vec2 direction, float length)
{
    constexpr float Near = .5f;
    float highest = -1e30f;
    const size_t n = line.size();
    if (n < 2) return highest;
    for (size_t i = 0; i < n; ++i)
    {
        const glm::vec3& p = line[i], & q = line[(i + 1) % n];
        const glm::vec2 a(p.x, p.z), b(q.x, q.z);
        const auto off = [&](glm::vec2 x) { const glm::vec2 d = x - start; return std::abs(d.x * direction.y - d.y * direction.x); };
        if (off(a) > Near || off(b) > Near) continue;
        float ta = glm::dot(a - start, direction), tb = glm::dot(b - start, direction);
        float ha = p.y, hb = q.y;
        if (tb < ta) { std::swap(ta, tb); std::swap(ha, hb); }
        const float low = std::max(ta, 0.f), high = std::min(tb, length);
        if (low > high + 1e-4f) continue;
        const auto at = [&](float t) { return tb - ta > 1e-6f ? ha + (hb - ha) * (t - ta) / (tb - ta) : std::max(ha, hb); };
        highest = std::max({highest, at(low), at(high)});
    }
    return highest;
}

int EntranceBay(const BuildingKitDefinition& kit, const BuildingAssemblySpec& spec, int bays)
{
    if (spec.entranceColumn >= 0) return std::min(spec.entranceColumn, bays - 1);
    if (kit.entrance == "left") return 0;
    if (kit.entrance == "right") return bays - 1;
    return bays / 2;
}

// --- outline buildings (todo.md "Buildings: pieces, outlines and hollow shells") ---

float Cross(glm::vec2 a, glm::vec2 b) { return a.x * b.y - a.y * b.x; }

float SignedArea(const std::vector<glm::vec2>& ring)
{
    double area = 0.0;
    for (size_t i = 0; i < ring.size(); ++i) area += Cross(ring[i], ring[(i + 1) % ring.size()]);
    return float(area * .5);
}

// A piece whose matrix maps its unit x and z onto two vectors in the ground plane
// (x, z), its unit height onto `height`, at `origin`.
void PutSheared(Placements& out, const std::string& mesh, const std::string& role, glm::vec3 origin, glm::vec2 x,
    glm::vec2 z, float height)
{
    if (mesh.empty()) return;
    BuildingModulePlacement placement;
    placement.mesh = mesh;
    placement.role = role;
    placement.position = origin;
    placement.hasMatrix = true;
    placement.matrix = glm::mat4(glm::vec4(x.x, 0.f, x.y, 0.f), glm::vec4(0.f, height, 0.f, 0.f),
        glm::vec4(z.x, 0.f, z.y, 0.f), glm::vec4(origin, 1.f));
    out.push_back(std::move(placement));
}

bool Crosses(glm::vec2 a, glm::vec2 b, glm::vec2 c, glm::vec2 d)
{
    const float o1 = Cross(b - a, c - a), o2 = Cross(b - a, d - a);
    const float o3 = Cross(d - c, a - c), o4 = Cross(d - c, b - c);
    return ((o1 > 0.f) != (o2 > 0.f)) && ((o3 > 0.f) != (o4 > 0.f));
}

bool InRing(glm::vec2 p, const std::vector<glm::vec2>& ring)
{
    bool inside = false;
    for (size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++)
        if ((ring[i].y > p.y) != (ring[j].y > p.y) &&
            p.x < ring[j].x + (ring[i].x - ring[j].x) * (p.y - ring[j].y) / (ring[i].y - ring[j].y))
            inside = !inside;
    return inside;
}

// Whether the quadrilateral `quad` lies inside `outer` and clear of every court.
bool QuadFits(const std::array<glm::vec2, 4>& quad, const std::vector<glm::vec2>& outer,
    const std::vector<std::vector<glm::vec2>>& courts)
{
    for (const auto& corner : quad)
    {
        if (!InRing(corner, outer)) return false;
        for (const auto& court : courts) if (InRing(corner, court)) return false;
    }
    const auto clear = [&](const std::vector<glm::vec2>& ring) {
        for (size_t i = 0; i < ring.size(); ++i)
        {
            const glm::vec2 a = ring[i], b = ring[(i + 1) % ring.size()];
            for (size_t k = 0; k < 4; ++k) if (Crosses(a, b, quad[k], quad[(k + 1) % 4])) return false;
        }
        return true;
    };
    if (!clear(outer)) return false;
    for (const auto& court : courts)
    {
        if (!clear(court)) return false;
        if (InRing(court[0], std::vector<glm::vec2>(quad.begin(), quad.end()))) return false;
    }
    return true;
}

// A plain wall's lining ("interior.lining"): how thick the partition piece is laid, and how far
// its middle stands in from the wall's inside face (its back a hair off the wall).
constexpr float LiningThickness = .024f, LiningOut = .014f;

struct OutlineEdge
{
    glm::vec2 a{0.f}, d{1.f, 0.f}, n{0.f, 1.f};   // start, direction, outward normal
    float length = 0.f;
    int kind = EdgeRear, face = 0;
    bool front = false;                            // tier 0's edge 0: the entrance
};

// --- modular interiors: a floor furnished from its floor kit -------------------------

// The floor as the furnishing sees it: the inside of the walls and its holes (courts,
// the core's shaft), in the front edge's frame (u along the front, n out of it).
struct FloorPlan
{
    const std::vector<glm::vec2>* inside = nullptr;
    const std::vector<std::vector<glm::vec2>>* holes = nullptr;
    glm::vec2 u{1.f, 0.f}, n{0.f, 1.f};
    bool core = false;
    float coreU0 = 0.f, coreU1 = 0.f, coreFront = 0.f;   // the core's span along u, its door's n
    bool entrance = false;                              // the ground floor's entrance...
    float entranceU = 0.f;                              // ...at this u on the front
    std::vector<float> grid;                            // the front's bay lines (u): partitions snap to them
    // The other outside walls' bay lines (piers), where a partition meets a wall with windows:
    // backGrid (u) the walls behind the plan's middle, for the back rooms' partitions; sideGrid (n)
    // the walls across the front's line, for the walls along the corridor and between a row of
    // rooms. A partition within pierReach of a line stands on the pier, not across a window.
    std::vector<float> backGrid, sideGrid;
    float pierReach = .25f;
    float y = 0.f, ceiling = 3.f;                       // floor top, ceiling underside
    int floor = 0;
    std::map<int, std::string> roomTypes;               // this floor's rooms' types by hand
    // The ways in from the outside doors (service doors) as boxes (u, n): partitions stop short
    // of them, props keep out of them.
    std::vector<std::pair<glm::vec2, glm::vec2>> outsideWays;

    glm::vec2 At(float a, float b) const { return u * a + n * b; }
    float U(glm::vec2 p) const { return glm::dot(p, u); }
    float N(glm::vec2 p) const { return glm::dot(p, n); }

    template<class F> void Edges(F&& visit) const
    {
        const auto ring = [&](const std::vector<glm::vec2>& points) {
            for (size_t i = 0; i < points.size(); ++i) visit(points[i], points[(i + 1) % points.size()]);
        };
        ring(*inside);
        for (const auto& hole : *holes) ring(hole);
    }
    // Where the line n = c crosses the floor's edges: the u of each crossing, sorted (pairs
    // of them bound the floor along the line).
    std::vector<float> CrossingsAlongU(float c) const
    {
        std::vector<float> out;
        Edges([&](glm::vec2 a, glm::vec2 b) {
            const float na = N(a), nb = N(b);
            if ((na > c) == (nb > c)) return;
            out.push_back(U(a) + (c - na) / (nb - na) * (U(b) - U(a)));
        });
        std::sort(out.begin(), out.end());
        return out;
    }
    // The same for the line u = c: the n of each crossing.
    std::vector<float> CrossingsAlongN(float c) const
    {
        std::vector<float> out;
        Edges([&](glm::vec2 a, glm::vec2 b) {
            const float ua = U(a), ub = U(b);
            if ((ua > c) == (ub > c)) return;
            out.push_back(N(a) + (c - ua) / (ub - ua) * (N(b) - N(a)));
        });
        std::sort(out.begin(), out.end());
        return out;
    }
    // How far from p along dir (unit) to the nearest wall, court or the core.
    float Ray(glm::vec2 p, glm::vec2 dir) const
    {
        float best = std::numeric_limits<float>::infinity();
        Edges([&](glm::vec2 a, glm::vec2 b) {
            const glm::vec2 e = b - a;
            const float denominator = Cross(dir, e);
            if (std::abs(denominator) < 1e-9f) return;
            const float t = Cross(a - p, e) / denominator, s = Cross(a - p, dir) / denominator;
            if (t > 1e-4f && s >= 0.f && s <= 1.f) best = std::min(best, t);
        });
        return best;
    }
    bool Fits(const std::array<glm::vec2, 4>& quad) const { return QuadFits(quad, *inside, *holes); }
};

// A floor's laid pieces numbered per room (BuildingModulePlacement::piece), then the hand's
// edits (BuildingAssemblySpec::PieceEdit) and added props. Props are looked up in the
// floor's kit, then in the other floor kit.
void EditFloor(Placements& out, size_t first, const BuildingFloorKitDefinition& kit,
    const BuildingFloorKitDefinition* other, const BuildingAssemblySpec& spec, int floor, float y)
{
    std::map<int, int> counts;
    for (size_t i = first; i < out.size(); ++i) out[i].piece = counts[out[i].column]++;
    const auto findProp = [&](const std::string& name) {
        const auto* prop = kit.FindProp(name);
        return prop || !other ? prop : other->FindProp(name);
    };
    // A prop with its footprint centre at `at` (x, z), facing (sin yaw, cos yaw) as PutProp's.
    const auto lay = [&](BuildingModulePlacement& placement, const std::string& name,
        const BuildingFloorKitDefinition::Prop& prop, glm::vec2 at, float yaw) {
        const glm::vec2 facing(std::sin(yaw), std::cos(yaw)), origin = at - facing * (prop.size.y * .5f);
        placement.mesh = prop.mesh;
        placement.role = "interior.prop." + name;
        placement.position = {origin.x, y, origin.y};
        placement.yaw = yaw;
        placement.scale = glm::vec3(1.f);
        placement.size = prop.size;
    };
    std::vector<size_t> removed;
    for (const auto& edit : spec.pieceEdits)
    {
        if (edit.floor != floor) continue;
        size_t at = out.size();
        for (size_t i = first; i < out.size() && at == out.size(); ++i)
            if (out[i].column == edit.room && out[i].piece == edit.piece) at = i;
        if (at == out.size()) continue;   // the floor no longer lays it
        auto& placement = out[at];
        placement.overridden = true;
        if (edit.remove) { removed.push_back(at); continue; }
        const std::string prefix = "interior.prop.";
        if (placement.role.rfind(prefix, 0) != 0) continue;   // partitions and doors: removed only
        const std::string name = edit.prop.empty() ? placement.role.substr(prefix.size()) : edit.prop;
        const auto* prop = findProp(name);
        if (!prop) continue;
        const glm::vec2 facing(std::sin(placement.yaw), std::cos(placement.yaw));
        const glm::vec2 centre = glm::vec2(placement.position.x, placement.position.z) + facing * (placement.size.y * .5f);
        lay(placement, name, *prop, edit.moved ? edit.at : centre, edit.moved ? edit.yaw : placement.yaw);
    }
    std::sort(removed.rbegin(), removed.rend());
    for (const size_t i : removed) out.erase(out.begin() + std::ptrdiff_t(i));
    for (size_t i = 0; i < spec.addedProps.size(); ++i)
    {
        const auto& added = spec.addedProps[i];
        const auto* prop = added.floor == floor ? findProp(added.prop) : nullptr;
        if (!prop) continue;
        BuildingModulePlacement placement;
        lay(placement, added.prop, *prop, added.at, added.yaw);
        placement.column = -1;
        placement.floor = floor;
        placement.piece = -2 - int(i);
        placement.overridden = true;
        out.push_back(std::move(placement));
    }
}

// A wrecked floor (BuildingAssemblySpec::ruin 1 or 2; the floor kit's damage for it): after the
// layout and the hand's edits, by seed, props removed, knocked over (face down or on their side)
// or pushed off their place, partitions broken out, door leaves gone, debris strewn. The pieces
// keep their numbers (edits still find them in an intact copy of the building).
// `strewn`: the props lying about afterwards (the kit's debris, or its litter).
void WreckFloor(Placements& out, size_t first, const BuildingFloorKitDefinition& kit,
    const BuildingFloorKitDefinition::Damage& damage, const std::vector<std::string>& strewn, int floor, float y,
    const std::vector<glm::vec2>& inside, const std::vector<std::vector<glm::vec2>>& holes, uint64_t seed)
{
    Random random(seed);
    std::vector<size_t> removed;
    // Whether a prop, as placed, stays on the floor: every corner of its box (footprint x centred,
    // z 0..depth, its height up) over the floor and clear of its holes. A shove or a fall that
    // would take it through a wall (out of the building) is smaller or does not happen.
    const std::string prefix = "interior.prop.";
    const auto staysInside = [&](const BuildingModulePlacement& placement) {
        const auto* prop = kit.FindProp(placement.role.substr(prefix.size()));
        if (!prop || inside.size() < 3) return true;
        const float w = placement.size.x * .5f, d = placement.size.y, h = prop->height;
        const glm::mat4 matrix = placement.Matrix();
        for (const glm::vec3 corner : {glm::vec3(-w, 0, 0), glm::vec3(w, 0, 0), glm::vec3(w, 0, d), glm::vec3(-w, 0, d),
                 glm::vec3(-w, h, 0), glm::vec3(w, h, 0), glm::vec3(w, h, d), glm::vec3(-w, h, d)})
        {
            const glm::vec3 p(matrix * glm::vec4(corner, 1.f));
            const glm::vec2 q(p.x, p.z);
            if (!InRing(q, inside) || std::any_of(holes.begin(), holes.end(), [&](const auto& hole) { return InRing(q, hole); }))
                return false;
        }
        return true;
    };
    for (size_t i = first; i < out.size(); ++i)
    {
        auto& placement = out[i];
        if (placement.floor != floor) continue;
        const double roll = random.Next(), other = random.Next(), third = random.Next();
        if (placement.role == "interior.partition")
        {
            if (roll < damage.walls) removed.push_back(i);
            continue;
        }
        if (placement.role == "interior.door")
        {
            placement.noLeaf = roll < damage.doors;
            continue;
        }
        if (placement.role.rfind(prefix, 0) != 0 || placement.hasMatrix) continue;
        if (roll < damage.removed) removed.push_back(i);
        else if (roll < damage.removed + damage.tipped)
        {
            // Over on its face (rotated about its x at the front's foot) or on its side (about its z).
            glm::mat4 matrix = placement.Matrix();
            if (other < .5)
                matrix = glm::rotate(glm::translate(matrix, {0.f, placement.size.y, 0.f}), Pi * .5f, {1.f, 0.f, 0.f});
            else
            {
                const float sign = third < .5 ? 1.f : -1.f;
                matrix = glm::rotate(glm::translate(matrix, {0.f, placement.size.x * .5f, 0.f}), sign * Pi * .5f,
                    {0.f, 0.f, 1.f});
            }
            const auto before = placement;
            placement.hasMatrix = true;
            placement.matrix = matrix;
            if (!staysInside(placement)) placement = before;   // it would fall through the wall: it stands
        }
        else if (roll < damage.removed + damage.tipped + damage.shifted)
        {
            const float angle = float(other) * 2.f * Pi, distance = float(third) * damage.shift;
            const float turn = (float(random.Next()) - .5f) * glm::radians(70.f);
            // Pushed as far as the walls let it: the full shove, half of it, else it stays put.
            const auto before = placement;
            for (const float share : {1.f, .5f})
            {
                placement = before;
                placement.position += glm::vec3(std::cos(angle) * distance, 0.f, std::sin(angle) * distance) * share;
                placement.yaw += turn * share;
                if (staysInside(placement)) break;
                placement = before;
            }
        }
    }
    std::sort(removed.rbegin(), removed.rend());
    for (const size_t i : removed) out.erase(out.begin() + std::ptrdiff_t(i));
    // Debris over the floor: points drawn in the floor's box, kept inside it and clear of its holes.
    std::vector<const BuildingFloorKitDefinition::Prop*> pieces;
    std::vector<std::string> names;
    for (const auto& name : strewn)
        if (const auto* prop = kit.FindProp(name)) { pieces.push_back(prop); names.push_back(name); }
    if (pieces.empty() || !(damage.debris > 0.f) || inside.size() < 3) return;
    glm::vec2 low(std::numeric_limits<float>::max()), high(-std::numeric_limits<float>::max());
    for (const auto& p : inside) { low = glm::min(low, p); high = glm::max(high, p); }
    const int count = std::min(400, int(std::abs(SignedArea(inside)) / 10.f * damage.debris + .5f));
    for (int k = 0, tries = 0; k < count && tries < count * 4; ++tries)
    {
        const glm::vec2 p = low + (high - low) * glm::vec2(float(random.Next()), float(random.Next()));
        const size_t which = std::min(pieces.size() - 1, size_t(random.Next() * double(pieces.size())));
        const float yaw = float(random.Next()) * 2.f * Pi;
        if (!InRing(p, inside) || std::any_of(holes.begin(), holes.end(), [&](const auto& hole) { return InRing(p, hole); }))
            continue;
        ++k;
        Put(out, pieces[which]->mesh, "interior.debris." + names[which], {p.x, y, p.y}, yaw, glm::vec3(1.f), FaceNone,
            -1, floor, false, pieces[which]->size);
    }
}

// An axis-aligned rectangle in a local frame (a room's s, t or the plan's u, n).
struct Rect
{
    glm::vec2 lo{0.f}, hi{0.f};
    bool Overlaps(const Rect& other, float gap = 0.f) const
    {
        return lo.x < other.hi.x + gap && other.lo.x < hi.x + gap && lo.y < other.hi.y + gap && other.lo.y < hi.y + gap;
    }
    bool Inside(const Rect& other) const
    {
        return lo.x >= other.lo.x - 1e-4f && lo.y >= other.lo.y - 1e-4f && hi.x <= other.hi.x + 1e-4f &&
            hi.y <= other.hi.y + 1e-4f;
    }
};

// A corridor floor's corridor: its middle (n) and half its width. In front of the core's door
// (else through the middle of the plan), the kit's width; where side walls have windows, moved
// on (forward from the core, either way without one) and widened as little as puts both its
// walls on the side walls' piers (up to a bay on, 1 m wider; a bay's middle always lies within a
// bay).
struct CorridorBand { float middle = 0.f, half = 0.f; };
CorridorBand CorridorOf(const BuildingFloorKitDefinition& kit, const FloorPlan& plan)
{
    const float half = kit.corridor * .5f;
    float middle = plan.coreFront + half;
    if (!plan.core)
    {
        float low = std::numeric_limits<float>::max(), high = -low;
        for (const auto& p : *plan.inside) { low = std::min(low, plan.N(p)); high = std::max(high, plan.N(p)); }
        middle = (low + high) * .5f;
    }
    if (plan.sideGrid.empty()) return {middle, half};
    const auto onPier = [&](float n) {
        return std::any_of(plan.sideGrid.begin(), plan.sideGrid.end(), [&](float g) { return std::abs(g - n) <= plan.pierReach; });
    };
    CorridorBand best{middle, half};
    float bestScore = std::numeric_limits<float>::max();
    const float reach = std::max(plan.pierReach / .15f, 1.f);   // a bay
    for (int i = 0; .05f * float(i) <= reach && .05f * float(i) < bestScore; ++i)
        for (const float sign : {1.f, -1.f})
        {
            const float shift = .05f * float(i) * sign;
            if (sign < 0.f && (plan.core || i == 0)) continue;
            for (int k = 0; k <= 10; ++k)
            {
                const float wider = .1f * float(k);
                // With a core the corridor's back wall stays at or ahead of the core's front.
                const float m = plan.core ? middle + shift + wider * .5f : middle + shift;
                const float h = half + wider * .5f;
                const int misses = (onPier(m - h) ? 0 : 1) + (onPier(m + h) ? 0 : 1);
                const float score = float(misses) * 100.f + std::abs(shift) + wider;
                if (score < bestScore) { bestScore = score; best = {m, h}; }
            }
        }
    return best;
}

class FloorFurnisher
{
public:
    FloorFurnisher(const BuildingFloorKitDefinition& kit, const FloorPlan& plan, Placements& out, uint64_t seed)
        : m_kit(kit), m_plan(plan), m_out(out), m_random(seed) {}

    void Furnish()
    {
        if (m_kit.open) FurnishOpen();
        else FurnishCorridor();
        FurnishCoreWall();
    }

private:
    const BuildingFloorKitDefinition& m_kit;
    const FloorPlan& m_plan;
    Placements& m_out;
    Random m_random;
    int m_room = 0;
    std::map<std::string, int> m_used;   // room types laid on this floor

    // A partition from a along dir (unit), `length` long, from the floor to `top`; left open where
    // it crosses the way in from an outside door.
    void Wall(glm::vec2 a, glm::vec2 dir, float length, float bottom, float top)
    {
        if (length < .02f || top - bottom < .02f) return;
        std::vector<std::pair<float, float>> cuts;   // spans of the wall (from a) inside a way
        const glm::vec2 p(m_plan.U(a), m_plan.N(a)), d(m_plan.U(dir), m_plan.N(dir));
        for (const auto& [lo, hi] : m_plan.outsideWays)
        {
            float t0 = 0.f, t1 = length;
            bool crosses = true;
            for (int k = 0; k < 2 && crosses; ++k)
            {
                if (std::abs(d[k]) < 1e-6f) { crosses = p[k] > lo[k] && p[k] < hi[k]; continue; }
                float ta = (lo[k] - p[k]) / d[k], tb = (hi[k] - p[k]) / d[k];
                if (ta > tb) std::swap(ta, tb);
                t0 = std::max(t0, ta);
                t1 = std::min(t1, tb);
            }
            if (crosses && t1 > t0) cuts.emplace_back(t0, t1);
        }
        std::sort(cuts.begin(), cuts.end());
        const auto piece = [&](float from, float to) {
            if (to - from < .02f) return;
            const glm::vec2 start = a + dir * from;
            Put(m_out, m_kit.partitionMesh, "interior.partition", {start.x, bottom, start.y}, std::atan2(-dir.y, dir.x),
                {to - from, top - bottom, 1.f}, FaceNone, m_room, m_plan.floor);
        };
        float from = 0.f;
        for (const auto& [c0, c1] : cuts)
        {
            if (c0 > from) piece(from, c0);
            from = std::max(from, c1);
        }
        if (from < length) piece(from, length);
    }
    // A partition with a door `at` from its start (its leaf opens to the wall's left of dir:
    // the room the wall faces); without a door piece or room for one, a plain wall.
    void DoorWall(glm::vec2 a, glm::vec2 dir, float length, float at)
    {
        const float width = m_kit.door.x, y = m_plan.y, top = m_plan.ceiling;
        if (m_kit.doorMesh.empty() || length < width + .2f)
        {
            Wall(a, dir, length, y, top);
            return;
        }
        at = std::clamp(at, 0.f, length - width);
        Wall(a, dir, at, y, top);
        Put(m_out, m_kit.doorMesh, "interior.door", {a.x + dir.x * at, y, a.y + dir.y * at}, std::atan2(-dir.y, dir.x),
            glm::vec3(1.f), FaceNone, m_room, m_plan.floor);
        Wall(a + dir * (at + width), dir, length - at - width, y, top);
        Wall(a + dir * at, dir, width, y + m_kit.door.y, top);
    }
    // A prop whose footprint centre is at p (plan frame), facing `facing` (unit).
    void PutProp(const std::string& name, const BuildingFloorKitDefinition::Prop& prop, glm::vec2 centre, glm::vec2 facing)
    {
        const glm::vec2 origin = centre - facing * (prop.size.y * .5f);
        Put(m_out, prop.mesh, "interior.prop." + name, {origin.x, m_plan.y, origin.y}, std::atan2(facing.x, facing.y),
            glm::vec3(1.f), FaceNone, m_room, m_plan.floor, false, prop.size);
    }

    // --- corridor: rooms both sides of a corridor in front of the core ---------------
    void FurnishCorridor()
    {
        const auto band = CorridorOf(m_kit, m_plan);
        const float half = band.half, middle = band.middle;
        for (const float side : {1.f, -1.f})
        {
            const float line = middle + side * half;
            // The floor along the corridor's wall (a hair into the rooms' side, so the core's
            // front, on the back wall's line, cuts it). A corridor moved on from the core's front
            // (CorridorOf) finds its back rooms along the core's front all the same: the strip it
            // leaves in front of the core stays open to the corridor.
            const float along = side < 0.f && m_plan.core ? std::min(line, m_plan.coreFront) : line;
            const auto crossings = m_plan.CrossingsAlongU(along + side * .05f);
            for (size_t k = 0; k + 1 < crossings.size(); k += 2)
                Side(crossings[k], crossings[k + 1], line, side);
        }
    }

    // The rooms between ua and ub on one side of the corridor (side +1: toward the front).
    void Side(float ua, float ub, float line, float side)
    {
        const float length = ub - ua;
        if (length < 1.5f) return;
        const glm::vec2 inward = m_plan.n * side;
        const auto depth = [&](float a) { return m_plan.Ray(m_plan.At(a, line), inward); };
        if (!(depth((ua + ub) * .5f) >= m_kit.minDepth)) return;   // too shallow: open to the corridor
        // Rooms about roomWidth wide; their partitions snap to the bay lines (piers, not windows)
        // of the wall they meet when one is near: the front's, the back rooms' the back walls'.
        const auto& grid = side < 0.f && !m_plan.backGrid.empty() ? m_plan.backGrid : m_plan.grid;
        const int count = std::max(1, int(std::lround(length / m_kit.roomWidth)));
        std::vector<float> bounds{ua};
        for (int k = 1; k < count; ++k)
        {
            float split = ua + length * float(k) / float(count);
            float snapped = split, nearest = .25f * length / float(count);
            for (float g : grid)
                if (std::abs(g - split) < nearest) { nearest = std::abs(g - split); snapped = g; }
            if (snapped - bounds.back() >= 1.8f && ub - snapped >= 1.8f) split = snapped;
            if (split - bounds.back() >= 1.5f && ub - split >= 1.5f) bounds.push_back(split);
        }
        bounds.push_back(ub);
        for (size_t k = 1; k + 1 < bounds.size(); ++k)
        {
            const float wall = depth(bounds[k]);
            if (std::isfinite(wall)) Wall(m_plan.At(bounds[k], line), inward, wall, m_plan.y, m_plan.ceiling);
        }
        // Beside the core with the corridor moved on: the rooms' side toward the strip in front of
        // the core, closed up to the core's front.
        if (side < 0.f && m_plan.core && line > m_plan.coreFront + .02f)
            for (const float end : {ua, ub})
                if (std::abs(end - m_plan.coreU0) < .1f || std::abs(end - m_plan.coreU1) < .1f)
                    Wall(m_plan.At(end, line), inward, line - m_plan.coreFront, m_plan.y, m_plan.ceiling);
        for (size_t k = 0; k + 1 < bounds.size(); ++k)
        {
            ++m_room;
            const float s0 = bounds[k], s1 = bounds[k + 1], width = s1 - s0;
            const float D = std::min({depth(s0 + .2f), depth((s0 + s1) * .5f), depth(s1 - .2f)});
            if (!(D >= m_kit.minDepth) || !std::isfinite(D)) continue;   // an alcove, open to the corridor
            // The entrance's room on the ground floor: a hall open to the corridor.
            if (side > 0.f && m_plan.entrance && m_plan.entranceU >= s0 && m_plan.entranceU <= s1) continue;
            // Deep rooms split into a row of rooms, each through a door from the one before; the
            // walls between them on the side walls' piers when one is near.
            const int count = std::max(1, int(std::ceil(D / m_kit.roomDepth)));
            std::vector<float> rows{0.f};   // each room's start, inward from the corridor's wall
            for (int p = 1; p < count; ++p)
            {
                float split = D * float(p) / float(count), nearest = .3f * D / float(count);
                for (const float g : m_plan.sideGrid)
                {
                    const float t = side * (g - line);
                    if (std::abs(t - D * float(p) / float(count)) < nearest)
                    {
                        nearest = std::abs(t - D * float(p) / float(count));
                        split = t;
                    }
                }
                if (split - rows.back() >= 1.5f && D - split >= 1.5f) rows.push_back(split);
            }
            rows.push_back(D);
            const int pieces = int(rows.size()) - 1;
            // Walls along the corridor run so their door's leaf opens into the room: toward
            // +u on the front side, -u on the back.
            const glm::vec2 dir = m_plan.u * side;
            const float dw = m_kit.door.x;
            std::vector<float> doors;   // each piece's door, s from s0
            for (int p = 0; p < pieces; ++p)
            {
                float at = width < dw + .7f ? (width - dw) * .5f : (m_random.Next() < .5 ? .3f : width - .3f - dw);
                doors.push_back(at);
                const float t = rows[size_t(p)];
                const glm::vec2 start = m_plan.At(side > 0.f ? s0 : s1, line) + inward * t;
                // Along the wall from its start: from s0 on the front side, from s1 on the back.
                DoorWall(start, dir, width, side > 0.f ? at : width - at - dw);
            }
            for (int p = 0; p < pieces; ++p)
            {
                const float t0 = rows[size_t(p)], step = rows[size_t(p) + 1] - t0;
                std::vector<Rect> keep;
                // The way in (the leaf swings into the room) and on to the next door.
                keep.push_back({{doors[p] - .1f, 0.f}, {doors[p] + dw + .1f, dw + .2f}});
                if (p + 1 < pieces) keep.push_back({{doors[p + 1] - .1f, step - 1.f}, {doors[p + 1] + dw + .1f, step}});
                Room(s0, width, line, t0, step, inward, keep);
                if (p + 1 < pieces) ++m_room;
            }
        }
    }

    // Furnishes a room: s along u from s0 (0..width), t inward from its door wall (0..depth).
    // Room types that fit are tried in an order drawn by weight (types this floor already has
    // count less); the first whose main prop (its first) finds room furnishes it.
    void Room(float s0, float width, float line, float t0, float depth, glm::vec2 inward, const std::vector<Rect>& keep)
    {
        const float margin = m_kit.partition * .5f + .03f;
        const Rect usable{{margin, margin}, {width - margin, depth - margin}};
        if (usable.hi.x - usable.lo.x < .5f || usable.hi.y - usable.lo.y < .5f) return;
        // The ways in from outside doors, in the room's s, t (only one that reaches in matters).
        std::vector<Rect> kept = keep;
        const float side = glm::dot(inward, m_plan.n) >= 0.f ? 1.f : -1.f;
        for (const auto& [lo, hi] : m_plan.outsideWays)
        {
            const float ta = side * (lo.y - line) - t0, tb = side * (hi.y - line) - t0;
            kept.push_back({{lo.x - s0, std::min(ta, tb)}, {hi.x - s0, std::max(ta, tb)}});
        }
        std::vector<std::pair<const BuildingFloorKitDefinition::RoomType*, float>> candidates;
        for (const auto& type : m_kit.rooms)
            if (width >= type.minWidth && depth >= type.minDepth)
                candidates.emplace_back(&type, type.weight / float(1 + m_used[type.name]));
        const auto toPlan = [&](glm::vec2 st) { return m_plan.At(s0 + st.x, line) + inward * (t0 + st.y); };
        using Laid = std::vector<std::pair<size_t, Rect>>;   // the type's prop, its footprint (s, t)
        // Where a type's props go, false when its main prop has no room.
        const auto lay = [&](const BuildingFloorKitDefinition::RoomType& type, Laid& props) {
            props.clear();
            std::vector<Rect> placed = kept;
            for (size_t k = 0; k < type.props.size(); ++k)
            {
                const auto& item = type.props[k];
                const auto* prop = m_kit.FindProp(item.prop);
                if (!prop) continue;
                const float w = prop->size.x, d = prop->size.y;
                // Its place along the wall: the kit's share first, then slid to either end or the
                // middle when a door's way or another prop is there.
                const float preferred = std::clamp(item.along, 0.f, 1.f);
                const auto rectAt = [&](float along) {
                    const auto at = [&](float lo, float hi, float size) { return lo + size * .5f + along * std::max(0.f, hi - lo - size); };
                    if (item.at == "front" || item.at == "back" || item.at == "centre")
                    {
                        const float c = at(usable.lo.x, usable.hi.x, w);
                        const float t = item.at == "front" ? usable.lo.y + d * .5f :
                            item.at == "back" ? usable.hi.y - d * .5f : (usable.lo.y + usable.hi.y) * .5f;
                        return Rect{{c - w * .5f, t - d * .5f}, {c + w * .5f, t + d * .5f}};
                    }
                    const float c = at(usable.lo.y, usable.hi.y, w);
                    const float s = item.at == "left" ? usable.lo.x + d * .5f : usable.hi.x - d * .5f;
                    return Rect{{s - d * .5f, c - w * .5f}, {s + d * .5f, c + w * .5f}};
                };
                if (item.at != "front" && item.at != "back" && item.at != "centre" && item.at != "left" && item.at != "right")
                    continue;
                Rect rect;
                bool fits = false;
                for (const float along : {preferred, 1.f - preferred, 0.f, 1.f, .5f})
                {
                    rect = rectAt(along);
                    fits = rect.Inside(usable) &&
                        std::none_of(placed.begin(), placed.end(), [&](const Rect& other) { return rect.Overlaps(other, .05f); }) &&
                        m_plan.Fits({toPlan(rect.lo), toPlan({rect.hi.x, rect.lo.y}), toPlan(rect.hi), toPlan({rect.lo.x, rect.hi.y})});
                    if (fits) break;
                }
                if (!fits)
                {
                    if (k == 0) return false;   // the main prop has no room: the next type
                    continue;
                }
                placed.push_back(rect);
                props.emplace_back(k, rect);
            }
            return type.props.empty() || (!props.empty() && props.front().first == 0);
        };
        const auto put = [&](const BuildingFloorKitDefinition::RoomType& type, const Laid& props) {
            for (const auto& [k, rect] : props)
            {
                const auto& item = type.props[k];
                // Facing out of the wall it stands against (the centre's like the back's).
                const glm::vec2 facing = item.at == "front" ? inward : item.at == "left" ? m_plan.u :
                    item.at == "right" ? -m_plan.u : -inward;
                PutProp(item.prop, *m_kit.FindProp(item.prop), toPlan((rect.lo + rect.hi) * .5f), facing);
            }
        };
        // The kit's draw, also under a type chosen by hand (the floor's other rooms stay as they were).
        const BuildingFloorKitDefinition::RoomType* drawn = nullptr;
        Laid drawnProps;
        while (!candidates.empty())
        {
            float total = 0.f;
            for (const auto& entry : candidates) total += entry.second;
            if (total <= 0.f) break;
            float pick = float(m_random.Next()) * total;
            size_t chosen = candidates.size() - 1;
            for (size_t k = 0; k < candidates.size(); ++k)
            {
                if (pick < candidates[k].second) { chosen = k; break; }
                pick -= candidates[k].second;
            }
            const auto& type = *candidates[chosen].first;
            candidates.erase(candidates.begin() + std::ptrdiff_t(chosen));
            if (!lay(type, drawnProps)) continue;
            ++m_used[type.name];
            drawn = &type;
            break;
        }
        if (const auto chosen = m_plan.roomTypes.find(m_room); chosen != m_plan.roomTypes.end())
        {
            if (chosen->second == "-") return;   // empty
            for (const auto& type : m_kit.rooms)
                if (type.name == chosen->second)
                {
                    Laid props;
                    if (lay(type, props)) put(type, props);
                    return;
                }
        }
        if (drawn) put(*drawn, drawnProps);
    }

    // --- the core's front wall: a pair of items either side of its door -------------
    // (elevator doors beside the stair door: the core's lobby). Any layout; after the rest,
    // so the rooms keep their numbers.
    void FurnishCoreWall()
    {
        if (!m_plan.core) return;
        const float coreU = (m_plan.coreU0 + m_plan.coreU1) * .5f, half = (m_plan.coreU1 - m_plan.coreU0) * .5f;
        for (const auto& item : m_kit.items)
        {
            if (item.at != "coreWall") continue;
            const auto* prop = m_kit.FindProp(item.prop);
            if (!prop) continue;
            const float w = prop->size.x * .5f, along = std::abs(item.offset.x);
            // Clear of the core's doorway (1.1 m) and within the core's front.
            if (along - w < .55f || along + w > half + 1e-3f) continue;
            for (const float side : {-1.f, 1.f})
            {
                // Its back on the wall's face (the core's walls stand inside its outline).
                const glm::vec2 centre = m_plan.At(coreU + side * along, m_plan.coreFront + prop->size.y * .5f + .01f);
                ++m_room;
                PutProp(item.prop, *prop, centre, m_plan.n);
            }
        }
    }

    // --- open: items at the core, along the front, in rows (with room types: rooms behind
    // the core's front line, the open floor in front) ------------------------------------
    void FurnishOpen()
    {
        glm::vec2 low(std::numeric_limits<float>::max()), high(-std::numeric_limits<float>::max());
        for (const auto& p : *m_plan.inside)
        {
            const glm::vec2 q(m_plan.U(p), m_plan.N(p));
            low = glm::min(low, q);
            high = glm::max(high, q);
        }
        const float coreU = m_plan.core ? (m_plan.coreU0 + m_plan.coreU1) * .5f : (low.x + high.x) * .5f;
        const float coreN = m_plan.core ? m_plan.coreFront : (low.y + high.y) * .5f;
        // Walkways: out of the core's door, from the entrance to the core, and in from the outside doors.
        std::vector<Rect> placed;
        for (const auto& [lo, hi] : m_plan.outsideWays) placed.push_back({lo, hi});
        // An office floor: rooms from the core's front line (or the plan's middle) back to the
        // back walls, as the corridor layout lays its back side; the open floor keeps clear of
        // them and of a way `corridor` wide along their doors. Not on the ground floor's
        // entrance side (a lobby kit has no rooms anyway).
        if (!m_kit.rooms.empty())
        {
            const auto crossings = m_plan.CrossingsAlongU(coreN - .05f);
            for (size_t k = 0; k + 1 < crossings.size(); k += 2)
                Side(crossings[k], crossings[k + 1], coreN, -1.f);
            placed.push_back({{low.x - 1.f, low.y - 1.f}, {high.x + 1.f, coreN + m_kit.corridor}});
        }
        if (m_plan.core) placed.push_back({{m_plan.coreU0 - .8f, coreN - .2f}, {m_plan.coreU1 + .8f, coreN + 2.4f}});
        if (m_plan.entrance)
        {
            placed.push_back({{m_plan.entranceU - 1.4f, coreN}, {m_plan.entranceU + 1.4f, high.y + 1.f}});
            placed.push_back({{std::min(m_plan.entranceU, coreU) - 1.f, coreN}, {std::max(m_plan.entranceU, coreU) + 1.f, coreN + 2.4f}});
        }
        // A footprint centred at (u, n) in the plan frame, facing +n or -n.
        const auto tryPut = [&](const std::string& name, glm::vec2 centre, float facing) {
            const auto* prop = m_kit.FindProp(name);
            if (!prop) return false;
            const glm::vec2 half = prop->size * .5f;
            const Rect rect{centre - half, centre + half};
            if (std::any_of(placed.begin(), placed.end(), [&](const Rect& other) { return rect.Overlaps(other, .1f); }))
                return false;
            const glm::vec2 a = rect.lo - glm::vec2(.05f), b = rect.hi + glm::vec2(.05f);
            if (!m_plan.Fits({m_plan.At(a.x, a.y), m_plan.At(b.x, a.y), m_plan.At(b.x, b.y), m_plan.At(a.x, b.y)}))
                return false;
            placed.push_back(rect);
            ++m_room;
            PutProp(name, *prop, m_plan.At(centre.x, centre.y), m_plan.n * facing);
            return true;
        };
        for (const auto& item : m_kit.items)
        {
            const auto* prop = m_kit.FindProp(item.prop);
            if (!prop) continue;
            if (item.at == "core")
            {
                // Beside the core's door as the kit says, else on its other side, else the nearest
                // free place along that row, then the row behind the front strip.
                bool put = tryPut(item.prop, {coreU + item.offset.x, coreN + item.offset.y}, 1.f) ||
                    tryPut(item.prop, {coreU - item.offset.x, coreN + item.offset.y}, 1.f);
                for (const float n : {coreN + item.offset.y, high.y - 1.8f - prop->size.y * .5f})
                    for (float d = .25f; !put && d < high.x - low.x; d += .25f)
                        put = tryPut(item.prop, {coreU + item.offset.x + d, n}, 1.f) ||
                            tryPut(item.prop, {coreU + item.offset.x - d, n}, 1.f);
            }
            else if (item.at == "front")
            {
                // Its back against the front wall (the frontmost wall along each line u), swept
                // along the front: one wherever it fits, the next at least `spacing` on.
                const float step = .25f;
                for (float u = low.x + prop->size.x * .5f; u < high.x;)
                {
                    const auto crossings = m_plan.CrossingsAlongN(u);
                    const bool put = crossings.size() >= 2 &&
                        tryPut(item.prop, {u, crossings.back() - .05f - prop->size.y * .5f}, -1.f);
                    u += put ? std::max(item.spacing.x, prop->size.x + .2f) : step;
                }
            }
            else if (item.at == "rows")
                // Rows `spacing.y` apart from behind the front strip back; along each, swept like the
                // front's.
                for (float n = high.y - 1.8f - prop->size.y * .5f; n > low.y; n -= item.spacing.y)
                    for (float u = low.x + prop->size.x * .5f; u < high.x;)
                        u += tryPut(item.prop, {u, n}, 1.f) ? std::max(item.spacing.x, prop->size.x + .2f) : .25f;
        }
    }
};

void AssembleOutline(const BuildingKitDefinition& kit, const BuildingAssemblySpec& spec, Placements& out)
{
    const float W = kit.bay, G = kit.ground, F = kit.floor, C = kit.crown;
    const bool tower = kit.IsTower();
    const int floors = std::max(1, spec.floors);
    const auto level = [&](int f) { return f == 0 ? 0.f : G + (f - 1) * F; };
    const float span = tower ? W * float(kit.blockBays) : W;
    // Too little room in front for what the kit's ground bays put on the sidewalk (frontRoom):
    // the plain bay and the entrance are laid as the kit's flush ones.
    const float clearFront = .3f;        // m kept free between a stoop or railing and the roadbed
    const auto tight = [&](float reach, const std::string& role) {
        return spec.frontRoom > 0.f && !role.empty() && reach + clearFront > spec.frontRoom && !kit.Module(role).empty();
    };
    const bool tightEntrance = tight(kit.frontRoom.entranceReach, kit.frontRoom.entrance);
    const std::string entranceRole = tightEntrance ? kit.frontRoom.entrance : std::string("ground.entrance");
    const std::string ground = !spec.groundRole.empty() ? spec.groundRole
        : kit.groundDefault != kit.frontRoom.ground && tight(kit.frontRoom.groundReach, kit.frontRoom.ground)
            ? kit.frontRoom.ground : kit.groundDefault;
    // The entrance door's foot over the ground floor: the stoop's height, or the flush entrance's sill.
    float entranceRaise = kit.firstFloorRaise;
    if (tightEntrance)
    {
        const auto found = kit.doors.find(kit.Module(entranceRole));
        entranceRaise = found != kit.doors.end() && !found->second.empty() ? found->second.front().position.y : 0.f;
    }
    const std::string& blind = kit.Module("floor.blind");
    const std::string& pier = kit.Module("corner.outer").empty() ? kit.Module("corner") : kit.Module("corner.outer");

    // Tiers from the ground up, each at least a floor tall.
    std::vector<const BuildingTier*> tiers;
    for (const auto& tier : spec.tiers) tiers.push_back(&tier);
    std::stable_sort(tiers.begin(), tiers.end(), [](const BuildingTier* a, const BuildingTier* b) {
        return a->fromFloor < b->fromFloor;
    });
    std::vector<int> starts;
    for (size_t t = 0; t < tiers.size(); ++t)
    {
        const int from = t == 0 ? 0 : std::max(starts.back() + 1, tiers[t]->fromFloor);
        if (from >= floors) { tiers.resize(t); break; }
        starts.push_back(from);
    }
    Random random(spec.seed);
    // Overlays (fire escapes): whether this building has one and on which wall (OverlayRule),
    // from a sequence of their own so the other choices stay as they were.
    struct OverlayPick { bool on = false, front = false, placed = false; double column = 0.0; };
    std::map<std::string, OverlayPick> overlayPicks;
    for (const auto& overlay : kit.overlays)
    {
        Random pick(HashText(uint64_t(spec.seed) * 0x9E3779B97F4A7C15ull + 0x5BD1E995ull, overlay.first));
        const auto rule = kit.RuleOf(overlay.first);
        auto& choice = overlayPicks[overlay.first];
        choice.on = pick.Next() < rule.chance;
        choice.front = pick.Next() < rule.front;
        choice.column = pick.Next();
    }
    // The stair core (Floors + core): a rectangle along tier 0's front edge, placed where it
    // fits nearest the middle of the plan, up through every tier it fits in.
    struct Core { bool active = false, ended = false; glm::vec2 origin{0.f}, u{1.f, 0.f}, n{0.f, 1.f}; } core;
    size_t lastCore = size_t(-1);
    const float coreWidth = kit.pieces.core.x, coreDepth = kit.pieces.core.y;
    // Modular: the floor kits of the ground floor and the floors above; the entrance and the
    // front's bay lines, as the walls lay them.
    std::shared_ptr<const BuildingFloorKitDefinition> floorKits[2];
    if (spec.interior == InteriorModular)
    {
        floorKits[0] = BuildingGroundFloorKit(kit, spec);
        floorKits[1] = BuildingUpperFloorKit(kit, spec);
    }
    bool hasEntrance = false;
    glm::vec2 entrancePoint(0.f);
    // The entrance bay: its start on the front's outside face, along the front, into the building.
    glm::vec2 entranceStart(0.f), entranceAlong(1.f, 0.f), entranceIn(0.f, -1.f);
    float entranceWidth = 0.f;
    std::vector<glm::vec2> frontGrid;
    const auto coreQuad = [&](float margin) {
        const glm::vec2 o = core.origin - core.u * margin + core.n * margin;
        const glm::vec2 x = core.u * (coreWidth + 2.f * margin), z = core.n * (coreDepth + 2.f * margin);
        return std::array<glm::vec2, 4>{o, o + x, o + x - z, o - z};
    };
    // A raised door (a stoop's entrance, a service door's sill) gets a landing inside it and steps
    // down to the ground floor (unit roof slabs, 0.18 m risers, 0.28 m treads): `start` on the
    // facade's outside face, `width` along it, `raise` the door's foot over the floor.
    const auto landingDepth = [](float raise) {
        return 1.2f + float(std::max(1, int(std::ceil(raise / .18f))) - 1) * .28f;
    };
    const auto landing = [&](glm::vec2 start, glm::vec2 along, glm::vec2 in, float width, float raise) {
        const std::string& slab = kit.Prop("roof_slab");
        const float length = 1.2f, run = .28f;
        const int risers = std::max(1, int(std::ceil(raise / .18f)));
        const float rise = raise / float(risers);
        const glm::vec2 origin = start + along * .05f + in * (kit.pieces.wall - .02f);
        const float yaw = std::atan2(-along.y, along.x);
        Put(out, slab, "interior.landing", {origin.x, 0.f, origin.y}, yaw, {width, raise, length}, FaceNone, 0, 0);
        for (int k = 1; k < risers; ++k)
        {
            const glm::vec2 at = origin + in * (length + float(k - 1) * run);
            Put(out, slab, "interior.landing", {at.x, 0.f, at.y}, yaw, {width, raise - float(k) * rise, run}, FaceNone, 0, 0);
        }
    };
    // The service door module's sill over the ground floor (its door's foot; kit.json "doors").
    float serviceSill = 0.f;
    if (const auto found = kit.doors.find(kit.Module("ground.service")); found != kit.doors.end() && !found->second.empty())
        serviceSill = found->second.front().position.y;
    // Basement storeys under the ground floor (see the walls): masonry kits with a floor window.
    const int basementStoreys = tower || kit.Module("floor.window").empty() || kit.plinth.mesh.empty() ||
        !spec.baseCourse || spec.foundation <= kit.plinth.depth ? 0
        : std::max(0, static_cast<int>(std::floor((spec.foundation - kit.plinth.depth) / std::max(F, .5f))));
    for (size_t t = 0; t < tiers.size(); ++t)
    {
        const BuildingTier& tier = *tiers[t];
        const int f0 = starts[t], f1 = t + 1 < tiers.size() ? starts[t + 1] : floors;
        const bool topTier = t + 1 == tiers.size();
        const float base = level(f0), top = level(f1);
        // Masonry: the walls' bays to `top`, the cornice (street edges) to top + C, the plain walls'
        // parapet to top + 0.6 C, the roof under the parapet's top. Towers: the crown (a screen on
        // the top tier, a parapet on the ones below) on every edge, the roof at `top`.
        const float crownHeight = tower ? (topTier ? C : 1.1f) : C;
        const float parapet = tower ? crownHeight : C * .6f;
        // A masonry tier under another has its roof at its top floor line (the tier above
        // stands on it; its parapet stands round it).
        const float roof = tower || !topTier ? top : top + parapet;

        std::vector<int> kinds = tier.edges;
        const auto outer = CleanBuildingOutline(tier.outline, &kinds);
        if (outer.size() < 3) continue;
        std::vector<std::vector<glm::vec2>> rings{outer}, courts;
        std::vector<std::vector<int>> ringKinds{kinds};
        for (const auto& court : tier.courts)
        {
            std::vector<int> courtKinds;
            auto ring = CleanBuildingOutline(court, &courtKinds, true);
            if (ring.size() < 3) continue;
            courts.push_back(ring);
            rings.push_back(std::move(ring));
            ringKinds.push_back(std::move(courtKinds));
        }
        int face = static_cast<int>(t) * BuildingTierFaces;
        // A ring's edges (0 the outline, then the courts), its faces numbered on from firstFace.
        const auto edgesOf = [&](size_t r, int firstFace) {
            const auto& ring = rings[r];
            const size_t n = ring.size();
            std::vector<OutlineEdge> edges(n);
            for (size_t i = 0; i < n; ++i)
            {
                auto& edge = edges[i];
                const glm::vec2 delta = ring[(i + 1) % n] - ring[i];
                edge.a = ring[i];
                edge.length = glm::length(delta);
                edge.d = delta / std::max(edge.length, 1e-6f);
                edge.n = {-edge.d.y, edge.d.x};
                edge.kind = r == 0 ? ringKinds[r][i] : EdgeRear;
                edge.face = firstFace + static_cast<int>(i);
                edge.front = t == 0 && r == 0 && i == 0;
            }
            return edges;
        };
        // The bays an edge holds: whole bays stretched over it (masonry up to about 15 %, the rest
        // plain wall at both ends), party walls none.
        struct Bays { int columns = 0; float sx = 1.f, margin = 0.f, bay = 0.f; };
        const auto baysOf = [&](const OutlineEdge& edge) {
            Bays b;
            const float L = edge.length;
            if (tower)
            {
                b.columns = std::max(1, RoundHalfEven(L / span));
                b.sx = L / (b.columns * span);
            }
            else if (edge.kind != EdgeParty)
            {
                b.columns = RoundHalfEven(L / W);
                while (b.columns > 0 && L / (b.columns * W) < .85f) --b.columns;
                if (b.columns > 0) b.sx = std::min(L / (b.columns * W), 1.15f);
                b.margin = (L - b.columns * W * b.sx) * .5f;
            }
            else b.margin = L * .5f;
            b.bay = span * b.sx;
            return b;
        };
        const auto columnsOf = [&](const OutlineEdge& edge) { return baysOf(edge).columns; };
        const auto entranceOf = [&](const OutlineEdge& edge, int columns) {
            return edge.front && columns > 0 ? (tower
                ? (spec.entranceColumn >= 0 ? std::min(spec.entranceColumn, columns - 1) : columns / 2)
                : EntranceBay(kit, spec, columns)) : -1;
        };
        const auto outerEdges = edgesOf(0, face);
        // The front's bay lines and the entrance (tier 0's edge 0), for the interior.
        if (t == 0)
        {
            const auto& edge = outerEdges[0];
            const Bays b = baysOf(edge);
            const int entrance = entranceOf(edge, b.columns);
            for (int c = 0; c <= b.columns; ++c) frontGrid.push_back(edge.a + edge.d * (b.margin + c * b.bay));
            if (entrance >= 0)
            {
                hasEntrance = true;
                entrancePoint = edge.a + edge.d * (b.margin + (entrance + .5f) * b.bay);
                entranceStart = edge.a + edge.d * (b.margin + entrance * b.bay);
                entranceAlong = edge.d;
                entranceIn = -edge.n;
                entranceWidth = b.bay;
            }
        }
        // The inside, before the walls (the interior chooses the service doors' bays and closes
        // the windows a partition stands behind): the floor (the outline moved in to the walls'
        // inside faces, less its courts and the core's shaft) and the stair core.
        const float wallDepth = kit.pieces.wall;
        std::vector<glm::vec2> inside;
        std::vector<std::vector<glm::vec2>> holes;
        bool withCore = false;
        if (spec.interior != InteriorNone)
        {
            inside = InsetBuildingOutline(outer, wallDepth);
            for (const auto& court : courts) holes.push_back(InsetBuildingOutline(court, wallDepth));
            if (spec.interior >= InteriorFloorsCore && !core.ended)
            {
                if (t == 0)
                {
                    // Candidates on a half-metre grid in the front edge's frame; the nearest the middle wins.
                    core.u = glm::normalize(outer[1] - outer[0]);
                    core.n = {-core.u.y, core.u.x};
                    glm::vec2 low(1e9f), high(-1e9f), middle(0.f);
                    float area = 0.f;
                    for (const auto& p : inside)
                    {
                        const glm::vec2 q(glm::dot(p, core.u), glm::dot(p, core.n));
                        low = glm::min(low, q);
                        high = glm::max(high, q);
                    }
                    const auto pieces = TriangulateBuildingOutline(inside, holes);
                    for (size_t k = 0; k + 2 < pieces.size(); k += 3)
                    {
                        const float a = std::abs(Cross(pieces[k + 1] - pieces[k], pieces[k + 2] - pieces[k])) * .5f;
                        middle += a * (pieces[k] + pieces[k + 1] + pieces[k + 2]) / 3.f;
                        area += a;
                    }
                    if (area > 0.f) middle /= area;
                    float best = std::numeric_limits<float>::max();
                    glm::vec2 chosen(0.f);
                    for (float a = low.x; a + coreWidth <= high.x + 1e-3f; a += .5f)
                        for (float b = high.y; b - coreDepth >= low.y - 1e-3f; b -= .5f)
                        {
                            core.origin = core.u * a + core.n * b;
                            const glm::vec2 centre = core.origin + core.u * (coreWidth * .5f) - core.n * (coreDepth * .5f);
                            const float score = glm::length(centre - middle);
                            if (score < best && QuadFits(coreQuad(.3f), inside, holes))
                            {
                                best = score;
                                chosen = core.origin;
                            }
                        }
                    core.active = best < std::numeric_limits<float>::max();
                    core.ended = !core.active;
                    core.origin = chosen;
                }
                else if (core.active && !QuadFits(coreQuad(.3f), inside, holes)) core.ended = true;
            }
            withCore = spec.interior >= InteriorFloorsCore && core.active && !core.ended;
            if (withCore)
            {
                const auto shaft = coreQuad(0.f);
                holes.emplace_back(shaft.begin(), shaft.end());
            }
        }
        // Modular: the floor plan the furnishing sees (per floor: its height, the entrance's, the
        // rooms chosen by hand).
        const bool modular = spec.interior == InteriorModular;
        FloorPlan plan;
        const auto floorY = [&](int f) { return f == 0 ? .02f : level(f) + (f == f0 ? .01f : 0.f); };
        if (modular)
        {
            plan.inside = &inside;
            plan.holes = &holes;
            plan.u = core.u;
            plan.n = core.n;
            plan.core = withCore;
            if (withCore)
            {
                plan.coreU0 = plan.U(core.origin);
                plan.coreU1 = plan.coreU0 + coreWidth;
                plan.coreFront = plan.N(core.origin);
            }
            for (const auto& point : frontGrid) plan.grid.push_back(plan.U(point));
            plan.entranceU = plan.U(entrancePoint);
            // The other outside walls' piers (party walls have none: a partition meets them anywhere).
            float low = std::numeric_limits<float>::max(), high = -low;
            for (const auto& point : inside) { low = std::min(low, plan.N(point)); high = std::max(high, plan.N(point)); }
            plan.pierReach = .15f * W;
            for (const auto& edge : outerEdges)
            {
                if (edge.front || edge.kind == EdgeParty || tower) continue;
                const Bays b = baysOf(edge);
                const float along = std::abs(glm::dot(edge.d, plan.u));
                const bool back = plan.N(edge.a + edge.d * (edge.length * .5f)) < (low + high) * .5f;
                for (int c = 0; c <= b.columns && b.columns > 0; ++c)
                {
                    const glm::vec2 line = edge.a + edge.d * (b.margin + c * b.bay);
                    if (along > .9f && back) plan.backGrid.push_back(plan.U(line));
                    else if (along < .1f) plan.sideGrid.push_back(plan.N(line));
                }
            }
        }
        // Service doors (spec.backDoors, the kit's ground.service), lowest tier: one on every alley
        // wall, on the first rear wall, and by seed on a corner lot's other street faces of three
        // bays or more. The bay is the interior's: never one the stair core stands behind; on a
        // corridor floor where the corridor meets the wall (its end, not a room), on an open floor
        // the bay nearest the core (the back of the shop). Among bays as good, and without a
        // furnished plan among all, a bay by seed. Drawn from a sequence of their own for every
        // edge, so the other choices and the other edges' doors stay put.
        std::vector<int> serviceColumn(outerEdges.size(), -1);
        struct ServiceWay { glm::vec2 start, along, in; float width; };
        std::vector<ServiceWay> serviceWays;
        if (!tower && t == 0 && spec.backDoors != 0 && !kit.Module("ground.service").empty())
        {
            Random doors(HashText(uint64_t(spec.seed) * 0x9E3779B97F4A7C15ull + 0x2545F491ull, "service"));
            const BuildingFloorKitDefinition* groundKit = modular && inside.size() >= 3 ? floorKits[0].get() : nullptr;
            const auto band = groundKit && !groundKit->open ? CorridorOf(*groundKit, plan) : CorridorBand{};
            const float corridorMiddle = band.middle, corridorHalf = band.half;
            const glm::vec2 coreBack = core.origin + core.u * (coreWidth * .5f) - core.n * coreDepth;
            glm::vec2 planMiddle(0.f);
            for (const auto& point : inside) planMiddle += point / float(std::max<size_t>(1, inside.size()));
            std::vector<glm::vec2> coreRing;
            if (withCore) { const auto quad = coreQuad(.3f); coreRing.assign(quad.begin(), quad.end()); }
            bool rear = false;
            for (size_t i = 0; i < outerEdges.size(); ++i)
            {
                const double roll = doors.Next(), where = doors.Next();
                const auto& edge = outerEdges[i];
                const Bays b = baysOf(edge);
                if (b.columns < 1 || edge.front) continue;
                bool want = edge.kind == EdgeAlley;
                if (edge.kind == EdgeRear && !rear) want = rear = true;
                if (edge.kind == EdgeStreet && b.columns >= 3) want = roll < .5;
                if (!want) continue;
                std::vector<std::pair<float, int>> scored;   // (how far from the interior's way, column)
                for (int c = 0; c < b.columns; ++c)
                {
                    const glm::vec2 door = edge.a + edge.d * (b.margin + (c + .5f) * b.bay) - edge.n * wallDepth;
                    if (!coreRing.empty() && (InRing(door - edge.n * .6f, coreRing) || InRing(door - edge.n * 1.4f, coreRing)))
                        continue;   // the stair core behind it
                    float score = 0.f;
                    if (groundKit && !groundKit->open)
                        score = std::max(0.f, std::abs(plan.N(door) - corridorMiddle) + .5f - corridorHalf);
                    else if (groundKit) score = glm::length(door - (withCore ? coreBack : planMiddle));
                    scored.emplace_back(score, c);
                }
                if (scored.empty()) continue;
                float best = std::numeric_limits<float>::max();
                for (const auto& entry : scored) best = std::min(best, entry.first);
                std::vector<int> good;
                for (const auto& entry : scored)
                    if (entry.first <= best + .25f) good.push_back(entry.second);
                const int c = good[std::min(good.size() - 1, size_t(where * double(good.size())))];
                serviceColumn[i] = c;
                serviceWays.push_back({edge.a + edge.d * (b.margin + c * b.bay), edge.d, -edge.n, b.bay});
            }
        }
        // The furnished floors (laid out here, put in after the walls as before), the ground floor
        // keeping the ways in from the service doors clear.
        std::vector<Placements> furnished(size_t(f1 - f0));
        if (modular)
            for (int f = f0; f < f1; ++f)
            {
                const auto& floorKit = floorKits[f == 0 ? 0 : 1];
                if (!floorKit) continue;
                plan.floor = f;
                plan.y = floorY(f);
                plan.ceiling = f + 1 < f1 ? level(f + 1) - .25f : roof - .3f;
                plan.entrance = f == 0 && hasEntrance;
                plan.roomTypes.clear();
                for (const auto& room : spec.roomTypes)
                    if (room.floor == f) plan.roomTypes[room.room] = room.type;
                plan.outsideWays.clear();
                if (f == 0)
                    for (const auto& way : serviceWays)
                    {
                        // The doorway and the landing's steps inside it, a door's width and more.
                        const glm::vec2 middle = way.start + way.along * (way.width * .5f) + way.in * wallDepth;
                        const float depth = (serviceSill > .05f ? landingDepth(serviceSill) : 0.f) + 1.2f;
                        glm::vec2 lo(std::numeric_limits<float>::max()), hi(-std::numeric_limits<float>::max());
                        for (const glm::vec2 corner : {middle - way.along * .65f, middle + way.along * .65f,
                                 middle - way.along * .65f + way.in * depth, middle + way.along * .65f + way.in * depth})
                        {
                            const glm::vec2 q(plan.U(corner), plan.N(corner));
                            lo = glm::min(lo, q);
                            hi = glm::max(hi, q);
                        }
                        plan.outsideWays.emplace_back(lo, hi);
                    }
                FloorFurnisher(*floorKit, plan, furnished[size_t(f - f0)],
                    uint64_t(spec.seed) * 1000003ull + uint64_t(f) * 7919ull + 17ull).Furnish();
            }
        // The wall an overlay (fire escape) goes on when it is not on the front: the first alley
        // wall wide enough for it, else the first rear wall.
        const auto overlayEdge = [&](int spanBays) {
            for (const int kind : {int(EdgeAlley), int(EdgeRear)})
                for (size_t i = 0; i < outerEdges.size(); ++i)
                    if (outerEdges[i].kind == kind && columnsOf(outerEdges[i]) >= spanBays) return int(i);
            return -1;
        };
        for (size_t r = 0; r < rings.size(); ++r)
        {
            const auto& ring = rings[r];
            const size_t n = ring.size();
            const std::vector<OutlineEdge> edges = r == 0 ? outerEdges : edgesOf(r, face);
            face += static_cast<int>(n);
            // Walls: whole bays stretched over each edge (masonry up to about 15 %, the rest
            // plain wall at both ends), party walls blind.
            for (const auto& edge : edges)
            {
                const size_t edgeIndex = size_t(&edge - edges.data());
                const float L = edge.length;
                const float yaw = std::atan2(-edge.d.y, edge.d.x);
                const auto at = [&](float along, float y) {
                    return glm::vec3(edge.a.x + edge.d.x * along, y, edge.a.y + edge.d.y * along);
                };
                // The base course: under the lowest tier's walls, `proud` out from the facade and
                // past both ends (the corners close), through the wall. Party walls too: the
                // neighbour is raised by its own ground (or the lot beside is open), so a party
                // wall can stand over open ground; against a neighbour it is hidden.
                // Basement storeys: where the base course runs deeper than a storey plus the kit's
                // own plinth depth (a building on a slope, BuildingAssembly.foundation), the outside
                // walls of a masonry kit carry rows of its floor windows below the ground floor
                // down to the plinth (a hillside building's lower floors), the plinth under them.
                const int basement = t == 0 && edge.kind != EdgeParty ? basementStoreys : 0;
                const float low = base - float(basement) * F;
                if (t == 0 && !kit.plinth.mesh.empty() && spec.baseCourse)
                {
                    const float proud = kit.plinth.proud;
                    const float down = (spec.foundation > 0.f ? spec.foundation : kit.plinth.depth) - (base - low);
                    const glm::vec2 start = edge.a - edge.d * proud + edge.n * proud;
                    Put(out, kit.plinth.mesh, "plinth", glm::vec3(start.x, low - down, start.y), yaw,
                        {L + 2.f * proud, down + kit.plinth.height, proud + kit.pieces.wall * .9f},
                        edge.face, -1, f0);
                }
                const Bays bays = baysOf(edge);
                const int columns = bays.columns;
                const float sx = bays.sx, margin = bays.margin, bay = bays.bay;
                const float wallTop = top + parapet;
                if (!tower)
                {
                    // Plain wall: on the edge's face, not a bay (column -1, no size).
                    const auto plain = [&](float along, float y, float length, float height, int floor) {
                        Put(out, blind, "floor.blind", at(along, y), yaw, {length / W, height / F, 1.f}, edge.face, -1,
                            floor);
                    };
                    if (columns == 0) plain(0.f, low, L, wallTop - low, f0);
                    else
                    {
                        if (margin > .01f)
                        {
                            plain(0.f, low, margin, wallTop - low, f0);
                            plain(L - margin, low, margin, wallTop - low, f0);
                        }
                        if (edge.kind != EdgeStreet)   // the plain parapet over the windows
                            plain(margin, top, L - 2.f * margin, parapet, f1);
                    }
                    // The plain walls' inside on each storey's wall material (the floor kit's
                    // surfaces): a lining over the kit's plain inside face, the storey's partition
                    // piece laid thin against it from the floor to the ceiling, between the corners
                    // of the inside ("interior.lining"; the bays' insides are the kit's innerParts).
                    if (modular && inside.size() >= 3)
                    {
                        const auto& before = edges[(edgeIndex + n - 1) % n];
                        const auto& after = edges[(edgeIndex + 1) % n];
                        // Where this wall's inside face meets a neighbour's, along the edge from its start.
                        const auto meets = [&](const OutlineEdge& other, float fallback) {
                            const float turn = Cross(other.d, edge.d);
                            if (std::abs(turn) < 1e-3f) return fallback;
                            const glm::vec2 from = (edge.a - edge.n * wallDepth) - (other.a - other.n * wallDepth);
                            return -Cross(other.d, from) / turn;
                        };
                        const float start = meets(before, 0.f), end = meets(after, L);
                        const auto lining = [&](float from, float to) {
                            from = std::max(from, start);
                            to = std::min(to, end);
                            if (to - from < .05f) return;
                            for (int f = f0; f < f1; ++f)
                            {
                                const auto& floorKit = floorKits[f == 0 ? 0 : 1];
                                if (!floorKit || floorKit->surfaces.wall.empty()) continue;
                                const float y = floorY(f), ceiling = f + 1 < f1 ? level(f + 1) - .25f : roof - .3f;
                                const glm::vec2 p = edge.a + edge.d * from - edge.n * (wallDepth + LiningOut);
                                Put(out, floorKit->partitionMesh, "interior.lining", {p.x, y, p.y}, yaw,
                                    {to - from, ceiling - y, LiningThickness / std::max(floorKit->partition, .02f)},
                                    edge.face, -1, f);
                            }
                        };
                        if (columns == 0) lining(0.f, L);
                        else if (margin > .01f)
                        {
                            lining(0.f, margin);
                            lining(L - margin, L);
                        }
                    }
                }
                const int entrance = entranceOf(edge, columns);
                if (edge.front)
                {
                    if (entrance >= 0)
                    {
                        // Steps down to the street where the ground in front lies below the ground
                        // floor (spec.entranceDrop: a building raised onto sloping ground): a solid
                        // base under the entrance's own steps (kit plinth "stoop": their span along the
                        // bay and how far out they reach, at the module's size), then plinth-box steps
                        // on from their foot, 0.18 m risers at most, 0.28 m treads, their feet buried.
                        if (spec.entranceDrop > .05f && !kit.plinth.mesh.empty())
                        {
                            const float scale = bay / std::max(W, .01f);
                            float x0 = tightEntrance ? 0.f : kit.plinth.stoop.x * scale;
                            float x1 = tightEntrance ? 0.f : kit.plinth.stoop.y * scale;
                            if (x1 - x0 < .5f) { x0 = .05f * bay; x1 = .95f * bay; }
                            const float reach = tightEntrance ? 0.f : kit.plinth.stoop.z, drop = spec.entranceDrop, run = .28f;
                            const int risers = std::max(1, int(std::ceil(drop / .18f)));
                            const float rise = drop / float(risers), foot = drop + .3f;
                            const float stepYaw = std::atan2(-edge.d.y, edge.d.x);
                            // A box along the facade from a0 to a1 (from the entrance bay's start), from
                            // `near` to `far` out from it, from -foot up to `top`.
                            const auto block = [&](float a0, float a1, float nearOut, float farOut, float top) {
                                const glm::vec2 at = entranceStart + edge.d * a0 + edge.n * farOut;
                                Put(out, kit.plinth.mesh, "plinth.steps", {at.x, base - foot, at.y}, stepYaw,
                                    {a1 - a0, top + foot, farOut - nearOut}, edge.face, entrance, f0);
                            };
                            if (reach > .01f) block(x0, x1, 0.f, reach, 0.f);
                            // Straight out where the flight ends short of the roadbed (spec.frontRoom);
                            // else a landing and the flight turned along the facade, toward the longer
                            // side of the front; with no room for a landing either the door opens over
                            // the base.
                            const float room = spec.frontRoom > 0.f ? spec.frontRoom - clearFront : 1e9f;
                            const float landingOut = std::min(1.2f, room - reach);
                            if (reach + float(risers) * run <= room)
                                for (int k = 0; k < risers; ++k)
                                    block(x0, x1, reach + float(k) * run, reach + float(k + 1) * run, -float(k + 1) * rise);
                            else if (landingOut >= .8f)
                            {
                                const bool toEnd = columns - 1 - entrance >= entrance;      // more wall after the bay
                                const float before = margin + float(entrance) * bay;       // wall before the bay's start
                                const float after = margin + float(columns - entrance) * bay;
                                const int fit = std::min(risers, std::max(0, int(((toEnd ? after - x1 : before + x0) - .1f) / run)));
                                block(x0, x1, reach, reach + landingOut, 0.f);
                                for (int k = 0; k < fit; ++k)
                                {
                                    const float a = toEnd ? x1 + float(k) * run : x0 - float(k + 1) * run;
                                    block(a, a + run, reach, reach + landingOut, -float(k + 1) * drop / float(std::max(fit, 1)));
                                }
                            }
                        }
                    }
                }
                // Overlays (fire escapes), every floor above the ground: on the front clear of the
                // entrance, or on the lowest tier's first alley wall wide enough (else its first rear
                // wall), at a column by seed.
                struct Escape { std::string role; int start = 0, span = 0; };
                std::vector<Escape> escapes;
                if (!tower && columns > 0 && t == 0 && r == 0)
                    for (const auto& [role, spanBays] : kit.overlays)
                    {
                        auto& pick = overlayPicks[role];
                        if (!pick.on || pick.placed) continue;
                        if (pick.front ? !edge.front : int(edgeIndex) != overlayEdge(spanBays)) continue;
                        if (columns < spanBays + (edge.front ? 1 : 0)) continue;
                        const int start = edge.front ? (entrance >= spanBays ? 0 : columns - spanBays)
                            : std::min(columns - spanBays, int(pick.column * double(columns - spanBays + 1)));
                        escapes.push_back({role, start, spanBays});
                        pick.placed = true;
                    }
                for (int c = 0; c < columns; ++c)
                {
                    const float x = margin + c * bay;
                    const auto put = [&](const std::string& role, int floor, glm::vec3 scale, float height) {
                        Put(out, kit.Module(role), role, at(x, level(floor)), yaw, scale, edge.face, c, floor, false,
                            {bay, height});
                    };
                    if (tower)
                    {
                        int f = f0;
                        if (f == 0)
                        {
                            put(c == entrance ? "ground.entrance" : "ground.lobby", 0, {sx, 1.f, 1.f}, G);
                            f = 1;
                        }
                        while (f < f1)
                        {
                            if (f1 - f >= 4) { put("floor.block4", f, {sx, 1.f, 1.f}, 4.f * F); f += 4; }
                            else { put("floor.block1", f, {sx, 1.f, 1.f}, F); f += 1; }
                        }
                        put(topTier ? "crown.screen" : "crown.parapet", f1, {sx, 1.f, 1.f}, crownHeight);
                        continue;
                    }
                    for (int k = 1; k <= basement; ++k)
                        Put(out, kit.Module("floor.window"), "basement.window", at(x, base - float(k) * F), yaw,
                            {sx, 1.f, 1.f}, edge.face, c, -k, false, {bay, F});
                    const bool service = r == 0 && c == serviceColumn[edgeIndex];
                    // The ground against this bay (a building seated in a slope): a floor it covers
                    // by groundBlind or more is plain wall.
                    const float groundOver = spec.groundLine.empty() || blind.empty() ? -1e30f
                        : GroundOverSpan(spec.groundLine, edge.a + edge.d * x, edge.d, bay);
                    for (int f = f0; f < f1; ++f)
                    {
                        if (groundOver >= level(f) + spec.groundBlind)
                        {
                            const float height = f == 0 ? G : F;
                            Put(out, blind, "floor.blind", at(x, level(f)), yaw, {bay / W, height / F, 1.f}, edge.face, c,
                                f, false, {bay, height});
                        }
                        else if (f > 0) put("floor.window", f, {sx, 1.f, 1.f}, F);
                        else if (service && c != entrance) put("ground.service", 0, {sx, 1.f, 1.f}, G);
                        else if (edge.kind == EdgeStreet) put(c == entrance ? entranceRole : ground, 0, {sx, 1.f, 1.f}, G);
                        else put("floor.window", 0, {sx, G / F, 1.f}, G);
                    }
                    if (edge.kind == EdgeStreet) put("crown.cornice", f1, {sx, 1.f, 1.f}, C);
                    if (edge.kind == EdgeStreet && spec.extra == "Scaffolding")
                        for (int f = f0; f < f1; ++f)
                            Put(out, kit.Prop("scaffold_bay"), "prop.scaffold_bay", at(x, level(f)), yaw,
                                {bay / 2.f, (f == 0 ? G : F) / 3.f, 1.f}, edge.face, c, f, true);
                }
                for (const auto& escape : escapes)
                {
                    // Not on floors the ground covers (their bays are plain wall).
                    const float buried = spec.groundLine.empty() ? -1e30f
                        : GroundOverSpan(spec.groundLine, edge.a + edge.d * (margin + escape.start * bay), edge.d,
                            float(escape.span) * bay);
                    for (int f = std::max(1, f0); f < f1; ++f)
                        if (buried < level(f) + spec.groundBlind)
                            Put(out, kit.Module(escape.role), escape.role, at(margin + escape.start * bay, level(f)), yaw,
                                {sx, 1.f, 1.f}, edge.face, escape.start, f, true);
                }
                // The ground bays' railing out on the sidewalk (a brownstone's areaway) turns back to
                // the facade at both ends of the front (kit role ground.railingEnd), where the end bay
                // is the plain ground bay: the stoop's cheek wall closes an entrance bay's side.
                if (!tower && f0 == 0 && r == 0 && edge.kind == EdgeStreet && columns > 0 && ground == kit.groundDefault)
                    for (int end = 0; end < 2; ++end)
                    {
                        const int c = end == 0 ? 0 : columns - 1;
                        if (c == entrance || c == serviceColumn[edgeIndex]) continue;
                        Put(out, kit.Module("ground.railingEnd"), "ground.railingEnd",
                            at(margin + float(end * columns) * bay, level(0)), yaw, glm::vec3(1.f), edge.face, c, 0,
                            true);
                    }
                if (!tower && edge.front && columns > 0)
                {
                    if (spec.extra == "Wall lamps")
                        for (int k = 0; k < 2; ++k)
                            Put(out, kit.Prop("wall_lamp"), "prop.wall_lamp",
                                at(margin + (entrance + k) * bay + (k == 0 ? .12f : -.12f), kit.firstFloorRaise + 2.7f),
                                yaw, glm::vec3(1.f), edge.face, entrance, 0, true);
                }
            }
            // Corners. Outward: the walls close by themselves; a pier dresses the edge and a cap
            // closes the wedge the two crowns leave open. Inward: a filler closes the gap the two
            // walls leave behind the corner. Both sheared onto the corner's angle.
            for (size_t i = 0; i < n; ++i)
            {
                const auto& in = edges[(i + n - 1) % n];
                const auto& outgoing = edges[i];
                const glm::vec2 v = ring[i];
                const float s = glm::dot(in.d, outgoing.n);   // sine of the turn: > 0 outward
                if (std::abs(s) < .17f) continue;               // nearly straight: nothing to close
                const bool street = in.kind == EdgeStreet || outgoing.kind == EdgeStreet;
                if (s > 0.f)
                {
                    const float pierTop = tower ? top + crownHeight : top + (street ? C : parapet);
                    const glm::vec2 axis = glm::normalize(in.d + outgoing.n);
                    Put(out, pier, "corner.outer", {v.x, base, v.y}, std::atan2(-axis.y, axis.x),
                        {1.f, pierTop - base, 1.f});
                    if ((tower || street) && s > .2f)
                    {
                        // The wedge the two crowns leave open is a kite: the corner, both crowns' outer
                        // ends and the point their fronts meet. The cap is the parallelogram from that
                        // point back along both fronts holding the kite (a square at a right angle;
                        // at a sharp corner it reaches into the walls, out of sight).
                        const float depth = kit.pieces.crownDepth;
                        const float det = Cross(in.n, outgoing.n);
                        const glm::vec2 tip = v + glm::vec2(depth * (outgoing.n.y - in.n.y), depth * (in.n.x - outgoing.n.x)) / det;
                        const float frame = Cross(-in.d, outgoing.d);
                        float along = 0.f, across = 0.f;   // back along the incoming front, the outgoing one
                        for (const glm::vec2 point : {v, v + depth * in.n, v + depth * outgoing.n})
                        {
                            const glm::vec2 q = point - tip;
                            along = std::max(along, Cross(q, outgoing.d) / frame);
                            across = std::max(across, Cross(-in.d, q) / frame);
                        }
                        const glm::vec2 origin = tip - along * in.d + across * outgoing.d;
                        PutSheared(out, kit.Module("crown.corner"), "crown.corner", {origin.x, top, origin.y},
                            in.d * along, outgoing.d * -across, tower ? crownHeight / 1.1f : 1.f);
                    }
                }
                else
                {
                    // Masonry: up to the top floor's ceiling (the roof covers the corner, its parapet
                    // ends level with the roof); towers: up through the crown standing above the roof.
                    const float wall = kit.pieces.wall;
                    PutSheared(out, kit.Module("corner.inner"), "corner.inner", {v.x, base, v.y},
                        in.d * (-wall / s), outgoing.d * (-wall / s), (tower ? top + crownHeight : roof - .3f) - base);
                }
            }
        }
        // Roof: the unit roof triangle mapped onto each of the outline's triangles (the top
        // floor's ceiling under it), 0.3 m thick.
        const auto triangles = TriangulateBuildingOutline(outer, courts);
        const std::string& roofTriangle = kit.Prop("roof_tri");
        float largest = 0.f;
        glm::vec2 middle = outer[0];
        std::vector<float> areas;
        for (size_t k = 0; k + 2 < triangles.size(); k += 3)
        {
            const glm::vec2 a = triangles[k], b = triangles[k + 1], c = triangles[k + 2];
            PutSheared(out, roofTriangle, "prop.roof_tri", {a.x, roof - .3f, a.y}, c - a, b - a, .3f);
            const float area = std::abs(Cross(b - a, c - a)) * .5f;
            areas.push_back(area);
            if (area > largest) { largest = area; middle = (a + b + c) / 3.f; }
        }
        // Interior: floor slabs (the inside laid out above, at every floor line of the tier), the
        // core per floor.
        if (spec.interior != InteriorNone)
        {
            if (withCore)
            {
                const float yaw = std::atan2(-core.u.y, core.u.x);
                for (int f = f0; f < f1; ++f)
                {
                    // A tall ground floor climbs in as many whole flights as fit its height (each
                    // a little taller or shorter than a floor's), not one flight stretched to it;
                    // the flights over the first have no doorway (core.flight) when the kit has one.
                    const std::string& flight = kit.Module("core.flight");
                    const int flights = f == 0 && !flight.empty() ? std::max(1, static_cast<int>(std::lround(G / F))) : 1;
                    const float rise = f == 0 ? G / float(flights) : F;
                    for (int k = 0; k < flights; ++k)
                    {
                        lastCore = out.size();
                        Put(out, k == 0 ? kit.Module("core.stair") : flight, "core.stair",
                            {core.origin.x, level(f) + float(k) * rise, core.origin.y}, yaw, {1.f, rise / F, 1.f});
                        if (lastCore == out.size()) lastCore = size_t(-1);   // the kit has no core
                    }
                }
            }
            const auto floorTriangles = TriangulateBuildingOutline(inside, holes);
            const std::string& floorTriangle = kit.Prop("floor_tri");
            // Floor 0 just over the ground; a tier's first floor a thin finish on the roof under it.
            for (int f = f0; f < f1; ++f)
            {
                const float y = floorY(f);
                const float thickness = f == f0 && f > 0 ? .05f : .25f;
                for (size_t k = 0; k + 2 < floorTriangles.size(); k += 3)
                {
                    const glm::vec2 a = floorTriangles[k], b = floorTriangles[k + 1], c = floorTriangles[k + 2];
                    PutSheared(out, floorTriangle, "interior.floor", {a.x, y - thickness, a.y}, c - a, b - a, thickness);
                }
            }
            // A raised entrance (a stoop: the kit's firstFloorRaise) and raised service doors (their
            // sill) get a landing inside the door and steps down to the ground floor.
            if (f0 == 0 && hasEntrance && !tower && entranceRaise > .05f)
                landing(entranceStart, entranceAlong, entranceIn, entranceWidth - .1f, entranceRaise);
            if (serviceSill > .05f)
                for (const auto& way : serviceWays)
                {
                    const float width = std::min(way.width - .1f, 1.5f);
                    landing(way.start + way.along * ((way.width - width) * .5f - .05f), way.along, way.in, width, serviceSill);
                }
            // Modular: each floor's furnishing (laid out above), then the hand's edits and the damage.
            if (modular)
                for (int f = f0; f < f1; ++f)
                {
                    const auto& floorKit = floorKits[f == 0 ? 0 : 1];
                    if (!floorKit) continue;
                    const float y = floorY(f);
                    const size_t first = out.size();
                    auto& laid = furnished[size_t(f - f0)];
                    out.insert(out.end(), std::make_move_iterator(laid.begin()), std::make_move_iterator(laid.end()));
                    EditFloor(out, first, *floorKit, floorKits[f == 0 ? 1 : 0].get(), spec, f, y);
                    // Wrecked by its ruin, ransacked by its disarray: per share the worse of the two.
                    const bool ruined = spec.ruin == RuinDamaged || spec.ruin == RuinPartlyCollapsed;
                    const float disarray = std::clamp(spec.disarray, 0.f, 1.f);
                    if (ruined || disarray > 0.f)
                    {
                        BuildingFloorKitDefinition::Damage damage = ruined ? floorKit->damage[spec.ruin - 1]
                            : BuildingFloorKitDefinition::Damage{};
                        const auto& left = floorKit->abandoned;
                        damage.removed = std::max(damage.removed, left.removed * disarray);
                        damage.tipped = std::max(damage.tipped, left.tipped * disarray);
                        damage.shifted = std::max(damage.shifted, left.shifted * disarray);
                        damage.walls = std::max(damage.walls, left.walls * disarray);
                        damage.doors = std::max(damage.doors, left.doors * disarray);
                        damage.debris = std::max(damage.debris, left.debris * disarray);
                        if (!ruined) damage.shift = left.shift;
                        // Litter in a standing building; a ruin's own debris plus the litter.
                        std::vector<std::string> strewn = ruined ? floorKit->debris : floorKit->litter;
                        if (ruined && disarray > 0.f)
                            strewn.insert(strewn.end(), floorKit->litter.begin(), floorKit->litter.end());
                        if (strewn.empty()) strewn = floorKit->debris;
                        WreckFloor(out, first, *floorKit, damage, strewn, f, y, inside, holes,
                            uint64_t(spec.seed) * 2654435761ull + uint64_t(f) * 40503ull + 99ull);
                    }
                }
        }
        if (!topTier || areas.empty()) continue;
        // Roof props: by seed, at random points of the roof (a triangle by its area).
        float total = 0.f;
        for (float area : areas) total += area;
        const auto randomPoint = [&]() {
            float pick = float(random.Next()) * total;
            size_t k = 0;
            while (k + 1 < areas.size() && pick > areas[k]) pick -= areas[k++];
            float u = float(random.Next()), w = float(random.Next());
            if (u + w > 1.f) { u = 1.f - u; w = 1.f - w; }
            const glm::vec2 a = triangles[3 * k], b = triangles[3 * k + 1], c = triangles[3 * k + 2];
            return a + (b - a) * u + (c - a) * w;
        };
        if (tower)
        {
            Put(out, kit.Prop("rooftop_plant"), "prop.rooftop_plant", {middle.x, roof, middle.y}, 0.f, glm::vec3(1.f));
            if (spec.extra == "Antenna")
            {
                const glm::vec2 p = randomPoint();
                Put(out, kit.Prop("antenna"), "prop.antenna", {p.x, roof, p.y}, 0.f, glm::vec3(1.f));
            }
            continue;
        }
        for (const auto& prop : kit.roof)
        {
            if (random.Next() >= (prop == "water_tank" ? .85 : 1.0)) continue;
            const glm::vec2 p = randomPoint();
            const float yaw = random.Next() < .5 ? 0.f : Pi / 2.f;
            Put(out, kit.Prop(prop), "prop." + prop, {p.x, roof, p.y}, yaw, glm::vec3(1.f));
        }
    }
    // The core's last floor: walls and a floor, no stairs (the roof or the tier above over it).
    if (lastCore < out.size() && !kit.Module("core.top").empty())
    {
        out[lastCore].mesh = kit.Module("core.top");
        out[lastCore].role = "core.top";
    }
}
}

std::vector<BuildingTier> BuildingRectangleTiers(const BuildingAssemblySpec& spec)
{
    std::vector<BuildingTier> tiers;
    const float width = spec.width, depth = spec.depth;
    if (!(width > .1f) || !(depth > .1f) || !std::isfinite(width) || !std::isfinite(depth)) return tiers;
    const auto rectangle = [](float x, float z, float w, float d) {
        return std::vector<glm::vec2>{{x, z}, {x + w, z}, {x + w, z - d}, {x, z - d}};
    };
    // Front, right, back, left: the sides party walls unless they have windows.
    tiers.push_back({0, rectangle(0.f, 0.f, width, depth),
        {EdgeStreet, (spec.sideWindows & 2) ? EdgeRear : EdgeParty, EdgeRear, (spec.sideWindows & 1) ? EdgeRear : EdgeParty},
        {}});
    const float setback = spec.setback;
    if (spec.podiumFloors > 0 && setback > 0.f && spec.podiumFloors < spec.floors && width > 2.f * setback &&
        depth > 2.f * setback)
        tiers.push_back({spec.podiumFloors, rectangle(setback, -setback, width - 2.f * setback, depth - 2.f * setback),
            {EdgeStreet, EdgeRear, EdgeRear, EdgeRear}, {}});
    return tiers;
}

BuildingAssemblySpec BuildingOutlineSpec(const BuildingAssemblySpec& spec)
{
    BuildingAssemblySpec out = spec;
    if (!out.tiers.empty()) return out;
    out.tiers = BuildingRectangleTiers(spec);
    // The set-back block's faces were 4-7 (a block's 4 after the podium's): tier 1's edges now.
    const auto face = [](int value) {
        return value >= 4 && value < BuildingTierFaces ? (value / 4) * BuildingTierFaces + value % 4 : value;
    };
    for (auto& entry : out.overrides) entry.face = face(entry.face);
    for (auto& entry : out.bayOverlays) entry.face = face(entry.face);
    for (auto& entry : out.breaches) entry.face = face(entry.face);
    return out;
}

std::shared_ptr<const BuildingFloorKitDefinition> BuildingGroundFloorKit(const BuildingKitDefinition& kit,
    const BuildingAssemblySpec& spec)
{
    return LoadBuildingFloorKit(spec.groundFloorKit.empty() ? kit.groundFloorKit : spec.groundFloorKit);
}

std::shared_ptr<const BuildingFloorKitDefinition> BuildingUpperFloorKit(const BuildingKitDefinition& kit,
    const BuildingAssemblySpec& spec)
{
    return LoadBuildingFloorKit(spec.floorKit.empty() ? kit.upperFloorKit : spec.floorKit);
}

std::string BuildingInteriorDoorKey(int floor, int room, int piece)
{
    return "i." + std::to_string(floor) + "." + std::to_string(room) + "." + std::to_string(piece);
}

std::string BuildingKitDoorKey(int face, int column, int floor, int leaf)
{
    return "k." + std::to_string(face) + "." + std::to_string(column) + "." + std::to_string(floor) + "." +
        std::to_string(leaf);
}

// A ruined masonry building's facade (spec.ruinOpenings): clusters of upper bays broken out
// (the module and its overlays gone, the floors behind showing), and on a partly collapsed one a
// ragged top, its top floor's bays gone in runs along each wall. Seeded by the building.
void BreakOpenings(const BuildingKitDefinition& kit, const BuildingAssemblySpec& spec, Placements& out)
{
    if (kit.IsTower()) return;
    const bool partly = spec.ruin == RuinPartlyCollapsed;
    const float share = spec.ruinOpenings >= 0.f ? spec.ruinOpenings : partly ? .14f : .06f;
    using Bay = std::tuple<int, int, int>;   // face, column, floor
    std::set<Bay> bays, broken;
    int top = 0;
    for (const auto& placement : out)
        if (!placement.overlay && placement.face >= 0 && placement.column >= 0 && placement.floor >= 1 &&
            placement.size.x > 0.f && placement.role.rfind("floor.", 0) == 0)
        {
            bays.insert({placement.face, placement.column, placement.floor});
            top = std::max(top, placement.floor);
        }
    if (bays.empty()) return;
    Random random(uint64_t(spec.seed) * 0x2545F4914F6CDD1Dull + 0x7A11ull);
    if (partly && top >= 2)
    {
        // The ragged top: along each wall, runs of the top floor's bays gone (a walk that
        // switches every few bays), sometimes the floor under them too.
        std::map<int, std::vector<int>> columns;
        for (const auto& [face, column, floor] : bays)
            if (floor == top) columns[face].push_back(column);
        for (auto& [face, list] : columns)
        {
            std::sort(list.begin(), list.end());
            bool gone = random.Next() < .5;
            for (const int column : list)
            {
                if (random.Next() < .3) gone = !gone;
                if (!gone) continue;
                broken.insert({face, column, top});
                if (random.Next() < .25 && bays.count({face, column, top - 1})) broken.insert({face, column, top - 1});
            }
        }
    }
    // Clusters of about three bays: a seed bay and some of its neighbours on the same wall.
    const std::vector<Bay> all(bays.begin(), bays.end());
    const int wanted = static_cast<int>(std::lround(share * double(all.size())));
    for (int guard = 0; int(broken.size()) < wanted && guard < 4 * wanted + 8; ++guard)
    {
        const auto [face, column, floor] = all[size_t(random.Next() * double(all.size())) % all.size()];
        broken.insert({face, column, floor});
        const Bay around[4] = {{face, column - 1, floor}, {face, column + 1, floor}, {face, column, floor - 1},
                               {face, column, floor + 1}};
        for (const auto& next : around)
            if (bays.count(next) && random.Next() < .45) broken.insert(next);
    }
    // Jagged stubs against the intact bays beside each opening (kit "ruin"), on the opening's floor.
    Placements stubs;
    if (!kit.ruin.endLeft.empty() && !kit.ruin.endRight.empty())
        for (const auto& placement : out)
        {
            if (placement.overlay || placement.size.x <= 0.f || placement.role.rfind("floor.", 0) != 0) continue;
            const Bay bay{placement.face, placement.column, placement.floor};
            if (!broken.count(bay)) continue;
            const glm::vec3 along(std::cos(placement.yaw), 0.f, -std::sin(placement.yaw));
            const float width = placement.size.x * kit.ruin.share;
            const glm::vec3 scale(width / kit.ruin.size.x, placement.size.y / kit.ruin.size.y,
                kit.pieces.wall / .35f);
            const auto intact = [&](int column) {
                const Bay next{placement.face, column, placement.floor};
                return bays.count(next) && !broken.count(next);
            };
            // Intact on the left: a stub broken at its right end from the opening's left side.
            if (intact(placement.column - 1))
                Put(stubs, kit.ruin.endRight, "ruin.edge", placement.position, placement.yaw, scale, placement.face,
                    placement.column, placement.floor);
            if (intact(placement.column + 1))
                Put(stubs, kit.ruin.endLeft, "ruin.edge", placement.position + along * (placement.size.x - width),
                    placement.yaw, scale, placement.face, placement.column, placement.floor);
        }
    out.erase(std::remove_if(out.begin(), out.end(), [&](const BuildingModulePlacement& placement) {
        return placement.face >= 0 && placement.floor >= 1 &&
            (placement.overlay || placement.role.rfind("floor.", 0) == 0 || placement.role.rfind("prop.", 0) == 0) &&
            broken.count({placement.face, placement.column, placement.floor});
    }), out.end());
    out.insert(out.end(), stubs.begin(), stubs.end());
}

namespace
{
using Ring = std::vector<glm::vec2>;

// A convex ring's part on one side of the line a -> b (left: where Cross(b - a, p - a) >= 0).
Ring ClipHalf(const Ring& ring, glm::vec2 a, glm::vec2 b, bool left)
{
    Ring out;
    const auto side = [&](glm::vec2 p) { const float s = Cross(b - a, p - a); return left ? s : -s; };
    for (size_t i = 0; i < ring.size(); ++i)
    {
        const glm::vec2 p = ring[i], q = ring[(i + 1) % ring.size()];
        const float sp = side(p), sq = side(q);
        if (sp >= 0.f) out.push_back(p);
        if ((sp > 0.f && sq < 0.f) || (sp < 0.f && sq > 0.f)) out.push_back(p + (q - p) * (sp / (sp - sq)));
    }
    return out;
}

// A convex ring inside a convex cut.
Ring ClipInside(Ring ring, const Ring& cut)
{
    const bool left = SignedArea(cut) > 0.f;
    for (size_t i = 0; i < cut.size() && ring.size() >= 3; ++i)
        if (glm::length(cut[(i + 1) % cut.size()] - cut[i]) >= 1e-3f)
            ring = ClipHalf(ring, cut[i], cut[(i + 1) % cut.size()], left);
    return ring;
}

// A convex ring less a convex cut, as convex pieces, and the stretches of the cut's edges the
// pieces end on (the broken edge of a slab).
void Subtract(const Ring& ring, const Ring& cut, std::vector<Ring>& pieces,
    std::vector<std::pair<glm::vec2, glm::vec2>>& edges)
{
    const bool left = SignedArea(cut) > 0.f;
    Ring rest = ring;
    for (size_t i = 0; i < cut.size() && rest.size() >= 3; ++i)
    {
        const glm::vec2 a = cut[i], b = cut[(i + 1) % cut.size()];
        if (glm::length(b - a) < 1e-3f) continue;
        Ring outside = ClipHalf(rest, a, b, !left);
        if (outside.size() >= 3 && std::abs(SignedArea(outside)) > 2e-3f)
        {
            const glm::vec2 d = b - a;
            const float length = glm::length(d);
            float t0 = 2.f, t1 = -1.f;
            for (const auto& p : outside)
                if (length > 1e-4f && std::abs(Cross(d, p - a)) < 2e-3f * length)
                {
                    const float t = glm::dot(p - a, d) / (length * length);
                    t0 = std::min(t0, t);
                    t1 = std::max(t1, t);
                }
            t0 = std::max(t0, 0.f);
            t1 = std::min(t1, 1.f);
            if ((t1 - t0) * length > .05f) edges.emplace_back(a + d * t0, a + d * t1);
            pieces.push_back(std::move(outside));
        }
        rest = ClipHalf(rest, a, b, left);
    }
}

// Breaches (BuildingAssemblySpec::breaches): a section of the building broken away, after the
// assembly. Per breach the wall bays of its columns and storeys go (with what hangs on them; the
// crown and the roof behind too when it reaches the top storey), and behind them the floor slabs
// above its lowest storey are cut back, further with each storey (the top one by `depth`), so the
// lower floors stand out as ledges with their rooms open. What stood on the lost floor goes:
// partitions are cut at the edge, doors and furnishings removed; other walls' bays, end strips
// and corner piers standing in the void go with it. The stair core is never cut (the cut stops
// short of it), and the lowest storey keeps its floor: a breach at the ground is a way in. Where
// two cut edges are far enough apart a fallen slab leans from the upper floor's edge down onto
// the ledge below ("interior.ramp", no steeper than RampSlope): a way between the storeys beside
// the stairs. Masonry kits get their jagged wall stubs (kit "ruin") beside the opening. Seeded.
void CutBreaches(const BuildingKitDefinition& kit, const BuildingAssemblySpec& spec, Placements& out)
{
    if (spec.breaches.empty()) return;
    constexpr float RampSlope = 36.f;        // degrees: a fallen slab one can walk up
    constexpr float Outside = .9f;           // m the cut reaches out past the facade (cornices, sills)
    constexpr double SagChance = .7;         // of a cut floor's edge sagging where no slab leans
    const float G = kit.ground, F = std::max(kit.floor, .5f), W = kit.bay;
    const auto level = [&](int f) { return f <= 0 ? 0.f : G + float(f - 1) * F; };
    const auto isBay = [](const BuildingModulePlacement& p) {
        return !p.overlay && !p.hasMatrix && p.face >= 0 && p.column >= 0 && p.size.x > 0.f &&
            (p.role.rfind("floor.", 0) == 0 || p.role.rfind("ground.", 0) == 0);
    };
    const auto storeysOf = [&](const BuildingModulePlacement& p) {
        return p.floor <= 0 ? 1 : std::max(1, int(std::lround(p.size.y / F)));
    };
    const auto alongOf = [](float yaw) { return glm::vec2(std::cos(yaw), -std::sin(yaw)); };
    const auto outOf = [](float yaw) { return glm::vec2(std::sin(yaw), std::cos(yaw)); };
    const auto xz = [](const glm::vec3& p) { return glm::vec2(p.x, p.z); };
    const std::string& slabBox = kit.Prop("roof_slab");
    const std::string& floorTriangle = kit.Prop("floor_tri");

    for (size_t index = 0; index < spec.breaches.size(); ++index)
    {
        const auto& breach = spec.breaches[index];
        if (breach.columns < 1 || breach.floors < 1) continue;
        Random random(uint64_t(spec.seed) * 0x9E3779B97F4A7C15ull + uint64_t(index) * 0xD6E8FEB86659FD93ull + 0xB4EAull);
        // The wall's bays the breach takes, and the wall's extent.
        std::set<size_t> gone;
        int faceTop = 0, lastColumn = 0, s0 = 1 << 20, s1 = -1, cmin = 1 << 20, cmax = -1;
        size_t first = size_t(-1);
        for (size_t i = 0; i < out.size(); ++i)
        {
            const auto& p = out[i];
            if (!isBay(p) || p.face != breach.face) continue;
            const int from = std::max(p.floor, 0), to = from + storeysOf(p) - 1;
            faceTop = std::max(faceTop, to);
            lastColumn = std::max(lastColumn, p.column);
            if (p.column < breach.column || p.column >= breach.column + breach.columns || to < breach.floor ||
                from >= breach.floor + breach.floors)
                continue;
            gone.insert(i);
            s0 = std::min(s0, from);
            s1 = std::max(s1, to);
            cmin = std::min(cmin, p.column);
            cmax = std::max(cmax, p.column);
            if (first == size_t(-1) || p.column < out[first].column) first = i;
        }
        if (first == size_t(-1)) continue;
        const glm::vec2 origin = xz(out[first].position), d = alongOf(out[first].yaw), in = -outOf(out[first].yaw);
        float a0 = std::numeric_limits<float>::max(), a1 = -a0;
        for (const size_t i : gone)
        {
            const float a = glm::dot(xz(out[i].position) - origin, d);
            a0 = std::min(a0, a);
            a1 = std::max(a1, a + out[i].size.x);
        }
        // The bays' own stretch: the floor behind them, where a slab can lean.
        const float b0 = a0, b1 = a1;
        // To the wall's end where it takes the end bay (the plain strip and the corner go too).
        if (cmin == 0) a0 -= W + .5f;
        if (cmax == lastColumn) a1 += W + .5f;
        const bool open = s1 >= faceTop;
        const int count = s1 - s0 + 1;
        const auto point = [&](float along, float depth) { return origin + d * along + in * depth; };
        // The stair core stays: the cut stops short of it.
        float depth = std::max(0.f, breach.depth);
        for (const auto& p : out)
        {
            if (p.role != "core.stair" && p.role != "core.top") continue;
            const glm::vec2 o = xz(p.position), u = alongOf(p.yaw), n = outOf(p.yaw);
            float lowAlong = 1e9f, highAlong = -1e9f, nearest = 1e9f;
            for (const glm::vec2 corner : {o, o + u * kit.pieces.core.x, o + u * kit.pieces.core.x - n * kit.pieces.core.y,
                     o - n * kit.pieces.core.y})
            {
                lowAlong = std::min(lowAlong, glm::dot(corner - origin, d));
                highAlong = std::max(highAlong, glm::dot(corner - origin, d));
                nearest = std::min(nearest, glm::dot(corner - origin, in));
            }
            if (highAlong > a0 - .5f && lowAlong < a1 + .5f) depth = std::min(depth, std::max(0.f, nearest - .7f));
            break;
        }
        // Each storey's cut (the slab at its floor line; none at the lowest), then the roof's: a
        // convex ring from outside the facade in to the broken edge, ragged at both sides of a
        // straight middle stretch (where a fallen slab can lean).
        // `foot`: kept clear on the storey for the slab leaning down onto it; `head`: on the
        // storey for the slab leaning down from its floor's edge.
        struct Cut { float depth = 0.f, r0 = 0.f, r1 = 0.f; Ring ring, foot, head; };
        std::vector<Cut> cuts(size_t(count) + 1);   // per storey s0 .. s1, then the roof
        for (int k = 1; k <= count; ++k)
        {
            auto& cut = cuts[size_t(k)];
            const bool roofCut = k == count;
            if (roofCut && !open) break;
            // The roof is cut as the top storey's floor (a lone storey: by the depth).
            cut.depth = roofCut ? (count > 1 ? cuts[size_t(k - 1)].depth : depth)
                : depth * float(k) / float(std::max(1, count - 1));
            const double left = random.Next(), right = random.Next(), where = random.Next();
            if (cut.depth < .3f) continue;
            if (roofCut && count > 1)
            {
                cut.ring = cuts[size_t(k - 1)].ring;
                continue;
            }
            const float flat = b1 - b0 > 2.4f ? std::clamp((b1 - b0) * .5f, 1.4f, 3.f) : 0.f;
            const float middle = b0 + (b1 - b0) * (.35f + .3f * float(where));
            cut.r0 = std::max(b0 + .35f, middle - flat * .5f);
            cut.r1 = std::min(b1 - .35f, std::max(cut.r0, middle + flat * .5f));
            const float dl = cut.depth * (.6f + .35f * float(left)), dr = cut.depth * (.6f + .35f * float(right));
            cut.ring = {point(a0, -Outside), point(a1, -Outside), point(a1, dr), point(cut.r1, cut.depth)};
            if (cut.r1 - cut.r0 > .05f) cut.ring.push_back(point(cut.r0, cut.depth));
            cut.ring.push_back(point(a0, dl));
        }
        // Fallen slabs: from a cut edge down to the ledge under it where the ledge is long enough
        // (a way up); elsewhere, by chance, the floor's edge sags into the void.
        const float slope = std::tan(glm::radians(RampSlope));
        Placements added;
        // A slab from the cut edge of storey s0 + k's floor (its head, along r0 .. r1) down toward
        // the facade over `run`, dropping `rise`.
        const auto slab = [&](int k, const char* role, float r0, float r1, float run, float rise) {
            const float top = cuts[size_t(k)].depth + .08f, y = level(s0 + k) + .01f, thickness = .22f, span = r1 - r0;
            const glm::vec3 d3(d.x, 0.f, d.y), in3(in.x, 0.f, in.y), up(0.f, 1.f, 0.f);
            const glm::vec3 down = -in3 * run - up * rise;                       // from its head to its foot
            const glm::vec3 normal = glm::normalize(-in3 * rise + up * run);     // out of its top face
            const glm::vec2 head = point(r1, top);
            const glm::vec3 corner = glm::vec3(head.x, y, head.y) - normal * thickness;
            // `box`: the slab box (x 0..1, z -1..0), else the unit triangle; mirrored so its
            // faces stay outward (the triangle by swapping its legs, the box along its x).
            const auto piece = [&](const std::string& mesh, bool box, glm::vec3 o, glm::vec3 x, glm::vec3 h, glm::vec3 z) {
                BuildingModulePlacement placement;
                placement.mesh = mesh;
                placement.role = role;
                placement.floor = s0 + k - 1;
                if (glm::dot(glm::cross(x, h), z) < 0.f)
                {
                    if (box) { o += x; x = -x; }
                    else std::swap(x, z);
                }
                placement.position = o;
                placement.hasMatrix = true;
                placement.matrix = glm::mat4(glm::vec4(x, 0.f), glm::vec4(h, 0.f), glm::vec4(z, 0.f), glm::vec4(o, 1.f));
                added.push_back(std::move(placement));
            };
            // Its top and underside (two floor triangles), its edges (the slab box a hair under).
            piece(floorTriangle, false, corner, -d3 * span, normal * thickness, down);
            piece(floorTriangle, false, corner - d3 * span + down, d3 * span, normal * thickness, -down);
            piece(slabBox, true, corner, -d3 * span, normal * (thickness - .01f), -down);
        };
        for (int k = 1; k < count && !slabBox.empty() && !floorTriangle.empty(); ++k)
        {
            auto& cut = cuts[size_t(k)];
            const double sags = random.Next(), angle = random.Next(), reach = random.Next();
            if (cut.ring.empty() || cut.r1 - cut.r0 < 1.2f) continue;
            const float rise = level(s0 + k) - level(s0 + k - 1), run = rise / slope;
            const float ledge = cut.depth - cuts[size_t(k - 1)].depth;
            if (ledge >= run + .3f)
            {
                // The ledge under it is kept clear (its foot and a step round it), and the floor
                // at its head (a partition along the edge would wall it off).
                const float top = cut.depth + .08f;
                cuts[size_t(k - 1)].foot = {point(cut.r0 - .3f, top - run - .8f), point(cut.r1 + .3f, top - run - .8f),
                    point(cut.r1 + .3f, top + .1f), point(cut.r0 - .3f, top + .1f)};
                cut.head = {point(cut.r0 - .2f, cut.depth - .1f), point(cut.r1 + .2f, cut.depth - .1f),
                    point(cut.r1 + .2f, cut.depth + 1.3f), point(cut.r0 - .2f, cut.depth + 1.3f)};
                slab(k, "interior.ramp", cut.r0, cut.r1, run, rise);
                continue;
            }
            // Sagging: hinged at the edge, its end no lower than head height over the ledge.
            const float drop = std::min(1.1f, rise - 2.1f);
            if (sags > SagChance || drop < .4f) continue;
            const float tilt = glm::radians(25.f + 35.f * float(angle));
            float length = std::min(1.1f + .9f * float(reach), drop / std::sin(tilt));
            length = std::min(length, (cut.depth - .3f) / std::cos(tilt));
            if (length < .6f) continue;
            slab(k, "interior.sag", cut.r0, cut.r1, length * std::cos(tilt), length * std::sin(tilt));
        }
        // The storey from which a piece standing at a point is in the void: the first whose cut
        // holds it (the cuts grow upward), to the top. `count`: none.
        const auto voidFrom = [&](glm::vec2 p) {
            for (int k = 1; k < count; ++k)
                if (!cuts[size_t(k)].ring.empty() && InRing(p, cuts[size_t(k)].ring)) return k;
            return count;
        };
        const auto inWall = [&](glm::vec2 p) {
            const float along = glm::dot(p - origin, d), across = glm::dot(p - origin, in);
            return along > a0 && along < a1 && std::abs(across) < .7f;
        };
        // Other walls' bays standing in the void.
        for (size_t i = 0; i < out.size(); ++i)
        {
            const auto& p = out[i];
            if (!isBay(p) || p.face == breach.face) continue;
            const glm::vec2 middle = xz(p.position) + alongOf(p.yaw) * (p.size.x * .5f) - outOf(p.yaw) * .35f;
            const int from = std::max(p.floor, 0), to = from + storeysOf(p) - 1;
            const int k = voidFrom(middle);
            if (k < count && to >= s0 + k && from <= s1) gone.insert(i);
        }
        std::set<std::tuple<int, int, int>> bays, broken;   // face, column, floor
        for (size_t i = 0; i < out.size(); ++i)
            if (isBay(out[i]))
            {
                bays.insert({out[i].face, out[i].column, out[i].floor});
                if (gone.count(i)) broken.insert({out[i].face, out[i].column, out[i].floor});
            }
        // Jagged stubs against the intact bays beside the opening.
        if (!kit.ruin.endLeft.empty() && !kit.ruin.endRight.empty() && !kit.IsTower())
            for (const size_t i : gone)
            {
                const auto& p = out[i];
                const glm::vec2 along = alongOf(p.yaw);
                const float stub = p.size.x * kit.ruin.share;
                const glm::vec3 scale(stub / kit.ruin.size.x, p.size.y / kit.ruin.size.y, kit.pieces.wall / .35f);
                const auto intact = [&](int column) {
                    const std::tuple<int, int, int> next{p.face, column, p.floor};
                    return bays.count(next) && !broken.count(next);
                };
                if (intact(p.column - 1))
                    Put(added, kit.ruin.endRight, "ruin.edge", p.position, p.yaw, scale, p.face, p.column, p.floor);
                if (intact(p.column + 1))
                    Put(added, kit.ruin.endLeft, "ruin.edge",
                        p.position + glm::vec3(along.x, 0.f, along.y) * (p.size.x - stub), p.yaw, scale, p.face,
                        p.column, p.floor);
            }
        const Ring& roofRing = cuts[size_t(count)].ring;
        const float roofLine = level(s1 + 1);
        // A piece standing from its foot up, less the heights lo .. hi (hi < 0: to its top).
        const auto standing = [&](const BuildingModulePlacement& p, float unit, float lo, float hi, Placements& kept) {
            const float y0 = p.position.y, y1 = y0 + p.scale.y * unit;
            if (lo - y0 > .2f)
            {
                kept.push_back(p);
                kept.back().scale.y = (lo - y0) / unit;
            }
            if (hi >= 0.f && y1 - hi > .2f)
            {
                kept.push_back(p);
                kept.back().position.y = hi;
                kept.back().scale.y = (y1 - hi) / unit;
            }
        };
        // A piece along a line less the stretches `lost` says are gone (sampled every 0.2 m).
        const auto trimmed = [&](const BuildingModulePlacement& p, float unit, const std::function<bool(glm::vec2)>& lost,
            Placements& kept) {
            const glm::vec2 start = xz(p.position), dir = alongOf(p.yaw);
            const float length = p.scale.x * unit;
            const int samples = std::max(1, int(std::ceil(length / .2f)));
            std::vector<char> hit(size_t(samples) + 1);
            bool any = false;
            for (int k = 0; k <= samples; ++k)
            {
                hit[size_t(k)] = lost(start + dir * (length * float(k) / float(samples)));
                any = any || hit[size_t(k)];
            }
            if (!any) { kept.push_back(p); return; }
            for (int k = 0; k <= samples;)
            {
                if (hit[size_t(k)]) { ++k; continue; }
                int end = k;
                while (end < samples && !hit[size_t(end + 1)]) ++end;
                const float from = length * float(k) / float(samples), to = length * float(end) / float(samples);
                if (to - from >= .3f)
                {
                    kept.push_back(p);
                    kept.back().position += glm::vec3(dir.x, 0.f, dir.y) * from;
                    kept.back().scale.x = (to - from) / unit;
                }
                k = end + 1;
            }
        };
        Placements kept;
        kept.reserve(out.size() + added.size());
        for (size_t i = 0; i < out.size(); ++i)
        {
            auto& p = out[i];
            const std::string role = p.role;
            if (gone.count(i)) continue;
            // What hangs on the lost bays, and their crown.
            if (p.face >= 0 && p.column >= 0 && (p.overlay || role.rfind("prop.", 0) == 0) &&
                broken.count({p.face, p.column, p.floor}))
                continue;
            if (open && role.rfind("crown.", 0) == 0)
            {
                if (p.face >= 0 && !p.hasMatrix && broken.count({p.face, p.column, s1})) continue;
                if (p.face >= 0 && !p.hasMatrix && p.face == breach.face && p.column >= cmin && p.column <= cmax) continue;
                const glm::vec2 at = p.hasMatrix ? glm::vec2(p.matrix[3].x, p.matrix[3].z) : xz(p.position);
                if (p.face < 0 && (inWall(at) || (!roofRing.empty() && InRing(at, roofRing)))) continue;
            }
            // Slabs: the floors above the lowest storey, and the roof.
            const bool slab = role == "interior.floor" && p.hasMatrix, roofSlab = role == "prop.roof_tri" && p.hasMatrix;
            if (slab || roofSlab)
            {
                const float thickness = p.matrix[1].y, top = p.matrix[3].y + thickness;
                const Ring* cut = nullptr;
                if (slab)
                    for (int k = 1; k < count; ++k)
                        if (std::abs(top - level(s0 + k)) < .2f) cut = &cuts[size_t(k)].ring;
                if (roofSlab && open && top > roofLine - .1f && top < roofLine + kit.crown + 1.5f) cut = &roofRing;
                const glm::vec2 a(p.matrix[3].x, p.matrix[3].z), x(p.matrix[0].x, p.matrix[0].z), z(p.matrix[2].x, p.matrix[2].z);
                const Ring triangle{a, a + x, a + z};
                if (!cut || cut->empty() || std::abs(SignedArea(ClipInside(triangle, *cut))) < 2e-3f)
                {
                    kept.push_back(std::move(p));
                    continue;
                }
                std::vector<Ring> pieces;
                std::vector<std::pair<glm::vec2, glm::vec2>> edges;
                Subtract(triangle, *cut, pieces, edges);
                const float turn = Cross(x, z);
                for (const auto& ring : pieces)
                    for (size_t k = 1; k + 1 < ring.size(); ++k)
                    {
                        glm::vec2 u = ring[k] - ring[0], v = ring[k + 1] - ring[0];
                        if (std::abs(Cross(u, v)) < 4e-3f) continue;
                        if ((Cross(u, v) > 0.f) != (turn > 0.f)) std::swap(u, v);
                        kept.push_back(p);
                        auto& part = kept.back();
                        part.position = {ring[0].x, p.matrix[3].y, ring[0].y};
                        part.matrix = glm::mat4(glm::vec4(u.x, 0.f, u.y, 0.f), p.matrix[1], glm::vec4(v.x, 0.f, v.y, 0.f),
                            glm::vec4(part.position, 1.f));
                    }
                // The broken edge: a dark face along it (the slabs have no sides of their own).
                glm::vec2 centre(0.f);
                for (const auto& q : *cut) centre += q / float(cut->size());
                for (auto [e0, e1] : edges)
                {
                    glm::vec2 dir = glm::normalize(e1 - e0);
                    // The box runs back from its line (its local -z): away from the void.
                    if (glm::dot(centre - e0, glm::vec2(-dir.y, dir.x)) < 0.f) { std::swap(e0, e1); dir = -dir; }
                    Put(added, slabBox, "interior.floor.edge", {e0.x, p.matrix[3].y, e0.y}, std::atan2(-dir.y, dir.x),
                        {glm::length(e1 - e0), thickness, .06f}, FaceNone, 0, p.floor);
                }
                continue;
            }
            if (p.hasMatrix)
            {
                // Tipped furnishings, sheared corner pieces: by where they stand.
                const glm::vec2 at(p.matrix[3].x, p.matrix[3].z);
                const bool furnishing = role.rfind("interior.prop.", 0) == 0 || role.rfind("interior.debris.", 0) == 0;
                const int storey = p.floor - s0;
                if (furnishing && storey >= 0 && storey < count)
                {
                    const auto& cut = cuts[size_t(storey)];
                    if ((!cut.ring.empty() && InRing(at, cut.ring)) || (!cut.foot.empty() && InRing(at, cut.foot)) ||
                        (!cut.head.empty() && InRing(at, cut.head)))
                        continue;
                }
                kept.push_back(std::move(p));
                continue;
            }
            // A plain wall's lining goes where its wall does (the plain walls below): with an end
            // strip's storeys standing in the void; a long party wall stands, and keeps it.
            if (role == "interior.lining")
            {
                const glm::vec2 dir = alongOf(p.yaw), inward = -outOf(p.yaw);
                const float length = p.scale.x;
                // On the wall's outside face, as its strip is placed.
                const glm::vec2 face = xz(p.position) + dir * (length * .5f) - inward * (kit.pieces.wall + LiningOut);
                const glm::vec2 middle = face + inward * .3f;
                const int k = p.face == breach.face && inWall(middle - inward * .15f) ? 0 : voidFrom(middle);
                if (k < count && length <= 1.6f * W + 1.f && p.floor >= s0 + k && (open || p.floor <= s1)) continue;
                kept.push_back(std::move(p));
                continue;
            }
            // The floors' pieces on the breach's storeys: gone where the floor is, or a slab leans.
            if (role.rfind("interior.", 0) == 0 && role != "interior.landing")
            {
                const int storey = p.floor - s0;
                if (storey < 0 || storey >= count) { kept.push_back(std::move(p)); continue; }
                const auto& cut = cuts[size_t(storey)];
                const auto lost = [&](glm::vec2 q) {
                    return (!cut.ring.empty() && InRing(q, cut.ring)) || (!cut.foot.empty() && InRing(q, cut.foot)) ||
                        (!cut.head.empty() && InRing(q, cut.head));
                };
                if (role == "interior.partition") trimmed(p, 1.f, lost, kept);
                else
                {
                    // A door frame's middle; a prop's footprint (its back's middle and its centre).
                    const glm::vec2 at = xz(p.position);
                    const glm::vec2 other = role == "interior.door" ? at + alongOf(p.yaw) * .5f
                        : at + outOf(p.yaw) * (p.size.y * .5f);
                    if (!lost(at) && !lost(other)) kept.push_back(std::move(p));
                }
                continue;
            }
            // Roof props over the cut roof.
            if (open && p.face < 0 && role.rfind("prop.", 0) == 0 && p.position.y > roofLine - .2f && !roofRing.empty() &&
                InRing(xz(p.position), roofRing))
                continue;
            // Plain wall: the end strips standing in the void lose its storeys; the parapet over a
            // lost top storey its stretch.
            if (role == "floor.blind" && p.face >= 0 && p.column < 0)
            {
                const glm::vec2 dir = alongOf(p.yaw), inward = -outOf(p.yaw);
                const float length = p.scale.x * W;
                if (std::abs(p.position.y - roofLine) < .1f && p.scale.y * F < kit.crown + .5f)
                {
                    if (!open) { kept.push_back(std::move(p)); continue; }
                    trimmed(p, W, [&](glm::vec2 q) {
                        return inWall(q + inward * .15f) || (!roofRing.empty() && InRing(q + inward * .3f, roofRing));
                    }, kept);
                    continue;
                }
                const glm::vec2 middle = xz(p.position) + dir * (length * .5f) + inward * .3f;
                const int k = p.face == breach.face && inWall(middle - inward * .15f) ? 0 : voidFrom(middle);
                if (k >= count || length > 1.6f * W + 1.f) { kept.push_back(std::move(p)); continue; }
                standing(p, F, level(s0 + k), open ? -1.f : level(s1 + 1), kept);
                continue;
            }
            if (role == "corner.outer")
            {
                const glm::vec2 at = xz(p.position);
                glm::vec2 centre(0.f);
                const Ring& widest = cuts[size_t(std::max(1, count - 1))].ring;
                for (const auto& q : widest) centre += q / float(std::max<size_t>(1, widest.size()));
                const glm::vec2 nudged = widest.empty() ? at : at + glm::normalize(centre - at) * .45f;
                const int k = inWall(at) ? 0 : voidFrom(nudged);
                if (k >= count) { kept.push_back(std::move(p)); continue; }
                standing(p, 1.f, level(s0 + k), open ? -1.f : level(s1 + 1), kept);
                continue;
            }
            kept.push_back(std::move(p));
        }
        kept.insert(kept.end(), std::make_move_iterator(added.begin()), std::make_move_iterator(added.end()));
        out = std::move(kept);
    }
}
}

std::vector<BuildingModulePlacement> AssembleBuilding(const BuildingKitDefinition& kit,
    const BuildingAssemblySpec& given)
{
    Placements out;
    // One path: a rectangle is a four-edge outline (two tiers with a podium).
    const BuildingAssemblySpec spec = BuildingOutlineSpec(given);
    if (spec.tiers.empty() || spec.ruin == RuinCollapsed) return out;
    AssembleOutline(kit, spec, out);
    if (spec.ruin == RuinPartlyCollapsed)
    {
        // The top is broken off: no crown (cornice, parapet, screen, crown corners) and nothing on
        // the roof, but the roof slab stays (seen from above it is the floor the rubble lies on).
        out.erase(std::remove_if(out.begin(), out.end(), [&kit](const BuildingModulePlacement& placement) {
            const auto& role = placement.role;
            if (role.rfind("crown.", 0) == 0 || role == "prop.antenna" || role == "prop.rooftop_plant") return true;
            for (const auto& prop : kit.roof)
                if (role == "prop." + prop) return true;
            return false;
        }), out.end());
    }
    CutBreaches(kit, spec, out);
    if (spec.ruin == RuinDamaged || spec.ruin == RuinPartlyCollapsed) BreakOpenings(kit, spec, out);
    // Options: every placement of a role's base module shows the chosen one.
    for (const auto& [role, options] : kit.options)
    {
        const int chosen = ChosenBuildingOption(kit, spec, role);
        const auto& base = kit.Module(role);
        if (chosen <= 0 || base.empty()) continue;
        const auto& asset = options[size_t(chosen)].asset;
        for (auto& placement : out)
            if (placement.mesh == base) placement.mesh = asset;
    }
    // The bays as laid out (overlays go on a bay even when an override removes its module).
    std::vector<BuildingModulePlacement> bays;
    if (!spec.bayOverlays.empty())
        for (const auto& placement : out)
            if (!placement.overlay && placement.face >= 0 && placement.size.x > 0.f) bays.push_back(placement);
    // Bay overrides: the bay's own module (not its overlays); an empty one removes it.
    for (const auto& bay : spec.overrides)
    {
        const auto found = std::find_if(out.begin(), out.end(), [&](const BuildingModulePlacement& placement) {
            return !placement.overlay && placement.face >= 0 && placement.face == bay.face &&
                placement.column == bay.column && placement.floor == bay.floor;
        });
        if (found == out.end()) continue;
        if (bay.module.empty()) out.erase(found);
        else
        {
            found->mesh = bay.module;
            found->overridden = true;
        }
    }
    // Bay overlays: the kit's overlay choice fitted to the bay.
    for (const auto& item : spec.bayOverlays)
    {
        const auto choice = kit.overlayChoices.find(item.name);
        if (choice == kit.overlayChoices.end()) continue;
        const auto bay = std::find_if(bays.begin(), bays.end(), [&](const BuildingModulePlacement& placement) {
            return placement.face == item.face && placement.column == item.column && placement.floor == item.floor;
        });
        if (bay == bays.end()) continue;
        const auto& fit = choice->second;
        const glm::vec3 scale(fit.size.x > 0.f ? bay->size.x / fit.size.x : 1.f,
            fit.size.y > 0.f ? bay->size.y / fit.size.y : 1.f, 1.f);
        const glm::vec2 local(fit.offset.x * bay->size.x, (fit.fromTop ? bay->size.y : 0.f) + fit.offset.y);
        const float c = std::cos(bay->yaw), s = std::sin(bay->yaw);
        // The bay's x axis turned by its yaw (rotateY: x -> (cos, 0, -sin)).
        const glm::vec3 position = bay->position + glm::vec3(local.x * c, local.y, -local.x * s);
        Put(out, fit.mesh, "overlay." + item.name, position, bay->yaw, scale, bay->face, bay->column, bay->floor,
            true);
    }
    return out;
}

std::vector<glm::vec2> CleanBuildingOutline(const std::vector<glm::vec2>& input, std::vector<int>* edges, bool hole)
{
    std::vector<glm::vec2> points;
    std::vector<int> kinds;
    for (size_t i = 0; i < input.size(); ++i)
    {
        if (!std::isfinite(input[i].x) || !std::isfinite(input[i].y)) continue;
        points.push_back(input[i]);
        kinds.push_back(edges && i < edges->size() ? (*edges)[i] : (hole || i > 0 ? EdgeRear : EdgeStreet));
    }
    // Repeated points, then straight-through points and spikes (point 0 stays: edge 0 is the front).
    for (bool changed = true; changed && points.size() >= 3;)
    {
        changed = false;
        const size_t n = points.size();
        for (size_t i = 0; i < n && !changed; ++i)
        {
            const size_t prev = (i + n - 1) % n, next = (i + 1) % n;
            const glm::vec2 in = points[i] - points[prev], out = points[next] - points[i];
            const float inLength = glm::length(in), outLength = glm::length(out);
            if (inLength < .02f)
            {
                // Point i repeats the one before: edge `prev` has no length.
                const size_t drop = i == 0 ? prev : i;
                if (i != 0) kinds[prev] = kinds[i];
                points.erase(points.begin() + std::ptrdiff_t(drop));
                kinds.erase(kinds.begin() + std::ptrdiff_t(drop));
                changed = true;
            }
            else if (i != 0 && outLength >= .02f && std::abs(Cross(in / inLength, out / outLength)) < .035f &&
                (kinds[prev] == kinds[i] || glm::dot(in, out) < 0.f))
            {
                // Straight on between edges of one kind (or straight back, a spike): edges prev and i
                // become one. Straight runs of different kinds stay apart (a wall half against its
                // neighbour).
                kinds[prev] = std::min(kinds[prev], kinds[i]);
                points.erase(points.begin() + std::ptrdiff_t(i));
                kinds.erase(kinds.begin() + std::ptrdiff_t(i));
                changed = true;
            }
        }
    }
    if (points.size() < 3)
    {
        if (edges) edges->clear();
        return {};
    }
    // The building on the right of every edge (outline: negative area; a court the other way).
    const float area = SignedArea(points);
    if (hole ? area < 0.f : area > 0.f)
    {
        // p1, p0, p(n-1) ... p2: edge 0 stays the same edge, walked back.
        const size_t n = points.size();
        std::vector<glm::vec2> turned{points[1], points[0]};
        std::vector<int> turnedKinds{kinds[0]};
        for (size_t k = n - 1; k >= 2; --k) turned.push_back(points[k]);
        for (size_t k = 1; k < n; ++k) turnedKinds.push_back(kinds[n - k]);
        points.swap(turned);
        kinds.swap(turnedKinds);
    }
    if (edges) *edges = kinds;
    return points;
}

std::vector<BuildingKitDefinition::DoorPart> BuildingKitDoorParts(const std::string& prefab)
{
    static std::mutex mutex;
    static std::map<std::string, std::vector<BuildingKitDefinition::DoorPart>> cache;
    std::lock_guard lock(mutex);
    if (const auto found = cache.find(prefab); found != cache.end()) return found->second;
    std::vector<BuildingKitDefinition::DoorPart> parts;
    try
    {
        const auto document = Engine::Serialization::SceneSerializer::ReadPrefabFile(prefab);
        // Each object's Mesh file on its Material asset, in the prefab's frame (the root's own
        // transform is where the door is placed, so it is left out).
        const std::function<void(const JsonValue&, const glm::mat4&)> visit = [&](const JsonValue& node,
                                                                                const glm::mat4& frame) {
            std::string mesh, material;
            const auto& components = node["components"];
            for (size_t i = 0; i < components.ArraySize(); ++i)
            {
                const auto& component = components.ArrayAt(i);
                const std::string type = component["type"].IsString() ? component["type"].AsString() : std::string{};
                if (type == "Mesh") mesh = Text(component, "file");
                else if (type == "Material") material = Text(component, "materialAsset");
            }
            if (!mesh.empty() && !material.empty()) parts.push_back({mesh, material, frame});
            const auto& children = node["children"];
            for (size_t i = 0; i < children.ArraySize(); ++i)
            {
                const auto& child = children.ArrayAt(i);
                Transform transform;
                if (child["transform"].IsObject()) transform.Deserialize(child["transform"]);
                visit(child, frame * transform.GetLocalMatrix());
            }
        };
        visit(document["object"], glm::mat4(1.f));
    }
    catch (const std::exception&)
    {
        parts.clear();
    }
    cache[prefab] = parts;
    return parts;
}

std::vector<glm::vec2> InsetBuildingOutline(const std::vector<glm::vec2>& ring, float distance)
{
    const size_t n = ring.size();
    std::vector<glm::vec2> out;
    out.reserve(n);
    for (size_t i = 0; i < n; ++i)
    {
        const glm::vec2 v = ring[i];
        const glm::vec2 d1 = glm::normalize(v - ring[(i + n - 1) % n]), d2 = glm::normalize(ring[(i + 1) % n] - v);
        const glm::vec2 n1(-d1.y, d1.x), n2(-d2.y, d2.x);
        const float det = Cross(n1, n2);
        // The point `distance` in from both edges' lines (q . n1 = q . n2 = -distance).
        glm::vec2 q = std::abs(det) < 1e-3f ? -distance * n1
            : glm::vec2(-distance * (n2.y - n1.y), -distance * (n1.x - n2.x)) / det;
        if (glm::length(q) > 4.f * std::abs(distance)) q *= 4.f * std::abs(distance) / glm::length(q);
        out.push_back(v + q);
    }
    return out;
}

namespace
{
bool SegmentsCross(glm::vec2 a, glm::vec2 b, glm::vec2 c, glm::vec2 d)
{
    const float o1 = Cross(b - a, c - a), o2 = Cross(b - a, d - a);
    const float o3 = Cross(d - c, a - c), o4 = Cross(d - c, b - c);
    return ((o1 > 0.f && o2 < 0.f) || (o1 < 0.f && o2 > 0.f)) && ((o3 > 0.f && o4 < 0.f) || (o3 < 0.f && o4 > 0.f));
}

bool Same(glm::vec2 a, glm::vec2 b) { return glm::length(a - b) < 1e-4f; }

// Whether p is inside or on the triangle (a, b, c), turned as the outline (negative area).
bool InTriangle(glm::vec2 p, glm::vec2 a, glm::vec2 b, glm::vec2 c)
{
    const float e = 1e-6f;
    return Cross(b - a, p - a) <= e && Cross(c - b, p - b) <= e && Cross(a - c, p - c) <= e;
}
}

std::vector<glm::vec2> TriangulateBuildingOutline(const std::vector<glm::vec2>& outline,
    const std::vector<std::vector<glm::vec2>>& courts)
{
    std::vector<glm::vec2> ring = CleanBuildingOutline(outline, nullptr);
    std::vector<glm::vec2> triangles;
    if (ring.size() < 3) return triangles;
    std::vector<std::vector<glm::vec2>> holes;
    for (const auto& court : courts)
        if (auto hole = CleanBuildingOutline(court, nullptr, true); hole.size() >= 3) holes.push_back(std::move(hole));
    const auto rightmost = [](const std::vector<glm::vec2>& hole) {
        return size_t(std::max_element(hole.begin(), hole.end(), [](glm::vec2 a, glm::vec2 b) { return a.x < b.x; }) -
            hole.begin());
    };
    std::sort(holes.begin(), holes.end(), [&](const auto& a, const auto& b) {
        return a[rightmost(a)].x > b[rightmost(b)].x;
    });
    // Each court joined to the ring by a bridge from its rightmost point to the nearest ring
    // point it can see; the ring then runs round the court and back over the bridge.
    for (size_t h = 0; h < holes.size(); ++h)
    {
        const auto& hole = holes[h];
        const size_t start = rightmost(hole);
        const glm::vec2 from = hole[start];
        std::vector<size_t> order(ring.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
            return glm::length(ring[a] - from) < glm::length(ring[b] - from);
        });
        const auto blocked = [&](glm::vec2 to, const std::vector<glm::vec2>& other) {
            for (size_t k = 0; k < other.size(); ++k)
            {
                const glm::vec2 c = other[k], d = other[(k + 1) % other.size()];
                if (Same(c, to) || Same(d, to) || Same(c, from) || Same(d, from)) continue;
                if (SegmentsCross(from, to, c, d)) return true;
            }
            return false;
        };
        size_t bridge = ring.size();
        for (size_t candidate : order)
        {
            bool clear = !blocked(ring[candidate], ring);
            for (size_t k = h; k < holes.size() && clear; ++k) clear = !blocked(ring[candidate], holes[k]);
            if (clear) { bridge = candidate; break; }
        }
        if (bridge == ring.size()) continue;   // no bridge: the roof covers the court
        std::vector<glm::vec2> joined(ring.begin(), ring.begin() + std::ptrdiff_t(bridge) + 1);
        for (size_t k = 0; k <= hole.size(); ++k) joined.push_back(hole[(start + k) % hole.size()]);
        joined.insert(joined.end(), ring.begin() + std::ptrdiff_t(bridge), ring.end());
        ring.swap(joined);
    }
    // Ear clipping (the ring turned with negative area: a convex point turns right).
    std::vector<size_t> left(ring.size());
    for (size_t i = 0; i < left.size(); ++i) left[i] = i;
    while (left.size() > 3)
    {
        const size_t m = left.size();
        bool clipped = false;
        size_t flattest = 0;
        float flattestTurn = -std::numeric_limits<float>::max();
        for (size_t k = 0; k < m && !clipped; ++k)
        {
            const glm::vec2 a = ring[left[(k + m - 1) % m]], b = ring[left[k]], c = ring[left[(k + 1) % m]];
            const float turn = Cross(b - a, c - b);
            if (turn > flattestTurn) { flattestTurn = turn; flattest = k; }
            if (turn >= -1e-7f) continue;   // reflex or straight
            bool ear = true;
            for (size_t j = 0; j < m && ear; ++j)
            {
                const glm::vec2 p = ring[left[j]];
                if (Same(p, a) || Same(p, b) || Same(p, c)) continue;
                if (InTriangle(p, a, b, c)) ear = false;
            }
            if (!ear) continue;
            triangles.insert(triangles.end(), {a, b, c});
            left.erase(left.begin() + std::ptrdiff_t(k));
            clipped = true;
        }
        // None (a degenerate ring): drop the flattest point and go on.
        if (!clipped) left.erase(left.begin() + std::ptrdiff_t(flattest));
    }
    if (left.size() == 3 && Cross(ring[left[1]] - ring[left[0]], ring[left[2]] - ring[left[1]]) < 0.f)
        triangles.insert(triangles.end(), {ring[left[0]], ring[left[1]], ring[left[2]]});
    return triangles;
}

std::vector<glm::vec3> BuildingShadowProxyTriangles(const BuildingKitDefinition& kit,
    const BuildingAssemblySpec& given, float inset, float topGap)
{
    const BuildingAssemblySpec spec = BuildingOutlineSpec(given);
    std::vector<glm::vec3> triangles;
    const int floors = std::max(1, spec.floors);
    const auto level = [&](int f) { return f == 0 ? 0.f : kit.ground + float(f - 1) * kit.floor; };
    // A tower's top is a louvered crown screen round an open roof: the sun
    // crossed it through the slats on both sides, so the top block's proxy
    // fills the screen's height too (a masonry parapet is solid).
    const float crown = kit.IsTower() ? kit.crown : 0.f;
    // A triangle turned so its face (counter-clockwise, as drawn) points along `out`.
    const auto put = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c, const glm::vec3& out) {
        if (glm::dot(glm::cross(b - a, c - a), out) < 0.f) std::swap(b, c);
        triangles.insert(triangles.end(), {a, b, c});
    };
    // Even-odd inside test over the outer ring and its courts.
    const auto inside = [](const glm::vec2& p, const std::vector<glm::vec2>& outer,
                           const std::vector<std::vector<glm::vec2>>& courts) {
        bool in = false;
        const auto ring = [&](const std::vector<glm::vec2>& points) {
            for (size_t i = 0, j = points.size() - 1; i < points.size(); j = i++)
                if ((points[i].y > p.y) != (points[j].y > p.y) &&
                    p.x < (points[j].x - points[i].x) * (p.y - points[i].y) / (points[j].y - points[i].y) + points[i].x)
                    in = !in;
        };
        ring(outer);
        for (const auto& court : courts) ring(court);
        return in;
    };
    // One prism: the outer ring less the courts, y0 to y1, every face turned
    // outward. Turned by the outline's direction, the faces of some came out
    // facing in: culled from outside, the shadow pass kept only the bottom
    // cap, at the ground (road test towers' shadows dotted, 2026-12-02).
    const auto prism = [&](const std::vector<glm::vec2>& outer, const std::vector<std::vector<glm::vec2>>& courts,
                           float y0, float y1) {
        if (outer.size() < 3 || y1 - y0 < .5f) return;
        const auto cap = TriangulateBuildingOutline(outer, courts);
        if (cap.size() < 3) return;
        for (size_t i = 0; i + 2 < cap.size(); i += 3)
            for (const float y : {y0, y1})
                put({cap[i].x, y, cap[i].y}, {cap[i + 1].x, y, cap[i + 1].y}, {cap[i + 2].x, y, cap[i + 2].y},
                    {0.f, y == y1 ? 1.f : -1.f, 0.f});
        const auto walls = [&](const std::vector<glm::vec2>& ring) {
            for (size_t i = 0; i < ring.size(); ++i)
            {
                const glm::vec2 a = ring[i], b = ring[(i + 1) % ring.size()];
                const glm::vec2 edge = b - a;
                if (glm::dot(edge, edge) < 1e-8f) continue;
                glm::vec2 normal = glm::normalize(glm::vec2(-edge.y, edge.x));
                if (inside((a + b) * .5f + normal * .05f, outer, courts)) normal = -normal;
                const glm::vec3 out(normal.x, 0.f, normal.y);
                put({a.x, y0, a.y}, {b.x, y0, b.y}, {b.x, y1, b.y}, out);
                put({a.x, y0, a.y}, {b.x, y1, b.y}, {a.x, y1, a.y}, out);
            }
        };
        walls(outer);
        for (const auto& court : courts) walls(court);
    };
    // A ring moved in, or nothing when the inset leaves too little of it.
    const auto inward = [&](const std::vector<glm::vec2>& ring) {
        auto moved = InsetBuildingOutline(ring, inset);
        float area = 0.f;
        for (size_t i = 0; i < moved.size(); ++i)
        {
            const glm::vec2 a = moved[i], b = moved[(i + 1) % moved.size()];
            area += a.x * b.y - b.x * a.y;
        }
        return std::abs(area) * .5f >= 1.f ? moved : std::vector<glm::vec2>{};
    };
    {
        // Tiers from the ground up, at least a floor each (as AssembleOutline).
        std::vector<const BuildingTier*> tiers;
        for (const auto& tier : spec.tiers) tiers.push_back(&tier);
        std::stable_sort(tiers.begin(), tiers.end(), [](const BuildingTier* a, const BuildingTier* b) {
            return a->fromFloor < b->fromFloor;
        });
        std::vector<int> starts;
        for (size_t t = 0; t < tiers.size(); ++t)
        {
            const int from = t == 0 ? 0 : std::max(starts.back() + 1, tiers[t]->fromFloor);
            if (from >= floors) { tiers.resize(t); break; }
            starts.push_back(from);
        }
        for (size_t t = 0; t < tiers.size(); ++t)
        {
            const int f0 = starts[t], f1 = t + 1 < tiers.size() ? starts[t + 1] : floors;
            std::vector<int> kinds = tiers[t]->edges;
            const auto outer = inward(CleanBuildingOutline(tiers[t]->outline, &kinds));
            if (outer.empty()) continue;
            std::vector<std::vector<glm::vec2>> courts;
            for (const auto& court : tiers[t]->courts)
            {
                std::vector<int> courtKinds;
                auto ring = InsetBuildingOutline(CleanBuildingOutline(court, &courtKinds, true), inset);
                if (ring.size() >= 3) courts.push_back(std::move(ring));
            }
            prism(outer, courts, f0 == 0 ? 0.f : level(f0) - topGap,
                level(f1) + (t + 1 == tiers.size() ? crown : 0.f) - topGap);
        }
    }
    return triangles;
}
}
