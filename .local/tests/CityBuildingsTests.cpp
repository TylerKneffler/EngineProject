// City stage 4 (todo.md "City scene: post-apocalyptic Manhattan"): building
// records and the Buildings layer streamed on the terrain cells.
//   - object archive version 4: exact positions and yaws round-trip, quantized
//     layers stay as before, version 3 placements still read;
//   - per-asset cull distance in a layer's objectLods (far blocks draw boxes);
//   - the city's archive plus the "Skyline buildings" scene layer hold exactly
//     the placements of the old single layer (tools/build_city_blockout.py
//     writes them unsplit to .local/city/buildings_reference.json);
//   - the streamed layer's template keeps stretching and streamed colliders,
//     the box prefabs carry colliders, the far blocks reach the skyline layer;
//   - CityBuildingRecords: records load, lookups by BIN and by box, style kit
//     and damage overrides through a scene save and load;
//   - scene load time of the scene before stage 4 against now
//     (.local/city/blockout_before_stage4.scene, when present).
// Run from the repository root.
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Terrain/Objects/TerrainObjectArchive.h"
#include "Core/Components/Terrain/Objects/TerrainObjectLayer.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/Json.h"
#include "Core/Serialization/SceneSerializer.h"
#include "Scripts/City/CityBuildingRecords.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using Engine::Components::TerrainObjectArchive;
using Engine::Components::TerrainObjectLayer;
using Engine::Serialization::JsonValue;

namespace
{
int g_failures = 0, g_checks = 0;
void RequireAt(bool condition, const char* text, int line)
{
    ++g_checks;
    if (condition) return;
    std::cerr << "CityBuildings failed at line " << line << ": " << text << '\n';
    ++g_failures;
}
#define Require(condition) RequireAt((condition), #condition, __LINE__)

const char* const ScenePath = "Engine/Core/Assets/Scenes/City/manhattan_blockout.scene";
const char* const Archive = "Engine/Core/Assets/City/Manhattan/Terrain/world.objects";
const char* const Reference = ".local/city/buildings_reference.json";
const char* const Before = ".local/city/blockout_before_stage4.scene";

TerrainObjectLayer::Placement Make(const std::string& asset, glm::vec3 position, float yaw, glm::vec3 stretch)
{
    TerrainObjectLayer::Placement p;
    p.asset = asset;
    p.position = position;
    p.yawDegrees = yaw;
    p.stretch = stretch;
    return p;
}

void TestArchiveExact()
{
    const std::string path = (std::filesystem::temp_directory_path() / "city_buildings_test.objects").string();
    TerrainObjectArchive::Header header;
    header.extent = 1; header.cellsX = 32; header.cellsY = 32; header.cellWidth = 4.f; header.cellDepth = 4.f;
    std::vector<std::pair<std::string, JsonValue>> templates;
    for (const char* name : {"Boxes", "Trees", "Pinned"})
    {
        Engine::Core::Object holder;
        auto* layer = holder.AddComponent<TerrainObjectLayer>();
        layer->layerName = name;
        templates.emplace_back(name, layer->Serialize());
    }
    // Boxes: stretched (exact follows); Trees: plain (quantized as before);
    // Pinned: not stretched but exact asked for; positions past the cell edge.
    const std::vector<TerrainObjectLayer::Placement> boxes = {
        Make("Assets/a.prefab", {12.345678f, 7.0312f, 100.1f}, 28.917f, {12.5f, 31.25f, 9.75f}),
        Make("Assets/b.prefab", {-3.25f, -0.7f, 130.5f}, -151.3f, {1.f, 2.f, 3.f}),
        Make("Assets/a.prefab", {0.001f, 2.f, 0.f}, 0.4f, {4.f, 4.f, 4.f})};
    const std::vector<TerrainObjectLayer::Placement> trees = {
        Make("Assets/t.mesh", {64.f, 3.f, 64.f}, 45.f, glm::vec3(1.f))};
    const std::vector<TerrainObjectLayer::Placement> pinned = {
        Make("Assets/t.mesh", {1.23456f, 4.56789f, 127.9f}, 1.234f, glm::vec3(1.f))};
    const bool written = TerrainObjectArchive::Write(path, header, templates, [&](TerrainObjectArchive::Cell cell) {
        std::vector<TerrainObjectArchive::Layer> layers;
        if (cell != TerrainObjectArchive::Cell{0, 0}) return layers;
        layers.push_back({"Boxes", boxes, false});
        layers.push_back({"Trees", trees, false});
        layers.push_back({"Pinned", pinned, true});
        return layers;
    });
    Require(written);
    const auto archive = TerrainObjectArchive::Open(path);
    Require(archive != nullptr);
    if (!archive) return;
    std::vector<TerrainObjectArchive::Layer> layers;
    Require(archive->ReadCell({0, 0}, layers) && layers.size() == 3);
    if (layers.size() != 3) return;
    const auto same = [](const TerrainObjectLayer::Placement& a, const TerrainObjectLayer::Placement& b) {
        return a.asset == b.asset && a.position == b.position && a.yawDegrees == b.yawDegrees &&
            a.stretch == b.stretch && a.scale == b.scale;
    };
    for (const auto& layer : layers)
    {
        const auto& expected = layer.name == "Boxes" ? boxes : layer.name == "Trees" ? trees : pinned;
        Require(layer.placements.size() == expected.size());
        Require(layer.exact == (layer.name != "Trees"));
        for (const auto& want : expected)
        {
            const bool found = std::any_of(layer.placements.begin(), layer.placements.end(), [&](const auto& got) {
                if (layer.exact) return same(got, want);
                // Quantized as in version 3: 2 mm, 1/16 m, 1.4 degrees.
                return got.asset == want.asset && glm::length(got.position - want.position) < .07f &&
                    std::abs(got.yawDegrees - want.yawDegrees) < 1.5f;
            });
            Require(found);
        }
    }
    // A read-and-rewrite (LandscapeGenerator re-seats archives so) keeps exactness.
    const std::string copy = path + ".copy";
    Require(TerrainObjectArchive::Write(copy, archive->GetHeader(), archive->Templates(),
        [&](TerrainObjectArchive::Cell cell) {
            std::vector<TerrainObjectArchive::Layer> read;
            archive->ReadCell(cell, read);
            return read;
        }));
    if (const auto again = TerrainObjectArchive::Open(copy))
    {
        std::vector<TerrainObjectArchive::Layer> read;
        Require(again->ReadCell({0, 0}, read) && read.size() == 3);
        for (const auto& layer : read)
            if (layer.name == "Pinned")
                Require(layer.exact && layer.placements.size() == 1 && same(layer.placements[0], pinned[0]));
    }
    else Require(false);
    std::filesystem::remove(path);
    std::filesystem::remove(copy);
}

void TestCullDistance()
{
    Engine::Core::Object holder;
    auto* layer = holder.AddComponent<TerrainObjectLayer>();
    layer->objectLods["Assets/box.prefab"].cullAfterLastLod = true;
    layer->objectLods["Assets/box.prefab"].finalLodCullDistance = 6144.f;
    layer->objectLods["Assets/tree.prefab"].distances = {};
    const JsonValue saved = layer->Serialize();
    Engine::Core::Object other;
    auto* copy = other.AddComponent<TerrainObjectLayer>();
    copy->Deserialize(saved);
    const auto box = copy->GetObjectLodProfile("Assets/box.prefab");
    Require(box.cullAfterLastLod && box.finalLodCullDistance == 6144.f);
    Require(!copy->GetObjectLodProfile("Assets/tree.prefab").cullAfterLastLod);
    // Layers without one save as before (no cullDistance key).
    const std::string text = Engine::Serialization::JsonWriteCompact(saved);
    Require(text.find("cullDistance") != std::string::npos);
    Engine::Core::Object plain;
    auto* none = plain.AddComponent<TerrainObjectLayer>();
    none->objectLods["Assets/tree.prefab"].distances = {};
    Require(Engine::Serialization::JsonWriteCompact(none->Serialize()).find("cullDistance") == std::string::npos);
}

struct Box
{
    std::string asset;
    glm::dvec3 position;
    double yaw = 0;
    glm::dvec3 stretch{1.0};
};

bool Close(const Box& a, const Box& b)
{
    // f32 world positions near 10 km have 1 mm steps; cell-local ones finer.
    return a.asset == b.asset && glm::length(a.position - b.position) < 2e-3 && std::abs(a.yaw - b.yaw) < 1e-3 &&
        glm::length(a.stretch - b.stretch) < 1e-3;
}

// Matches two placement lists one to one (sorted by x, then nearest).
size_t Unmatched(std::vector<Box> want, std::vector<Box> got)
{
    const auto byX = [](const Box& a, const Box& b) { return a.position.x < b.position.x; };
    std::sort(want.begin(), want.end(), byX);
    std::sort(got.begin(), got.end(), byX);
    std::vector<bool> used(got.size(), false);
    size_t missing = 0;
    for (const auto& w : want)
    {
        auto it = std::lower_bound(got.begin(), got.end(), Box{"", w.position - glm::dvec3(.01, 0, 0)}, byX);
        bool found = false;
        for (; it != got.end() && it->position.x <= w.position.x + .01; ++it)
        {
            const size_t index = size_t(it - got.begin());
            if (!used[index] && Close(w, *it)) { used[index] = found = true; break; }
        }
        missing += !found;
    }
    return missing + size_t(std::count(used.begin(), used.end(), false));
}

void TestCityPlacements(Engine::Scene::Scene& scene)
{
    if (!std::filesystem::exists(Reference) || !std::filesystem::exists(Archive))
    {
        std::printf("city data not built (run tools/build_city_blockout.py): placement checks skipped\n");
        return;
    }
    const JsonValue reference = Engine::Serialization::JsonParseFile(Reference);
    std::map<std::string, std::vector<Box>> wanted;
    const auto& list = reference["placements"];
    for (size_t i = 0; i < list.ArraySize(); ++i)
    {
        const auto& p = list.ArrayAt(i);
        Box box{p.ArrayAt(0).AsString(),
            {p.ArrayAt(1).AsDouble(), p.ArrayAt(2).AsDouble(), p.ArrayAt(3).AsDouble()}, p.ArrayAt(4).AsDouble(),
            {p.ArrayAt(5).AsDouble(), p.ArrayAt(6).AsDouble(), p.ArrayAt(7).AsDouble()}};
        // The single layer stored f32 (TLP2): compare against what it held.
        box.position = glm::dvec3(glm::vec3(box.position));
        box.stretch = glm::dvec3(glm::vec3(box.stretch));
        box.yaw = double(float(box.yaw));
        wanted[p.ArrayAt(8).AsString()].push_back(box);
    }
    std::printf("reference: %zu placements (%zu streamed, %zu skyline)\n", list.ArraySize(),
        wanted["Buildings"].size(), wanted["Skyline buildings"].size());

    // Streamed: every archive cell's Buildings layer, to world space.
    const auto archive = TerrainObjectArchive::Open(Archive);
    Require(archive != nullptr);
    if (!archive) return;
    const auto& header = archive->GetHeader();
    const double span = header.cellsX * double(header.cellWidth);
    std::vector<Box> streamed;
    size_t cells = 0, inexact = 0, outside = 0;
    for (int z = -header.extent; z <= header.extent; ++z)
        for (int x = -header.extent; x <= header.extent; ++x)
        {
            std::vector<TerrainObjectArchive::Layer> layers;
            Require(archive->ReadCell({x, z}, layers));
            for (const auto& layer : layers)
            {
                if (layer.name != "Buildings") continue;
                ++cells;
                inexact += !layer.exact;
                for (const auto& p : layer.placements)
                {
                    // Each box lives in the cell holding its centre.
                    outside += p.position.x < 0.f || p.position.x >= span || p.position.z < 0.f || p.position.z >= span;
                    streamed.push_back({p.asset, glm::dvec3(p.position) + glm::dvec3(x * span, 0.0, z * span),
                        p.yawDegrees, glm::dvec3(p.stretch * p.scale)});
                }
            }
        }
    std::printf("archive: %zu cells, %zu boxes\n", cells, streamed.size());
    Require(inexact == 0 && outside == 0);
    Require(streamed.size() == wanted["Buildings"].size());
    Require(Unmatched(wanted["Buildings"], streamed) == 0);

    // Skyline: the scene layer.
    auto* skyline = scene.FindObjectByName("Skyline buildings");
    auto* layer = skyline ? skyline->GetComponent<TerrainObjectLayer>() : nullptr;
    Require(layer != nullptr);
    if (layer)
    {
        std::vector<Box> boxes;
        for (const auto& p : layer->placements)
            boxes.push_back({p.asset, glm::dvec3(p.position), p.yawDegrees, glm::dvec3(p.stretch * p.scale)});
        Require(Unmatched(wanted["Skyline buildings"], boxes) == 0);
        Require(layer->colliderCellSize == 128.f && layer->colliderCellRadius == 1 && layer->allowStretch);
        Require(layer->viewDistance >= 25000.f && !layer->farObjects);
    }
    if (auto* old = scene.FindObjectByName("Buildings"))
    {
        const auto* oldLayer = old->GetComponent<TerrainObjectLayer>();
        std::printf("object \"Buildings\": parent %s, layer %zu placements\n",
            old->Parent ? old->Parent->name.c_str() : "-", oldLayer ? oldLayer->placements.size() : 0);
        // The old single scene layer is gone; a loaded cell's streamed layer
        // (the editor's streaming loads cells around the viewer) is fine.
        Require(old->Parent && old->Parent->name.rfind("Terrain cell", 0) == 0);
        if (oldLayer && old->Parent)
        {
            int cx = 0, cz = 0;
            std::sscanf(old->Parent->name.c_str(), "Terrain cell %d,%d", &cx, &cz);
            std::vector<TerrainObjectArchive::Layer> layers;
            Require(archive->ReadCell({cx, cz}, layers) && !layers.empty() &&
                layers[0].placements.size() == oldLayer->placements.size());
        }
    }

    // The streamed layer as a loaded cell gets it.
    const auto* object = scene.FindObjectByName("Manhattan terrain");
    auto* manager = object ? object->GetComponent<Engine::Components::TerrainManager>() : nullptr;
    Require(manager != nullptr);
    if (!manager) return;
    Require(Engine::Components::Mesh::ResolveFilePath(manager->objectArchive) ==
        Engine::Components::Mesh::ResolveFilePath("Assets/City/Manhattan/Terrain/world.objects"));
    Require(manager->GetObjectArchive() != nullptr);   // matches the grid
    const JsonValue* streamedTemplate = archive->Template("Buildings");
    Require(streamedTemplate != nullptr);
    if (!streamedTemplate) return;
    Engine::Core::Object holder;
    auto* cellLayer = holder.AddComponent<TerrainObjectLayer>();
    cellLayer->Deserialize(*streamedTemplate);
    Require(cellLayer->layerName == "Buildings" && cellLayer->allowStretch && cellLayer->farObjects);
    Require(cellLayer->colliderCellSize == 128.f && cellLayer->colliderCellRadius == 1);
    const float nearReach = float(manager->loadedRadius) * manager->cellsX * manager->cellWidth;
    const float farReach = float(manager->farObjectRadius) * manager->cellsX * manager->cellWidth;
    Require(manager->farObjectRadius > manager->loadedRadius && cellLayer->viewDistance > nearReach);
    Require(manager->farCanopyDistance == 0.f);
    std::set<std::string> assets;
    for (const auto& box : streamed) assets.insert(box.asset);
    Require(!assets.empty());
    for (const auto& asset : assets)
    {
        // The far block rule (TerrainManagerFarObjects.cpp FarPlacements):
        // culled after its last level at a distance beyond the loaded cells.
        const auto profile = cellLayer->GetObjectLodProfile(asset);
        Require(profile.cullAfterLastLod && profile.finalLodCullDistance > nearReach &&
            std::abs(profile.finalLodCullDistance - farReach) < 1.f);
        // The prefab carries the collider the layer streams.
        std::ifstream prefab(Engine::Components::Mesh::ResolveFilePath(asset));
        std::stringstream text;
        text << prefab.rdbuf();
        Require(text.str().find("PrimitiveObjectCollider") != std::string::npos &&
            text.str().find("RigidBody") != std::string::npos);
    }
    const auto* settings = manager->GetObjectLayerSettings("Buildings");
    Require(settings != nullptr && settings->farObjects && settings->viewDistance == cellLayer->viewDistance);
    std::printf("far blocks to %.0f m; skyline layer %zu boxes\n", farReach, layer ? layer->placements.size() : 0);
}

void TestRecords(Engine::Scene::Scene& scene)
{
    auto* object = scene.FindObjectByName("Building records");
    auto* records = object ? object->GetComponent<CityBuildingRecords>() : nullptr;
    Require(records != nullptr);
    if (!records) return;
    const auto start = std::chrono::steady_clock::now();
    const auto data = records->GetData();
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    std::printf("records: %zu buildings, %zu style kits, %zu damage states, loaded in %.0f ms%s%s\n",
        data->buildings.size(), data->styleKits.size(), data->damageStates.size(), ms,
        data->error.empty() ? "" : ": ", data->error.c_str());
    Require(data->error.empty() && data->buildings.size() > 40000);
    Require(data->styleKits.size() == 10 && data->damageStates.size() >= 2);
    if (data->buildings.empty()) return;

    // Every box finds its own building; a footprint's inside finds it too.
    size_t boxes = 0, wrong = 0, special = 0, withLot = 0;
    for (const auto& building : data->buildings)
    {
        Require(records->Find(building.bin) == &building);
        special += !building.object.empty();
        withLot += !building.buildingClass.empty();
        for (const auto& box : building.boxes)
        {
            ++boxes;
            wrong += records->FindAt(box) != &building;
        }
    }
    std::printf("records: %zu boxes, %zu special, %zu with MapPLUTO lot data\n", boxes, special, withLot);
    Require(wrong == 0 && special == 90 && withLot > data->buildings.size() * 9 / 10);

    // The skyline layer's boxes, by world position (the editor's selection path).
    if (auto* skyline = scene.FindObjectByName("Skyline buildings"))
        if (auto* layer = skyline->GetComponent<TerrainObjectLayer>(); layer && !layer->placements.empty())
        {
            const auto& p = layer->placements[layer->placements.size() / 2];
            const auto* building = records->FindAt(records->ToRecordSpace(glm::dvec3(p.position)));
            Require(building && building->layer == "Skyline buildings" && building->height > 60.f);
        }

    // Overrides: set, trim when back to the generated value, save and load.
    const auto& first = data->buildings.front();
    const std::string otherKit = first.styleKit == data->styleKits[0] ? data->styleKits[1] : data->styleKits[0];
    const std::string damaged = data->damageStates.back();
    Require(records->SetStyleKit(first.bin, otherKit));
    Require(!records->SetStyleKit(first.bin, otherKit));
    Require(records->SetDamage(first.bin, damaged));
    Require(records->StyleKit(first) == otherKit && records->Damage(first) == damaged);
    Require(records->overrides.size() == 1);
    const std::string saved = Engine::Serialization::SceneSerializer::SaveToString(scene);
    Require(saved.find("CityBuildingRecords") != std::string::npos);
    Engine::Scene::Scene loaded;
    Require(Engine::Serialization::SceneSerializer::LoadFromString(loaded, saved));
    auto* copyObject = loaded.FindObjectByName("Building records");
    auto* copy = copyObject ? copyObject->GetComponent<CityBuildingRecords>() : nullptr;
    Require(copy && copy->recordsAsset == records->recordsAsset && copy->overrides.size() == 1);
    if (copy)
    {
        const auto* building = copy->Find(first.bin);
        Require(building && copy->StyleKit(*building) == otherKit && copy->Damage(*building) == damaged);
        if (building)
            std::printf("copy: bin %s kit '%s' damage '%s' (override bin '%s' kit '%s' damage '%s')\n",
                building->bin.c_str(), copy->StyleKit(*building).c_str(), copy->Damage(*building).c_str(),
                copy->overrides[0].bin.c_str(), copy->overrides[0].styleKit.c_str(), copy->overrides[0].damage.c_str());
    }
    Require(records->SetStyleKit(first.bin, first.styleKit));
    Require(records->SetDamage(first.bin, first.damage));
    Require(records->overrides.empty());
}

double LoadSeconds(const char* path, Engine::Scene::Scene& scene)
{
    const auto start = std::chrono::steady_clock::now();
    const bool loaded = Engine::Serialization::SceneSerializer::Load(scene, path);
    Require(loaded);
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}
}

int main()
{
    Engine::Serialization::SceneSerializer::EnsureBuiltinsRegistered();
    TestArchiveExact();
    TestCullDistance();
    if (!std::filesystem::exists(ScenePath))
    {
        std::cerr << "run from the repository root\n";
        return 1;
    }
    // Scene load (parse and deserialize, no graphics): before stage 4 and now,
    // each loaded twice, best of two.
    double now = 1e9, before = 1e9;
    Engine::Scene::Scene scene;
    for (int round = 0; round < 2; ++round)
    {
        if (std::filesystem::exists(Before))
        {
            Engine::Scene::Scene old;
            before = std::min(before, LoadSeconds(Before, old));
        }
        Engine::Scene::Scene fresh;
        now = std::min(now, LoadSeconds(ScenePath, round ? scene : fresh));
    }
    if (before < 1e9) std::printf("scene load: %.2f s before stage 4, %.2f s now\n", before, now);
    else std::printf("scene load: %.2f s\n", now);
    TestCityPlacements(scene);
    TestRecords(scene);
    std::printf("CityBuildings: %d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
