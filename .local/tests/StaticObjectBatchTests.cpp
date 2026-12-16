// Static prefab instances drawn as instanced batches at play start
// (Core/Scene/StaticObjects.h): what is batched, what stays and why.
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Physics/PrimitiveObjectCollider.h"
#include "Core/Components/UI/UIText.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Scene/Settings/SceneSettingsSerialization.h"
#include "Core/Scene/StaticObjects.h"
#include "Core/Serialization/SceneSerializer.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using Engine::Components::Material;
using Engine::Components::Mesh;
using Engine::Components::PrimitiveObjectCollider;
using Engine::Core::Object;
using Engine::Scene::Scene;
using Engine::Serialization::SceneSerializer;
namespace StaticObjects = Engine::Scene::StaticObjects;

namespace
{
void Require(bool value, const char* what)
{
    if (value) return;
    std::fprintf(stderr, "StaticObjectBatchTests failed: %s\n", what);
    std::exit(1);
}

// A prefab of a cube and a child cube, optionally with a collider or levels.
std::string Document(bool collider, bool lods, const char* mode = "Opaque")
{
    const std::string material = std::string("<components:Material><Material.alphaMode>") + mode +
        "</Material.alphaMode></components:Material>";
    const std::string mesh = std::string("<components:Mesh><Mesh.file>Assets/Mesh/diagnostic_cube.obj</Mesh.file>") +
        (lods ? "<Mesh.lodMeshes><item>Assets/Mesh/sphere.obj</item></Mesh.lodMeshes>"
                "<Mesh.gpuLod1Distance>20</Mesh.gpuLod1Distance>" : "") + "</components:Mesh>";
    const auto object = [&](const char* name, const char* x, bool solid, const std::string& children)
    {
        return std::string("<name>") + name + "</name><enabled>true</enabled><transform><Transform.position><item>" +
            x + "</item><item>0</item><item>0</item></Transform.position></transform><components>" + mesh + material +
            (solid ? "<components:PrimitiveObjectCollider />" : "") + "</components><children>" + children + "</children>";
    };
    return "<?xml version=\"1.0\" encoding=\"utf-8\"?><Prefab xmlns:components=\"urn:engine-components\">"
        "<version>1</version><type>prefab</type><object>" +
        object("Crate", "0", collider, "<item>" + object("Lid", "2", false, "") + "</item>") +
        "</object></Prefab>";
}

std::string WritePrefab(const char* name, const std::string& document)
{
    const std::string path = std::string(".local/static-test-") + name + ".prefab";
    FILE* file = std::fopen(path.c_str(), "wb");
    Require(file != nullptr, "write test prefab");
    std::fwrite(document.data(), 1, document.size(), file);
    std::fclose(file);
    return path;
}

Object* Add(Scene& scene, const std::string& prefab, float x, bool isStatic = true)
{
    Object* object = SceneSerializer::InstantiatePrefab(scene, prefab);
    Require(object != nullptr, "instantiate test prefab");
    object->transform.position = {x, 1.0, -3.0};
    object->transform.rotation = {0.f, .5f, 0.f};
    object->transform.scale = {1.f, 2.f, 1.f};
    object->isStatic = isStatic;
    return object;
}

std::vector<Object*> Batches(Scene& scene)
{
    std::vector<Object*> found;
    for (const auto& object : scene.GetObjects())
        if (object && object->runtimeOnly) found.push_back(object.get());
    return found;
}

bool Says(const Object& object, const char* text)
{
    for (const auto& note : StaticObjects::Describe(object))
        if (note.text.find(text) != std::string::npos) return true;
    return false;
}
}

int main()
{
    SceneSerializer::EnsureBuiltinsRegistered();
    std::vector<std::string> warnings;
    StaticObjects::SetWarningSink([&](const std::string& text) { warnings.push_back(text); });
    const std::string plain = WritePrefab("plain", Document(false, false));
    const std::string solid = WritePrefab("solid", Document(true, false));
    const std::string levels = WritePrefab("levels", Document(false, true));
    const std::string glass = WritePrefab("glass", Document(false, false, "Blend"));
    {
        // A loaded instance's overrides must survive the next save.
        Scene scene;
        Object* crate = Add(scene, plain, 0.f, false);
        crate->GetComponent<Material>()->roughnessFactor = .25f;
        crate->InvalidatePrefabOverrideCache();
        const auto saved = SceneSerializer::CaptureSceneDocument(scene);
        Scene loaded, again;
        Require(SceneSerializer::LoadFromValue(loaded, saved), "load the saved scene");
        Object* copy = loaded.GetObjects().front().get();
        Require(SceneSerializer::HasPrefabOverrides(*copy, false), "a loaded instance has its overrides");
        Require(SceneSerializer::LoadFromValue(again, SceneSerializer::CaptureSceneDocument(loaded)), "load the second save");
        Require(again.GetObjects().front()->GetComponent<Material>()->roughnessFactor == .25f,
            "overrides survive loading and saving again");
    }
    {
        Scene scene;
        scene.settings.staticBatchSize = 64.f;
        Object* first = Add(scene, plain, 10.f);
        Add(scene, plain, 20.f);
        Object* moving = Add(scene, plain, 30.f, false);
        Add(scene, plain, 200.f);            // another square
        const glm::mat4 lid = first->Children.front()->transform.GetWorldMatrix();
        Require(Says(*first, "instanced batch"), "a plain static instance is announced as batched");
        const auto result = StaticObjects::BakeForPlay(scene);
        Require(result.bakedObjects == 3 && result.bakedPrefabs == 1, "three instances batched");
        const auto batches = Batches(scene);
        Require(batches.size() == 4, "two meshes in two squares");
        Require(scene.GetObjects().size() == 4 + 2, "only the batches and the moving instance remain");
        Require(moving->GetComponent<Mesh>() != nullptr, "a moving instance stays");
        bool found = false;
        for (const Object* object : batches)
        {
            const auto* mesh = object->GetComponent<Mesh>();
            Require(mesh && mesh->IsInstanced() && object->GetComponent<Material>(), "a batch is an instanced mesh");
            const glm::mat4 world = object->transform.GetWorldMatrix();
            for (const auto& entry : mesh->GetInstanceData()->transforms)
            {
                glm::mat4 local(1.f);
                for (int row = 0; row < 3; ++row)
                    for (int column = 0; column < 4; ++column) local[column][row] = entry.rows[row][column];
                const glm::mat4 drawn = world * local;
                float error = 0.f;
                for (int column = 0; column < 4; ++column) error += glm::length(drawn[column] - lid[column]);
                found |= error < 1.e-4f;
            }
        }
        Require(found, "a child mesh is drawn where the object was");
        Require(warnings.empty(), "nothing to warn about");
    }
    {
        Scene scene;
        Object* first = Add(scene, solid, 0.f);
        Add(scene, solid, 5.f);
        Require(StaticObjects::BakeForPlay(scene).bakedObjects == 2, "instances with colliders are batched");
        Require(first->GetComponent<PrimitiveObjectCollider>() != nullptr, "the collider stays");
        Require(!first->GetComponent<Mesh>() && !first->Children.front()->GetComponent<Mesh>(),
            "the drawn components are gone");
        Require(first->transform.position.y == 1.0, "the collider stays where it was");
    }
    {
        Scene scene;
        Add(scene, levels, 0.f);
        Add(scene, levels, 5.f);
        Require(StaticObjects::BakeForPlay(scene).bakedObjects == 2, "instances with detail levels are batched");
        const auto batches = Batches(scene);
        Require(batches.size() == 4, "one object per mesh and level");
        const auto* nearLevel = batches[0]->GetComponent<Mesh>();
        const auto* farLevel = batches[1]->GetComponent<Mesh>();
        Require(nearLevel->instanceLodBand == 0 && farLevel->instanceLodBand == 1 &&
            nearLevel->instanceLodDistances.x == 20.f && farLevel->GetInstanceData() == nearLevel->GetInstanceData() &&
            nearLevel->GetInstanceData()->maximumLod == 1, "the levels share their placements");
    }
    {
        Scene scene;
        Object* pane = Add(scene, glass, 0.f);
        Add(scene, glass, 5.f);
        Object* lone = Add(scene, plain, 10.f);
        Require(Says(*pane, "blended"), "a blended instance says why it stays");
        Object* mirrored = Add(scene, solid, 20.f);
        Add(scene, solid, 25.f);
        mirrored->transform.scale.x = -1.f;
        Require(Says(*mirrored, "mirrored"), "a mirrored instance says why it stays");
        Require(StaticObjects::BakeForPlay(scene).bakedObjects == 0, "nothing to batch");
        Require(lone->GetComponent<Mesh>() && Batches(scene).empty(), "objects are untouched");
    }
    {
        Scene scene;
        Object* named = Add(scene, plain, 0.f);
        named->name = "Named Crate";
        Add(scene, plain, 5.f);
        Add(scene, plain, 10.f);
        scene.AddObject("Label")->AddComponent<Engine::Components::UIText>()->text = "Named Crate";
        warnings.clear();
        Require(StaticObjects::BakeForPlay(scene).bakedObjects == 2, "the others are batched");
        Require(scene.FindObjectByName("Named Crate") && warnings.size() == 1 &&
            warnings.front().find("refers to the name") != std::string::npos,
            "an object a component names stays, with a warning");
    }
    {
        Scene scene;
        scene.settings.batchStaticObjects = false;
        Object* first = Add(scene, plain, 0.f);
        Add(scene, plain, 5.f);
        Require(Says(*first, "setting is off"), "the setting shows in the notes");
        Require(StaticObjects::BakeForPlay(scene).bakedObjects == 0, "the setting keeps objects");
        const auto saved = Engine::Scene::SerializeSceneSettings(scene.settings);
        Engine::Model::SceneSettings loaded;
        Engine::Scene::DeserializeSceneSettings(loaded, saved);
        Require(!loaded.batchStaticObjects && loaded.staticBatchSize == scene.settings.staticBatchSize,
            "the settings round trip");
    }
    {
        Scene scene;
        Add(scene, plain, 0.f);
        Add(scene, plain, 5.f);
        size_t seen = 0;
        StaticObjects::SetBatchBuilder({{}, [&](Scene&, const std::vector<StaticObjects::PrefabBatch>& batches)
            { for (const auto& batch : batches) seen += batch.instances.size(); return seen; }});
        Require(StaticObjects::BakeForPlay(scene).bakedObjects == 2 && seen == 2, "a project's builder is used");
        StaticObjects::SetBatchBuilder({});
        Require(StaticObjects::BakeForPlay(scene).bakedObjects == 2 && Batches(scene).size() == 2,
            "an empty builder restores the default");
    }
    for (const auto& path : {plain, solid, levels, glass}) std::remove(path.c_str());
    std::puts("StaticObjectBatchTests passed");
    return 0;
}
