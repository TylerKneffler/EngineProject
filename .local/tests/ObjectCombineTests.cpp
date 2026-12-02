// Combine into mesh, object level (Engine/Editor/Core/Mesh/ObjectCombine): a
// kit building prefab (modules, glass on its own material, BuildingKit layers
// whose hidden variations must stay out) becomes one mesh per material with the
// same world bounds; modules with distance levels give a combined level chain.
// Writes Assets/Buildings/CityKitTest/CombineTest (ignored) and a scene there
// with the original and the combined copy side by side, for a capture.
#include "Engine/Editor/Core/Mesh/ObjectCombine.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/SceneSerializer.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <iostream>
#include <limits>
#include <set>

using Engine::Components::Material;
using Engine::Components::Mesh;
using Engine::Core::Object;
using Engine::Editor::CombineObjects;
using Engine::Editor::ObjectCombineSettings;

namespace
{
int g_failures = 0, g_checks = 0;
void RequireAt(bool condition, const char* text, int line)
{
    ++g_checks;
    if (condition) return;
    std::cerr << "ObjectCombine failed at line " << line << ": " << text << '\n';
    ++g_failures;
}
#define Require(condition) RequireAt((condition), #condition, __LINE__)

const char* Prefab = "Assets/Buildings/Prefabs/BrickTenement/BrickTenement_4bays_5floors_s1.prefab";
const std::filesystem::path Assets = "Engine/Core/Assets";
const std::filesystem::path Folder = Assets / "Buildings/CityKitTest/CombineTest";

struct Bounds
{
    glm::vec3 low{std::numeric_limits<float>::max()}, high{-std::numeric_limits<float>::max()};
    void Add(const glm::vec3& p) { low = glm::min(low, p); high = glm::max(high, p); }
};

// The drawn meshes under root (enabled in the hierarchy): world bounds, triangles, meshes.
void Measure(Object* object, Bounds& bounds, size_t& triangles, size_t& meshes, std::set<std::string>* files = nullptr)
{
    if (!object || !object->IsEnabledInHierarchy()) return;
    if (auto* mesh = object->GetComponent<Mesh>())
    {
        const glm::mat4 world = object->transform.GetWorldMatrix();
        for (const auto& v : mesh->GetVertices())
            bounds.Add(glm::vec3(world * glm::vec4(v.pos[0], v.pos[1], v.pos[2], 1.f)));
        triangles += (mesh->GetIndices().empty() ? mesh->GetVertices().size() : mesh->GetIndices().size()) / 3;
        ++meshes;
        if (files) files->insert(mesh->GetFilePath());
    }
    for (auto* child : object->Children) Measure(child, bounds, triangles, meshes, files);
}

bool Close(const glm::vec3& a, const glm::vec3& b, float tolerance)
{
    return glm::all(glm::lessThanEqual(glm::abs(a - b), glm::vec3(tolerance)));
}
}

int main()
{
    Engine::Serialization::SceneSerializer::EnsureBuiltinsRegistered();
    std::error_code error;
    std::filesystem::remove_all(Folder, error);

    // A tenement, moved and turned: one mesh per material, the same bounds.
    Engine::Scene::Scene scene;
    Object* building = Engine::Serialization::SceneSerializer::InstantiatePrefab(scene, Prefab);
    Require(building != nullptr);
    if (!building) return 1;
    building->transform.position = {12.f, 0.f, 4.f};
    building->transform.rotation = {0.f, 0.6f, 0.f};
    Bounds before;
    size_t trianglesBefore = 0, meshesBefore = 0;
    Measure(building, before, trianglesBefore, meshesBefore);
    std::set<const Material*> materials;
    std::function<void(Object*)> materialsOf = [&](Object* object) {
        if (!object->IsEnabledInHierarchy()) return;
        if (object->GetComponent<Mesh>()) materials.insert(object->GetComponent<Material>());
        for (auto* child : object->Children) materialsOf(child);
    };
    materialsOf(building);
    std::printf("tenement: %zu meshes, %zu triangles\n", meshesBefore, trianglesBefore);

    ObjectCombineSettings settings;
    settings.name = "Tenement";
    std::string report;
    Object* combined = CombineObjects(scene, {building}, settings, Folder, Assets, report);
    std::printf("%s\n", report.c_str());
    Require(combined != nullptr);
    if (!combined) return 1;
    Bounds after;
    size_t trianglesAfter = 0, meshesAfter = 0;
    std::set<std::string> files;
    Measure(combined, after, trianglesAfter, meshesAfter, &files);
    Require(!building->enabled);                         // the original is disabled
    Require(meshesBefore > 20);                          // a real building: many modules
    Require(meshesAfter == 2);                           // brick frame and glass
    Require(meshesAfter <= std::max<size_t>(materials.size(), 1));
    Require(trianglesAfter > 0 && trianglesAfter <= trianglesBefore);
    Require(Close(before.low, after.low, .01f) && Close(before.high, after.high, .01f));
    for (const std::string& file : files)
        Require(file.rfind("Assets/Buildings/CityKitTest/CombineTest/", 0) == 0 &&
            std::filesystem::exists(Mesh::ResolveFilePath(file)));
    // Each result mesh is drawable as loaded from its file.
    for (auto* child : combined->Children.empty() ? std::vector<Object*>{combined} : combined->Children)
        if (auto* mesh = child->GetComponent<Mesh>()) Require(!mesh->GetVertices().empty() && child->GetComponent<Material>());

    // Modules with distance levels: the result gets the levels.
    {
        Engine::Scene::Scene levels;
        const char* module = "Assets/Buildings/Kits/BrickTenement/Modules/floor_window__six_over_six.mesh";
        std::vector<Object*> parts;
        for (int i = 0; i < 3; ++i)
        {
            Object* part = levels.AddObject("Bay " + std::to_string(i));
            part->transform.position = {1.9f * i, 0.f, 0.f};
            auto* mesh = part->AddComponent<Mesh>();
            mesh->LoadFromFile(module);
            mesh->lodMeshes = {"Assets/Buildings/Kits/BrickTenement/Modules/floor_window__six_over_six_lod1.mesh",
                "Assets/Buildings/Kits/BrickTenement/Modules/floor_window__six_over_six_lod2.mesh"};
            mesh->gpuLodSelection = true;
            mesh->gpuLod1Distance = 35.f;
            mesh->gpuLod2Distance = 120.f;
            part->AddComponent<Material>();
            parts.push_back(part);
        }
        ObjectCombineSettings levelSettings;
        levelSettings.name = "Bays";
        levelSettings.originals = ObjectCombineSettings::Originals::Delete;
        std::string levelReport;
        Object* bays = CombineObjects(levels, parts, levelSettings, Folder, Assets, levelReport);
        std::printf("%s\n", levelReport.c_str());
        Require(bays != nullptr);
        auto* mesh = bays ? bays->GetComponent<Mesh>() : nullptr;
        Require(mesh && mesh->lodMeshes.size() == 2 && mesh->gpuLodSelection && mesh->gpuLod2Distance == 120.f);
        if (mesh && mesh->lodMeshes.size() == 2)
        {
            Mesh lod1, lod2;
            lod1.LoadFromFile(mesh->lodMeshes[0]);
            lod2.LoadFromFile(mesh->lodMeshes[1]);
            Require(lod1.GetIndices().size() < mesh->GetIndices().size());
            Require(lod2.GetIndices().size() < lod1.GetIndices().size());
        }
        Require(levels.FindObjectById(levels.GetObjectId(bays)) != nullptr);
        size_t remaining = 0;
        for (const auto& object : levels.GetObjects()) remaining += object && object.get() != bays ? 1 : 0;
        Require(remaining == 0);   // the originals deleted
    }

    // For a capture: the road test scene with an untouched tenement and its
    // combined copy side by side on open ground south of Kit row.
    {
        Engine::Scene::Scene road;
        Require(Engine::Serialization::SceneSerializer::Load(road, "Engine/Core/Assets/Scenes/Roads/road_test.scene"));
        Object* original = Engine::Serialization::SceneSerializer::InstantiatePrefab(road, Prefab);
        Object* copy = Engine::Serialization::SceneSerializer::InstantiatePrefab(road, Prefab);
        Require(original && copy);
        if (original && copy)
        {
            original->transform.position = {430.f, 1.f, -540.f};
            copy->transform.position = {448.f, 1.f, -540.f};
            ObjectCombineSettings sideBySide;
            sideBySide.name = "TenementRoadTest";
            sideBySide.pivot = ObjectCombineSettings::Pivot::FirstSelected;
            std::string sideReport;
            Require(CombineObjects(road, {copy}, sideBySide, Folder, Assets, sideReport) != nullptr);
            Object* camera = road.AddObject("Combine view");
            camera->transform.position = {440.f, 6.f, -508.f};
            auto* component = camera->AddComponent<Engine::Components::Camera>();
            component->active = false;
            component->useTransformRotation = false;
            component->target = {440.f, 7.f, -540.f};
            Require(Engine::Serialization::SceneSerializer::Save(road, (Folder / "combine_road_test.scene").string()));
        }
    }

    std::printf("ObjectCombine: %d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
