// Facade kits (.md/buildings_notes.md "Putting a building together" 4): the
// engine-side assembler (AssembleBuilding, a port of tools/building_kit.py's
// assemble / assemble_tower) and the BuildingAssembly component that holds a
// building's settings. Checks the layout against the Python reference (bays,
// entrance, floors, crown, fire escapes, sides, back, roof), options by choice
// and by seed, bay overrides (replace, remove, overlays untouched), a setback
// tower's blocks, and the settings through a scene save and load.
#include "Core/Components/Buildings/BuildingAssembler.h"
#include "Core/Components/Buildings/BuildingAssembly.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/SceneSerializer.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <set>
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
    // Python reference: 4 x (ground + 4 floors + cornice) front, fire escape on 4 floors,
    // 2 sides, 4 x 5 back windows, a roof slab, then 0-2 roof props by seed.
    Require(Count(placements, "ground.entrance") == 1);
    Require(Count(placements, "ground.shop") == 3);
    Require(Count(placements, "crown.cornice") == 4);
    Require(Count(placements, "overlay.fire_escape") == 4);
    Require(Count(placements, "floor.blind") == 2);
    Require(Count(placements, "floor.window") == 4 * 4 + 4 * 5);
    Require(Count(placements, "prop.roof_slab") == 1);
    const size_t props = Count(placements, "prop.water_tank") + Count(placements, "prop.bulkhead");
    Require(placements.size() == 51 + props && props <= 2);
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
    // The right side faces +x (its module's +z turned to +x), stretched over the depth.
    const auto* right = Bay(placements, FaceRight, 0, 0);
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
    const size_t before = AssembleBuilding(*kit, spec).size();
    spec.overrides.push_back({FaceFront, 0, 1, kit->Module("floor.blind")});
    spec.overrides.push_back({FaceBack, 3, 4, ""});
    const auto overridden = AssembleBuilding(*kit, spec);
    Require(overridden.size() == before - 1);
    const auto* blind = Bay(overridden, FaceFront, 0, 1);
    Require(blind && blind->mesh == kit->Module("floor.blind") && blind->overridden);
    Require(Bay(overridden, FaceBack, 3, 4) == nullptr);
    Require(Count(overridden, "overlay.fire_escape") == 4);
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
        const auto* side = Bay(layout, FaceLeft, 0, 0);
        Require(side && Near(side->size.x, 22.f) && side->size.y > 3.6f + 4 * 3.f);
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
        Require(blinds == 1);
        Require(rightWindows == size_t(std::lround(22.0 / 1.9)) * 5);   // 12 bays x 5 floors
        const auto* first = Bay(corner, FaceRight, 0, 0);
        Require(first && Near(first->position, {7.6f, 0.f, 0.f}));
    }
    spec.sideWindows = 0;

    // Bay overlays: the kit's choices fitted to their bay.
    Require(kit->overlayChoices.count("Awning") && kit->overlayChoices.count("Fire escape"));
    spec.bayOverlays = {{FaceFront, 1, 0, "Awning"}, {FaceRight, 0, 0, "Wall lamp"}, {FaceFront, 3, 1, "Fire escape"},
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
                // The right side (yaw 90 degrees): half its 22 m width along it runs to -z.
                Require(Near(placement.position.x, 7.6f) && Near(placement.position.z, -11.f) &&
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
    Require(Count(placements, "corner") == 8);
    Require(Count(placements, "prop.roof_slab") == 2);
    Require(Count(placements, "prop.rooftop_plant") == 1);
    // Podium floors 1-5: one 4-floor block and one single floor per column; tower 6-45: ten blocks of 4.
    Require(Count(placements, "floor.block4") == size_t(podiumColumns + 10 * towerColumns));
    Require(Count(placements, "floor.block1") == size_t(podiumColumns));
    // The tower's faces are 4-7, its first bay starting on the podium's top floor.
    const auto* towerFront = Bay(placements, 4, 0, 6);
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
}

int main()
{
    Engine::Serialization::SceneSerializer::EnsureBuiltinsRegistered();
    TestTenement();
    TestTower();
    TestComponentRoundTrip();
    if (g_failures)
    {
        std::cerr << g_failures << " BuildingAssembly check(s) failed\n";
        return 1;
    }
    std::cout << "BuildingAssembly tests passed\n";
    return 0;
}
