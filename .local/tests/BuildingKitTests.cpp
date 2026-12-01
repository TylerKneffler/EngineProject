// Facade kits (.md/buildings_notes.md): the BuildingKit component on a
// generated building prefab (tools/building_kit.py): its slots load from the
// prefab, choosing an option swaps the building's matching meshes or
// materials, "by placement" picks stay put for one position and vary across
// positions, and the slots round-trip through a scene save.
#include "Core/Components/Buildings/BuildingKit.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/SceneSerializer.h"

#include <cstdio>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <map>
#include <set>
#include <string>

using Engine::Components::BuildingKit;
using Engine::Components::Material;
using Engine::Components::Mesh;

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

// File name (stem) -> how many of the building's meshes show it.
std::map<std::string, int> MeshCounts(Engine::Core::Object* root)
{
    std::map<std::string, int> counts;
    std::function<void(Engine::Core::Object*)> visit = [&](Engine::Core::Object* object)
    {
        if (auto* mesh = object->GetComponent<Mesh>())
        {
            std::string path = mesh->GetFilePath();
            path = path.substr(path.find_last_of('/') + 1);
            ++counts[path];
        }
        for (auto* child : object->Children) visit(child);
    };
    visit(root);
    return counts;
}

std::set<std::string> Materials(Engine::Core::Object* root)
{
    std::set<std::string> found;
    std::function<void(Engine::Core::Object*)> visit = [&](Engine::Core::Object* object)
    {
        if (auto* material = object->GetComponent<Material>())
        {
            std::string path = material->GetFilePath();
            found.insert(path.substr(path.find_last_of("/\\") + 1));
        }
        for (auto* child : object->Children) visit(child);
    };
    visit(root);
    return found;
}

int SlotIndex(const BuildingKit& kit, const std::string& name)
{
    for (size_t i = 0; i < kit.slots.size(); ++i)
        if (kit.slots[i].name == name) return static_cast<int>(i);
    return -1;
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
    const int windows = SlotIndex(*kit, "Windows"), shops = SlotIndex(*kit, "Shopfronts"),
              colour = SlotIndex(*kit, "Colour");
    Require(windows >= 0 && shops >= 0 && colour >= 0);
    Require(kit->slots[size_t(windows)].options.size() == 3 && kit->slots[size_t(colour)].options.size() == 4);
    if (windows < 0 || shops < 0 || colour < 0) return 1;

    // As generated (every slot by placement), counted in their base options.
    const auto before = MeshCounts(building);
    const int bays = before.count("floor_window.mesh") ? before.at("floor_window.mesh") : 0;
    std::printf("windows %d, shops %d\n", bays, before.count("ground_shop.mesh") ? before.at("ground_shop.mesh") : 0);
    Require(bays > 0);

    // Chosen: every window and shopfront swaps; nothing else does.
    kit->slots[size_t(windows)].selected = 2;   // six over six
    kit->slots[size_t(shops)].selected = 1;     // red sign
    for (auto& slot : kit->slots) if (slot.name != "Windows" && slot.name != "Shopfronts") slot.selected = 0;
    const size_t changed = kit->Apply(nullptr);
    const auto after = MeshCounts(building);
    Require(changed > 0);
    Require(after.count("floor_window__six_over_six.mesh") && after.at("floor_window__six_over_six.mesh") >= bays);
    Require(!after.count("floor_window.mesh") && !after.count("ground_shop.mesh"));
    Require(after.count("ground_shop__red_sign.mesh") == 1);
    Require(after.count("ground_entrance.mesh") && after.count("floor_blind.mesh"));   // other parts unchanged
    // A colour swaps every material.
    kit->slots[size_t(colour)].selected = 3;   // dark
    kit->Apply(nullptr);
    const auto materials = Materials(building);
    Require(materials.size() == 1 && *materials.begin() == "kit_vertex_dark.material");
    // Applying again changes nothing.
    Require(kit->Apply(nullptr) == 0);

    // By placement: the same position always picks the same option; positions vary.
    kit->slots[size_t(windows)].selected = -1;
    std::set<int> picks;
    for (int i = 0; i < 24; ++i)
    {
        building->transform.position = glm::vec3(10.f * i, 0.f, 3.f);
        const int first = kit->Chosen(size_t(windows));
        Require(first == kit->Chosen(size_t(windows)));
        picks.insert(first);
    }
    Require(picks.size() == 3);
    const int atOrigin = [&] { building->transform.position = glm::vec3(0.f); return kit->Chosen(size_t(windows)); }();
    kit->seed = 7;
    int differs = 0;
    for (int i = 0; i < 24; ++i)
    {
        building->transform.position = glm::vec3(10.f * i, 0.f, 3.f);
        kit->seed = 0; const int a = kit->Chosen(size_t(windows));
        kit->seed = 7; differs += a != kit->Chosen(size_t(windows));
    }
    Require(differs > 0);   // the seed reshuffles
    (void)atOrigin;

    // Saved and loaded with the scene.
    kit->seed = 3;
    kit->slots[size_t(shops)].selected = 2;
    building->InvalidatePrefabOverrideCache();   // as the inspector does after an edit
    const std::string saved = Engine::Serialization::SceneSerializer::SaveToString(scene);
    Engine::Scene::Scene loaded;
    Require(Engine::Serialization::SceneSerializer::LoadFromString(loaded, saved));
    BuildingKit* copy = nullptr;
    for (auto* candidate : loaded.GetComponents<BuildingKit>()) copy = candidate;
    if (copy)
        std::printf("loaded: seed %u, %zu slots, shops %d windows %d\n", copy->seed, copy->slots.size(),
            copy->slots.size() > size_t(shops) ? copy->slots[size_t(shops)].selected : -9,
            copy->slots.size() > size_t(windows) ? copy->slots[size_t(windows)].selected : -9);
    else std::printf("loaded: no BuildingKit\n");
    if (std::getenv("BUILDING_KIT_DUMP")) std::printf("%s\n", saved.substr(0, 4000).c_str());
    Require(copy && copy->seed == 3 && copy->slots.size() == kit->slots.size());
    if (copy)
    {
        Require(copy->slots[size_t(shops)].selected == 2 && copy->slots[size_t(windows)].selected == -1);
        Require(copy->slots[size_t(colour)].options[3].asset == kit->slots[size_t(colour)].options[3].asset);
    }

    if (g_failures)
    {
        std::cerr << "BuildingKit: " << g_failures << " failures\n";
        return 1;
    }
    std::cout << "BuildingKit passed\n";
    return 0;
}
