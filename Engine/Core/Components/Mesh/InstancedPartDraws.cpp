#include "Core/Components/Mesh/InstancedPartDraws.h"

#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Mesh/MeshInstanceLayerData.h"
#include "Core/Components/Terrain/Objects/SharedPrefabParts.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Rendering/Instancing/SharedMeshBuffers.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <future>
#include <cmath>
#include <cstdio>
#include <limits>
#include <functional>
#include <map>
#include <set>
#include <mutex>
#include <thread>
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

namespace
{
// A mesh read on the reader thread. Where the factory may create static
// vertex buffers off the scene thread (SupportsWorkerThreadStaticVertexBufferCreation),
// its vertex buffer is made there too and the index bytes prepared, so taking
// it only publishes the buffers (a city block's furnishings arrive at once:
// their uploads were most of a streamed building build, 2026-12-06).
struct LoadedMesh
{
    std::shared_ptr<Mesh> mesh;
    std::shared_ptr<Engine::Graphics::IGraphicsBuffer> vertexBuffer;
    Engine::Rendering::PreparedMeshBuffer indices;
    bool surfaceFormat = false;
};
// Shared meshes by provider and path: the drawn ones (weak: freed when no
// draw holds them) and those loading on a worker (file read and parse; the
// graphics resources are made on the scene thread when the mesh is taken,
// or only published there, see LoadedMesh).
struct SharedMeshSlot
{
    std::weak_ptr<Mesh> mesh;
    std::shared_future<LoadedMesh> loading;
};
std::mutex& SharedMeshMutex() { static std::mutex mutex; return mutex; }
std::map<std::pair<Engine::Graphics::IGraphicsProvider*, std::string>, SharedMeshSlot>& SharedMeshes()
{
    static std::map<std::pair<Engine::Graphics::IGraphicsProvider*, std::string>, SharedMeshSlot> cache;
    return cache;
}
std::shared_ptr<Mesh> ReadMesh(const std::string& path)
{
    auto mesh = std::make_shared<Mesh>();
    mesh->LoadFromFile(path);
    return mesh;
}
// ENGINE_PART_MESH_WORKER_BUFFERS=0: vertex buffers made on the scene thread (A/B).
LoadedMesh ReadMeshForProvider(const std::string& path, Engine::Graphics::IGraphicsBufferFactory* factory)
{
    static const bool workerBuffers = [] { const char* v = std::getenv("ENGINE_PART_MESH_WORKER_BUFFERS"); return !(v && v[0] == '0'); }();
    LoadedMesh loaded;
    loaded.mesh = ReadMesh(path);
    const auto& mesh = *loaded.mesh;
    // Measured here, not at its first draw (FillMeshDrawConfig on the scene thread).
    if (Mesh::PrecomputeTextureUvWorldScale()) mesh.GetTextureUvWorldScale(0);
    if (!workerBuffers || !factory || !factory->SupportsWorkerThreadStaticVertexBufferCreation() ||
        mesh.HasMorphTargets() || mesh.GetVertices().empty()) return loaded;
    try
    {
        bool surface = false;
        auto vertices = Mesh::PrepareGpuVertices(mesh.GetVertices(), true, surface);
        const uint32_t stride = surface ? uint32_t(sizeof(Engine::Model::SurfaceVertex)) : uint32_t(sizeof(Mesh::Vertex));
        loaded.vertexBuffer = Engine::Rendering::AcquireMeshBuffer(factory,
            Engine::Graphics::IGraphicsBuffer::Usage::VertexBuffer, vertices.bytes.data(), vertices.bytes.size(),
            stride, &vertices);
        loaded.surfaceFormat = surface;
        if (loaded.vertexBuffer && mesh.GetIndexCount())
            loaded.indices = Engine::Rendering::PrepareMeshBuffer(mesh.GetIndices().data(),
                mesh.GetIndices().size() * sizeof(uint32_t));
    }
    catch (const std::exception&) { loaded.vertexBuffer.reset(); }   // made on the scene thread instead
    return loaded;
}
// One background thread reads requested meshes in order. Not the shared job
// pool: hundreds of queued reads there held up the scene thread's own
// parallel work (road kit layouts, far meshes) behind them.
class MeshReader
{
public:
    static MeshReader& Get() { static MeshReader reader; return reader; }
    std::shared_future<LoadedMesh> Read(const std::string& path, Engine::Graphics::IGraphicsBufferFactory* factory)
    {
        auto task = std::make_shared<std::packaged_task<LoadedMesh()>>([path, factory] {
            return ReadMeshForProvider(path, factory); });
        auto result = task->get_future().share();
        {
            std::lock_guard lock(m_mutex);
            m_queue.push_back(std::move(task));
        }
        m_wake.notify_one();
        return result;
    }
    // Ahead of the queued reads: a part's material, warmed while its mesh
    // still loads, is ready before the part is built (see Build).
    void Prewarm(std::function<void()> work)
    {
        auto task = std::make_shared<std::packaged_task<LoadedMesh()>>([work = std::move(work)] {
            work();
            return LoadedMesh{}; });
        {
            std::lock_guard lock(m_mutex);
            m_queue.push_front(std::move(task));
        }
        m_wake.notify_one();
    }
    ~MeshReader()
    {
        {
            std::lock_guard lock(m_mutex);
            m_stopping = true;
        }
        m_wake.notify_one();
        if (m_thread.joinable()) m_thread.join();
    }

private:
    MeshReader() : m_thread([this] { Run(); }) {}
    void Run()
    {
        while (true)
        {
            std::shared_ptr<std::packaged_task<LoadedMesh()>> task;
            {
                std::unique_lock lock(m_mutex);
                m_wake.wait(lock, [this] { return m_stopping || !m_queue.empty(); });
                if (m_stopping) return;
                task = std::move(m_queue.front());
                m_queue.pop_front();
            }
            (*task)();
        }
    }
    std::mutex m_mutex;
    std::condition_variable m_wake;
    std::deque<std::shared_ptr<std::packaged_task<LoadedMesh()>>> m_queue;
    bool m_stopping = false;
    std::thread m_thread;
};
// Graphics resources for a mesh read on a worker; it becomes the drawn one.
std::shared_ptr<Mesh> TakeLoaded(SharedMeshSlot& slot, Engine::Graphics::IGraphicsProvider* provider, const std::string& path)
{
    auto loaded = slot.loading.get();   // rethrows a read failure
    slot.loading = {};
    auto mesh = std::move(loaded.mesh);
    if (loaded.vertexBuffer)
        mesh->InstallPreparedStaticVertexBuffer(std::move(loaded.vertexBuffer), provider->GetBufferFactory(),
            loaded.indices.bytes.empty() ? nullptr : &loaded.indices, loaded.surfaceFormat);
    mesh->PrepareGraphicsResources(provider);
    if (!mesh->IsReady()) throw std::runtime_error("mesh is not graphics-ready: " + path);
    slot.mesh = mesh;
    return mesh;
}
}

std::shared_ptr<Mesh> InstancedPartDraws::LoadSharedMesh(Engine::Graphics::IGraphicsProvider* provider,
    const std::string& path)
{
    std::lock_guard lock(SharedMeshMutex());
    auto& slot = SharedMeshes()[{provider, path}];
    if (auto mesh = slot.mesh.lock()) return mesh;
    if (slot.loading.valid()) return TakeLoaded(slot, provider, path);
    auto mesh = ReadMesh(path);
    mesh->PrepareGraphicsResources(provider);
    if (!mesh->IsReady()) throw std::runtime_error("mesh is not graphics-ready: " + path);
    slot.mesh = mesh;
    return mesh;
}

std::shared_ptr<Mesh> InstancedPartDraws::RequestSharedMesh(Engine::Graphics::IGraphicsProvider* provider,
    const std::string& path)
{
    std::lock_guard lock(SharedMeshMutex());
    auto& slot = SharedMeshes()[{provider, path}];
    if (auto mesh = slot.mesh.lock()) return mesh;
    if (!slot.loading.valid())
    {
        slot.loading = MeshReader::Get().Read(path, provider ? provider->GetBufferFactory() : nullptr);
        return nullptr;
    }
    if (slot.loading.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return nullptr;
    return TakeLoaded(slot, provider, path);
}

bool InstancedPartDraws::SharedMeshLoaded(Engine::Graphics::IGraphicsProvider* provider, const std::string& path)
{
    std::lock_guard lock(SharedMeshMutex());
    const auto found = SharedMeshes().find({provider, path});
    if (found == SharedMeshes().end()) return false;
    const auto& slot = found->second;
    return !slot.mesh.expired() ||
        (slot.loading.valid() && slot.loading.wait_for(std::chrono::seconds(0)) == std::future_status::ready);
}

bool InstancedPartDraws::MeshesArrived() const
{
    return std::all_of(m_waitingMeshes.begin(), m_waitingMeshes.end(),
        [&](const std::string& path) { return SharedMeshLoaded(m_waitingProvider, path); });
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
    const std::vector<Part>& parts, bool shared, const std::string& keyPrefix, bool waitForMeshes)
{
    Clear(&owner);
    m_waitingMeshes.clear();
    m_waitingProvider = provider;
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
        auto source = waitForMeshes ? LoadSharedMesh(provider, part.mesh) : RequestSharedMesh(provider, part.mesh);
        if (!source)
        {
            if (std::find(m_waitingMeshes.begin(), m_waitingMeshes.end(), part.mesh) == m_waitingMeshes.end())
                m_waitingMeshes.push_back(part.mesh);
            // Its material is read and its textures found on the reader meanwhile:
            // a building's furnishings make ~100 new shared parts in the frame
            // their meshes arrive, each loading its material, and the first
            // lookup of each texture path was most of it (up to ~15 ms a frame
            // on the Midtown loop, 2026-12-07). ENGINE_PART_MATERIAL_PREWARM=0 off.
            static const bool prewarm = [] { const char* v = std::getenv("ENGINE_PART_MATERIAL_PREWARM"); return !(v && v[0] == '0'); }();
            static std::set<std::string> prewarmed;   // scene thread only
            if (prewarm && !part.material.empty() && prewarmed.insert(part.material).second)
                MeshReader::Get().Prewarm([material = part.material] { Material::PrewarmFile(material); });
            continue;
        }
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
            mesh.debugCategory = part.debugCategory;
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
            std::snprintf(key, sizeof(key), "|band %d/%d|%g|%g|cull %g|layer %d%s|shadow %g/%d|debug %d", part.band,
                part.bands, part.distances.x, part.distances.y, part.cullDistance, owner.layer,
                part.castShadows ? "" : "|no shadows", part.shadowDistance, part.shadowBand, int(part.debugCategory));
            SharedPrefabParts::Part sharedPart;
            sharedPart.key = keyPrefix + "|" + part.mesh + "|" + part.material + key;
            sharedPart.name = name;
            sharedPart.projectLayer = owner.layer;
            sharedPart.source = source;
            sharedPart.ranges = {{0, elements, 0, 0}};
            sharedPart.maximumLod = part.bands - 1;
            sharedPart.configure = configure;
            sharedPart.mergeCell = part.mergeCell;
            sharedPart.nearCell = part.nearCell;
            sharedPart.nearReach = part.cullDistance;
            sharedPart.nearMargin = part.nearMargin;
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
