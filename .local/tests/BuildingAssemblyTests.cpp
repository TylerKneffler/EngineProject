// Facade kits (.md/buildings_notes.md "Putting a building together" 4): the
// engine-side assembler (AssembleBuilding, a port of tools/building_kit.py's
// assemble / assemble_tower) and the BuildingAssembly component that holds a
// building's settings. Checks the layout against the Python reference (bays,
// entrance, floors, crown, fire escapes, sides, back, roof), options by choice
// and by seed, bay overrides (replace, remove, overlays untouched), a setback
// tower's blocks, and the settings through a scene save and load.
#include "Core/Components/Buildings/BuildingAssembler.h"
#include "Core/Components/Buildings/BuildingArchive.h"
#include "Core/Components/Buildings/BuildingAssembly.h"
#include "Core/Components/Buildings/BuildingFarMesh.h"
#include "Core/Components/Terrain/Terrain.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Terrain/Objects/TerrainObjectArchive.h"
#include "Core/Components/Terrain/Objects/TerrainObjectLayer.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Terrain/Objects/SharedPrefabParts.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Physics/Physics.h"
#include "Core/Components/Physics/MeshObjectCollider.h"
#include <glm/gtc/matrix_transform.hpp>
#include "Core/Serialization/SceneSerializer.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <map>
#include <string>

using namespace Engine::Components;

namespace
{
int g_failures = 0;
void RequireAt(bool condition, const char* text, int line)
{
    if (condition) return;
    std::cerr << "BuildingAssembly failed at line " << line << ": " << text << '\n';
    ++g_failures;
}
#define Require(condition) RequireAt((condition), #condition, __LINE__)

bool Near(float a, float b, float tolerance = 1.e-4f) { return std::abs(a - b) <= tolerance; }
bool Near(glm::vec3 a, glm::vec3 b) { return Near(a.x, b.x) && Near(a.y, b.y) && Near(a.z, b.z); }

size_t Count(const std::vector<BuildingModulePlacement>& placements, const std::string& role)
{
    return size_t(std::count_if(placements.begin(), placements.end(),
        [&](const BuildingModulePlacement& placement) { return placement.role == role; }));
}

const BuildingModulePlacement* Bay(const std::vector<BuildingModulePlacement>& placements, int face, int column,
    int floor)
{
    for (const auto& placement : placements)
        if (!placement.overlay && placement.face == face && placement.column == column && placement.floor == floor)
            return &placement;
    return nullptr;
}

void TestTenement()
{
    const auto kit = LoadBuildingKit("Assets/Buildings/Kits/BrickTenement/kit.json");
    Require(kit != nullptr);
    if (!kit) return;
    Require(!kit->IsTower());
    Require(!kit->Prop("roof_slab").empty());
    BuildingAssemblySpec spec;   // 7.6 m: 4 bays of 1.9 m, 5 floors (Kit row's first tenement)
    spec.width = 7.6f;
    spec.depth = 22.f;
    spec.floors = 5;
    spec.seed = 1;
    spec.choices = {{"floor.window", 0}, {"ground.shop", 0}, {"crown.cornice", 0}};
    const auto placements = AssembleBuilding(*kit, spec);
    // The rectangle as a four-edge outline (one assembler path): 4 x (ground + 4 floors +
    // cornice) front, fire escape on 4 floors, 2 party walls (plain, not bays), 4 x 5 back
    // windows under a plain parapet, the roof's triangles, then 0-2 roof props by seed.
    Require(Count(placements, "ground.entrance") == 1);
    Require(Count(placements, "ground.shop") == 3);
    Require(Count(placements, "crown.cornice") == 4);
    // Fire escapes come by the kit's overlay rule (chance per seed, mostly at the back):
    // none, or one run up the 4 upper floors.
    Require(Count(placements, "overlay.fire_escape") == 0 || Count(placements, "overlay.fire_escape") == 4);
    const auto onFace = [](const std::vector<BuildingModulePlacement>& laid, int face, const std::string& role) {
        return size_t(std::count_if(laid.begin(), laid.end(), [&](const BuildingModulePlacement& placement) {
            return placement.face == face && placement.role == role;
        }));
    };
    Require(onFace(placements, FaceLeft, "floor.blind") == 1 && onFace(placements, FaceRight, "floor.blind") == 1);
    Require(onFace(placements, FaceBack, "floor.blind") == 1);   // the back's parapet
    Require(Count(placements, "floor.window") == 4 * 4 + 4 * 5);
    Require(Count(placements, "prop.roof_tri") == 2);
    const size_t props = Count(placements, "prop.water_tank") + Count(placements, "prop.bulkhead");
    Require(props <= 2);
    // The entrance is the centre bay (4 // 2), the fire escape beside it on the left.
    const auto* entrance = Bay(placements, FaceFront, 2, 0);
    Require(entrance && entrance->role == "ground.entrance" && Near(entrance->position, {3.8f, 0.f, 0.f}));
    for (const auto& placement : placements)
        if (placement.role == "overlay.fire_escape") Require(placement.column == 0 && placement.overlay);
    // Floor 2's window in bay 1: y = ground 3.6 + one floor of 3.0.
    const auto* window = Bay(placements, FaceFront, 1, 2);
    Require(window && window->role == "floor.window" && Near(window->position, {1.9f, 6.6f, 0.f}));
    const auto* crown = Bay(placements, FaceFront, 3, 5);
    Require(crown && crown->role == "crown.cornice" && Near(crown->position.y, 3.6f + 4 * 3.f));
    // The right side (a party wall: plain, column -1) faces +x (its module's +z turned to +x),
    // stretched over the depth.
    const auto* right = Bay(placements, FaceRight, -1, 0);
    Require(right && Near(right->position, {7.6f, 0.f, 0.f}));
    if (right)
    {
        const glm::vec3 out = glm::vec3(right->Matrix() * glm::vec4(0.f, 0.f, 1.f, 0.f));
        Require(Near(out, {1.f, 0.f, 0.f}));
        Require(Near(right->scale.x, 22.f / 1.9f));
    }
    // The back runs from the right end, facing -z; its ground floor stretched to the ground height.
    const auto* back = Bay(placements, FaceBack, 0, 0);
    Require(back && Near(back->position, {7.6f, 0.f, -22.f}) && Near(back->scale.y, 3.6f / 3.f));
    // Same settings, same building.
    const auto again = AssembleBuilding(*kit, spec);
    Require(again.size() == placements.size());
    for (size_t i = 0; i < std::min(again.size(), placements.size()); ++i)
        Require(again[i].mesh == placements[i].mesh && Near(again[i].position, placements[i].position));
    // Stretched bays: 9.5 m is 5 bays at 1.0 (Python round); 8.55 m is 4.5 bays -> 4 (half to even).
    spec.width = 9.5f;
    Require(Count(AssembleBuilding(*kit, spec), "crown.cornice") == 5);
    spec.width = 8.55f;
    const auto stretched = AssembleBuilding(*kit, spec);
    Require(Count(stretched, "crown.cornice") == 4);
    if (const auto* last = Bay(stretched, FaceFront, 3, 5)) Require(Near(last->scale.x, 8.55f / 7.6f));
    // A chosen ground role.
    spec.width = 7.6f;
    spec.groundRole = "ground.window";
    Require(Count(AssembleBuilding(*kit, spec), "ground.window") == 3);
    spec.groundRole.clear();

    // Options: the chosen one replaces the role's base module everywhere (front and back windows).
    const auto& sashes = kit->options.at("floor.window");
    Require(sashes.size() >= 2);
    spec.choices["floor.window"] = 1;
    const auto white = AssembleBuilding(*kit, spec);
    Require(std::count_if(white.begin(), white.end(),
        [&](const auto& placement) { return placement.mesh == sashes[1].asset; }) == 36);
    // By seed: stays put for a seed, and differs across seeds.
    spec.choices.erase("floor.window");
    std::set<int> seen;
    for (uint32_t seed = 0; seed < 32; ++seed)
    {
        spec.seed = seed;
        const int chosen = ChosenBuildingOption(*kit, spec, "floor.window");
        Require(chosen == ChosenBuildingOption(*kit, spec, "floor.window"));
        Require(chosen >= 0 && chosen < static_cast<int>(sashes.size()));
        seen.insert(chosen);
    }
    Require(seen.size() == sashes.size());

    // Bay overrides: replace a bay's module (not the fire escape over it), remove another.
    spec = {};
    spec.width = 7.6f;
    spec.depth = 22.f;
    spec.floors = 5;
    spec.seed = 1;
    spec.choices = {{"floor.window", 0}};
    const auto plain = AssembleBuilding(*kit, spec);
    const size_t before = plain.size();
    spec.overrides.push_back({FaceFront, 0, 1, kit->Module("floor.blind")});
    spec.overrides.push_back({FaceBack, 3, 4, ""});
    const auto overridden = AssembleBuilding(*kit, spec);
    Require(overridden.size() == before - 1);
    const auto* blind = Bay(overridden, FaceFront, 0, 1);
    Require(blind && blind->mesh == kit->Module("floor.blind") && blind->overridden);
    Require(Bay(overridden, FaceBack, 3, 4) == nullptr);
    Require(Count(overridden, "overlay.fire_escape") == Count(plain, "overlay.fire_escape"));
    // A bay that does not exist changes nothing.
    spec.overrides = {{FaceFront, 40, 1, kit->Module("floor.blind")}};
    Require(AssembleBuilding(*kit, spec).size() == before);

    // Bay extents (the building tool's outlines): the front's bays fill the frontage, each its floor's height.
    spec.overrides.clear();
    {
        float front = 0.f;
        for (const auto& placement : AssembleBuilding(*kit, spec))
            if (placement.face == FaceFront && placement.floor == 0 && !placement.overlay)
            {
                front += placement.size.x;
                Require(Near(placement.size.y, kit->ground));
            }
        Require(Near(front, 7.6f));
        const auto layout = AssembleBuilding(*kit, spec);
        // A party wall is plain wall, not a bay: no bay extent, the building tool does not pick it.
        const auto* side = Bay(layout, FaceLeft, -1, 0);
        Require(side && side->size.x == 0.f && Near(side->scale.y * kit->floor, 3.6f + 4 * 3.f + kit->crown * .6f));
        const auto* cornice = Bay(layout, FaceFront, 0, 5);
        Require(cornice && Near(cornice->size.y, kit->crown));
    }
    // The entrance moved to the left bay: the fire escape goes to the other side.
    spec.entranceColumn = 0;
    {
        const auto moved = AssembleBuilding(*kit, spec);
        const auto* door = Bay(moved, FaceFront, 0, 0);
        Require(door && door->role == "ground.entrance");
        Require(Count(moved, "ground.entrance") == 1);
        for (const auto& placement : moved)
            if (placement.role == "overlay.fire_escape") Require(placement.column == 2);
    }
    spec.entranceColumn = 9;   // past the last bay: the last bay
    {
        const auto last = AssembleBuilding(*kit, spec);
        const auto* door = Bay(last, FaceFront, 3, 0);
        Require(door && door->role == "ground.entrance");
    }
    spec.entranceColumn = -1;

    // A corner lot: the right side windowed (bays over its depth, floor by floor), the left still blind.
    spec.sideWindows = 2;
    {
        const auto corner = AssembleBuilding(*kit, spec);
        size_t rightWindows = 0, blinds = 0;
        for (const auto& placement : corner)
        {
            rightWindows += placement.face == FaceRight && placement.role == "floor.window";
            blinds += placement.role == "floor.blind";
        }
        Require(blinds == 3);   // the left party wall, the parapets over the right side and the back
        Require(rightWindows == size_t(std::lround(22.0 / 1.9)) * 5);   // 12 bays x 5 floors
        const auto* first = Bay(corner, FaceRight, 0, 0);
        Require(first && Near(first->position, {7.6f, 0.f, 0.f}));
    }
    spec.sideWindows = 0;

    // Bay overlays: the kit's choices fitted to their bay.
    Require(kit->overlayChoices.count("Awning") && kit->overlayChoices.count("Fire escape"));
    spec.bayOverlays = {{FaceFront, 1, 0, "Awning"}, {FaceBack, 0, 0, "Wall lamp"}, {FaceFront, 3, 1, "Fire escape"},
        {FaceFront, 0, 0, "No such overlay"}, {FaceFront, 40, 0, "Awning"}};
    {
        const auto laid = AssembleBuilding(*kit, spec);
        Require(Count(laid, "overlay.Awning") == 1 && Count(laid, "overlay.Wall lamp") == 1 &&
            Count(laid, "overlay.Fire escape") == 1);
        for (const auto& placement : laid)
        {
            if (placement.role == "overlay.Awning")
            {
                // Hangs from the ground floor's top, 0.2 m down, stretched to the 1.9 m bay.
                Require(placement.overlay && placement.column == 1 && placement.floor == 0);
                Require(Near(placement.position, {1.9f, 3.6f - .2f, 0.f}) && Near(placement.scale.x, 1.9f));
            }
            if (placement.role == "overlay.Wall lamp")
            {
                // The back (yaw 180 degrees) from its right end: half the 1.9 m bay along it runs to -x.
                Require(Near(placement.position.x, 7.6f - .95f) && Near(placement.position.z, -22.f) &&
                    Near(placement.scale.x, 1.f));
            }
            if (placement.role == "overlay.Fire escape")
                Require(Near(placement.position, {5.7f, 3.6f, 0.f}) && Near(placement.scale.x, 1.f));
        }
        // An overlay stays when an override removes its bay's module.
        spec.overrides = {{FaceFront, 1, 0, ""}};
        Require(Count(AssembleBuilding(*kit, spec), "overlay.Awning") == 1);
        spec.overrides.clear();
    }
    spec.bayOverlays.clear();

    // Extras.
    spec.extra = "Scaffolding";
    Require(Count(AssembleBuilding(*kit, spec), "prop.scaffold_bay") == 4 * 5);
    spec.extra = "Wall lamps";
    Require(Count(AssembleBuilding(*kit, spec), "prop.wall_lamp") == 2);
}

void TestTower()
{
    const auto kit = LoadBuildingKit("Assets/Buildings/Kits/GlassTowerContemporary/kit.json");
    Require(kit != nullptr);
    if (!kit) return;
    Require(kit->IsTower());
    // Kit row's podium tower: 42 x 40 m, 46 floors, a 6-floor podium, 6 m setback.
    BuildingAssemblySpec spec;
    spec.width = 42.f;
    spec.depth = 40.f;
    spec.floors = 46;
    spec.podiumFloors = 6;
    spec.setback = 6.f;
    const auto placements = AssembleBuilding(*kit, spec);
    const float span = kit->bay * kit->blockBays;
    const int podiumColumns = 2 * (int(std::nearbyint(42.f / span)) + int(std::nearbyint(40.f / span)));
    const int towerColumns = 2 * (int(std::nearbyint(30.f / span)) + int(std::nearbyint(28.f / span)));
    Require(Count(placements, "ground.entrance") == 1);
    Require(Count(placements, "ground.lobby") == size_t(podiumColumns - 1));
    Require(Count(placements, "crown.parapet") == size_t(podiumColumns));
    Require(Count(placements, "crown.screen") == size_t(towerColumns));
    Require(Count(placements, "corner.outer") == 8);   // each tier's four piers
    Require(Count(placements, "prop.roof_tri") == 4);
    Require(Count(placements, "prop.rooftop_plant") == 1);
    // Podium floors 1-5: one 4-floor block and one single floor per column; tower 6-45: ten blocks of 4.
    Require(Count(placements, "floor.block4") == size_t(podiumColumns + 10 * towerColumns));
    Require(Count(placements, "floor.block1") == size_t(podiumColumns));
    // The tower is tier 1: its faces are 100-103, its first bay starting on the podium's top floor.
    const auto* towerFront = Bay(placements, BuildingTierFaces, 0, 6);
    Require(towerFront && towerFront->role == "floor.block4" && Near(towerFront->position.x, 6.f) &&
        Near(towerFront->position.z, -6.f));
    const auto* parapet = Bay(placements, FaceFront, 0, 6);
    Require(parapet && parapet->role == "crown.parapet");
    // Tower bays: a 4-floor block is 4 floors high; the entrance column can move.
    if (towerFront) Require(Near(towerFront->size.y, 4.f * kit->floor) && towerFront->size.x > 0.f);
    spec.entranceColumn = 0;
    const auto moved = AssembleBuilding(*kit, spec);
    const auto* door = Bay(moved, FaceFront, 0, 0);
    Require(door && door->role == "ground.entrance");
    spec.entranceColumn = -1;
    // Overrides saved on the old set-back block's faces (4-7) land on tier 1's.
    spec.overrides = {{5, 0, 6, ""}};
    Require(AssembleBuilding(*kit, spec).size() + 1 == placements.size() &&
        !Bay(AssembleBuilding(*kit, spec), BuildingTierFaces + 1, 0, 6));
    spec.overrides.clear();
    // Without a podium: one block, faces 0-3 only.
    spec.podiumFloors = 0;
    const auto slab = AssembleBuilding(*kit, spec);
    Require(std::none_of(slab.begin(), slab.end(), [](const auto& placement) { return placement.face > 3; }));
    spec.extra = "Antenna";
    Require(Count(AssembleBuilding(*kit, spec), "prop.antenna") == 1);
}

void TestComponentRoundTrip()
{
    Engine::Scene::Scene scene;
    auto* object = scene.AddObject("Assembled building");
    auto* building = object->AddComponent<BuildingAssembly>();
    building->kitAsset = "Assets/Buildings/Kits/Brownstone/kit.json";
    building->width = 6.3f;
    building->depth = 15.f;
    building->floors = 4;
    building->seed = 7;
    building->extra = "Wall lamps";
    building->SetEntranceColumn(0);
    Require(building->SetBayOverlay(FaceFront, 0, 0, "Awning", true));
    Require(!building->SetBayOverlay(FaceFront, 0, 0, "Awning", true));
    Require(building->SetBayOverlay(FaceFront, 1, 0, "Wall lamp", true));
    Require(building->SetBayOverlay(FaceFront, 1, 0, "Wall lamp", false));
    Require(building->HasBayOverlay(FaceFront, 0, 0, "Awning") && building->bayOverlays.size() == 1);
    building->choices["crown.cornice"] = 1;
    building->SetBayOverride(FaceFront, 1, 2, "");
    building->SetBayOverride(FaceFront, 0, 1, "Assets/Buildings/Kits/Brownstone/Modules/floor_blind.mesh");
    building->SetBayOverride(FaceFront, 1, 2, "Assets/Buildings/Kits/Brownstone/Modules/floor_blind.mesh");
    Require(building->overrides.size() == 2);
    Require(building->ClearBayOverride(FaceFront, 0, 1));
    Require(!building->ClearBayOverride(FaceFront, 0, 1));
    Require(!building->Assemble().empty());
    const std::string saved = Engine::Serialization::SceneSerializer::SaveToString(scene);
    Engine::Scene::Scene loaded;
    Require(Engine::Serialization::SceneSerializer::LoadFromString(loaded, saved));
    BuildingAssembly* copy = nullptr;
    for (auto* candidate : loaded.GetComponents<BuildingAssembly>()) copy = candidate;
    Require(copy != nullptr);
    if (!copy) return;
    Require(copy->kitAsset == building->kitAsset);
    Require(Near(copy->width, 6.3f) && Near(copy->depth, 15.f) && copy->floors == 4 && copy->seed == 7);
    Require(copy->extra == "Wall lamps");
    Require(copy->entranceColumn == 0);
    Require(copy->bayOverlays.size() == 1 && copy->HasBayOverlay(FaceFront, 0, 0, "Awning"));
    Require(copy->choices == building->choices);
    Require(copy->overrides.size() == 1 && copy->overrides[0].face == FaceFront &&
        copy->overrides[0].column == 1 && copy->overrides[0].floor == 2 &&
        copy->overrides[0].module == building->overrides[0].module);
    const auto a = building->Assemble(), b = copy->Assemble();
    Require(a.size() == b.size());
    for (size_t i = 0; i < std::min(a.size(), b.size()); ++i) Require(a[i].mesh == b[i].mesh);
    // Defaults are not written: a building without options or overrides saves no lists.
    building->choices.clear();
    building->overrides.clear();
    building->extra.clear();
    building->bayOverlays.clear();
    const auto json = building->Serialize();
    Require(!json.Has("choices") && !json.Has("overrides") && !json.Has("extra") && !json.Has("bayOverlays"));
}

// --- outline buildings (todo.md "Buildings: pieces, outlines and hollow shells" step 2) ---

using Ring = std::vector<glm::vec2>;

float Cross2(glm::vec2 a, glm::vec2 b) { return a.x * b.y - a.y * b.x; }

float Area(const Ring& ring)
{
    float area = 0.f;
    for (size_t i = 0; i < ring.size(); ++i) area += Cross2(ring[i], ring[(i + 1) % ring.size()]);
    return area * .5f;
}

glm::vec2 Ground(const glm::vec4& v) { return {v.x, v.z}; }

// A sheared piece's unit coordinates (x, z) of a ground point.
glm::vec2 Local(const BuildingModulePlacement& placement, glm::vec2 point)
{
    const glm::mat4 m = placement.Matrix();
    const glm::vec2 x = Ground(m[0]), z = Ground(m[2]), origin = Ground(m[3]);
    const float det = Cross2(x, z);
    const glm::vec2 p = point - origin;
    return {Cross2(p, z) / det, Cross2(x, p) / det};
}

bool InUnit(glm::vec2 local, float zLow, float zHigh)
{
    const float e = 1e-3f;
    return local.x >= -e && local.x <= 1.f + e && local.y >= zLow - e && local.y <= zHigh + e;
}

struct Shape { const char* name; Ring outline; std::vector<int> edges; std::vector<Ring> courts; };

// Every edge's wall covers it exactly on the ground floor (bays and plain wall, no gaps or
// overlaps); a pier on every outward corner and a crown cap where a street edge meets it; a
// filler on every inward corner holding both walls' inside ends; the roof's area the outline's.
void CheckOutline(const BuildingKitDefinition& kit, const Shape& shape)
{
    BuildingAssemblySpec spec;
    spec.floors = 4;
    spec.seed = 3;
    spec.tiers.push_back({0, shape.outline, shape.edges, shape.courts});
    const auto placements = AssembleBuilding(kit, spec);
    Require(!placements.empty());
    std::vector<int> kinds = shape.edges;
    std::vector<Ring> rings{CleanBuildingOutline(shape.outline, &kinds)};
    std::vector<std::vector<int>> ringKinds{kinds};
    for (const auto& court : shape.courts)
    {
        std::vector<int> courtKinds;
        rings.push_back(CleanBuildingOutline(court, &courtKinds, true));
        ringKinds.push_back(std::vector<int>(courtKinds.size(), EdgeRear));
    }
    const float W = kit.bay, t = kit.pieces.wall, d = kit.pieces.crownDepth;
    int face = 0, convex = 0, concave = 0, streetCaps = 0;
    for (size_t r = 0; r < rings.size(); ++r)
    {
        const Ring& ring = rings[r];
        const size_t n = ring.size();
        Require(r == 0 ? Area(ring) < 0.f : Area(ring) > 0.f);
        for (size_t i = 0; i < n; ++i, ++face)
        {
            const glm::vec2 a = ring[i], b = ring[(i + 1) % n];
            const float length = glm::length(b - a);
            const glm::vec2 dir = (b - a) / length;
            std::vector<std::pair<float, float>> spans;
            for (const auto& placement : placements)
            {
                if (placement.overlay || placement.face != face || placement.hasMatrix || placement.position.y > 1e-3f)
                    continue;
                const float along = glm::dot(glm::vec2(placement.position.x, placement.position.z) - a, dir);
                spans.emplace_back(along, along + (placement.size.x > 0.f ? placement.size.x : placement.scale.x * W));
                Require(Near(std::cos(placement.yaw), dir.x, 1e-3f) && Near(-std::sin(placement.yaw), dir.y, 1e-3f));
            }
            std::sort(spans.begin(), spans.end());
            float reached = 0.f;
            for (const auto& [from, to] : spans)
            {
                if (!Near(from, reached, 2e-3f))
                    std::cerr << "  " << shape.name << " edge " << face << ": " << from << " after " << reached << '\n';
                Require(Near(from, reached, 2e-3f));
                reached = to;
            }
            if (!Near(reached, length, 2e-3f))
                std::cerr << "  " << shape.name << " edge " << face << ": covered to " << reached << " of " << length << '\n';
            Require(Near(reached, length, 2e-3f));
            const int kind = ringKinds[r][i];
            const bool windows = std::any_of(placements.begin(), placements.end(), [&](const auto& placement) {
                return placement.face == face && placement.size.x > 0.f;
            });
            Require(windows == (kit.IsTower() || (kind != EdgeParty && length >= .85f * W)));
        }
        for (size_t i = 0; i < n; ++i)
        {
            const glm::vec2 v = ring[i];
            const glm::vec2 d1 = glm::normalize(v - ring[(i + n - 1) % n]), d2 = glm::normalize(ring[(i + 1) % n] - v);
            const glm::vec2 n1(-d1.y, d1.x), n2(-d2.y, d2.x);
            const float s = glm::dot(d1, n2);
            const auto at = [&](const std::string& role) {
                return std::find_if(placements.begin(), placements.end(), [&](const auto& placement) {
                    const glm::vec2 origin = placement.hasMatrix ? Ground(placement.Matrix()[3])
                        : glm::vec2(placement.position.x, placement.position.z);
                    return placement.role == role && glm::length(origin - v) < 1e-3f;
                });
            };
            if (s > .17f)
            {
                ++convex;
                Require(at("corner.outer") != placements.end());
                const bool street = r == 0 && (ringKinds[r][i] == EdgeStreet || ringKinds[r][(i + n - 1) % n] == EdgeStreet);
                const auto cap = std::find_if(placements.begin(), placements.end(), [&](const auto& placement) {
                    // The cap's far corner (unit 1, 1) is where the two cornices' fronts meet, off the corner.
                    if (placement.role != "crown.corner") return false;
                    const glm::mat4 m = placement.Matrix();
                    const glm::vec2 meet = Ground(m[3]) + Ground(m[0]) + Ground(m[2]);
                    return glm::length(meet - v) < 3.f * d / std::max(.2f, s) + 1e-3f &&
                        glm::length(Ground(m[3]) - v) < 3.f * d / std::max(.2f, s) + 1e-3f &&
                        Near(glm::dot(meet - v, n1), d, 1e-3f) && Near(glm::dot(meet - v, n2), d, 1e-3f);
                });
                Require((cap != placements.end()) == ((kit.IsTower() || street) && s > .2f));
                if (cap != placements.end())
                {
                    ++streetCaps;
                    Require(glm::determinant(cap->Matrix()) > 0.f);
                    // The wedge between the cornices (the corner, both cornices' outer ends, where
                    // their fronts meet) lies on the cap, which ends at the fronts' meeting point.
                    const glm::vec2 tip = v + d * glm::vec2(n2.y - n1.y, n1.x - n2.x) / Cross2(n1, n2);
                    Require(Near(glm::dot(tip - v, n1), d, 1e-3f) && Near(glm::dot(tip - v, n2), d, 1e-3f));
                    for (const glm::vec2 point : {v, v + d * n1, v + d * n2})
                        Require(InUnit(Local(*cap, point), 0.f, 1.f));
                    const glm::vec2 end = Local(*cap, tip);
                    Require(Near(end.x, 1.f, 1e-3f) && Near(end.y, 1.f, 1e-3f));
                }
            }
            else if (s < -.17f)
            {
                ++concave;
                const auto filler = at("corner.inner");
                Require(filler != placements.end());
                if (filler == placements.end()) continue;
                Require(glm::determinant(filler->Matrix()) > 0.f);
                // The two walls' inside ends at the corner lie on the filler (no gap behind the corner).
                Require(InUnit(Local(*filler, v - t * n1), -1.f, 0.f));
                Require(InUnit(Local(*filler, v - t * n2), -1.f, 0.f));
                Require(InUnit(Local(*filler, v), -1.f, 0.f));
            }
        }
    }
    Require(Count(placements, "corner.outer") == size_t(convex));
    Require(Count(placements, "corner.inner") == size_t(concave));
    Require(Count(placements, "crown.corner") == size_t(streetCaps));
    // The roof: triangles turned one way, covering the outline less its courts.
    float roof = 0.f;
    for (const auto& placement : placements)
        if (placement.role == "prop.roof_tri")
        {
            Require(glm::determinant(placement.Matrix()) > 0.f);
            roof += std::abs(Cross2(Ground(placement.Matrix()[0]), Ground(placement.Matrix()[2]))) * .5f;
        }
    float expected = -Area(rings[0]);
    for (size_t r = 1; r < rings.size(); ++r) expected -= Area(rings[r]);
    if (!Near(roof, expected, 1e-2f)) std::cerr << "  " << shape.name << " roof " << roof << " of " << expected << '\n';
    Require(Near(roof, expected, 1e-2f));
}

void TestOutlines()
{
    const auto tenement = LoadBuildingKit("Assets/Buildings/Kits/BrickTenement/kit.json");
    const auto tower = LoadBuildingKit("Assets/Buildings/Kits/GlassTowerModernist/kit.json");
    Require(tenement && tower);
    if (!tenement || !tower) return;
    Require(Near(tenement->pieces.wall, .35f) && Near(tenement->pieces.crownDepth, .55f));
    Require(!tenement->Prop("roof_tri").empty());
    const std::vector<Shape> shapes{
        {"rectangle", {{0, 0}, {7.6f, 0}, {7.6f, -22}, {0, -22}}, {EdgeStreet, EdgeParty, EdgeRear, EdgeParty}, {}},
        {"L", {{0, 0}, {12, 0}, {12, -6}, {6, -6}, {6, -14}, {0, -14}}, {EdgeStreet, EdgeStreet}, {}},
        {"U", {{0, 0}, {18, 0}, {18, -16}, {12, -16}, {12, -6}, {6, -6}, {6, -16}, {0, -16}}, {}, {}},
        {"wedge", {{0, 0}, {20, 0}, {0, -30}}, {EdgeStreet, EdgeStreet, EdgeStreet}, {}},
        {"angled", {{0, 0}, {14, 0}, {20, -6}, {20, -15}, {8, -9}, {0, -15}}, {EdgeStreet, EdgeStreet, EdgeRear}, {}},
        {"courtyard", {{0, 0}, {24, 0}, {24, -24}, {0, -24}}, {EdgeStreet, EdgeStreet, EdgeParty, EdgeStreet},
            {{{8, -8}, {16, -8}, {16, -16}, {8, -16}}}},
        // Given the other way round (and with a repeated and a straight-through point): turned, edge 0 kept.
        {"turned", {{0, 0}, {0, -14}, {6, -14}, {6, -6}, {6, -6}, {9, -6}, {12, -6}, {12, 0}},
            {EdgeStreet, EdgeRear, EdgeRear, EdgeRear, EdgeRear, EdgeRear, EdgeRear, EdgeRear}, {}},
    };
    for (const auto& shape : shapes)
    {
        CheckOutline(*tenement, shape);
        CheckOutline(*tower, shape);
    }
    // Cleaning: the turned L walks edge 0 the other way, the repeated and straight points gone.
    {
        std::vector<int> kinds{EdgeStreet, EdgeRear, EdgeRear, EdgeRear, EdgeRear, EdgeRear, EdgeRear, EdgeRear};
        const auto ring = CleanBuildingOutline(shapes.back().outline, &kinds);
        Require(ring.size() == 6 && kinds.size() == 6);
        Require(Near(glm::length(ring[0] - glm::vec2(0, -14)), 0.f) && Near(glm::length(ring[1] - glm::vec2(0, 0)), 0.f));
        Require(kinds[0] == EdgeStreet && std::count(kinds.begin(), kinds.end(), EdgeStreet) == 1);
        Require(Area(ring) < 0.f);
    }
    // The front: the entrance on edge 0, shops or windows on the other street edges; faces by edge.
    {
        BuildingAssemblySpec spec;
        spec.floors = 5;
        spec.tiers.push_back({0, {{0, 0}, {12, 0}, {12, -6}, {6, -6}, {6, -14}, {0, -14}}, {EdgeStreet, EdgeStreet}, {}});
        const auto placements = AssembleBuilding(*tenement, spec);
        Require(Count(placements, "ground.entrance") == 1);
        for (const auto& placement : placements)
            if (placement.role == "ground.entrance") Require(placement.face == 0 && placement.floor == 0);
        Require(Bay(placements, 1, 0, 0) && Bay(placements, 1, 0, 0)->role == tenement->groundDefault);
        Require(Bay(placements, 2, 0, 0) && Bay(placements, 2, 0, 0)->role == "floor.window");
        Require(Bay(placements, 0, 0, 5) && Bay(placements, 0, 0, 5)->role == "crown.cornice");
        Require(!Bay(placements, 2, 0, 5));   // rear: a plain parapet, no cornice
        // Bay overrides and overlays address outline bays as rectangle ones.
        spec.overrides.push_back({1, 0, 2, ""});
        spec.bayOverlays.push_back({1, 1, 0, "Awning"});
        const auto edited = AssembleBuilding(*tenement, spec);
        Require(Bay(placements, 1, 0, 2) && !Bay(edited, 1, 0, 2));
        Require(Count(edited, "overlay.Awning") == (tenement->overlayChoices.count("Awning") ? 1u : 0u));
    }
    // Tiers: a tower set back above a podium; the upper tier's faces are numbered from 100,
    // its walls start at its first floor.
    {
        BuildingAssemblySpec spec;
        spec.floors = 30;
        spec.tiers.push_back({0, {{0, 0}, {40, 0}, {40, -30}, {0, -30}}, {}, {}});
        spec.tiers.push_back({8, {{5, -5}, {35, -5}, {35, -25}, {20, -25}, {20, -15}, {5, -15}}, {}, {}});
        const auto placements = AssembleBuilding(*tower, spec);
        const float level8 = tower->ground + 7 * tower->floor;
        Require(Bay(placements, 0, 0, 0) && Bay(placements, 0, 0, 8) && Bay(placements, 0, 0, 8)->role == "crown.parapet");
        Require(Bay(placements, 100, 0, 8) && Near(Bay(placements, 100, 0, 8)->position.y, level8));
        Require(Bay(placements, 100, 0, 30) && Bay(placements, 100, 0, 30)->role == "crown.screen");
        Require(!Bay(placements, 0, 0, 9) && !Bay(placements, 100, 0, 7));
        bool parapet = false;
        for (const auto& placement : placements) parapet |= placement.role == "crown.parapet" && placement.face < 100;
        Require(parapet);
        Require(Count(placements, "corner.inner") == 1);   // the upper tier's L
        Require(Count(placements, "prop.rooftop_plant") == 1);
    }
}

void TestOutlineRoundTrip()
{
    Engine::Scene::Scene scene;
    auto* object = scene.AddObject("Outline building");
    auto* building = object->AddComponent<BuildingAssembly>();
    building->floors = 6;
    building->tiers.push_back({0, {{0, 0}, {24, 0}, {24, -24}, {0, -24}}, {EdgeStreet, EdgeParty, EdgeRear, EdgeStreet},
        {{{8, -8}, {16, -8}, {16, -16}, {8, -16}}}});
    building->tiers.push_back({4, {{2, -2}, {22, -2}, {22, -6}, {2, -6}}, {}, {}});
    building->interior = InteriorFloorsCore;
    const auto before = building->Assemble();
    Require(!before.empty());
    const std::string saved = Engine::Serialization::SceneSerializer::SaveToString(scene);
    if (std::getenv("PRINT_OUTLINE_XML")) std::cout << saved << std::endl;
    Engine::Scene::Scene loaded;
    Require(Engine::Serialization::SceneSerializer::LoadFromString(loaded, saved));
    BuildingAssembly* copy = nullptr;
    for (auto* candidate : loaded.GetComponents<BuildingAssembly>()) copy = candidate;
    Require(copy && copy->tiers.size() == 2);
    if (!copy || copy->tiers.size() != 2) return;
    Require(copy->tiers[0].outline.size() == 4 && copy->tiers[0].courts.size() == 1 &&
        copy->tiers[0].edges == building->tiers[0].edges && copy->tiers[1].fromFloor == 4 &&
        copy->interior == InteriorFloorsCore);
    const auto after = copy->Assemble();
    Require(after.size() == before.size());
    for (size_t i = 0; i < std::min(after.size(), before.size()); ++i)
        Require(after[i].mesh == before[i].mesh && after[i].Matrix() == before[i].Matrix());
}

// Interiors (step 3): floor slabs over the outline moved in to the walls' inside faces, less
// the courts and the core's shaft, at every floor; the core on every floor, its last the top.
float RoleArea(const std::vector<BuildingModulePlacement>& placements, const std::string& role, float y)
{
    float area = 0.f;
    for (const auto& placement : placements)
    {
        if (placement.role != role) continue;
        const glm::mat4 m = placement.Matrix();
        if (!Near(m[3].y + m[1].y, y, 1e-3f)) continue;   // the slab's top
        area += std::abs(Cross2(Ground(m[0]), Ground(m[2]))) * .5f;
    }
    return area;
}

void TestInteriors()
{
    const auto tenement = LoadBuildingKit("Assets/Buildings/Kits/BrickTenement/kit.json");
    const auto tower = LoadBuildingKit("Assets/Buildings/Kits/GlassTowerModernist/kit.json");
    Require(tenement && tower);
    if (!tenement || !tower) return;
    Require(!tenement->Prop("floor_tri").empty() && !tenement->Module("core.stair").empty() &&
        !tenement->Module("core.top").empty() && !tenement->clearGlassMaterial.empty());
    Require(Near(tenement->pieces.core.x, 2.6f) && Near(tenement->pieces.core.y, 5.6f));
    {
        const auto inset = InsetBuildingOutline({{0, 0}, {10, 0}, {10, -10}, {0, -10}}, 1.f);
        Require(inset.size() == 4 && Near(-Area(inset), 64.f, 1e-3f) && Near(glm::length(inset[0] - glm::vec2(1, -1)), 0.f));
        const auto court = InsetBuildingOutline(CleanBuildingOutline({{4, -4}, {6, -4}, {6, -6}, {4, -6}}, nullptr, true), .5f);
        Require(Near(Area(court), 9.f, 1e-3f));   // a court grows as the building's inside shrinks
        const auto wedge = InsetBuildingOutline({{0, 0}, {20, 0}, {0, -30}}, .35f);
        // A triangle moved in by d keeps (1 - d / r)^2 of its area (r its inradius: area / half perimeter).
        const float r = 300.f / ((20.f + 30.f + std::sqrt(20.f * 20.f + 30.f * 30.f)) * .5f);
        Require(Near(-Area(wedge), 300.f * (1.f - .35f / r) * (1.f - .35f / r), 1e-2f));
    }
    const Ring l{{0, 0}, {12, 0}, {12, -6}, {6, -6}, {6, -14}, {0, -14}};
    const float G = tenement->ground, F = tenement->floor, wall = tenement->pieces.wall;
    const float inside = -Area(InsetBuildingOutline(l, wall));
    BuildingAssemblySpec spec;
    spec.floors = 4;
    spec.tiers.push_back({0, l, {EdgeStreet, EdgeStreet}, {}});
    Require(Count(AssembleBuilding(*tenement, spec), "interior.floor") == 0);
    spec.interior = InteriorFloors;
    {
        const auto placements = AssembleBuilding(*tenement, spec);
        Require(Near(RoleArea(placements, "interior.floor", .02f), inside, 1e-2f));
        for (int f = 1; f < 4; ++f) Require(Near(RoleArea(placements, "interior.floor", G + (f - 1) * F), inside, 1e-2f));
        Require(Count(placements, "core.stair") == 0);
    }
    spec.interior = InteriorFloorsCore;
    {
        const auto placements = AssembleBuilding(*tenement, spec);
        Require(Count(placements, "core.stair") == 3 && Count(placements, "core.top") == 1);
        const float shaft = tenement->pieces.core.x * tenement->pieces.core.y;
        for (int f = 1; f < 4; ++f)
            Require(Near(RoleArea(placements, "interior.floor", G + (f - 1) * F), inside - shaft, 1e-2f));
        // The core inside the walls, facing the front, one per floor up from the ground.
        const auto insetRing = InsetBuildingOutline(l, wall);
        for (const auto& placement : placements)
        {
            if (placement.role.rfind("core.", 0) != 0) continue;
            const glm::mat4 m = placement.Matrix();
            const glm::vec2 o = Ground(m[3]), x = Ground(m[0]) * tenement->pieces.core.x,
                z = Ground(m[2]) * tenement->pieces.core.y;
            Require(Near(z.y, tenement->pieces.core.y, 1e-3f));   // the core's front faces the front (+z)
            for (const glm::vec2 corner : {o, o + x, o + x - z, o - z})
            {
                bool in = false;
                for (size_t i = 0, j = insetRing.size() - 1; i < insetRing.size(); j = i++)
                    if ((insetRing[i].y > corner.y) != (insetRing[j].y > corner.y) &&
                        corner.x < insetRing[j].x + (insetRing[i].x - insetRing[j].x) * (corner.y - insetRing[j].y) /
                            (insetRing[i].y - insetRing[j].y))
                        in = !in;
                Require(in);
            }
        }
    }
    // A tower: the core up through the upper tier where it fits; slabs on every floor.
    {
        BuildingAssemblySpec towerSpec;
        towerSpec.floors = 20;
        towerSpec.interior = InteriorFloorsCore;
        towerSpec.tiers.push_back({0, {{0, 0}, {40, 0}, {40, -30}, {0, -30}}, {}, {}});
        towerSpec.tiers.push_back({8, {{5, -5}, {35, -5}, {35, -25}, {5, -25}}, {}, {}});
        const auto placements = AssembleBuilding(*tower, towerSpec);
        // One flight a floor; the tall ground floor in whole flights of about a floor's height.
        const int groundFlights = tower->Module("core.flight").empty() ? 1
            : std::max(1, int(std::lround(tower->ground / tower->floor)));
        Require(groundFlights >= 1);
        Require(Count(placements, "core.stair") + Count(placements, "core.top") == size_t(19 + groundFlights));
        for (const auto& placement : placements)
            if (placement.role == "core.stair" && placement.position.y < tower->ground - 1e-3f)
                Require(Near(placement.scale.y, tower->ground / float(groundFlights) / tower->floor));
        // The slabs: the inside less the shaft, triangles never over the shaft.
        const float towerInside = -Area(InsetBuildingOutline({{0, 0}, {40, 0}, {40, -30}, {0, -30}}, tower->pieces.wall));
        const float towerShaft = tower->pieces.core.x * tower->pieces.core.y;
        const float slab = RoleArea(placements, "interior.floor", tower->ground);
        if (!Near(slab, towerInside - towerShaft, 1e-2f))
            std::cerr << "  tower slab " << slab << " of " << towerInside - towerShaft << std::endl;
        Require(Near(slab, towerInside - towerShaft, 1e-2f));
        // Every point of the floor covered once, none of the shaft (sampled on a grid).
        std::vector<std::array<glm::vec2, 3>> triangles;
        std::array<glm::vec2, 4> shaft{};
        for (const auto& placement : placements)
        {
            const glm::mat4 m = placement.Matrix();
            if (placement.role == "interior.floor" && Near(m[3].y + m[1].y, tower->ground, 1e-3f))
                triangles.push_back({Ground(m[3]), Ground(m[3]) + Ground(m[2]), Ground(m[3]) + Ground(m[0])});
            if (placement.role == "core.stair" && placement.floor == 0 && Near(m[3].y, 0.f))
            {
                const glm::vec2 o = Ground(m[3]), x = Ground(m[0]) * tower->pieces.core.x,
                    z = Ground(m[2]) * tower->pieces.core.y;
                shaft = {o, o + x, o + x - z, o - z};
            }
        }
        const auto inTriangle = [](glm::vec2 p, const std::array<glm::vec2, 3>& t) {
            const float a = Cross2(t[1] - t[0], p - t[0]), b = Cross2(t[2] - t[1], p - t[1]), c = Cross2(t[0] - t[2], p - t[2]);
            return (a <= 0.f && b <= 0.f && c <= 0.f) || (a >= 0.f && b >= 0.f && c >= 0.f);
        };
        int wrong = 0;
        for (float x = .53f; x < 40.f; x += .61f)
            for (float z = -.47f; z > -30.f; z -= .59f)
            {
                const glm::vec2 p(x, z);
                if (x < tower->pieces.wall || x > 40.f - tower->pieces.wall || z > -tower->pieces.wall ||
                    z < -30.f + tower->pieces.wall) continue;
                const bool inShaft = inTriangle(p, {shaft[0], shaft[1], shaft[2]}) || inTriangle(p, {shaft[0], shaft[2], shaft[3]});
                int covered = 0;
                for (const auto& t : triangles) covered += inTriangle(p, t) ? 1 : 0;
                if (covered != (inShaft ? 0 : 1)) ++wrong;
            }
        if (wrong) std::cerr << "  tower slab: " << wrong << " sample points covered wrongly" << std::endl;
        Require(wrong == 0);
        // Too small for a core: floors only.
        towerSpec.tiers = {{0, {{0, 0}, {6, 0}, {6, -6}, {0, -6}}, {}, {}}};
        const auto tiny = AssembleBuilding(*tower, towerSpec);
        Require(Count(tiny, "core.stair") + Count(tiny, "core.top") == 0 && Count(tiny, "interior.floor") > 0);
    }
}

// Modular interiors (step 5): floor kits furnish each floor (partitions, doors, props).
bool InRing(glm::vec2 p, const Ring& ring)
{
    bool in = false;
    for (size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++)
        if ((ring[i].y > p.y) != (ring[j].y > p.y) &&
            p.x < ring[j].x + (ring[i].x - ring[j].x) * (p.y - ring[j].y) / (ring[i].y - ring[j].y))
            in = !in;
    return in;
}

// A prop's footprint (x centred, z 0..depth) in the building's ground plane.
std::array<glm::vec2, 4> Footprint(const BuildingModulePlacement& placement)
{
    const glm::mat4 m = placement.Matrix();
    const float w = placement.size.x * .5f, d = placement.size.y;
    std::array<glm::vec2, 4> quad;
    const glm::vec3 corners[4] = {{-w, 0, 0}, {w, 0, 0}, {w, 0, d}, {-w, 0, d}};
    for (int k = 0; k < 4; ++k) quad[k] = Ground(m * glm::vec4(corners[k], 1.f));
    return quad;
}

// Whether two convex quads overlap by more than `slack` (separating axes).
bool QuadsOverlap(const std::array<glm::vec2, 4>& a, const std::array<glm::vec2, 4>& b, float slack = .01f)
{
    for (const auto* quad : {&a, &b})
        for (int k = 0; k < 4; ++k)
        {
            const glm::vec2 e = (*quad)[(k + 1) % 4] - (*quad)[k];
            const glm::vec2 axis = glm::normalize(glm::vec2(-e.y, e.x));
            float a0 = 1e9f, a1 = -1e9f, b0 = 1e9f, b1 = -1e9f;
            for (const auto& p : a) { a0 = std::min(a0, glm::dot(p, axis)); a1 = std::max(a1, glm::dot(p, axis)); }
            for (const auto& p : b) { b0 = std::min(b0, glm::dot(p, axis)); b1 = std::max(b1, glm::dot(p, axis)); }
            if (a1 <= b0 + slack || b1 <= a0 + slack) return false;
        }
    return true;
}

bool Furniture(const BuildingModulePlacement& placement) { return placement.role.rfind("interior.prop.", 0) == 0; }

// With FLOOR_PLAN_DUMP set: a floor's plan as text lines (outline, partitions, doors, prop
// footprints, the core) appended to that file, for drawing (debugging the layouts).
void DumpFloor(const std::vector<BuildingModulePlacement>& placements, const Ring& outline, int floor,
    const BuildingKitDefinition& kit, const char* name)
{
    const char* path = std::getenv("FLOOR_PLAN_DUMP");
    if (!path) return;
    std::ofstream out(path, std::ios::app);
    out << "plan " << name << " " << floor << "\n" << "outline";
    for (const auto& p : outline) out << " " << p.x << " " << p.y;
    out << "\n";
    for (const auto& placement : placements)
    {
        if (placement.floor != floor && placement.role.rfind("core.", 0) != 0) continue;
        const glm::mat4 m = placement.Matrix();
        if (placement.role == "interior.partition" || placement.role == "interior.door")
        {
                        const glm::vec2 a = Ground(m[3]), b = Ground(m * glm::vec4(1, 0, 0, 1));
            out << (placement.role == "interior.door" ? "door " : "wall ") << a.x << " " << a.y << " " << b.x << " " << b.y << "\n";
        }
        else if (Furniture(placement))
        {
            out << "prop " << placement.role.substr(14);
            for (const auto& c : Footprint(placement)) out << " " << c.x << " " << c.y;
            out << "\n";
        }
        else if (placement.role.rfind("core.", 0) == 0 && placement.floor == floor)
        {
            const glm::vec2 o = Ground(m[3]), x = Ground(m[0]) * kit.pieces.core.x, z = Ground(m[2]) * kit.pieces.core.y;
            out << "core " << o.x << " " << o.y << " " << (o + x).x << " " << (o + x).y << " " << (o + x - z).x << " "
                << (o + x - z).y << " " << (o - z).x << " " << (o - z).y << "\n";
        }
    }
}

// Every prop inside the walls, off the core's shaft and clear of the other props on its
// floor; every partition inside the walls and under the ceiling. Returns the props.
size_t CheckFurnishing(const std::vector<BuildingModulePlacement>& placements, const Ring& inside,
    const BuildingKitDefinition& kit, const char* name)
{
    std::vector<std::array<glm::vec2, 4>> shafts;
    for (const auto& placement : placements)
        if (placement.role.rfind("core.", 0) == 0 && placement.floor == 0)
        {
            const glm::mat4 m = placement.Matrix();
            const glm::vec2 o = Ground(m[3]), x = Ground(m[0]) * kit.pieces.core.x, z = Ground(m[2]) * kit.pieces.core.y;
            shafts.push_back({o, o + x, o + x - z, o - z});
        }
    size_t props = 0, outside = 0, onShaft = 0, overlapping = 0, walls = 0;
    std::vector<const BuildingModulePlacement*> furniture;
    for (const auto& placement : placements)
    {
        if (Furniture(placement))
        {
            ++props;
            furniture.push_back(&placement);
            const auto quad = Footprint(placement);
            for (const auto& corner : quad) if (!InRing(corner, inside)) ++outside;
            for (const auto& shaft : shafts) if (QuadsOverlap(quad, shaft)) ++onShaft;
        }
        if (placement.role == "interior.partition")
        {
            const glm::mat4 m = placement.Matrix();
            // Its two ends on the floor, a hair in from each (the wall's line).
            const glm::vec2 a = Ground(m * glm::vec4(.01f, 0, 0, 1)), b = Ground(m * glm::vec4(.99f, 0, 0, 1));
            const glm::vec2 mid = (a + b) * .5f;
            if (!InRing(mid, inside)) ++walls;
            for (const auto& shaft : shafts)
                if (InRing(mid, Ring(shaft.begin(), shaft.end()))) ++walls;
        }
    }
    for (size_t i = 0; i < furniture.size(); ++i)
        for (size_t k = i + 1; k < furniture.size(); ++k)
            if (furniture[i]->floor == furniture[k]->floor && QuadsOverlap(Footprint(*furniture[i]), Footprint(*furniture[k])))
                ++overlapping;
    if (outside || onShaft || overlapping || walls)
        std::cerr << "  " << name << ": " << outside << " prop corners outside, " << onShaft << " props on the core, "
                  << overlapping << " overlapping, " << walls << " partitions off the floor" << std::endl;
    Require(outside == 0 && onShaft == 0 && overlapping == 0 && walls == 0);
    return props;
}

void TestFloorKits()
{
    const auto tenement = LoadBuildingKit("Assets/Buildings/Kits/BrickTenement/kit.json");
    const auto tower = LoadBuildingKit("Assets/Buildings/Kits/GlassTowerModernist/kit.json");
    const auto loft = LoadBuildingKit("Assets/Buildings/Kits/CastIronLoft/kit.json");
    Require(tenement && tower && loft);
    if (!tenement || !tower || !loft) return;
    // Every facade kit names its land use's floor kits, and they load.
    for (const char* folder : {"BrickTenement", "Brownstone", "CastIronLoft", "GlassTowerModernist",
             "GlassTowerContemporary", "GlassResidential"})
    {
        const auto kit = LoadBuildingKit(std::string("Assets/Buildings/Kits/") + folder + "/kit.json");
        Require(kit && LoadBuildingFloorKit(kit->groundFloorKit) && LoadBuildingFloorKit(kit->upperFloorKit));
    }
    const auto apartments = LoadBuildingFloorKit(tenement->upperFloorKit);
    const auto shop = LoadBuildingFloorKit(tenement->groundFloorKit);
    Require(apartments && !apartments->open && apartments->rooms.size() >= 3 && !apartments->doorMesh.empty());
    Require(shop && shop->open && !shop->items.empty());
    if (!apartments || !shop) return;
    for (const auto& room : apartments->rooms)
        for (const auto& prop : room.props) Require(apartments->FindProp(prop.prop) != nullptr);
    Require(LoadBuildingFloorKit("") == nullptr && LoadBuildingFloorKit("Assets/Buildings/FloorKits/None/floorkit.json") == nullptr);

    // The L tenement: a shop on the ground floor, apartments above.
    const Ring l{{0, 0}, {12, 0}, {12, -6}, {6, -6}, {6, -14}, {0, -14}};
    BuildingAssemblySpec spec;
    spec.floors = 4;
    spec.seed = 21;
    spec.tiers.push_back({0, l, {EdgeStreet, EdgeStreet, EdgeRear, EdgeRear, EdgeRear, EdgeStreet}, {}});
    spec.interior = InteriorFloorsCore;
    const auto cored = AssembleBuilding(*tenement, spec);
    spec.interior = InteriorModular;
    const auto placements = AssembleBuilding(*tenement, spec);
    // Floors and core as with Floors + core, plus the furnishing.
    Require(Count(placements, "core.stair") == Count(cored, "core.stair") &&
        Count(placements, "interior.floor") == Count(cored, "interior.floor"));
    const Ring inside = InsetBuildingOutline(l, tenement->pieces.wall);
    Require(CheckFurnishing(placements, inside, *tenement, "L tenement") > 0);
    std::set<int> furnished, walled;
    for (const auto& placement : placements)
    {
        if (Furniture(placement)) furnished.insert(placement.floor);
        if (placement.role == "interior.partition") walled.insert(placement.floor);
        // The ground floor is the shop (no partitions), the floors above apartments.
        if (Furniture(placement) && placement.floor == 0) Require(shop->FindProp(placement.role.substr(14)) != nullptr);
        if (Furniture(placement) && placement.floor > 0) Require(apartments->FindProp(placement.role.substr(14)) != nullptr);
        if (placement.role == "interior.partition" || placement.role == "interior.door")
        {
            const glm::mat4 m = placement.Matrix();
            const float top = m[3].y + (placement.role == "interior.door" ? apartments->door.y : m[1].y);
            Require(top <= tenement->ground + placement.floor * tenement->floor - .25f + 1e-3f || placement.floor == 3);
        }
    }
    std::cout << "L tenement modular: " << Count(placements, "interior.partition") << " partitions, "
              << Count(placements, "interior.door") << " doors, "
              << std::count_if(placements.begin(), placements.end(), Furniture) << " props" << std::endl;
    for (int f = 0; f < 4; ++f) DumpFloor(placements, l, f, *tenement, "L");
    Require(furnished == std::set<int>({0, 1, 2, 3}));
    Require(walled.count(0) == 0 && walled.count(1) && walled.count(3));
    Require(Count(placements, "interior.door") > 0);
    // The same building furnished the same way.
    const auto again = AssembleBuilding(*tenement, spec);
    Require(again.size() == placements.size());
    for (size_t i = 0; i < std::min(again.size(), placements.size()); ++i)
        Require(again[i].mesh == placements[i].mesh && again[i].Matrix() == placements[i].Matrix());
    // A chosen floor kit replaces the land use's.
    spec.floorKit = "Assets/Buildings/FloorKits/Offices/floorkit.json";
    spec.groundFloorKit = "Assets/Buildings/FloorKits/Lobby/floorkit.json";
    const auto offices = LoadBuildingFloorKit(spec.floorKit), lobby = LoadBuildingFloorKit(spec.groundFloorKit);
    Require(offices && lobby);
    if (offices && lobby)
        for (const auto& placement : AssembleBuilding(*tenement, spec))
            if (Furniture(placement))
                Require((placement.floor == 0 ? lobby : offices)->FindProp(placement.role.substr(14)) != nullptr);

    // A tower: offices round a big core, deep rooms split with a door through.
    BuildingAssemblySpec towerSpec;
    towerSpec.floors = 12;
    towerSpec.seed = 25;
    towerSpec.interior = InteriorModular;
    const Ring block{{0, 0}, {40, 0}, {40, -30}, {0, -30}};
    towerSpec.tiers.push_back({0, block, {}, {}});
    const auto towerPlacements = AssembleBuilding(*tower, towerSpec);
    Require(CheckFurnishing(towerPlacements, InsetBuildingOutline(block, tower->pieces.wall), *tower, "tower") > 100);
    for (int f = 0; f < 3; ++f) DumpFloor(towerPlacements, block, f, *tower, "tower");
    std::cout << "Tower modular: " << Count(towerPlacements, "interior.partition") << " partitions, "
              << Count(towerPlacements, "interior.door") << " doors, "
              << std::count_if(towerPlacements.begin(), towerPlacements.end(), Furniture) << " props" << std::endl;
    // A wedge loft: open offices on a triangle.
    BuildingAssemblySpec wedge;
    wedge.floors = 5;
    wedge.seed = 23;
    wedge.interior = InteriorModular;
    const Ring triangle{{0, 0}, {20, 0}, {0, -30}};
    wedge.tiers.push_back({0, triangle, {EdgeStreet, EdgeStreet, EdgeStreet}, {}});
    const auto wedgePlacements = AssembleBuilding(*loft, wedge);
    Require(CheckFurnishing(wedgePlacements, InsetBuildingOutline(triangle, loft->pieces.wall), *loft, "wedge loft") > 0);
    for (int f = 0; f < 2; ++f) DumpFloor(wedgePlacements, triangle, f, *loft, "wedge");
    // A courtyard: rooms never in the court.
    const Ring square{{0, 0}, {24, 0}, {24, -24}, {0, -24}};
    BuildingAssemblySpec court;
    court.floors = 4;
    court.seed = 24;
    court.interior = InteriorModular;
    court.tiers.push_back({0, square, {EdgeStreet, EdgeParty, EdgeRear, EdgeStreet}, {{{8, -8}, {16, -8}, {16, -16}, {8, -16}}}});
    const auto courtPlacements = AssembleBuilding(*tenement, court);
    CheckFurnishing(courtPlacements, InsetBuildingOutline(square, tenement->pieces.wall), *tenement, "courtyard");
    for (int f = 0; f < 2; ++f) DumpFloor(courtPlacements, square, f, *tenement, "court");
    const Ring courtInside = InsetBuildingOutline(CleanBuildingOutline({{8, -8}, {16, -8}, {16, -16}, {8, -16}}, nullptr, true),
        tenement->pieces.wall);
    for (const auto& placement : courtPlacements)
        if (Furniture(placement))
            for (const auto& corner : Footprint(placement)) Require(!InRing(corner, courtInside));
}

// Every kit building has an interior by default (kit.json "interior": Modular), which a
// building's own setting overrides (a hero building, or one set back to the shell); -1 (the
// kit's) round-trips through a scene.
void TestDefaultInteriors()
{
    for (const char* root : {"Assets/Buildings/Kits/", "Assets/Apocalypse/Kits/"})
        for (const char* folder : {"BrickTenement", "Brownstone", "CastIronLoft", "GlassTowerModernist",
                 "GlassTowerContemporary", "GlassResidential"})
        {
            const auto kit = LoadBuildingKit(std::string(root) + folder + "/kit.json");
            Require(kit && kit->interior == InteriorModular);
            if (kit)
                Require(LoadBuildingFloorKit(kit->groundFloorKit) && LoadBuildingFloorKit(kit->upperFloorKit));
        }
    // The towers' floors: the high-rise office floor kits.
    for (const char* root : {"Assets/Buildings/", "Assets/Apocalypse/"})
    {
        const auto tower = LoadBuildingKit(std::string(root) + "Kits/GlassTowerContemporary/kit.json");
        Require(tower && tower->upperFloorKit.find("OfficeTower") != std::string::npos &&
            tower->groundFloorKit.find("TowerLobby") != std::string::npos);
    }
    Engine::Scene::Scene scene;
    auto* building = scene.AddObject("Default")->AddComponent<BuildingAssembly>();
    building->floors = 3;
    building->tiers.push_back({0, {{0, 0}, {12, 0}, {12, -14}, {0, -14}}, {}, {}});
    Require(building->interior == InteriorKit && building->BuiltInterior() == InteriorModular);
    const auto placements = building->Assemble();
    Require(std::any_of(placements.begin(), placements.end(), Furniture) && Count(placements, "core.stair") > 0);
    auto* shell = scene.AddObject("Hero")->AddComponent<BuildingAssembly>();
    shell->floors = 3;
    shell->tiers = building->tiers;
    shell->interior = InteriorNone;
    Require(shell->BuiltInterior() == InteriorNone && Count(shell->Assemble(), "interior.floor") == 0);
    const std::string saved = Engine::Serialization::SceneSerializer::SaveToString(scene);
    Engine::Scene::Scene loaded;
    Require(Engine::Serialization::SceneSerializer::LoadFromString(loaded, saved));
    int kits = 0, shells = 0;
    for (auto* copy : loaded.GetComponents<BuildingAssembly>())
    {
        kits += copy->interior == InteriorKit && copy->BuiltInterior() == InteriorModular;
        shells += copy->interior == InteriorNone && copy->BuiltInterior() == InteriorNone;
    }
    Require(kits == 1 && shells == 1);
}

// A tall office tower (60 floors, 40 x 30 m, the contemporary glass kit): what its interior
// costs when it builds (placements, distinct meshes, per-floor blocks, collider triangles,
// assembly time), the office floor's layout (rooms behind the core's front line, elevators on
// the core, desks and cubicles in front), and the floor window (FloorsWithin) that limits a
// tower's furnishings and colliders to the floors within reach of the camera.
void TestTallTower()
{
    const auto kit = LoadBuildingKit("Assets/Apocalypse/Kits/GlassTowerContemporary/kit.json");
    const auto generated = LoadBuildingKit("Assets/Buildings/Kits/GlassTowerContemporary/kit.json");
    Require(kit && generated);
    if (!kit || !generated) return;
    const Ring block{{0, 0}, {40, 0}, {40, -30}, {0, -30}};
    for (const auto* facade : {generated.get(), kit.get()})
    {
        BuildingAssemblySpec spec;
        spec.floors = 60;
        spec.seed = 77;
        spec.interior = InteriorModular;
        spec.tiers.push_back({0, block, {EdgeStreet, EdgeStreet, EdgeRear, EdgeStreet}, {}});
        const auto started = std::chrono::steady_clock::now();
        const auto placements = AssembleBuilding(*facade, spec);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
        const auto upper = BuildingUpperFloorKit(*facade, spec);
        Require(upper && upper->open && !upper->rooms.empty());
        if (!upper) continue;
        std::map<std::string, size_t> roles;
        std::set<std::string> meshes;
        size_t inside = 0, furniture = 0;
        std::set<int> restrooms, meetings;
        std::map<int, int> elevators;
        for (const auto& placement : placements)
        {
            const std::string kind = placement.role.rfind("interior.prop.", 0) == 0 ? "interior.prop" : placement.role;
            ++roles[kind];
            meshes.insert(placement.mesh);
            inside += placement.role.rfind("interior.", 0) == 0 || placement.role.rfind("core.", 0) == 0;
            furniture += Furniture(placement);
            if (placement.role.find("lavator") != std::string::npos || placement.role.find("oilet") != std::string::npos)
                restrooms.insert(placement.floor);
            if (placement.role.find("eeting") != std::string::npos) meetings.insert(placement.floor);
            if (placement.role.find("levator") != std::string::npos) ++elevators[placement.floor];
        }
        std::cout << facade->name << ", 60 floors 40 x 30 m: " << placements.size() << " placements (" << inside
                  << " inside: " << roles["interior.partition"] << " partitions, " << roles["interior.door"]
                  << " doors, " << roles["interior.floor"] << " floor pieces, " << roles["core.stair"]
                  << " core flights, " << furniture << " props), " << meshes.size() << " distinct meshes; assembled in "
                  << ms << " ms\n";
        std::cout << "  floors with restrooms " << restrooms.size() << ", with meeting rooms " << meetings.size() << "\n";
        // Every office floor gets four elevators on the core and its rooms behind the core line.
        int elevatorFloors = 0;
        for (const auto& [floor, count] : elevators) elevatorFloors += count == 4;
        Require(elevatorFloors >= 59);
        Require(meetings.size() >= 40 && restrooms.size() >= 40);
        Require(furniture > 60 * 40);
        Require(CheckFurnishing(placements, InsetBuildingOutline(block, facade->pieces.wall), *facade, "60-floor tower") > 0);
        for (int f = 0; f < 3; ++f) DumpFloor(placements, block, f, *facade, facade == kit.get() ? "tower60" : "tower60g");
        // The draws: each distinct mesh one instanced draw per distance level; inside pieces split
        // into one placement block per floor (BuildingAssembly::DrawParts).
        Engine::Scene::Scene scene;
        auto* building = scene.AddObject("Tower")->AddComponent<BuildingAssembly>();
        building->kitAsset = facade->path;
        building->floors = spec.floors;
        building->seed = spec.seed;
        building->tiers = spec.tiers;
        const auto parts = building->DrawParts(*facade, placements, true, true, false, false);
        std::set<const std::vector<glm::mat4>*> blocks;
        size_t instances = 0;
        for (const auto& part : parts)
            if (blocks.insert(part.transforms.get()).second) instances += part.transforms->size();
        std::set<std::pair<std::string, std::string>> draws;
        for (const auto& part : parts) draws.insert({part.mesh, part.material});
        std::cout << "  " << parts.size() << " parts (" << draws.size() << " distinct mesh/material draws shared "
                  << "city-wide), " << blocks.size() << " placement blocks, " << instances << " instances\n";
        // Colliders: the inside pieces of every floor, or of the floors within 60 m of a camera
        // at the street 20 m in front of the tower (the floor window).
        const glm::ivec2 street = building->FloorsWithin({20.f, 1.7f, 20.f}, 60.f * 1.1f);
        const glm::ivec2 floor30 = building->FloorsWithin({20.f, 4.f * 30.f, -15.f}, 60.f * 1.1f);
        std::cout << "  floor window, 60 m: street floors " << street.x << "-" << street.y << ", from floor 30 "
                  << floor30.x << "-" << floor30.y << "\n";
        Require(street.x == 0 && street.y >= 10 && street.y <= 17);
        Require(floor30.x > 10 && floor30.y < 50);
        Require(building->FloorsWithin({20.f, 1.7f, 20.f}, 1000.f) == BuildingAssembly::AllFloors());
        Require(building->FloorsWithin({500.f, 1.7f, 20.f}, 60.f).x > building->FloorsWithin({500.f, 1.7f, 20.f}, 60.f).y);
        std::vector<BuildingAssembly::CollisionPiece> all, window;
        for (const auto& placement : placements)
        {
            if (placement.overlay || placement.mesh.empty() || placement.role.rfind("interior.debris.", 0) == 0 ||
                placement.role.rfind("interior.prop.", 0) == 0)
                continue;
            const bool interiorPiece = placement.role.rfind("core.", 0) == 0 || placement.role.rfind("interior.", 0) == 0;
            if (!interiorPiece) continue;
            const glm::mat4 m = placement.Matrix();
            all.emplace_back(placement.mesh, m);
            const float y = m[3].y + .3f;
            const int floor = y < facade->ground ? 0 : 1 + int(std::floor((y - facade->ground) / facade->floor));
            if (floor >= street.x - BuildingAssembly::FloorWindowMargin && floor <= street.y + BuildingAssembly::FloorWindowMargin)
                window.emplace_back(placement.mesh, m);
        }
        std::vector<glm::vec3> points;
        std::vector<uint32_t> allIndices, windowIndices;
        BuildingAssembly::GatherCollisionTriangles(all, points, allIndices);
        points.clear();
        BuildingAssembly::GatherCollisionTriangles(window, points, windowIndices);
        std::cout << "  interior collider triangles: every floor " << allIndices.size() / 3 << ", street window "
                  << windowIndices.size() / 3 << " (+ furniture boxes)\n";
        Require(windowIndices.size() * 2 < allIndices.size());
    }
}

void TestFloorKitRoundTrip()
{
    Engine::Scene::Scene scene;
    auto* building = scene.AddObject("Modular")->AddComponent<BuildingAssembly>();
    building->floors = 3;
    building->tiers.push_back({0, {{0, 0}, {12, 0}, {12, -14}, {0, -14}}, {}, {}});
    building->interior = InteriorModular;
    building->floorKit = "Assets/Buildings/FloorKits/Offices/floorkit.json";
    building->interiorDistance = 90.f;
    const std::string saved = Engine::Serialization::SceneSerializer::SaveToString(scene);
    Engine::Scene::Scene loaded;
    Require(Engine::Serialization::SceneSerializer::LoadFromString(loaded, saved));
    BuildingAssembly* copy = nullptr;
    for (auto* candidate : loaded.GetComponents<BuildingAssembly>()) copy = candidate;
    Require(copy && copy->interior == InteriorModular && copy->floorKit == building->floorKit &&
        copy->groundFloorKit.empty() && Near(copy->interiorDistance, 90.f));
    if (copy) Require(copy->Assemble().size() == building->Assemble().size());
}
}

// Interiors by view (running scenes): built within the look-in distance where the camera
// looks, or very near; never past the distance, however narrow (zoomed) the view.
void TestInteriorVisibility()
{
    Engine::Scene::Scene scene;
    auto* camera = scene.AddObject("Camera")->AddComponent<Engine::Components::Camera>();
    camera->useTransformRotation = false;
    camera->target = {0.f, 0.f, -1.f};   // from the origin toward -z
    const Ring square{{0, 0}, {12, 0}, {12, -14}, {0, -14}};
    const auto add = [&](const char* name, glm::vec3 at) {
        auto* object = scene.AddObject(name);
        object->transform.position = at;
        auto* building = object->AddComponent<BuildingAssembly>();
        building->floors = 4;
        building->tiers.push_back({0, square, {}, {}});
        building->interior = InteriorModular;
        return building;
    };
    auto* ahead = add("Ahead", {0.f, 0.f, -200.f});    // in view, within the look-in distance
    auto* behind = add("Behind", {0.f, 0.f, 200.f});   // within it, behind the camera
    auto* distant = add("Far", {0.f, 0.f, -1500.f});       // in view, past it (1 km)
    auto* close = add("Near", {5.f, 0.f, 20.f});        // behind, but a few metres away
    const auto furnished = [](const BuildingAssembly* building) {
        const auto placements = building->Assemble();
        return std::any_of(placements.begin(), placements.end(), Furniture);
    };
    // The editor: every interior.
    Require(furnished(ahead) && furnished(behind) && furnished(distant) && furnished(close));
    scene.MarkStarted();
    Require(!furnished(ahead) && ahead->BuiltInterior() == InteriorModular);   // rooms, no furniture yet
    for (int frame = 0; frame < 4; ++frame) BuildingAssembly::UpdateInteriors(scene);
    Require(ahead->InteriorOpen() && furnished(ahead) && !ahead->CollidersOpen());
    Require(close->InteriorOpen() && close->CollidersOpen());
    Require(!behind->InteriorOpen() && !furnished(behind));
    Require(!distant->InteriorOpen() && !furnished(distant));
    // Binoculars: a narrow view does not reach further.
    camera->fov = 4.f;
    for (int frame = 0; frame < 4; ++frame) BuildingAssembly::UpdateInteriors(scene);
    Require(!distant->InteriorOpen() && ahead->InteriorOpen());
    // Turning round: what comes into view opens; what left it stays open a moment.
    camera->fov = 60.f;
    camera->target = {0.f, 0.f, 1.f};
    for (int frame = 0; frame < 4; ++frame) BuildingAssembly::UpdateInteriors(scene);
    Require(behind->InteriorOpen() && ahead->InteriorOpen());
    // 0: always built.
    distant->interiorDistance = 0.f;
    Require(furnished(distant));
}

// Buildings streamed with the terrain's cells: a building archive's cell blocks become
// BuildingAssembly objects under the cell when it loads and go with it; an editor edit is
// written to the cell's .buildings file and wins over the archive; play writes nothing.
void TestBuildingStreaming()
{
    const auto folder = std::filesystem::temp_directory_path() / "engine_building_streaming_test";
    std::error_code error;
    std::filesystem::remove_all(folder, error);
    std::filesystem::create_directories(folder, error);
    const std::string archivePath = (folder / "world.buildings").string();
    const auto record = [](const char* name, glm::vec3 at, float yaw, int floors) {
        BuildingArchive::Record r;
        r.name = name;
        r.position = at;
        r.yaw = yaw;
        BuildingAssembly building;
        building.floors = floors;
        building.tiers.push_back({0, {{0, 0}, {8, 0}, {8, -10}, {0, -10}}, {}, {}});
        r.building = building.Serialize();
        return r;
    };
    BuildingArchive::Header header;
    header.extent = 2;
    header.cellsX = header.cellsY = 32;
    header.cellWidth = header.cellDepth = 1.f;
    Require(BuildingArchive::Write(archivePath, header, [&](BuildingArchive::Cell cell) {
        std::vector<BuildingArchive::Record> records;
        if (cell == BuildingArchive::Cell{0, 0})
        {
            records.push_back(record("Corner", {3.f, 1.f, 20.f}, .5f, 4));
            records.push_back(record("Middle", {16.f, 1.f, 16.f}, 0.f, 6));
        }
        if (cell == BuildingArchive::Cell{1, -1}) records.push_back(record("Next", {2.f, 0.f, 2.f}, 0.f, 3));
        return records;
    }));
    // The archive round trip.
    const auto archive = BuildingArchive::Open(archivePath);
    Require(archive && archive->CellsWithBuildings() == 2 && archive->Covers({2, -2}) && !archive->Covers({3, 0}));
    if (archive)
    {
        std::vector<BuildingArchive::Record> records;
        Require(archive->ReadCell({0, 0}, records) && records.size() == 2);
        if (records.size() == 2)
            Require(records[0].name == "Corner" && Near(records[0].position, {3.f, 1.f, 20.f}) &&
                Near(records[0].yaw, .5f) && records[0].building["floors"].AsInt() == 4 &&
                records[1].name == "Middle");
        Require(archive->ReadCell({1, 1}, records) && records.empty());
    }
    Require(!BuildingArchive::Open((folder / "missing.buildings").string()));

    const auto builder = [](TerrainManager::Cell, Engine::Components::Terrain& terrain) {
        terrain.layers.assign(1, Engine::Components::Terrain::Layer{});
        terrain.weights.assign(terrain.heights.size(), 1.f);
        std::fill(terrain.heights.begin(), terrain.heights.end(), 1.f);
    };
    const auto makeManager = [&](Engine::Scene::Scene& scene) {
        auto* manager = scene.AddObject("Manager")->AddComponent<TerrainManager>();
        manager->cellsX = manager->cellsY = 32;
        manager->cellWidth = manager->cellDepth = 1.f;
        manager->loadedRadius = 0;
        manager->farRadius = 0;
        manager->generateColliders = false;
        manager->cellDataDirectory = folder.string();
        manager->buildingArchive = archivePath;
        manager->SetProceduralBuilder(builder);
        for (const auto& [x, z] : {std::pair{0, 0}, std::pair{1, -1}, std::pair{2, 2}})
            manager->AddProceduralCell(x, z);
        return manager;
    };
    const auto buildingsOf = [](Engine::Components::Terrain* cell) {
        std::map<std::string, BuildingAssembly*> found;
        if (cell && cell->Owner)
            for (auto* child : cell->Owner->Children)
                if (auto* building = child ? child->GetComponent<BuildingAssembly>() : nullptr)
                    found[child->name] = building;
        return found;
    };
    {
        Engine::Scene::Scene scene;
        auto* manager = makeManager(scene);
        manager->SyncLoadedCells(0, 0);
        auto here = buildingsOf(manager->GetLoadedCell(0, 0));
        Require(here.size() == 2 && scene.GetComponents<BuildingAssembly>().size() == 2);
        if (here.count("Corner"))
        {
            const auto* object = here["Corner"]->Owner;
            Require(object->runtimeOnly && Near(glm::vec3(object->transform.position), {3.f, 1.f, 20.f}) &&
                Near(object->transform.rotation.y, .5f) && here["Corner"]->floors == 4 &&
                here["Corner"]->tiers.size() == 1 && !here["Corner"]->Assemble().empty());
            // Placed in the world through the cell.
            Require(Near(glm::vec3(object->transform.GetWorldPositionD()), {3.f, 1.f, 20.f}));
        }
        // Another cell: the first one's buildings go with it.
        manager->SyncLoadedCells(1, -1);
        Require(!manager->GetLoadedCell(0, 0) && buildingsOf(manager->GetLoadedCell(1, -1)).size() == 1);
        Require(scene.GetComponents<BuildingAssembly>().size() == 1);
        if (auto next = buildingsOf(manager->GetLoadedCell(1, -1)); next.count("Next"))
            Require(Near(glm::vec3(next["Next"]->Owner->transform.GetWorldPositionD()), {34.f, 0.f, -30.f}));
        // A cell without buildings in the archive has none.
        manager->SyncLoadedCells(2, 2);
        Require(manager->GetLoadedCell(2, 2) && buildingsOf(manager->GetLoadedCell(2, 2)).empty());
        // Untouched cells write no file.
        Require(!std::filesystem::exists(folder / "0_0.buildings", error) &&
            !std::filesystem::exists(folder / "1_-1.buildings", error));
        // An edit in the editor: written when the cell unloads, and loaded back.
        manager->SyncLoadedCells(0, 0);
        here = buildingsOf(manager->GetLoadedCell(0, 0));
        if (here.count("Middle")) here["Middle"]->floors = 9;
        if (here.count("Corner")) scene.RemoveObject(here["Corner"]->Owner);
        manager->SyncLoadedCells(2, 2);
        Require(std::filesystem::exists(folder / "0_0.buildings", error));
        manager->SyncLoadedCells(0, 0);
        here = buildingsOf(manager->GetLoadedCell(0, 0));
        Require(here.size() == 1 && here.count("Middle") && here["Middle"]->floors == 9);
    }
    // A fresh scene reads the cell's file over the archive.
    {
        Engine::Scene::Scene scene;
        auto* manager = makeManager(scene);
        manager->SyncLoadedCells(0, 0);
        auto here = buildingsOf(manager->GetLoadedCell(0, 0));
        Require(here.size() == 1 && here.count("Middle") && here["Middle"]->floors == 9);
        // Saved with the scene: the archive path.
        Require(manager->Serialize()["buildingArchive"].AsString() == archivePath);
    }
    // Play changes nothing on disk.
    {
        Engine::Scene::Scene scene;
        auto* manager = makeManager(scene);
        scene.MarkStarted();
        manager->SyncLoadedCells(1, -1);
        if (auto next = buildingsOf(manager->GetLoadedCell(1, -1)); next.count("Next")) next["Next"]->floors = 12;
        manager->SyncLoadedCells(2, 2);
        Require(!std::filesystem::exists(folder / "1_-1.buildings", error));
    }
    // The stand-in boxes' layer: not drawn in the loaded cells, saved only when off.
    {
        Engine::Components::TerrainObjectLayer layer;
        Require(layer.drawNear && !layer.Serialize().Has("drawNear"));
        layer.drawNear = false;
        const auto saved = layer.Serialize();
        Engine::Components::TerrainObjectLayer loaded;
        loaded.Deserialize(saved);
        Require(saved.Has("drawNear") && !loaded.drawNear && loaded.suppressPrefabRendering);
    }
    std::filesystem::remove_all(folder, error);
}

// The road test's City excerpt archive (tools/road_test_scene.py, written by Python): every
// record becomes a building with an outline.
void TestExcerptArchive()
{
    const auto archive = BuildingArchive::Open("Engine/Core/Assets/TerrainData/RoadTest/city_excerpt.buildings");
    if (!archive) return;   // not generated here
    size_t total = 0;
    const int extent = archive->GetHeader().extent;
    for (int z = -extent; z <= extent; ++z)
        for (int x = -extent; x <= extent; ++x)
        {
            std::vector<BuildingArchive::Record> records;
            Require(archive->ReadCell({x, z}, records));
            for (const auto& record : records)
            {
                BuildingAssembly building;
                building.Deserialize(record.building);
                Require(!building.tiers.empty() && building.floors > 0 && !building.Assemble().empty());
                ++total;
            }
        }
    std::cout << "City excerpt archive: " << total << " buildings in " << archive->CellsWithBuildings() << " cells\n";
    Require(total > 0);
}

// The city's archives (tools/city_building_archive.py): the building archive on the city
// terrain's grid, every record a building, and the boxes they replace in a layer drawn far
// only. Reports the densest loaded window (7 x 7 cells) and the CPU time to assemble it.
void TestCityArchive()
{
    const auto archive = BuildingArchive::Open("Engine/Core/Assets/City/Manhattan/Terrain/world.buildings");
    if (!archive) return;   // not generated, or an LFS pointer
    const auto& header = archive->GetHeader();
    Require(header.cellsX == 32 && header.cellsY == 32 && Near(header.cellWidth, 4.f) && header.extent == 98);
    std::map<BuildingArchive::Cell, std::vector<BuildingArchive::Record>> cells;
    size_t total = 0;
    for (int z = -header.extent; z <= header.extent; ++z)
        for (int x = -header.extent; x <= header.extent; ++x)
        {
            std::vector<BuildingArchive::Record> records;
            Require(archive->ReadCell({x, z}, records));
            total += records.size();
            if (!records.empty()) cells[{x, z}] = std::move(records);
        }
    Require(total > 30000 && cells.size() == archive->CellsWithBuildings());
    BuildingArchive::Cell densest{0, 0};
    size_t most = 0;
    for (const auto& [centre, unused] : cells)
    {
        size_t count = 0;
        for (int dz = -3; dz <= 3; ++dz)
            for (int dx = -3; dx <= 3; ++dx)
                if (const auto found = cells.find({centre.first + dx, centre.second + dz}); found != cells.end())
                    count += found->second.size();
        if (count > most) { most = count; densest = centre; }
    }
    const auto start = std::chrono::steady_clock::now();
    size_t placements = 0, built = 0, inside = 0, furniture = 0, modular = 0;
    for (int dz = -3; dz <= 3; ++dz)
        for (int dx = -3; dx <= 3; ++dx)
            if (const auto found = cells.find({densest.first + dx, densest.second + dz}); found != cells.end())
                for (const auto& record : found->second)
                {
                    BuildingAssembly building;
                    building.Deserialize(record.building);
                    const auto laid = building.Assemble();
                    placements += laid.size();
                    built += !laid.empty();
                    modular += building.BuiltInterior() == InteriorModular;   // the kits' default
                    for (const auto& placement : laid)
                    {
                        inside += placement.role.rfind("interior.", 0) == 0 || placement.role.rfind("core.", 0) == 0;
                        furniture += Furniture(placement);
                    }
                }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    Require(built == most && modular == most);
    std::cout << "City archive: " << total << " buildings in " << cells.size() << " cells; densest 7x7 window "
        << most << " buildings around (" << densest.first << ", " << densest.second << "), " << placements
        << " module placements (" << inside << " inside, " << furniture << " of them props), assembled in " << ms
        << " ms\n";
    // The boxes they replace: drawn beyond the loaded cells only.
    if (const auto objects = TerrainObjectArchive::Open("Engine/Core/Assets/City/Manhattan/Terrain/world.objects"))
    {
        const auto* standIns = objects->Template("Assembled buildings");
        Require(standIns && (*standIns)["drawNear"].IsBool() && !(*standIns)["drawNear"].AsBool() &&
            (*standIns)["colliderCellSize"].AsFloat() > 0.f);
    }
}

// Merged far geometry budget (ENGINE_HLOD_BUDGET=1): the apocalypse city's densest 7 x 7 cell
// window, every building furnished, triangles and vertices drawn at representative distances if
// each building's parts were merged (the level each part shows there), and its materials.
void ReportHlodBudget()
{
    const char* flag = std::getenv("ENGINE_HLOD_BUDGET");
    if (!flag || flag[0] != '1') return;
    const auto archive = BuildingArchive::Open("Engine/Core/Assets/Apocalypse/Terrain/Manhattan/world.buildings");
    if (!archive) { std::cout << "HLOD budget: no archive\n"; return; }
    const auto& header = archive->GetHeader();
    std::map<BuildingArchive::Cell, std::vector<BuildingArchive::Record>> cells;
    for (int z = -header.extent; z <= header.extent; ++z)
        for (int x = -header.extent; x <= header.extent; ++x)
        {
            std::vector<BuildingArchive::Record> records;
            if (archive->ReadCell({x, z}, records) && !records.empty()) cells[{x, z}] = std::move(records);
        }
    BuildingArchive::Cell densest{0, 0};
    size_t most = 0;
    for (const auto& [centre, unused] : cells)
    {
        size_t count = 0;
        for (int dz = -3; dz <= 3; ++dz)
            for (int dx = -3; dx <= 3; ++dx)
                if (const auto found = cells.find({centre.first + dx, centre.second + dz}); found != cells.end())
                    count += found->second.size();
        if (count > most) { most = count; densest = centre; }
    }
    struct Geometry { uint64_t triangles = 0, vertices = 0; };
    std::map<std::string, Geometry> meshes;
    const auto geometry = [&](const std::string& path) {
        auto [entry, added] = meshes.try_emplace(path);
        if (added)
        {
            Mesh mesh;
            mesh.LoadFromFile(path);
            entry->second.vertices = mesh.GetVertexCount();
            entry->second.triangles = (mesh.GetIndexCount() ? mesh.GetIndexCount() : mesh.GetVertexCount()) / 3;
        }
        return entry->second;
    };
    const float distances[] = {20.f, 200.f, 600.f};
    Geometry total[3], shellOnly[3];
    uint64_t placements = 0, partsTotal = 0;
    std::set<std::string> materials;
    size_t buildings = 0;
    for (int dz = -3; dz <= 3; ++dz)
        for (int dx = -3; dx <= 3; ++dx)
            if (const auto found = cells.find({densest.first + dx, densest.second + dz}); found != cells.end())
                for (const auto& record : found->second)
                {
                    BuildingAssembly building;
                    building.Deserialize(record.building);
                    const auto kit = building.Kit();
                    if (!kit) continue;
                    const auto laid = building.Assemble();
                    const auto parts = building.DrawParts(*kit, laid, true, true, false, false);
                    ++buildings;
                    partsTotal += parts.size();
                    for (const auto& part : parts)
                    {
                        materials.insert(part.material);
                        placements += part.transforms->size();
                        const auto g = geometry(part.mesh);
                        for (int level = 0; level < 3; ++level)
                        {
                            const float d = distances[level];
                            const int band = std::min(part.bands - 1, d < part.distances.x ? 0 : d < part.distances.y ? 1 : 2);
                            if (part.band >= 0 && part.band != band) continue;
                            const uint64_t n = part.transforms->size();
                            total[level].triangles += g.triangles * n;
                            total[level].vertices += g.vertices * n;
                            if (!part.stream && part.castShadows) { shellOnly[level].triangles += g.triangles * n; shellOnly[level].vertices += g.vertices * n; }
                        }
                    }
                }
    std::cout << "HLOD budget: " << buildings << " buildings around (" << densest.first << ", " << densest.second
              << "), " << partsTotal << " parts, " << placements << " part placements, " << materials.size()
              << " materials, " << meshes.size() << " meshes\n";
    for (int level = 0; level < 3; ++level)
        std::cout << "  at " << distances[level] << " m: " << total[level].triangles / 1000 << " k triangles, "
                  << total[level].vertices / 1000 << " k vertices (shell casting shadows " << shellOnly[level].triangles / 1000
                  << " k triangles)\n";
    // Far meshes of every 20th building: triangles per level, bake time.
    BuildingFarMeshSettings settings;
    size_t sampled = 0;
    uint64_t source = 0, kept[4] = {}, opaque[4] = {}, vertices[4] = {};
    const auto bakeStart = std::chrono::steady_clock::now();
    size_t index = 0;
    for (int dz = -3; dz <= 3; ++dz)
        for (int dx = -3; dx <= 3; ++dx)
            if (const auto found = cells.find({densest.first + dx, densest.second + dz}); found != cells.end())
                for (const auto& record : found->second)
                {
                    if (index++ % 20) continue;
                    BuildingAssembly building;
                    building.Deserialize(record.building);
                    BuildingFarMesh mesh;
                    std::string error;
                    if (!BakeBuildingFarMesh(building, settings, mesh, error)) continue;
                    ++sampled;
                    source += mesh.sourceTriangles;
                    for (size_t level = 0; level < mesh.levels.size() && level < 4; ++level)
                    {
                        opaque[level] += mesh.levels[level].indices.size() / 3;
                        kept[level] += mesh.levels[level].Triangles() - mesh.levels[level].indices.size() / 3;
                        vertices[level] += mesh.levels[level].vertices.size();
                    }
                }
    const double bakeMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - bakeStart).count();
    std::cout << "Far meshes: " << sampled << " buildings sampled, " << bakeMs / std::max<size_t>(1, sampled)
              << " ms each; per building: source " << source / std::max<size_t>(1, sampled) << " triangles\n";
    for (size_t level = 0; level < settings.levels.size(); ++level)
        std::cout << "  level " << level << " (" << settings.levels[level].sampleDistance << " m, cluster "
                  << settings.levels[level].cluster << " m): opaque " << opaque[level] / std::max<size_t>(1, sampled)
                  << " triangles " << vertices[level] / std::max<size_t>(1, sampled) << " vertices, glass "
                  << kept[level] / std::max<size_t>(1, sampled) << " triangles; window total "
                  << (opaque[level] + kept[level]) * 20 / 1000 << " k triangles\n";
}

// A Modular interior edited by hand: rooms' types (others on the floor unchanged), laid pieces
// removed, replaced (footprint centre kept), moved and turned, props added; saved and loaded.
void TestInteriorEdits()
{
    const auto tenement = LoadBuildingKit("Assets/Buildings/Kits/BrickTenement/kit.json");
    Require(tenement != nullptr);
    if (!tenement) return;
    const auto apartments = LoadBuildingFloorKit(tenement->upperFloorKit);
    Require(apartments != nullptr);
    if (!apartments) return;
    BuildingAssembly building;
    building.floors = 4;
    building.seed = 21;
    building.interior = InteriorModular;
    building.tiers.push_back({0, {{0, 0}, {12, 0}, {12, -6}, {6, -6}, {6, -14}, {0, -14}},
        {EdgeStreet, EdgeStreet, EdgeRear, EdgeRear, EdgeRear, EdgeStreet}, {}});
    const auto base = building.Assemble();
    const auto onFloor = [](const std::vector<BuildingModulePlacement>& placements, int floor) {
        std::vector<BuildingModulePlacement> out;
        for (const auto& p : placements)
            if (p.floor == floor && p.role.rfind("interior.", 0) == 0 && p.role != "interior.floor") out.push_back(p);
        return out;
    };
    const auto find = [](const std::vector<BuildingModulePlacement>& placements, int floor, int room, int piece) {
        const auto found = std::find_if(placements.begin(), placements.end(), [&](const BuildingModulePlacement& p) {
            return p.floor == floor && p.column == room && p.piece == piece && p.role.rfind("interior.", 0) == 0;
        });
        return found == placements.end() ? nullptr : &*found;
    };
    const auto centre = [](const BuildingModulePlacement& p) {
        return glm::vec2(p.position.x, p.position.z) + glm::vec2(std::sin(p.yaw), std::cos(p.yaw)) * (p.size.y * .5f);
    };
    // Every laid piece is numbered in its room; a room on floor 1 with props.
    const auto floor1 = onFloor(base, 1);
    Require(!floor1.empty() && std::all_of(floor1.begin(), floor1.end(), [](const auto& p) { return p.piece >= 0; }));
    const BuildingModulePlacement* prop = nullptr;
    for (const auto& p : floor1)
        if (Furniture(p)) { prop = &p; break; }
    Require(prop != nullptr);
    if (!prop) return;
    const int room = prop->column, piece = prop->piece;
    const glm::vec2 was = centre(*prop);

    // Removed.
    building.EditPiece(1, room, piece).remove = true;
    building.InteriorChanged();
    auto edited = building.Assemble();
    Require(onFloor(edited, 1).size() + 1 == floor1.size() && !find(edited, 1, room, piece));
    // Replaced by another prop of the kit: its footprint centre kept.
    std::string other;
    for (const auto& [name, unused] : apartments->props)
        if ("interior.prop." + name != prop->role) { other = name; break; }
    auto& edit = building.EditPiece(1, room, piece);
    edit.remove = false;
    edit.prop = other;
    building.InteriorChanged();
    edited = building.Assemble();
    const auto* replaced = find(edited, 1, room, piece);
    Require(replaced && replaced->role == "interior.prop." + other && replaced->overridden &&
        glm::length(centre(*replaced) - was) < 1e-3f && Near(replaced->yaw, prop->yaw));
    // Moved and turned.
    building.EditPiece(1, room, piece).moved = true;
    building.EditPiece(1, room, piece).at = was + glm::vec2(.5f, -.25f);
    building.EditPiece(1, room, piece).yaw = 1.5707963f;
    building.InteriorChanged();
    edited = building.Assemble();
    const auto* moved = find(edited, 1, room, piece);
    Require(moved && glm::length(centre(*moved) - (was + glm::vec2(.5f, -.25f))) < 1e-3f && Near(moved->yaw, 1.5707963f));
    // Back to the kit's.
    Require(building.ClearPieceEdit(1, room, piece) && !building.ClearPieceEdit(1, room, piece));
    edited = building.Assemble();
    Require(find(edited, 1, room, piece) && glm::length(centre(*find(edited, 1, room, piece)) - was) < 1e-3f);

    // An added prop.
    building.addedProps.push_back({2, other, {3.f, -3.f}, 0.f});
    building.InteriorChanged();
    edited = building.Assemble();
    const auto* added = find(edited, 2, -1, -2);
    Require(added && added->role == "interior.prop." + other && glm::length(centre(*added) - glm::vec2(3.f, -3.f)) < 1e-3f);
    building.addedProps.clear();

    // A room emptied: its props go, every other room on the floor stays as it was.
    building.SetRoomType(1, room, "-");
    edited = building.Assemble();
    const auto props = [&](const std::vector<BuildingModulePlacement>& placements, int keepRoom, bool inRoom) {
        std::vector<std::string> out;
        for (const auto& p : onFloor(placements, 1))
            if (Furniture(p) && (p.column == keepRoom) == inRoom)
                out.push_back(p.role + std::to_string(p.position.x) + std::to_string(p.position.z));
        return out;
    };
    Require(props(edited, room, true).empty() && props(edited, room, false) == props(base, room, false));
    // A type of the kit by hand: its main prop there (when it fits), the rest as before.
    for (const auto& type : apartments->rooms)
    {
        building.SetRoomType(1, room, type.name);
        edited = building.Assemble();
        Require(props(edited, room, false) == props(base, room, false));
        const auto in = props(edited, room, true);
        if (!in.empty()) Require(in.front().rfind("interior.prop." + type.props.front().prop, 0) == 0);
    }
    // Setting the type drops the room's piece edits.
    building.EditPiece(1, room, 0).remove = true;
    building.SetRoomType(1, room, "");
    Require(building.roomTypes.empty() && building.pieceEdits.empty());
    edited = building.Assemble();
    Require(props(edited, room, true) == props(base, room, true));

    // Saved and loaded.
    building.SetRoomType(1, room, "-");
    building.EditPiece(2, 3, 1).remove = true;
    auto& turned = building.EditPiece(2, 4, 0);
    turned.prop = other;
    turned.moved = true;
    turned.at = {1.25f, -2.5f};
    turned.yaw = .75f;
    building.addedProps.push_back({3, other, {2.f, -4.f}, -1.f});
    BuildingAssembly copy;
    copy.Deserialize(building.Serialize());
    Require(copy.roomTypes.size() == 1 && copy.roomTypes[0].type == "-" && copy.roomTypes[0].room == room &&
        copy.pieceEdits.size() == 2 && copy.pieceEdits[0].remove && copy.pieceEdits[1].prop == other &&
        copy.pieceEdits[1].moved && Near(copy.pieceEdits[1].at.y, -2.5f) && Near(copy.pieceEdits[1].yaw, .75f) &&
        copy.addedProps.size() == 1 && copy.addedProps[0].floor == 3 && Near(copy.addedProps[0].yaw, -1.f));
    // Through the scene file (XML) too.
    {
        Engine::Scene::Scene scene;
        auto* object = scene.AddObject("Edited");
        auto* placed = object->AddComponent<BuildingAssembly>();
        placed->Deserialize(building.Serialize());
        const std::string saved = Engine::Serialization::SceneSerializer::SaveToString(scene);
        Engine::Scene::Scene loaded;
        Require(Engine::Serialization::SceneSerializer::LoadFromString(loaded, saved));
        const auto all = loaded.GetComponents<BuildingAssembly>();
        Require(all.size() == 1 && all[0]->roomTypes.size() == 1 && all[0]->pieceEdits.size() == 2 &&
            all[0]->pieceEdits[1].prop == other && all[0]->pieceEdits[1].moved && all[0]->addedProps.size() == 1 &&
            all[0]->Assemble().size() == building.Assemble().size());
    }
}

// A rectangle is a four-edge outline (one assembler path): made an outline for the building
// tool's outline mode, the building stays the same, bays and their edits included.
void TestRectangleAsOutline()
{
    const auto same = [](const std::vector<BuildingModulePlacement>& a, const std::vector<BuildingModulePlacement>& b) {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i)
            if (a[i].mesh != b[i].mesh || a[i].face != b[i].face || a[i].column != b[i].column ||
                a[i].floor != b[i].floor || !Near(a[i].position, b[i].position) || !Near(a[i].yaw, b[i].yaw))
                return false;
        return true;
    };
    {
        BuildingAssembly building;
        building.kitAsset = "Assets/Buildings/Kits/BrickTenement/kit.json";
        building.width = 7.6f;
        building.depth = 22.f;
        building.floors = 5;
        building.seed = 3;
        building.sideWindows = 1;
        building.overrides.push_back({FaceFront, 1, 2, ""});
        building.bayOverlays.push_back({FaceLeft, 2, 1, "Wall lamp"});
        const auto before = building.Assemble();
        Require(!before.empty());
        // The rectangle's tiers: front street, right party, back rear, left rear (windowed).
        const auto tiers = BuildingRectangleTiers(building.Spec());
        Require(tiers.size() == 1 && tiers[0].outline.size() == 4 &&
            tiers[0].edges == std::vector<int>({EdgeStreet, EdgeParty, EdgeRear, EdgeRear}));
        Require(building.MakeOutline() && !building.MakeOutline());
        Require(building.tiers.size() == 1 && building.sideWindows == 0);
        Require(same(before, building.Assemble()));
    }
    {
        BuildingAssembly tower;
        tower.kitAsset = "Assets/Buildings/Kits/GlassTowerContemporary/kit.json";
        tower.width = 42.f;
        tower.depth = 40.f;
        tower.floors = 46;
        tower.podiumFloors = 6;
        tower.setback = 6.f;
        tower.overrides.push_back({6, 1, 10, ""});   // the set-back block's back, saved before tiers (4-7)
        const auto before = tower.Assemble();
        Require(tower.MakeOutline());
        Require(tower.tiers.size() == 2 && tower.tiers[1].fromFloor == 6 && tower.podiumFloors == 0 &&
            tower.setback == 0.f);
        Require(tower.overrides.size() == 1 && tower.overrides[0].face == BuildingTierFaces + 2);
        Require(same(before, tower.Assemble()));
    }
}

// The base course (kit "plinth", the setting's kits): under every wall of the lowest tier,
// party walls included; a deep foundation on a masonry kit gets basement storeys of floor windows
// on its outside walls, the plinth under them; steps down from a raised entrance.
void TestBaseCourse()
{
    const auto kit = LoadBuildingKit("Assets/Apocalypse/Kits/BrickTenement/kit.json");
    Require(kit != nullptr);
    if (!kit || kit->plinth.mesh.empty()) { Require(kit && !kit->plinth.mesh.empty()); return; }
    BuildingAssemblySpec spec;   // 4 edges: street, party, rear, party
    spec.width = 7.6f;
    spec.depth = 22.f;
    spec.floors = 5;
    spec.seed = 1;
    const auto shallow = AssembleBuilding(*kit, spec);
    Require(Count(shallow, "plinth") == 4);
    Require(Count(shallow, "basement.window") == 0);
    Require(Count(shallow, "plinth.steps") == 0);
    for (const auto& placement : shallow)
        if (placement.role == "plinth")
            Require(Near(placement.position.y, -kit->plinth.depth));

    // 8 m down: (8 - 1.5) / 3 = 2 basement storeys on the street and rear walls (not the party
    // walls), the plinth below them reaching the foundation's foot.
    spec.foundation = 8.f;
    const auto deep = AssembleBuilding(*kit, spec);
    const int storeys = int(std::floor((8.f - kit->plinth.depth) / kit->floor));
    Require(storeys == 2);
    size_t bays = 0;
    for (const auto& placement : deep)
        if (placement.role == "floor.window" && placement.floor == 1) ++bays;   // street + rear
    Require(Count(deep, "basement.window") > 0);
    Require(Count(deep, "basement.window") % size_t(storeys) == 0);
    Require(Count(deep, "basement.window") <= size_t(storeys) * 2 * bays);
    float lowest = 0.f;
    for (const auto& placement : deep)
    {
        if (placement.role == "basement.window")
        {
            Require(placement.floor < 0 && placement.floor >= -storeys);
            Require(Near(placement.position.y, float(placement.floor) * kit->floor));
            lowest = std::min(lowest, placement.position.y);
        }
        if (placement.role == "plinth") Require(Near(placement.position.y, -8.f));
    }
    Require(Near(lowest, -float(storeys) * kit->floor));

    // No base course (BuildingAssembly.baseCourse off: a building seated in the ground): no
    // plinth and no basement storeys, however deep the foundation.
    spec.baseCourse = false;
    const auto seated = AssembleBuilding(*kit, spec);
    Require(Count(seated, "plinth") == 0);
    Require(Count(seated, "basement.window") == 0);
    spec.baseCourse = true;

    // The ground against the walls (groundLine, a building seated in a slope): 4 m up the rear
    // wall, nothing at the front. The rear's ground-floor bays (and the floors under 4 - 0.8 m)
    // are plain wall; the front keeps its windows and door.
    {
        BuildingAssemblySpec sunk;
        sunk.width = 7.6f;
        sunk.depth = 22.f;
        sunk.floors = 5;
        sunk.seed = 1;
        sunk.baseCourse = false;
        const auto open = AssembleBuilding(*kit, sunk);
        size_t bayBlinds = 0;
        for (const auto& placement : open)
            if (placement.role == "floor.blind" && placement.column >= 0) ++bayBlinds;
        Require(bayBlinds == 0);
        sunk.groundLine = {{0.f, 0.f, 0.f}, {7.6f, 0.f, 0.f}, {7.6f, 4.f, -22.f}, {0.f, 4.f, -22.f}};
        const auto buried = AssembleBuilding(*kit, sunk);
        size_t rearBlinds = 0, otherBlinds = 0, rearWindowsLow = 0;
        for (const auto& placement : buried)
        {
            const bool rear = placement.face >= 0 && std::abs(placement.position.z + 22.f) < .5f;
            if (placement.role == "floor.blind" && placement.column >= 0) (rear ? rearBlinds : otherBlinds) += 1;
            if (rear && placement.column >= 0 && placement.role == "floor.window" && placement.position.y + .8f <= 4.f)
                ++rearWindowsLow;
        }
        Require(rearBlinds > 0);
        Require(rearWindowsLow == 0);
        Require(Count(buried, "ground.entrance") == Count(open, "ground.entrance"));
        // The side walls rise from 0 to 4 m: their bays near the rear go plain, not the front ones.
        Require(otherBlinds < rearBlinds * 4);
    }

    // A tall ground floor (5.4 m on 3.2 m floors, the setting's Brownstone): two flights of the
    // core, the upper one without a doorway (core.flight), not one stretched flight.
    if (const auto brownstone = LoadBuildingKit("Assets/Apocalypse/Kits/Brownstone/kit.json"))
    {
        Require(!brownstone->Module("core.flight").empty());
        BuildingAssemblySpec cored;
        cored.width = 7.6f;
        cored.depth = 22.f;
        cored.floors = 4;
        cored.interior = InteriorFloorsCore;
        std::vector<const BuildingModulePlacement*> ground;
        const auto laid = AssembleBuilding(*brownstone, cored);
        for (const auto& placement : laid)
            if (placement.role == "core.stair" && placement.position.y < brownstone->ground - 1e-3f)
                ground.push_back(&placement);
        Require(ground.size() == 2);
        if (ground.size() == 2)
        {
            Require(ground[0]->mesh == brownstone->Module("core.stair"));
            Require(ground[1]->mesh == brownstone->Module("core.flight"));
            Require(Near(ground[1]->position.y, brownstone->ground / 2.f));
            Require(Near(ground[0]->scale.y, brownstone->ground / 2.f / brownstone->floor));
        }
    }

    spec.foundation = 0.f;
    spec.entranceDrop = 0.9f;
    const auto raised = AssembleBuilding(*kit, spec);
    Require(Count(raised, "plinth.steps") == 1 + size_t(std::ceil(0.9f / 0.18f)));
}

// Ruined facades (BuildingAssemblySpec::ruinOpenings): a damaged masonry building loses clusters
// of upper bays, a partly collapsed one more and part of its top floor; seeded (the same twice),
// never the ground floor; 0 leaves the facade whole.
void TestRuinOpenings()
{
    const auto kit = LoadBuildingKit("Assets/Apocalypse/Kits/BrickTenement/kit.json");
    Require(kit != nullptr);
    if (!kit) return;
    BuildingAssemblySpec spec;
    spec.width = 15.2f;
    spec.depth = 22.f;
    spec.floors = 6;
    spec.seed = 7;
    const auto bays = [](const std::vector<BuildingModulePlacement>& placements, int floor) {
        size_t n = 0;
        for (const auto& placement : placements)
            if (!placement.overlay && placement.role.rfind("floor.", 0) == 0 && placement.size.x > 0.f &&
                (floor < 0 ? placement.floor >= 1 : placement.floor == floor))
                ++n;
        return n;
    };
    const auto whole = AssembleBuilding(*kit, spec);
    const size_t upper = bays(whole, -1);
    Require(upper > 20);
    spec.ruin = RuinDamaged;
    const auto damaged = AssembleBuilding(*kit, spec);
    const size_t lost = upper - bays(damaged, -1);
    Require(lost >= size_t(std::lround(.06 * double(upper))) && lost < upper / 4);
    Require(Count(damaged, "ground.window") + Count(damaged, "ground.shop") + Count(damaged, "ground.entrance") ==
            Count(whole, "ground.window") + Count(whole, "ground.shop") + Count(whole, "ground.entrance"));
    Require(AssembleBuilding(*kit, spec).size() == damaged.size());
    // Jagged stubs (kit "ruin") against the intact bays beside the openings, on the openings' floors.
    Require(!kit->ruin.endLeft.empty() && Count(damaged, "ruin.edge") > 0);
    for (const auto& placement : damaged)
        if (placement.role == "ruin.edge")
            Require((placement.mesh == kit->ruin.endLeft || placement.mesh == kit->ruin.endRight) &&
                    placement.floor >= 1);
    spec.ruin = RuinPartlyCollapsed;
    const auto partly = AssembleBuilding(*kit, spec);
    Require(upper - bays(partly, -1) > lost);
    Require(bays(partly, spec.floors - 1) < bays(whole, spec.floors - 1));
    spec.ruinOpenings = 0.f;
    spec.ruin = RuinDamaged;
    Require(bays(AssembleBuilding(*kit, spec), -1) == upper);
    Require(Count(AssembleBuilding(*kit, spec), "ruin.edge") == 0);
}

// Breaches (BuildingAssemblySpec::breaches): a section broken out of a building. The wall's bays
// in its columns and storeys go, the floors above its lowest storey are cut back (more with each
// storey up), the floor of its lowest storey and the stair core stay, what stood on the lost
// floor goes with it. A breach to the top storey takes the crown and the roof behind it. A deep
// breach over two storeys gets a fallen slab from the upper floor down to the lower (a way up,
// no steeper than 36 degrees); at the ground floor it is a way in. Saved with the component.
void TestBreaches()
{
    const auto kit = LoadBuildingKit("Assets/Apocalypse/Kits/BrickTenement/kit.json");
    Require(kit != nullptr);
    if (!kit) return;
    BuildingAssemblySpec spec;
    spec.width = 15.2f;
    spec.depth = 22.f;
    spec.floors = 6;
    spec.seed = 7;
    spec.interior = InteriorModular;
    const float G = kit->ground, F = kit->floor;
    const auto level = [&](int f) { return f == 0 ? 0.f : G + float(f - 1) * F; };
    // The area of the slabs of a role whose top is at a height.
    const auto slabs = [](const std::vector<BuildingModulePlacement>& placements, const char* role, float top) {
        double area = 0.0;
        for (const auto& p : placements)
            if (p.role == role && p.hasMatrix && std::abs(p.matrix[3].y + p.matrix[1].y - top) < .1f)
                area += std::abs(p.matrix[0].x * p.matrix[2].z - p.matrix[0].z * p.matrix[2].x) * .5;
        return float(area);
    };
    // A wall bay (the jagged stubs beside an opening stand in the lost bays' places).
    const auto bay = [](const std::vector<BuildingModulePlacement>& placements, int face, int column, int floor) {
        const BuildingModulePlacement* found = nullptr;
        for (const auto& p : placements)
            if (!p.overlay && p.face == face && p.column == column && p.floor == floor && p.size.x > 0.f) found = &p;
        return found;
    };
    const auto whole = AssembleBuilding(*kit, spec);
    const auto* first = bay(whole, FaceFront, 1, 2);
    const auto* second = bay(whole, FaceFront, 2, 2);
    Require(first && second && Count(whole, "interior.ramp") == 0 && Count(whole, "interior.floor.edge") == 0);
    if (!first || !second) return;
    const float x0 = first->position.x, x1 = second->position.x + second->size.x;
    Require(x1 - x0 > 2.f);

    // Storeys 2-4, two bays, 6 m deep: a stepped hole, the storey above and below whole.
    spec.breaches.push_back({FaceFront, 1, 2, 2, 3, 6.f});
    const auto stepped = AssembleBuilding(*kit, spec);
    for (int floor = 2; floor <= 4; ++floor)
        for (int column = 1; column <= 2; ++column) Require(bay(stepped, FaceFront, column, floor) == nullptr);
    Require(bay(stepped, FaceFront, 0, 2) && bay(stepped, FaceFront, 3, 3) && bay(stepped, FaceFront, 1, 1) &&
        bay(stepped, FaceFront, 2, 5) && bay(stepped, FaceFront, 1, 0));
    Require(Count(stepped, "core.stair") == Count(whole, "core.stair") && Count(stepped, "core.stair") > 0);
    Require(Count(stepped, "crown.cornice") == Count(whole, "crown.cornice"));
    const float floorArea = slabs(whole, "interior.floor", level(3));
    Require(floorArea > 100.f);
    Require(Near(slabs(stepped, "interior.floor", level(2)), slabs(whole, "interior.floor", level(2)), .05f));
    Require(Near(slabs(stepped, "interior.floor", level(5)), slabs(whole, "interior.floor", level(5)), .05f));
    const float lost3 = floorArea - slabs(stepped, "interior.floor", level(3));
    const float lost4 = floorArea - slabs(stepped, "interior.floor", level(4));
    // Half the depth at storey 3, the whole at 4; ragged sides take at least 0.6 of it.
    const float wide = x1 - x0;
    Require(lost3 > wide * 3.f * .5f && lost3 < wide * 3.f + 1.f);
    Require(lost4 > lost3 * 1.6f && lost4 < wide * 6.f + 1.f);
    Require(Near(slabs(stepped, "prop.roof_tri", level(6) + kit->crown * .6f),
        slabs(whole, "prop.roof_tri", level(6) + kit->crown * .6f), .05f));
    Require(Count(stepped, "interior.floor.edge") >= 6);
    Require(Count(stepped, "ruin.edge") >= 6);
    // Nothing stands on the lost floor: no furnishing, door or partition start well inside the cut.
    for (const auto& p : stepped)
    {
        if (p.role.rfind("interior.", 0) != 0 || p.role == "interior.floor" || p.role == "interior.floor.edge") continue;
        const glm::vec3 at = p.hasMatrix ? glm::vec3(p.matrix[3]) : p.position;
        const bool inside = at.x > x0 + .3f && at.x < x1 - .3f && p.floor == 4 && -at.z < 6.f * .55f;
        Require(!inside);
    }
    // The same building twice: the same pieces.
    Require(AssembleBuilding(*kit, spec).size() == stepped.size());

    // A way in and up: the ground floor and the one above, 8 m deep. The ground bays are gone,
    // the ground floor is whole, and a slab leans from the first floor's edge down to it.
    spec.breaches = {{FaceFront, 0, 0, 3, 2, 8.f}};
    const auto entered = AssembleBuilding(*kit, spec);
    Require(bay(entered, FaceFront, 0, 0) == nullptr && bay(entered, FaceFront, 2, 1) == nullptr &&
        bay(entered, FaceFront, 1, 2) != nullptr);
    Require(Near(slabs(entered, "interior.floor", .02f), slabs(whole, "interior.floor", .02f), .05f));
    Require(slabs(entered, "interior.floor", level(1)) < floorArea - wide * 8.f * .5f);
    Require(Near(slabs(entered, "interior.floor", level(2)), floorArea, .05f));
    Require(Count(entered, "interior.ramp") == 3);
    for (const auto& p : entered)
    {
        if (p.role != "interior.ramp") continue;
        Require(p.hasMatrix && glm::determinant(glm::mat3(p.matrix)) > 0.f && p.floor == 0);
        // One of its axes runs down the slope: it drops the storey over at least its run at 36 degrees.
        bool sloped = false;
        for (int axis = 0; axis < 3; axis += 2)
        {
            const glm::vec3 v(p.matrix[axis]);
            if (std::abs(v.y) < .5f) continue;
            sloped = true;
            Require(Near(std::abs(v.y), G, .02f));
            Require(std::abs(v.y) / glm::length(glm::vec2(v.x, v.z)) <= std::tan(glm::radians(36.f)) + .01f);
        }
        Require(sloped);
    }
    // The slab stays inside the walls (a breach at the wall's end reaches past the corner).
    for (const auto& p : entered)
        if (p.role == "interior.ramp")
            for (const float u : {0.f, 1.f})
                for (const float w : {0.f, 1.f})
                {
                    const glm::vec4 q = p.matrix * glm::vec4(u, 0.f, p.mesh == kit->Prop("roof_slab") ? -w : w * (1.f - u), 1.f);
                    Require(q.x > .2f && q.x < spec.width - .2f && q.z < .1f && q.z > -spec.depth);
                }
    // Too shallow for a slab to lean: none.
    spec.breaches = {{FaceFront, 1, 0, 2, 2, 3.f}};
    Require(Count(AssembleBuilding(*kit, spec), "interior.ramp") == 0);
    // The wall only.
    spec.breaches = {{FaceFront, 1, 2, 2, 2, 0.f}};
    const auto wall = AssembleBuilding(*kit, spec);
    Require(bay(wall, FaceFront, 1, 2) == nullptr && bay(wall, FaceFront, 2, 3) == nullptr);
    Require(Near(slabs(wall, "interior.floor", level(3)), floorArea, .05f));

    // To the top storey: the crown over it and the roof behind go too.
    spec.breaches = {{FaceFront, 1, 4, 2, 2, 5.f}};
    const auto open = AssembleBuilding(*kit, spec);
    Require(Count(open, "crown.cornice") == Count(whole, "crown.cornice") - 2);
    const float roofTop = level(6) + kit->crown * .6f;
    Require(slabs(whole, "prop.roof_tri", roofTop) > 100.f);
    Require(slabs(open, "prop.roof_tri", roofTop) < slabs(whole, "prop.roof_tri", roofTop) - wide * 5.f * .5f);
    Require(slabs(open, "interior.floor", level(5)) < floorArea - wide * 5.f * .5f);
    Require(Near(slabs(open, "interior.floor", level(4)), floorArea, .05f));

    // At the wall's end the plain strip and the corner pier go with it (cut, not removed whole).
    spec.breaches = {{FaceFront, 0, 2, 1, 2, 4.f}};
    const auto corner = AssembleBuilding(*kit, spec);
    Require(bay(corner, FaceFront, 0, 2) == nullptr && bay(corner, FaceFront, 0, 3) == nullptr);
    float pierLow = 0.f, pierHigh = 0.f;
    for (const auto& p : corner)
        if (p.role == "corner.outer" && glm::length(glm::vec2(p.position.x, p.position.z)) < .1f)
        {
            if (p.position.y < 1.f) pierLow = p.position.y + p.scale.y;
            else pierHigh = p.position.y;
        }
    Require(Near(pierLow, level(2), .05f) && Near(pierHigh, level(4), .05f));

    // The stair core is never cut: a breach over it stops short of it on every storey.
    const BuildingModulePlacement* core = nullptr;
    for (const auto& p : whole) if (p.role == "core.stair" && !core) core = &p;
    Require(core != nullptr);
    if (core)
    {
        spec.breaches = {{FaceFront, 0, 1, 16, 5, 40.f}};
        const auto gutted = AssembleBuilding(*kit, spec);
        Require(Count(gutted, "core.stair") == Count(whole, "core.stair"));
        // Floor is left around the core at the top storey's floor.
        Require(slabs(gutted, "interior.floor", level(5)) > kit->pieces.core.x * kit->pieces.core.y);
        Require(slabs(gutted, "interior.floor", level(5)) < floorArea * .9f);
    }

    // A tower: its blocks go the same way (no stubs: curtain wall), the core stays.
    if (const auto tower = LoadBuildingKit("Assets/Apocalypse/Kits/GlassTowerModernist/kit.json"))
    {
        BuildingAssemblySpec high;
        high.width = 30.f;
        high.depth = 30.f;
        high.floors = 14;
        high.seed = 3;
        high.interior = InteriorModular;
        const auto intact = AssembleBuilding(*tower, high);
        high.breaches = {{FaceFront, 1, 5, 2, 4, 7.f}};
        const auto holed = AssembleBuilding(*tower, high);
        size_t before = 0, after = 0;
        for (const auto& p : intact) before += p.role.rfind("floor.block", 0) == 0;
        for (const auto& p : holed) after += p.role.rfind("floor.block", 0) == 0;
        Require(after < before && Count(holed, "ruin.edge") == 0);
        Require(Count(holed, "core.stair") == Count(intact, "core.stair"));
        Require(Count(holed, "interior.floor") != Count(intact, "interior.floor"));
    }
    else Require(false);

    // Saved with the component, part of its signature; none: no list written.
    Engine::Scene::Scene scene;
    auto* building = scene.AddObject("Breached")->AddComponent<BuildingAssembly>();
    building->kitAsset = "Assets/Apocalypse/Kits/BrickTenement/kit.json";
    building->width = 15.2f;
    building->depth = 22.f;
    building->floors = 6;
    building->seed = 7;
    building->disarray = .5f;
    Require(!building->Serialize().Has("breaches"));
    const size_t pieces = building->Assemble().size();
    building->breaches.push_back({FaceFront, 1, 2, 2, 3, 6.f});
    Require(building->Assemble().size() != pieces);
    const std::string saved = Engine::Serialization::SceneSerializer::SaveToString(scene);
    Engine::Scene::Scene loaded;
    Require(Engine::Serialization::SceneSerializer::LoadFromString(loaded, saved));
    BuildingAssembly* copy = nullptr;
    for (auto* candidate : loaded.GetComponents<BuildingAssembly>()) copy = candidate;
    Require(copy && copy->breaches.size() == 1 && Near(copy->disarray, .5f));
    if (copy && copy->breaches.size() == 1)
    {
        const auto& b = copy->breaches[0];
        Require(b.face == FaceFront && b.column == 1 && b.floor == 2 && b.columns == 2 && b.floors == 3 && Near(b.depth, 6.f));
        Require(copy->Assemble().size() == building->Assemble().size());
    }
}

// Shared prefab parts apply changes incrementally (a part with thousands of blocks costs its
// changes per frame, not its size): the mesh's block list after attach, activate and release,
// small blocks merged per cell, a cell's merged block kept while its members stay the same.
// The far mesh cache file keeps what was baked: positions within the quantization step,
// indices exactly, colours and kept surfaces with their material and UVs.
// Far meshes of a building with an interior keep its floor slabs and clear glass (its own
// surface) in the levels below floorLevels, never its furniture; the last level and a building
// without an interior merge the glass opaque as before.
void TestFarMeshFloors()
{
    const auto tenement = LoadBuildingKit("Assets/Buildings/Kits/BrickTenement/kit.json");
    Require(tenement != nullptr && !tenement->clearGlassMaterial.empty());
    if (!tenement || tenement->clearGlassMaterial.empty()) return;
    BuildingAssembly building;
    building.floors = 5;
    building.seed = 7;
    building.interior = InteriorModular;
    building.tiers.push_back({0, {{0, 0}, {14, 0}, {14, -16}, {0, -16}},
        {EdgeStreet, EdgeStreet, EdgeRear, EdgeStreet}, {}});
    BuildingFarMeshSettings settings;
    const auto bake = [&](const BuildingAssembly& b, int floorLevels) {
        settings.floorLevels = floorLevels;
        BuildingFarMesh mesh;
        std::string error;
        Require(BakeBuildingFarMesh(b, settings, mesh, error));
        Require(mesh.levels.size() == settings.levels.size());
        return mesh;
    };
    const auto clearGlass = [&](const BuildingFarMeshLevel& level) {
        size_t triangles = 0;
        for (const auto& surface : level.surfaces)
            if (surface.material == tenement->clearGlassMaterial) triangles += surface.indices.size() / 3;
        return triangles;
    };
    // Upward-facing opaque area inside the walls between the ground and the roof: the floors.
    const auto floorArea = [&](const BuildingFarMeshLevel& level, float top) {
        double area = 0.0;
        for (size_t i = 0; i + 2 < level.indices.size(); i += 3)
        {
            glm::vec3 p[3];
            for (int k = 0; k < 3; ++k)
            {
                const auto& v = level.vertices[level.indices[i + size_t(k)]];
                p[k] = {v.pos[0], v.pos[1], v.pos[2]};
            }
            const glm::vec3 face = glm::cross(p[1] - p[0], p[2] - p[0]);
            const glm::vec3 centre = (p[0] + p[1] + p[2]) / 3.f;
            if (face.y > 0.f && glm::abs(face.y) > .9f * glm::length(face) && centre.y > 1.f &&
                centre.y < top - 1.f && centre.x > 1.f && centre.x < 13.f && centre.z < -1.f && centre.z > -15.f)
                area += .5 * glm::length(face);
        }
        return area;
    };
    const auto open = bake(building, 2), closed = bake(building, 0);
    const size_t last = settings.levels.size() - 1;
    std::cout << "Far mesh floors: level 0 floor area " << floorArea(open.levels[0], open.maximum.y) << " m2 (closed "
              << floorArea(closed.levels[0], closed.maximum.y) << "), clear glass " << clearGlass(open.levels[0]) << " / "
              << clearGlass(open.levels[1]) << " / " << clearGlass(open.levels[last]) << " triangles; level 0 "
              << open.levels[0].Triangles() << " vs " << closed.levels[0].Triangles() << " triangles\n";
    // The upper floors (4 over the ground) laid inside, over what the shell has there (the roof
    // under its parapet): at least 3 x 12 x 14 m more.
    Require(floorArea(open.levels[0], open.maximum.y) - floorArea(closed.levels[0], closed.maximum.y) > 3.0 * 12.0 * 14.0);
    Require(clearGlass(open.levels[0]) > 0 && clearGlass(open.levels[1]) > 0);
    Require(clearGlass(open.levels[last]) == 0 && clearGlass(closed.levels[0]) == 0);
    Require(open.levels[last].Triangles() == closed.levels[last].Triangles());
    // No furniture: a Modular interior's props would add thousands of triangles over the floors.
    Require(open.levels[0].Triangles() < closed.levels[0].Triangles() * 2);
    // Without an interior: unchanged by floorLevels (glass merged opaque, no floors).
    // floorLevels is part of the key (a change rebakes).
    settings.floorLevels = 2;
    const uint64_t key2 = BuildingFarMeshKey(building, settings);
    settings.floorLevels = 0;
    Require(key2 != BuildingFarMeshKey(building, settings));
    building.interior = InteriorNone;
    const auto shellOpen = bake(building, 2), shellClosed = bake(building, 0);
    Require(clearGlass(shellOpen.levels[0]) == 0);
    Require(shellOpen.levels[0].Triangles() == shellClosed.levels[0].Triangles());
}

void TestFarMeshCellRoundTrip()
{
    BuildingFarMeshCell cell;
    cell.keys = {0x1234567890abcdefull, 42};
    for (int b = 0; b < 2; ++b)
    {
        BuildingFarMesh mesh;
        mesh.minimum = glm::vec3(-10.f, 0.f, -5.f);
        mesh.maximum = glm::vec3(10.f, 300.f + float(b), 5.f);
        mesh.sourceTriangles = 1000 + uint64_t(b);
        for (int l = 0; l < 2; ++l)
        {
            BuildingFarMeshLevel level;
            for (int i = 0; i < 300; ++i)
            {
                Mesh::Vertex vertex{};
                vertex.pos[0] = -10.f + float(i % 20); vertex.pos[1] = float(i); vertex.pos[2] = (i % 3) - 1.f;
                vertex.normal[1] = 1.f;
                vertex.color[0] = .5f; vertex.color[1] = .25f; vertex.color[2] = 1.f; vertex.color[3] = 1.f;
                level.vertices.push_back(vertex);
            }
            for (uint32_t i = 0; i + 2 < 300; ++i) { level.indices.push_back(i); level.indices.push_back(299 - i); level.indices.push_back(i + 2); }
            BuildingFarMeshLevel::Surface glass{"glass.material", level.vertices, {0, 1, 2, 2, 1, 3}};
            glass.vertices[3].uv[0] = .75f;
            level.surfaces.push_back(glass);
            mesh.levels.push_back(level);
        }
        cell.buildings.push_back(mesh);
    }
    const auto path = (std::filesystem::temp_directory_path() / "far_mesh_roundtrip.farmesh").string();
    Require(WriteBuildingFarMeshCell(path, cell));
    BuildingFarMeshCell read;
    Require(ReadBuildingFarMeshCell(path, read));
    std::filesystem::remove(path);
    Require(read.keys == cell.keys && read.buildings.size() == 2);
    for (size_t b = 0; b < 2; ++b)
    {
        const auto &a = cell.buildings[b], &r = read.buildings[b];
        Require(r.sourceTriangles == a.sourceTriangles && r.levels.size() == a.levels.size());
        for (size_t l = 0; l < a.levels.size(); ++l)
        {
            Require(r.levels[l].indices == a.levels[l].indices);
            Require(r.levels[l].vertices.size() == a.levels[l].vertices.size());
            float worst = 0.f;
            for (size_t i = 0; i < a.levels[l].vertices.size(); ++i)
                for (int k = 0; k < 3; ++k)
                    worst = std::max(worst, std::abs(r.levels[l].vertices[i].pos[k] - a.levels[l].vertices[i].pos[k]));
            Require(worst < .005f);
            Require(std::abs(r.levels[l].vertices[5].color[1] - .25f) < .01f && std::abs(r.levels[l].vertices[5].normal[1] - 1.f) < .01f);
            Require(r.levels[l].surfaces.size() == 1 && r.levels[l].surfaces[0].material == "glass.material");
            Require(r.levels[l].surfaces[0].indices == a.levels[l].surfaces[0].indices);
            Require(r.levels[l].surfaces[0].vertices[3].uv[0] == .75f);
        }
    }
}

void TestSharedPartsIncremental()
{
    Engine::Scene::Scene scene;
    auto source = std::make_shared<Mesh>();
    std::vector<Mesh::Vertex> vertices(3);
    vertices[1].pos[0] = 1.f;
    vertices[2].pos[2] = 1.f;
    Require(source->SetIndexedGeometry(std::move(vertices), {0, 1, 2}));
    auto registry = SharedPrefabParts::For(scene);
    SharedPrefabParts::Part part;
    part.key = "test part";
    part.name = "test";
    part.source = source;
    part.ranges = {{0, 3, 0, 0}};
    part.mergeCell = 10.f;
    // A block of `count` placements at x.
    const auto attach = [&](float x, size_t count) {
        auto data = std::make_shared<Mesh::InstanceData>();
        for (size_t i = 0; i < count; ++i)
            data->transforms.push_back({{glm::vec4(1, 0, 0, x), glm::vec4(0, 1, 0, 0), glm::vec4(0, 0, 1, 0)}});
        auto handle = registry->Attach(scene, part, {data, glm::vec3(x, 0, 0), glm::vec3(x + .5f, 1, .5f)});
        SharedPrefabParts::Activate(handle);
        return std::make_pair(handle, data);
    };
    Mesh* mesh = nullptr;
    for (auto* candidate : scene.GetComponents<Mesh>()) mesh = candidate;
    const auto placements = [&] {
        size_t total = 0;
        for (const auto& block : mesh->GetInstanceBlocks()) total += block.data ? block.data->transforms.size() : 0;
        return total;
    };
    auto a = attach(1.f, 1), b = attach(2.f, 1), c = attach(55.f, 1);
    auto big = attach(200.f, SharedPrefabParts::MergeLimit + 36);   // too big to merge: its own slot
    for (auto* candidate : scene.GetComponents<Mesh>()) mesh = candidate;
    Require(mesh != nullptr);
    if (!mesh) return;
    SharedPrefabParts::Flush(scene);
    // Cell (0, 0) merged from a and b, cell (5, 0) is c's own block, the big block loose.
    Require(mesh->GetInstanceBlocks().size() == 3 && placements() == 3 + SharedPrefabParts::MergeLimit + 36);
    const auto findData = [&](const std::shared_ptr<Mesh::InstanceData>& data) {
        for (const auto& block : mesh->GetInstanceBlocks()) if (block.data == data) return true;
        return false;
    };
    Require(findData(c.second) && findData(big.second) && !findData(a.second));
    // Releasing b: its cell is merged again (a alone: a's own block); c's cell untouched.
    b.first.reset();
    SharedPrefabParts::Flush(scene);
    Require(mesh->GetInstanceBlocks().size() == 3 && findData(a.second) && findData(c.second));
    // The big block leaves; the list closes the gap.
    big.first.reset();
    SharedPrefabParts::Flush(scene);
    Require(mesh->GetInstanceBlocks().size() == 2 && placements() == 2 && findData(a.second) && findData(c.second));
    // A block added to a's cell merges with it.
    auto d = attach(3.f, 2);
    SharedPrefabParts::Flush(scene);
    Require(mesh->GetInstanceBlocks().size() == 2 && placements() == 4 && !findData(a.second) && findData(c.second));
    // Everything gone: the part is disabled with an empty list.
    a.first.reset(); c.first.reset(); d.first.reset();
    SharedPrefabParts::Flush(scene);
    Require(mesh->GetInstanceBlocks().empty() && mesh->Owner && !mesh->Owner->enabled);
}

// Hybrid colliders (user decision 2026-12-07): pieces that are closed boxes collide as boxes,
// the rest as triangles. A tenement's assembled pieces, as BuildColliders lists them, turned and
// moved like a placed building: some pieces become boxes, and rays through the physics world
// hit where they hit the pieces' triangles.
void TestHybridColliders()
{
    const auto kit = LoadBuildingKit("Assets/Buildings/Kits/BrickTenement/kit.json");
    Require(kit != nullptr);
    if (!kit) return;
    // The L tenement of TestInteriors, with rooms: floors and partitions are the likely boxes.
    BuildingAssemblySpec spec;
    spec.floors = 4;
    spec.seed = 21;
    spec.tiers.push_back({0, {{0, 0}, {12, 0}, {12, -6}, {6, -6}, {6, -14}, {0, -14}},
        {EdgeStreet, EdgeStreet, EdgeRear, EdgeRear, EdgeRear, EdgeStreet}, {}});
    spec.interior = InteriorModular;
    // The building turned 30 degrees and moved, as a placed building's frame would carry it.
    const glm::mat4 frame = glm::rotate(glm::translate(glm::mat4(1.f), glm::vec3(3.f, 0.f, -2.f)),
        glm::radians(30.f), glm::vec3(0.f, 1.f, 0.f));
    std::vector<BuildingAssembly::CollisionPiece> pieces;
    for (const auto& placement : AssembleBuilding(*kit, spec))
    {
        if (placement.overlay || placement.mesh.empty() || placement.role.rfind("interior.debris.", 0) == 0) continue;
        if (placement.role.rfind("interior.prop.", 0) == 0) continue;   // furniture: footprints below
        const bool interiorPiece = placement.role.rfind("core.", 0) == 0 ||
            placement.role.rfind("interior.", 0) == 0 || placement.role == "prop.roof_tri";
        if (!interiorPiece && placement.role.rfind("prop.", 0) == 0) continue;
        // As BuildColliders: the shell at its last distance level.
        std::string path = placement.mesh;
        if (!interiorPiece)
            if (const auto chain = kit->lods.find(path); chain != kit->lods.end())
                for (auto level = chain->second.rbegin(); level != chain->second.rend(); ++level)
                    if (!level->empty()) { path = *level; break; }
        pieces.emplace_back(path, frame * placement.Matrix());
    }
    // Two furnishing footprints (unit boxes scaled to 1.2 x 0.9 x 0.6 m), as BuildColliders adds them.
    pieces.emplace_back(std::string{}, glm::scale(frame * glm::translate(glm::mat4(1.f), {2.f, 0.f, -5.f}), {1.2f, .9f, .6f}));
    pieces.emplace_back(std::string{}, glm::scale(frame * glm::translate(glm::mat4(1.f), {4.f, 3.f, -9.f}), {.8f, .9f, .8f}));
    std::vector<glm::vec3> points;
    std::vector<uint32_t> indices;
    BuildingAssembly::GatherCollisionTriangles(pieces, points, indices);
    size_t boxes = 0, shapeTriangles = 0;
    auto shape = BuildingAssembly::PrepareCollisionShape(pieces, glm::vec3(1.f), boxes, shapeTriangles);
    std::cout << "Hybrid colliders: " << indices.size() / 3 << " triangles; shape " << boxes << " boxes, "
              << shapeTriangles << " triangles\n";
    // This kit's only closed module is corner_inner (corner_outer and roof_slab lack a bottom,
    // partitions their ends, the rest have openings): it and the two footprints become boxes.
    Require(shape != nullptr && boxes >= 3 && shapeTriangles < indices.size() / 3);
    if (!shape) return;

    // The collider object as BuildingAssembly::AddColliderObject makes it.
    Engine::Scene::Scene scene;
    auto* object = scene.AddObject("Colliders");
    std::vector<Mesh::Vertex> vertices(points.size());
    for (size_t i = 0; i < points.size(); ++i)
    {
        vertices[i].pos[0] = points[i].x; vertices[i].pos[1] = points[i].y; vertices[i].pos[2] = points[i].z;
        vertices[i].normal[1] = 1.f;
    }
    auto* mesh = object->AddComponent<Mesh>();
    Require(mesh->SetIndexedGeometry(std::move(vertices), std::vector<uint32_t>(indices)));
    auto* collider = object->AddComponent<MeshObjectCollider>();
    collider->convex = false;
    collider->SetPreparedTriangleShape(std::move(shape), mesh, mesh->GetAuthoredGeometryRevision(), glm::vec3(1.f));
    auto* body = object->AddComponent<RigidBody>();
    body->bodyType = "Static";
    body->useGravity = false;
    scene.GetPhysics().Step(1.0 / 60.0);

    const auto triangleHit = [&](glm::vec3 origin, glm::vec3 direction, float reach) {
        float best = reach;
        bool any = false;
        for (size_t i = 0; i + 2 < indices.size(); i += 3)
        {
            const glm::vec3 a = points[indices[i]], b = points[indices[i + 1]], c = points[indices[i + 2]];
            const glm::vec3 e1 = b - a, e2 = c - a, p = glm::cross(direction, e2);
            const float det = glm::dot(e1, p);
            if (std::abs(det) < 1e-9f) continue;
            const glm::vec3 t = origin - a;
            const float u = glm::dot(t, p) / det;
            if (u < 0.f || u > 1.f) continue;
            const glm::vec3 q = glm::cross(t, e1);
            const float v = glm::dot(direction, q) / det;
            if (v < 0.f || u + v > 1.f) continue;
            const float distance = glm::dot(e2, q) / det;
            if (distance > 0.f && distance < best) { best = distance; any = true; }
        }
        return any ? best : -1.f;
    };
    const auto physicsHit = [&](glm::vec3 origin, glm::vec3 direction, float reach) {
        for (const auto& hit : scene.GetPhysics().RaycastAll(origin, direction, reach))
            if (hit.object == object) return hit.distance;
        return -1.f;
    };
    // Rays from all four sides and from above, across the building's bounds.
    glm::vec3 low(1e9f), high(-1e9f);
    for (const auto& point : points) { low = glm::min(low, point); high = glm::max(high, point); }
    size_t rays = 0, agree = 0, hits = 0;
    const auto compare = [&](glm::vec3 origin, glm::vec3 direction) {
        const float reach = 200.f;
        const float expected = triangleHit(origin, direction, reach);
        const float found = physicsHit(origin, direction, reach);
        ++rays;
        if (expected >= 0.f) ++hits;
        if ((expected < 0.f && found < 0.f) || (expected >= 0.f && found >= 0.f && std::abs(expected - found) < .08f))
            ++agree;
    };
    for (float y = low.y + .37f; y < high.y; y += .83f)
    {
        for (float x = low.x + .21f; x < high.x; x += .61f)
        {
            compare({x, y, high.z + 20.f}, {0.f, 0.f, -1.f});
            compare({x, y, low.z - 20.f}, {0.f, 0.f, 1.f});
        }
        for (float z = low.z + .29f; z < high.z; z += .67f)
        {
            compare({low.x - 20.f, y, z}, {1.f, 0.f, 0.f});
            compare({high.x + 20.f, y, z}, {-1.f, 0.f, 0.f});
        }
    }
    for (float x = low.x + .21f; x < high.x; x += .53f)
        for (float z = low.z + .29f; z < high.z; z += .59f)
            compare({x, high.y + 20.f, z}, {0.f, -1.f, 0.f});
    std::cout << "Hybrid colliders: " << agree << " of " << rays << " rays agree (" << hits << " hit)\n";
    Require(hits > 500);
    Require(agree >= rays * 98 / 100);
}

// Alleys and back doors: an edge split into straight runs of different kinds keeps them (a wall
// half against its neighbour, the rest across an alley); runs of one kind still merge. Service
// doors on the alley wall and the first rear wall (none with backDoors 0); a fire escape that is
// not on the front goes on the alley wall before the rear one.
void TestAlleysAndBackDoors()
{
    const auto loaded = LoadBuildingKit("Assets/Apocalypse/Kits/BrickTenement/kit.json");
    Require(loaded != nullptr);
    if (!loaded) return;
    Require(!loaded->Module("ground.service").empty());
    BuildingKitDefinition kit = *loaded;
    kit.overlayRules["overlay.fire_escape"] = {1.f, 0.f};   // always, never on the front
    const std::vector<glm::vec2> outline{{0, 0}, {7.6f, 0}, {7.6f, -10}, {7.6f, -22}, {0, -22}};
    {
        std::vector<int> kinds{EdgeStreet, EdgeParty, EdgeAlley, EdgeRear, EdgeParty};
        Require(CleanBuildingOutline(outline, &kinds).size() == 5 && kinds.size() == 5 && kinds[2] == EdgeAlley);
        std::vector<int> same{EdgeStreet, EdgeRear, EdgeRear, EdgeRear, EdgeParty};
        Require(CleanBuildingOutline(outline, &same).size() == 4);
    }
    BuildingAssemblySpec spec;
    spec.floors = 5;
    spec.seed = 7;
    spec.tiers.push_back({0, outline, {EdgeStreet, EdgeParty, EdgeAlley, EdgeRear, EdgeParty}, {}});
    const auto placements = AssembleBuilding(kit, spec);
    size_t alleyDoors = 0, rearDoors = 0, partyBays = 0, alleyEscapes = 0, otherEscapes = 0;
    for (const auto& placement : placements)
    {
        if (placement.role == "ground.service") (placement.face == 2 ? alleyDoors : placement.face == 3 ? rearDoors : partyBays) += 1;
        if (placement.face == 1 && placement.column >= 0 && !placement.overlay) ++partyBays;
        if (placement.role == "overlay.fire_escape") (placement.face == 2 ? alleyEscapes : otherEscapes) += 1;
    }
    Require(alleyDoors == 1 && rearDoors == 1 && partyBays == 0);
    Require(alleyEscapes == 4 && otherEscapes == 0);   // floors 1-4 on the alley wall
    Require(Count(placements, "ground.entrance") == 1);
    spec.backDoors = 0;
    Require(Count(AssembleBuilding(kit, spec), "ground.service") == 0);
    // The component carries the setting through its spec.
    BuildingAssembly component;
    component.backDoors = 0;
    Require(component.Spec().backDoors == 0);
}

// The interior places the service doors and its partitions meet the windowed walls on piers
// (2026-12-08): a door's way in is clear of the ground floor's props and partitions and the stair
// core, a raised door has a landing inside, no window is closed, and a partition's end meets a
// window's opening (the bay's middle 70 %) only rarely.
void TestServiceDoorsFromInterior()
{
    const auto kit = LoadBuildingKit("Assets/Apocalypse/Kits/BrickTenement/kit.json");
    Require(kit != nullptr);
    if (!kit) return;
    const float wall = kit->pieces.wall;
    const glm::vec2 coreSize = kit->pieces.core;
    const std::vector<glm::vec2> outline{{0, 0}, {9.5f, 0}, {9.5f, -24}, {0, -24}};   // side alley at x = 9.5
    size_t doors = 0, closed = 0, partitionEnds = 0, acrossWindows = 0, blocked = 0, landed = 0, cored = 0;
    for (const char* ground : {"", "Assets/Apocalypse/Interiors/FloorKits/Apartments/floorkit.json"})
        for (int seed = 1; seed <= 6; ++seed)
        {
            BuildingAssemblySpec spec;
            spec.floors = 5;
            spec.seed = seed;
            spec.interior = InteriorModular;
            spec.groundFloorKit = ground;
            spec.tiers.push_back({0, outline, {EdgeStreet, EdgeAlley, EdgeRear, EdgeParty}, {}});
            const auto placements = AssembleBuilding(*kit, spec);
            for (const auto& p : placements)
                if (p.role == "floor.blind" && p.column >= 0) ++closed;
            // Partition ends at the outside walls: on a window bay's opening or its piers.
            for (const auto& p : placements)
            {
                if (p.role != "interior.partition") continue;
                const glm::vec2 a(p.position.x, p.position.z), dir(std::cos(p.yaw), -std::sin(p.yaw));
                for (const glm::vec2 end : {a, a + dir * p.scale.x})
                    for (const auto& w : placements)
                    {
                        if (w.role != "floor.window" || w.column < 0 || w.floor != p.floor) continue;
                        const glm::vec2 d(std::cos(w.yaw), -std::sin(w.yaw)), out(-d.y, d.x);
                        const glm::vec2 q = end - glm::vec2(w.position.x, w.position.z);
                        const float along = glm::dot(q, d), in = -glm::dot(q, out);
                        if (in < -.05f || in > wall + .3f || along < -.01f || along > w.size.x + .01f) continue;
                        ++partitionEnds;
                        if (along > .15f * w.size.x && along < .85f * w.size.x) ++acrossWindows;
                    }
            }
            for (const auto& door : placements)
            {
                if (door.role != "ground.service") continue;
                ++doors;
                const glm::vec2 d(std::cos(door.yaw), -std::sin(door.yaw)), in(d.y, -d.x);
                const glm::vec2 middle = glm::vec2(door.position.x, door.position.z) + d * (door.size.x * .5f) + in * wall;
                bool clear = true, hasLanding = false, behindCore = false;
                for (const auto& p : placements)
                {
                    if (p.floor != 0 && p.role != "core.stair") continue;
                    for (int k = 1; k <= 8; ++k)
                        for (const float side : {-.35f, 0.f, .35f})
                        {
                            const glm::vec2 q = middle + in * (.2f * float(k)) + d * side;
                            const glm::vec2 at(p.position.x, p.position.z);
                            if (p.role.rfind("interior.prop.", 0) == 0 && !p.hasMatrix)
                            {
                                const glm::vec2 facing(std::sin(p.yaw), std::cos(p.yaw)), right(std::cos(p.yaw), -std::sin(p.yaw));
                                const glm::vec2 local = q - (at + facing * (p.size.y * .5f));
                                if (std::abs(glm::dot(local, right)) < p.size.x * .5f && std::abs(glm::dot(local, facing)) < p.size.y * .5f)
                                    clear = false;
                            }
                            if (p.role == "interior.partition")
                            {
                                const glm::vec2 dir(std::cos(p.yaw), -std::sin(p.yaw));
                                const float s = std::clamp(glm::dot(q - at, dir), 0.f, p.scale.x);
                                if (glm::length(q - (at + dir * s)) < .08f) clear = false;
                            }
                            if (p.role == "core.stair" && k <= 6)
                            {
                                const glm::vec2 u(std::cos(p.yaw), -std::sin(p.yaw)), n(-u.y, u.x);
                                const float a = glm::dot(q - at, u), b = -glm::dot(q - at, n);
                                if (a > 0.f && a < coreSize.x && b > 0.f && b < coreSize.y) behindCore = true;
                            }
                        }
                    if (p.role == "interior.landing" && glm::length(glm::vec2(p.position.x, p.position.z) - middle) < 1.5f)
                        hasLanding = true;
                }
                blocked += clear ? 0 : 1;
                landed += hasLanding ? 1 : 0;
                cored += behindCore ? 1 : 0;
            }
        }
    std::cout << "service doors " << doors << ", blocked " << blocked << ", landings " << landed << ", behind the core "
              << cored << "; partition ends at windowed walls " << partitionEnds << ", across a window " << acrossWindows
              << ", closed windows " << closed << "\n";
    Require(doors == 24);   // 12 buildings, alley and rear
    Require(blocked == 0 && cored == 0 && landed == doors);
    Require(closed == 0 && partitionEnds > 0 && acrossWindows * 10 <= partitionEnds);
}


// The brownstone's areaway railing turns back to the facade at the ends of a street front
// (ground.railingEnd, 2026-12-08): one return at each end of a front of plain ground bays, on the
// front's line within its end margin; none beside the stoop bay; none on a shopfront.
void TestRailingEnds()
{
    const auto kit = LoadBuildingKit("Assets/Apocalypse/Kits/Brownstone/kit.json");
    Require(kit != nullptr);
    if (!kit) return;
    Require(!kit->Module("ground.railingEnd").empty());
    // A corner house on two streets.
    const std::vector<glm::vec2> outline{{0, 0}, {8.4f, 0}, {8.4f, -14}, {0, -14}};
    BuildingAssemblySpec spec;
    spec.floors = 4;
    spec.seed = 3;
    spec.backDoors = 0;
    spec.tiers.push_back({0, outline, {EdgeStreet, EdgeStreet, EdgeRear, EdgeParty}, {}});
    const auto placements = AssembleBuilding(*kit, spec);
    size_t front = 0, side = 0, astray = 0;
    for (const auto& placement : placements)
    {
        if (placement.role != "ground.railingEnd") continue;
        const glm::vec2 p(placement.position.x, placement.position.z);
        const bool onFront = std::abs(p.y) < .05f && p.x > -.05f && p.x < 8.45f;
        const bool onSide = std::abs(p.x - 8.4f) < .05f && p.y < .05f && p.y > -14.05f;
        // At an end: within a bay of the corner it closes.
        const bool atEnd = onFront ? (p.x < 2.2f || p.x > 6.2f) : (p.y > -2.2f || p.y < -11.8f);
        if (onFront && atEnd) ++front;
        else if (onSide && atEnd) ++side;
        else ++astray;
    }
    std::cout << "railing ends: front " << front << ", side street " << side << ", astray " << astray << "\n";
    // Four front ends, one of them the stoop bay's (the longer street edge is the front).
    Require(front + side == 3 && astray == 0);
    spec.groundRole = "ground.shop";
    Require(Count(AssembleBuilding(*kit, spec), "ground.railingEnd") == 0);
}

// A building with too little room in front (BuildingAssemblySpec::frontRoom) keeps its stoop,
// railing and entrance steps out of the road.
void TestFrontRoom()
{
    const auto kit = LoadBuildingKit("Assets/Apocalypse/Kits/Brownstone/kit.json");
    Require(kit != nullptr);
    if (!kit) return;
    Require(kit->frontRoom.ground == "ground.shop" && kit->frontRoom.entrance == "ground.service");
    BuildingAssemblySpec spec;
    spec.width = 8.4f;
    spec.depth = 14.f;
    spec.floors = 4;
    spec.seed = 3;
    spec.backDoors = 0;
    spec.entranceDrop = 1.5f;
    // How far out from the front (z = 0) the entrance steps reach.
    const auto stepsReach = [](const std::vector<BuildingModulePlacement>& placements) {
        float reach = 0.f;
        for (const auto& placement : placements)
            if (placement.role == "plinth.steps") reach = std::max(reach, placement.position.z);
        return reach;
    };
    const auto open = AssembleBuilding(*kit, spec);
    Require(Count(open, "ground.entrance") == 1 && Count(open, "ground.window") > 0 && Count(open, "ground.railingEnd") > 0);
    Require(stepsReach(open) > 5.f);                 // the stoop's 3.2 m and nine treads
    // Room for the stoop, not for the flight beyond it: a landing and the flight along the facade.
    spec.frontRoom = 4.6f;
    const auto turned = AssembleBuilding(*kit, spec);
    Require(Count(turned, "ground.entrance") == 1 && Count(turned, "ground.window") > 0);
    Require(Count(turned, "plinth.steps") > 3 && stepsReach(turned) <= 4.31f);
    // No room for the stoop: the door at street level, the areaway railing still fits.
    spec.frontRoom = 2.5f;
    const auto flush = AssembleBuilding(*kit, spec);
    Require(Count(flush, "ground.entrance") == 0 && Count(flush, "ground.service") >= 1 && Count(flush, "ground.window") > 0);
    Require(Count(flush, "plinth.steps") > 3 && stepsReach(flush) <= 2.21f);
    // The front on the roadbed: flush bays, no railing, no steps.
    spec.frontRoom = 1.f;
    const auto tight = AssembleBuilding(*kit, spec);
    Require(Count(tight, "ground.entrance") == 0 && Count(tight, "ground.window") == 0 && Count(tight, "ground.railingEnd") == 0);
    Require(Count(tight, "ground.shop") > 0 && Count(tight, "ground.service") >= 1 && Count(tight, "plinth.steps") == 0);
    std::cout << "front room: steps reach " << stepsReach(open) << " m open, " << stepsReach(turned) << " m at 4.6, "
              << stepsReach(flush) << " m at 2.5\n";
}

int main()
{
    Engine::Serialization::SceneSerializer::EnsureBuiltinsRegistered();
    TestHybridColliders();
    TestTenement();
    TestTower();
    TestComponentRoundTrip();
    TestOutlines();
    TestOutlineRoundTrip();
    TestInteriors();
    TestFloorKits();
    TestFloorKitRoundTrip();
    TestDefaultInteriors();
    TestTallTower();
    TestInteriorVisibility();
    TestBuildingStreaming();
    TestExcerptArchive();
    TestCityArchive();
    TestInteriorEdits();
    TestRectangleAsOutline();
    TestBaseCourse();
    TestRuinOpenings();
    TestBreaches();
    TestSharedPartsIncremental();
    TestFarMeshCellRoundTrip();
    TestFarMeshFloors();
    TestAlleysAndBackDoors();
    TestServiceDoorsFromInterior();
    TestRailingEnds();
    TestFrontRoom();
    ReportHlodBudget();
    if (g_failures)
    {
        std::cerr << g_failures << " BuildingAssembly check(s) failed\n";
        return 1;
    }
    std::cout << "BuildingAssembly tests passed\n";
    return 0;
}
