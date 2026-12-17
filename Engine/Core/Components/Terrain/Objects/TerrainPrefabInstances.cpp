#include "Core/Components/Terrain/Objects/TerrainObjectLayer.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/SceneSerializer.h"
#include "Core/Serialization/PrefabLoadProfile.h"
#include "Core/Serialization/PreparedPrefab.h"
#include "Core/Serialization/PrefabLod.h"
#include "Core/Rendering/RenderJobs.h"
#include "Core/Rendering/Instancing/SharedMeshBuffers.h"
#include "Core/Rendering/Instancing/IndexedMeshPreparation.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/MeshInstanceLayerData.h"
#include "Core/Components/Mesh/MeshInstanceSourceSet.h"
#include "Core/Components/Terrain/Objects/SharedPrefabParts.h"
#include "Core/Components/Physics/PrimitiveObjectCollider.h"
#include "Core/Components/Physics/MeshObjectCollider.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Components/Camera/Camera.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <cmath>
#include <future>
#include "Core/Components/Terrain/TerrainEvents.h"
#include <cstdio>
#include <mutex>
#include <set>
#include <tuple>
#include <optional>
#include <unordered_set>
#include "Core/Graphics/IGraphicsProvider.h"
#include <glm/gtc/matrix_transform.hpp>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/quaternion.hpp>

namespace Engine::Components
{
namespace
{
bool SharedGeometryEnabled()
{
    static const bool enabled = []
    {
        const char* setting = std::getenv("ENGINE_PREFAB_SHARED_GEOMETRY");
        return !(setting && setting[0] == '0');
    }();
    return enabled;
}

// The identity a part's geometry is shared under (its file), or empty (baked in
// place). Prototypes defer the geometry of such parts (Mesh::DeferFileGeometry),
// so it is loaded from the file once, by the shared upload.
std::string GeometryIdentity(const Mesh& mesh)
{
    if (!SharedGeometryEnabled() || mesh.GetFilePath().empty()) return {};
    // Wind sways a vertex by its height in the geometry's space (the prefab's,
    // when baked): foliage keeps its baked parts.
    if (mesh.foliageWindStrength > 0.f || mesh.foliageWindTree) return {};
    if (!mesh.HasDeferredFileGeometry() && mesh.GetVertices().empty()) return {};
    return Mesh::ResolveFilePath(mesh.GetFilePath());
}

// A prototype is shared only while a streamed layer uses it. It has no
// graphics provider and is never attached to the live scene.
//
// Compact: the prefab is instantiated on a worker, read into a list of parts
// and colliders, and its objects are removed there. A prototype keeps one
// object per distinct material (the source its parts' runtime materials copy
// their resolved state from), not an object, Mesh and Material per module (a
// district of whole-building kit prefabs held ~11 GB of them).
struct SharedPrefabPrototype
{
    struct PreparedGeometry
    {
        std::shared_ptr<Mesh> mesh;
        Engine::Rendering::PreparedMeshBuffer buffer;
        std::shared_ptr<Engine::Graphics::IGraphicsBuffer> graphicsBuffer;
        Engine::Rendering::PreparedMeshBuffer indexBuffer;
    };
    // An enabled mesh object of the prefab.
    struct Part
    {
        std::string name;
        glm::mat4 world{1.f};        // in the prefab
        std::string file;
        // Shared geometry (SharedGeometry): the resolved file, or empty when
        // the part is baked from its own vertices (kept until uploaded).
        std::string identity;
        std::vector<Mesh::Vertex> vertices;
        std::vector<uint32_t> indices;
        float foliageWindStrength = 0.f;
        bool foliageWindTree = false;
        const Material* material = nullptr;   // in scene, one per distinct state
        size_t materialIdentity = 0;
        // Linked to its shared source: drawn with placement x world.
        bool local = false;
    };
    struct Collider
    {
        glm::mat4 local{1.f};
        Engine::Serialization::JsonValue collider, body;
        bool hasBody = false;
    };
    Engine::Scene::Scene scene;
    bool valid = false;
    std::string rootName;
    std::vector<Part> parts;
    std::vector<Collider> colliders;
    // LOD0's height above the origin from the baked parts' vertices (shared
    // parts add their sources' bounds when measured: lodReferenceHeight).
    float bakedHeight = 0.f;
    // The object level of the LOD priority (Core/Rendering/Lod/LodPriority.h): a
    // part's Mesh with ownLodDistances (and distance or screen LODs) gives
    // the whole prefab its own LOD 1 / LOD 2 distances.
    bool ownLod = false;
    glm::vec2 ownLodDistances{0.f};
    using GeometryKey = std::pair<const void*, Engine::Graphics::IGraphicsProvider*>;
    MeshInstanceSourceSet sources;
    std::map<GeometryKey, std::future<PreparedGeometry>> pendingGeometry;

    // Worker thread, once, right after the prefab is instantiated.
    void Compact(Engine::Core::Object* root)
    {
        if (!root) return;
        valid = true;
        rootName = root->name;
        std::map<size_t, const Material*> holders;
        for (auto* mesh : root->GetComponentsInChildren<Mesh>())
        {
            if (!mesh->Owner->IsEnabledInHierarchy()) continue;
            Part part;
            part.name = mesh->Owner->name;
            part.world = mesh->Owner->transform.GetWorldMatrix();
            part.file = mesh->GetFilePath();
            part.identity = GeometryIdentity(*mesh);
            part.foliageWindStrength = mesh->foliageWindStrength;
            part.foliageWindTree = mesh->foliageWindTree;
            if (!ownLod && mesh->ownLodDistances && (mesh->gpuLodSelection || mesh->screenLodSelection))
            {
                ownLod = true;
                ownLodDistances = {std::max(0.f, mesh->gpuLod1Distance),
                    std::max(mesh->gpuLod1Distance, mesh->gpuLod2Distance)};
            }
            if (part.identity.empty())
            {
                part.vertices = mesh->GetVertices();
                part.indices = mesh->GetIndices();
                for (const auto& vertex : part.vertices)
                    bakedHeight = std::max(bakedHeight,
                        (part.world * glm::vec4(vertex.pos[0], vertex.pos[1], vertex.pos[2], 1.f)).y);
            }
            // Parts of one material state share a part object, whichever
            // object (and prefab) they came from.
            if (const auto* material = mesh->Owner->GetComponent<Material>())
            {
                part.materialIdentity = std::hash<std::string>{}(material->GetFilePath() + "|" +
                    Engine::Serialization::JsonWriteCompact(material->Serialize()));
                auto& holder = holders[part.materialIdentity];
                if (!holder)
                {
                    auto* object = scene.AddObject("Material");
                    auto* copy = object->AddComponent<Material>();
                    copy->CopyResolvedStateFrom(*material);
                    holder = copy;
                }
                part.material = holder;
            }
            parts.push_back(std::move(part));
        }
        for (auto* collider : root->GetComponentsInChildren<PrimitiveObjectCollider>())
        {
            if (!collider->Owner->IsEnabledInHierarchy()) continue;
            Collider entry;
            entry.local = collider->Owner->transform.GetWorldMatrix();
            entry.collider = collider->Serialize();
            if (auto* body = collider->Owner->GetComponent<RigidBody>())
            { entry.body = body->Serialize(); entry.hasBody = true; }
            colliders.push_back(std::move(entry));
        }
        scene.RemoveObject(root);
    }
};

std::string SharedSourcePartKey(const SharedPrefabPrototype::GeometryKey& key)
{
    return std::to_string(reinterpret_cast<uintptr_t>(key.first)) + ":" +
        std::to_string(reinterpret_cast<uintptr_t>(key.second));
}

// Shared geometry: a prefab part whose mesh comes from a file is uploaded once,
// in its own space, for every prototype and layer that uses that file, and is
// drawn with placement x part transforms. A building prefab of hundreds of kit
// modules is then a few dozen sources, not a baked copy per module object (a
// city district of such prefabs took hours to upload at one part a frame).
// Owner thread only, as the prototype cache. ENGINE_PREFAB_SHARED_GEOMETRY=0
// bakes every part in place as before (A/B runs).
struct SharedGeometryEntry
{
    std::future<SharedPrefabPrototype::PreparedGeometry> future;
    std::weak_ptr<Mesh> mesh;
};

std::map<std::string, SharedGeometryEntry>& SharedGeometry()
{
    // Never destroyed: a mesh's graphics buffer must not be released during
    // static teardown.
    static auto& cache = *new std::map<std::string, SharedGeometryEntry>;
    return cache;
}

// A part's geometry, ready to upload: its vertices through `part` (identity for
// shared, untransformed geometry), indexed. Worker thread.
SharedPrefabPrototype::PreparedGeometry PrepareGeometry(std::vector<Mesh::Vertex> vertices,
    std::vector<uint32_t> indices, const glm::mat4& part,
    Engine::Graphics::IGraphicsBufferFactory* bufferFactory, bool createBufferOnWorker)
{
    if (vertices.empty()) return SharedPrefabPrototype::PreparedGeometry{};
    Engine::Rendering::IndexTriangleList(vertices, indices);
    const auto tangentMatrix = glm::mat3(part);
    const auto normalMatrix = glm::transpose(glm::inverse(tangentMatrix));
    for (auto& vertex : vertices)
    {
        const auto position = glm::vec3(part * glm::vec4(vertex.pos[0], vertex.pos[1], vertex.pos[2], 1));
        auto normal = normalMatrix * glm::vec3(vertex.normal[0], vertex.normal[1], vertex.normal[2]);
        normal = glm::length(normal) > 1.e-6f ? glm::normalize(normal) : glm::vec3(0, 1, 0);
        auto tangent = tangentMatrix * glm::vec3(vertex.tangent[0], vertex.tangent[1], vertex.tangent[2]);
        tangent = glm::length(tangent) > 1.e-6f ? glm::normalize(tangent) : glm::vec3(1, 0, 0);
        for (int axis = 0; axis < 3; ++axis)
        { vertex.pos[axis] = position[axis]; vertex.normal[axis] = normal[axis]; vertex.tangent[axis] = tangent[axis]; }
    }
    auto source = std::make_shared<Mesh>();
    const bool valid = indices.empty()
        ? source->SetAuthoredVertices(std::move(vertices))
        : source->SetIndexedGeometry(std::move(vertices), std::move(indices));
    if (!valid)
        throw std::runtime_error("Invalid shared prefab geometry");
    // Measured here, on the worker, not at its first draw (FillMeshDrawConfig).
    if (Mesh::PrecomputeTextureUvWorldScale()) source->GetTextureUvWorldScale(0);
    // Static parts upload the lean SurfaceVertex when they can (Mesh::PrepareGpuVertices).
    bool surfaceFormat = false;
    auto buffer = Mesh::PrepareGpuVertices(source->GetVertices(), !source->HasMorphTargets(), surfaceFormat);
    const uint32_t vertexStride = surfaceFormat
        ? uint32_t(sizeof(Engine::Model::SurfaceVertex)) : uint32_t(sizeof(Mesh::Vertex));
    Engine::Rendering::PreparedMeshBuffer indexBuffer;
    if (source->GetIndexCount())
        indexBuffer = Engine::Rendering::PrepareMeshBuffer(source->GetIndices().data(),
            source->GetIndices().size() * sizeof(uint32_t));
    std::shared_ptr<Engine::Graphics::IGraphicsBuffer> graphicsBuffer;
    if (createBufferOnWorker)
        graphicsBuffer = Engine::Rendering::AcquireMeshBuffer(bufferFactory,
            Engine::Graphics::IGraphicsBuffer::Usage::VertexBuffer,
            buffer.bytes.data(), buffer.bytes.size(), vertexStride, &buffer);
    return SharedPrefabPrototype::PreparedGeometry{
        std::move(source), std::move(buffer), std::move(graphicsBuffer), std::move(indexBuffer)};
}

// A part's shared identity for a provider, or empty (baked).
std::string SharedGeometryIdentity(const SharedPrefabPrototype::Part& part,
    Engine::Graphics::IGraphicsProvider* provider)
{
    if (part.identity.empty()) return {};
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "|%p", static_cast<const void*>(provider));
    return part.identity + buffer;
}
}
float TerrainObjectLayer::prefabInstanceGroupSpanMeters=256.f;
void TerrainObjectLayer::SetPrefabInstanceGroupSpanForBenchmark(float span)
{
    prefabInstanceGroupSpanMeters=std::clamp(span,8.f,256.f);
}
void TerrainObjectLayer::RebuildPrefabInstancesForBenchmark()
{
    m_prefabInstances.reset();
    m_prefabCheckedRevision=UINT64_MAX;
}
struct TerrainObjectLayer::PrefabInstances
{
    struct Source
    {
        std::string resolved;
        std::filesystem::file_time_type stamp;
        bool available=false;
        bool operator==(const Source& other) const
        { return resolved==other.resolved && stamp==other.stamp && available==other.available; }
        bool operator!=(const Source& other) const { return !(*this==other); }
        static Source Read(const std::string& asset)
        {
            Engine::Serialization::PrefabLoadProfile::Stage stage("prefab_source_resolution");
            Source source;
            // A level path ("Oak.prefab#lod2") shares its prefab file's stamp but
            // keeps its suffix, so each level is a distinct prototype.
            const auto variant=Engine::Serialization::PrefabLod::Split(asset);
            const auto file=std::filesystem::absolute(Mesh::ResolveFilePath(variant.base)).lexically_normal().generic_string();
            source.resolved=Engine::Serialization::PrefabLod::Path(file,variant.lod);
            std::error_code error;
            source.stamp=std::filesystem::last_write_time(file,error);
            source.available=!error;
            return source;
        }
    };
    IGraphicsProvider* provider=nullptr;
    uint64_t signature=UINT64_MAX;
    std::chrono::steady_clock::time_point nextCheck{};
    // Settled fast path (PreparePrefabInstances): the shared source epoch
    // this runtime last verified all its sources against, and when it next
    // runs the full check anyway (LOD chains, generated objects, direct
    // field edits that bypass revisions).
    uint64_t verifiedSourceEpoch=UINT64_MAX;
    std::chrono::steady_clock::time_point fullCheckDue{};
    std::chrono::steady_clock::time_point nextPlacementSignatureCheck{};
    std::map<std::string,Source> sources;
    bool sourceProbeActive=false;
    std::string sourceProbeCursor;
    std::map<std::string,Source> sourceProbeResults;
    std::map<std::string,ObjectLods> lods;
    float viewDistance=0, lod1Distance=0, lod2Distance=0, lodHysteresis=0, lodReferenceHeight=0;
    bool screenLodSelection=false, distanceLodOverride=false;
    float screenLod1Pixels=0, screenLod2Pixels=0, screenLodHysteresis=0;
    float shadowDistance=0, shadowFadeWidth=0, farShadowDistance=0, minimumDistance=0;
    bool drawNear=true;
    int shadowLod=0, handoverRole=0;
    bool layerLodDistances=false, keepLodDetail=false;
    bool suppressRendering=false, suppressColliders=false;
    bool HasSameConfiguration(const TerrainObjectLayer& layer) const
    {
        return suppressRendering==layer.suppressPrefabRendering &&
            suppressColliders==layer.suppressPrefabColliders &&
            viewDistance==layer.viewDistance && lod1Distance==layer.lod1Distance &&
            lod2Distance==layer.lod2Distance && lodHysteresis==layer.lodHysteresis &&
            lodReferenceHeight==layer.lodReferenceHeight &&
            screenLodSelection==layer.screenLodSelection &&
            distanceLodOverride==layer.distanceLodOverride &&
            screenLod1Pixels==layer.screenLod1Pixels &&
            screenLod2Pixels==layer.screenLod2Pixels &&
            screenLodHysteresis==layer.screenLodHysteresis &&
            shadowDistance==layer.shadowDistance &&
            farShadowDistance==layer.farShadowDistance &&
            shadowFadeWidth==layer.GetShadowFadeWidth() && shadowLod==layer.shadowLod &&
            handoverRole==layer.handoverRole &&
            minimumDistance==layer.minimumDistance && drawNear==layer.drawNear &&
            layerLodDistances==layer.layerLodDistances &&
            keepLodDetail==layer.keepLodDetail;
    }
    bool HasGeneratedObjects(const Engine::Scene::Scene& scene) const
    {
        return std::all_of(generated.begin(),generated.end(),[&](uint64_t id) {
            return scene.FindObjectById(id)!=nullptr;
        });
    }
    void StoreConfiguration(const TerrainObjectLayer& layer)
    {
        viewDistance=layer.viewDistance; lod1Distance=layer.lod1Distance;
        lod2Distance=layer.lod2Distance; lodHysteresis=layer.lodHysteresis;
        lodReferenceHeight=layer.lodReferenceHeight;
        screenLodSelection=layer.screenLodSelection;
        distanceLodOverride=layer.distanceLodOverride;
        screenLod1Pixels=layer.screenLod1Pixels;
        screenLod2Pixels=layer.screenLod2Pixels;
        screenLodHysteresis=layer.screenLodHysteresis;
        shadowDistance=layer.shadowDistance;
        farShadowDistance=layer.farShadowDistance;
        shadowFadeWidth=layer.GetShadowFadeWidth(); shadowLod=layer.shadowLod;
        handoverRole=layer.handoverRole;
        minimumDistance=layer.minimumDistance;
        drawNear=layer.drawNear;
        layerLodDistances=layer.layerLodDistances;
        keepLodDetail=layer.keepLodDetail;
        suppressRendering=layer.suppressPrefabRendering;
        suppressColliders=layer.suppressPrefabColliders;
    }
    bool HasSameLods(const std::map<std::string,ObjectLods>& current) const
    {
        if(lods.size()!=current.size()) return false;
        for(const auto& [asset,expected]:lods)
        {
            const auto found=current.find(asset);
            if(found==current.end() || found->second.meshes!=expected.meshes ||
                found->second.shadowMeshes!=expected.shadowMeshes ||
                found->second.distances!=expected.distances ||
                found->second.screenThresholdsPixels!=expected.screenThresholdsPixels ||
                found->second.hysteresis!=expected.hysteresis ||
                found->second.screenSizeSelection!=expected.screenSizeSelection ||
                found->second.distanceOverride!=expected.distanceOverride ||
                found->second.ditherTransition!=expected.ditherTransition ||
                found->second.transitionWidth!=expected.transitionWidth ||
                found->second.shadowDistance!=expected.shadowDistance ||
                found->second.cullAfterLastLod!=expected.cullAfterLastLod ||
                found->second.finalLodCullDistance!=expected.finalLodCullDistance) return false;
            if (found->second.parts.size() != expected.parts.size()) return false;
            for (size_t part = 0; part < expected.parts.size(); ++part)
                if (found->second.parts[part].key != expected.parts[part].key ||
                    found->second.parts[part].meshes != expected.parts[part].meshes)
                    return false;
        }
        return true;
    }
    std::vector<uint64_t> generated;
    // Built as shared prefab parts (a running scene) or per-layer objects
    // (the editor): a change of mode rebuilds (PreparePrefabInstances).
    bool sharedParts = false;
    // Shared prefab parts mode: this layer's blocks in the scene's shared
    // part objects (released with the runtime), and world-space copies of the
    // current asset's placement blocks, shared by its parts.
    std::vector<SharedPrefabParts::Handle> sharedBlocks;
    size_t sharedStart = 0;
    std::map<std::pair<int,int>, std::shared_ptr<Mesh::InstanceData>> worldBlocks;
    std::vector<std::shared_ptr<SharedPrefabPrototype>> prototypes;
    std::shared_ptr<PrefabInstances> previous;
    bool building = false;
    std::string nextAsset;
    size_t nextPart = 0;
    size_t groupStart = 0;
    std::map<std::pair<int,int>, MeshInstanceLayerData> tileLayers;
    using PrototypeKey = std::pair<std::string, std::filesystem::file_time_type>;
    std::shared_ptr<std::atomic_bool> canceled = std::make_shared<std::atomic_bool>(false);
    std::map<PrototypeKey, std::future<std::unique_ptr<Engine::Serialization::PreparedPrefab>>> pending;
    std::map<PrototypeKey, std::unique_ptr<Engine::Serialization::PreparedPrefab>> prepared;
    // Shared with every layer that asked for the same prototype while it was
    // being built (PrototypeBuildsInFlight).
    std::map<PrototypeKey, std::shared_future<std::shared_ptr<SharedPrefabPrototype>>> pendingPrototypes;
    ~PrefabInstances() { canceled->store(true); }
};

bool TerrainObjectLayer::IsPrefabPreparationPending() const
{
    return m_prefabSourcePreparationPending ||
        (m_prefabInstances && m_prefabInstances->building);
}

void TerrainObjectLayer::AppendPrefabPrototypeRetention(
    std::vector<std::shared_ptr<void>>& output) const
{
    for (auto runtime=m_prefabInstances; runtime; runtime=runtime->previous)
        for (const auto& prototype:runtime->prototypes)
            if (prototype) output.push_back(prototype);
}

bool TerrainObjectLayer::HasPrefabPlacements() const
{
    if (m_hasPrefabRevision != GetConfigurationRevision() || m_hasPrefabData != placements.data() ||
        m_hasPrefabCount != placements.size())
    {
        m_hasPrefabRevision = GetConfigurationRevision();
        m_hasPrefabData = placements.data();
        m_hasPrefabCount = placements.size();
        m_hasPrefab = std::any_of(placements.begin(), placements.end(), [](const Placement& placement)
            { return Engine::Serialization::PrefabLod::IsPrefab(placement.asset); });
    }
    return m_hasPrefab;
}

// Every prefab source any layer asked for, resolved off the scene thread.
// One sweep a second re-stats all of them; a changed result advances the
// epoch, which sends settled layers back through their full source check.
struct TerrainObjectLayer::PrefabSourceWatch
{
    using Source=PrefabInstances::Source;
    struct Entry
    {
        std::shared_future<Source> future;
        std::optional<Source> value;
        std::chrono::steady_clock::time_point checked{};
    };
    std::mutex mutex;
    std::map<std::string,Entry> entries;
    std::atomic<uint64_t> epoch{0};
    std::future<std::vector<std::pair<std::string,Source>>> sweep;
    std::chrono::steady_clock::time_point lastSweep{};
};

TerrainObjectLayer::PrefabSourceWatch& TerrainObjectLayer::GetPrefabSourceWatch()
{
    static PrefabSourceWatch watch;
    return watch;
}

void TerrainObjectLayer::PollPrefabSources()
{
    auto& watch=GetPrefabSourceWatch();
    const auto now=std::chrono::steady_clock::now();
    if (watch.sweep.valid())
    {
        if (watch.sweep.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return;
        auto results=watch.sweep.get();
        std::lock_guard lock(watch.mutex);
        bool moved=false;
        for (auto& [path,source]:results)
        {
            auto& entry=watch.entries[path];
            if (entry.value && *entry.value!=source) moved=true;
            if (!entry.future.valid())
            {
                entry.value=std::move(source);
                entry.checked=now;
            }
        }
        if (moved) watch.epoch.fetch_add(1);
        return;
    }
    if (now-watch.lastSweep<std::chrono::seconds(1)) return;
    watch.lastSweep=now;
    std::vector<std::string> paths;
    {
        std::lock_guard lock(watch.mutex);
        paths.reserve(watch.entries.size());
        for (const auto& [path,entry]:watch.entries)
            if (entry.value) paths.push_back(path);
    }
    if (paths.empty()) return;
    watch.sweep=Engine::Rendering::RenderJobs::Get().Submit([paths=std::move(paths)] {
        std::vector<std::pair<std::string,PrefabSourceWatch::Source>> results;
        results.reserve(paths.size());
        for (const auto& path:paths) results.emplace_back(path,PrefabSourceWatch::Source::Read(path));
        return results;
    });
}

// Running scenes share; while editing, only the terrain's merged blocks do.
bool TerrainObjectLayer::SharesPrefabParts() const
{
    const auto* scene=Owner ? Owner->GetScene() : nullptr;
    return scene && SharedPrefabParts::Enabled() && (scene->HasStarted() || handoverRole!=0);
}

bool TerrainObjectLayer::IsPrefabPreparationComplete(IGraphicsProvider* provider) const
{
    if (m_prefabCheckedRevision!=GetConfigurationRevision() ||
        m_prefabCheckedData!=placements.data() || m_prefabCheckedCount!=placements.size() ||
        m_prefabSourcePreparationPending) return false;
    if (!m_hasPrefabPlacements) return true;
    return m_prefabInstances && m_prefabInstances->provider==provider &&
        !m_prefabInstances->building;
}

void TerrainObjectLayer::PreparePrefabInstances(IGraphicsProvider* provider, bool* uploadAvailable,
    std::chrono::steady_clock::time_point deadline)
{
    using BuildProfile=Engine::Serialization::PrefabLoadProfile;
    m_lastPrefabPrepareTimings={};
    m_prefabIdleUntil={};
    struct ScopedMilliseconds
    {
        double& output;
        std::chrono::steady_clock::time_point start=std::chrono::steady_clock::now();
        bool active=true;
        void Stop()
        {
            if (!active) return;
            output+=std::chrono::duration<double,std::milli>(
                std::chrono::steady_clock::now()-start).count();
            active=false;
        }
        ~ScopedMilliseconds() { Stop(); }
    } validationTimer{m_lastPrefabPrepareTimings.validationMs};
    if (!Owner || !Owner->GetScene() || !provider) return;
    const auto now=std::chrono::steady_clock::now();
    if (deadline==std::chrono::steady_clock::time_point{})
        deadline=now+std::chrono::milliseconds(3);
    // Built for the other mode: the editor's per-layer objects carried into
    // Play (nothing else changed, so every check below passed), and the city
    // drew ~3,600 separate draws there instead of shared parts (Play in the
    // editor 39 ms a frame, the game 14 ms at the same view; 2026-12-03).
    // A cleared signature fails every comparison and rebuilds.
    if (m_prefabInstances && m_prefabInstances->sharedParts !=
        SharesPrefabParts())
    {
        m_prefabInstances->signature=0;
        m_prefabCheckedRevision=UINT64_MAX;
    }
    const bool changed=m_prefabCheckedRevision!=GetConfigurationRevision() ||
        m_prefabCheckedData!=placements.data() || m_prefabCheckedCount!=placements.size();
    if (!changed && !m_prefabInstances && !m_prefabSourcePreparationPending)
    { m_prefabIdleUntil=std::chrono::steady_clock::time_point::max(); return; }
    const bool sourceProbeActive=!changed && m_prefabInstances &&
        m_prefabInstances->provider==provider && m_prefabInstances->sourceProbeActive;
    if (!changed && m_prefabInstances->provider==provider && !m_prefabInstances->building &&
        now<m_prefabInstances->nextCheck && !sourceProbeActive)
    { m_prefabIdleUntil=m_prefabInstances->nextCheck; return; }
    // Settled and verified: nothing a full check reads has moved. Sources
    // are watched by one shared sweep (PollPrefabSources); placements by
    // revision/data/count (marked layers) or the signature; configuration by
    // a field compare; component revisions by the profile key. The full
    // check (LOD profiles, generated objects, per-source probe) still runs
    // every 10-15 s. ENGINE_PREFAB_SETTLED_FAST_PATH=0 restores the 1 s full
    // check for A/B.
    // While the scene runs, placements change only through marked paths
    // (TerrainPlacementHandle, streaming replacement, MarkConfigurationDirty);
    // the periodic re-hash that catches the editor's in-place edits is not
    // needed (it was ~3.5 % of the scene thread over a city's cell layers).
    const bool placementsMarked=placementsChangeOnlyWhenMarked ||
        (Owner && Owner->GetScene() && Owner->GetScene()->HasStarted());
    static const bool settledFastPath=[] {
        const char* value=std::getenv("ENGINE_PREFAB_SETTLED_FAST_PATH");
        return !value || std::string(value)!="0";
    }();
    if (settledFastPath && !changed && m_prefabInstances->provider==provider &&
        !m_prefabInstances->building && !sourceProbeActive && !m_prefabSourcePreparationPending &&
        m_prefabInstances->verifiedSourceEpoch==GetPrefabSourceWatch().epoch.load() &&
        now<m_prefabInstances->fullCheckDue && m_prefabProfilesValid &&
        m_prefabProfileCacheOwner==Owner && m_prefabInstances->HasSameConfiguration(*this))
    {
        bool same=true;
        size_t index=0;
        for (const auto* component : Owner->Components)
        {
            if (!component) continue;
            if (index>=m_prefabProfileComponents.size() ||
                m_prefabProfileComponents[index].first!=component ||
                m_prefabProfileComponents[index].second!=component->GetConfigurationRevision())
            { same=false; break; }
            ++index;
        }
        same=same && index==m_prefabProfileComponents.size();
        if (same && !placementsMarked)
        {
            const auto signatureStarted=std::chrono::steady_clock::now();
            same=GetPlacementSignature()==m_prefabInstances->signature;
            m_lastPrefabPrepareTimings.placementSignatureMs=
                std::chrono::duration<double,std::milli>(
                    std::chrono::steady_clock::now()-signatureStarted).count();
        }
        if (same)
        {
            m_prefabInstances->nextCheck=now+std::chrono::seconds(1);
            m_prefabIdleUntil=m_prefabInstances->nextCheck;
            return;
        }
    }
    // Grass and other mesh-only layers keep their existing renderer without
    // paying for a placement signature when they have no prefab runtime.
    // Only a placement change can change the answer.
    bool hasPrefabs=m_hasPrefabPlacements;
    if (changed)
    {
        hasPrefabs=false;
        for (const auto& placement:placements)
            if (Engine::Serialization::PrefabLod::IsPrefab(placement.asset)) { hasPrefabs=true; break; }
    }
    m_prefabCheckedRevision=GetConfigurationRevision(); m_prefabCheckedData=placements.data();
    m_prefabCheckedCount=placements.size(); m_hasPrefabPlacements=hasPrefabs;
    if (!hasPrefabs && !m_prefabInstances)
    { m_prefabIdleUntil=std::chrono::steady_clock::time_point::max(); return; }
    // Check the placement signature on its normal interval. Source file probes
    // are spread over subsequent frames to avoid one synchronous filesystem
    // burst; an in-place placement edit may therefore take a few extra frames
    // to detect while a source scan is in progress.
    const bool reuseBuildingSignature=!changed && m_prefabInstances &&
        m_prefabInstances->provider==provider && (placementsMarked ||
        (m_prefabInstances->building &&
        now<m_prefabInstances->nextPlacementSignatureCheck));
    uint64_t signature=m_prefabInstances && (sourceProbeActive || reuseBuildingSignature)
        ? m_prefabInstances->signature : UINT64_MAX;
    if (!sourceProbeActive && !reuseBuildingSignature)
    {
        const auto signatureStarted=std::chrono::steady_clock::now();
        signature=GetPlacementSignature();
        m_lastPrefabPrepareTimings.placementSignatureMs=
            std::chrono::duration<double,std::milli>(
                std::chrono::steady_clock::now()-signatureStarted).count();
        if (m_prefabInstances && m_prefabInstances->building)
            m_prefabInstances->nextPlacementSignatureCheck=now+std::chrono::milliseconds(100);
    }
    const auto placementAssetsStarted=std::chrono::steady_clock::now();
    if (!m_prefabPlacementAssetsValid || m_prefabPlacementAssetsSignature!=signature)
    {
        std::unordered_set<std::string> unique;
        m_prefabPlacementAssets.clear();
        for (const auto& placement : placements)
            if (unique.insert(placement.asset).second)
                m_prefabPlacementAssets.push_back(placement.asset);
        m_prefabPlacementAssetsSignature=signature;
        m_prefabPlacementAssetsValid=true;
    }
    m_lastPrefabPrepareTimings.placementAssetsMs=std::chrono::duration<double,std::milli>(
        std::chrono::steady_clock::now()-placementAssetsStarted).count();
    const auto lodProfilesStarted=std::chrono::steady_clock::now();
    std::vector<std::pair<const void*,uint64_t>> profileComponents;
    profileComponents.reserve(Owner->Components.size());
    for (const auto* component : Owner->Components)
        if (component)
            profileComponents.emplace_back(component,component->GetConfigurationRevision());
    const bool refreshProfiles=!m_prefabProfilesValid || m_prefabProfileCacheOwner!=Owner ||
        m_prefabProfilePlacementSignature!=signature ||
        m_prefabProfileComponents!=profileComponents ||
        // Component and placement changes refresh at once (above); the timer
        // only catches prefab LOD chains edited on disk, whose file stamps are
        // re-read once a second anyway (PrefabLod::LevelCount, source probe).
        // At 100 ms this rebuilt every forest/props layer's LOD profiles
        // (string-heavy) several times a second, ~10 % of the scene thread.
        now-m_prefabProfilesChecked>=std::chrono::seconds(1);
    if (refreshProfiles)
    {
        std::map<std::string,ObjectLods> profiles;
        for (const auto& [asset, meshes] : GetDefinedObjectLods(&m_prefabPlacementAssets))
        {
            ObjectLods profile = GetObjectLodProfile(asset);
            if (profile.meshes.empty()) profile.meshes = meshes;
            profiles.emplace(asset,std::move(profile));
        }
        m_lastPrefabPrepareTimings.lodProfilesMs=std::chrono::duration<double,std::milli>(
            std::chrono::steady_clock::now()-lodProfilesStarted).count();
        const auto sourceSetStarted=std::chrono::steady_clock::now();
        std::map<std::string,bool> requiredSources;
        const auto addSource=[&](const std::string& path) {
            if (Engine::Serialization::PrefabLod::IsPrefab(path))
                requiredSources.try_emplace(path,true);
        };
        for (const auto& [base,lods]:profiles)
        {
            addSource(base);
            for (const auto& path:lods.meshes) addSource(path);
            for (const auto& path:lods.shadowMeshes) addSource(path);
        }
        for (const auto& asset:m_prefabPlacementAssets) addSource(asset);
        std::vector<std::string> sources;
        sources.reserve(requiredSources.size());
        for (const auto& [path,unused]:requiredSources)
        {
            (void)unused;
            sources.push_back(path);
        }
        m_prefabLodProfiles=std::move(profiles);
        m_prefabRequiredSources=std::move(sources);
        m_prefabProfileCacheOwner=Owner;
        m_prefabProfileComponents=std::move(profileComponents);
        m_prefabProfilePlacementSignature=signature;
        m_prefabProfilesChecked=now;
        m_prefabProfilesValid=true;
        m_lastPrefabPrepareTimings.sourceSetMs=std::chrono::duration<double,std::milli>(
            std::chrono::steady_clock::now()-sourceSetStarted).count();
    }
    else
        m_lastPrefabPrepareTimings.lodProfilesMs=std::chrono::duration<double,std::milli>(
            std::chrono::steady_clock::now()-lodProfilesStarted).count();
    const auto& lodProfiles=m_prefabLodProfiles;
    const auto readSource=[](const std::string& asset) { return PrefabInstances::Source::Read(asset); };
    // Read before any lookup: a sweep landing after this still counts as new.
    const uint64_t sourceEpoch=GetPrefabSourceWatch().epoch.load();
    std::map<std::string,PrefabInstances::Source> sources;
    // Resolve and stat the full set of prefab sources off the scene thread.
    // Reuse recent results across neighboring cells, while retaining the
    // existing per-source periodic probe for edits and asset relocation.
    {
        ScopedMilliseconds sourceLookupTimer{m_lastPrefabPrepareTimings.sourceLookupMs};
        auto& watch=GetPrefabSourceWatch();
        auto& sourceCacheMutex=watch.mutex;
        auto& sourceCache=watch.entries;
        bool allReady=true;
        for (const auto& path:m_prefabRequiredSources)
        {
            if (sources.count(path)) continue;
            std::lock_guard lock(sourceCacheMutex);
            auto& entry=sourceCache[path];
            const auto time=std::chrono::steady_clock::now();
            if (!entry.value && !entry.future.valid())
            {
                entry.future=Engine::Rendering::RenderJobs::Get().Submit([path,readSource] {
                    return readSource(path);
                }).share();
            }
            else if (entry.value && !entry.future.valid() &&
                time-entry.checked>=std::chrono::seconds(1))
            {
                // Keep serving the previous result until the refresh lands.
                // Dropping it made every layer visited less often than the
                // refresh interval find its sources pending on each visit, so
                // a layer whose sources no other layer kept fresh never built.
                entry.future=Engine::Rendering::RenderJobs::Get().Submit([path,readSource] {
                    return readSource(path);
                }).share();
            }
            if (entry.future.valid() && entry.future.wait_for(std::chrono::seconds(0))==std::future_status::ready)
            {
                entry.value=entry.future.get();
                // A shared_future remains valid after get(). Clear it so later
                // lookups do not keep resetting checked and prevent refreshes.
                entry.future={};
                entry.checked=time;
            }
            if (entry.value) sources.emplace(path,*entry.value);
            else allReady=false;
        }
        m_prefabSourcePreparationPending=!allReady;
        if (!allReady)
        {
            // A future revision check must revisit the in-flight scan even
            // though this call already recorded the observed placements.
            m_prefabCheckedRevision=UINT64_MAX;
            return;
        }
    }
    auto* scene=Owner->GetScene();
    if (m_prefabInstances && !m_prefabInstances->building && m_prefabInstances->provider==provider &&
        m_prefabInstances->signature==signature &&
        m_prefabInstances->HasSameLods(lodProfiles) &&
        m_prefabInstances->HasSameConfiguration(*this) &&
        (sourceProbeActive || m_prefabInstances->HasGeneratedObjects(*scene)))
    {
        // Refresh distinct source spellings, not all placement groups. Include
        // resolved identity: overrides/relocations can preserve the timestamp.
        bool same=true;
        const auto sourceProbeStarted=std::chrono::steady_clock::now();
        if (!m_prefabInstances->sourceProbeActive)
        {
            m_prefabInstances->sourceProbeActive=true;
            m_prefabInstances->sourceProbeCursor.clear();
            m_prefabInstances->sourceProbeResults.clear();
            m_prefabInstances->nextCheck=now+std::chrono::seconds(1);
        }
        auto next=m_prefabInstances->sourceProbeCursor.empty()
            ? m_prefabInstances->sources.begin()
            : m_prefabInstances->sources.upper_bound(m_prefabInstances->sourceProbeCursor);
        // Sources the shared worker scan above already resolved are compared
        // all at once; only a synchronous filesystem read ends the frame's
        // share. One source a frame repeated the whole source lookup for every
        // source of every layer (~3 % of the city's simulation thread, 2026-12-05).
        for (bool readOne=false; same && next!=m_prefabInstances->sources.end() && !readOne; ++next)
        {
            const auto resolvedSource = sources.find(next->first);
            readOne = resolvedSource == sources.end();
            auto current = !readOne ? resolvedSource->second : readSource(next->first);
            same=current==next->second;
            m_prefabInstances->sourceProbeResults.emplace(next->first,current);
            m_prefabInstances->sourceProbeCursor=next->first;
        }
        m_lastPrefabPrepareTimings.sourceProbeMs=
            std::chrono::duration<double,std::milli>(
                std::chrono::steady_clock::now()-sourceProbeStarted).count();
        const bool finished=m_prefabInstances->sourceProbeResults.size()==
            m_prefabInstances->sources.size();
        if (!same || finished)
        {
            sources=std::move(m_prefabInstances->sourceProbeResults);
            m_prefabInstances->sourceProbeActive=false;
            m_prefabInstances->sourceProbeCursor.clear();
        }
        if (same && !finished) return;
        if(same)
        {
            // Scene restore/play-stop can replace the placements vector and
            // bump the component revision while restoring identical authored
            // data. Avoid tearing down/rebuilding hundreds of generated batch
            // objects when the actual content and render policy are unchanged.
            m_prefabInstances->nextCheck=now+std::chrono::seconds(1);
            m_prefabInstances->verifiedSourceEpoch=sourceEpoch;
            // Spread the full checks: a fixed 10 s would line every layer
            // that settled together up on the same frame.
            m_prefabInstances->fullCheckDue=now+std::chrono::milliseconds(
                10000+static_cast<int64_t>((reinterpret_cast<uintptr_t>(this)>>4)%5000));
            m_prefabIdleUntil=m_prefabInstances->nextCheck;
            return;
        }
        // A changed or newly resolved source falls through to a rebuild. The
        // remaining paths are resolved by the normal batch builder below.
    }
    validationTimer.Stop();
    ScopedMilliseconds buildTimer{m_lastPrefabPrepareTimings.buildMs};
    BuildProfile buildProfile("TerrainObjectLayer: "+layerName);
    std::map<std::string,std::vector<const Placement*>> groups;
    // Thousands of placements reference a small set of prefab paths. Resolve
    // each distinct spelling once per refresh, retaining relocation checks on
    // subsequent refreshes so newly created project overrides are still found.
    const auto key=[&](const std::string& path) -> const std::string& {
        BuildProfile::Stage stage("prefab_source_lookup");
        auto [entry,inserted]=sources.try_emplace(path);
        if (inserted) entry->second=readSource(path);
        return entry->second.resolved;
    };
    std::map<std::string,std::string> bases;
    {
    BuildProfile::Stage stage("prefab_lod_source_index");
    // Register standalone bases first. A placement may also name a prefab
    // that is an authored LOD variant; its fallback single-level profile must
    // not overwrite the explicit chain that owns that variant.
    for (const auto& [base,lods]:lodProfiles)
        if (Engine::Serialization::PrefabLod::IsPrefab(base))
            bases[key(base)]=base;
    for (const auto& [base,lods]:lodProfiles)
        if (Engine::Serialization::PrefabLod::IsPrefab(base))
        {
            const auto& resolvedBase=key(base);
            const auto registerVariant=[&](const std::string& variant) {
                if (variant.empty()) return;
                const auto& resolvedVariant=key(variant);
                if (resolvedVariant!=resolvedBase) bases[resolvedVariant]=base;
            };
            for (const auto& variant:lods.meshes) registerVariant(variant);
            for (const auto& variant:lods.shadowMeshes) registerVariant(variant);
        }
    }
    // Resolve and classify each asset spelling once, not once per placement.
    // Dense streamed cells often contain thousands of identical paths, and
    // constructing filesystem paths repeatedly is expensive in debug builds.
    std::map<std::string,std::string> placementGroups;
    {
    BuildProfile::Stage stage("prefab_placement_grouping");
    for (const auto& placement:placements)
    {
        auto [group,inserted]=placementGroups.try_emplace(placement.asset);
        if (inserted && Engine::Serialization::PrefabLod::IsPrefab(placement.asset))
        {
            const auto base=bases.find(key(placement.asset));
            group->second=base==bases.end() ? placement.asset:base->second;
        }
        if (!group->second.empty() && !IsPlacementHidden(placement)) groups[group->second].push_back(&placement);
    }
    }
    const bool resume = m_prefabInstances && m_prefabInstances->building &&
        m_prefabInstances->provider == provider &&
        m_prefabInstances->signature == signature &&
        m_prefabInstances->sources == sources &&
        m_prefabInstances->HasSameLods(lodProfiles) &&
        m_prefabInstances->HasSameConfiguration(*this) &&
        m_prefabInstances->HasGeneratedObjects(*scene);
    std::shared_ptr<PrefabInstances> previous;
    if (!resume && m_prefabInstances)
    {
        if (m_prefabInstances->building)
        {
            for (auto id:m_prefabInstances->generated)
                if (auto* object=scene->FindObjectById(id)) scene->RemoveObject(object);
            previous = m_prefabInstances->previous;
        }
        else previous = m_prefabInstances;
    }
    auto runtime=resume ? m_prefabInstances : std::make_shared<PrefabInstances>();
    if (!resume)
    {
        runtime->provider=provider; runtime->signature=signature;
        runtime->sharedParts=SharesPrefabParts();
        runtime->nextPlacementSignatureCheck=now+std::chrono::milliseconds(100);
        runtime->previous=std::move(previous);
        runtime->StoreConfiguration(*this);
        runtime->lods=lodProfiles;
    }
    runtime->building = false;
    runtime->nextCheck=now+std::chrono::seconds(1);
    // Neighboring streamed cells frequently use the same prefab. Keep one
    // provider-free prototype while at least one such cell remains loaded.
    using PrototypeKey = PrefabInstances::PrototypeKey;
    static std::map<PrototypeKey, std::weak_ptr<SharedPrefabPrototype>> prototypeCache;
    // One build per prototype at a time. Cells that stream in together ask
    // for the same prefabs before any of them is cached; each used to build
    // its own copy (a scene with a physics world), use whichever finished
    // first, and keep the others unconsumed until the layer was destroyed,
    // where tearing them down cost 6-12 ms a props layer on the owner thread
    // (the 60-90 ms frames at landscape cell crossings). Owner thread only.
    // Never destroyed: a leftover result must not run a scene destructor
    // during static teardown.
    // ENGINE_PREFAB_PROTOTYPE_SHARE=0 builds per layer as before (A/B runs).
    using PrototypeBuild = std::shared_future<std::shared_ptr<SharedPrefabPrototype>>;
    static auto& buildsInFlight = *new std::map<PrototypeKey, PrototypeBuild>;
    static const bool shareBuilds = []
    {
        const char* setting = std::getenv("ENGINE_PREFAB_PROTOTYPE_SHARE");
        return !(setting && setting[0] == '0');
    }();
    const bool sharedParts=SharesPrefabParts();
    const auto sharedRegistry=sharedParts ? SharedPrefabParts::For(*scene) : nullptr;
    const glm::mat4 layerWorld=Owner->transform.GetWorldMatrix();
    const auto create=[&](const std::string& name) {
        auto* object=scene->AddObject(name); object->runtimeOnly=true;
        // Instance parts render under the layer object's project layer.
        if (Owner) object->layer=Owner->layer;
        object->enabled=false;
        // New batches use layer-local coordinates. Preserving the old world
        // transform here would evaluate the growing scene graph for each batch
        // only to discard the result immediately below.
        if(!scene->SetParentLocal(object,Owner))
            throw std::runtime_error("Unable to parent generated prefab batch");
        object->transform.position={0,0,0}; object->transform.rotation={0,0,0};
        object->transform.scale={1,1,1};
        runtime->generated.push_back(scene->GetObjectId(object)); return object;
    };
    std::map<std::string,std::shared_ptr<SharedPrefabPrototype>> definitions;
    bool constructedPrototype = false;
    bool prototypeWorkStarted = false;
    const auto definition=[&](const std::string& asset) {
        auto& prototype=definitions[asset];
        if (!prototype)
        {
            BuildProfile::Stage stage("prototype_definition");
            const auto& resolved = key(asset);
            const PrototypeKey cacheKey{resolved, sources.at(asset).stamp};
            if (const auto found = prototypeCache.find(cacheKey); found != prototypeCache.end())
                prototype = found->second.lock();
            if (prototype && shareBuilds)
            {
                // Published by another layer meanwhile: drop this layer's
                // reference to the finished build.
                runtime->pendingPrototypes.erase(cacheKey);
                if (const auto build = buildsInFlight.find(cacheKey); build != buildsInFlight.end() &&
                    build->second.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
                    buildsInFlight.erase(build);
            }
            if (!prototype)
            {
                auto pendingPrototype=runtime->pendingPrototypes.find(cacheKey);
                if (pendingPrototype==runtime->pendingPrototypes.end() && shareBuilds)
                    if (const auto build = buildsInFlight.find(cacheKey); build != buildsInFlight.end())
                        pendingPrototype = runtime->pendingPrototypes.emplace(cacheKey, build->second).first;
                if (pendingPrototype!=runtime->pendingPrototypes.end())
                {
                    if (pendingPrototype->second.wait_for(std::chrono::seconds(0))!=std::future_status::ready)
                        return static_cast<SharedPrefabPrototype*>(nullptr);
                    try { prototype=pendingPrototype->second.get(); }
                    catch (...) { prototype.reset(); }
                    runtime->pendingPrototypes.erase(pendingPrototype);
                    buildsInFlight.erase(cacheKey);
                }
                else
                {
                    std::unique_ptr<Engine::Serialization::PreparedPrefab> prepared;
                    if (auto found=runtime->prepared.find(cacheKey);found!=runtime->prepared.end())
                    {
                        prepared=std::move(found->second);
                        runtime->prepared.erase(found);
                    }
                    auto future=Engine::Rendering::RenderJobs::Get().Submit(
                        [resolved,prepared=std::move(prepared)]() mutable {
                            auto result=std::make_shared<SharedPrefabPrototype>();
                            // Parts from mesh files draw from shared geometry:
                            // their definitions load none (SharedGeometry).
                            std::optional<Mesh::DeferFileGeometry> deferGeometry;
                            if (SharedGeometryEnabled()) deferGeometry.emplace();
                            Engine::Core::Object* root=nullptr;
                            if (prepared)
                            {
                                Engine::Serialization::PreparedPrefab::Publication publication(*prepared);
                                root=Engine::Serialization::SceneSerializer::InstantiatePrefabFromValue(
                                    result->scene,resolved,prepared->document,nullptr,false);
                            }
                            else
                                root=Engine::Serialization::SceneSerializer::InstantiatePrefab(
                                    result->scene,resolved,nullptr);
                            result->Compact(root);
                            return result;
                        });
                    PrototypeBuild build = future.share();
                    if (shareBuilds) buildsInFlight.emplace(cacheKey, build);
                    runtime->pendingPrototypes.emplace(cacheKey,std::move(build));
                    prototypeWorkStarted=true;
                    return static_cast<SharedPrefabPrototype*>(nullptr);
                }
                if (!prototype) return static_cast<SharedPrefabPrototype*>(nullptr);
                if (!prototype->valid) { prototype.reset(); return static_cast<SharedPrefabPrototype*>(nullptr); }
                constructedPrototype = true;
                prototypeCache[cacheKey] = prototype;
            }
            if (std::find(runtime->prototypes.begin(), runtime->prototypes.end(), prototype) == runtime->prototypes.end())
                runtime->prototypes.push_back(prototype);
        }
        return prototype.get();
    };
    bool processed = false;
    for (const auto& [asset,records]:groups)
    {
        if (resume && asset < runtime->nextAsset) continue;
        // A removed source has no prototype to publish. Finish the rebuild so
        // previous generated objects can retire; periodic probes can detect
        // the source reappearing later.
        key(asset);
        if (!sources.at(asset).available) continue;
        if (processed && std::chrono::steady_clock::now()>=deadline)
        {
            runtime->building = true;
            runtime->nextAsset = asset;
            break;
        }
        processed = true;
        std::vector<std::string> required{asset};
        if (const auto found = lodProfiles.find(asset); found != lodProfiles.end())
        {
            const auto addResidentLods = [&](std::vector<std::string> paths) {
                paths.erase(std::remove(paths.begin(), paths.end(), std::string{}), paths.end());
                // As the bands below: the last of a longer chain is far blocks' only.
                if (paths.size() > 3) paths = {paths.front(), paths[1], paths[paths.size() - 2]};
                required.insert(required.end(), paths.begin(), paths.end());
            };
            addResidentLods(found->second.meshes);
            addResidentLods(found->second.shadowMeshes);
        }
        bool waiting = false;
        for (const auto& path : required)
        {
            if (path.empty()) continue;
            const auto& resolved = key(path);
            const PrototypeKey cacheKey{resolved, sources.at(path).stamp};
            if (const auto cached = prototypeCache.find(cacheKey);
                cached != prototypeCache.end() && !cached->second.expired()) continue;
            if (auto pendingPrototype=runtime->pendingPrototypes.find(cacheKey);
                pendingPrototype!=runtime->pendingPrototypes.end())
            {
                if (pendingPrototype->second.wait_for(std::chrono::seconds(0))!=std::future_status::ready)
                    waiting=true;
                continue;
            }
            if (runtime->prepared.count(cacheKey)) continue;
            auto pending = runtime->pending.find(cacheKey);
            if (pending == runtime->pending.end())
            {
                auto canceled = runtime->canceled;
                auto future = Engine::Rendering::RenderJobs::Get().Submit([resolved, canceled] {
                    // Components are made here: parts from mesh files load no
                    // geometry of their own (SharedGeometry).
                    std::optional<Mesh::DeferFileGeometry> deferGeometry;
                    if (SharedGeometryEnabled()) deferGeometry.emplace();
                    return Engine::Serialization::PreparedPrefab::Load(resolved, canceled);
                });
                runtime->pending.emplace(cacheKey, std::move(future));
                waiting = true;
            }
            else if (pending->second.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
                waiting = true;
            else
            {
                try { runtime->prepared[cacheKey] = pending->second.get(); }
                catch (...) { runtime->prepared[cacheKey] = nullptr; }
                runtime->pending.erase(pending);
            }
        }
        if (waiting)
        {
            runtime->building = true;
            runtime->nextAsset = asset;
            break;
        }
        // Publishing a prefab prototype and creating a graphics buffer can each
        // take several milliseconds. Keep them in separate preparation steps,
        // even when worker-produced geometry is already ready to upload.
        bool publishedPrototype = false;
        for (const auto& path : required)
        {
            if (path.empty()) continue;
            if (definition(path) && constructedPrototype)
            {
                publishedPrototype = true;
                break;
            }
            if (prototypeWorkStarted) break;
        }
        if (prototypeWorkStarted) publishedPrototype=true;
        if (publishedPrototype)
        {
            runtime->building = true;
            runtime->nextAsset = asset;
            break;
        }
        bool geometryWaiting = false;
        bool uploadedGeometry = false;
        // A layer whose batches a near block draws needs no geometry here.
        const bool renderParts = !suppressPrefabRendering;
        for (const auto& path : required)
        {
            if (!renderParts) break;
            if (path.empty()) continue;
            auto* prototype = definition(path);
            if (!prototype) continue;
            // A part's geometry job: its vertices through `part` (identity for
            // shared, untransformed geometry), indexed and ready to upload.
            const auto submitGeometry = [&](const SharedPrefabPrototype::Part& original, const glm::mat4& part)
            {
                auto vertices = original.vertices;
                auto indices = original.indices;
                auto* bufferFactory = provider->GetBufferFactory();
                const bool createBufferOnWorker = uploadAvailable &&
                    bufferFactory->SupportsWorkerThreadStaticVertexBufferCreation();
                return Engine::Rendering::RenderJobs::Get().Submit(
                    [vertices = std::move(vertices), indices = std::move(indices), part,
                        bufferFactory, createBufferOnWorker]() mutable {
                        return PrepareGeometry(std::move(vertices), std::move(indices), part,
                            bufferFactory, createBufferOnWorker);
                    });
            };
            // Shared geometry: the file, loaded once on a worker, untransformed.
            const auto submitFileGeometry = [&](const std::string& file)
            {
                auto* bufferFactory = provider->GetBufferFactory();
                const bool createBufferOnWorker = uploadAvailable &&
                    bufferFactory->SupportsWorkerThreadStaticVertexBufferCreation();
                return Engine::Rendering::RenderJobs::Get().Submit(
                    [file, bufferFactory, createBufferOnWorker]() {
                        Mesh loaded;
                        loaded.LoadFromFile(file);
                        return PrepareGeometry(loaded.GetVertices(), loaded.GetIndices(), glm::mat4(1.f),
                            bufferFactory, createBufferOnWorker);
                    });
            };
            // Installs a finished job's buffers (one upload per call).
            const auto installGeometry = [&](SharedPrefabPrototype::PreparedGeometry& prepared)
            {
                if (!prepared.mesh) return;
                ScopedMilliseconds bufferTimer{m_lastPrefabPrepareTimings.mainBufferCreateMs};
                if (uploadAvailable) *uploadAvailable = false;
                if (prepared.graphicsBuffer)
                    prepared.mesh->InstallPreparedStaticVertexBuffer(
                        std::move(prepared.graphicsBuffer), provider->GetBufferFactory(), &prepared.indexBuffer,
                        prepared.buffer.surfaceFormat);
                else
                    prepared.mesh->CreateBuffer(provider->GetBufferFactory(), &prepared.buffer, &prepared.indexBuffer);
            };
            const auto uploadBlocked = [&] { return uploadedGeometry || (uploadAvailable && !*uploadAvailable); };
            for (auto& part : prototype->parts)
            {
                auto* original = &part;
                const SharedPrefabPrototype::GeometryKey geometryKey{original, provider};
                const std::string sourceKey = SharedSourcePartKey(geometryKey);
                if (const auto* source = prototype->sources.FindPart(sourceKey);
                    source && !source->representations.empty()) continue;
                // Shared geometry (SharedGeometry): one upload per source for
                // every prototype and layer.
                if (const auto identity = SharedGeometryIdentity(*original, provider); !identity.empty())
                {
                    auto& entry = SharedGeometry()[identity];
                    auto mesh = entry.mesh.lock();
                    if (!mesh && !entry.future.valid())
                    {
                        const bool workerBuffer = uploadAvailable &&
                            provider->GetBufferFactory()->SupportsWorkerThreadStaticVertexBufferCreation();
                        entry.future = submitFileGeometry(original->file);
                        if (workerBuffer) *uploadAvailable = false;
                        geometryWaiting = true;
                        continue;
                    }
                    if (!mesh)
                    {
                        if (uploadBlocked() ||
                            entry.future.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
                        { geometryWaiting = true; continue; }
                        auto prepared = entry.future.get();
                        installGeometry(prepared);
                        mesh = prepared.mesh;
                        entry.mesh = mesh;
                        uploadedGeometry = true;
                    }
                    original->local = true;
                    prototype->sources.SetRepresentations(sourceKey, {std::move(mesh)});
                    continue;
                }
                auto pendingGeometry = prototype->pendingGeometry.find(geometryKey);
                if (pendingGeometry == prototype->pendingGeometry.end())
                {
                    const bool workerBuffer = uploadAvailable &&
                        provider->GetBufferFactory()->SupportsWorkerThreadStaticVertexBufferCreation();
                    prototype->pendingGeometry.emplace(geometryKey,
                        submitGeometry(*original, original->world));
                    if (workerBuffer) *uploadAvailable = false;
                    geometryWaiting = true;
                }
                else if (uploadBlocked() ||
                    pendingGeometry->second.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
                    geometryWaiting = true;
                else
                {
                    auto prepared = pendingGeometry->second.get();
                    prototype->pendingGeometry.erase(pendingGeometry);
                    installGeometry(prepared);
                    prototype->sources.SetRepresentations(sourceKey,
                        {std::move(prepared.mesh)});
                    uploadedGeometry = true;
                }
            }
        }
        if (geometryWaiting || uploadedGeometry)
        {
            runtime->building = true;
            runtime->nextAsset = asset;
            break;
        }
        auto* root=definition(asset);
        if (!root) continue;
        const auto placementMatrix=[this](const Placement& placement) {
            return PlacementTransform(placement);
        };
        // CPU records represent shared prefab parts. Spatial placement ordering
        // remains useful to GPU culling without multiplying every tile by each
        // mesh part, material and LOD in the object/component hierarchy.
        auto& tileInstances = runtime->tileLayers;
        // Resuming another mesh part already owns these placement transforms.
        // Rebuilding and discarding them on every budgeted call made dense
        // layers pay the full placement cost repeatedly during load/restore.
        if (renderParts && runtime->nextPart == 0)
        {
            const float prefabGroupSpan=std::clamp(prefabInstanceGroupSpanMeters,8.f,256.f);
            std::map<std::pair<int,int>,std::vector<const Placement*>> tiles;
            for (const auto* placement:records)
                tiles[{int(std::floor(placement->position.x/prefabGroupSpan)),
                    int(std::floor(placement->position.z/prefabGroupSpan))}].push_back(placement);
            static const bool renderBlocks = [] {
                const char* value = std::getenv("ENGINE_PREFAB_RENDER_BLOCKS");
                return !value || value[0] != '0';
            }();
            // A layer with a minimum draw distance keeps its spatial tiles as its
            // blocks: the renderer skips whole blocks nearer than it, and a packed
            // block of a sparse layer (the far skyline: 4,000 boxes) spanned the
            // whole island, so none was ever skipped (2026-12-07).
            if (renderBlocks && !(minimumDistance > 0.f))
            {
                // Bounded blocks share placements across all parts/bands. A
                // streamed layer remains an independent residency/edit unit;
                // no placement is removed or moved into another layer.
                std::map<std::pair<int,int>,std::vector<const Placement*>> blocks;
                auto packed = MeshInstanceLayerData::PackPlacementBlocks(tiles);
                for (size_t block = 0; block < packed.size(); ++block)
                    blocks.emplace(std::make_pair(int(block), 0), std::move(packed[block]));
                tiles = std::move(blocks);
            }
            std::map<std::pair<int,int>,MeshInstanceLayerData> tileLayers;
            for (const auto& [tile,tileRecords]:tiles)
            {
                std::vector<glm::mat4> transforms;
                std::vector<uint64_t> ids;
                transforms.reserve(tileRecords.size());
                ids.reserve(tileRecords.size());
                for (const auto* placement:tileRecords)
                {
                    transforms.push_back(placementMatrix(*placement));
                    ids.push_back(placement->id);
                }
                tileLayers[tile].SetPlacements(std::move(transforms),std::move(ids));
            }
            tileInstances=std::move(tileLayers);
            runtime->worldBlocks.clear();
            runtime->groupStart = runtime->generated.size();
            runtime->sharedStart = runtime->sharedBlocks.size();
        }
        const auto profileEntry=lodProfiles.find(asset);
        const auto lodProfile=profileEntry==lodProfiles.end()
            ? GetObjectLodProfile(asset) : profileEntry->second;
        std::vector<std::string> chain=lodProfile.meshes.empty()
            ? std::vector<std::string>{asset} : lodProfile.meshes;
        std::vector<std::string> shadowChain=lodProfile.shadowMeshes;
        chain.erase(std::remove(chain.begin(),chain.end(),std::string{}),chain.end());
        if(chain.empty()) chain.push_back(asset);
        shadowChain.erase(std::remove(shadowChain.begin(),shadowChain.end(),std::string{}),shadowChain.end());
        const bool dedicatedShadowProxy=!shadowChain.empty();
        if(!dedicatedShadowProxy) shadowChain=chain;
        // The renderer's three resident bands support material changes per level.
        // Every level is geometry (`engine foliage bake-cards`), the same from
        // every side, so nothing changes as the camera moves round a tree.
        // A chain of more than three ends with its far crown (a few big
        // cards), which only far blocks draw (TerrainManager FarObjects:
        // chain.back()); the near bands end with the level before it, the
        // full card crown. Near crowns in the far blocks cost 80-100 ms of
        // GPU a frame over a wide forest view (2026-11-27).
        if (chain.size()>3) chain={chain.front(),chain[1],chain[chain.size()-2]};
        if (shadowChain.size()>3) shadowChain={shadowChain.front(),shadowChain[1],shadowChain[shadowChain.size()-2]};
        // What the per-layer instance data ends with once both chains ran.
        const int sharedMaximumLod=int(std::max(chain.size(),shadowChain.size()))-1;
        // LOD0's height above its origin, for lodReferenceHeight: from the
        // prototype's own meshes (their vertices, placed by their parts'
        // transforms), measured once per asset; 0 while the prototype loads.
        float assetHeight=0.f;
        if (lodReferenceHeight>0.f)
        {
            static std::mutex heightMutex;
            static std::map<std::string,float> heights;
            {
                std::lock_guard lock(heightMutex);
                if (const auto found=heights.find(chain.front()); found!=heights.end()) assetHeight=found->second;
            }
            if (assetHeight<=0.f)
                if (auto* lodPrototype=definition(chain.front()))
                {
                    // Baked parts from their vertices; shared parts keep no
                    // geometry of their own: their sources' bounds.
                    assetHeight=lodPrototype->bakedHeight;
                    for (const auto& original:lodPrototype->parts)
                    {
                        if (!original.local) continue;
                        const auto* sharedPart=lodPrototype->sources.FindPart(SharedSourcePartKey(
                            SharedPrefabPrototype::GeometryKey{&original,provider}));
                        const auto sharedSource=sharedPart && !sharedPart->representations.empty()
                            ? sharedPart->representations.front() : nullptr;
                        if (sharedSource && sharedSource->HasBounds())
                            for (int corner=0;corner<8;++corner)
                            {
                                const auto low=sharedSource->GetBoundsMin(), high=sharedSource->GetBoundsMax();
                                assetHeight=std::max(assetHeight,(original.world*glm::vec4(
                                    corner&1 ? high.x:low.x, corner&2 ? high.y:low.y,
                                    corner&4 ? high.z:low.z,1.f)).y);
                            }
                    }
                    if (assetHeight>0.f)
                    {
                        std::lock_guard lock(heightMutex);
                        heights[chain.front()]=assetHeight;
                        if (std::getenv("ENGINE_LOD_HEIGHT_LOG"))
                            std::printf("[LodHeight] %s %.1f m, distances x%.2f\n",asset.c_str(),assetHeight,
                                std::clamp(assetHeight/lodReferenceHeight,.2f,1.f));
                    }
                }
        }
        auto distances=GetDrawLodDistances(asset,chain.size(),assetHeight);
        auto shadowDistances=GetDrawLodDistances(asset,shadowChain.size(),assetHeight);
        // LOD priority (Core/Rendering/Lod/LodPriority.h): the object's own
        // distances win over the layer's; the layer's keepLodDetail, or the
        // object's own, keeps scene scaling from lowering them.
        bool pinnedLod=keepLodDetail;
        if (const auto* own=definition(chain.front()); own && own->ownLod)
        {
            const auto ownDistances=[&](size_t count) {
                // As GetDrawLodDistances: two levels switch at LOD 2's distance.
                return count<2 ? std::vector<float>{} : count==2
                    ? std::vector<float>{own->ownLodDistances.y}
                    : std::vector<float>{own->ownLodDistances.x,own->ownLodDistances.y};
            };
            distances=ownDistances(chain.size());
            shadowDistances=ownDistances(shadowChain.size());
            pinnedLod=true;
        }
        {
            std::lock_guard lock(TerrainEvents::drawDistanceMutex);
            TerrainEvents::drawDistances[asset]=distances;
        }
        size_t partIndex = 0;
        bool processedPart = false;
        bool moreParts = false;
        const auto buildChain=[&](const std::vector<std::string>& meshes,
            const std::vector<float>& lodDistances, bool shadowProxyOnly)
        {
            for (size_t lod=0;lod<meshes.size();++lod)
            {
                auto* prototype=definition(meshes[lod]);
                if (!prototype) continue;
                // Parts of one shared geometry, material and mesh settings draw
                // as one (SharedGeometry): each placement times each part's
                // transform. Baked parts stay one each. The order is fixed for
                // a prototype, so nextPart resumes across budgeted calls.
                struct PartGroup
                {
                    SharedPrefabPrototype::Part* original = nullptr;
                    std::shared_ptr<Mesh> source;
                    std::vector<glm::mat4> parts;
                    bool local = false;
                };
                std::vector<PartGroup> partGroups;
                {
                    BuildProfile::Stage groupStage("batch_part_groups");
                    std::map<std::tuple<const Mesh*, size_t, float, bool>, size_t> groupIndex;
                    for (auto& candidateEntry:prototype->parts)
                    {
                        auto* candidate=&candidateEntry;
                        const auto* candidatePart = prototype->sources.FindPart(
                            SharedSourcePartKey(SharedPrefabPrototype::GeometryKey{candidate, provider}));
                        auto candidateSource = candidatePart && !candidatePart->representations.empty()
                            ? candidatePart->representations.front() : nullptr;
                        if (!candidateSource || !candidate->local)
                        {
                            partGroups.push_back({candidate, std::move(candidateSource), {}, false});
                            continue;
                        }
                        const auto groupKey = std::make_tuple(static_cast<const Mesh*>(candidateSource.get()),
                            candidate->materialIdentity,
                            candidate->foliageWindStrength, bool(candidate->foliageWindTree));
                        const auto [entry, inserted] = groupIndex.try_emplace(groupKey, partGroups.size());
                        if (inserted) partGroups.push_back({candidate, std::move(candidateSource), {}, true});
                        partGroups[entry->second].parts.push_back(candidate->world);
                    }
                }
                for (auto& group:partGroups)
                {
                    auto* original = group.original;
                    if (partIndex++ < runtime->nextPart) continue;
                    // Complete at least one part for forward progress, then
                    // use the remaining shared frame budget for other parts.
                    if (processedPart && std::chrono::steady_clock::now()>=deadline)
                    { moreParts = true; return; }
                    processedPart = true;
                    runtime->nextPart = partIndex;
                    // Share indexed geometry across placements, tiles and streamed cells.
                    const auto geometryKey = SharedPrefabPrototype::GeometryKey{
                        original, provider};
                    const std::string sourceKey = SharedSourcePartKey(geometryKey);
                    auto* sourcePart = prototype->sources.FindPart(sourceKey);
                    auto source = group.source;
                    if (!sourcePart || !source) continue;
                    // Untransformed shared geometry placed off the prefab's origin
                    // (a kit module in a building): its own instance transforms.
                    const bool partTransforms = group.local &&
                        !(group.parts.size() == 1 && group.parts.front() == glm::mat4(1.f));
                    BuildProfile::Stage instanceStage("batch_instances");
                    std::string sharedKey;
                    for (auto& [tile,layerData]:tileInstances)
                    {
                        const glm::vec3 windPadding(1.5f*std::max(0.f,source->GetBoundsMax().y)*
                            std::clamp(original->foliageWindStrength,0.f,1.f));
                        MeshInstanceLayerData partData;
                        auto* data = &layerData;
                        if (partTransforms)
                        {
                            BuildProfile::Stage partStage("batch_part_transforms");
                            const auto& placed = layerData.GetTransforms();
                            const auto& placedIds = layerData.GetPlacementIds();
                            std::vector<glm::mat4> transforms;
                            std::vector<uint64_t> ids;
                            transforms.reserve(placed.size() * group.parts.size());
                            ids.reserve(transforms.capacity());
                            for (size_t placement = 0; placement < placed.size(); ++placement)
                                for (const auto& part : group.parts)
                                {
                                    transforms.push_back(placed[placement] * part);
                                    ids.push_back(placedIds[placement]);
                                }
                            partData.SetPlacements(std::move(transforms), std::move(ids));
                            data = &partData;
                        }
                        MeshInstanceLayerData::Batch batch;
                        {
                            BuildProfile::Stage boundsStage("batch_instance_transforms_bounds");
                            batch=data->BuildBatch(*source,windPadding);
                        }
                        const auto& instances=data->GetInstanceData();
                        BuildProfile::Stage objectStage("batch_instance_objects");
                        instances->maximumLod=std::max(instances->maximumLod,int(meshes.size())-1);
                        // The part's mesh settings, for a per-layer object or a
                        // shared one (whose key is made from them).
                        const auto configureMesh=[&](Mesh* mesh) {
                        mesh->screenLodSelection=lodProfile.screenSizeSelection || screenLodSelection;
                        mesh->distanceLodOverride=lodProfile.distanceOverride || distanceLodOverride;
                        mesh->screenLod1Pixels=lodProfile.screenThresholdsPixels.size()>0 &&
                            std::isfinite(lodProfile.screenThresholdsPixels[0])
                            ? std::clamp(lodProfile.screenThresholdsPixels[0],0.f,100000.f)
                            : screenLod1Pixels;
                        const float requestedLod2Pixels=lodProfile.screenThresholdsPixels.size()>1 &&
                            std::isfinite(lodProfile.screenThresholdsPixels[1])
                            ? std::clamp(lodProfile.screenThresholdsPixels[1],0.f,100000.f)
                            : screenLod2Pixels;
                        mesh->screenLod2Pixels=std::min(mesh->screenLod1Pixels,
                            requestedLod2Pixels);
                        mesh->screenLodHysteresis=lodProfile.screenSizeSelection
                            ? std::clamp(std::isfinite(lodProfile.hysteresis)
                                ? lodProfile.hysteresis : screenLodHysteresis,0.f,.5f)
                            : screenLodHysteresis;
                        mesh->useBoundsForShadowCulling=true;
                        mesh->minimumDrawDistance=std::max(0.f,minimumDistance);
                        // SceneRenderMode::Buildings: box in a far block or a far-only layer
                        // (stand-ins), far skyline, near blockout box.
                        {
                            // The box's mesh file or its prefab (BlockoutBox_Stone.prefab draws a
                            // plain box mesh).
                            const bool box=original->file.find("BlockoutBox")!=std::string::npos ||
                                asset.find("BlockoutBox")!=std::string::npos;
                            mesh->debugCategory=!drawNear || (handoverRole==2 && box) ? 3
                                : minimumDistance>0.f ? 4 : box ? 5 : 0;
                        }
                        mesh->handoverRole=handoverRole;
                        mesh->lodDetailPinned=pinnedLod;
                        mesh->foliageWindStrength=original->foliageWindStrength;
                        mesh->foliageWindTree=original->foliageWindTree;
                        const auto& sourcePath=original->file;
                        mesh->treeTimingGeometry=sourcePath.find("/Woodland/Oaks/")!=std::string::npos ||
                            sourcePath.find("\\Woodland\\Oaks\\")!=std::string::npos;
                        mesh->runtimeShadowDistance=std::max(0.f,
                            lodProfile.shadowDistance > 0.f
                                ? std::min(shadowDistance,lodProfile.shadowDistance)
                                : shadowDistance);
                        mesh->cullAfterLastLod = lodProfile.cullAfterLastLod &&
                            std::isfinite(lodProfile.finalLodCullDistance) &&
                            lodProfile.finalLodCullDistance > 0.f;
                        mesh->finalLodCullDistance = mesh->cullAfterLastLod
                            ? lodProfile.finalLodCullDistance : 0.f;
                        mesh->runtimeShadowFadeWidth=GetShadowFadeWidth();
                        mesh->dedicatedShadowProxy=dedicatedShadowProxy;
                        mesh->shadowProxyOnly=shadowProxyOnly;
                        if (shadowProxyOnly || !dedicatedShadowProxy)
                            mesh->fixedShadowLodBand=shadowLod<0 ? -1:std::min(shadowLod,int(meshes.size())-1);
                        else mesh->fixedShadowLodBand=-1;
                        // Far casters: the chain's last level (a tree's
                        // card crown) keeps casting out to farShadowDistance,
                        // into the far cascade. With a fixed shadow band it
                        // starts where that band's shadows fade out.
                        const bool farCaster = !shadowProxyOnly &&
                            lod + 1 == meshes.size() &&
                            farShadowDistance > mesh->runtimeShadowDistance + 1.f;
                        if (farCaster)
                        {
                            mesh->farShadowCaster = true;
                            mesh->farShadowMinDistance =
                                mesh->fixedShadowLodBand >= 0 &&
                                mesh->fixedShadowLodBand != int(lod)
                                ? mesh->runtimeShadowDistance : 0.f;
                            mesh->runtimeShadowDistance = farShadowDistance;
                        }
                        if (meshes.size()>1)
                        {
                            mesh->instanceLodBand=int(lod);
                            mesh->instanceLodDistances={lodDistances[0],lodDistances.size()>1 ? lodDistances[1]:1.e20f};
                        }
                        };
                        const auto addMaterial=[&](Engine::Core::Object* object, Mesh* mesh) {
                        if (const auto* material=original->material)
                        {
                            sourcePart = prototype->sources.FindPart(sourceKey);
                            if (!sourcePart->hasMaterialState)
                                prototype->sources.SetMaterialState(sourceKey,
                                    material->Serialize());
                            sourcePart = prototype->sources.FindPart(sourceKey);
                            BuildProfile::Stage materialStage("batch_instance_materials");
                            auto* copy=object->AddComponent<Material>();
                            {
                                BuildProfile::Stage stage("batch_material_copy_resolved");
                                copy->CopyResolvedStateFrom(*material,
                                    &sourcePart->materialState);
                            }
                            {
                                BuildProfile::Stage stage("batch_material_graphics");
                                copy->OnAfterDeserialize(provider);
                            }
                            if (shadowDistance<=0 && !mesh->farShadowCaster)
                                copy->castsShadows=false;
                        }
                        };
                        const auto elementCount = source->GetIndexCount()
                            ? source->GetIndexCount() : source->GetVertexCount();
                        if (sharedParts)
                        {
                            // The part's key: everything that makes its object
                            // differ (geometry, material, level and role, every
                            // mesh setting, project layer).
                            if (sharedKey.empty())
                            {
                                Mesh probe;
                                configureMesh(&probe);
                                const auto* material=original->material;
                                char buffer[640];
                                std::snprintf(buffer,sizeof(buffer),
                                    "%p|%llx|%zu|%d|%d|%d|%d|%d|%.6g|%.6g|%.6g|%d|%.6g|%d|%d|%.6g|%d|%.6g|%.6g|%d|%d|%d|%d|%.6g|%d|%.6g|%.6g|%d|%d|%d|%.6g|%d",
                                    static_cast<const void*>(source.get()),
                                    static_cast<unsigned long long>(original->materialIdentity),
                                    lod,int(shadowProxyOnly),Owner->layer,int(probe.screenLodSelection),
                                    int(probe.distanceLodOverride),int(probe.useBoundsForShadowCulling),
                                    probe.screenLod1Pixels,probe.screenLod2Pixels,probe.screenLodHysteresis,
                                    int(probe.foliageWindTree),probe.foliageWindStrength,int(probe.treeTimingGeometry),
                                    int(probe.cullAfterLastLod),probe.finalLodCullDistance,
                                    int(probe.dedicatedShadowProxy),probe.runtimeShadowDistance,probe.runtimeShadowFadeWidth,
                                    probe.fixedShadowLodBand,int(probe.farShadowCaster),probe.instanceLodBand,
                                    int(shadowDistance<=0 && !probe.farShadowCaster),probe.farShadowMinDistance,
                                    int(meshes.size()),probe.instanceLodDistances.x,probe.instanceLodDistances.y,
                                    sharedMaximumLod,probe.handoverRole,int(probe.lodDetailPinned),probe.minimumDrawDistance,int(probe.debugCategory));
                                sharedKey=buffer;
                            }
                            // Parts with their own transforms have their own block.
                            std::shared_ptr<Mesh::InstanceData> partWorld;
                            auto& world=partTransforms ? partWorld : runtime->worldBlocks[tile];
                            if (!world)
                            {
                                // World-space copy of this block, shared by the
                                // asset's parts (the per-layer objects sat under
                                // the layer object at its transform).
                                world=std::make_shared<Mesh::InstanceData>();
                                world->transforms.reserve(instances->transforms.size());
                                for (const auto& local:instances->transforms)
                                {
                                    glm::mat4 matrix(1.f);
                                    for (int row=0;row<3;++row) for (int column=0;column<4;++column)
                                        matrix[column][row]=local.rows[row][column];
                                    matrix=layerWorld*matrix;
                                    Mesh::InstanceTransform transform{};
                                    for (int row=0;row<3;++row)
                                        transform.rows[row]={matrix[0][row],matrix[1][row],matrix[2][row],matrix[3][row]};
                                    world->transforms.push_back(transform);
                                }
                                world->placementIds=instances->placementIds;
                                if (!scene->HasStarted())
                                    world->placementLayers.assign(world->transforms.size(),scene->GetObjectId(Owner));
                                world->traceSource=layerName=="Far objects" ? 3 :
                                    Owner->name.rfind("Near objects",0)==0 ? 2 : 1;
                                world->maximumLod=sharedMaximumLod;
                            }
                            // The block's world bounds: the layer-local batch
                            // box through the layer's transform.
                            Mesh::InstanceBlock block{world};
                            block.minimum=glm::vec3(std::numeric_limits<float>::max());
                            block.maximum=glm::vec3(-std::numeric_limits<float>::max());
                            for (int corner=0;corner<8;++corner)
                            {
                                const glm::vec3 point(layerWorld*glm::vec4(
                                    corner&1 ? batch.maximum.x:batch.minimum.x,
                                    corner&2 ? batch.maximum.y:batch.minimum.y,
                                    corner&4 ? batch.maximum.z:batch.minimum.z,1.f));
                                block.minimum=glm::min(block.minimum,point);
                                block.maximum=glm::max(block.maximum,point);
                            }
                            SharedPrefabParts::Part part;
                            part.key=sharedKey;
                            part.name=original->name+" (lod "+std::to_string(lod)+
                                (shadowProxyOnly ? ", shadow)":")");
                            part.projectLayer=Owner->layer;
                            part.source=source;
                            part.ranges={{0,elementCount,0,0}};
                            part.maximumLod=sharedMaximumLod;
                            part.configure=[&](Engine::Core::Object& object, Mesh& mesh) {
                                configureMesh(&mesh);
                                addMaterial(&object,&mesh);
                            };
                            runtime->sharedBlocks.push_back(
                                sharedRegistry->Attach(*scene,part,std::move(block)));
                            continue;
                        }
                        auto* object=create("Shared prefab part: "+original->name+" ("+
                            std::to_string(tile.first)+","+std::to_string(tile.second)+")");
                        auto* mesh=object->AddComponent<Mesh>();
                        configureMesh(mesh);
                        mesh->SetInstancedGeometry(source,instances,{{0,elementCount,0,
                            static_cast<uint32_t>(data->Size())}},batch.minimum,batch.maximum);
                        addMaterial(object,mesh);
                    }
                }
            }
        };
        if (renderParts) buildChain(chain,distances,false);
        if (renderParts && dedicatedShadowProxy && !moreParts) buildChain(shadowChain,shadowDistances,true);
        if (moreParts)
        {
            runtime->building = true;
            runtime->nextAsset = asset;
            break;
        }
        // Collider policy belongs to the shared prefab. None are synthesized
        // when it has no collider; adding one later applies to every placement.
        BuildProfile::Stage colliderStage("batch_colliders");
        auto* colliderRoot=root;
        // Groups have already been canonicalized to their authored base above.
        // Resolving every LOD path again here performs many filesystem probes
        // for every batch part, even when the prefab has no colliders.
        if (const auto found = lodProfiles.find(asset); found != lodProfiles.end())
            colliderRoot = definition(found->first);
        if (colliderRoot && !suppressPrefabColliders && colliderCellSize > 0.f)
        {
            // Streamed colliders (Update): keep the prefab's colliders as
            // templates; objects are made for the squares near the camera.
            std::vector<ColliderTemplate> templates;
            for (const auto& collider:colliderRoot->colliders)
            {
                ColliderTemplate entry;
                entry.local = collider.local;
                entry.collider = collider.collider;
                if (collider.hasBody) entry.body = collider.body;
                // Compound candidate: an enabled box on a static, non-trigger body (or none).
                PrimitiveObjectCollider probe;
                probe.Deserialize(entry.collider);
                std::string kind = probe.shape;
                std::transform(kind.begin(), kind.end(), kind.begin(), [](unsigned char c) { return char(std::tolower(c)); });
                std::string bodyType = "static";
                bool trigger = false;
                if (entry.body.IsObject())
                {
                    if (entry.body.Has("bodyType")) bodyType = entry.body["bodyType"].AsString();
                    std::transform(bodyType.begin(), bodyType.end(), bodyType.begin(), [](unsigned char c) { return char(std::tolower(c)); });
                    trigger = entry.body.Has("isTrigger") && entry.body["isTrigger"].AsBool();
                }
                entry.box = probe.collisionEnabled && (kind == "box" || kind == "cube") && bodyType == "static" && !trigger;
                entry.boxCenter = probe.center;
                entry.boxSize = glm::abs(probe.size);
                entry.bodyKey = entry.body.IsObject() ? Engine::Serialization::JsonWriteCompact(entry.body) : std::string();
                templates.push_back(std::move(entry));
            }
            std::set<std::string> assets;
            for (const auto* placement:records) assets.insert(placement->asset);
            for (const auto& placementAsset:assets)
            {
                if (templates.empty()) m_colliderTemplates.erase(placementAsset);
                else m_colliderTemplates[placementAsset] = templates;
            }
            ++m_colliderTemplatesRevision;
        }
        else if (colliderRoot && !suppressPrefabColliders)
            for (const auto& collider:colliderRoot->colliders)
        {
            for (const auto* placement:records)
            {
                auto* object=create("Prefab collider: "+colliderRoot->rootName);
                const auto matrix=placementMatrix(*placement)*collider.local;
                object->transform.position=glm::vec3(matrix[3]);
                // Rotation and per-axis scale from the columns (a stretched
                // placement scales each axis differently).
                glm::mat3 rotation(matrix);
                glm::vec3 axisScale(1.f);
                for(int axis=0;axis<3;++axis)
                {
                    axisScale[axis]=std::max(glm::length(rotation[axis]),1.e-6f);
                    rotation[axis]/=axisScale[axis];
                }
                object->transform.rotation=glm::eulerAngles(glm::quat_cast(rotation));
                object->transform.scale=axisScale;
                auto* copy=object->AddComponent<PrimitiveObjectCollider>(); copy->Deserialize(collider.collider);
                auto* body=object->AddComponent<RigidBody>();
                if (collider.hasBody) body->Deserialize(collider.body);
                else body->bodyType="Static";
            }
        }
        if (!runtime->previous)
        {
            for (size_t i = runtime->groupStart; i < runtime->generated.size(); ++i)
                if (auto* object = scene->FindObjectById(runtime->generated[i])) object->enabled = true;
            for (size_t i = runtime->sharedStart; i < runtime->sharedBlocks.size(); ++i)
                SharedPrefabParts::Activate(runtime->sharedBlocks[i]);
        }
        runtime->nextPart = 0;
        tileInstances.clear();
    }
    if (!runtime->building && runtime->previous)
    {
        for (auto id : runtime->previous->generated)
            if (auto* object = scene->FindObjectById(id)) scene->RemoveObject(object);
        runtime->previous.reset();
        for (auto id : runtime->generated)
            if (auto* object = scene->FindObjectById(id)) object->enabled = true;
        for (const auto& handle : runtime->sharedBlocks)
            SharedPrefabParts::Activate(handle);
    }
    runtime->sources=std::move(sources);
    runtime->lods=lodProfiles;
    m_prefabInstances=std::move(runtime);
}

// --- collider streaming (colliderCellSize > 0) ---------------------------------

namespace
{
// ENGINE_COMPOUND_COLLIDERS=0: every streamed collider its own object (A/B runs).
const bool compoundEnabled = []
{
    const char* value = std::getenv("ENGINE_COMPOUND_COLLIDERS");
    return !(value && value[0] == '0');
}();

// A box collider (centre and size in its frame) under matrix as an oriented box in the
// matrix's parent frame; false when the matrix shears it (then it keeps its own object).
bool PlacedColliderBox(const glm::mat4& matrix, const glm::vec3& center, const glm::vec3& size,
    Engine::Components::RigidBody::PreparedBox& box)
{
    glm::vec3 axes[3];
    glm::vec3 lengths;
    for (int axis = 0; axis < 3; ++axis)
    {
        const glm::vec3 column(matrix[axis]);
        lengths[axis] = glm::length(column);
        if (!(lengths[axis] > 1e-6f) || !std::isfinite(lengths[axis])) return false;
        axes[axis] = column / lengths[axis];
    }
    if (std::abs(glm::dot(axes[0], axes[1])) > 1e-3f || std::abs(glm::dot(axes[0], axes[2])) > 1e-3f ||
        std::abs(glm::dot(axes[1], axes[2])) > 1e-3f)
        return false;
    if (glm::dot(glm::cross(axes[0], axes[1]), axes[2]) < 0.f) axes[0] = -axes[0];   // mirrored: a box is symmetric
    box.axes = glm::mat3(axes[0], axes[1], axes[2]);
    box.center = glm::vec3(matrix * glm::vec4(center, 1.f));
    box.halfExtents = size * .5f * lengths;
    return true;
}
}

void TerrainObjectLayer::ClearColliderCells()
{
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    if (scene)
        for (auto& [cell, entry] : m_colliderCells)
            for (const auto id : entry.objects)
                if (auto* object = scene->FindObjectById(id)) scene->RemoveObject(object);
    m_colliderCells.clear();
    m_colliderCentre = {-0x7fffffff, -0x7fffffff};
}

size_t TerrainObjectLayer::GetStreamedColliderBoxCount() const
{
    size_t boxes = 0;
    for (const auto& [cell, entry] : m_colliderCells) boxes += entry.boxes;
    return boxes;
}

bool TerrainObjectLayer::FindColliderPlacement(uint64_t objectId, uint32_t childIndex, uint32_t& placement) const
{
    for (const auto& [cell, entry] : m_colliderCells)
        for (const auto& compound : entry.compounds)
            if (compound.object == objectId)
            {
                if (childIndex >= compound.placements.size()) return false;
                placement = compound.placements[childIndex];
                return true;
            }
    return false;
}

size_t TerrainObjectLayer::GetStreamedColliderCount(size_t* enabled) const
{
    size_t total = 0, active = 0;
    for (const auto& [cell, entry] : m_colliderCells)
    {
        total += entry.objects.size();
        if (entry.enabled) active += entry.objects.size();
    }
    if (enabled) *enabled = active;
    return total;
}

void TerrainObjectLayer::Update()
{
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    if (!scene || !scene->HasStarted() || !(colliderCellSize > 0.f)) return;
    // Streams collider objects only: a frame recording beside this update
    // (pipelined frame, todo.md B1) never draws them, the objects added here
    // join the scene at the commit (fenced) and recording reads object ids
    // from the objects (Object::SceneObjectId), not the scene's id map this
    // changes. So no wait; the probe lists it (ENGINE_PIPELINE_FENCE_LOG).
    scene->ProbeRenderReaders("TerrainObjectLayer::Update");
    const float size = std::max(colliderCellSize, 1.f);
    const int radius = std::clamp(colliderCellRadius, 0, 64);

    // Placements changed (or new templates): index them again and start over.
    if (m_colliderIndexRevision != GetConfigurationRevision() || m_colliderIndexData != placements.data() ||
        m_colliderIndexCount != placements.size() || m_colliderIndexTemplates != m_colliderTemplatesRevision ||
        m_colliderIndexCellSize != size)
    {
        ClearColliderCells();
        m_colliderIndex.clear();
        for (uint32_t i = 0; i < placements.size(); ++i)
        {
            const auto& placement = placements[i];
            if (m_colliderTemplates.find(placement.asset) == m_colliderTemplates.end()) continue;
            if (IsPlacementHidden(placement)) continue;   // in an open road cut
            m_colliderIndex[{int(std::floor(placement.position.x / size)),
                int(std::floor(placement.position.z / size))}].push_back(i);
        }
        m_colliderIndexRevision = GetConfigurationRevision();
        m_colliderIndexData = placements.data();
        m_colliderIndexCount = placements.size();
        m_colliderIndexTemplates = m_colliderTemplatesRevision;
        m_colliderIndexCellSize = size;
    }
    if (m_colliderIndex.empty()) return;

    auto* camera = scene->FindGameCamera();
    if (!camera || !camera->Owner) return;
    const glm::vec3 viewer = glm::vec3(glm::inverse(Owner->transform.GetWorldMatrix()) *
        glm::vec4(camera->Owner->transform.GetWorldPosition(), 1.f));
    const std::pair<int,int> centre{int(std::floor(viewer.x / size)), int(std::floor(viewer.z / size))};
    if (centre == m_colliderCentre && radius == m_colliderRadius) return;
    m_colliderCentre = centre;
    m_colliderRadius = radius;
    const auto distance = [&](const std::pair<int,int>& cell) {
        return std::max(std::abs(cell.first - centre.first), std::abs(cell.second - centre.second));
    };

    // Squares the camera left: disabled, then removed two squares further on.
    for (auto it = m_colliderCells.begin(); it != m_colliderCells.end();)
    {
        const int away = distance(it->first);
        if (away > radius + 2)
        {
            for (const auto id : it->second.objects)
                if (auto* object = scene->FindObjectById(id)) scene->RemoveObject(object);
            it = m_colliderCells.erase(it);
            continue;
        }
        if (away > radius && it->second.enabled)
        {
            for (const auto id : it->second.objects)
                if (auto* object = scene->FindObjectById(id)) object->enabled = false;
            it->second.enabled = false;
        }
        ++it;
    }

    // Squares around the camera: enabled, made on first entry.
    for (int dz = -radius; dz <= radius; ++dz)
        for (int dx = -radius; dx <= radius; ++dx)
        {
            const std::pair<int,int> key{centre.first + dx, centre.second + dz};
            const auto indexed = m_colliderIndex.find(key);
            if (indexed == m_colliderIndex.end()) continue;
            auto& cell = m_colliderCells[key];
            if (cell.enabled) continue;
            if (cell.objects.empty())
            {
                // One object per collider and placement (the fallback, and every collider
                // with compoundColliders off).
                const auto makeObject = [&](const ColliderTemplate& entry, const glm::mat4& matrix)
                {
                    auto* object = scene->AddObject("Prefab collider");
                    object->runtimeOnly = true;
                    object->layer = Owner->layer;
                    object->enabled = false;
                    if (!scene->SetParentLocal(object, Owner))
                    {
                        scene->RemoveObject(object);
                        return;
                    }
                    object->transform.position = glm::vec3(matrix[3]);
                    glm::mat3 rotation(matrix);
                    glm::vec3 axisScale(1.f);
                    for (int axis = 0; axis < 3; ++axis)
                    {
                        axisScale[axis] = std::max(glm::length(rotation[axis]), 1.e-6f);
                        rotation[axis] /= axisScale[axis];
                    }
                    object->transform.rotation = glm::eulerAngles(glm::quat_cast(rotation));
                    object->transform.scale = axisScale;
                    object->AddComponent<PrimitiveObjectCollider>()->Deserialize(entry.collider);
                    auto* body = object->AddComponent<RigidBody>();
                    if (entry.body.IsObject()) body->Deserialize(entry.body);
                    else body->bodyType = "Static";
                    cell.objects.push_back(scene->GetObjectId(object));
                };
                // Compounds: boxes in the layer's frame; a body on an object at the layer's
                // origin scales them by the layer's world scale, which must be uniform.
                const glm::vec3 layerScale = RigidBody::BodyScale(*Owner);
                const bool uniform = layerScale.x > 0.f &&
                    std::abs(layerScale.x - layerScale.y) <= 1e-4f * layerScale.x &&
                    std::abs(layerScale.x - layerScale.z) <= 1e-4f * layerScale.x;
                const bool compound = compoundColliders && compoundEnabled && uniform;
                struct Group { const JsonValue* body = nullptr; std::vector<RigidBody::PreparedBox> boxes; std::vector<uint32_t> placements; };
                std::map<std::string, Group> groups;
                for (const uint32_t index : indexed->second)
                {
                    const auto& placement = placements[index];
                    const auto templates = m_colliderTemplates.find(placement.asset);
                    if (templates == m_colliderTemplates.end()) continue;
                    const glm::mat4 placementMatrix = PlacementTransform(placement);
                    for (const auto& entry : templates->second)
                    {
                        const glm::mat4 matrix = placementMatrix * entry.local;
                        RigidBody::PreparedBox box;
                        if (compound && entry.box && PlacedColliderBox(matrix, entry.boxCenter, entry.boxSize, box))
                        {
                            auto& group = groups[entry.bodyKey];
                            group.body = &entry.body;
                            group.boxes.push_back(box);
                            group.placements.push_back(index);
                            continue;
                        }
                        makeObject(entry, matrix);
                    }
                }
                for (auto& [key, group] : groups)
                {
                    auto shape = RigidBody::PrepareBoxesAndTriangles(group.boxes, {}, {}, layerScale);
                    if (!shape) continue;
                    auto* object = scene->AddObject("Prefab colliders (compound)");
                    object->runtimeOnly = true;
                    object->isStatic = true;
                    object->layer = Owner->layer;
                    object->enabled = false;
                    if (!scene->SetParentLocal(object, Owner))
                    {
                        scene->RemoveObject(object);
                        continue;
                    }
                    object->transform.position = glm::vec3(0.f);
                    object->transform.rotation = glm::vec3(0.f);
                    object->transform.scale = glm::vec3(1.f);
                    auto* collider = object->AddComponent<MeshObjectCollider>();
                    collider->convex = false;
                    collider->SetPreparedTriangleShape(std::move(shape), nullptr, 0, layerScale);
                    auto* body = object->AddComponent<RigidBody>();
                    if (group.body && group.body->IsObject()) body->Deserialize(*group.body);
                    body->bodyType = "Static";
                    const uint64_t id = scene->GetObjectId(object);
                    cell.objects.push_back(id);
                    cell.boxes += group.boxes.size();
                    cell.compounds.push_back({id, std::move(group.placements)});
                }
            }
            for (const auto id : cell.objects)
                if (auto* object = scene->FindObjectById(id)) object->enabled = true;
            cell.enabled = true;
        }
}
}
