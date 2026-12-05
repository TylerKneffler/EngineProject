#include "Core/Components/Mesh/InstancedPartDraws.h"

#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Mesh/MeshInstanceLayerData.h"
#include "Core/Components/Terrain/Objects/SharedPrefabParts.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"

#include <algorithm>
#include <cstdio>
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
            char key[96];
            std::snprintf(key, sizeof(key), "|band %d/%d|%g|%g|cull %g|layer %d%s", part.band, part.bands,
                part.distances.x, part.distances.y, part.cullDistance, owner.layer,
                part.castShadows ? "" : "|no shadows");
            SharedPrefabParts::Part sharedPart;
            sharedPart.key = keyPrefix + "|" + part.mesh + "|" + part.material + key;
            sharedPart.name = name;
            sharedPart.projectLayer = owner.layer;
            sharedPart.source = source;
            sharedPart.ranges = {{0, elements, 0, 0}};
            sharedPart.maximumLod = part.bands - 1;
            sharedPart.configure = configure;
            sharedPart.mergeCell = part.mergeCell;
            Mesh::InstanceBlock block{instances, batch.minimum, batch.maximum};
            auto handle = SharedPrefabParts::For(*scene)->Attach(*scene, sharedPart, std::move(block));
            SharedPrefabParts::Activate(handle);
            m_sharedBlocks.push_back(std::move(handle));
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
}
}
