#include "Core/Components/Buildings/BuildingAssembler.h"

#include "Core/Components/Mesh/Mesh.h"
#include "Core/Serialization/Json.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <limits>
#include <mutex>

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
    kit->modules = TextMap(json["modules"]);
    kit->slotNames = TextMap(json["slots"]);
    kit->props = TextMap(json["props"]);
    kit->glassParts = TextMap(json["glassParts"]);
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
    kit->material = Text(json, "material");
    kit->glassMaterial = Text(json, "glassMaterial");
    const auto& pieces = json["pieces"];
    kit->pieces.wall = std::max(.01f, Number(pieces, "wall", kit->pieces.wall));
    kit->pieces.crownDepth = std::max(0.f, Number(pieces, "crownDepth", kit->pieces.crownDepth));
    kit->pieces.pierHalf = std::max(0.f, Number(pieces, "pierHalf", kit->pieces.pierHalf));
    if (pieces["core"].ArraySize() >= 2)
        kit->pieces.core = {std::max(1.f, pieces["core"].ArrayAt(0).AsFloat()), std::max(1.f, pieces["core"].ArrayAt(1).AsFloat())};
    kit->clearGlassMaterial = Text(json, "clearGlassMaterial");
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

int EntranceBay(const BuildingKitDefinition& kit, const BuildingAssemblySpec& spec, int bays)
{
    if (spec.entranceColumn >= 0) return std::min(spec.entranceColumn, bays - 1);
    if (kit.entrance == "left") return 0;
    if (kit.entrance == "right") return bays - 1;
    return bays / 2;
}

// building_kit.assemble: a masonry building on a rectangle.
void AssembleRow(const BuildingKitDefinition& kit, const BuildingAssemblySpec& spec, Placements& out)
{
    const float W = kit.bay, G = kit.ground, F = kit.floor, C = kit.crown;
    const float width = spec.width, depth = spec.depth;
    const int floors = std::max(1, spec.floors);
    const int bays = std::max(1, RoundHalfEven(width / W));
    const float sx = width / (bays * W);
    const int entrance = EntranceBay(kit, spec, bays);
    const float bay = W * sx;
    const std::string ground = spec.groundRole.empty() ? kit.groundDefault : spec.groundRole;
    const auto level = [&](int f) { return f == 0 ? 0.f : G + (f - 1) * F; };
    // Front.
    for (int b = 0; b < bays; ++b)
    {
        const float x = b * W * sx;
        const std::string role = b == entrance ? "ground.entrance" : ground;
        Put(out, kit.Module(role), role, {x, 0.f, 0.f}, 0.f, {sx, 1.f, 1.f}, FaceFront, b, 0, false, {bay, G});
        for (int f = 1; f < floors; ++f)
            Put(out, kit.Module("floor.window"), "floor.window", {x, level(f), 0.f}, 0.f, {sx, 1.f, 1.f},
                FaceFront, b, f, false, {bay, F});
        Put(out, kit.Module("crown.cornice"), "crown.cornice", {x, level(floors), 0.f}, 0.f, {sx, 1.f, 1.f},
            FaceFront, b, floors, false, {bay, C});
    }
    const float top = level(floors);
    // Overlays (fire escapes): over `span` bays beside the entrance, every floor above the ground.
    for (const auto& [role, span] : kit.overlays)
    {
        if (bays < span + 1) continue;
        const int start = entrance >= span ? 0 : bays - span;
        for (int f = 1; f < floors; ++f)
            Put(out, kit.Module(role), role, {start * W * sx, level(f), 0.f}, 0.f, {sx, 1.f, 1.f}, FaceFront,
                start, f, true);
    }
    // Sides (party walls, blind) and back (windows): one module stretched, or repeated.
    const float height = top + C * .6f;
    const glm::vec3 sideScale(depth / W, height / F, 1.f);
    const std::string& blind = kit.Module("floor.blind");
    // A side with windows (a corner lot): window bays over its depth, floor by
    // floor (building_kit window_side); else one blind wall stretched over it.
    const auto windowedSide = [&](bool left) {
        const int sideBays = std::max(1, RoundHalfEven(depth / W));
        const float sideScaleX = depth / (sideBays * W);
        for (int b = 0; b < sideBays; ++b)
            for (int f = 0; f < floors; ++f)
            {
                // Left: the module's +x runs to +z (from the back); right: to -z (from the front).
                const glm::vec3 at = left ? glm::vec3(0.f, level(f), -depth + b * W * sideScaleX)
                                          : glm::vec3(width, level(f), -b * W * sideScaleX);
                Put(out, kit.Module("floor.window"), "floor.window", at, left ? -Pi / 2.f : Pi / 2.f,
                    {sideScaleX, f == 0 ? G / F : 1.f, 1.f}, left ? FaceLeft : FaceRight, b, f, false,
                    {W * sideScaleX, f == 0 ? G : F});
            }
    };
    if (spec.sideWindows & 1) windowedSide(true);
    else Put(out, blind, "floor.blind", {0.f, 0.f, -depth}, -Pi / 2.f, sideScale, FaceLeft, 0, 0, false,
        {depth, height});
    if (spec.sideWindows & 2) windowedSide(false);
    else Put(out, blind, "floor.blind", {width, 0.f, 0.f}, Pi / 2.f, sideScale, FaceRight, 0, 0, false,
        {depth, height});
    for (int b = 0; b < bays; ++b)
        for (int f = 0; f < floors; ++f)
            Put(out, kit.Module("floor.window"), "floor.window", {width - b * W * sx, level(f), -depth}, Pi,
                {sx, f == 0 ? G / F : 1.f, 1.f}, FaceBack, b, f, false, {bay, f == 0 ? G : F});
    // Roof: slab, props by seed.
    Put(out, kit.Prop("roof_slab"), "prop.roof_slab", {0.f, height - .3f, 0.f}, 0.f, {width, .3f, depth});
    Random random(spec.seed);
    const int props = static_cast<int>(kit.roof.size());
    for (int i = 0; i < props; ++i)
    {
        const auto& prop = kit.roof[size_t(i)];
        if (random.Next() >= (prop == "water_tank" ? .85 : 1.0)) continue;
        const float px = width * float(.3 + .4 * random.Next());
        const float pz = -depth * float(.25 + .5 * (i + random.Next()) / std::max(1, props));
        const float yaw = random.Next() < .5 ? 0.f : Pi / 2.f;
        Put(out, kit.Prop(prop), "prop." + prop, {px, height, pz}, yaw, glm::vec3(1.f));
    }
    // Extras (building_kit.extras).
    if (spec.extra == "Scaffolding")
        for (int b = 0; b < bays; ++b)
            for (int f = 0; f < floors; ++f)
                Put(out, kit.Prop("scaffold_bay"), "prop.scaffold_bay", {b * W * sx, level(f), 0.f}, 0.f,
                    {W * sx / 2.f, (f == 0 ? G : F) / 3.f, 1.f}, FaceFront, b, f, true);
    else if (spec.extra == "Wall lamps")
        for (int k = 0; k < 2; ++k)
            Put(out, kit.Prop("wall_lamp"), "prop.wall_lamp",
                {(entrance + k) * W * sx + (k == 0 ? .12f : -.12f), kit.firstFloorRaise + 2.7f, 0.f}, 0.f,
                glm::vec3(1.f), FaceFront, entrance, 0, true);
}

// building_kit.assemble_tower: curtain wall on all four sides, in blocks of floors.
void AssembleTower(const BuildingKitDefinition& kit, const BuildingAssemblySpec& spec, Placements& out)
{
    const float W = kit.bay, G = kit.ground, F = kit.floor, C = kit.crown;
    const float span = W * float(kit.blockBays);
    const int floors = std::max(1, spec.floors);
    const auto level = [&](int f) { return f == 0 ? 0.f : G + (f - 1) * F; };
    struct Block { float x, z, width, depth; int first, last; };
    std::vector<Block> blocks{{0.f, 0.f, spec.width, spec.depth, 0, floors}};
    const bool podium = spec.podiumFloors > 0 && spec.setback > 0.f && spec.podiumFloors < floors &&
        spec.width > 2.f * spec.setback && spec.depth > 2.f * spec.setback;
    if (podium)
        blocks = {{0.f, 0.f, spec.width, spec.depth, 0, spec.podiumFloors},
            {spec.setback, -spec.setback, spec.width - 2.f * spec.setback, spec.depth - 2.f * spec.setback,
                spec.podiumFloors, floors}};
    for (size_t index = 0; index < blocks.size(); ++index)
    {
        const auto& block = blocks[index];
        const bool top = index + 1 == blocks.size();
        struct Side { float x, z, yaw, length; int face; };
        const Side sides[4] = {{block.x, block.z, 0.f, block.width, FaceFront},
            {block.x + block.width, block.z, Pi / 2.f, block.depth, FaceRight},
            {block.x + block.width, block.z - block.depth, Pi, block.width, FaceBack},
            {block.x, block.z - block.depth, -Pi / 2.f, block.depth, FaceLeft}};
        for (const auto& side : sides)
        {
            const int columns = std::max(1, RoundHalfEven(side.length / span));
            const float sx = side.length / (columns * span);
            const float c = std::cos(side.yaw), s = std::sin(side.yaw);
            for (int column = 0; column < columns; ++column)
            {
                const float along = column * span * sx;
                const float x = side.x + along * c, z = side.z - along * s;
                // A setback tower's faces are numbered after its podium's (4 per block).
                const int face = side.face + 4 * static_cast<int>(index);
                const auto put = [&](const std::string& role, int floor, float height) {
                    Put(out, kit.Module(role), role, {x, level(floor), z}, side.yaw, {sx, 1.f, 1.f}, face,
                        column, floor, false, {span * sx, height});
                };
                int f = block.first;
                if (f == 0)
                {
                    const int entrance = spec.entranceColumn >= 0 ? std::min(spec.entranceColumn, columns - 1)
                        : columns / 2;
                    put(side.face == FaceFront && column == entrance ? "ground.entrance" : "ground.lobby", 0, G);
                    f = 1;
                }
                while (f < block.last)
                {
                    if (block.last - f >= 4) { put("floor.block4", f, 4.f * F); f += 4; }
                    else { put("floor.block1", f, F); f += 1; }
                }
                put(top ? "crown.screen" : "crown.parapet", block.last, top ? C : 1.1f);
            }
        }
        // Corner columns to the block's top (and its crown).
        const float height = level(block.last) - level(block.first) + (top ? C : 1.1f);
        const glm::vec2 corners[4] = {{block.x, block.z}, {block.x + block.width, block.z},
            {block.x + block.width, block.z - block.depth}, {block.x, block.z - block.depth}};
        for (const auto& corner : corners)
            Put(out, kit.Module("corner"), "corner", {corner.x, level(block.first), corner.y}, 0.f,
                {1.f, height, 1.f});
        Put(out, kit.Prop("roof_slab"), "prop.roof_slab", {block.x, level(block.last) - .3f, block.z}, 0.f,
            {block.width, .3f, block.depth});
        if (top)
            Put(out, kit.Prop("rooftop_plant"), "prop.rooftop_plant",
                {block.x + block.width / 2.f, level(block.last), block.z - block.depth / 2.f}, 0.f, glm::vec3(1.f));
    }
    if (spec.extra == "Antenna")
    {
        const float inset = podium ? spec.setback : 0.f;
        Put(out, kit.Prop("antenna"), "prop.antenna",
            {inset + (spec.width - 2.f * inset) * .3f, level(floors), -inset - (spec.depth - 2.f * inset) * .3f},
            0.f, glm::vec3(1.f));
    }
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

struct OutlineEdge
{
    glm::vec2 a{0.f}, d{1.f, 0.f}, n{0.f, 1.f};   // start, direction, outward normal
    float length = 0.f;
    int kind = EdgeRear, face = 0;
    bool front = false;                            // tier 0's edge 0: the entrance
};

void AssembleOutline(const BuildingKitDefinition& kit, const BuildingAssemblySpec& spec, Placements& out)
{
    const float W = kit.bay, G = kit.ground, F = kit.floor, C = kit.crown;
    const bool tower = kit.IsTower();
    const int floors = std::max(1, spec.floors);
    const auto level = [&](int f) { return f == 0 ? 0.f : G + (f - 1) * F; };
    const float span = tower ? W * float(kit.blockBays) : W;
    const std::string ground = spec.groundRole.empty() ? kit.groundDefault : spec.groundRole;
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
    // The stair core (Floors + core): a rectangle along tier 0's front edge, placed where it
    // fits nearest the middle of the plan, up through every tier it fits in.
    struct Core { bool active = false, ended = false; glm::vec2 origin{0.f}, u{1.f, 0.f}, n{0.f, 1.f}; } core;
    size_t lastCore = size_t(-1);
    const float coreWidth = kit.pieces.core.x, coreDepth = kit.pieces.core.y;
    const auto coreQuad = [&](float margin) {
        const glm::vec2 o = core.origin - core.u * margin + core.n * margin;
        const glm::vec2 x = core.u * (coreWidth + 2.f * margin), z = core.n * (coreDepth + 2.f * margin);
        return std::array<glm::vec2, 4>{o, o + x, o + x - z, o - z};
    };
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
        for (size_t r = 0; r < rings.size(); ++r)
        {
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
                edge.face = face++;
                edge.front = t == 0 && r == 0 && i == 0;
            }
            // Walls: whole bays stretched over each edge (masonry up to about 15 %, the rest
            // plain wall at both ends), party walls blind.
            for (const auto& edge : edges)
            {
                const float L = edge.length;
                const float yaw = std::atan2(-edge.d.y, edge.d.x);
                const auto at = [&](float along, float y) {
                    return glm::vec3(edge.a.x + edge.d.x * along, y, edge.a.y + edge.d.y * along);
                };
                int columns = 0;
                float sx = 1.f, margin = 0.f;
                if (tower)
                {
                    columns = std::max(1, RoundHalfEven(L / span));
                    sx = L / (columns * span);
                }
                else if (edge.kind != EdgeParty)
                {
                    columns = RoundHalfEven(L / W);
                    while (columns > 0 && L / (columns * W) < .85f) --columns;
                    if (columns > 0) sx = std::min(L / (columns * W), 1.15f);
                    margin = (L - columns * W * sx) * .5f;
                }
                else margin = L * .5f;
                const float bay = span * sx;
                const float wallTop = top + parapet;
                if (!tower)
                {
                    // Plain wall: on the edge's face, not a bay (column -1, no size).
                    const auto plain = [&](float along, float y, float length, float height, int floor) {
                        Put(out, blind, "floor.blind", at(along, y), yaw, {length / W, height / F, 1.f}, edge.face, -1,
                            floor);
                    };
                    if (columns == 0) plain(0.f, base, L, wallTop - base, f0);
                    else
                    {
                        if (margin > .01f)
                        {
                            plain(0.f, base, margin, wallTop - base, f0);
                            plain(L - margin, base, margin, wallTop - base, f0);
                        }
                        if (edge.kind != EdgeStreet)   // the plain parapet over the windows
                            plain(margin, top, L - 2.f * margin, parapet, f1);
                    }
                }
                const int entrance = edge.front && columns > 0 ? (tower
                    ? (spec.entranceColumn >= 0 ? std::min(spec.entranceColumn, columns - 1) : columns / 2)
                    : EntranceBay(kit, spec, columns)) : -1;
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
                    for (int f = f0; f < f1; ++f)
                    {
                        if (f > 0) put("floor.window", f, {sx, 1.f, 1.f}, F);
                        else if (edge.kind == EdgeStreet) put(c == entrance ? "ground.entrance" : ground, 0, {sx, 1.f, 1.f}, G);
                        else put("floor.window", 0, {sx, G / F, 1.f}, G);
                    }
                    if (edge.kind == EdgeStreet) put("crown.cornice", f1, {sx, 1.f, 1.f}, C);
                    if (edge.kind == EdgeStreet && spec.extra == "Scaffolding")
                        for (int f = f0; f < f1; ++f)
                            Put(out, kit.Prop("scaffold_bay"), "prop.scaffold_bay", at(x, level(f)), yaw,
                                {bay / 2.f, (f == 0 ? G : F) / 3.f, 1.f}, edge.face, c, f, true);
                }
                if (!tower && edge.front && columns > 0)
                {
                    // Overlays (fire escapes) beside the entrance, every floor above the ground.
                    for (const auto& [role, spanBays] : kit.overlays)
                    {
                        if (columns < spanBays + 1) continue;
                        const int start = entrance >= spanBays ? 0 : columns - spanBays;
                        for (int f = std::max(1, f0); f < f1; ++f)
                            Put(out, kit.Module(role), role, at(margin + start * bay, level(f)), yaw, {sx, 1.f, 1.f},
                                edge.face, start, f, true);
                    }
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
        // Interior: floor slabs (the outline moved in to the walls' inside faces, less its
        // courts and the core's shaft) at every floor line of the tier, the core per floor.
        if (spec.interior != InteriorNone)
        {
            const float wall = kit.pieces.wall;
            const auto inside = InsetBuildingOutline(outer, wall);
            std::vector<std::vector<glm::vec2>> holes;
            for (const auto& court : courts) holes.push_back(InsetBuildingOutline(court, wall));
            if (spec.interior == InteriorFloorsCore && !core.ended)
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
            const bool withCore = spec.interior == InteriorFloorsCore && core.active && !core.ended;
            if (withCore)
            {
                const auto shaft = coreQuad(0.f);
                holes.emplace_back(shaft.begin(), shaft.end());
                const float yaw = std::atan2(-core.u.y, core.u.x);
                for (int f = f0; f < f1; ++f)
                {
                    lastCore = out.size();
                    Put(out, kit.Module("core.stair"), "core.stair", {core.origin.x, level(f), core.origin.y}, yaw,
                        {1.f, f == 0 ? G / F : 1.f, 1.f});
                    if (lastCore == out.size()) lastCore = size_t(-1);   // the kit has no core
                }
            }
            const auto floorTriangles = TriangulateBuildingOutline(inside, holes);
            const std::string& floorTriangle = kit.Prop("floor_tri");
            // Floor 0 just over the ground; a tier's first floor a thin finish on the roof under it.
            for (int f = f0; f < f1; ++f)
            {
                const float y = f == 0 ? .02f : level(f) + (f == f0 ? .01f : 0.f);
                const float thickness = f == f0 && f > 0 ? .05f : .25f;
                for (size_t k = 0; k + 2 < floorTriangles.size(); k += 3)
                {
                    const glm::vec2 a = floorTriangles[k], b = floorTriangles[k + 1], c = floorTriangles[k + 2];
                    PutSheared(out, floorTriangle, "interior.floor", {a.x, y - thickness, a.y}, c - a, b - a, thickness);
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

std::vector<BuildingModulePlacement> AssembleBuilding(const BuildingKitDefinition& kit,
    const BuildingAssemblySpec& spec)
{
    Placements out;
    if (!spec.tiers.empty()) AssembleOutline(kit, spec, out);
    else if (!(spec.width > .1f) || !(spec.depth > .1f) || !std::isfinite(spec.width) || !std::isfinite(spec.depth))
        return out;
    else if (kit.IsTower()) AssembleTower(kit, spec, out);
    else AssembleRow(kit, spec, out);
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
            else if (i != 0 && outLength >= .02f && std::abs(Cross(in / inLength, out / outLength)) < .035f)
            {
                // Straight on (or straight back): edges prev and i become one.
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
        if (glm::length(q) > 4.f * distance) q *= 4.f * distance / glm::length(q);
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
    const BuildingAssemblySpec& spec, float inset, float topGap)
{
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
    const auto rectangle = [](float x, float z, float width, float depth) {
        return std::vector<glm::vec2>{{x, z}, {x + width, z}, {x + width, z - depth}, {x, z - depth}};
    };

    if (!spec.tiers.empty())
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
        return triangles;
    }
    if (!(spec.width > .1f) || !(spec.depth > .1f) || !std::isfinite(spec.width) || !std::isfinite(spec.depth))
        return triangles;
    // A tower's podium and its set-back block (as AssembleTower), or the one block.
    const bool podium = kit.IsTower() && spec.podiumFloors > 0 && spec.setback > 0.f && spec.podiumFloors < floors &&
        spec.width > 2.f * spec.setback && spec.depth > 2.f * spec.setback;
    if (podium)
    {
        const auto low = inward(CleanBuildingOutline(rectangle(0.f, 0.f, spec.width, spec.depth), nullptr));
        if (!low.empty()) prism(low, {}, 0.f, level(spec.podiumFloors) - topGap);
        const auto high = inward(CleanBuildingOutline(rectangle(spec.setback, -spec.setback,
            spec.width - 2.f * spec.setback, spec.depth - 2.f * spec.setback), nullptr));
        if (!high.empty()) prism(high, {}, level(spec.podiumFloors) - topGap, level(floors) + crown - topGap);
        return triangles;
    }
    const auto block = inward(CleanBuildingOutline(rectangle(0.f, 0.f, spec.width, spec.depth), nullptr));
    if (!block.empty()) prism(block, {}, 0.f, level(floors) + crown - topGap);
    return triangles;
}
}
