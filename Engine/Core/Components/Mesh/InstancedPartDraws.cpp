#include "Core/Components/Mesh/InstancedPartDraws.h"

#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Mesh/MeshInstanceLayerData.h"
#include "Core/Components/Terrain/Objects/SharedPrefabParts.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <mutex>
#include <stdexcept>

namespace Engine::Components
{
namespace
{
std::string Stem(const std::string& path)
{
    const auto slash = path.find_last_of("/\\");
    std::string stem = slash == std::string::npos ? path : path.substr(slash + 1);
    if (const auto dot = stem.rfind('.'); dot != std::string::npos) stem.resize(dot);
    return stem;
}
}

std::shared_ptr<Mesh> InstancedPartDraws::LoadSharedMesh(Engine::Graphics::IGraphicsProvider* provider,
    const std::string& path)
{
    static std::mutex mutex;
    static std::map<std::pair<Engine::Graphics::IGraphicsProvider*, std::string>, std::weak_ptr<Mesh>> cache;
    std::lock_guard lock(mutex);
    auto& slot = cache[{provider, path}];
    if (auto mesh = slot.lock()) return mesh;
    auto mesh = std::make_shared<Mesh>();
    mesh->LoadFromFile(path);
    mesh->PrepareGraphicsResources(provider);
    if (!mesh->IsReady()) throw std::runtime_error("mesh is not graphics-ready: " + path);
    slot = mesh;
    return mesh;
}

void InstancedPartDraws::Clear(Engine::Core::Object* owner)
{
    if (owner && owner->GetScene())
        for (const uint64_t id : m_objects)
            if (auto* object = owner->GetScene()->FindObjectById(id)) owner->GetScene()->RemoveObject(object);
    m_objects.clear();
    m_sharedBlocks.clear();   // detached on the next flush
}

bool InstancedPartDraws::Missing(const Engine::Core::Object& owner) const
{
    auto* scene = owner.GetScene();
    return scene && std::any_of(m_objects.begin(), m_objects.end(),
        [&](uint64_t id) { return scene->FindObjectById(id) == nullptr; });
}

void InstancedPartDraws::Build(Engine::Core::Object& owner, Engine::Graphics::IGraphicsProvider* provider,
    const std::vector<Part>& parts, bool shared, const std::string& keyPrefix)
{
    Clear(&owner);
    auto* scene = owner.GetScene();
    if (!scene) return;
    const glm::mat4 world = owner.transform.GetWorldMatrix();
    // Placement records are shared by a mesh's levels (the GPU picks one per placement).
    std::map<std::pair<const std::vector<glm::mat4>*, int>, std::shared_ptr<MeshInstanceLayerData>> records;
    // Shared parts: blocks are attached once every part is built, all in one
    // cull group (Mesh::InstanceCullGroup) whose box holds every placement's
    // geometry, so the renderer can skip the whole owner with one test.
    std::vector<std::pair<SharedPrefabParts::Part, Mesh::InstanceBlock>> sharedBlocks;
    glm::vec3 groupMinimum(std::numeric_limits<float>::max()), groupMaximum(-std::numeric_limits<float>::max());
    for (const auto& part : parts)
    {
        if (!part.transforms || part.transforms->empty() || part.mesh.empty()) continue;
        auto source = LoadSharedMesh(provider, part.mesh);
        auto& data = records[{part.transforms, part.bands}];
        if (!data)
        {
            data = std::make_shared<MeshInstanceLayerData>();
            std::vector<glm::mat4> transforms = *part.transforms;
            if (shared)
                for (auto& transform : transforms) transform = world * transform;
            std::vector<uint64_t> ids(transforms.size());
            for (size_t i = 0; i < ids.size(); ++i) ids[i] = i + 1;
            data->SetPlacements(std::move(transforms), std::move(ids));
        }
        const auto batch = data->BuildBatch(*source);
        const auto& instances = data->GetInstanceData();
        instances->maximumLod = std::max(instances->maximumLod, part.bands - 1);
        const uint32_t elements = source->GetIndexCount() ? source->GetIndexCount() : source->GetVertexCount();
        const auto configure = [&, part](Engine::Core::Object& object, Mesh& mesh) {
            mesh.useBoundsForShadowCulling = true;
            if (part.cullDistance > 0.f)
            {
                mesh.cullAfterLastLod = true;
                mesh.finalLodCullDistance = part.cullDistance;
            }
            if (part.band >= 0)
            {
                mesh.instanceLodBand = part.band;
                mesh.instanceLodDistances = part.distances;
            }
            if (part.shadowDistance > 0.f)
            {
                mesh.runtimeShadowDistance = part.shadowDistance;
                mesh.runtimeShadowFadeWidth = std::max(1.f, part.shadowDistance * .1f);
            }
            if (part.band >= 0 && part.shadowBand >= 0) mesh.fixedShadowLodBand = part.shadowBand;
            if (!part.material.empty())
            {
                auto* material = object.AddComponent<Material>();
                if (!material->LoadFromFile(part.material))
                    throw std::runtime_error("material not found: " + part.material);
                material->OnAfterDeserialize(provider);
                if (!part.castShadows) material->castsShadows = false;
            }
        };
        const std::string name = Stem(part.mesh) + (part.band >= 0 ? " (lod " + std::to_string(part.band) + ")" : "");
        if (shared)
        {
            char key[128];
            std::snprintf(key, sizeof(key), "|band %d/%d|%g|%g|cull %g|layer %d%s|shadow %g/%d", part.band, part.bands,
                part.distances.x, part.distances.y, part.cullDistance, owner.layer,
                part.castShadows ? "" : "|no shadows", part.shadowDistance, part.shadowBand);
            SharedPrefabParts::Part sharedPart;
            sharedPart.key = keyPrefix + "|" + part.mesh + "|" + part.material + key;
            sharedPart.name = name;
            sharedPart.projectLayer = owner.layer;
            sharedPart.source = source;
            sharedPart.ranges = {{0, elements, 0, 0}};
            sharedPart.maximumLod = part.bands - 1;
            sharedPart.configure = configure;
            sharedPart.mergeCell = part.mergeCell;
            // The group box: the block's bounds grown as the renderer grows a
            // block for culling (the source's farthest local extent times the
            // largest placement scale), so the group never hides a block the
            // per-block test would keep.
            const glm::vec3 reach = source->HasBounds()
                ? glm::max(glm::abs(source->GetBoundsMin()), glm::abs(source->GetBoundsMax())) : glm::vec3(0.f);
            float norm = 0.f;
            for (const auto& transform : instances->transforms)
            {
                float squares = 0.f;
                for (int row = 0; row < 3; ++row)
                    squares += glm::dot(glm::vec3(transform.rows[row]), glm::vec3(transform.rows[row]));
                norm = std::max(norm, squares);
            }
            const float radius = glm::length(reach) * std::sqrt(norm);
            groupMinimum = glm::min(groupMinimum, batch.minimum - glm::vec3(radius));
            groupMaximum = glm::max(groupMaximum, batch.maximum + glm::vec3(radius));
            sharedBlocks.emplace_back(std::move(sharedPart), Mesh::InstanceBlock{instances, batch.minimum, batch.maximum});
            continue;
        }
        auto* object = scene->AddObject(keyPrefix + " " + name);
        if (!object) throw std::runtime_error("could not create a draw object");
        object->runtimeOnly = true;
        object->layer = owner.layer;
        m_objects.push_back(scene->GetObjectId(object));
        if (!scene->SetParentLocal(object, &owner)) throw std::runtime_error("could not parent a draw object");
        auto* mesh = object->AddComponent<Mesh>();
        mesh->SetInstancedGeometry(source, instances,
            {{0, elements, 0, static_cast<uint32_t>(instances->transforms.size())}}, batch.minimum, batch.maximum);
        configure(*object, *mesh);
    }
    if (sharedBlocks.empty()) return;
    const auto group = std::make_shared<const Mesh::InstanceCullGroup>(groupMinimum, groupMaximum);
    auto& registry = *SharedPrefabParts::For(*scene);
    for (auto& [sharedPart, block] : sharedBlocks)
    {
        block.cullGroup = group;
        auto handle = registry.Attach(*scene, sharedPart, std::move(block));
        SharedPrefabParts::Activate(handle);
        m_sharedBlocks.push_back(std::move(handle));
    }
}
}
