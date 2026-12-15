#include "pch.h"
#include "Core/Scene/StaticObjects.h"

#include "Core/Components/Lighting/LightProbe.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Mesh/MeshInstanceLayerData.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <map>
#include <utility>

// The default batch builder: every mesh of a static prefab becomes instanced
// meshes, one per detail level and square of SceneSettings::staticBatchSize, on
// runtime-only objects. Instances keep their colliders as scene objects.
namespace Engine::Scene::StaticObjects
{
namespace
{
using Engine::Components::Material;
using Engine::Components::Mesh;
using Engine::Components::MeshInstanceLayerData;
using Engine::Core::Component;
using Engine::Core::Object;

// Ordinary objects draw at most these levels (Mesh::PrepareAuthoredLods).
constexpr size_t MaximumAlternates = 2;

void CollectHierarchy(Object& object, std::vector<Object*>& output)
{
    output.push_back(&object);
    for (Object* child : object.Children)
        if (child) CollectHierarchy(*child, output);
}

std::vector<std::string> LodFiles(const Mesh& mesh)
{
    std::vector<std::string> files;
    for (const std::string& file : mesh.lodMeshes)
    {
        if (file.empty() || files.size() == MaximumAlternates) break;
        files.push_back(file);
    }
    return files;
}

std::string Reject(const Object& object)
{
    if (const auto* mesh = object.GetComponent<Mesh>())
    {
        if (mesh->GetFilePath().empty())
            return "it has a mesh without a mesh file, so it stays a scene object";
        if (mesh->HasMorphTargets() || mesh->HasSurfaceOffsets())
            return "its mesh has morph targets or surface offsets, so it stays a scene object";
        if (mesh->useLightProbes)
            return "its mesh uses light probes, which light each object by its own position, "
                "so it stays a scene object";
    }
    for (const Object* child : object.Children)
        if (child)
            if (std::string reason = Reject(*child); !reason.empty()) return reason;
    return {};
}

bool HasLightProbes(const Engine::Scene::Scene& scene)
{
    for (const auto& object : scene.GetObjects())
        if (object)
            for (const Component* component : object->Components)
                if (dynamic_cast<const Engine::Components::LightProbe*>(component) ||
                    dynamic_cast<const Engine::Components::LightProbeGroup*>(component))
                    return true;
    return false;
}

std::shared_ptr<Mesh> LoadSource(const std::string& file, const Mesh& settings,
    Engine::Graphics::IGraphicsProvider* provider)
{
    auto source = std::make_shared<Mesh>();
    source->LoadFromFile(file);
    source->foliageWindStrength = settings.foliageWindStrength;
    source->foliageWindTree = settings.foliageWindTree;
    source->deformationBoundsPadding = settings.deformationBoundsPadding;
    if (provider) source->PrepareGraphicsResources(provider);
    return source;
}

// Adds the instanced objects for the same prefab part of several instances: one
// per detail level, sharing the placements. Each instance shows the level of
// its own distance, with that level's material, as it did as an object.
void AddBatchObjects(Engine::Scene::Scene& scene, const std::string& name,
    const std::vector<Object*>& parts,
    const std::vector<std::shared_ptr<Mesh>>& levels, std::vector<Object*>& created)
{
    Object& first = *parts.front();
    const Mesh& original = *first.GetComponent<Mesh>();
    // The batch sits among its instances: draw sorting and lighting that go by
    // an object's position use it.
    glm::dvec3 center(0.0);
    for (const Object* part : parts) center += part->transform.GetWorldPositionD();
    center /= double(parts.size());
    MeshInstanceLayerData placements;
    placements.Reserve(parts.size());
    for (const Object* part : parts)
    {
        glm::dmat4 world = part->transform.GetWorldMatrixD();
        world[3] -= glm::dvec4(center, 0.0);
        placements.AddPlacement(glm::mat4(world), scene.GetObjectId(part));
    }
    const auto& instances = placements.GetInstanceData();
    instances->stableId = scene.GetObjectId(&first);
    instances->maximumLod = static_cast<int>(levels.size()) - 1;
    const uint32_t count = static_cast<uint32_t>(parts.size());

    for (size_t level = 0; level < levels.size(); ++level)
    {
        Object* object = scene.AddObject(name);
        if (!object) throw std::runtime_error("an object could not be added");
        created.push_back(object);
        object->runtimeOnly = true;
        object->isStatic = true;
        object->layer = first.layer;
        object->transform.position = center;
        const std::shared_ptr<Mesh>& source = levels[level];
        const auto batch = placements.BuildBatch(*source,
            glm::vec3(std::max(0.f, source->deformationBoundsPadding)));
        auto* mesh = object->AddComponent<Mesh>();
        mesh->SetInstancedGeometry(source, batch.instances,
            {{0, source->GetIndexCount() ? source->GetIndexCount() : source->GetVertexCount(),
                0, count}}, batch.minimum, batch.maximum);
        mesh->foliageWindStrength = original.foliageWindStrength;
        mesh->foliageWindTree = original.foliageWindTree;
        mesh->deformationBoundsPadding = original.deformationBoundsPadding;
        mesh->shadowUpdates = original.shadowUpdates;
        mesh->useBoundsForShadowCulling = true;
        mesh->ownLodDistances = original.ownLodDistances;
        mesh->cullAfterLastLod = original.cullAfterLastLod;
        mesh->finalLodCullDistance = original.finalLodCullDistance;
        if (levels.size() > 1)
        {
            mesh->instanceLodBand = static_cast<int>(level);
            // The full mesh casts at every distance: by distance, an instanced
            // band's shadow changes level long before the mesh does. Static
            // casters are redrawn only with their cached cascade.
            mesh->fixedShadowLodBand = 0;
            mesh->instanceLodDistances = {std::max(0.f, original.gpuLod1Distance),
                levels.size() > 2 ? std::max(original.gpuLod1Distance, original.gpuLod2Distance)
                    : 1.e20f};
        }
        if (auto* material = first.GetComponent<Material>())
        {
            auto* copy = object->AddComponent<Material>();
            copy->CopyResolvedStateFrom(*material->GetLodMaterial(static_cast<int>(level)));
            copy->lodMaterials.clear();
            if (auto* provider = scene.GetGraphicsProvider())
                copy->PrepareGraphicsResources(provider);
        }
    }
}

// Takes the drawn components off an instance that keeps its colliders.
void RemoveDrawnComponents(const std::vector<Object*>& members)
{
    for (Object* member : members)
    {
        std::vector<Component*> drawn;
        for (Component* component : member->Components)
            if (dynamic_cast<Mesh*>(component) || dynamic_cast<Material*>(component))
                drawn.push_back(component);
        if (drawn.empty()) continue;
        for (Component* component : drawn) member->Components.remove(component);
        member->NotifyStructureChanged();
        for (Component* component : drawn)
        {
            component->FenceBackgroundWork();
            component->DispatchDestroy();
            delete component;
        }
    }
}

size_t Build(Engine::Scene::Scene& scene, const std::vector<PrefabBatch>& batches)
{
    if (HasLightProbes(scene))
    {
        Warn("Static objects are not batched: the scene has light probes, "
            "which light each object by its own position.");
        return 0;
    }
    const double span = std::clamp(std::isfinite(scene.settings.staticBatchSize)
        ? scene.settings.staticBatchSize : 64.f, 1.f, 4096.f);
    std::vector<Object*> finished;       // instances nothing is left of
    std::vector<std::vector<Object*>> kept; // members of instances with colliders
    size_t count = 0;
    for (const PrefabBatch& batch : batches)
    {
        std::vector<std::vector<Object*>> instances;
        std::vector<Object*> roots;
        for (Object* root : batch.instances)
        {
            std::vector<Object*> members;
            CollectHierarchy(*root, members);
            // Without overrides every instance has the prefab's objects.
            if (!instances.empty() && members.size() != instances.front().size()) continue;
            instances.push_back(std::move(members));
            roots.push_back(root);
        }
        if (instances.size() < 2) continue;
        using Tile = std::pair<int64_t, int64_t>;
        std::map<Tile, std::vector<size_t>> tiles;
        for (size_t index = 0; index < roots.size(); ++index)
        {
            const glm::dvec3 position = roots[index]->transform.GetWorldPositionD();
            tiles[{static_cast<int64_t>(std::floor(position.x / span)),
                static_cast<int64_t>(std::floor(position.z / span))}].push_back(index);
        }
        std::vector<Object*> created;
        try
        {
            for (size_t member = 0; member < instances.front().size(); ++member)
            {
                const Object& part = *instances.front()[member];
                const Mesh* mesh = part.GetComponent<Mesh>();
                if (!mesh || !part.IsEnabledInHierarchy()) continue;
                std::vector<std::shared_ptr<Mesh>> levels{
                    LoadSource(mesh->GetFilePath(), *mesh, scene.GetGraphicsProvider())};
                for (const std::string& file : LodFiles(*mesh))
                    levels.push_back(LoadSource(file, *mesh, scene.GetGraphicsProvider()));
                for (const auto& [tile, indices] : tiles)
                {
                    std::vector<Object*> parts;
                    parts.reserve(indices.size());
                    for (const size_t index : indices) parts.push_back(instances[index][member]);
                    AddBatchObjects(scene, "Static batch: " + part.name, parts, levels, created);
                }
            }
        }
        catch (const std::exception& error)
        {
            for (Object* object : created) scene.RemoveObject(object);
            Warn("Static instances of '" + batch.prefab + "' are not batched: " +
                error.what() + ".");
            continue;
        }
        count += instances.size();
        for (size_t index = 0; index < instances.size(); ++index)
        {
            // The candidates hold only meshes, materials, colliders and bodies.
            const bool physics = std::any_of(instances[index].begin(), instances[index].end(),
                [](const Object* member)
                {
                    return std::any_of(member->Components.begin(), member->Components.end(),
                        [](const Component* component)
                        {
                            return component && !dynamic_cast<const Mesh*>(component) &&
                                !dynamic_cast<const Material*>(component);
                        });
                });
            if (physics) kept.push_back(std::move(instances[index]));
            else finished.push_back(roots[index]);
        }
    }
    if (!count) return 0;
    scene.WaitForSceneJobs();
    scene.WaitForGpuResourceDestruction();
    for (const auto& members : kept) RemoveDrawnComponents(members);
    scene.RemoveObjects(finished);
    return count;
}
}

BatchBuilder InstancedMeshBatches()
{
    return {Reject, Build};
}
}
