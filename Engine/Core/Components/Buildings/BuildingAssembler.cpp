#include "Core/Components/Buildings/BuildingAssembler.h"

#include "Core/Components/Mesh/Mesh.h"
#include "Core/Serialization/Json.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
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
}

std::vector<BuildingModulePlacement> AssembleBuilding(const BuildingKitDefinition& kit,
    const BuildingAssemblySpec& spec)
{
    Placements out;
    if (!(spec.width > .1f) || !(spec.depth > .1f) || !std::isfinite(spec.width) || !std::isfinite(spec.depth))
        return out;
    if (kit.IsTower()) AssembleTower(kit, spec, out);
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
}
