// Facade kits (.md/buildings_notes.md): the BuildingKit component on a
// generated building prefab (tools/building_kit.py). Its slots hold layers of
// the building's own objects (variation groups, extras such as scaffolding):
// the chosen layer shows, the slot's other layers hide, an empty layer shows
// nothing; "by placement" picks stay put for one position and vary across
// positions; objects are added to layers by path (a parent covers its
// children); the slots round-trip through a scene save.
#include "Core/Components/Buildings/BuildingKit.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/SceneSerializer.h"

#include <cstdio>
#include <iostream>
#include <set>
#include <string>

using Engine::Components::BuildingKit;
using Engine::Core::Object;

namespace
{
int g_failures = 0;
void RequireAt(bool condition, const char* text, int line)
{
    if (condition) return;
    std::cerr << "BuildingKit failed at line " << line << ": " << text << '\n';
    ++g_failures;
}
#define Require(condition) RequireAt((condition), #condition, __LINE__)

const char* Prefab = "Assets/Buildings/Prefabs/BrickTenement/BrickTenement_4bays_5floors_s1.prefab";

int SlotIndex(const BuildingKit& kit, const std::string& name)
{
    for (size_t i = 0; i < kit.slots.size(); ++i)
        if (kit.slots[i].name == name) return static_cast<int>(i);
    return -1;
}

bool Shown(const BuildingKit& kit, const std::string& path)
{
    const Object* object = kit.Find(path);
    return object && object->enabled;
}
}

int main()
{
    Engine::Serialization::SceneSerializer::EnsureBuiltinsRegistered();
    Engine::Scene::Scene scene;
    auto* building = Engine::Serialization::SceneSerializer::InstantiatePrefab(scene, Prefab);
    Require(building != nullptr);
    if (!building) return 1;
    auto* kit = building->GetComponent<BuildingKit>();
    Require(kit != nullptr);
    if (!kit) return 1;
    const int windows = SlotIndex(*kit, "Windows"), extras = SlotIndex(*kit, "Extras");
    Require(windows >= 0 && extras >= 0);
    if (windows < 0 || extras < 0) return 1;
    Require(kit->slots[size_t(windows)].layers.size() == 3);
    Require(kit->slots[size_t(extras)].layers.size() == 3 && kit->slots[size_t(extras)].layers[0].objects.empty());
    Require(kit->Find("Structure") && kit->Find("Windows - White sash") && kit->Find("Extras - Scaffolding"));
    const Object* windowGroup = kit->Find("Windows - Green sash");
    Require(windowGroup && windowGroup->Children.size() >= 16);

    // Chosen layers show, the slots' other layers hide; objects in no layer stay.
    for (auto& slot : kit->slots) slot.selected = 0;
    kit->slots[size_t(windows)].selected = 1;   // white sash
    kit->slots[size_t(extras)].selected = 1;    // scaffolding
    Require(kit->Apply() > 0);
    Require(Shown(*kit, "Windows - White sash") && !Shown(*kit, "Windows - Green sash") &&
            !Shown(*kit, "Windows - Six over six"));
    Require(Shown(*kit, "Extras - Scaffolding") && !Shown(*kit, "Extras - Wall lamps"));
    Require(Shown(*kit, "Structure"));
    // The children of a hidden group are hidden with it.
    Require(windowGroup && !windowGroup->IsEnabledInHierarchy() &&
            !windowGroup->Children.front()->IsEnabledInHierarchy());
    // An empty layer: no extras at all.
    kit->slots[size_t(extras)].selected = 0;
    kit->Apply();
    Require(!Shown(*kit, "Extras - Scaffolding") && !Shown(*kit, "Extras - Wall lamps"));
    Require(kit->Apply() == 0);   // nothing left to change
    // Editing aid: every layer shows.
    kit->showAllLayers = true;
    kit->Apply();
    Require(Shown(*kit, "Windows - Green sash") && Shown(*kit, "Extras - Wall lamps"));
    kit->showAllLayers = false;
    kit->Apply();

    // By placement: stable for one position, varied across positions; the seed reshuffles.
    kit->slots[size_t(windows)].selected = -1;
    std::set<int> picks;
    int differs = 0;
    for (int i = 0; i < 24; ++i)
    {
        building->transform.position = glm::vec3(10.f * i, 0.f, 3.f);
        const int pick = kit->Chosen(size_t(windows));
        Require(pick == kit->Chosen(size_t(windows)));
        picks.insert(pick);
        kit->seed = 7; differs += pick != kit->Chosen(size_t(windows)); kit->seed = 0;
    }
    Require(picks.size() == 3 && differs > 0);
    building->transform.position = glm::vec3(0.f);

    // Paths: there and back, including a second sibling of the same name.
    Object* structure = kit->Find("Structure");
    Require(structure && !structure->Children.empty());
    if (structure && !structure->Children.empty())
    {
        Object* part = structure->Children.front();
        Require(kit->PathOf(part) == "Structure/" + part->name && kit->Find(kit->PathOf(part)) == part);
        Object* twin = scene.AddObject(part->name);
        scene.SetParentLocal(twin, structure);
        Require(kit->PathOf(twin) == "Structure/" + part->name + "#2" && kit->Find(kit->PathOf(twin)) == twin);
        Require(kit->PathOf(building).empty() && kit->PathOf(nullptr).empty());

        // Adding to layers: a new layer named after its first object; a child of an
        // entry is covered; adding a parent drops its children's entries.
        kit->slots.push_back({"Lamps", {}, 0});
        const size_t lamps = kit->slots.size() - 1;
        const int first = kit->AddObjects(lamps, -1, {part});
        Require(first == 0 && kit->slots[lamps].layers[0].name == part->name);
        Require(kit->AddObjects(lamps, first, {structure}) == 0);
        Require(kit->slots[lamps].layers[0].objects == std::vector<std::string>{"Structure"});
        kit->AddObjects(lamps, first, {twin});
        Require(kit->slots[lamps].layers[0].objects.size() == 1);   // covered by Structure
        Require(kit->AddObjects(lamps, -1, {building}) == -1);     // the building itself: nothing below
        kit->slots.pop_back();
        scene.RemoveObject(twin);
    }

    // Saved and loaded with the scene (as the inspector edits it).
    kit->seed = 3;
    kit->slots[size_t(extras)].selected = 2;
    building->InvalidatePrefabOverrideCache();
    const std::string saved = Engine::Serialization::SceneSerializer::SaveToString(scene);
    Engine::Scene::Scene loaded;
    Require(Engine::Serialization::SceneSerializer::LoadFromString(loaded, saved));
    BuildingKit* copy = nullptr;
    for (auto* candidate : loaded.GetComponents<BuildingKit>()) copy = candidate;
    Require(copy && copy->seed == 3 && copy->slots.size() == kit->slots.size());
    if (copy)
    {
        Require(copy->slots[size_t(extras)].selected == 2 && copy->slots[size_t(windows)].selected == -1);
        Require(copy->slots[size_t(windows)].layers[1].objects == kit->slots[size_t(windows)].layers[1].objects);
        copy->Apply();
        Require(Shown(*copy, "Extras - Wall lamps") && !Shown(*copy, "Extras - Scaffolding"));
    }

    if (g_failures)
    {
        std::cerr << "BuildingKit: " << g_failures << " failures\n";
        return 1;
    }
    std::cout << "BuildingKit passed\n";
    return 0;
}
