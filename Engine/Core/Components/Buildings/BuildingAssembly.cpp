#include "Core/Rendering/RenderJobs.h"
#include "Core/Components/Buildings/BuildingAssembly.h"

#include "Core/Components/Buildings/Door.h"
#include "Core/Components/Camera/Camera.h"

#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Mesh/InstancedPartDraws.h"
#include "Core/Components/Physics/MeshObjectCollider.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Components/Terrain/Objects/SharedPrefabParts.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Terrain/Editing/TerrainMeshStamp.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/Json.h"
#include "Core/Serialization/SceneSerializer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <map>
#include <mutex>
#include <set>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace Engine::Components
{
using Engine::Serialization::JsonValue;
static void TempDumpBuilding(const Engine::Core::Object* owner, const std::vector<BuildingModulePlacement>& placements); // TEMP-DIAG

namespace
{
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

std::string Text(const JsonValue& value, const char* key)
{
    const auto& entry = value[key];
    return entry.IsString() ? entry.AsString() : std::string{};
}

// One instanced draw: a module mesh at a distance level (or its glass), on a material.
// Whether a material asset draws fake rooms (interiorEnabled: glass over a room that is not
// there), read once per path. With a real interior such glass is drawn with the kit's clear glass.
bool MaterialShowsRooms(const std::string& path)
{
    static std::mutex mutex;
    static std::map<std::string, bool> cache;
    std::lock_guard lock(mutex);
    if (const auto found = cache.find(path); found != cache.end()) return found->second;
    bool rooms = false;
    try
    {
        const auto value = Engine::Serialization::AssetParseFile(Mesh::ResolveFilePath(path));
        rooms = value["interiorEnabled"].IsBool() && value["interiorEnabled"].AsBool();
    }
    catch (const std::exception&) {}
    cache[path] = rooms;
    return rooms;
}

// The kit files in a folder of Assets/Buildings ("Kits" kit.json, "FloorKits" floorkit.json) and
// in the setting's (Assets/Apocalypse/Kits, Assets/Apocalypse/Interiors/FloorKits).
std::vector<std::string> KitPaths(const std::string& folder = "Kits", const std::string& file = "kit.json")
{
    std::vector<std::string> kits;
    for (const std::string base : {"Assets/Buildings/" + folder,
             folder == "Kits" ? std::string("Assets/Apocalypse/Kits") : std::string("Assets/Apocalypse/Interiors/FloorKits")})
    {
        std::error_code error;
        const std::string root = Mesh::ResolveFilePath(base);
        if (root.empty()) continue;
        std::vector<std::string> found;
        for (const auto& entry : std::filesystem::directory_iterator(root, error))
            if (entry.is_directory() && std::filesystem::exists(entry.path() / file))
                found.push_back(base + "/" + entry.path().filename().string() + "/" + file);
        std::sort(found.begin(), found.end());
        kits.insert(kits.end(), found.begin(), found.end());
    }
    return kits;
}


const char* FaceName(int face)
{
    static const char* names[4] = {"Front", "Right", "Back", "Left"};
    if (face < 0) return "-";
    return names[face % 4];
}

std::string Stem(const std::string& path)
{
    const auto slash = path.find_last_of("/\\");
    std::string stem = slash == std::string::npos ? path : path.substr(slash + 1);
    if (const auto dot = stem.rfind('.'); dot != std::string::npos) stem.resize(dot);
    return stem;
}
}

BuildingAssembly::BuildingAssembly()
{
    SetTypeName(COMPONENT_TYPE_NAME(BuildingAssembly));
    singlecomponent = true;
    RegisterField("width", width, "Building");
    RegisterFieldTooltip("width", "Frontage (m): bays are fitted to it (stretched up to about 15 %).");
    RegisterField("depth", depth, "Building");
    RegisterFieldTooltip("depth", "From the front back (m).");
    RegisterField("floors", floors, "Building");
    RegisterFieldTooltip("floors", "Floors, counting the ground floor.");
    RegisterField("seed", seed, "Building");
    RegisterFieldTooltip("seed", "Picks the options left to chance and places the roof props.");
    RegisterField("entranceColumn", entranceColumn, "Building");
    RegisterFieldTooltip("entranceColumn", "The front's entrance bay, counted from the left end (-1: the kit's rule).");
    RegisterField("sideWindows", sideWindows, "Building");
    RegisterFieldTooltip("sideWindows", "Sides with windows instead of a blind party wall (a corner lot): 1 left, 2 right, 3 both.");
    RegisterField("backDoors", backDoors, "Building");
    RegisterFieldTooltip("backDoors", "Service doors (the kit's steel door bay, ground.service): 1 one on every alley "
        "wall, on the first rear wall and, by seed, on a corner lot's other street faces; 0 none. The building tool "
        "puts one on any ground bay by hand.");
    RegisterField("doorDistance", doorDistance, "Building");
    RegisterFieldTooltip("doorDistance", "Running: the kit's doors are objects of their own (so a script can open "
        "them) only within this distance of the camera (m); further out the building draws them with its modules, "
        "open or shut as their state says. 0: objects whenever the building exists (each a prefab instance, slow "
        "to load in a city). The editor shows them all.");
    RegisterField("doorOpenShare", doorOpenShare, "Building");
    RegisterFieldTooltip("doorOpenShare", "The share of its doors (entrances and the interior's) standing open, "
        "picked by seed per door; a door set by hand (Doors below, or its Door's open in the editor) keeps its own.");
    RegisterField("ruinDoorOpenShare", ruinDoorOpenShare, "Building");
    RegisterFieldTooltip("ruinDoorOpenShare", "The same for a damaged or partly collapsed building (the larger "
        "of the two is used).");
    RegisterField("ruin", ruin, "Building");
    RegisterFieldTooltip("ruin", "How ruined it is: 0 intact, 1 damaged (stands whole), 2 partly collapsed (no "
        "crown or roof props: lower its floors to what still stands), 3 collapsed (nothing is assembled).");
    RegisterField("foundation", foundation, "Building");
    RegisterFieldTooltip("foundation", "How far below the ground floor its concrete base course reaches (m), so "
        "a building raised onto sloping ground stands on it where the ground falls away. 0: the kit's depth.");
    RegisterField("baseCourse", baseCourse, "Building");
    RegisterFieldTooltip("baseCourse", "Lay the kit's concrete base course under the outside walls (down to the "
        "foundation). Off: no base course or basement storeys; seat the building in the ground instead (Ground: "
        "groundFollow, groundDepth).");
    RegisterField("entranceDrop", entranceDrop, "Building");
    RegisterFieldTooltip("entranceDrop", "How far below the ground floor the street in front of the entrance lies "
        "(m): the entrance gets concrete steps down to it. 0: none.");
    RegisterField("frontRoom", frontRoom, "Building");
    RegisterFieldTooltip("frontRoom", "Clear ground in front of its street walls, out to the roadbed (m). With less "
        "than the kit's stoop or areaway railing needs, the ground bays are laid flush and the entrance steps turn "
        "along the facade or are left out. 0: not limited.");
    RegisterField("stampGround", stampGround, "Ground");
    RegisterFieldTooltip("stampGround", "Cut the terrain exactly along the ground-floor outline and lay it as a "
        "level pad under the building, ramping to the ground round it (drawn and collided).");
    RegisterField("groundBand", groundBand, "Ground");
    RegisterFieldTooltip("groundBand", "Width (m) of the ramp from the pad's edge to the terrain round it.");
    RegisterField("groundDrop", groundDrop, "Ground");
    RegisterFieldTooltip("groundDrop", "How far below the ground floor the pad lies (m). -1: the entrance drop, "
        "so the entrance steps land on it.");
    RegisterField("groundFill", groundFill, "Ground");
    RegisterFieldTooltip("groundFill", "Fill the pad under the building in the terrain's collision (the drawn "
        "ground is always open inside, hidden by the floor). Off: open there too (a basement brings its own floor).");
    RegisterField("groundFollow", groundFollow, "Ground");
    RegisterFieldTooltip("groundFollow", "Seat the building in the ground: the terrain is cut along the outline at "
        "its own height (never under the ground floor) and meets the walls as it lies, instead of a level pad "
        "ramping out over groundBand. Keep groundBand small (a few decimetres).");
    RegisterField("groundDepth", groundDepth, "Ground");
    RegisterFieldTooltip("groundDepth", "How far under the ground floor the ground is dug out inside the outline "
        "(m): walls down from the outline and a floor in the terrain's collision (a basement's depth, or a little "
        "to seat the building). 0: the fill at the pad.");
    RegisterField("groundBlind", groundBlind, "Ground");
    RegisterFieldTooltip("groundBlind", "Where the ground against an outside wall rises this far over a bay's floor "
        "(m), the bay is laid as plain wall instead of its window or door (the ground line along the walls is set "
        "with the building's placement, tools/apocalypse_ground_rule.py).");
    RegisterField("ruinOpenings", ruinOpenings, "Building");
    RegisterFieldTooltip("ruinOpenings", "Share of a damaged or partly collapsed masonry building's upper bays "
        "that are broken out, in clusters (a partly collapsed one also loses part of its top floor). -1: by its "
        "ruin (0.06 damaged, 0.14 partly collapsed); 0: none.");
    RegisterField("disarray", disarray, "Interior");
    RegisterFieldTooltip("disarray", "How ransacked its furnished floors are, 0 (as furnished) to 1: the floor "
        "kit's \"abandoned\" damage scaled by it (furniture gone, knocked over or shoved about, door leaves off, "
        "litter over the floors). A damaged or partly collapsed building takes the worse of this and its ruin.");
    RegisterField("interior", interior, "Interior");
    RegisterFieldTooltip("interior", "-1 the kit's default (kit.json \"interior\": modular for every kit), 0 the "
        "shell only (fake rooms behind the glass), 1 floor slabs at every floor, 2 floors and a stair core, 3 modular: "
        "those and each floor furnished from its floor kit (rooms, doors, furniture). With an interior the glass is "
        "clear.");
    RegisterField("interiorDistance", interiorDistance, "Interior");
    RegisterFieldTooltip("interiorDistance", "Running: the interior's furniture and debris only while the camera "
        "is within this distance (m) and looking this way (or very near); zoom does not change it, so what hides a "
        "player inside is the same for everyone. Measured to each floor: a tall tower furnishes only the floors "
        "within it. The rooms, stairs and doors are always built. 0: always furnished.");
    RegisterField("colliderDistance", colliderDistance, "Interior");
    RegisterField("colliderHeight", colliderHeight, "Interior");
    RegisterField("floorsPerBlock", floorsPerBlock, "Interior");
    RegisterFieldTooltip("floorsPerBlock", "Floors in one placement block of the interior's draws (the renderer tests a "
        "block before its pieces): more builds faster when the building comes near, fewer culls finer.");
    RegisterFieldTooltip("colliderHeight", "Running: colliders and interior door objects only on the floors within "
        "this height (m) above and below the camera (0: the collider distance).");
    RegisterFieldTooltip("colliderDistance", "Running: the interior's colliders and door objects only within this "
        "distance of the camera (m; 0: always with the interior), measured to each floor (a tower's walls collide "
        "whole, its rooms only on the floors within it).");
    RegisterField("colliders", colliders, "Interior");
    RegisterFieldTooltip("colliders", "With an interior, in a running scene: colliders for the walls, floors and "
        "stairs (one static triangle mesh).");
    RegisterField("shadowProxy", shadowProxy, "Shadows");
    RegisterFieldTooltip("shadowProxy", "A solid box inside the walls, drawn into the shadow maps only: the sun "
        "cannot shine through the hollow building's seams and windows.");
    RegisterField("occluder", occluder, "Culling");
    RegisterFieldTooltip("occluder", "The building's box, just outside its walls, hides what stands behind it "
        "from the camera (CPU occlusion buffer, by its far side: its own rooms stay visible through the "
        "windows). Off for a building one can see straight through (open ruins, glass pavilions).");
    RegisterField("podiumFloors", podiumFloors, "Building");
    RegisterFieldTooltip("podiumFloors", "Rectangles: floors of a podium on the whole lot, the floors above set back "
        "(0: none; a second tier). Outline buildings set their tiers instead.");
    RegisterField("setback", setback, "Building");
    RegisterFieldTooltip("setback", "Rectangles: how far the floors above the podium stand back on every side (m).");
}

BuildingAssemblySpec BuildingAssembly::Spec() const
{
    BuildingAssemblySpec spec;
    spec.width = width;
    spec.depth = depth;
    spec.floors = floors;
    spec.seed = seed;
    spec.groundRole = groundRole;
    spec.podiumFloors = podiumFloors;
    spec.setback = setback;
    spec.extra = extra;
    spec.entranceColumn = entranceColumn;
    spec.sideWindows = sideWindows;
    spec.backDoors = backDoors;
    spec.ruin = ruin;
    spec.foundation = foundation;
    spec.baseCourse = baseCourse;
    spec.groundLine = groundLine;
    spec.groundBlind = groundBlind;
    spec.entranceDrop = entranceDrop;
    spec.frontRoom = frontRoom;
    spec.ruinOpenings = ruinOpenings;
    spec.disarray = disarray;
    spec.breaches = breaches;
    spec.choices = choices;
    spec.overrides = overrides;
    spec.bayOverlays = bayOverlays;
    spec.tiers = tiers;
    spec.interior = BuiltInterior();
    spec.groundFloorKit = groundFloorKit;
    spec.floorKit = floorKit;
    spec.roomTypes = roomTypes;
    spec.pieceEdits = pieceEdits;
    spec.addedProps = addedProps;
    return spec;
}

int BuildingAssembly::BuiltInterior() const
{
    if (interior >= 0) return std::min(interior, int(InteriorModular));
    const auto kit = Kit();
    return kit ? kit->interior : InteriorNone;
}

int BuildingAssembly::FloorAt(float y) const
{
    const float storey = std::max(m_floorHeight, .5f);
    if (y >= m_groundHeight) return 1 + static_cast<int>(std::floor((y - m_groundHeight) / storey));
    return y >= 0.f ? 0 : -1 - static_cast<int>(std::floor(-y / storey));
}

glm::ivec2 BuildingAssembly::FloorsWithin(const glm::vec3& point, float reach, float height)
{
    if (!(reach > 0.f) || !UpdateBounds()) return AllFloors();
    const float side = std::max(0.f, glm::length(glm::vec2(point.x, point.z) - m_footprintCentre) - m_footprintRadius);
    if (side > reach) return {1, 0};
    // Floors within `reach` of the point's height, however far it is to the side: the window
    // changes only as the camera climbs. A sphere's (shrinking with the side distance) rebuilt
    // a tower's colliders and doors every few metres of a walk past it (304 collider builds in
    // a 1,800-frame Midtown walk, 2026-12-08).
    const float up = height > 0.f ? std::min(height, reach) : reach;
    // Within its own floors: all of them is every floor (a low building never rebuilds as the
    // camera climbs).
    const int last = std::max(0, floors - 1);
    const glm::ivec2 within(std::max(0, FloorAt(point.y - up)), std::min(last, FloorAt(point.y + up)));
    if (within.x <= 0 && within.y >= last) return AllFloors();
    return within.x > within.y ? glm::ivec2(1, 0) : within;
}

bool BuildingAssembly::FurnishingsBuilt() const
{
    const bool running = Owner && Owner->GetScene() && Owner->GetScene()->HasStarted();
    return !running || !(interiorDistance > 0.f) || m_interiorOpen;
}

std::shared_ptr<const BuildingKitDefinition> BuildingAssembly::Kit() const
{
    return LoadBuildingKit(kitAsset);
}

namespace
{
// Furniture and debris (interior.prop.*, interior.debris.*): what the interior distance streams.
bool IsFurnishing(const BuildingModulePlacement& placement)
{
    return placement.role.rfind("interior.prop.", 0) == 0 || placement.role.rfind("interior.debris.", 0) == 0;
}
}

std::vector<BuildingModulePlacement> BuildingAssembly::Assemble() const
{
    const auto kit = Kit();
    if (!kit) return {};
    auto placements = AssembleBuilding(*kit, Spec());
    // The rooms always; their furnishings only while built (FurnishingsBuilt).
    if (!FurnishingsBuilt())
        placements.erase(std::remove_if(placements.begin(), placements.end(), IsFurnishing), placements.end());
    return placements;
}

uint64_t BuildingAssembly::PlacementsKey() const
{
    // Signature covers the spec but for the values below (and adds the provider,
    // sharing and pose, which placements do not depend on).
    uint64_t hash = Signature(nullptr, false);
    MixValue(hash, foundation);
    if (!baseCourse) MixValue(hash, 0x62617365ull);   // (on: the hash, and the far mesh, stay as baked)
    if (!groundLine.empty())
    {
        MixValue(hash, groundBlind);
        for (const auto& point : groundLine) MixValue(hash, point);
    }
    MixValue(hash, entranceDrop);
    if (frontRoom > 0.f) MixValue(hash, frontRoom);      // (unset: the hash, and the far mesh, stay as baked)
    MixValue(hash, ruinOpenings);
    return hash | 1;   // never 0 (0: none kept)
}

const std::vector<BuildingModulePlacement>& BuildingAssembly::AllPlacements()
{
    // ENGINE_BUILDING_PLACEMENT_CACHE=0: assembled on every build (A/B).
    static const bool cache = [] { const char* v = std::getenv("ENGINE_BUILDING_PLACEMENT_CACHE"); return !(v && v[0] == '0'); }();
    const uint64_t key = PlacementsKey();
    if (!cache || key != m_placementsKey)
    {
        const auto kit = Kit();
        m_placements = kit ? AssembleBuilding(*kit, Spec()) : std::vector<BuildingModulePlacement>{};
        m_placementsKey = kit ? key : 0;
        TempDumpBuilding(Owner, m_placements);
    }
    return m_placements;
}

bool BuildingAssembly::PlacementsReady()
{
    static const bool async = [] { const char* v = std::getenv("ENGINE_BUILDING_ASYNC_ASSEMBLY"); return !(v && v[0] == '0'); }();
    if (!async) return true;
    const uint64_t key = PlacementsKey();
    if (key == m_placementsKey || key == m_assemblyFailedKey) return true;   // failed: Build reports it
    if (m_assembling.valid() && m_assemblingKey == key) return false;      // on its way
    const auto kit = Kit();
    if (!kit) return true;
    m_assemblingKey = key;
    m_assemblingShellKey = ShellPartsKey(key);
    m_assembling = Engine::Rendering::RenderJobs::Get().Submit(
        [kit, spec = Spec(), clearGlass = BuiltInterior() != InteriorNone, perBlock = floorsPerBlock] {
            Assembled assembled;
            assembled.placements = AssembleBuilding(*kit, spec);
            // The floor kits' surfaces (kept by the cache; a reload makes new definitions and a new key).
            const bool modular = spec.interior == InteriorModular;
            const auto groundKit = modular ? BuildingGroundFloorKit(*kit, spec) : nullptr;
            const auto upperKit = modular ? BuildingUpperFloorKit(*kit, spec) : nullptr;
            assembled.shellParts = ShellParts(*kit, assembled.placements, clearGlass, perBlock, groundKit.get(),
                upperKit.get());
            return assembled;
        });
    return false;
}

uint64_t BuildingAssembly::ShellPartsKey(uint64_t placementsKey) const
{
    uint64_t hash = placementsKey;
    MixValue(hash, BuiltInterior() != InteriorNone);
    MixValue(hash, floorsPerBlock);
    return hash | 1;
}

// TEMP-DIAG: ENGINE_DUMP_BUILDINGS="x,z,radius,file" appends each assembled building near (x, z):
// its world matrix and every placement (role, mesh, building-frame position, yaw, face, column, floor, size).
static void TempDumpBuilding(const Engine::Core::Object* owner, const std::vector<BuildingModulePlacement>& placements)
{
    static const char* spec = std::getenv("ENGINE_DUMP_BUILDINGS");
    if (!spec || !owner) return;
    static float px = 0, pz = 0, radius = 0; static char path[512] = {}; static bool parsed = false;
    if (!parsed) { parsed = true; std::sscanf(spec, "%f,%f,%f,%511s", &px, &pz, &radius, path); }
    const glm::dmat4 world = owner->transform.GetWorldMatrixD();
    const double dx = world[3].x - px, dz = world[3].z - pz;
    if (dx * dx + dz * dz > double(radius) * radius) return;
    static std::mutex mutex; static std::set<std::string> done;
    std::lock_guard<std::mutex> lock(mutex);
    if (!done.insert(owner->name).second) return;
    std::FILE* file = std::fopen(path, "ab");
    if (!file) return;
    std::fprintf(file, "{\"name\":\"%s\",\"world\":[", owner->name.c_str());
    for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) std::fprintf(file, "%s%.4f", c || r ? "," : "", world[c][r]);
    std::fprintf(file, "],\"placements\":[");
    for (size_t i = 0; i < placements.size(); ++i)
    {
        const auto& p = placements[i];
        const glm::vec3 at = p.hasMatrix ? glm::vec3(p.matrix[3]) : p.position;
        std::fprintf(file, "%s{\"role\":\"%s\",\"mesh\":\"%s\",\"p\":[%.3f,%.3f,%.3f],\"yaw\":%.4f,\"face\":%d,\"col\":%d,\"floor\":%d,\"size\":[%.3f,%.3f],\"scale\":[%.3f,%.3f,%.3f]}",
            i ? "," : "", p.role.c_str(), p.mesh.c_str(), at.x, at.y, at.z, p.yaw, p.face, p.column, p.floor, p.size.x, p.size.y, p.scale.x, p.scale.y, p.scale.z);
    }
    std::fprintf(file, "]}\n");
    std::fclose(file);
}

void BuildingAssembly::CollectAssembly()
{
    if (!m_assembling.valid() || m_assembling.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    try
    {
        auto assembled = m_assembling.get();
        // Gone far meanwhile: nothing to build (Clear released the placements).
        if (m_farDrawn) return;
        m_placements = std::move(assembled.placements);
        m_placementsKey = m_assemblingKey;
        TempDumpBuilding(Owner, m_placements);
        m_shellParts = std::move(assembled.shellParts);
        m_shellPartsKey = m_assemblingShellKey;
    }
    catch (...) { m_assemblyFailedKey = m_assemblingKey; }
    if (Owner && Owner->GetScene()) DeferGraphicsPreparation(Owner->GetScene()->GetGraphicsProvider());
}

bool BuildingAssembly::MakeOutline()
{
    if (!tiers.empty()) return false;
    const auto outline = BuildingOutlineSpec(Spec());
    if (outline.tiers.empty()) return false;
    tiers = outline.tiers;
    overrides = outline.overrides;
    bayOverlays = outline.bayOverlays;
    podiumFloors = 0;
    setback = 0.f;
    sideWindows = 0;
    Rebuild();
    return true;
}

void BuildingAssembly::SetRoomType(int floor, int room, const std::string& type)
{
    roomTypes.erase(std::remove_if(roomTypes.begin(), roomTypes.end(), [&](const auto& entry) {
        return entry.floor == floor && entry.room == room;
    }), roomTypes.end());
    pieceEdits.erase(std::remove_if(pieceEdits.begin(), pieceEdits.end(), [&](const auto& entry) {
        return entry.floor == floor && entry.room == room;
    }), pieceEdits.end());
    if (!type.empty()) roomTypes.push_back({floor, room, type});
    Rebuild();
}

BuildingAssemblySpec::PieceEdit& BuildingAssembly::EditPiece(int floor, int room, int piece)
{
    for (auto& entry : pieceEdits)
        if (entry.floor == floor && entry.room == room && entry.piece == piece) return entry;
    BuildingAssemblySpec::PieceEdit entry;
    entry.floor = floor;
    entry.room = room;
    entry.piece = piece;
    pieceEdits.push_back(entry);
    return pieceEdits.back();
}

bool BuildingAssembly::ClearPieceEdit(int floor, int room, int piece)
{
    const auto before = pieceEdits.size();
    pieceEdits.erase(std::remove_if(pieceEdits.begin(), pieceEdits.end(), [&](const auto& entry) {
        return entry.floor == floor && entry.room == room && entry.piece == piece;
    }), pieceEdits.end());
    if (pieceEdits.size() == before) return false;
    Rebuild();
    return true;
}

void BuildingAssembly::SetBayOverride(int face, int column, int floor, const std::string& module)
{
    for (auto& entry : overrides)
        if (entry.face == face && entry.column == column && entry.floor == floor)
        {
            entry.module = module;
            Rebuild();
            return;
        }
    overrides.push_back({face, column, floor, module});
    Rebuild();
}

bool BuildingAssembly::ClearBayOverride(int face, int column, int floor)
{
    const auto before = overrides.size();
    overrides.erase(std::remove_if(overrides.begin(), overrides.end(), [&](const auto& entry) {
        return entry.face == face && entry.column == column && entry.floor == floor;
    }), overrides.end());
    if (overrides.size() == before) return false;
    Rebuild();
    return true;
}

bool BuildingAssembly::HasBayOverlay(int face, int column, int floor, const std::string& name) const
{
    return std::any_of(bayOverlays.begin(), bayOverlays.end(), [&](const auto& entry) {
        return entry.face == face && entry.column == column && entry.floor == floor && entry.name == name;
    });
}

bool BuildingAssembly::SetBayOverlay(int face, int column, int floor, const std::string& name, bool on)
{
    if (HasBayOverlay(face, column, floor, name) == on) return false;
    if (on) bayOverlays.push_back({face, column, floor, name});
    else
        bayOverlays.erase(std::remove_if(bayOverlays.begin(), bayOverlays.end(), [&](const auto& entry) {
            return entry.face == face && entry.column == column && entry.floor == floor && entry.name == name;
        }), bayOverlays.end());
    Rebuild();
    return true;
}

void BuildingAssembly::SetEntranceColumn(int column)
{
    column = std::max(-1, column);
    if (entranceColumn == column) return;
    entranceColumn = column;
    Rebuild();
}

uint64_t BuildingAssembly::Signature(IGraphicsProvider* provider, bool shared) const
{
    uint64_t hash = 1469598103934665603ull;
    MixValue(hash, provider);
    MixValue(hash, shared);
    MixValue(hash, Kit().get());   // a reloaded kit is a new definition
    MixText(hash, kitAsset);
    MixValue(hash, width);
    MixValue(hash, depth);
    MixValue(hash, floors);
    MixValue(hash, seed);
    MixText(hash, groundRole);
    MixValue(hash, podiumFloors);
    MixValue(hash, setback);
    MixText(hash, extra);
    MixValue(hash, entranceColumn);
    MixValue(hash, sideWindows);
    MixValue(hash, backDoors);
    MixValue(hash, ruin);
    MixValue(hash, disarray);
    MixValue(hash, interior);
    MixText(hash, groundFloorKit);
    MixText(hash, floorKit);
    MixValue(hash, BuiltInterior());
    if (BuiltInterior() == InteriorModular)
        if (const auto kit = Kit())
        {
            // A reloaded floor kit is a new definition.
            MixValue(hash, LoadBuildingFloorKit(groundFloorKit.empty() ? kit->groundFloorKit : groundFloorKit).get());
            MixValue(hash, LoadBuildingFloorKit(floorKit.empty() ? kit->upperFloorKit : floorKit).get());
        }
    MixValue(hash, doorOpenShare);
    MixValue(hash, ruinDoorOpenShare);
    MixValue(hash, shadowProxy);
    MixValue(hash, occluder);
    for (const auto& [role, option] : choices)
    {
        MixText(hash, role);
        MixValue(hash, option);
    }
    for (const auto& entry : overrides)
    {
        MixValue(hash, entry.face);
        MixValue(hash, entry.column);
        MixValue(hash, entry.floor);
        MixText(hash, entry.module);
    }
    for (const auto& breach : breaches)
    {
        MixValue(hash, breach.face);
        MixValue(hash, breach.column);
        MixValue(hash, breach.floor);
        MixValue(hash, breach.columns);
        MixValue(hash, breach.floors);
        MixValue(hash, breach.depth);
    }
    for (const auto& entry : bayOverlays)
    {
        MixValue(hash, entry.face);
        MixValue(hash, entry.column);
        MixValue(hash, entry.floor);
        MixText(hash, entry.name);
    }
    for (const auto& entry : roomTypes)
    {
        MixValue(hash, entry.floor);
        MixValue(hash, entry.room);
        MixText(hash, entry.type);
    }
    for (const auto& entry : pieceEdits)
    {
        MixValue(hash, entry.floor);
        MixValue(hash, entry.room);
        MixValue(hash, entry.piece);
        MixValue(hash, entry.remove);
        MixText(hash, entry.prop);
        MixValue(hash, entry.moved);
        MixValue(hash, entry.at);
        MixValue(hash, entry.yaw);
    }
    for (const auto& entry : addedProps)
    {
        MixValue(hash, entry.floor);
        MixText(hash, entry.prop);
        MixValue(hash, entry.at);
        MixValue(hash, entry.yaw);
    }
    for (const auto& tier : tiers)
    {
        MixValue(hash, tier.fromFloor);
        MixValue(hash, tier.outline.size());
        for (const auto& point : tier.outline) MixValue(hash, point);
        MixValue(hash, tier.edges.size());
        for (int kind : tier.edges) MixValue(hash, kind);
        MixValue(hash, tier.courts.size());
        for (const auto& court : tier.courts)
        {
            MixValue(hash, court.size());
            for (const auto& point : court) MixValue(hash, point);
        }
    }
    if (shared && Owner)
    {
        // Shared draws hold world-space placements: moving the building rebuilds them.
        const glm::mat4 world = Owner->transform.GetWorldMatrix();
        Mix(hash, &world, sizeof(world));
        MixValue(hash, Owner->layer);
    }
    return hash;
}

uint64_t BuildingAssembly::StreamSignature() const
{
    uint64_t hash = 1469598103934665603ull;
    MixValue(hash, FurnishingsBuilt());
    MixValue(hash, m_furnishedFloors);
    MixValue(hash, m_colliderFloors);
    MixValue(hash, InteriorDoorObjects());
    MixValue(hash, KitDoorObjects());
    MixValue(hash, colliders);
    return hash | 1;   // never 0 (0: not built)
}

uint64_t BuildingAssembly::FurnishSignature() const
{
    uint64_t hash = 1469598103934665603ull;
    MixValue(hash, FurnishingsBuilt());
    MixValue(hash, m_furnishedFloors);
    return hash | 1;   // never 0 (0: not built)
}

uint64_t BuildingAssembly::DoorSignature() const
{
    uint64_t hash = 1469598103934665603ull;
    MixValue(hash, LeavesDrawn());
    for (const auto& state : doorStates)
    {
        MixText(hash, state.door);
        MixValue(hash, state.open);
    }
    return hash | 1;   // never 0 (0: not built)
}

bool BuildingAssembly::LeavesDrawn() const
{
    return Owner && Owner->GetScene() && Owner->GetScene()->HasStarted();
}

void BuildingAssembly::Rebuild()
{
    m_built = 0;
    m_boundsRadius = -1.f;
    MarkConfigurationDirty();
    if (Owner && Owner->GetScene()) DeferGraphicsPreparation(Owner->GetScene()->GetGraphicsProvider());
}

void BuildingAssembly::SetFarDrawn(bool isFar)
{
    if (isFar == m_farDrawn) return;
    m_farDrawn = isFar;
    if (isFar)
    {
        m_interiorOpen = false; m_collidersOpen = false; m_doorsOpen = false;
        m_furnishedFloors = m_colliderFloors = AllFloors();
    }
    m_built = 0;   // built again (or cleared) at the next preparation
    MarkConfigurationDirty();
    if (Owner && Owner->GetScene()) DeferGraphicsPreparation(Owner->GetScene()->GetGraphicsProvider());
}

void BuildingAssembly::RebuildStream()
{
    m_streamBuilt = 0;
    MarkConfigurationDirty();
    if (Owner && Owner->GetScene()) DeferGraphicsPreparation(Owner->GetScene()->GetGraphicsProvider());
}

void BuildingAssembly::ClearStream()
{
    RemoveColliders();
    ClearDoors();
    m_doorSpots.clear();
    m_streamDraws.Clear(Owner);
    m_doorDraws.Clear(Owner);
    m_doorsBuilt = 0;
    m_furnishBuilt = 0;
}

void BuildingAssembly::Clear()
{
    ClearStream();
    if (m_shadowProxy && Owner && Owner->GetScene())
        if (auto* object = Owner->GetScene()->FindObjectById(m_shadowProxy)) Owner->GetScene()->RemoveObject(object);
    m_shadowProxy = 0;
    m_draws.Clear(Owner);
    m_statistics = {};
    std::vector<BuildingModulePlacement>().swap(m_placements);
    m_placementsKey = 0;
    std::vector<DrawPart>().swap(m_shellParts);
    m_shellPartsKey = 0;
}

void BuildingAssembly::OnAfterDeserialize(IGraphicsProvider* provider)
{
    if (provider && !DeferGraphicsPreparation(provider)) PrepareGraphicsResources(provider);
}

void BuildingAssembly::Enabled()
{
    Rebuild();
}

void BuildingAssembly::Disabled()
{
    Clear();
    m_built = 0;
}

void BuildingAssembly::OnDestroy()
{
    Clear();
}

void BuildingAssembly::PrepareGraphicsResources(IGraphicsProvider* provider)
{
    if (!provider || !Owner || !Owner->GetScene()) return;
    if (!Owner->IsEnabledInHierarchy())
    {
        Clear();
        m_built = 0;
        return;
    }
    auto* scene = Owner->GetScene();
    if (m_farDrawn)
    {
        // Its far mesh draws it: nothing of its own.
        if (m_built != FarBuilt) { Clear(); m_built = FarBuilt; m_streamBuilt = 0; }
        return;
    }
    const bool shared = SharedPrefabParts::Enabled() && scene->HasStarted();
    const uint64_t signature = Signature(provider, shared);
    const uint64_t streamSignature = StreamSignature();
    const uint64_t doorSignature = DoorSignature();
    const bool shell = signature != m_built || m_draws.Missing(*Owner);
    if (!shell && streamSignature == m_streamBuilt && !m_streamDraws.Missing(*Owner))
    {
        if (doorSignature == m_doorsBuilt && !m_doorDraws.Missing(*Owner)) return;
        // Only door states changed: the leaves are drawn anew, the door objects stay.
        try { BuildDoorLeaves(provider, shared); }
        catch (const std::exception& failure)
        {
            m_doorDraws.Clear(Owner);
            std::fprintf(stderr, "[Buildings] %s doors: %s\n", Owner->name.c_str(), failure.what());
        }
        m_doorsBuilt = doorSignature;
        return;
    }
    // Running, a building's placements are assembled on a job before it builds.
    if (scene->HasStarted() && !PlacementsReady()) return;
    const uint64_t furnishSignature = FurnishSignature();
    if (!shell && LeavesDrawn() && furnishSignature == m_furnishBuilt && !m_streamDraws.Missing(*Owner) &&
        !m_doorDraws.Missing(*Owner))
    {
        // The furnishings stay (the building draws every door leaf): only the objects change.
        try
        {
            BuildStreamObjects(provider);
            if (doorSignature != m_doorsBuilt) BuildDoorLeaves(provider, shared);
        }
        catch (const std::exception& failure)
        {
            std::fprintf(stderr, "[Buildings] %s: %s\n", Owner->name.c_str(), failure.what());
        }
        m_streamBuilt = streamSignature;
        m_doorsBuilt = doorSignature;
        return;
    }
    // Only the streamed part changed (the camera came near or left): the shell stays.
    try
    {
        Build(provider, shared, shell);
        m_built = signature;
        m_streamBuilt = streamSignature;
        m_furnishBuilt = furnishSignature;
        m_doorsBuilt = doorSignature;
    }
    catch (const std::exception& failure)
    {
        Clear();
        m_error = failure.what();
        m_built = signature;   // not again until something changes
        m_streamBuilt = streamSignature;
        m_furnishBuilt = furnishSignature;
        m_doorsBuilt = doorSignature;
        std::fprintf(stderr, "[Buildings] %s: %s\n", Owner->name.c_str(), m_error.c_str());
    }
}

std::vector<BuildingAssembly::DrawPart> BuildingAssembly::ShellParts(const BuildingKitDefinition& kitDefinition,
    const std::vector<BuildingModulePlacement>& placements, bool clearGlass, int floorsPerBlock,
    const BuildingFloorKitDefinition* groundKit, const BuildingFloorKitDefinition* upperKit)
{
    // Reads nothing of the component: it runs on the placements' job.
    const BuildingKitDefinition* const kit = &kitDefinition;
    // The parts' transforms (by mesh, surface and block; the faces over them by mesh, material
    // and block), kept as long as any part refers to them.
    struct Holder
    {
        std::map<std::tuple<std::string, int, int>, std::vector<glm::mat4>> byMesh;
        std::map<std::tuple<std::string, std::string, int>, std::pair<float, std::vector<glm::mat4>>> over;
    };
    const auto holder = std::make_shared<Holder>();
    const auto Share = [&](const std::vector<glm::mat4>& transforms) {
        return std::shared_ptr<const std::vector<glm::mat4>>(holder, &transforms);
    };
    std::vector<DrawPart> parts;
    // Meshes placed only inside the shell (floors, cores, floor-kit rooms and props) cast no
    // sun shadows: the walls round them already do, and shadow passes have no occlusion culling.
    // Each placement's mesh numbered once (one hash): the paths share long prefixes, and
    // ordered maps keyed by them were ~30 string compares a placement (2026-12-07).
    struct MeshGroup { const std::string* mesh; bool inside = true, furnishing = true; size_t count = 0; };
    std::unordered_map<std::string_view, uint32_t> meshIds;
    std::vector<MeshGroup> groups;
    std::vector<uint32_t> groupOf(placements.size(), 0);
    // The interior's surfaces (the floor kits' "surfaces"): the material a structure piece draws
    // on in place of the kit's (the slab of a storey's floor, its partitions, wall linings and
    // door frames, its flight of the core), and a face drawn over it near the camera on a
    // material of its own: the ceiling of the storey below under a slab or the roof (the floor
    // kit's ceiling mesh, at the slab's placements), the inside of a bay module (the kit's
    // innerParts) on its storey's wall material. 0: the kit's material, nothing over it.
    struct Surface
    {
        const std::string* material = nullptr;
        const std::string* overMesh = nullptr;       // null with `inner`: the mesh's inner part
        const std::string* overMaterial = nullptr;
        float overDistance = 0.f;
        bool inner = false;
        bool operator==(const Surface& other) const
        {
            // By their text: the ground and upper floor kits may name the same material.
            const auto same = [](const std::string* a, const std::string* b) { return a == b || (a && b && *a == *b); };
            return same(material, other.material) && same(overMesh, other.overMesh) &&
                same(overMaterial, other.overMaterial) && overDistance == other.overDistance && inner == other.inner;
        }
    };
    std::vector<Surface> surfaces{Surface{}};
    std::vector<uint8_t> surfaceOf(placements.size(), 0);
    const bool surfaced = groundKit || upperKit;
    const auto floorKitOf = [&](int floor) { return floor == 0 ? groundKit : upperKit; };
    // The storey a height in the building's frame is on (the ground floor 0).
    const auto storeyOf = [&](float y) {
        return y < kit->ground - .1f ? 0 : 1 + static_cast<int>(std::floor((y + .1f - kit->ground) /
            std::max(kit->floor, .5f)));
    };
    const auto named = [](const std::string& text) { return text.empty() ? nullptr : &text; };
    const auto surfaceFor = [&](const BuildingModulePlacement& placement) -> uint8_t {
        const auto& role = placement.role;
        if (role == "basement.window") return 0;
        Surface surface;
        const bool slab = role == "interior.floor", roof = role == "prop.roof_tri";
        if (slab || roof)
        {
            // A slab is the floor of the storey its top is on and carries the ceiling of the
            // storey its underside is over (by their heights: slabs carry no floor number). Not
            // under a tier's first floor, a thin finish laid on the roof below it, nor under
            // the ground floor's.
            if (!placement.hasMatrix) return 0;
            const float bottom = placement.matrix[3].y, thickness = placement.matrix[1].y;
            const auto* own = slab ? floorKitOf(storeyOf(bottom + thickness)) : nullptr;
            if (own) surface.material = named(own->surfaces.floor);
            const auto* below = thickness >= .1f && bottom > .5f ? floorKitOf(storeyOf(bottom - .5f)) : nullptr;
            if (below && !below->ceilingMesh.empty() && !below->surfaces.ceiling.empty())
            {
                surface.overMesh = &below->ceilingMesh;
                surface.overMaterial = &below->surfaces.ceiling;
                surface.overDistance = below->surfaceDistance;
            }
        }
        else if (role.rfind("core.", 0) == 0)
        {
            if (const auto* own = floorKitOf(storeyOf(placement.position.y + .3f))) surface.material = named(own->surfaces.core);
        }
        else if (const auto* own = placement.floor < 0 ? nullptr : floorKitOf(placement.floor); !own) return 0;
        else if (role == "interior.partition" || role == "interior.lining") surface.material = named(own->surfaces.wall);
        else if (role == "interior.door") surface.material = named(own->surfaces.trim);
        else if (role == "interior.landing") surface.material = named(own->surfaces.floor);
        else if (role == "interior.ramp" || role == "interior.sag")
        {
            // A fallen slab lies on the storey under the one whose floor it was.
            if (const auto* above = floorKitOf(placement.floor + 1)) surface.material = named(above->surfaces.floor);
        }
        else if (placement.face >= 0 && !placement.overlay && !own->surfaces.wall.empty() &&
            kit->innerParts.count(placement.mesh))
        {
            surface.inner = true;
            surface.overMaterial = &own->surfaces.wall;
            surface.overDistance = own->surfaceDistance;
        }
        if (surface == Surface{}) return 0;
        for (size_t k = 1; k < surfaces.size(); ++k)
            if (surfaces[k] == surface) return uint8_t(k);
        if (surfaces.size() >= 255) return 0;
        surfaces.push_back(surface);
        return uint8_t(surfaces.size() - 1);
    };
    for (size_t i = 0; i < placements.size(); ++i)
    {
        const auto& placement = placements[i];
        if (IsFurnishing(placement)) continue;   // drawn with the streamed parts
        if (surfaced) surfaceOf[i] = surfaceFor(placement);
        const bool interiorPiece = placement.role.rfind("interior.", 0) == 0 || placement.role.rfind("core.", 0) == 0;
        // Furnishings (props, debris, door leaves) cast no sun shadows; the structure inside
        // (floors, partitions, landings, the stair core) does, so sun through a window lands
        // on the floor of that room only.
        const bool furnishingPiece = placement.role.rfind("interior.prop.", 0) == 0 ||
            placement.role.rfind("interior.debris.", 0) == 0 || placement.role.rfind("interior.door", 0) == 0;
        const auto [id, added] = meshIds.try_emplace(std::string_view(placement.mesh), uint32_t(groups.size()));
        if (added) groups.push_back({&placement.mesh});
        auto& group = groups[id->second];
        group.inside = group.inside && interiorPiece;
        group.furnishing = group.furnishing && furnishingPiece;
        ++group.count;
        groupOf[i] = id->second;
    }
    std::map<std::string, bool> furnishing;
    for (const auto& group : groups) furnishing.emplace(*group.mesh, group.furnishing);
    // Placements of each mesh, in the building's frame. An interior mesh's placements are split
    // by floor: each floor is its own placement block, which the renderer culls as a whole (out
    // of view, past the distance, behind another building's occluder) before testing any of its
    // placements. -1: the shell's pieces, one block for the building.
    constexpr size_t SplitFrom = 8;   // fewer placements: one block (a block costs a test a frame)
    // A block holds floorsPerBlock floors: a tower's ~4,500 parts (one block a floor) made its
    // build, when it came near, 10-40 ms of the scene thread (2026-12-08).
    const int perBlock = std::max(1, floorsPerBlock);
    const auto floorOf = [&](float y) {
        return y < kit->ground - .1f ? 0 : 1 + static_cast<int>(std::floor((y + .1f - kit->ground) /
            std::max(kit->floor, .5f)));
    };
    auto& byMesh = holder->byMesh;
    std::unordered_map<uint64_t, std::vector<glm::mat4>> blocks;   // (mesh number, surface, block)
    for (size_t i = 0; i < placements.size(); ++i)
    {
        const auto& placement = placements[i];
        if (IsFurnishing(placement)) continue;   // drawn with the streamed parts
        const auto& group = groups[groupOf[i]];
        const bool split = group.inside && group.count >= SplitFrom;
        // Basement windows (below the ground floor, nothing behind them): their own block, so
        // their glass keeps the kit's fake rooms when the floors above show real ones.
        const int block = placement.role == "basement.window" ? -2 : split ? floorOf(placement.position.y) / perBlock : -1;
        blocks[uint64_t(groupOf[i]) << 40 | uint64_t(surfaceOf[i]) << 32 | uint32_t(block)].push_back(placement.Matrix());
    }
    // In the order the parts have always come in (by mesh path, then surface and block).
    for (auto& [key, transforms] : blocks)
        byMesh[{*groups[size_t(key >> 40)].mesh, int(uint8_t(key >> 32)), int(int32_t(uint32_t(key)))}] = std::move(transforms);
    // Each mesh's draws: its distance levels on the kit material, its glass on the glass material.
    const glm::vec2 distances(kit->lodDistances.size() > 0 ? kit->lodDistances[0] : 35.f,
        kit->lodDistances.size() > 1 ? kit->lodDistances[1] : 1.e20f);
    // A mesh's distance levels (kit lods) on a material.
    const auto addLevels = [&](const std::string& mesh, const std::string& material,
                               const std::vector<glm::mat4>& transforms, bool shadows) {
        std::vector<std::string> chain{mesh};
        if (const auto found = kit->lods.find(mesh); found != kit->lods.end())
            chain.insert(chain.end(), found->second.begin(), found->second.end());
        if (chain.size() > 3) chain.resize(3);
        const int bands = static_cast<int>(chain.size());
        for (int band = 0; band < bands; ++band)
        {
            if (chain[size_t(band)].empty()) continue;   // hidden at this distance
            // A far card draws on its own material (kit lodMaterials).
            const auto own = kit->lodMaterials.find(chain[size_t(band)]);
            parts.push_back({chain[size_t(band)], own != kit->lodMaterials.end() ? own->second : material,
                bands > 1 ? band : -1, bands, distances, Share(transforms), shadows});
        }
    };
    for (const auto& [key, transforms] : byMesh)
    {
        const std::string& mesh = std::get<0>(key);
        const Surface& surface = surfaces[size_t(std::get<1>(key))];
        const int block = std::get<2>(key);
        const bool trimOnly = kit->trimOnly.count(mesh) && !kit->trimMaterial.empty();
        const bool shadows = !furnishing[mesh];
        // The base course on its own material (kit "plinth").
        const bool plinth = mesh == kit->plinth.mesh && !kit->plinth.material.empty();
        addLevels(mesh, surface.material ? *surface.material : plinth ? kit->plinth.material
            : trimOnly ? kit->trimMaterial : kit->material, transforms, shadows);
        // The face over it (a ceiling, a wall's inside): near the camera only, no shadows of
        // its own (the piece behind it casts them).
        if (surface.overMaterial)
        {
            const std::string* over = surface.overMesh;
            if (surface.inner)
            {
                const auto inner = kit->innerParts.find(mesh);
                over = inner != kit->innerParts.end() ? &inner->second : nullptr;
            }
            // Meshes with the same face over them (a window in three sash styles) share its part.
            if (over)
            {
                auto& [distance, all] = holder->over[{*over, *surface.overMaterial, block}];
                distance = std::max(distance, surface.overDistance);
                all.insert(all.end(), transforms.begin(), transforms.end());
            }
        }
        if (const auto trim = kit->trimParts.find(mesh); trim != kit->trimParts.end())
            addLevels(trim->second, kit->trimMaterial.empty() ? kit->material : kit->trimMaterial, transforms,
                shadows);
        // With an interior the glass is clear (the real floors show), else its fake rooms.
        const std::string& glassMaterial = block != -2 && clearGlass &&
            !kit->clearGlassMaterial.empty() ? kit->clearGlassMaterial : kit->glassMaterial;
        // A broken wall stub's inside face on its own material (kit "ruin").
        if (const auto inner = kit->ruin.inner.find(mesh); inner != kit->ruin.inner.end())
            addLevels(inner->second, kit->ruin.innerMaterial.empty() ? kit->material : kit->ruin.innerMaterial,
                transforms, shadows);
        if (const auto glass = kit->glassParts.find(mesh); glass != kit->glassParts.end())
            parts.push_back({glass->second, glassMaterial.empty() ? kit->material : glassMaterial, -1, 1,
                distances, Share(transforms), shadows});
    }
    for (const auto& [key, over] : holder->over)
        parts.push_back({std::get<0>(key), std::get<1>(key), 0, 2, glm::vec2(over.first, 1.e20f), Share(over.second),
            false});
    return parts;
}

std::vector<BuildingAssembly::DrawPart> BuildingAssembly::DrawParts(const BuildingKitDefinition& kitDefinition,
    const std::vector<BuildingModulePlacement>& placements, bool shell, bool furnished, bool leafObjects,
    bool kitDoorObjects, const std::vector<DrawPart>* listedShell) const
{
    const BuildingKitDefinition* const kit = &kitDefinition;
    const auto spec = Spec();
    // The parts' transforms, kept as long as any part refers to them.
    struct Holder
    {
        std::map<std::string, std::vector<glm::mat4>> streamByMesh;
        std::map<std::pair<const BuildingFloorKitDefinition::Part*, int>, std::vector<glm::mat4>> byPart;
        std::map<std::pair<std::string, std::string>, std::vector<glm::mat4>> byDoorPart;
        std::map<std::pair<const BuildingFloorKitDefinition::Part*, int>, std::vector<glm::mat4>> byLeafPart;
    };
    const auto holder = std::make_shared<Holder>();
    const auto Share = [&](const std::vector<glm::mat4>& transforms) {
        return std::shared_ptr<const std::vector<glm::mat4>>(holder, &transforms);
    };
    std::vector<DrawPart> parts;
    // Modular: the floor kits' props drawn as their own parts (mesh, material, levels, glass) and
    // their door leaves (objects near the camera, else drawn here at their state).
    std::shared_ptr<const BuildingFloorKitDefinition> floorKits[2];
    if (spec.interior == InteriorModular)
    {
        floorKits[0] = BuildingGroundFloorKit(*kit, spec);
        floorKits[1] = BuildingUpperFloorKit(*kit, spec);
    }
    const auto floorKitOf = [&](int floor, int which) {
        return floorKits[(floor == 0) == (which == 0) ? 0 : 1].get();
    };
    const auto findProp = [&](const std::string& name, int floor) -> const BuildingFloorKitDefinition::Prop* {
        for (int which = 0; which < 2; ++which)
            if (const auto* furnishing = floorKitOf(floor, which))
                if (const auto* prop = furnishing->FindProp(name)) return prop;
        return nullptr;
    };
    struct Own { const BuildingFloorKitDefinition::Part* part; glm::mat4 matrix; float y; };
    std::vector<Own> own, ownDoors;   // ownDoors: interior door leaves
    std::vector<bool> drawnOwn(placements.size(), false);
    // Furniture the floor kits do not have: drawn as the placement's own mesh, with the
    // streamed draws (it comes and goes with the furnishings).
    auto& streamByMesh = holder->streamByMesh;
    std::unordered_map<std::string_view, const BuildingFloorKitDefinition::Prop*> propsByRole[2];
    for (size_t i = 0; i < placements.size(); ++i)
    {
        const auto& placement = placements[i];
        const auto& role = placement.role;
        if (role.rfind("interior.prop.", 0) == 0 || role.rfind("interior.debris.", 0) == 0)
        {
            // Furniture and debris only within the interior distance; the rooms stay.
            drawnOwn[i] = true;
            if (!furnished) continue;
            // One lookup per prop name and floor kit (a building repeats a few dozen props).
            auto& known = propsByRole[floorKitOf(placement.floor, 0) == floorKits[0].get() ? 0 : 1];
            const auto [cached, first] = known.try_emplace(std::string_view(role), nullptr);
            if (first) cached->second = findProp(role.substr(role.find('.', 9) + 1), placement.floor);
            const auto* prop = cached->second;
            if (!prop || prop->parts.empty())
            {
                if (!placement.mesh.empty()) streamByMesh[placement.mesh].push_back(placement.Matrix());
                continue;
            }
            const glm::mat4 matrix = placement.Matrix();
            for (const auto& part : prop->parts)
                own.push_back({&part, glm::rotate(glm::translate(matrix, part.offset), part.yaw, {0.f, 1.f, 0.f}),
                    placement.position.y});
        }
        else if (role == "interior.door" && !placement.noLeaf && !leafObjects)
        {
            const auto* furnishing = floorKitOf(placement.floor, 0);
            if (!furnishing || furnishing->doorLeaf.parts.empty()) continue;
            const auto& leaf = furnishing->doorLeaf;
            const float open = DoorOpen(BuildingInteriorDoorKey(placement.floor, placement.column, placement.piece));
            const glm::mat4 matrix = glm::rotate(glm::translate(placement.Matrix(), leaf.hinge),
                glm::radians(leaf.swing * open), {0.f, 1.f, 0.f});
            for (const auto& part : leaf.parts) ownDoors.push_back({&part, matrix, placement.position.y});
        }
    }

    constexpr size_t SplitFrom = 8;   // fewer placements: one block (a block costs a test a frame)
    const int perBlock = std::max(1, floorsPerBlock);
    const auto floorOf = [&](float y) {
        return y < kit->ground - .1f ? 0 : 1 + static_cast<int>(std::floor((y + .1f - kit->ground) /
            std::max(kit->floor, .5f)));
    };
    // The floor kits' own parts, by part (its mesh and material), split by floor like the rest.
    std::map<const BuildingFloorKitDefinition::Part*, size_t> ownCounts;
    for (const auto& entry : own) ++ownCounts[entry.part];
    auto& byPart = holder->byPart;
    for (const auto& entry : own)
        byPart[{entry.part, ownCounts[entry.part] >= SplitFrom ? floorOf(entry.y) / perBlock : -1}].push_back(entry.matrix);
    std::map<const BuildingFloorKitDefinition::Part*, size_t> leafCounts;
    for (const auto& entry : ownDoors) ++leafCounts[entry.part];
    auto& byLeafPart = holder->byLeafPart;
    for (const auto& entry : ownDoors)
        byLeafPart[{entry.part, leafCounts[entry.part] >= SplitFrom ? floorOf(entry.y) / perBlock : -1}].push_back(entry.matrix);

    // Each mesh's draws: its distance levels on the kit material, its glass on the glass material.
    const glm::vec2 distances(kit->lodDistances.size() > 0 ? kit->lodDistances[0] : 35.f,
        kit->lodDistances.size() > 1 ? kit->lodDistances[1] : 1.e20f);
    // A mesh's distance levels (kit lods) on a material.
    const auto addLevels = [&](const std::string& mesh, const std::string& material,
                               const std::vector<glm::mat4>& transforms, bool shadows) {
        std::vector<std::string> chain{mesh};
        if (const auto found = kit->lods.find(mesh); found != kit->lods.end())
            chain.insert(chain.end(), found->second.begin(), found->second.end());
        if (chain.size() > 3) chain.resize(3);
        const int bands = static_cast<int>(chain.size());
        for (int band = 0; band < bands; ++band)
        {
            if (chain[size_t(band)].empty()) continue;   // hidden at this distance
            parts.push_back({chain[size_t(band)], material, bands > 1 ? band : -1, bands, distances, Share(transforms),
                shadows});
        }
    };
    // The shell's parts first: made with the placements on their job (m_shellParts), or here.
    if (shell)
        parts = listedShell ? *listedShell : ShellParts(*kit, placements, BuiltInterior() != InteriorNone, floorsPerBlock,
            floorKits[0].get(), floorKits[1].get());
    // From here on the streamed draws (StreamSignature): furnishings and drawn door leaves.
    const size_t shellParts = parts.size();
    for (const auto& [mesh, transforms] : streamByMesh) addLevels(mesh, kit->material, transforms, false);
    // Floor kit parts: inside the shell (no sun shadows), their own levels and distances.
    // Interior door leaves the same way, as door parts.
    const auto addFloorKitParts = [&](const auto& byFloorKitPart, bool door) {
        for (const auto& [key, transforms] : byFloorKitPart)
        {
            const auto& part = *key.first;
            const auto chain = [&](const std::string& mesh, const std::vector<std::string>& lods,
                                   const std::string& material) {
                std::vector<std::string> levels{mesh};
                levels.insert(levels.end(), lods.begin(), lods.end());
                if (levels.size() > 3) levels.resize(3);
                const int bands = static_cast<int>(levels.size());
                for (int band = 0; band < bands; ++band)
                    if (!levels[size_t(band)].empty())
                    {
                        // Door leaves cast sun shadows (as their objects did): a leaf by
                        // a window shades the floor behind it.
                        parts.push_back({levels[size_t(band)], material.empty() ? kit->material : material,
                            bands > 1 ? band : -1, bands, part.lodDistances, Share(transforms), door});
                        parts.back().door = door;
                    }
            };
            chain(part.mesh, part.lods, part.material);
            if (!part.glassMesh.empty()) chain(part.glassMesh, part.glassLods, part.glassMaterial);
        }
    };
    addFloorKitParts(byPart, false);
    addFloorKitParts(byLeafPart, true);
    // The kit's doors where they are not objects (KitDoorObjects): drawn with the modules, posed
    // as Door poses an object at their state, on their prefab's materials (glass that shows fake
    // rooms clear with a real interior, as SpawnDoors does). They close the building's openings,
    // so they cast sun shadows.
    auto& byDoorPart = holder->byDoorPart;
    if (!kitDoorObjects)
        for (const auto& spot : KitDoorSpots(*kit, placements))
        {
            if (!spot.parts) continue;
            const float amount = std::clamp(spot.open, 0.f, 1.f);
            glm::vec3 position = spot.position, rotation = spot.rotation, scale = spot.scale;
            if (spot.lift > 0.f)
            {
                const float rolled = amount * .95f;   // Door::Apply: rolled up into its head
                position.y += spot.lift * rolled * spot.scale.y;
                scale.y = spot.scale.y * (1.f - rolled);
            }
            else
                rotation.y += glm::radians(spot.swing * amount);
            Transform pose;   // the door object's local transform under the building
            pose.position = glm::dvec3(position);
            pose.rotation = rotation;
            pose.scale = scale;
            const glm::mat4 posed = pose.GetLocalMatrix();
            for (const auto& part : *spot.parts)
            {
                const bool clear = BuiltInterior() != InteriorNone && !kit->clearGlassMaterial.empty() &&
                    MaterialShowsRooms(part.material);
                byDoorPart[{part.mesh, clear ? kit->clearGlassMaterial : part.material}].push_back(posed * part.local);
            }
        }
    for (const auto& [key, transforms] : byDoorPart)
    {
        parts.push_back({key.first, key.second, -1, 1, distances, Share(transforms), true});
        parts.back().door = true;
    }
    for (size_t i = shellParts; i < parts.size(); ++i) parts[i].stream = true;
    return parts;
}

void BuildingAssembly::Build(IGraphicsProvider* provider, bool shared, bool shell)
{
    std::string error;
    const auto kit = LoadBuildingKit(kitAsset, &error);
    if (!kit)
    {
        m_error = error.empty() ? "no kit" : error;
        return;
    }
    m_error.clear();
    const auto spec = Spec();
    std::vector<BuildingModulePlacement> unfurnished;
    const auto& placements = BuiltPlacements(unfurnished);
    if (shell)
    {
        m_statistics.placements = placements.size();
        m_statistics.shared = shared;
    }
    std::shared_ptr<const BuildingFloorKitDefinition> floorKits[2];
    if (spec.interior == InteriorModular)
    {
        floorKits[0] = BuildingGroundFloorKit(*kit, spec);
        floorKits[1] = BuildingUpperFloorKit(*kit, spec);
    }
    // Running, the building draws every door leaf (LeavesDrawn); in the editor the doors are
    // objects drawing themselves.
    const bool leavesDrawn = LeavesDrawn();
    // The shell's parts as listed with the placements (or listed now, and kept for the next
    // whole build: meshes arriving, a setting changed).
    if (shell && (m_shellPartsKey == 0 || m_shellPartsKey != ShellPartsKey(m_placementsKey)))
    {
        m_shellParts = ShellParts(*kit, AllPlacements(), BuiltInterior() != InteriorNone, floorsPerBlock,
            floorKits[0].get(), floorKits[1].get());
        m_shellPartsKey = ShellPartsKey(m_placementsKey);
    }
    const auto parts = DrawParts(*kit, placements, shell, FurnishingsBuilt(),
        !leavesDrawn && InteriorDoorObjects(), !leavesDrawn && KitDoorObjects(), shell ? &m_shellParts : nullptr);
    if (shell) m_statistics.parts = parts.size();

    std::vector<InstancedPartDraws::Part> draws[3];
    for (const auto& part : parts)
    {
        InstancedPartDraws::Part draw{part.mesh, part.material, part.band, part.bands, part.distances, part.transforms.get()};
        draw.debugCategory = 1;   // SceneRenderMode::Buildings: the building's own parts
        draw.castShadows = part.castShadows;
        // Furnishings past the interior distance (and its closing margin) are not drawn, each
        // piece on its own (on the GPU): the same distance rule per piece, across a wide floor.
        if (part.stream && !part.door && interiorDistance > 0.f) draw.cullDistance = interiorDistance * 1.1f;
        draws[part.door ? 2 : part.stream ? 1 : 0].push_back(std::move(draw));
    }
    // Running, meshes not loaded yet load on a worker and their parts come in a
    // later build (BuildArrivedMeshes) instead of stalling the frame.
    // ENGINE_ASYNC_PART_MESHES=0 loads them in place (A/B).
    static const bool asyncMeshes = [] { const char* v = std::getenv("ENGINE_ASYNC_PART_MESHES"); return !(v && v[0] == '0'); }();
    const bool waitForMeshes = !asyncMeshes || !Owner->GetScene()->HasStarted();
    if (shell) m_draws.Build(*Owner, provider, draws[0], shared, "BuildingAssembly", waitForMeshes);
    m_streamDraws.Build(*Owner, provider, draws[1], shared, "BuildingAssembly", waitForMeshes);
    m_doorDraws.Build(*Owner, provider, draws[2], shared, "BuildingAssembly", waitForMeshes);
    UpdateMeshesPending();
    // The shell drawn whole: its list goes (kept only for the build when its meshes arrive).
    if (shell && !m_draws.MeshesPending())
    {
        std::vector<DrawPart>().swap(m_shellParts);
        m_shellPartsKey = 0;
    }
    m_statistics.objects = m_draws.Count() + m_streamDraws.Count() + m_doorDraws.Count();
    BuildDoors(provider, *kit, placements, floorKits[0].get(), floorKits[1].get());
    if (shell && (shadowProxy || occluder)) BuildShadowProxy(provider, *kit);
    UpdateColliders(*kit, placements);
}

const std::vector<BuildingModulePlacement>& BuildingAssembly::BuiltPlacements(
    std::vector<BuildingModulePlacement>& storage)
{
    // Assemble(), from the kept placements.
    const auto& all = AllPlacements();
    const bool furnished = FurnishingsBuilt();
    // Running, a tall building is furnished only on the floors within the interior distance
    // (m_furnishedFloors); the rest keep their rooms, unfurnished.
    const bool someFloors = furnished && m_furnishedFloors != AllFloors();
    if (furnished && !someFloors) return all;
    storage.clear();
    storage.reserve(all.size());
    for (const auto& placement : all)
        if (!IsFurnishing(placement) || (someFloors && FloorIn(m_furnishedFloors, placement.floor)))
            storage.push_back(placement);
    return storage;
}

void BuildingAssembly::UpdateColliders(const BuildingKitDefinition& kit,
    const std::vector<BuildingModulePlacement>& placements)
{
    if (BuiltInterior() != InteriorNone && colliders && Owner->GetScene()->HasStarted() &&
        (m_collidersOpen || !(colliderDistance > 0.f)))
        BuildColliders(kit, placements);
    else RemoveColliders();   // a rebuild without them leaves none behind
}

void BuildingAssembly::BuildStreamObjects(IGraphicsProvider* provider)
{
    std::string error;
    const auto kit = LoadBuildingKit(kitAsset, &error);
    if (!kit) throw std::runtime_error(error.empty() ? "no kit" : error);
    const auto spec = Spec();
    std::vector<BuildingModulePlacement> unfurnished;
    const auto& placements = BuiltPlacements(unfurnished);
    std::shared_ptr<const BuildingFloorKitDefinition> floorKits[2];
    if (spec.interior == InteriorModular)
    {
        floorKits[0] = BuildingGroundFloorKit(*kit, spec);
        floorKits[1] = BuildingUpperFloorKit(*kit, spec);
    }
    BuildDoors(provider, *kit, placements, floorKits[0].get(), floorKits[1].get());
    UpdateColliders(*kit, placements);
}

void BuildingAssembly::BuildDoorLeaves(IGraphicsProvider* provider, bool shared)
{
    std::string error;
    const auto kit = LoadBuildingKit(kitAsset, &error);
    if (!kit) throw std::runtime_error(error.empty() ? "no kit" : error);
    const bool leavesDrawn = LeavesDrawn();
    // Assemble() from the kept placements: DrawParts with furnished=false leaves furnishings out.
    const auto parts = DrawParts(*kit, AllPlacements(), false, false,
        !leavesDrawn && InteriorDoorObjects(), !leavesDrawn && KitDoorObjects());
    std::vector<InstancedPartDraws::Part> draws;
    for (const auto& part : parts)
        if (part.door)
        {
            InstancedPartDraws::Part draw{part.mesh, part.material, part.band, part.bands, part.distances,
                part.transforms.get()};
            draw.castShadows = part.castShadows;
            draw.debugCategory = 1;
            draws.push_back(std::move(draw));
        }
    static const bool asyncMeshes = [] { const char* v = std::getenv("ENGINE_ASYNC_PART_MESHES"); return !(v && v[0] == '0'); }();
    m_doorDraws.Build(*Owner, provider, draws, shared, "BuildingAssembly", !asyncMeshes || !Owner->GetScene()->HasStarted());
    UpdateMeshesPending();
    m_statistics.objects = m_draws.Count() + m_streamDraws.Count() + m_doorDraws.Count();
}

void BuildingAssembly::UpdateMeshesPending()
{
    m_meshesPending = m_draws.MeshesPending() || m_streamDraws.MeshesPending() || m_doorDraws.MeshesPending();
}

void BuildingAssembly::BuildArrivedMeshes()
{
    if (!m_meshesPending) return;
    if ((m_draws.MeshesPending() && !m_draws.MeshesArrived()) ||
        (m_streamDraws.MeshesPending() && !m_streamDraws.MeshesArrived()) ||
        (m_doorDraws.MeshesPending() && !m_doorDraws.MeshesArrived()))
        return;
    m_meshesPending = false;
    // Only the draws that left parts out are built again.
    if (m_draws.MeshesPending()) m_built = 0;
    if (m_streamDraws.MeshesPending()) m_streamBuilt = m_furnishBuilt = 0;
    if (m_doorDraws.MeshesPending()) m_doorsBuilt = 0;
    MarkConfigurationDirty();
    if (Owner && Owner->GetScene()) DeferGraphicsPreparation(Owner->GetScene()->GetGraphicsProvider());
}

bool BuildingAssembly::UpdateBounds()
{
    // The building's bounding sphere (its frame): the outline (or rectangle) up to the top
    // floor and crown. Kept until a setting changes (Rebuild, Deserialize).
    if (m_boundsRadius >= 0.f) return true;
    const auto kit = Kit();
    if (!kit) return false;
    glm::vec2 low(0.f, -depth), high(width, 0.f);
    if (!tiers.empty())
    {
        low = glm::vec2(std::numeric_limits<float>::max());
        high = -low;
        for (const auto& tier : tiers)
            for (const auto& point : tier.outline) { low = glm::min(low, point); high = glm::max(high, point); }
    }
    const float top = kit->ground + float(std::max(0, floors - 1)) * kit->floor + kit->crown + 1.f;
    m_boundsCentre = {(low.x + high.x) * .5f, top * .5f, (low.y + high.y) * .5f};
    m_boundsRadius = glm::length(glm::vec3(high.x - low.x, top, high.y - low.y)) * .5f;
    m_footprintCentre = (low + high) * .5f;
    m_footprintRadius = glm::length(high - low) * .5f;
    m_groundHeight = kit->ground;
    m_floorHeight = kit->floor;
    m_resolvedInterior = BuiltInterior();
    return true;
}

namespace
{
// UpdateGroundStamps' state per scene: each stamping building's pad, and the cells to publish.
struct GroundStamp
{
    uint64_t signature = 0;
    uint64_t placement = 0;    // the building's and the manager's transform revisions, checked every frame
    uint32_t frame = 0;        // the last frame it was listed
    bool valid = false;        // the outline made a cut (otherwise remembered, not retried each frame)
    Engine::Components::TerrainManager* manager = nullptr;
    std::pair<int, int> cell{0, 0};
    Engine::Components::TerrainStampCut cut;
};
struct GroundStamps
{
    std::unordered_map<const BuildingAssembly*, GroundStamp> stamps;
    std::set<std::pair<Engine::Components::TerrainManager*, std::pair<int, int>>> dirty;
    uint32_t frame = 0;
    uint64_t revision = 0;     // the scene's BuildingAssembly list and the manager, at the last full pass
    size_t cursor = 0;         // where the next partial pass starts
};
std::unordered_map<const Engine::Scene::Scene*, GroundStamps>& GroundStampState()
{
    static std::unordered_map<const Engine::Scene::Scene*, GroundStamps> state;
    return state;
}
}

void BuildingAssembly::UpdateGroundStamps(Engine::Scene::Scene& scene)
{
    auto& state = GroundStampState()[&scene];
    const auto managers = scene.GetComponents<TerrainManager>();
    auto* manager = managers.empty() ? nullptr : managers.front();
    // A/B runs only: ENGINE_BUILDING_GROUND_STAMPS=0 lifts every pad (stampGround stays the setting).
    static const bool stampsOff = [] { const char* v = std::getenv("ENGINE_BUILDING_GROUND_STAMPS"); return v && v[0] == '0'; }();
    if (stampsOff) manager = nullptr;
    const uint32_t frame = ++state.frame;
    // Buildings added or removed (a cell streamed): every building, a moved one redone. Otherwise a
    // sixteenth of them each frame, rehashed in full (an inspector edit, a move, a toggle shows
    // within 16 frames), so a frame stays cheap with thousands of buildings loaded.
    const auto& buildings = scene.GetComponents<BuildingAssembly>();
    const uint64_t revision = (scene.GetComponentRevision<BuildingAssembly>() + 1) * 1099511628211ull ^ uint64_t(uintptr_t(manager));
    const bool full = revision != state.revision;
    state.revision = revision;
    const size_t count = buildings.size();
    const size_t visits = full ? count : std::min(count, count / 16 + 1);
    const auto drop = [&](std::unordered_map<const BuildingAssembly*, GroundStamp>::iterator it) {
        if (it->second.valid) state.dirty.insert({it->second.manager, it->second.cell});
        return state.stamps.erase(it);
    };
    for (size_t visit = 0; visit < visits; ++visit)
    {
        auto* building = buildings[full ? visit : (state.cursor + visit) % count];
        if (!building || !building->Owner) continue;
        const bool wanted = manager && manager->Owner && building->stampGround && building->Owner->IsEnabledInHierarchy();
        auto found = state.stamps.find(building);
        if (!wanted)
        {
            if (found != state.stamps.end()) drop(found);
            continue;
        }
        const uint64_t placement = building->Owner->transform.GetWorldRevision() * 1099511628211ull ^
            manager->Owner->transform.GetWorldRevision() ^ uint64_t(uintptr_t(manager)) * 31ull;
        if (found != state.stamps.end())
        {
            found->second.frame = frame;
            if (full && found->second.placement == placement) continue;
        }
        uint64_t signature = 1469598103934665603ull;
        const auto mix = [&](uint64_t value) { signature = (signature ^ value) * 1099511628211ull; };
        const auto mixFloat = [&](float value) { uint32_t bits; std::memcpy(&bits, &value, 4); mix(bits); };
        mix(building->Owner->transform.GetWorldRevision());
        mix(manager->Owner->transform.GetWorldRevision());
        mix(uint64_t(uintptr_t(manager)));
        mixFloat(building->groundBand); mixFloat(building->groundDrop); mixFloat(building->entranceDrop);
        mixFloat(building->width); mixFloat(building->depth); mix(building->groundFill ? 1 : 2);
        mix(building->groundFollow ? 3 : 4); mixFloat(building->groundDepth); mixFloat(building->m_boundsRadius);
        for (const auto& tier : building->tiers)
        {
            mix(uint64_t(tier.fromFloor));
            for (const auto& p : tier.outline) { mixFloat(p.x); mixFloat(p.y); }
        }
        if (found != state.stamps.end() && found->second.signature == signature) { found->second.placement = placement; continue; }
        // The ground-floor outline (building frame: x along the front, z out of it), at the pad.
        std::vector<glm::vec2> outline;
        for (const auto& tier : building->tiers)
            if (tier.fromFloor == 0 && tier.outline.size() >= 3) { outline = tier.outline; break; }
        if (outline.empty())
            outline = {{0.f, 0.f}, {building->width, 0.f}, {building->width, -building->depth}, {0.f, -building->depth}};
        // Seated (groundFollow): the outline at the ground floor, the terrain keeping its height above it.
        const bool follow = building->groundFollow;
        const float padDrop = follow ? 0.f
            : std::max(0.f, building->groundDrop >= 0.f ? building->groundDrop : building->entranceDrop);
        const glm::dmat4 toManager = glm::inverse(manager->Owner->transform.GetWorldMatrixD()) *
            building->Owner->transform.GetWorldMatrixD();
        std::vector<glm::vec3> border;
        for (const auto& p : outline)
            border.push_back(glm::vec3(toManager * glm::dvec4(p.x, -padDrop, p.y, 1.0)));
        GroundStamp stamp;
        stamp.signature = signature;
        stamp.placement = placement;
        stamp.frame = frame;
        stamp.manager = manager;
        if (found != state.stamps.end() && found->second.valid) state.dirty.insert({found->second.manager, found->second.cell});
        const float spanX = float(manager->cellsX) * manager->cellWidth, spanZ = float(manager->cellsY) * manager->cellDepth;
        if (spanX <= 0.f || spanZ <= 0.f ||
            !MakeTerrainStampCut(std::move(border), std::max(building->groundBand, .05f), follow, stamp.cut))
        {
            stamp.cut = {};
            state.stamps[building] = std::move(stamp);
            continue;
        }
        stamp.cut.fill = building->groundFill || building->groundDepth > 0.f;
        stamp.cut.fillCollisionOnly = true;   // the floor and base course hide the drawn ground inside
        stamp.cut.pitDepth = std::max(0.f, building->groundDepth);
        // Ground anywhere from well below the pad up to the ground floor (and the ramp's reach
        // above it) inside the footprint is replaced: the building was raised onto the highest
        // ground inside it (tools/apocalypse_ground_rule.py).
        const float pad = stamp.cut.inner.front().y;
        stamp.cut.yLow = std::min(stamp.cut.yLow, pad - std::max({building->foundation, building->groundDepth, 2.f}) - 2.f);
        stamp.cut.yHigh = std::max(stamp.cut.yHigh, pad + padDrop + std::max(building->groundBand, 2.f) + 2.f);
        if (follow)
        {
            // The ground it is sunk into rises along and inside the outline: anything up to the
            // building's top goes (its bounding sphere once assembled, else its floors).
            stamp.cut.flatFloor = pad;
            const float top = building->m_boundsRadius > 0.f ? building->m_boundsCentre.y + building->m_boundsRadius
                : float(std::max(building->floors, 1)) * 4.f;
            stamp.cut.yHigh = std::max(stamp.cut.yHigh, pad + top);
        }
        stamp.valid = true;
        const glm::vec2 middle = (stamp.cut.low + stamp.cut.high) * .5f;
        stamp.cell = {int(std::floor(middle.x / spanX)), int(std::floor(middle.y / spanZ))};
        state.dirty.insert({manager, stamp.cell});
        state.stamps[building] = std::move(stamp);
    }
    // Buildings gone (removed with their cell, destroyed): only a full pass lists every building.
    if (full)
        for (auto it = state.stamps.begin(); it != state.stamps.end();)
            it = it->second.frame == frame ? std::next(it) : drop(it);
    else
        state.cursor = count ? (state.cursor + visits) % count : 0;
    if (state.dirty.empty()) return;
    // Each changed cell's pads, together.
    std::map<std::pair<TerrainManager*, std::pair<int, int>>, std::vector<TerrainStampCut>> byCell;
    for (const auto& key : state.dirty) byCell[key];
    for (const auto& [building, stamp] : state.stamps)
    {
        const auto cell = byCell.find({stamp.manager, stamp.cell});
        if (stamp.valid && cell != byCell.end()) cell->second.push_back(stamp.cut);
    }
    for (auto& [key, cuts] : byCell)
    {
        // A manager gone with its scene objects is not called (managers listed this frame only).
        if (std::find(managers.begin(), managers.end(), key.first) == managers.end()) continue;
        key.first->SetNearStitchCuts(key.second, cuts.empty() ? nullptr
            : std::make_shared<const std::vector<TerrainStampCut>>(std::move(cuts)), TerrainManager::NearCutSource::Buildings);
    }
    state.dirty.clear();
}

void BuildingAssembly::UpdateInteriors(Engine::Scene::Scene& scene)
{
    if (!scene.HasStarted()) return;   // the editor keeps every interior
    auto* camera = scene.FindGameCamera();
    if (!camera || !camera->Owner)
    {
        for (auto* building : scene.GetComponents<BuildingAssembly>()) { building->CollectAssembly(); building->CollectColliders(); }
        return;
    }
    // The camera's eye and view direction, and a cone round it holding the whole view at any
    // aspect up to 21:9, with a margin (turning a little never finds a closed interior).
    const auto pose = camera->GetWorldPose();
    const glm::vec3 eye(pose.eye);
    const glm::dvec3 look = pose.target - pose.eye;
    if (glm::length(look) < 1e-9)
    {
        for (auto* building : scene.GetComponents<BuildingAssembly>()) { building->CollectAssembly(); building->CollectColliders(); }
        return;
    }
    const glm::vec3 forward(glm::normalize(look));
    const float halfFov = glm::radians(std::clamp(camera->fov, 1.f, 179.f)) * .5f;
    const float cone = std::min(glm::radians(89.f), std::atan(std::tan(halfFov) * std::sqrt(1.f + 2.4f * 2.4f)) +
        glm::radians(10.f));
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    struct Change { BuildingAssembly* building; float distance; bool interior, colliders; glm::ivec2 furnished, colliderFloors; };
    std::vector<Change> changes;
    // The floors to build: those within reach and a margin, kept while they still hold the
    // ones within reach and are not twice the margin larger (a camera on the stairs rebuilds
    // every few floors). ENGINE_BUILDING_FLOOR_WINDOW=0: whole buildings (A/B).
    static const bool floorWindow = [] { const char* v = std::getenv("ENGINE_BUILDING_FLOOR_WINDOW"); return !(v && v[0] == '0'); }();
    const auto settle = [](glm::ivec2 built, glm::ivec2 within) {
        if (within == AllFloors()) return within;
        if (within.x > within.y) return glm::ivec2(1, 0);
        const int m = FloorWindowMargin;
        if (built.x <= within.x && built.y >= within.y && built.x >= within.x - 2 * m && built.y <= within.y + 2 * m)
            return built;
        return glm::ivec2(within.x - m, within.y + m);
    };
    for (auto* building : scene.GetComponents<BuildingAssembly>())
    {
        building->CollectAssembly();
        building->CollectColliders();
        building->BuildArrivedMeshes();
        if (building->m_doorSpawnNext < building->m_doorSpots.size() && !building->m_farDrawn)
            building->SpawnDoors(scene.GetGraphicsProvider());
        if (!building->Owner || building->m_farDrawn || !building->Owner->IsEnabledInHierarchy() ||
            !building->UpdateBounds() || building->m_resolvedInterior == InteriorNone)
            continue;
        const glm::mat4 world = building->Owner->transform.GetWorldMatrix();
        const glm::vec3 centre(world * glm::vec4(building->m_boundsCentre, 1.f));
        const float scale = std::max({glm::length(glm::vec3(world[0])), glm::length(glm::vec3(world[1])),
            glm::length(glm::vec3(world[2]))});
        const float radius = building->m_boundsRadius * scale;
        const glm::vec3 toCentre = centre - eye;
        const float centreDistance = glm::length(toCentre);
        const float distance = std::max(0.f, centreDistance - radius);   // to its nearest side
        // In view: the sphere reaches into the cone (or the camera is inside it).
        bool inView = centreDistance <= radius;
        if (!inView)
        {
            const float angle = std::acos(std::clamp(glm::dot(toCentre / centreDistance, forward), -1.f, 1.f));
            inView = angle - std::asin(std::clamp(radius / centreDistance, 0.f, 1.f)) <= cone;
        }
        const bool always = !(building->interiorDistance > 0.f);
        const bool wanted = always || (distance <= building->interiorDistance &&
            (inView || distance <= InteriorNearDistance));
        if (wanted) building->m_lastWanted = now;
        // Open at once; close once it has not been wanted for a while, or straight away past
        // the look-in distance (no one can look in there).
        bool open = building->m_interiorOpen;
        if (wanted) open = true;
        else if (distance > building->interiorDistance * 1.1f ||
            now - building->m_lastWanted > InteriorCloseDelay) open = false;
        const bool colliders = open && (!(building->colliderDistance > 0.f) ||
            distance <= building->colliderDistance * (building->m_collidersOpen ? 1.1f : 1.f));
        // Which floors: within the distances of the eye in the building's frame.
        glm::ivec2 furnished = AllFloors(), colliderFloors = AllFloors();
        if (floorWindow && (open || colliders))
        {
            const glm::vec3 local(glm::inverse(world) * glm::vec4(eye, 1.f));
            if (open && !always)
                furnished = settle(building->m_furnishedFloors,
                    building->FloorsWithin(local, std::max(building->interiorDistance, InteriorNearDistance) / scale));
            if (colliders && building->colliderDistance > 0.f)
                colliderFloors = settle(building->m_colliderFloors,
                    building->FloorsWithin(local, building->colliderDistance * 1.1f / scale,
                        building->colliderHeight / scale));
        }
        if (open != building->m_interiorOpen || colliders != building->m_collidersOpen ||
            furnished != building->m_furnishedFloors || colliderFloors != building->m_colliderFloors)
            changes.push_back({building, distance, open, colliders, furnished, colliderFloors});
    }
    // The nearest first, a few a frame (each rebuilds its building).
    std::sort(changes.begin(), changes.end(), [](const Change& a, const Change& b) { return a.distance < b.distance; });
    if (changes.size() > size_t(InteriorChangesPerFrame)) changes.resize(size_t(InteriorChangesPerFrame));
    for (const auto& change : changes)
    {
        change.building->m_interiorOpen = change.interior;
        change.building->m_collidersOpen = change.colliders;
        change.building->m_furnishedFloors = change.furnished;
        change.building->m_colliderFloors = change.colliderFloors;
        change.building->RebuildStream();
    }

    // Doors: their objects only near the camera (doorDistance), the nearest few buildings a frame.
    struct DoorChange { BuildingAssembly* building; float distance; bool open; };
    std::vector<DoorChange> doorChanges;
    for (auto* building : scene.GetComponents<BuildingAssembly>())
    {
        if (!building->Owner || building->m_farDrawn || building->m_doorSpots.empty() || !(building->doorDistance > 0.f) ||
            !building->Owner->IsEnabledInHierarchy() || !building->UpdateBounds())
            continue;
        const glm::mat4 world = building->Owner->transform.GetWorldMatrix();
        const glm::vec3 centre(world * glm::vec4(building->m_boundsCentre, 1.f));
        const float distance = std::max(0.f, glm::length(centre - eye) - building->m_boundsRadius);
        const bool open = distance <= building->doorDistance * (building->m_doorsOpen ? 1.1f : 1.f);
        if (open != building->m_doorsOpen) doorChanges.push_back({building, distance, open});
    }
    std::sort(doorChanges.begin(), doorChanges.end(),
        [](const DoorChange& a, const DoorChange& b) { return a.distance < b.distance; });
    if (doorChanges.size() > size_t(DoorChangesPerFrame)) doorChanges.resize(size_t(DoorChangesPerFrame));
    // Each rebuilds its building's streamed part: the drawn doors make way for the objects, or
    // come back.
    for (const auto& change : doorChanges)
    {
        change.building->m_doorsOpen = change.open;
        change.building->RebuildStream();
    }
}

namespace
{
// A mesh file's triangles for collision: its distinct positions (corners welded: a render mesh
// repeats a corner per normal and uv) and three indices per triangle, made once per path.
struct CollisionShape
{
    std::vector<glm::vec3> points;
    std::vector<uint32_t> indices;
    // A closed axis-aligned box (ClosedBox): it collides as a box, not as its triangles.
    bool box = false;
    glm::vec3 boxLow{0.f}, boxHigh{0.f};
};
// Every triangle on a face of the shape's bounds and each face covered whole, once or twice
// (double-sided): a slab, a plain wall or floor piece at its last level. A wall with a window
// or door opening is not (its faces fall short of their area), nor anything with a triangle
// off the faces.
bool ClosedBox(const std::vector<glm::vec3>& points, const std::vector<uint32_t>& indices,
    glm::vec3& low, glm::vec3& high)
{
    if (indices.size() < 36 || points.empty()) return false;
    low = high = points.front();
    for (const auto& point : points) { low = glm::min(low, point); high = glm::max(high, point); }
    const glm::vec3 extent = high - low;
    const float largest = std::max({extent.x, extent.y, extent.z});
    if (std::min({extent.x, extent.y, extent.z}) < 1e-3f) return false;   // flat: no volume to box
    const float tolerance = std::max(1e-5f, largest * 1e-4f);
    double area[6] = {};
    for (size_t i = 0; i + 2 < indices.size(); i += 3)
    {
        if (indices[i] >= points.size() || indices[i + 1] >= points.size() || indices[i + 2] >= points.size())
            return false;
        const glm::vec3& a = points[indices[i]];
        const glm::vec3& b = points[indices[i + 1]];
        const glm::vec3& c = points[indices[i + 2]];
        int face = -1;
        for (int axis = 0; axis < 3 && face < 0; ++axis)
            for (int side = 0; side < 2 && face < 0; ++side)
            {
                const float plane = side ? high[axis] : low[axis];
                if (std::abs(a[axis] - plane) <= tolerance && std::abs(b[axis] - plane) <= tolerance &&
                    std::abs(c[axis] - plane) <= tolerance)
                    face = axis * 2 + side;
            }
        if (face < 0) return false;
        area[face] += 0.5 * glm::length(glm::cross(b - a, c - a));
    }
    for (int face = 0; face < 6; ++face)
    {
        const int axis = face / 2;
        const double whole = double(extent[(axis + 1) % 3]) * extent[(axis + 2) % 3];
        const double ratio = area[face] / whole;
        if (std::abs(ratio - 1.0) > .01 && std::abs(ratio - 2.0) > .02) return false;
    }
    return true;
}
std::shared_ptr<const CollisionShape> CollisionTriangles(const std::string& path)
{
    static std::mutex mutex;
    static std::map<std::string, std::shared_ptr<const CollisionShape>> cache;
    std::lock_guard lock(mutex);
    if (const auto found = cache.find(path); found != cache.end()) return found->second;
    auto shape = std::make_shared<CollisionShape>();
    try
    {
        Mesh mesh;
        mesh.LoadFromFile(path);
        const auto& vertices = mesh.GetVertices();
        const auto& indices = mesh.GetIndices();
        struct Key
        {
            float x, y, z;
            bool operator==(const Key& other) const { return x == other.x && y == other.y && z == other.z; }
        };
        struct KeyHash
        {
            size_t operator()(const Key& key) const
            {
                uint32_t bits[3];
                std::memcpy(bits, &key, sizeof(bits));
                return (size_t(bits[0]) * 73856093u) ^ (size_t(bits[1]) * 19349663u) ^ (size_t(bits[2]) * 83492791u);
            }
        };
        std::unordered_map<Key, uint32_t, KeyHash> welded;
        std::vector<uint32_t> of(vertices.size());
        for (size_t i = 0; i < vertices.size(); ++i)
        {
            const Key key{vertices[i].pos[0], vertices[i].pos[1], vertices[i].pos[2]};
            const auto [entry, added] = welded.emplace(key, uint32_t(shape->points.size()));
            if (added) shape->points.emplace_back(key.x, key.y, key.z);
            of[i] = entry->second;
        }
        const size_t count = indices.empty() ? vertices.size() : indices.size();
        for (size_t k = 0; k + 2 < count; k += 3)
        {
            const size_t a = indices.empty() ? k : indices[k], b = indices.empty() ? k + 1 : indices[k + 1],
                c = indices.empty() ? k + 2 : indices[k + 2];
            if (a >= vertices.size() || b >= vertices.size() || c >= vertices.size()) continue;
            if (of[a] == of[b] || of[b] == of[c] || of[a] == of[c]) continue;   // no area once welded
            shape->indices.insert(shape->indices.end(), {of[a], of[b], of[c]});
        }
    }
    catch (const std::exception&) {}
    shape->box = ClosedBox(shape->points, shape->indices, shape->boxLow, shape->boxHigh);
    cache[path] = shape;
    return shape;
}
}

bool BuildingAssembly::InteriorDoorObjects() const
{
    const bool running = Owner && Owner->GetScene() && Owner->GetScene()->HasStarted();
    return !running || !(colliderDistance > 0.f) || m_collidersOpen;
}

float BuildingAssembly::DoorOpen(const std::string& door) const
{
    for (const auto& state : doorStates)
        if (state.door == door) return std::clamp(state.open, 0.f, 1.f);
    // By seed: a share stands open (a ruined building's more), from half to fully open.
    uint64_t hash = 1469598103934665603ull;
    MixValue(hash, seed);
    MixText(hash, door);
    const auto unit = [&hash]() {
        hash ^= hash >> 31;
        hash *= 0xBF58476D1CE4E5B9ull;
        hash ^= hash >> 29;
        return double(hash >> 11) * (1.0 / 9007199254740992.0);
    };
    const float share = ruin == RuinDamaged || ruin == RuinPartlyCollapsed ? std::max(doorOpenShare, ruinDoorOpenShare)
        : doorOpenShare;
    if (unit() >= double(share)) return 0.f;
    return .5f + .5f * float(unit());
}

void BuildingAssembly::SetDoorState(const std::string& door, float open)
{
    doorStates.erase(std::remove_if(doorStates.begin(), doorStates.end(),
        [&](const DoorState& state) { return state.door == door; }), doorStates.end());
    if (open >= 0.f) doorStates.push_back({door, std::clamp(open, 0.f, 1.f)});
    // Its object (near the camera, or in the editor) takes the state: its collider moves.
    if (Owner && Owner->GetScene())
        for (const uint64_t id : m_doors)
            if (auto* object = Owner->GetScene()->FindObjectById(id))
                if (auto* leaf = object->GetComponent<Door>(); leaf && leaf->key == door)
                {
                    const float state = DoorOpen(door);
                    if (leaf->open != state) { leaf->open = state; leaf->Apply(); }
                }
    // Running, the building draws the leaves: only they are drawn anew.
    if (LeavesDrawn())
    {
        MarkConfigurationDirty();
        if (Owner && Owner->GetScene()) DeferGraphicsPreparation(Owner->GetScene()->GetGraphicsProvider());
    }
}

bool BuildingAssembly::KitDoorObjects() const
{
    const bool running = Owner && Owner->GetScene() && Owner->GetScene()->HasStarted();
    return !running || !(doorDistance > 0.f) || m_doorsOpen;
}

std::vector<BuildingAssembly::DoorSpot> BuildingAssembly::KitDoorSpots(const BuildingKitDefinition& kit,
    const std::vector<BuildingModulePlacement>& placements) const
{
    // Each placed module's door leaves: where they go closed (the module's matrix, with the bay's
    // stretch, applied to the door's place in the module), how they open and their state.
    std::vector<DoorSpot> spots;
    int nonBay = 0;
    for (const auto& placement : placements)
    {
        const auto found = kit.doors.find(placement.mesh);
        if (found == kit.doors.end() || placement.hasMatrix) continue;
        const int column = placement.face == FaceNone ? nonBay++ : placement.column;
        int leaf = 0;
        for (const auto& door : found->second)
        {
            const glm::vec3 local = door.position * placement.scale;
            const float c = std::cos(placement.yaw), s = std::sin(placement.yaw);
            DoorSpot spot;
            spot.prefab = door.prefab;
            spot.key = BuildingKitDoorKey(placement.face, column, placement.floor, leaf++);
            spot.position = placement.position + glm::vec3(c * local.x + s * local.z, local.y, -s * local.x + c * local.z);
            spot.rotation = {0.f, placement.yaw + door.yaw, 0.f};
            spot.scale = placement.scale;
            spot.swing = door.swing;
            spot.lift = door.lift;
            spot.open = DoorOpen(spot.key);
            spot.parts = &door.parts;
            spots.push_back(std::move(spot));
        }
    }
    return spots;
}

void BuildingAssembly::BuildDoors(IGraphicsProvider* provider, const BuildingKitDefinition& kit,
    const std::vector<BuildingModulePlacement>& placements, const BuildingFloorKitDefinition* groundKit,
    const BuildingFloorKitDefinition* upperKit)
{
    // Each placed module's door leaves (the kit's doors), and with the Modular interior near the
    // camera each interior door frame's leaf: where they go closed (the module's matrix, with the
    // bay's stretch, applied to the door's place in the module), how they open and their state.
    // Their objects come with SpawnDoors; the kit's are drawn by Build where they have none.
    m_doorSpots = KitDoorSpots(kit, placements);
    const size_t kitSpots = m_doorSpots.size();
    if (InteriorDoorObjects())
        for (const auto& placement : placements)
        {
            if (placement.role != "interior.door" || placement.noLeaf) continue;
            if (!FloorIn(m_colliderFloors, placement.floor)) continue;   // a tower's far floors: drawn only
            const auto* furnishing = placement.floor == 0 ? (groundKit ? groundKit : upperKit) : (upperKit ? upperKit : groundKit);
            if (!furnishing || furnishing->doorLeaf.prefab.empty()) continue;
            const auto& leaf = furnishing->doorLeaf;
            DoorSpot spot;
            spot.prefab = leaf.prefab;
            spot.key = BuildingInteriorDoorKey(placement.floor, placement.column, placement.piece);
            spot.position = glm::vec3(placement.Matrix() * glm::vec4(leaf.hinge, 1.f));
            spot.rotation = {0.f, placement.yaw, 0.f};
            spot.swing = leaf.swing;
            spot.open = DoorOpen(spot.key);
            m_doorSpots.push_back(std::move(spot));
        }
    m_statistics.doors = m_doorSpots.size();
    // The kit's as objects in the editor, with no distance, or near the camera (UpdateInteriors);
    // the interior's leaves whenever they were listed (InteriorDoorObjects).
    const bool kitObjects = KitDoorObjects();
    const size_t first = kitObjects ? 0 : kitSpots;
    // The same doors as the objects there (or on their way): they stay. Every streamed rebuild
    // (floor window, interior or doors coming near) spawned them all again beside the old
    // ones, which were only removed with the building (2026-12-08).
    uint64_t key = 1469598103934665603ull;
    MixValue(key, first);
    MixValue(key, BuiltInterior());
    MixValue(key, LeavesDrawn());
    for (size_t i = first; i < m_doorSpots.size(); ++i)
    {
        const auto& spot = m_doorSpots[i];
        MixText(key, spot.prefab);
        MixText(key, spot.key);
        MixValue(key, spot.position);
        MixValue(key, spot.rotation);
        MixValue(key, spot.scale);
    }
    key |= 1;
    if (key == m_doorSpotsKey)
    {
        if (m_doorSpawnNext < m_doorSpots.size()) SpawnDoors(provider);
        return;
    }
    ClearDoors();
    m_doorSpotsKey = key;
    m_doorSpawnNext = first;
    if (first < m_doorSpots.size()) SpawnDoors(provider);
}

namespace
{
// Door objects spawned this frame by every building, against the scene's door spawn budget.
struct DoorSpawnBudget { uint64_t frame = ~0ull; double spentMs = 0.0; };
DoorSpawnBudget& DoorSpawnFrame() { static DoorSpawnBudget budget; return budget; }
// ENGINE_RUNTIME_BUILD_BUDGET=0: no budget (A/B against SceneSettings::runtimeBuildBudgetMs).
bool RuntimeBuildBudgeted()
{
    static const bool on = [] { const char* v = std::getenv("ENGINE_RUNTIME_BUILD_BUDGET"); return !(v && v[0] == '0'); }();
    return on;
}
}

void BuildingAssembly::SpawnDoors(IGraphicsProvider* provider)
{
    // The door leaves as objects of their own (runtime only: the kit and the building's settings
    // make them again), children of the building, each with a Door (its state, so a door script
    // can open and close it). With an interior built, glass showing fake rooms (the kit doors')
    // shows the real ones through the kit's clear glass.
    if (m_doorSpawnNext >= m_doorSpots.size() || !Owner || !Owner->GetScene()) return;
    auto* scene = Owner->GetScene();
    const bool budgeted = scene->HasStarted() && RuntimeBuildBudgeted();
    auto& budget = DoorSpawnFrame();
    if (budget.frame != scene->GetFrameIndex()) budget = {scene->GetFrameIndex(), 0.0};
    const double budgetMs = scene->settings.doorSpawnBudgetMs;
    if (budgeted && budget.spentMs >= budgetMs) return;
    const auto started = std::chrono::steady_clock::now();
    const auto kit = Kit();
    const std::string clearGlass = kit && BuiltInterior() != InteriorNone ? kit->clearGlassMaterial : std::string{};
    while (m_doorSpawnNext < m_doorSpots.size())
    {
        if (budgeted && budget.spentMs + std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - started).count() >= budgetMs)
            break;
        const auto& spot = m_doorSpots[m_doorSpawnNext++];
        auto* object = Engine::Serialization::SceneSerializer::InstantiatePrefab(*scene, spot.prefab, provider);
        if (!object) continue;
        // The whole leaf is runtime content (glazed leaves have child objects): removed
        // behind the frame fence, not with a GPU drain (Scene::RemoveObject).
        for (std::vector<Engine::Core::Object*> stack{object}; !stack.empty();)
        {
            auto* current = stack.back();
            stack.pop_back();
            current->runtimeOnly = true;
            stack.insert(stack.end(), current->Children.begin(), current->Children.end());
        }
        scene->SetParentLocal(object, Owner);
        object->transform.position = spot.position;
        object->transform.rotation = spot.rotation;
        object->transform.scale = spot.scale;
        auto* door = object->GetComponent<Door>();
        if (!door) door = object->AddComponent<Door>();
        door->key = spot.key;
        door->swing = spot.swing;
        door->lift = spot.lift;
        door->open = spot.open;
        door->SetClosedPose(spot.position, spot.rotation, spot.scale);
        door->Apply();
        // Running, the building draws the leaf (LeavesDrawn): the object keeps its collider and
        // state but draws nothing, so the leaf is not drawn twice.
        const bool drawnByBuilding = LeavesDrawn();
        if (!clearGlass.empty() || drawnByBuilding)
        {
            std::vector<Engine::Core::Object*> stack{object};
            while (!stack.empty())
            {
                auto* current = stack.back();
                stack.pop_back();
                stack.insert(stack.end(), current->Children.begin(), current->Children.end());
                if (drawnByBuilding)
                    if (auto* mesh = current->GetComponent<Mesh>()) mesh->SetDrawnByOther(true);
                if (clearGlass.empty()) continue;
                if (auto* material = current->GetComponent<Material>(); material && material->interiorEnabled &&
                    material->LoadFromFile(clearGlass))
                    material->OnAfterDeserialize(provider);
            }
        }
        if (scene->HasStarted()) object->Start();
        m_doors.push_back(scene->GetObjectId(object));
    }
    budget.spentMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
}

void BuildingAssembly::ClearDoors()
{
    if (Owner && Owner->GetScene() && !m_doors.empty())
    {
        auto* scene = Owner->GetScene();
        std::vector<Engine::Core::Object*> objects;
        objects.reserve(m_doors.size());
        for (const uint64_t id : m_doors)
            if (auto* object = scene->FindObjectById(id)) objects.push_back(object);
        scene->RemoveObjects(objects);
    }
    m_doors.clear();
    m_doorSpawnNext = 0;
    m_doorSpotsKey = 0;
}

void BuildingAssembly::BuildShadowProxy(IGraphicsProvider* provider, const BuildingKitDefinition& kit)
{
    // One runtime object for both boxes: the shadow proxy (inside the walls, drawn into the
    // shadow maps only) and the occlusion box (OccluderOutset outside the walls and over the
    // roof, so every room and fitting lies in front of its far side), its occluderIndices.
    static const std::string material = "Assets/Buildings/ShadowProxy/shadow_proxy.material";
    constexpr float OccluderOutset = .3f;
    // With the interior built the building is no longer hollow: its walls, floors and partitions
    // cast, and the sun comes in through the windows. The solid proxy would shade every room (and
    // leave a lit strip along the walls and under the roof, where it stops short).
    const bool solidProxy = shadowProxy && BuiltInterior() == InteriorNone;
    const auto shadowTriangles = solidProxy ? BuildingShadowProxyTriangles(kit, Spec()) : std::vector<glm::vec3>{};
    auto occluderTriangles = occluder ?
        BuildingShadowProxyTriangles(kit, Spec(), -OccluderOutset, -OccluderOutset) : std::vector<glm::vec3>{};
    // Down through the base course (solid concrete under the outside walls): stopping at the
    // ground floor it left a slit between the street and the floor, up to the entrance drop,
    // where a ground pad (stampGround) cuts the ground away, and the occlusion buffer saw
    // the horizon through every block (distant building meshes behind them drawn, 2026-12-08).
    if (!kit.plinth.mesh.empty())
    {
        const float base = foundation > 0.f ? foundation : kit.plinth.depth;
        for (auto& p : occluderTriangles)
            if (std::abs(p.y) < 1e-3f) p.y = -base;
    }
    if (shadowTriangles.size() < 3 && occluderTriangles.size() < 3) return;
    std::vector<Mesh::Vertex> vertices;
    vertices.reserve(shadowTriangles.size() + occluderTriangles.size());
    const auto append = [&](const std::vector<glm::vec3>& triangles) {
        for (size_t i = 0; i + 2 < triangles.size(); i += 3)
        {
            glm::vec3 normal = glm::cross(triangles[i + 1] - triangles[i], triangles[i + 2] - triangles[i]);
            normal = glm::dot(normal, normal) > 0.f ? glm::normalize(normal) : glm::vec3(0.f, 1.f, 0.f);
            for (size_t k = 0; k < 3; ++k)
            {
                Mesh::Vertex vertex{};
                for (int axis = 0; axis < 3; ++axis)
                {
                    vertex.pos[axis] = triangles[i + k][axis];
                    vertex.normal[axis] = normal[axis];
                }
                vertex.tangent[0] = 1.f;
                vertex.tangent[3] = 1.f;
                for (float& channel : vertex.color) channel = 1.f;
                vertices.push_back(vertex);
            }
        }
    };
    append(shadowTriangles);
    const size_t shadowVertices = vertices.size();
    append(occluderTriangles);
    std::vector<uint32_t> drawn, occluding;
    for (size_t i = 0; i < vertices.size(); ++i) (i < shadowVertices ? drawn : occluding).push_back(uint32_t(i));
    const bool casts = !drawn.empty();
    if (!casts) drawn = occluding;   // occluder only: drawn nowhere (the material casts no shadow)
    auto* scene = Owner->GetScene();
    auto* object = scene->AddObject(Owner->name + " shadow proxy");
    object->runtimeOnly = true;
    scene->SetParentLocal(object, Owner);
    auto* mesh = object->AddComponent<Mesh>();
    if (!mesh->SetIndexedGeometry(std::move(vertices), std::move(drawn)))
    {
        scene->RemoveObject(object);
        return;
    }
    if (!occluding.empty())
    {
        mesh->occluderIndices = std::move(occluding);
        mesh->cameraOccluderBackFaces = true;
    }
    if (provider) mesh->CreateBuffer(provider->GetBufferFactory());
    auto* shadowMaterial = object->AddComponent<Material>();
    if (!shadowMaterial->LoadFromFile(material))
    {
        scene->RemoveObject(object);
        return;
    }
    if (!casts) shadowMaterial->castsShadows = false;
    shadowMaterial->OnAfterDeserialize(provider);
    m_shadowProxy = scene->GetObjectId(object);
}

namespace
{
// A collider piece: a module's collision triangles (path) or, for a furnishing, the unit
// footprint box (empty path), placed by matrix.
struct ColliderPiece { std::string path; glm::mat4 matrix; };
// A furnishing's footprint (x centred, z 0..depth) as a closed box 0.9 m high, unit size.
std::shared_ptr<const CollisionShape> FootprintBox()
{
    static const auto box = [] {
        auto shape = std::make_shared<CollisionShape>();
        shape->points = {{-.5f, 0, 0}, {.5f, 0, 0}, {.5f, 0, 1}, {-.5f, 0, 1}, {-.5f, 1, 0}, {.5f, 1, 0}, {.5f, 1, 1}, {-.5f, 1, 1}};
        static const int faces[6][4] = {{0, 1, 2, 3}, {4, 7, 6, 5}, {0, 4, 5, 1}, {1, 5, 6, 2}, {2, 6, 7, 3}, {3, 7, 4, 0}};
        for (const auto& face : faces)
            for (const int k : {0, 1, 2, 0, 2, 3}) shape->indices.push_back(uint32_t(face[k]));
        shape->box = true;
        shape->boxLow = {-.5f, 0.f, 0.f};
        shape->boxHigh = {.5f, 1.f, 1.f};
        return std::shared_ptr<const CollisionShape>(std::move(shape));
    }();
    return box;
}
// The pieces' triangles in the building's frame, indexed. Any thread (CollisionTriangles
// keeps its own lock).
void GatherColliderTriangles(const std::vector<ColliderPiece>& pieces, std::vector<glm::vec3>& points,
    std::vector<uint32_t>& indices)
{
    std::vector<std::pair<std::shared_ptr<const CollisionShape>, const glm::mat4*>> shapes;
    size_t pointCount = 0, indexCount = 0;
    for (const auto& piece : pieces)
    {
        auto shape = piece.path.empty() ? FootprintBox() : CollisionTriangles(piece.path);
        if (shape->indices.empty()) continue;
        pointCount += shape->points.size();
        indexCount += shape->indices.size();
        shapes.emplace_back(std::move(shape), &piece.matrix);
    }
    points.reserve(pointCount);
    indices.reserve(indexCount);
    for (const auto& [shape, matrix] : shapes)
    {
        const uint32_t first = uint32_t(points.size());
        for (const auto& point : shape->points) points.push_back(glm::vec3(*matrix * glm::vec4(point, 1.f)));
        for (const uint32_t index : shape->indices) indices.push_back(first + index);
    }
}
// A box shape placed by an affine matrix without shear, as an oriented box in the building's
// frame. False for a sheared or degenerate matrix (the piece then collides by its triangles).
bool PlacedBox(const glm::mat4& matrix, const glm::vec3& low, const glm::vec3& high, RigidBody::PreparedBox& box)
{
    glm::vec3 axes[3] = {glm::vec3(matrix[0]), glm::vec3(matrix[1]), glm::vec3(matrix[2])};
    glm::vec3 lengths;
    for (int i = 0; i < 3; ++i)
    {
        lengths[i] = glm::length(axes[i]);
        if (lengths[i] < 1e-6f) return false;
        axes[i] /= lengths[i];
    }
    if (std::abs(glm::dot(axes[0], axes[1])) > 1e-3f || std::abs(glm::dot(axes[0], axes[2])) > 1e-3f ||
        std::abs(glm::dot(axes[1], axes[2])) > 1e-3f) return false;
    if (glm::dot(glm::cross(axes[0], axes[1]), axes[2]) < 0.f) axes[0] = -axes[0];   // mirrored: a box is symmetric
    box.axes = glm::mat3(axes[0], axes[1], axes[2]);
    box.center = glm::vec3(matrix * glm::vec4((low + high) * .5f, 1.f));
    box.halfExtents = (high - low) * .5f * lengths;
    return true;
}
// The physics shape of the pieces: boxes for the pieces that are closed boxes, one triangle
// mesh for the rest (user decision 2026-12-07). Boxes need a uniform body scale; with another,
// or ENGINE_BUILDING_BOX_COLLIDERS=0 (A/B), every piece is triangles as before. Any thread.
void PrepareColliderShape(const std::vector<ColliderPiece>& pieces, const glm::vec3& scale,
    std::shared_ptr<void>& shape, size_t& boxCount, size_t& triangleCount)
{
    static const bool boxes = [] { const char* v = std::getenv("ENGINE_BUILDING_BOX_COLLIDERS"); return !(v && v[0] == '0'); }();
    const bool uniform = std::abs(scale.x - scale.y) <= 1e-4f * std::abs(scale.x) &&
        std::abs(scale.x - scale.z) <= 1e-4f * std::abs(scale.x) && scale.x > 0.f;
    std::vector<RigidBody::PreparedBox> placed;
    std::vector<ColliderPiece> rest;
    for (const auto& piece : pieces)
    {
        const auto source = piece.path.empty() ? FootprintBox() : CollisionTriangles(piece.path);
        RigidBody::PreparedBox box;
        if (boxes && uniform && source->box && PlacedBox(piece.matrix, source->boxLow, source->boxHigh, box))
            placed.push_back(box);
        else rest.push_back(piece);
    }
    std::vector<glm::vec3> points;
    std::vector<uint32_t> indices;
    GatherColliderTriangles(rest, points, indices);
    boxCount = placed.size();
    triangleCount = indices.size() / 3;
    shape = RigidBody::PrepareBoxesAndTriangles(placed, points, indices, scale);
}
}

void BuildingAssembly::GatherCollisionTriangles(const std::vector<CollisionPiece>& pieces,
    std::vector<glm::vec3>& points, std::vector<uint32_t>& indices)
{
    std::vector<ColliderPiece> converted;
    converted.reserve(pieces.size());
    for (const auto& [path, matrix] : pieces) converted.push_back({path, matrix});
    GatherColliderTriangles(converted, points, indices);
}

std::shared_ptr<void> BuildingAssembly::PrepareCollisionShape(const std::vector<CollisionPiece>& pieces,
    const glm::vec3& scale, size_t& boxes, size_t& shapeTriangles)
{
    std::vector<ColliderPiece> converted;
    converted.reserve(pieces.size());
    for (const auto& [path, matrix] : pieces) converted.push_back({path, matrix});
    std::shared_ptr<void> shape;
    PrepareColliderShape(converted, scale, shape, boxes, shapeTriangles);
    return shape;
}

namespace
{
// The collider object's mesh, made with the triangles on the collider job: full vertices for a
// few hundred thousand points and their validation took up to 26 ms of the scene thread when a
// building's colliders landed (2026-12-08).
struct PreparedColliderMesh
{
    std::vector<Mesh::Vertex> vertices;
    std::vector<uint32_t> indices;
    Mesh::IndexedGeometryBounds bounds;
};
std::shared_ptr<void> PrepareColliderMesh(const std::vector<glm::vec3>& points, const std::vector<uint32_t>& indices)
{
    if (indices.size() < 3) return nullptr;
    auto prepared = std::make_shared<PreparedColliderMesh>();
    prepared->vertices.resize(points.size());
    for (size_t i = 0; i < points.size(); ++i)
    {
        prepared->vertices[i].pos[0] = points[i].x;
        prepared->vertices[i].pos[1] = points[i].y;
        prepared->vertices[i].pos[2] = points[i].z;
        prepared->vertices[i].normal[1] = 1.f;
    }
    prepared->indices = indices;
    const auto bounds = Mesh::PrepareIndexedGeometry(prepared->vertices, prepared->indices);
    if (!bounds) return nullptr;
    prepared->bounds = *bounds;
    return prepared;
}
}

void BuildingAssembly::RemoveColliders()
{
    ++m_colliderGeneration;   // a collider job under way is dropped when it lands
    m_colliderJob = {};
    m_colliderKey = 0;
    if (m_collision && Owner && Owner->GetScene())
        if (auto* object = Owner->GetScene()->FindObjectById(m_collision)) Owner->GetScene()->RemoveObject(object);
    m_collision = 0;
    m_statistics.colliderTriangles = 0;
    m_statistics.colliderBoxes = 0;
}

void BuildingAssembly::BuildColliders(const BuildingKitDefinition& kit,
    const std::vector<BuildingModulePlacement>& placements)
{
    // The shell's pieces at their last distance level (the openings stay, the trims go), the
    // floors, the core (its stairs) and the floor kits' partitions and doors in full, their
    // furniture as footprint blocks (waist high), roof props and overlays left out.
    // Indexed: each placed piece's welded corners once (a soup of full render vertices was most
    // of a building's collider cost, 2026-12-04).
    const bool furnished = FurnishingsBuilt();
    const glm::vec3 scale = RigidBody::BodyScale(*Owner);
    // The same placements, furnishings and scale: the collider there (or on its way) stays.
    uint64_t key = m_placementsKey;
    MixValue(key, furnished);
    MixValue(key, scale);
    MixValue(key, m_furnishedFloors);
    MixValue(key, m_colliderFloors);
    key |= 1;
    if (key == m_colliderKey && (m_collision || m_colliderJob.valid())) return;
    RemoveColliders();
    m_colliderKey = key;
    std::vector<ColliderPiece> pieces;
    for (const auto& placement : placements)
    {
        if (placement.overlay || placement.role.rfind("interior.debris.", 0) == 0) continue;   // debris: walked over
        if (placement.role == "interior.lining") continue;   // a wall's lining: the wall behind it collides
        // Only the floors within the collider distance, the walls too: a tower's walls whole were
        // up to 1M triangles a collider, made on the scene thread (2026-12-08).
        if (m_colliderFloors != AllFloors() &&
            !FloorIn(m_colliderFloors, FloorAt(placement.hasMatrix ? placement.matrix[3].y + .3f : placement.position.y + .3f)))
            continue;
        if (placement.role.rfind("interior.prop.", 0) == 0)
        {
            if (!furnished) continue;   // not there yet: no blocks either
            pieces.push_back({{}, glm::scale(placement.Matrix(), {placement.size.x, .9f, placement.size.y})});
            continue;
        }
        const bool interiorPiece = placement.role.rfind("core.", 0) == 0 ||
            placement.role.rfind("interior.", 0) == 0 || placement.role == "prop.roof_tri";
        if (!interiorPiece && placement.role.rfind("prop.", 0) == 0) continue;
        std::string path = placement.mesh;
        if (!interiorPiece)
            if (const auto chain = kit.lods.find(path); chain != kit.lods.end())
                for (auto level = chain->second.rbegin(); level != chain->second.rend(); ++level)
                    if (!level->empty() && !kit.lodMaterials.count(*level)) { path = *level; break; }
        pieces.push_back({std::move(path), placement.Matrix()});
    }
    // Running, the triangles and their physics shape are made on a job (a city building's
    // took 20-70 ms on the scene thread, 2026-12-07) and the collider object is added when
    // they land (CollectColliders). ENGINE_BUILDING_ASYNC_COLLIDERS=0: in place (A/B).
    static const bool async = [] { const char* v = std::getenv("ENGINE_BUILDING_ASYNC_COLLIDERS"); return !(v && v[0] == '0'); }();
    if (async && Owner->GetScene()->HasStarted())
    {
        m_colliderJobGeneration = m_colliderGeneration;
        m_colliderJob = Engine::Rendering::RenderJobs::Get().Submit([pieces = std::move(pieces), scale] {
            ColliderBuild build;
            GatherColliderTriangles(pieces, build.points, build.indices);
            if (build.indices.size() >= 3) PrepareColliderShape(pieces, scale, build.shape, build.boxes, build.shapeTriangles);
            build.mesh = PrepareColliderMesh(build.points, build.indices);
            build.scale = scale;
            return build;
        });
        return;
    }
    ColliderBuild build;
    GatherColliderTriangles(pieces, build.points, build.indices);
    if (build.indices.size() >= 3) PrepareColliderShape(pieces, scale, build.shape, build.boxes, build.shapeTriangles);
    build.scale = scale;
    AddColliderObject(std::move(build));
}

void BuildingAssembly::CollectColliders()
{
    if (!m_colliderJob.valid() || m_colliderJob.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    ColliderBuild build;
    try { build = m_colliderJob.get(); }
    catch (const std::exception& failure)
    {
        std::fprintf(stderr, "[Buildings] %s colliders: %s\n", Owner ? Owner->name.c_str() : "?", failure.what());
        return;
    }
    // Asked for again or cleared meanwhile: not this one.
    if (m_colliderJobGeneration != m_colliderGeneration || m_farDrawn || !Owner || !Owner->GetScene()) return;
    AddColliderObject(std::move(build));
}

void BuildingAssembly::AddColliderObject(ColliderBuild&& build)
{
    if (build.indices.size() < 3) return;
    if (!build.mesh) build.mesh = PrepareColliderMesh(build.points, build.indices);   // made in place
    auto prepared = std::static_pointer_cast<PreparedColliderMesh>(build.mesh);
    if (!prepared) return;
    auto* scene = Owner->GetScene();
    auto* object = scene->AddObject(Owner->name + " colliders");
    object->runtimeOnly = true;
    scene->SetParentLocal(object, Owner);
    m_statistics.colliderTriangles = build.indices.size() / 3;
    m_statistics.colliderBoxes = build.boxes;
    auto* mesh = object->AddComponent<Mesh>();
    mesh->SetPreparedIndexedGeometry(std::move(prepared->vertices), std::move(prepared->indices), prepared->bounds);
    mesh->SetAnimationVisible(false);   // collision only, never drawn
    auto* collider = object->AddComponent<MeshObjectCollider>();
    collider->convex = false;
    if (build.shape)
        collider->SetPreparedTriangleShape(std::move(build.shape), mesh, mesh->GetAuthoredGeometryRevision(), build.scale);
    auto* body = object->AddComponent<RigidBody>();
    body->bodyType = "Static";
    body->useGravity = false;
    body->friction = .9f;
    body->restitution = 0.f;
    m_collision = scene->GetObjectId(object);
    std::fprintf(stderr, "[Buildings] %s: colliders, %zu triangles (shape: %zu boxes, %zu triangles)\n",
        Owner->name.c_str(), m_statistics.colliderTriangles, build.boxes, build.shapeTriangles);
}

JsonValue BuildingAssembly::Serialize() const
{
    JsonValue out = Component::Serialize();
    out.Set("kit", JsonValue(kitAsset));
    if (!groundRole.empty()) out.Set("groundRole", JsonValue(groundRole));
    if (!groundFloorKit.empty()) out.Set("groundFloorKit", JsonValue(groundFloorKit));
    if (!floorKit.empty()) out.Set("floorKit", JsonValue(floorKit));
    if (!extra.empty()) out.Set("extra", JsonValue(extra));
    if (!choices.empty())
    {
        JsonValue list = JsonValue::MakeArray(choices.size());
        for (const auto& [role, option] : choices)
            list.Push(JsonValue::MakeObject().Set("role", JsonValue(role)).Set("option", JsonValue(option)));
        out.Set("choices", std::move(list));
    }
    if (!overrides.empty())
    {
        JsonValue list = JsonValue::MakeArray(overrides.size());
        for (const auto& entry : overrides)
            list.Push(JsonValue::MakeObject().Set("face", JsonValue(entry.face))
                .Set("column", JsonValue(entry.column)).Set("floor", JsonValue(entry.floor))
                .Set("module", JsonValue(entry.module)));
        out.Set("overrides", std::move(list));
    }
    if (!breaches.empty())
    {
        JsonValue list = JsonValue::MakeArray(breaches.size());
        for (const auto& breach : breaches)
            list.Push(JsonValue::MakeObject().Set("face", JsonValue(breach.face))
                .Set("column", JsonValue(breach.column)).Set("floor", JsonValue(breach.floor))
                .Set("columns", JsonValue(breach.columns)).Set("floors", JsonValue(breach.floors))
                .Set("depth", JsonValue(breach.depth)));
        out.Set("breaches", std::move(list));
    }
    if (!bayOverlays.empty())
    {
        JsonValue list = JsonValue::MakeArray(bayOverlays.size());
        for (const auto& entry : bayOverlays)
            list.Push(JsonValue::MakeObject().Set("face", JsonValue(entry.face))
                .Set("column", JsonValue(entry.column)).Set("floor", JsonValue(entry.floor))
                .Set("name", JsonValue(entry.name)));
        out.Set("bayOverlays", std::move(list));
    }
    if (!groundLine.empty())
    {
        // Flat x, z, height triples.
        JsonValue list = JsonValue::MakeArray(groundLine.size() * 3);
        for (const auto& point : groundLine) list.Push(JsonValue(point.x)).Push(JsonValue(point.z)).Push(JsonValue(point.y));
        out.Set("groundLine", std::move(list));
    }
    if (!tiers.empty())
    {
        // Points as flat x, z lists (cm-exact numbers as written).
        const auto points = [](const std::vector<glm::vec2>& ring) {
            JsonValue list = JsonValue::MakeArray(ring.size() * 2);
            for (const auto& point : ring) list.Push(JsonValue(point.x)).Push(JsonValue(point.y));
            return list;
        };
        JsonValue list = JsonValue::MakeArray(tiers.size());
        for (const auto& tier : tiers)
        {
            JsonValue entry = JsonValue::MakeObject();
            entry.Set("from", JsonValue(tier.fromFloor)).Set("outline", points(tier.outline));
            if (!tier.edges.empty())
            {
                JsonValue kinds = JsonValue::MakeArray(tier.edges.size());
                for (int kind : tier.edges) kinds.Push(JsonValue(kind));
                entry.Set("edges", std::move(kinds));
            }
            if (!tier.courts.empty())
            {
                JsonValue courts = JsonValue::MakeArray(tier.courts.size());
                for (const auto& court : tier.courts) courts.Push(JsonValue::MakeObject().Set("outline", points(court)));
                entry.Set("courts", std::move(courts));
            }
            list.Push(std::move(entry));
        }
        out.Set("tiers", std::move(list));
    }
    // The interior's hand edits (points as x, z).
    if (!roomTypes.empty())
    {
        JsonValue list = JsonValue::MakeArray(roomTypes.size());
        for (const auto& entry : roomTypes)
            list.Push(JsonValue::MakeObject().Set("floor", JsonValue(entry.floor)).Set("room", JsonValue(entry.room))
                .Set("kind", JsonValue(entry.type)));   // not "type": the XML scene file reads that as an element type
        out.Set("roomTypes", std::move(list));
    }
    if (!pieceEdits.empty())
    {
        JsonValue list = JsonValue::MakeArray(pieceEdits.size());
        for (const auto& entry : pieceEdits)
        {
            JsonValue item = JsonValue::MakeObject();
            item.Set("floor", JsonValue(entry.floor)).Set("room", JsonValue(entry.room))
                .Set("piece", JsonValue(entry.piece));
            if (entry.remove) item.Set("remove", JsonValue(true));
            if (!entry.prop.empty()) item.Set("prop", JsonValue(entry.prop));
            if (entry.moved)
                item.Set("moved", JsonValue(true)).Set("x", JsonValue(entry.at.x)).Set("z", JsonValue(entry.at.y))
                    .Set("yaw", JsonValue(entry.yaw));
            list.Push(std::move(item));
        }
        out.Set("pieceEdits", std::move(list));
    }
    if (!doorStates.empty())
    {
        JsonValue list = JsonValue::MakeArray(doorStates.size());
        for (const auto& state : doorStates)
            list.Push(JsonValue::MakeObject().Set("door", JsonValue(state.door)).Set("open", JsonValue(state.open)));
        out.Set("doorStates", std::move(list));
    }
    if (!addedProps.empty())
    {
        JsonValue list = JsonValue::MakeArray(addedProps.size());
        for (const auto& entry : addedProps)
            list.Push(JsonValue::MakeObject().Set("floor", JsonValue(entry.floor)).Set("prop", JsonValue(entry.prop))
                .Set("x", JsonValue(entry.at.x)).Set("z", JsonValue(entry.at.y)).Set("yaw", JsonValue(entry.yaw)));
        out.Set("addedProps", std::move(list));
    }
    return out;
}

void BuildingAssembly::Deserialize(const JsonValue& value)
{
    Component::Deserialize(value);
    if (value.Has("kit")) kitAsset = Text(value, "kit");
    groundRole = Text(value, "groundRole");
    groundFloorKit = Text(value, "groundFloorKit");
    floorKit = Text(value, "floorKit");
    extra = Text(value, "extra");
    choices.clear();
    const auto& list = value["choices"];
    for (size_t i = 0; i < list.ArraySize(); ++i)
    {
        const auto& entry = list.ArrayAt(i);
        if (const std::string role = Text(entry, "role"); !role.empty() && entry["option"].IsNumber())
            choices[role] = entry["option"].AsInt();
    }
    overrides.clear();
    const auto& bays = value["overrides"];
    for (size_t i = 0; i < bays.ArraySize(); ++i)
    {
        const auto& entry = bays.ArrayAt(i);
        overrides.push_back({entry["face"].IsNumber() ? entry["face"].AsInt() : 0,
            entry["column"].IsNumber() ? entry["column"].AsInt() : 0,
            entry["floor"].IsNumber() ? entry["floor"].AsInt() : 0, Text(entry, "module")});
    }
    breaches.clear();
    const auto& broken = value["breaches"];
    for (size_t i = 0; i < broken.ArraySize(); ++i)
    {
        const auto& entry = broken.ArrayAt(i);
        BuildingAssemblySpec::Breach breach;
        if (entry["face"].IsNumber()) breach.face = entry["face"].AsInt();
        if (entry["column"].IsNumber()) breach.column = entry["column"].AsInt();
        if (entry["floor"].IsNumber()) breach.floor = entry["floor"].AsInt();
        if (entry["columns"].IsNumber()) breach.columns = entry["columns"].AsInt();
        if (entry["floors"].IsNumber()) breach.floors = entry["floors"].AsInt();
        if (entry["depth"].IsNumber()) breach.depth = entry["depth"].AsFloat();
        breaches.push_back(breach);
    }
    bayOverlays.clear();
    const auto& laid = value["bayOverlays"];
    for (size_t i = 0; i < laid.ArraySize(); ++i)
    {
        const auto& entry = laid.ArrayAt(i);
        if (const std::string name = Text(entry, "name"); !name.empty())
            bayOverlays.push_back({entry["face"].IsNumber() ? entry["face"].AsInt() : 0,
                entry["column"].IsNumber() ? entry["column"].AsInt() : 0,
                entry["floor"].IsNumber() ? entry["floor"].AsInt() : 0, name});
    }
    groundLine.clear();
    const auto& line = value["groundLine"];
    for (size_t k = 0; k + 2 < line.ArraySize(); k += 3)
        groundLine.emplace_back(line.ArrayAt(k).AsFloat(), line.ArrayAt(k + 2).AsFloat(), line.ArrayAt(k + 1).AsFloat());
    tiers.clear();
    const auto points = [](const JsonValue& list) {
        std::vector<glm::vec2> ring;
        for (size_t k = 0; k + 1 < list.ArraySize(); k += 2)
            ring.emplace_back(list.ArrayAt(k).AsFloat(), list.ArrayAt(k + 1).AsFloat());
        return ring;
    };
    const auto& tierList = value["tiers"];
    for (size_t i = 0; i < tierList.ArraySize(); ++i)
    {
        const auto& entry = tierList.ArrayAt(i);
        BuildingTier tier;
        tier.fromFloor = entry["from"].IsNumber() ? entry["from"].AsInt() : 0;
        tier.outline = points(entry["outline"]);
        for (size_t k = 0; k < entry["edges"].ArraySize(); ++k)
            tier.edges.push_back(entry["edges"].ArrayAt(k).IsNumber() ? entry["edges"].ArrayAt(k).AsInt() : EdgeRear);
        for (size_t k = 0; k < entry["courts"].ArraySize(); ++k)
            tier.courts.push_back(points(entry["courts"].ArrayAt(k)["outline"]));
        if (tier.outline.size() >= 3) tiers.push_back(std::move(tier));
    }
    const auto number = [](const JsonValue& entry, const char* key) {
        return entry[key].IsNumber() ? entry[key].AsInt() : 0;
    };
    const auto real = [](const JsonValue& entry, const char* key) {
        return entry[key].IsNumber() ? entry[key].AsFloat() : 0.f;
    };
    const auto flag = [](const JsonValue& entry, const char* key) {
        return entry[key].IsBool() ? entry[key].AsBool() : entry[key].IsString() && entry[key].AsString() == "true";
    };
    roomTypes.clear();
    for (size_t i = 0; i < value["roomTypes"].ArraySize(); ++i)
    {
        const auto& entry = value["roomTypes"].ArrayAt(i);
        if (const std::string type = Text(entry, "kind"); !type.empty())
            roomTypes.push_back({number(entry, "floor"), number(entry, "room"), type});
    }
    pieceEdits.clear();
    for (size_t i = 0; i < value["pieceEdits"].ArraySize(); ++i)
    {
        const auto& entry = value["pieceEdits"].ArrayAt(i);
        BuildingAssemblySpec::PieceEdit edit;
        edit.floor = number(entry, "floor");
        edit.room = number(entry, "room");
        edit.piece = number(entry, "piece");
        edit.remove = flag(entry, "remove");
        edit.prop = Text(entry, "prop");
        edit.moved = flag(entry, "moved");
        edit.at = {real(entry, "x"), real(entry, "z")};
        edit.yaw = real(entry, "yaw");
        pieceEdits.push_back(std::move(edit));
    }
    doorStates.clear();
    for (size_t i = 0; i < value["doorStates"].ArraySize(); ++i)
    {
        const auto& entry = value["doorStates"].ArrayAt(i);
        if (const std::string door = Text(entry, "door"); !door.empty()) doorStates.push_back({door, real(entry, "open")});
    }
    addedProps.clear();
    for (size_t i = 0; i < value["addedProps"].ArraySize(); ++i)
    {
        const auto& entry = value["addedProps"].ArrayAt(i);
        if (const std::string prop = Text(entry, "prop"); !prop.empty())
            addedProps.push_back({number(entry, "floor"), prop, {real(entry, "x"), real(entry, "z")}, real(entry, "yaw")});
    }
    m_built = 0;
    m_boundsRadius = -1.f;
    if (Owner && Owner->GetScene()) DeferGraphicsPreparation(Owner->GetScene()->GetGraphicsProvider());
}

bool BuildingAssembly::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    bool changed = false;
    // Kit: the kits under Assets/Buildings/Kits (or a path typed in).
    {
        auto kits = KitPaths();
        if (std::find(kits.begin(), kits.end(), kitAsset) == kits.end()) kits.insert(kits.begin(), kitAsset);
        std::vector<std::string> labels;
        int current = 0;
        for (size_t i = 0; i < kits.size(); ++i)
        {
            const auto definition = LoadBuildingKit(kits[i]);
            labels.push_back(definition && !definition->name.empty() ? definition->name : kits[i]);
            if (kits[i] == kitAsset) current = static_cast<int>(i);
        }
        std::vector<const char*> items;
        for (const auto& label : labels) items.push_back(label.c_str());
        if (ui.Combo("Kit", &current, items.data(), static_cast<int>(items.size())))
        {
            kitAsset = kits[size_t(current)];
            choices.clear();   // option indices belong to the old kit
            changed = true;
        }
        ui.Tooltip(kitAsset.c_str());
    }
    changed |= Component::DrawProperties(ui);
    if (!tiers.empty())
    {
        // An outline building: width and depth are not used.
        std::string text;
        for (size_t i = 0; i < tiers.size(); ++i)
            text += (i ? ", " : "") + std::to_string(tiers[i].outline.size()) + " points from floor " +
                std::to_string(tiers[i].fromFloor) +
                (tiers[i].courts.empty() ? "" : " (" + std::to_string(tiers[i].courts.size()) + " courts)");
        ui.ValueLabel("Outline", text.c_str());
        ui.Tooltip("Tiers of an outline building (faces: tier x 100 + edge). Width and depth are not used.");
        if (ui.Button("Use width and depth"))
        {
            tiers.clear();
            changed = true;
        }
        ui.Tooltip("Drop the outline: the building becomes the rectangle of width and depth.");
    }
    const auto kit = Kit();
    if (!kit)
    {
        ui.ColoredLabel(("Kit: " + (m_error.empty() ? std::string("cannot read ") + kitAsset : m_error)).c_str(),
            Engine::Core::InspectorColor{1.f, .45f, .4f, 1.f});
        if (changed) Rebuild();
        return changed;
    }
    // Ground bays (masonry kits) and extra.
    if (!kit->IsTower())
    {
        std::vector<std::string> roles{""};
        for (const auto& [role, mesh] : kit->modules)
            if (role.rfind("ground.", 0) == 0 && role != "ground.entrance") roles.push_back(role);
        int current = 0;
        std::vector<std::string> labels;
        for (size_t i = 0; i < roles.size(); ++i)
        {
            labels.push_back(roles[i].empty() ? "Kit's (" + kit->groundDefault + ")" : roles[i]);
            if (roles[i] == groundRole) current = static_cast<int>(i);
        }
        std::vector<const char*> items;
        for (const auto& label : labels) items.push_back(label.c_str());
        if (ui.Combo("Ground bays", &current, items.data(), static_cast<int>(items.size())))
        {
            groundRole = roles[size_t(current)];
            changed = true;
        }
        ui.Tooltip("The ground floor's bays beside the entrance.");
    }
    {
        std::vector<std::string> extras{""};
        if (kit->IsTower()) extras.push_back("Antenna");
        else extras.insert(extras.end(), {"Scaffolding", "Wall lamps"});
        int current = 0;
        for (size_t i = 0; i < extras.size(); ++i) if (extras[i] == extra) current = static_cast<int>(i);
        std::vector<const char*> items;
        for (const auto& label : extras) items.push_back(label.empty() ? "None" : label.c_str());
        if (ui.Combo("Extra", &current, items.data(), static_cast<int>(items.size())))
        {
            extra = extras[size_t(current)];
            changed = true;
        }
    }
    // The interior as built: the building's own, or the kit's default (-1).
    {
        static const char* names[] = {"None (shell)", "Floors", "Floors + core", "Modular"};
        const int built = std::clamp(BuiltInterior(), 0, 3);
        const std::string text = std::string(names[built]) + (interior < 0 ? " (the kit's default)" : " (this building's)");
        ui.ValueLabel("Interior now", text.c_str());
        ui.Tooltip("Interior -1 takes the facade kit's default (kit.json \"interior\"); 0-3 set this building's own "
            "(a hero building, or one set back to the shell).");
    }
    // Modular interior: the floor kits (the kit's for its land use, or one chosen).
    if (BuiltInterior() == InteriorModular)
    {
        const auto floorKits = KitPaths("FloorKits", "floorkit.json");
        const auto pick = [&](const char* label, std::string& path, const std::string& kits, const char* tooltip) {
            std::vector<std::string> paths{""};
            const auto own = LoadBuildingFloorKit(kits);
            std::vector<std::string> labels{"Kit's (" + (own ? own->name : kits.empty() ? std::string("none") : kits) + ")"};
            int current = 0;
            for (const auto& candidate : floorKits)
            {
                const auto definition = LoadBuildingFloorKit(candidate);
                paths.push_back(candidate);
                labels.push_back(definition && !definition->name.empty() ? definition->name : candidate);
                if (candidate == path) current = static_cast<int>(paths.size()) - 1;
            }
            if (!path.empty() && current == 0)
            {
                paths.push_back(path);
                labels.push_back(path + " (missing)");
                current = static_cast<int>(paths.size()) - 1;
            }
            std::vector<const char*> items;
            for (const auto& entry : labels) items.push_back(entry.c_str());
            if (ui.Combo(label, &current, items.data(), static_cast<int>(items.size())))
            {
                path = paths[size_t(current)];
                changed = true;
            }
            ui.Tooltip(tooltip);
        };
        pick("Ground floor kit", groundFloorKit, kit->groundFloorKit,
            "What furnishes the ground floor (shop, lobby, apartments...). Kit's: the facade kit's land use.");
        pick("Floor kit", floorKit, kit->upperFloorKit,
            "What furnishes the floors above the ground floor. Kit's: the facade kit's land use.");
    }
    // Options: one combo per role that has them.
    if (!kit->options.empty() && ui.CollapsingHeader("Options", true))
    {
        const auto spec = Spec();
        for (const auto& [role, options] : kit->options)
        {
            ui.PushId(role.c_str());
            std::vector<std::string> labels{"By seed"};
            for (const auto& option : options) labels.push_back(option.name);
            std::vector<const char*> items;
            for (const auto& label : labels) items.push_back(label.c_str());
            const auto found = choices.find(role);
            int current = found == choices.end() || found->second < 0 ? 0 :
                std::min(found->second, static_cast<int>(options.size()) - 1) + 1;
            const auto slot = kit->slotNames.find(role);
            const std::string label = slot == kit->slotNames.end() ? role : slot->second;
            if (ui.Combo(label.c_str(), &current, items.data(), static_cast<int>(items.size())))
            {
                if (current == 0) choices.erase(role);
                else choices[role] = current - 1;
                changed = true;
            }
            if (current == 0)
                if (const int chosen = ChosenBuildingOption(*kit, spec, role); chosen >= 0)
                    ui.ValueLabel("Now", options[size_t(chosen)].name.c_str());
            ui.PopId();
        }
    }
    // Bay overrides: a bay (face, column along it, floor its module starts on) shows its own module.
    if (ui.CollapsingHeader("Bay overrides", false))
    {
        ui.DisabledLabel("Faces: 0 front, 1 right, 2 back, 3 left (a setback tower's: 4-7). Floor 0 is the "
            "ground floor; the crown is on the floor above the top one.");
        int remove = -1;
        for (size_t i = 0; i < overrides.size(); ++i)
        {
            auto& entry = overrides[i];
            ui.PushId(static_cast<const void*>(&entry));
            ui.Separator();
            changed |= ui.SliderInt("Face", &entry.face, 0, kit->IsTower() ? 7 : 3);
            changed |= ui.SliderInt("Column", &entry.column, 0, 64);
            changed |= ui.SliderInt("Floor", &entry.floor, 0, std::max(1, floors));
            // Modules of every role and option, plus "Remove the bay".
            std::vector<std::string> meshes{""};
            std::vector<std::string> labels{"Remove the bay"};
            for (const auto& [role, mesh] : kit->modules)
                for (const auto& option : kit->Choices(role))
                {
                    meshes.push_back(option.asset);
                    labels.push_back(role + (option.name == "Original" ? "" : " - " + option.name));
                }
            int current = 0;
            for (size_t m = 0; m < meshes.size(); ++m) if (meshes[m] == entry.module) current = static_cast<int>(m);
            std::vector<const char*> items;
            for (const auto& label : labels) items.push_back(label.c_str());
            if (ui.Combo("Module", &current, items.data(), static_cast<int>(items.size())))
            {
                entry.module = meshes[size_t(current)];
                changed = true;
            }
            if (ui.Button("Remove override")) remove = static_cast<int>(i);
            ui.PopId();
        }
        if (remove >= 0)
        {
            overrides.erase(overrides.begin() + remove);
            changed = true;
        }
        if (ui.Button("Add bay override"))
        {
            overrides.push_back({FaceFront, 0, 1, kit->Module("floor.window")});
            changed = true;
        }
    }
    // Breaches: sections broken out of the building (walls, the floors behind, the rooms on them).
    if (ui.CollapsingHeader("Breaches", false))
    {
        ui.DisabledLabel("A section broken away: the wall's bays from Column and Floor (0: the ground floor, a "
            "way in), and behind them the floors cut back by Depth at the top storey, less below. The stairs "
            "stay; fallen slabs lean between ledges that are long enough.");
        int remove = -1;
        for (size_t i = 0; i < breaches.size(); ++i)
        {
            auto& breach = breaches[i];
            ui.PushId(static_cast<const void*>(&breach));
            ui.Separator();
            changed |= ui.SliderInt("Face", &breach.face, 0, kit->IsTower() ? 7 : 3);
            changed |= ui.SliderInt("Column", &breach.column, 0, 64);
            changed |= ui.SliderInt("Floor", &breach.floor, 0, std::max(1, floors - 1));
            changed |= ui.SliderInt("Bays wide", &breach.columns, 1, 16);
            changed |= ui.SliderInt("Storeys high", &breach.floors, 1, std::max(1, floors));
            changed |= ui.SliderFloat("Depth (m)", &breach.depth, 0.f, 20.f);
            if (ui.Button("Remove breach")) remove = static_cast<int>(i);
            ui.PopId();
        }
        if (remove >= 0)
        {
            breaches.erase(breaches.begin() + remove);
            changed = true;
        }
        if (ui.Button("Add breach"))
        {
            breaches.push_back({});
            changed = true;
        }
    }
    if (!bayOverlays.empty() && ui.CollapsingHeader("Bay overlays", false))
    {
        int remove = -1;
        for (size_t i = 0; i < bayOverlays.size(); ++i)
        {
            const auto& entry = bayOverlays[i];
            ui.PushId(static_cast<const void*>(&entry));
            const std::string label = entry.name + ": " + FaceName(entry.face) + " " + std::to_string(entry.column) +
                ", floor " + std::to_string(entry.floor) +
                (kit->overlayChoices.count(entry.name) ? "" : " (not in this kit)");
            ui.Label(label.c_str());
            ui.SameLine();
            if (ui.Button("x")) remove = static_cast<int>(i);
            ui.PopId();
        }
        if (remove >= 0)
        {
            bayOverlays.erase(bayOverlays.begin() + remove);
            changed = true;
        }
        ui.DisabledLabel("Lay overlays on bays with the Scene View building tool (B).");
    }
    char status[160];
    std::snprintf(status, sizeof(status), "%zu modules, %zu draws%s", m_statistics.placements,
        m_statistics.parts, m_statistics.shared ? " (shared)" : "");
    if (m_statistics.colliderTriangles)
        std::snprintf(status + std::strlen(status), sizeof(status) - std::strlen(status), ", %zu collider triangles (%zu pieces as boxes)",
            m_statistics.colliderTriangles, m_statistics.colliderBoxes);
    if (m_statistics.doors)
        std::snprintf(status + std::strlen(status), sizeof(status) - std::strlen(status), ", %zu doors",
            m_statistics.doors);
    ui.ValueLabel("Assembled", status);
    if (BuiltInterior() != InteriorNone && Owner && Owner->GetScene() && Owner->GetScene()->HasStarted())
    {
        std::string now = !(interiorDistance > 0.f) ? "always built" : m_interiorOpen
            ? (m_collidersOpen ? "built, with colliders" : "built") : "not built (out of view or too far)";
        const auto floorsText = [](glm::ivec2 range) {
            return range == AllFloors() ? std::string("all floors") : range.x > range.y ? std::string("no floors")
                : "floors " + std::to_string(range.x) + "-" + std::to_string(range.y);
        };
        if (m_interiorOpen) now += "; furnished: " + floorsText(m_furnishedFloors);
        if (m_collidersOpen) now += "; colliders: " + floorsText(m_colliderFloors);
        ui.ValueLabel("Furnishings now", now.c_str());
        ui.Tooltip("Running: the rooms are always built; their furniture only where the camera could look in "
            "(Interior distance).");
    }
    if (HasInteriorEdits())
    {
        char edits[128];
        std::snprintf(edits, sizeof(edits), "%zu room types, %zu pieces changed, %zu props added", roomTypes.size(),
            pieceEdits.size(), addedProps.size());
        ui.ValueLabel("Interior edits", edits);
        if (ui.Button("Clear interior edits"))
        {
            roomTypes.clear();
            pieceEdits.clear();
            addedProps.clear();
            changed = true;
        }
        ui.Tooltip("Back to the floor kits' layout (edit the interior in the Scene View: select the building, I).");
    }
    // Doors set by hand (select a door in the Scene View and change its Door's open, or here).
    if (!doorStates.empty() && ui.CollapsingHeader("Doors", false))
    {
        ui.DisabledLabel("Doors whose state was set by hand (i.floor.room.piece: the interior's; k.face.column.floor.n: "
            "the kit's). The rest follow Door open share by seed.");
        int remove = -1;
        for (size_t i = 0; i < doorStates.size(); ++i)
        {
            auto& state = doorStates[i];
            ui.PushId(static_cast<const void*>(&state));
            changed |= ui.SliderFloat(state.door.c_str(), &state.open, 0.f, 1.f);
            ui.SameLine();
            if (ui.Button("x")) remove = static_cast<int>(i);
            ui.PopId();
        }
        if (remove >= 0)
        {
            doorStates.erase(doorStates.begin() + remove);
            changed = true;
        }
    }
    if (!m_error.empty()) ui.ColoredLabel(m_error.c_str(), Engine::Core::InspectorColor{1.f, .45f, .4f, 1.f});
    if (ui.Button("Reload kit"))
    {
        std::string error;
        if (!LoadBuildingKit(kitAsset, &error, true)) m_error = error;
        else if (BuiltInterior() == InteriorModular)
            for (const auto& path : {groundFloorKit.empty() ? kit->groundFloorKit : groundFloorKit,
                     floorKit.empty() ? kit->upperFloorKit : floorKit})
                if (!path.empty() && !LoadBuildingFloorKit(path, &error, true)) m_error = error;
        changed = true;
    }
    ui.Tooltip("Read the kit file (and its floor kits) again (after building_kit.py wrote them).");
    if (changed) Rebuild();
    return changed;
}
}
