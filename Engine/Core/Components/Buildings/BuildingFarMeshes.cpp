#include "Core/Components/Buildings/BuildingFarMeshes.h"

#include "Core/Components/Buildings/BuildingArchive.h"
#include "Core/Components/Buildings/BuildingAssembly.h"
#include "Core/Components/Buildings/BuildingFarMeshArchiveBake.h"
#include "Core/Components/Buildings/BuildingStandIn.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Rendering/Lod/DetailBudget.h"
#include "Core/Components/Terrain/Terrain.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/Json.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cmath>
#include <filesystem>
#include <glm/gtc/matrix_transform.hpp>
#include <limits>
#include <string>
#include <thread>

namespace Engine::Components
{
namespace
{
uint64_t MixKey(uint64_t hash, uint64_t value)
{
    return hash ^ (value + 0x9e3779b97f4a7c15ull + (hash << 6) + (hash >> 2));
}

// A world box from a box in a frame.
void TransformBox(const glm::mat4& matrix, const glm::vec3& low, const glm::vec3& high, glm::vec3& outLow, glm::vec3& outHigh)
{
    outLow = glm::vec3(std::numeric_limits<float>::max());
    outHigh = -outLow;
    for (int corner = 0; corner < 8; ++corner)
    {
        const glm::vec3 p(corner & 1 ? high.x : low.x, corner & 2 ? high.y : low.y, corner & 4 ? high.z : low.z);
        const glm::vec3 w(matrix * glm::vec4(p, 1.f));
        outLow = glm::min(outLow, w);
        outHigh = glm::max(outHigh, w);
    }
}

float BoxDistance(const glm::vec3& point, const glm::vec3& low, const glm::vec3& high)
{
    return glm::length(glm::max(glm::max(low - point, point - high), glm::vec3(0.f)));
}

// Appends a far level's vertices (building frame) moved into the target frame.
void Append(Engine::Model::TerrainMeshData& out, const std::vector<Mesh::Vertex>& vertices,
    const std::vector<uint32_t>& indices, const glm::mat4& matrix)
{
    const glm::mat3 normalMatrix = glm::mat3(matrix);   // rotation (and uniform scale) only
    const uint32_t base = uint32_t(out.vertices.size());
    out.vertices.reserve(out.vertices.size() + vertices.size());
    for (const auto& vertex : vertices)
    {
        Engine::Model::TerrainVertex v{};
        const glm::vec3 p(matrix * glm::vec4(vertex.pos[0], vertex.pos[1], vertex.pos[2], 1.f));
        glm::vec3 n = normalMatrix * glm::vec3(vertex.normal[0], vertex.normal[1], vertex.normal[2]);
        if (glm::length(n) > 0.f) n = glm::normalize(n);
        for (int k = 0; k < 3; ++k) { v.pos[k] = p[k]; v.normal[k] = n[k]; }
        v.uv[0] = vertex.uv[0];
        v.uv[1] = std::max(0.f, vertex.uv[1]);   // a negative v is the terrain geomorph's
        for (int k = 0; k < 4; ++k) v.color[k] = vertex.color[k];
        out.vertices.push_back(v);
    }
    out.indices.reserve(out.indices.size() + indices.size());
    for (const uint32_t index : indices) out.indices.push_back(base + index);
}

// Appends merged far geometry moved by offset (a cell's shells into its block's frame).
void AppendMoved(Engine::Model::TerrainMeshData& out, const Engine::Model::TerrainMeshData& in, const glm::vec3& offset)
{
    const uint32_t base = uint32_t(out.vertices.size());
    out.vertices.reserve(out.vertices.size() + in.vertices.size());
    for (auto vertex : in.vertices)
    {
        for (int k = 0; k < 3; ++k) vertex.pos[k] += offset[k];
        out.vertices.push_back(vertex);
    }
    out.indices.reserve(out.indices.size() + in.indices.size());
    for (const uint32_t index : in.indices) out.indices.push_back(base + index);
}

// A merged far mesh's GPU buffers, made on the merge's worker: a cell's mesh is up to a million
// vertices, and making its buffers on the scene thread took 6 ms on average and up to 43 ms
// (2026-12-08). Empty where the backend cannot make buffers off the scene thread.
using IGraphicsBuffer = Engine::Graphics::IGraphicsBuffer;
using IGraphicsBufferFactory = Engine::Graphics::IGraphicsBufferFactory;
struct FarBuffers { std::shared_ptr<IGraphicsBuffer> vertices, indices; };
// ENGINE_FAR_BUILDINGS_WORKER_BUFFERS=0: made on the scene thread (A/B).
IGraphicsBufferFactory* WorkerBufferFactory(Engine::Scene::Scene& scene)
{
    static const bool on = [] { const char* v = std::getenv("ENGINE_FAR_BUILDINGS_WORKER_BUFFERS"); return !(v && v[0] == '0'); }();
    auto* provider = scene.GetGraphicsProvider();
    auto* factory = provider ? provider->GetBufferFactory() : nullptr;
    return on && factory && factory->SupportsWorkerThreadStaticVertexBufferCreation() ? factory : nullptr;
}
FarBuffers MakeFarBuffers(IGraphicsBufferFactory* factory, const Mesh::PreparedTerrainGeometry& data)
{
    FarBuffers buffers;
    const auto& vertices = data.geometry.vertices;
    const auto& indices = data.geometry.indices;
    if (!factory || vertices.empty() || indices.empty()) return buffers;
    try
    {
        buffers.vertices = factory->CreateStaticVertexBuffer(vertices.size() * sizeof(vertices[0]), vertices.data());
        buffers.indices = factory->CreateStaticIndexBuffer(indices.size() * sizeof(uint32_t), indices.data());
    }
    catch (const std::exception&) { buffers = {}; }   // made on the scene thread instead
    if (!buffers.vertices || !buffers.indices) buffers = {};
    return buffers;
}

// SceneRenderMode::Buildings category of a far level (Mesh::debugCategory): level 0 2, level 1 6,
// the distant cells' last level 7, the facade shell 8.
// The facade shell's level index: after Settings()'s three regular levels.
constexpr int ShellLevel = 3;

uint8_t FarCategory(int level, bool distant, bool shell) { return shell ? 8 : distant ? 7 : level >= 1 ? 6 : 2; }

// A cache directory on disk. One that does not exist yet (a fresh checkout: the cache is not in
// git) gives Mesh::ResolveFilePath nothing to find, and came back as written, relative to the
// working directory: the start bake of "Assets/.../FarBuildings" then filled a second Assets/
// tree at the repository root, which later runs read in place of the scene's (2026-12-11). Its
// nearest existing ancestor is resolved instead (Assets/... to the checkout's assets, as
// BuildingFarMeshBake does) and the rest appended.
std::string ResolveCacheDirectory(const std::string& path)
{
    std::error_code error;
    const std::string resolved = Mesh::ResolveFilePath(path);
    if (std::filesystem::exists(resolved, error)) return resolved;
    std::filesystem::path parent = std::filesystem::path(path).lexically_normal(), tail;
    while (parent.has_parent_path() && parent.parent_path() != parent)
    {
        tail = tail.empty() ? parent.filename() : parent.filename() / tail;
        parent = parent.parent_path();
        const std::string ancestor = Mesh::ResolveFilePath(parent.generic_string());
        if (std::filesystem::exists(ancestor, error))
            return (std::filesystem::path(ancestor) / tail).lexically_normal().generic_string();
    }
    return resolved;
}

// A runtime far mesh object under parent: one material's merged geometry. Its id, or 0.
uint64_t AddFarObject(Engine::Scene::Scene& scene, Engine::Core::Object& parent, Mesh::PreparedTerrainGeometry& data,
    FarBuffers buffers, const std::string& materialPath, const std::string& name, bool castShadows,
    uint8_t category, const glm::dvec3& position = glm::dvec3(0.0), bool opaqueMasks = false)
{
    if (data.geometry.indices.empty()) return 0;
    auto* object = scene.AddObject(name);
    if (!object) return 0;
    object->runtimeOnly = true;
    object->layer = parent.layer;
    scene.SetParentLocal(object, &parent);
    object->transform.position = position;   // before its mesh: bounds and draw data start where it draws
    const uint64_t id = scene.GetObjectId(object);
    auto* mesh = object->AddComponent<Mesh>();
    mesh->useBoundsForShadowCulling = true;
    mesh->debugCategory = category;   // SceneRenderMode::Buildings: far mesh, by level
    // Device-local buffers (drawn for a long time). Installed geometry gets no GPU buffers of
    // its own: the worker's (MakeFarBuffers) go in, or they are made here, as the distant
    // terrain's nodes make theirs. Without them no far mesh ever drew (draws without a vertex
    // buffer are skipped), only the glass did.
    auto* provider = scene.GetGraphicsProvider();
    auto* factory = provider ? provider->GetBufferFactory() : nullptr;
    const bool own = factory && buffers.vertices && buffers.indices;
    if (!mesh->SetTerrainGeometry(std::move(data), true, own)) return id;
    if (own) mesh->InstallOwnTerrainBuffers(std::move(buffers.vertices), std::move(buffers.indices), factory);
    if (factory && mesh->GetGpuBufferMemoryBytes() == 0) mesh->CreateBuffer(factory);
    auto* materialComponent = object->AddComponent<Material>();
    if (materialComponent->LoadFromFile(materialPath))
    {
        materialComponent->castsShadows = materialComponent->castsShadows && castShadows;
        // Shells' window cards (BuildingFarMeshes::shellCardsOpaque): alpha-tested windows a
        // pixel wide or less flickered on a still camera (the jitter flips each pixel between
        // wall and hole); opaque, their glass texels draw as dark windows, filtered by the mips.
        if (opaqueMasks && materialComponent->GetAlphaMode() == MaterialAlphaMode::Mask) materialComponent->alphaMode = "Opaque";
        materialComponent->OnAfterDeserialize(provider);
    }
    if (!mesh->IsReady()) mesh->OnAfterDeserialize(provider);
    return id;
}
}

// The TerrainManager whose building archive the distant cells come from (by its object, or the first with one).
TerrainManager* BuildingFarMeshes::FindDistantManager(Engine::Scene::Scene& scene, uint64_t objectId)
{
    for (auto* candidate : scene.GetComponents<TerrainManager>())
        if (candidate && candidate->Owner && !candidate->buildingArchive.empty() &&
            (objectId ? scene.GetObjectId(candidate->Owner) == objectId : candidate->Owner->IsEnabledInHierarchy()))
            return candidate;
    return nullptr;
}

BuildingFarMeshes::BuildingFarMeshes()
{
    SetTypeName(COMPONENT_TYPE_NAME(BuildingFarMeshes));
    singlecomponent = true;
    RegisterField("enabled", enabled, "Far buildings");
    RegisterFieldTooltip("enabled", "Distant assembled buildings draw as their far meshes (merged, simplified "
        "shells; floors behind clear glass in the nearer levels, no furniture) instead of their parts.");
    RegisterField("nearDistance", nearDistance, "Far buildings");
    RegisterFieldTooltip("nearDistance", "Buildings nearer the game camera than this (m) draw their own parts, "
        "interiors, doors and colliders; farther ones their far mesh.");
    RegisterField("levelDistance", levelDistance, "Far buildings");
    RegisterFieldTooltip("levelDistance", "Cells farther than this (m) draw the coarser far level.");
    RegisterField("level0Sample", level0Sample, "Far buildings");
    RegisterFieldTooltip("level0Sample", "Level 0 merges each part's distance level as drawn at this distance (m).");
    RegisterField("level0Cluster", level0Cluster, "Far buildings");
    RegisterFieldTooltip("level0Cluster", "Level 0's simplification cell (m): detail smaller than this merges.");
    RegisterField("level1Sample", level1Sample, "Far buildings");
    RegisterField("level1Cluster", level1Cluster, "Far buildings");
    RegisterField("level2Sample", level2Sample, "Far buildings");
    RegisterField("level2Cluster", level2Cluster, "Far buildings");
    RegisterFieldTooltip("level2Cluster", "The coarsest level's simplification cell (m): what cells beyond the loaded "
        "ones draw (distantDistance).");
    RegisterField("glassColour", glassColour, "Far buildings");
    RegisterFieldTooltip("glassColour", "Window glass in the far levels without floors (linear colour): there glass is "
        "merged opaque. Changing it (or a level) rebakes the far meshes.");
    RegisterField("floorLevels", floorLevels, "Far buildings");
    RegisterFieldTooltip("floorLevels", "Far levels that show the floor slabs of a building with an interior through its clear "
        "glass (furniture stays out): 2 = levels 0 and 1, 0 = none (all glass opaque). Changing it rebakes the far "
        "meshes.");
    RegisterField("mergeVertexLimit", mergeVertexLimit, "Far buildings");
    RegisterFieldTooltip("mergeVertexLimit", "Most vertices in one merged far mesh object; a cell holding more splits "
        "into several.");
    RegisterField("shadowLevels", shadowLevels, "Far buildings");
    RegisterFieldTooltip("shadowLevels", "Far levels that cast sun shadows: 1 = level 0 only (the cells nearest the "
        "camera), 0 = none. Cells beyond the loaded ones never cast.");
    RegisterField("material", material, "Far buildings");
    RegisterFieldTooltip("material", "The far meshes' material (vertex colours); glass keeps its own.");
    RegisterField("cacheDirectory", cacheDirectory, "Far buildings");
    RegisterFieldTooltip("cacheDirectory", "Where baked far meshes are kept (one file per cell's buildings; an Assets/ "
        "path for meshes baked with the scene by BuildingFarMeshBake). Cells missing there bake on first sight.");
    RegisterField("bakeJobs", bakeJobs, "Far buildings");
    RegisterField("rebuildOnStart", rebuildOnStart, "Far buildings");
    RegisterFieldTooltip("rebuildOnStart", "When the scene starts, before its first frame: if the building archive or "
        "these settings changed since cacheDirectory was baked (its bake.stamp), bake every cell missing there and "
        "delete the files no cell names. A fresh checkout (the cache is not in git) bakes it all on its first start.");
    RegisterField("rebuildJobs", rebuildJobs, "Far buildings");
    RegisterFieldTooltip("rebuildJobs", "Worker threads for the start bake (0: every core but two).");
    RegisterField("switchesPerFrame", switchesPerFrame, "Far buildings");
    RegisterField("distantDistance", distantDistance, "Far buildings");
    RegisterFieldTooltip("distantDistance", "Building cells not loaded within this distance (m) draw their baked far "
        "meshes (coarsest level) instead of the stand-in boxes; 0 keeps the boxes. Cells without a baked file keep "
        "their boxes.");
    RegisterField("standInMode", standInMode, "Far buildings");
    RegisterFieldTooltip("standInMode", "Building review: what every loaded building draws while running, whatever "
        "its distance. -1 Auto (by distance, or a cell's own Building Stand-in), 0 its parts, 1-3 far level 0-2, "
        "4 the facade shell (when shellLevel bakes it).");
    RegisterField("shellLevel", shellLevel, "Far buildings");
    RegisterFieldTooltip("shellLevel", "Building impostors: bake the facade shell (the kit's far cards where the "
        "modules are, the outline's walls exact, a dark volume behind the windows; curtain walls keep their glass "
        "and floors) and draw it past shellDistance, out to shellMaxDistance in place of the stand-in boxes. Kept "
        "in files of its own beside the levels' (BuildingFarMeshBake --shell bakes them ahead).");
    RegisterField("shellDistance", shellDistance, "Far buildings");
    RegisterFieldTooltip("shellDistance", "Buildings farther than this (m) draw their facade shell (with shellLevel): "
        "loaded cells instead of their far level, cells not loaded instead of level 2.");
    RegisterField("shellMaxDistance", shellMaxDistance, "Far buildings");
    RegisterFieldTooltip("shellMaxDistance", "Building cells not loaded draw their facade shell out to this distance "
        "(m); beyond it their stand-in boxes (with shellLevel; distantDistance still bounds level 2).");
    RegisterField("shellBlockCells", shellBlockCells, "Far buildings");
    RegisterFieldTooltip("shellBlockCells", "Cells not loaded that draw their shells merge into blocks of this many "
        "cells a side: one mesh per material for the block instead of per cell (out to shellMaxDistance that is "
        "most of the city). Larger: fewer draws, more merged at once when a cell changes. 1: a block per cell.");
    RegisterField("shellCardsOpaque", shellCardsOpaque, "Far buildings");
    RegisterFieldTooltip("shellCardsOpaque", "The shells' window cards draw opaque (their glass as dark windows) "
        "instead of alpha-tested: windows a pixel wide or less flickered even on a still camera.");
    RegisterField("shellPartsSample", shellPartsSample, "Far buildings");
    RegisterFieldTooltip("shellPartsSample", "The shell's corners, crown, roof and props show the level they draw "
        "at this distance (m).");
    RegisterField("shellCluster", shellCluster, "Far buildings");
    RegisterFieldTooltip("shellCluster", "Simplification cell (m) of the shell's corners, crown, roof and props "
        "(its walls and cards are exact).");
    RegisterField("shellBackingInset", shellBackingInset, "Far buildings");
    RegisterFieldTooltip("shellBackingInset", "How far inside the walls the dark volume behind the shell's window "
        "holes stands (m).");
}

bool BuildingFarMeshes::ShellsOn() const
{
    // A/B override: ENGINE_BUILDING_SHELLS=0 or 1 sets shellLevel for a run.
    static const int env = [] { const char* v = std::getenv("ENGINE_BUILDING_SHELLS"); return v && *v ? (v[0] != '0') : -1; }();
    return env >= 0 ? env == 1 : shellLevel;
}

bool BuildingFarMeshes::CardsOpaque() const
{
    // A/B override: ENGINE_BUILDING_SHELL_CARDS_OPAQUE=0 or 1 sets shellCardsOpaque for a run.
    static const int env = [] { const char* v = std::getenv("ENGINE_BUILDING_SHELL_CARDS_OPAQUE"); return v && *v ? (v[0] != '0') : -1; }();
    return env >= 0 ? env == 1 : shellCardsOpaque;
}

BuildingFarMeshSettings BuildingFarMeshes::Settings() const
{
    BuildingFarMeshSettings settings;
    settings.levels = {{level0Sample, level0Cluster}, {level1Sample, level1Cluster}, {level2Sample, level2Cluster}};
    settings.glassColour = glassColour;
    settings.floorLevels = floorLevels;
    settings.shell.enabled = ShellsOn();
    settings.shell.partsSample = shellPartsSample;
    settings.shell.cluster = shellCluster;
    settings.shell.backingInset = shellBackingInset;
    return settings;
}

const std::string& BuildingFarMeshes::CacheDirectory()
{
    if (m_cachePath.empty() || m_cachePathOf != cacheDirectory)
    {
        m_cachePathOf = cacheDirectory;
        m_cachePath = ResolveCacheDirectory(cacheDirectory);
    }
    return m_cachePath;
}

void BuildingFarMeshes::Start()
{
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    if (!scene || !enabled) return;
    static const bool off = [] { const char* v = std::getenv("ENGINE_FAR_BUILDINGS"); return v && v[0] == '0'; }();
    if (off) return;
    RebuildCache(*scene);
}

// The cache's stamp: what it was last baked from (the archive file as it stood, the settings). A
// changed archive (the city rebuilt, cells saved) or setting no longer matches, and the start bakes.
// ENGINE_FAR_BUILDINGS_REBUILD=0 skips the check for a run, =force bakes every cell again.
void BuildingFarMeshes::RebuildCache(Engine::Scene::Scene& scene)
{
    const char* env = std::getenv("ENGINE_FAR_BUILDINGS_REBUILD");
    const bool force = env && std::string(env) == "force";
    if (env && env[0] == '0') return;
    if (!rebuildOnStart && !force) return;
    auto* manager = FindDistantManager(scene, 0);
    const auto archive = manager ? manager->GetBuildingArchive() : nullptr;
    if (!archive) return;
    const std::string archivePath = Mesh::ResolveFilePath(manager->buildingArchive);
    const std::string directory = CacheDirectory();
    std::error_code error;
    const auto size = std::filesystem::file_size(archivePath, error);
    const auto written = std::filesystem::last_write_time(archivePath, error).time_since_epoch().count();
    const auto settings = Settings();
    const bool shells = ShellsOn();
    char text[512];
    std::snprintf(text, sizeof(text), "archive %s %llu %lld\nlevels", archivePath.c_str(),
        static_cast<unsigned long long>(size), static_cast<long long>(written));
    std::string stamp = text;
    for (const auto& level : settings.levels)
    {
        std::snprintf(text, sizeof(text), " %g/%g", level.sampleDistance, level.cluster);
        stamp += text;
    }
    std::snprintf(text, sizeof(text), "\nglass %g %g %g floors %d\nshell %d %g %g %g\n", settings.glassColour.x,
        settings.glassColour.y, settings.glassColour.z, settings.floorLevels, shells ? 1 : 0, settings.shell.partsSample,
        settings.shell.cluster, settings.shell.backingInset);
    stamp += text;
    const auto stampPath = std::filesystem::path(directory) / "bake.stamp";
    std::string previous;
    if (std::FILE* file = std::fopen(stampPath.string().c_str(), "rb"))
    {
        char buffer[1024];
        for (size_t n; (n = std::fread(buffer, 1, sizeof(buffer), file)) > 0;) previous.append(buffer, n);
        std::fclose(file);
    }
    if (!force && previous == stamp) return;
    std::printf("[FarBuildings] %s: baking the far meshes into %s before the first frame\n",
        previous.empty() ? "no baked cache" : force ? "rebuild forced" : "building archive or settings changed",
        directory.c_str());
    std::fflush(stdout);
    BuildingFarMeshArchiveBakeOptions options;
    options.cache = directory;
    const unsigned cores = std::thread::hardware_concurrency();
    options.jobs = rebuildJobs > 0 ? unsigned(rebuildJobs) : std::max(1u, cores > 2 ? cores - 2 : 1u);
    options.force = force;
    options.shell = shells;
    options.checkContents = false;   // a cell's file name is the hash of its buildings' keys
    options.pruneStale = true;
    options.progress = [](size_t finished, size_t total, size_t baked, size_t skipped) {
        std::printf("[FarBuildings] %zu/%zu cells (%zu baked, %zu already there)\n", finished, total, baked, skipped);
        std::fflush(stdout);
    };
    const auto result = BakeBuildingFarMeshArchive(*archive, settings, options);
    std::printf("[FarBuildings] baked %zu cells (%zu buildings, %.1f MB), %zu already there, %zu failed, %zu stale files "
        "deleted, %.0f s\n", result.baked, result.buildings, double(result.bytes) / 1048576.0, result.skipped,
        result.failed, result.failed ? size_t(0) : result.staleFiles, result.seconds);
    if (result.failed) return;   // no stamp: the next start tries again
    if (std::FILE* file = std::fopen(stampPath.string().c_str(), "wb"))
    {
        std::fwrite(stamp.data(), 1, stamp.size(), file);
        std::fclose(file);
    }
}

void BuildingFarMeshes::Disabled()
{
    ReleaseAll();
}

void BuildingFarMeshes::OnDestroy()
{
    ReleaseAll();
}

void BuildingFarMeshes::ReleaseAll()
{
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    m_index.clear(); m_byCell.clear();
    m_indexRevision = 0; m_byCellValid = false;
    for (auto& [id, cell] : m_cells)
    {
        if (scene)
        {
            RemoveObjects(*scene, cell);
            for (const auto& building : cell.buildings)
                if (auto* object = scene->FindObjectById(building.object))
                    if (auto* assembly = object->GetComponent<BuildingAssembly>()) assembly->SetFarDrawn(false);
        }
        if (cell.job.valid()) cell.job.wait();
        if (cell.merging.valid()) cell.merging.wait();
    }
    m_cells.clear();
    auto* manager = scene ? FindDistantManager(*scene, m_distantManager) : nullptr;
    for (auto& [cell, distant] : m_distant)
    {
        if (scene) for (const uint64_t id : distant.objects)
            if (auto* object = scene->FindObjectById(id)) scene->RemoveObject(object);
        if (manager) manager->SetFarStandInsCovered(cell, false);
        if (distant.job.valid()) distant.job.wait();
    }
    m_distant.clear();
    for (auto& [key, block] : m_blocks)
    {
        if (scene) for (const uint64_t id : block.objects)
            if (auto* object = scene->FindObjectById(id)) scene->RemoveObject(object);
        if (block.job.valid()) block.job.wait();
    }
    m_blocks.clear();
    m_distantManager = 0;
    if (scene && m_distantRoot)
        if (auto* root = scene->FindObjectById(m_distantRoot)) scene->RemoveObject(root);
    m_distantRoot = 0;
    for (auto& job : m_retiringJobs) if (job.valid()) job.wait();
    for (auto& merge : m_retiringMerges) if (merge.valid()) merge.wait();
    m_retiringJobs.clear();
    m_retiringMerges.clear();
}

void BuildingFarMeshes::RetireFinishedJobs()
{
    const auto ready = [](auto& future) {
        return !future.valid() || future.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    };
    m_retiringJobs.erase(std::remove_if(m_retiringJobs.begin(), m_retiringJobs.end(), ready), m_retiringJobs.end());
    m_retiringMerges.erase(std::remove_if(m_retiringMerges.begin(), m_retiringMerges.end(), ready), m_retiringMerges.end());
}

void BuildingFarMeshes::Update(Engine::Scene::Scene& scene)
{
    if (!scene.HasStarted()) return;   // the editor draws every building's parts
    // A/B override: ENGINE_FAR_BUILDINGS=0 leaves every building on its parts for a run.
    static const bool off = [] { const char* v = std::getenv("ENGINE_FAR_BUILDINGS"); return v && v[0] == '0'; }();
    if (off) return;
    for (auto* component : scene.GetComponents<BuildingFarMeshes>())
        if (component && component->Owner && component->Owner->IsEnabledInHierarchy() && component->enabled)
        {
            component->Run(scene);
            return;   // one per scene
        }
}

void BuildingFarMeshes::RemoveObjects(Engine::Scene::Scene& scene, Cell& cell)
{
    for (const uint64_t id : cell.objects)
        if (auto* object = scene.FindObjectById(id)) scene.RemoveObject(object);
    cell.objects.clear();
    cell.shownFar.clear();
    cell.shown = 0;
    cell.level = -1;
    cell.merged = false;
}

// A cell's far meshes as merged on a worker: the whole cell in one group, or
// each far building in its own while some draw their parts.
struct BuildingFarMeshes::Merge
{
    struct Group
    {
        std::string name;
        Engine::Model::TerrainMeshData opaque;
        std::map<std::string, Engine::Model::TerrainMeshData> surfaces;
        // The above with winding and bounds done on the worker (ShowMerge
        // spent ~2 % of the simulation thread on them, 2026-12-05).
        Mesh::PreparedTerrainGeometry preparedOpaque;
        std::map<std::string, Mesh::PreparedTerrainGeometry> preparedSurfaces;
        // Their GPU buffers, made on the worker too (MakeFarBuffers; empty: on the scene thread).
        FarBuffers opaqueBuffers;
        std::map<std::string, FarBuffers> surfaceBuffers;
    };
    std::vector<Group> groups;
    std::vector<bool> shownFar;
    int level = -1;
    bool merged = false;
    bool shell = false;   // distant cells: the facade shells (else level 2)
    uint64_t signature = 0;
};

// Merging is the costly part (every vertex of the cell's far meshes moved into
// the cell's frame; ~3 ms a frame of the simulation thread on the Midtown loop,
// 2026-12-05), so it runs on a worker and only the objects are made here.
void BuildingFarMeshes::StartMerge(Engine::Scene::Scene& scene, Cell& cell, std::vector<bool> shownFar, int level,
    uint64_t signature)
{
    // Building frame -> cell frame, read here (the scene is not thread-safe).
    std::vector<std::pair<bool, glm::mat4>> locals(cell.buildings.size(), {false, glm::mat4(1.f)});
    for (size_t i = 0; i < cell.buildings.size(); ++i)
        if (auto* object = scene.FindObjectById(cell.buildings[i].object))
            locals[i] = {true, object->transform.GetLocalMatrix()};
    const size_t limit = size_t(std::max(10000, mergeVertexLimit));
    auto* factory = WorkerBufferFactory(scene);
    cell.merging = std::async(std::launch::async,
        [data = cell.data, locals = std::move(locals), shownFar = std::move(shownFar), level, signature, limit, factory]() {
            auto merge = std::make_shared<Merge>();
            merge->shownFar = shownFar;
            merge->level = level;
            merge->signature = signature;
            merge->merged = std::all_of(shownFar.begin(), shownFar.end(), [](bool isFar) { return isFar; });
            const auto addBuilding = [&](Merge::Group& group, size_t index) {
                const auto& mesh = data->buildings[index];
                if (mesh.levels.empty() || !locals[index].first) return;
                const auto& farLevel = mesh.levels[size_t(std::clamp(level, 0, int(mesh.levels.size()) - 1))];
                Append(group.opaque, farLevel.vertices, farLevel.indices, locals[index].second);
                for (const auto& surface : farLevel.surfaces)
                    Append(group.surfaces[surface.material], surface.vertices, surface.indices, locals[index].second);
            };
            if (merge->merged)
            {
                merge->groups.emplace_back().name = "Far buildings";
                for (size_t i = 0; i < shownFar.size(); ++i)
                {
                    if (merge->groups.back().opaque.vertices.size() >= limit) merge->groups.emplace_back().name = "Far buildings";
                    addBuilding(merge->groups.back(), i);
                }
            }
            else
                for (size_t i = 0; i < shownFar.size(); ++i)
                    if (shownFar[i])
                    {
                        merge->groups.emplace_back().name = "Far building";
                        addBuilding(merge->groups.back(), i);
                    }
            for (auto& group : merge->groups)
            {
                group.preparedOpaque = Mesh::PrepareTerrainGeometry(std::move(group.opaque));
                group.opaqueBuffers = MakeFarBuffers(factory, group.preparedOpaque);
                for (auto& [surfaceMaterial, data] : group.surfaces)
                {
                    auto& prepared = group.preparedSurfaces[surfaceMaterial] = Mesh::PrepareTerrainGeometry(std::move(data));
                    group.surfaceBuffers[surfaceMaterial] = MakeFarBuffers(factory, prepared);
                }
                group.surfaces.clear();
            }
            return merge;
        });
}

void BuildingFarMeshes::ShowMerge(Engine::Scene::Scene& scene, Cell& cell, Merge& merge)
{
    RemoveObjects(scene, cell);
    auto* cellObject = scene.FindObjectById(cell.object);
    if (!cellObject) return;
    const bool shell = merge.level >= ShellLevel;
    const auto add = [&](Mesh::PreparedTerrainGeometry& data, FarBuffers& buffers, const std::string& materialPath,
                         const std::string& name) {
        if (const uint64_t id = AddFarObject(scene, *cellObject, data, std::move(buffers), materialPath, name,
                merge.level < shadowLevels, FarCategory(merge.level, false, shell), glm::dvec3(0.0), shell && CardsOpaque()))
            cell.objects.push_back(id);
    };
    for (auto& group : merge.groups)
    {
        add(group.preparedOpaque, group.opaqueBuffers, material, group.name);
        for (auto& [surfaceMaterial, data] : group.preparedSurfaces)
            add(data, group.surfaceBuffers[surfaceMaterial], surfaceMaterial, group.name + " glass");
    }
    cell.level = merge.level;
    cell.merged = merge.merged;
    cell.shown = merge.signature;
    cell.shownFar = merge.shownFar;
}

void BuildingFarMeshes::Run(Engine::Scene::Scene& scene)
{
    auto* camera = scene.FindGameCamera();
    if (!camera || !camera->Owner) return;
    const glm::vec3 eye(camera->GetWorldPose().eye);
    const auto settings = Settings();
    // The scene's buildings by their cell (parent) object.
    const uint64_t revision = scene.GetComponentRevision<BuildingAssembly>();
    const bool indexChanged = revision != m_indexRevision;
    if (indexChanged)
    {
        m_index.clear();
        for (auto* building : scene.GetComponents<BuildingAssembly>())
            if (building && building->Owner && building->Owner->Parent)
                m_index.push_back({building->Owner, scene.GetObjectId(building->Owner->Parent),
                    scene.GetObjectId(building->Owner)});
        m_indexRevision = revision;
    }
    uint64_t enabled = 1469598103934665603ull;
    for (size_t i = 0; i < m_index.size(); ++i)
        if (m_index[i].owner->IsEnabledInHierarchy()) enabled = MixKey(enabled, i);
    if (indexChanged || !m_byCellValid || enabled != m_byCellEnabled)
    {
        m_byCell.clear();
        for (const auto& building : m_index)
            if (building.owner->IsEnabledInHierarchy()) m_byCell[building.cell].push_back(building.id);
        m_byCellEnabled = enabled;
        m_byCellValid = true;
    }
    const auto& byCell = m_byCell;
    // Cells gone (unloaded) or changed.
    for (auto it = m_cells.begin(); it != m_cells.end();)
    {
        const auto found = byCell.find(it->first);
        const bool same = found != byCell.end() && found->second == it->second.members;
        if (same) { ++it; continue; }
        RemoveObjects(scene, it->second);
        for (const auto& building : it->second.buildings)
            if (auto* object = scene.FindObjectById(building.object))
                if (auto* assembly = object->GetComponent<BuildingAssembly>()) assembly->SetFarDrawn(false);
        if (it->second.job.valid()) m_retiringJobs.push_back(std::move(it->second.job));
        if (it->second.merging.valid()) m_retiringMerges.push_back(std::move(it->second.merging));
        it = m_cells.erase(it);
    }
    RetireFinishedJobs();
    size_t running = 0;
    for (const auto& [id, cell] : m_cells) running += cell.job.valid();
    m_statistics = {};
    for (const auto& [cellId, buildingIds] : byCell)
    {
        auto [it, added] = m_cells.try_emplace(cellId);
        Cell& cell = it->second;
        if (added)
        {
            cell.object = cellId;
            cell.members = buildingIds;
            std::vector<uint64_t> keys;
            for (const uint64_t id : buildingIds)
            {
                Building building;
                building.object = id;
                if (auto* object = scene.FindObjectById(id))
                    if (auto* assembly = object->GetComponent<BuildingAssembly>())
                        building.key = BuildingFarMeshKey(*assembly, settings);
                keys.push_back(building.key);
                cell.buildings.push_back(building);
            }
            // Stored by key (BuildingFarMeshCellKey), as an offline bake (BuildingFarMeshBake) names it.
            std::stable_sort(cell.buildings.begin(), cell.buildings.end(),
                [](const Building& a, const Building& b) { return a.key < b.key; });
            cell.key = BuildingFarMeshCellKey(keys);
        }
        ++m_statistics.cells;
        // Load or bake it.
        if (!cell.data && !cell.job.valid() && !cell.failed && running < size_t(std::max(1, bakeJobs)))
        {
            std::vector<Engine::Serialization::JsonValue> sources;
            std::vector<uint64_t> keys, shellKeys;
            for (const auto& building : cell.buildings)
            {
                keys.push_back(building.key);
                auto* object = scene.FindObjectById(building.object);
                auto* assembly = object ? object->GetComponent<BuildingAssembly>() : nullptr;
                sources.push_back(assembly ? assembly->Serialize() : Engine::Serialization::JsonValue());
                if (settings.shell.enabled) shellKeys.push_back(assembly ? BuildingFarShellKey(*assembly, settings) : 0);
            }
            const std::string directory = CacheDirectory();
            const std::string path = BuildingFarMeshCellPath(directory, cell.key);
            cell.job = std::async(std::launch::async, [path, directory, sources = std::move(sources), keys = std::move(keys),
                                                          shellKeys = std::move(shellKeys), settings]() {
                auto data = std::make_shared<BuildingFarMeshCell>();
                std::vector<BuildingAssembly> buildings;
                const auto building = [&](size_t i) -> const BuildingAssembly& {
                    if (buildings.empty())
                    {
                        buildings.resize(sources.size());
                        for (size_t k = 0; k < sources.size(); ++k) buildings[k].Deserialize(sources[k]);
                    }
                    return buildings[i];
                };
                // The levels (their file has no shell: it is kept apart).
                if (!ReadBuildingFarMeshCell(path, *data) || data->keys != keys)
                {
                    auto levelSettings = settings;
                    levelSettings.shell.enabled = false;
                    *data = {};
                    data->keys = keys;
                    data->buildings.resize(sources.size());
                    for (size_t i = 0; i < sources.size(); ++i)
                    {
                        std::string error;
                        if (!BakeBuildingFarMesh(building(i), levelSettings, data->buildings[i], error))
                            data->buildings[i] = {};
                    }
                    if (!WriteBuildingFarMeshCell(path, *data))
                        std::fprintf(stderr, "[FarBuildings] could not write %s\n", path.c_str());
                }
                // The shells, from their own file.
                if (settings.shell.enabled)
                {
                    BuildingFarMeshCell shells;
                    if (!ReadBuildingFarShellCell(directory, shellKeys, shells))
                    {
                        shells = {};
                        shells.keys = shellKeys;
                        for (size_t i = 0; i < sources.size(); ++i)
                            shells.buildings.push_back(BakeBuildingFarShellMesh(building(i), settings));
                        if (!WriteBuildingFarShellCell(directory, shells))
                            std::fprintf(stderr, "[FarBuildings] could not write the shells of %s\n", path.c_str());
                    }
                    AppendBuildingFarShells(*data, shells);
                }
                return data;
            });
            ++running;
        }
        if (cell.job.valid() && cell.job.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
        {
            try { cell.data = cell.job.get(); }
            catch (const std::exception& failure)
            {
                cell.failed = true;
                std::fprintf(stderr, "[FarBuildings] bake failed: %s\n", failure.what());
            }
            if (cell.data && cell.data->buildings.size() != cell.buildings.size()) { cell.data.reset(); cell.failed = true; }
        }
        if (cell.job.valid()) ++m_statistics.baking;
        cell.settled = cell.failed;
        if (!cell.data) { if (!cell.failed) ++m_statistics.pending; continue; }
        ++m_statistics.ready;
    }

    // Which buildings draw their parts: nearest changes first, a few a frame.
    struct Change { Cell* cell; size_t index; float distance; bool isFar; };
    std::vector<Change> changes;
    for (auto& [id, cell] : m_cells)
    {
        if (!cell.data) continue;
        // Building review: the scene's mode, else the cell's own (BuildingStandIn), else by distance.
        // ENGINE_BUILDING_STANDIN=<mode> overrides the scene's for a run (A/B captures).
        static const int envMode = [] { const char* v = std::getenv("ENGINE_BUILDING_STANDIN"); return v && *v ? std::atoi(v) : -2; }();
        const int sceneMode = envMode >= StandInAuto ? envMode : standInMode;
        cell.mode = sceneMode >= StandInParts ? std::min(sceneMode, int(StandInShell)) : StandInAuto;
        if (cell.mode == StandInAuto)
            if (auto* cellObject = scene.FindObjectById(cell.object))
                if (auto* standIn = cellObject->GetComponent<BuildingStandIn>())
                    cell.mode = std::clamp(standIn->mode, int(StandInAuto), int(StandInShell));
        for (size_t i = 0; i < cell.buildings.size(); ++i)
        {
            auto& building = cell.buildings[i];
            // Looked up once a run: the loops below use these (no building
            // object is removed in between; 4 lookups a building were ~1/3 of
            // this function, 2026-12-06).
            if (building.frameRevision != revision || !building.frameObject)
            {
                building.frameObject = scene.FindObjectById(building.object);
                building.frameAssembly = building.frameObject
                    ? building.frameObject->GetComponent<BuildingAssembly>() : nullptr;
                building.frameRevision = revision;
            }
            auto* object = building.frameObject;
            if (!object) continue;
            const auto& mesh = cell.data->buildings[i];
            TransformBox(object->transform.GetWorldMatrix(), mesh.minimum, mesh.maximum, building.minimum, building.maximum);
            if (mesh.levels.empty()) { building.isFar = false; continue; }   // no far mesh: always its parts
            const float distance = BoxDistance(eye, building.minimum, building.maximum);
            const bool wantFar = cell.mode == StandInParts ? false : cell.mode >= StandInLevel0 ? true
                : distance > nearDistance * (building.isFar ? .9f : 1.f);
            if (wantFar != building.isFar) changes.push_back({&cell, i, distance, wantFar});
        }
    }
    // Going near first (nearest first), then going far (farthest first).
    std::sort(changes.begin(), changes.end(), [](const Change& a, const Change& b) {
        if (a.isFar != b.isFar) return !a.isFar;
        return a.isFar ? a.distance > b.distance : a.distance < b.distance;
    });
    // Going far only drops parts (all at once); going near builds them, a few a frame.
    int budget = std::max(1, switchesPerFrame);
    for (const auto& change : changes)
    {
        auto& building = change.cell->buildings[change.index];
        auto* assembly = building.frameAssembly;
        if (!assembly) continue;
        if (!change.isFar && budget-- <= 0) continue;
        building.isFar = change.isFar;
        if (!change.isFar) assembly->SetFarDrawn(false);
    }
    // Show each cell: a building's far mesh while it is far or its parts are not built yet.
    for (auto& [id, cell] : m_cells)
    {
        if (!cell.data) continue;
        std::vector<bool> shownFar(cell.buildings.size(), false);
        uint64_t signature = 1469598103934665603ull;
        glm::vec3 low(std::numeric_limits<float>::max()), high(-std::numeric_limits<float>::max());
        bool any = false;
        for (size_t i = 0; i < cell.buildings.size(); ++i)
        {
            const auto& building = cell.buildings[i];
            auto* assembly = building.frameAssembly;
            shownFar[i] = !cell.data->buildings[i].levels.empty() && (building.isFar || (assembly && !assembly->ShowsParts()));
            signature = MixKey(signature, shownFar[i] ? i * 2 + 1 : i * 2);
            if (shownFar[i]) { any = true; low = glm::min(low, building.minimum); high = glm::max(high, building.maximum); }
            if (building.isFar) ++m_statistics.farBuildings;
            else ++m_statistics.nearBuildings;
        }
        // Auto: level 0, level 1 past levelDistance, the shell (the level after the regular
        // ones; a building without one draws its last level) past shellDistance.
        const float cellDistance = any ? BoxDistance(eye, low, high) : 0.f;
        const int level = cell.mode >= StandInLevel0 ? cell.mode - StandInLevel0
            : settings.shell.enabled && cellDistance > shellDistance * (cell.level >= ShellLevel ? .9f : 1.f) ? ShellLevel
            : cellDistance > levelDistance ? 1 : 0;
        signature = MixKey(signature, uint64_t(level));
        // A finished merge shows even if the wanted one changed meanwhile (a
        // moving camera changes some cell every frame); the next starts after.
        if (cell.merging.valid() && cell.merging.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
        {
            std::shared_ptr<Merge> merge;
            try { merge = cell.merging.get(); }
            catch (const std::exception& failure) { std::fprintf(stderr, "[FarBuildings] merge failed: %s\n", failure.what()); }
            if (merge && any)
                ShowMerge(scene, cell, *merge);
        }
        if (!any)
        {
            if (!cell.objects.empty()) RemoveObjects(scene, cell);
        }
        else if (signature != cell.shown && !cell.merging.valid())
            StartMerge(scene, cell, shownFar, level, signature);
        cell.settled = !any || !cell.objects.empty();
        // Once its far mesh shows, a far building drops its parts.
        for (size_t i = 0; i < cell.buildings.size(); ++i)
            if (cell.buildings[i].isFar && i < cell.shownFar.size() && cell.shownFar[i])
                if (auto* assembly = cell.buildings[i].frameAssembly) assembly->SetFarDrawn(true);
        m_statistics.merged += cell.merged;
        m_statistics.objects += cell.objects.size();
    }
    RunDistant(scene, eye);
    static const bool log = [] { const char* v = std::getenv("ENGINE_FAR_BUILDINGS_LOG"); return v && v[0] == '1'; }();
    static int frame = 0;
    if (log && ++frame % 120 == 0)
        std::fprintf(stderr, "[FarBuildings] cells %zu ready %zu baking %zu merged %zu, buildings far %zu near %zu, objects %zu, "
            "distant %zu (shells %zu, missing %zu)\n",
            m_statistics.cells, m_statistics.ready, m_statistics.baking, m_statistics.merged,
            m_statistics.farBuildings, m_statistics.nearBuildings, m_statistics.objects,
            m_statistics.distantCells, m_statistics.distantShells, m_statistics.distantMissing);
}
}

namespace Engine::Components
{
void BuildingFarMeshes::RemoveDistant(Engine::Scene::Scene& scene, GridCell, DistantCell& distant)
{
    for (const uint64_t id : distant.objects)
        if (auto* object = scene.FindObjectById(id))
            if (object->name.rfind("Distant buildings", 0) == 0) scene.RemoveObject(object);
    distant.objects.clear();
    if (distant.job.valid()) m_retiringMerges.push_back(std::move(distant.job));
}

void BuildingFarMeshes::RemoveBlocks(Engine::Scene::Scene& scene)
{
    for (auto& [key, block] : m_blocks)
    {
        for (const uint64_t id : block.objects)
            if (auto* object = scene.FindObjectById(id)) scene.RemoveObject(object);
        if (block.job.valid()) m_retiringMerges.push_back(std::move(block.job));
    }
    m_blocks.clear();
    for (auto& [cell, distant] : m_distant) distant.inBlock = false;
}

float BuildingFarMeshes::ShellReach()
{
    // Never in past the level-2 cells' own reach.
    const float lowest = std::min(shellMaxDistance, std::max(shellDistance, distantDistance));
    if (m_shellReach < 0.f || m_shellReach > shellMaxDistance) m_shellReach = shellMaxDistance;
    m_shellReach = std::max(m_shellReach, lowest);
    auto& budget = Engine::Rendering::DetailBudget::Get();
    if (!budget.GeometryBudgetEnabled()) return m_shellReach = shellMaxDistance;
    // Controller timing (engine-internal): released shells take a few seconds to leave video
    // memory, and a step out right after a step in would bring the shortage straight back.
    const auto now = std::chrono::steady_clock::now();
    const auto wait = m_shellReachShrunk ? std::chrono::seconds(30) : std::chrono::seconds(3);
    const int64_t headroom = budget.VideoMemoryHeadroom();
    const bool shortNow = headroom < 0;
    if (!shortNow && now - m_shellReachChanged < wait) return m_shellReach;
    if (shortNow && now - m_shellReachChanged < std::chrono::seconds(3)) return m_shellReach;
    // Eight steps between the two distances, 250 m at least; out again only with room to spare
    // (a step out adds a ring of shells; 512 MiB is about half of what 6 km of them held).
    const float step = std::max(250.f, (shellMaxDistance - lowest) / 8.f);
    constexpr int64_t RoomToGrow = int64_t(512) << 20;
    float next = m_shellReach;
    if (shortNow) next = std::max(lowest, m_shellReach - step);
    else if (headroom > RoomToGrow) next = std::min(shellMaxDistance, m_shellReach + step);
    if (next == m_shellReach) return m_shellReach;
    std::printf("[FarBuildings] video memory %s: shell reach %.0f -> %.0f m (headroom %lld MiB)\n",
        shortNow ? "short" : "free", m_shellReach, next, static_cast<long long>(headroom >> 20));
    m_shellReachShrunk = next < m_shellReach;
    m_shellReach = next;
    m_shellReachChanged = now;
    return m_shellReach;
}

// Archive cells beyond the loaded ones: each cell's buildings' baked far meshes (coarsest level
// within shellDistance, the facade shells beyond it out to shellMaxDistance) merged on a worker
// into one mesh per material, under the TerrainManager at the cell's origin.
// Shown, the cell's stand-in boxes are hidden; a cell that loads keeps them until its own
// buildings and far meshes draw (no hole, no box in between).
void BuildingFarMeshes::RunDistant(Engine::Scene::Scene& scene, const glm::vec3& eye)
{
    // A/B override: ENGINE_FAR_BUILDINGS_DISTANT=0 keeps the stand-in boxes for a run; a
    // number above 0 is the distance (m) for the run.
    static const float overrideDistance = [] {
        const char* v = std::getenv("ENGINE_FAR_BUILDINGS_DISTANT");
        return v && *v ? std::max(0.f, float(std::atof(v))) : -1.f; }();
    const float levelReach = overrideDistance >= 0.f ? overrideDistance : this->distantDistance;
    // With the shells, cells reach out to shellMaxDistance (ENGINE_FAR_BUILDINGS_DISTANT=0 keeps
    // every box still).
    const bool shells = ShellsOn() && overrideDistance != 0.f;
    const float distantDistance = std::max(levelReach, shells ? ShellReach() : 0.f);
    m_statistics.shellReach = shells ? std::max(levelReach, m_shellReach) : 0.f;
    auto* manager = distantDistance > 0.f ? FindDistantManager(scene, 0) : nullptr;
    const uint64_t managerId = manager ? scene.GetObjectId(manager->Owner) : 0;
    const auto archive = manager && distantDistance > 0.f ? manager->GetBuildingArchive() : nullptr;
    auto* previous = m_distantManager && m_distantManager != managerId ? FindDistantManager(scene, m_distantManager) : nullptr;
    if (!archive || managerId != m_distantManager)
    {
        RemoveBlocks(scene);
        m_distantKey = 0;
        m_distantActive.clear();
        m_distantReleasing.clear();
        for (auto& [cell, distant] : m_distant)
        {
            RemoveDistant(scene, cell, distant);
            if (auto* owner = previous ? previous : manager) owner->SetFarStandInsCovered(cell, false);
        }
        m_distant.clear();
        m_distantManager = archive ? managerId : 0;
        if (!archive) return;
    }
    const double spanX = double(manager->cellsX) * manager->cellWidth, spanZ = double(manager->cellsY) * manager->cellDepth;
    if (spanX <= 0.0 || spanZ <= 0.0) return;
    // The distant meshes' own root (runtime), placed as the terrain is: not under the
    // TerrainManager's object, whose children the manager streams.
    auto* root = m_distantRoot ? scene.FindObjectById(m_distantRoot) : nullptr;
    if (!root)
    {
        root = scene.AddObject("Distant buildings root");
        if (!root) return;
        root->runtimeOnly = true;
        // The terrain cells' detail layer, as the loaded cells' far meshes have it.
        root->layer = Engine::Rendering::DetailBudget::Get().FindLayerOrDefault("Terrain");
        m_distantRoot = scene.GetObjectId(root);
    }
    {
        const glm::dmat4 world = manager->Owner->transform.GetWorldMatrixD();
        root->transform.position = glm::dvec3(world[3]);
        root->transform.rotation = manager->Owner->transform.rotation;
        root->transform.scale = manager->Owner->transform.scale;
    }
    const glm::dvec3 local(glm::inverse(manager->Owner->transform.GetWorldMatrixD()) * glm::dvec4(glm::dvec3(eye), 1.0));
    const auto cellDistance = [&](GridCell cell) {
        const double dx = std::max({cell.first * spanX - local.x, local.x - (cell.first + 1) * spanX, 0.0});
        const double dz = std::max({cell.second * spanZ - local.z, local.z - (cell.second + 1) * spanZ, 0.0});
        return float(std::sqrt(dx * dx + dz * dz));
    };
    // A loaded cell takes over once its buildings are built and their far meshes (if any) show.
    const auto loadedDraws = [&](GridCell cell) {
        if (!manager->CellBuildingsBuilt(cell)) return false;
        const auto* terrain = manager->GetLoadedCell(cell.first, cell.second);
        if (!terrain || !terrain->Owner) return false;
        const auto found = m_cells.find(scene.GetObjectId(terrain->Owner));
        return found == m_cells.end() ? true : found->second.settled;   // no buildings: nothing to wait for
    };
    // The loaded cells whose own buildings draw (they take over from the distant meshes).
    std::set<GridCell> loadedDrawing;
    uint64_t key = 1469598103934665603ull;
    const auto mix = [&key](uint64_t value) { key = (key ^ value) * 1099511628211ull; };
    for (const auto& [cell, terrain] : manager->GetLoadedCells())
        if (loadedDraws(cell))
        {
            loadedDrawing.insert(cell);
            mix(uint64_t(uint32_t(cell.first)) << 32 | uint32_t(cell.second));
        }
    // Every distant cell is looked at again only when that set, the camera's 25 m square or the
    // distances change; in between only the cells still loading (a city's 6 km of shells are ~7,200
    // cells: visiting each every frame was 4.2 ms of the simulation thread, 2026-12-12).
    constexpr double FullPassStep = 25.0;
    mix(uint64_t(int64_t(std::floor(local.x / FullPassStep))));
    mix(uint64_t(int64_t(std::floor(local.z / FullPassStep))));
    mix(uint64_t(std::llround(distantDistance * 16.f)));
    mix(uint64_t(std::llround(shellDistance * 16.f)));
    mix(uint64_t(shells));
    const bool fullPass = key != m_distantKey;
    m_distantKey = key;
    // A cell no longer wanted: its boxes come back first (the far block rebuilds), then the mesh
    // goes. True once it is gone.
    const auto release = [&](std::map<GridCell, DistantCell>::iterator it) {
        auto& [cell, distant] = *it;
        // (Its block keeps drawing it until the block is merged again without it.)
        if ((distant.objects.empty() && !distant.inBlock) || loadedDrawing.count(cell))
        {
            manager->SetFarStandInsCovered(cell, false);
            RemoveDistant(scene, cell, distant);
            m_distant.erase(it);
            return true;
        }
        if (distant.releaseFrames < 0) { manager->SetFarStandInsCovered(cell, false); distant.releaseFrames = 2; }
        if (distant.releaseFrames-- > 0 && !manager->FarStandInsShown(cell)) return false;
        RemoveDistant(scene, cell, distant);
        m_distant.erase(it);
        return true;
    };
    std::vector<std::pair<float, GridCell>> wanted;
    if (fullPass)
    {
        const int centerX = int(std::floor(local.x / spanX)), centerZ = int(std::floor(local.z / spanZ));
        const int reachX = int(std::ceil(distantDistance * 1.1 / spanX)) + 1, reachZ = int(std::ceil(distantDistance * 1.1 / spanZ)) + 1;
        std::set<GridCell> wantedSet;
        for (int z = centerZ - reachZ; z <= centerZ + reachZ; ++z)
            for (int x = centerX - reachX; x <= centerX + reachX; ++x)
            {
                const GridCell cell{x, z};
                if (!archive->Covers(cell)) continue;
                const auto existing = m_distant.find(cell);
                const bool held = existing != m_distant.end() && existing->second.releaseFrames < 0;
                const float distance = cellDistance(cell);
                if (distance > distantDistance * (held ? 1.1f : 1.f)) continue;
                if (loadedDrawing.count(cell)) continue;
                wanted.push_back({distance, cell});
                wantedSet.insert(cell);
            }
        m_distantReleasing.clear();
        for (auto it = m_distant.begin(); it != m_distant.end();)
        {
            const auto next = std::next(it);
            if (wantedSet.count(it->first)) it->second.releaseFrames = -1;
            else
            {
                const GridCell cell = it->first;
                if (!release(it)) m_distantReleasing.push_back(cell);
            }
            it = next;
        }
        // Load the nearest first.
        std::sort(wanted.begin(), wanted.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    }
    else
    {
        wanted = std::move(m_distantActive);
        for (size_t i = 0; i < m_distantReleasing.size();)
        {
            const auto it = m_distant.find(m_distantReleasing[i]);
            if (it == m_distant.end() || release(it))
            {
                m_distantReleasing[i] = m_distantReleasing.back();
                m_distantReleasing.pop_back();
            }
            else ++i;
        }
    }
    m_distantActive.clear();
    RetireFinishedJobs();
    size_t running = 0;
    for (const auto& [cell, distant] : m_distant) running += distant.job.valid();
    const std::string directory = CacheDirectory();
    const auto settings = Settings();
    auto* parent = root;
    for (const auto& [distance, cell] : wanted)
    {
        const auto entry = fullPass ? m_distant.try_emplace(cell).first : m_distant.find(cell);
        if (entry == m_distant.end()) continue;   // released meanwhile
        auto& distant = entry->second;
        if (distant.job.valid() && distant.job.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
        {
            std::shared_ptr<Merge> merge;
            try { merge = distant.job.get(); }
            catch (const std::exception& failure) { std::fprintf(stderr, "[FarBuildings] distant cell failed: %s\n", failure.what()); }
            --running;
            if (distant.jobShell && !(merge && merge->shell)) distant.shellMissing = true;
            const bool emptyShells = merge && merge->shell && std::all_of(merge->groups.begin(), merge->groups.end(),
                [](const Merge::Group& group) { return group.opaque.indices.empty() && group.surfaces.empty(); });
            if (!merge || merge->groups.empty() || emptyShells)
            {
                distant.missing = distant.objects.empty() && !distant.inBlock;
                if (distant.missing) manager->SetFarStandInsCovered(cell, false);
            }
            else if (merge->shell)
            {
                // The shells (cell frame, on the CPU): its block merges them in (RunShellBlocks);
                // any level-2 objects draw until the block shows the cell.
                distant.shellData = std::move(merge);
            }
            else
            {
                // Level 2 takes over from the shells the block drew (the block drops the cell).
                distant.shellData.reset();
                // The new meshes replace the old ones (level 2 <-> shells) in the same frame.
                RemoveDistant(scene, cell, distant);
                const glm::dvec3 origin(cell.first * spanX, 0.0, cell.second * spanZ);
                const uint8_t category = FarCategory(0, true, merge->shell);
                for (auto& group : merge->groups)
                {
                    if (const uint64_t id = AddFarObject(scene, *parent, group.preparedOpaque, std::move(group.opaqueBuffers),
                            material, group.name, false, category, origin, merge->shell && CardsOpaque()))
                        distant.objects.push_back(id);
                    for (auto& [surfaceMaterial, data] : group.preparedSurfaces)
                        if (const uint64_t id = AddFarObject(scene, *parent, data, std::move(group.surfaceBuffers[surfaceMaterial]),
                                surfaceMaterial, group.name + " glass", false, category, origin, merge->shell && CardsOpaque()))
                            distant.objects.push_back(id);
                }
                distant.shell = merge->shell;
                // No building of the cell baked to a mesh (all of them rubble, say): the cell keeps
                // its boxes and is not asked for again. It used to stay pending and be merged again
                // every frame, so the world never settled (captures timed out).
                if (distant.objects.empty() && !distant.inBlock)
                {
                    distant.missing = true;
                    manager->SetFarStandInsCovered(cell, false);
                    static const bool log = [] { const char* v = std::getenv("ENGINE_FAR_BUILDINGS_LOG"); return v && v[0] == '1'; }();
                    if (log) std::fprintf(stderr, "[FarBuildings] distant cell %d,%d: no far mesh in its buildings\n", cell.first, cell.second);
                }
                else if (!distant.objects.empty()) manager->SetFarStandInsCovered(cell, true);
            }
        }
        distant.wantShell = false;
        if (distant.missing) { ++m_statistics.distantMissing; continue; }
        // Shells past shellDistance (a tenth nearer to go back), level 2 nearer or without them.
        const bool wantShell = shells && !distant.shellMissing &&
            distance > shellDistance * (distant.shellData ? .9f : 1.f);
        distant.wantShell = wantShell;
        // Drawn as wanted: the shells loaded (their block draws them), or level 2 as objects.
        const bool done = wantShell ? distant.shellData != nullptr : !distant.objects.empty();
        if (!distant.objects.empty() || distant.inBlock)
        {
            ++m_statistics.distantCells;
            m_statistics.distantShells += distant.inBlock;
        }
        else ++m_statistics.pending;
        // Still loading: visited again next frame (between full passes only these are).
        if (!done || distant.job.valid()) m_distantActive.push_back({distance, cell});
        if (done) continue;
        if (distant.job.valid() || running >= size_t(std::max(1, bakeJobs))) continue;
        ++running;
        distant.jobShell = wantShell;
        const size_t limit = size_t(std::max(10000, mergeVertexLimit));
        auto* factory = WorkerBufferFactory(scene);
        distant.job = std::async(std::launch::async, [archive, cell, directory, settings, limit, factory, wantShell]() -> std::shared_ptr<Merge> {
            std::vector<BuildingArchive::Record> records;
            if (!archive->ReadCell(cell, records) || records.empty()) return nullptr;
            // The cell's buildings by key, as the bake (BuildingFarMeshBake) files them.
            std::vector<std::pair<uint64_t, size_t>> order;
            std::vector<uint64_t> shellKeyOf(records.size(), 0);
            for (size_t i = 0; i < records.size(); ++i)
            {
                BuildingAssembly building;
                building.Deserialize(records[i].building);
                order.emplace_back(BuildingFarMeshKey(building, settings), i);
                if (wantShell) shellKeyOf[i] = BuildingFarShellKey(building, settings);
            }
            std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            std::vector<uint64_t> keys, shellKeys;
            for (const auto& entry : order)
            {
                keys.push_back(entry.first);
                shellKeys.push_back(shellKeyOf[entry.second]);
            }
            // The shells (their file's only level), else the last of the settings' levels.
            BuildingFarMeshCell data;
            bool shell = wantShell && ReadBuildingFarShellCell(directory, shellKeys, data);
            if (!shell && (!ReadBuildingFarMeshCell(BuildingFarMeshCellPath(directory, BuildingFarMeshCellKey(keys)), data) ||
                    data.keys != keys || data.buildings.size() != keys.size()))
                return nullptr;
            const size_t levelIndex = shell ? 0 : std::max<size_t>(settings.levels.size(), 1) - 1;
            // A building whose shell did not bake draws its last level instead (else it would
            // be a hole: the cell's boxes are hidden).
            if (shell && std::any_of(data.buildings.begin(), data.buildings.end(), [](const auto& b) { return b.levels.empty(); }))
            {
                BuildingFarMeshCell levels;
                if (ReadBuildingFarMeshCell(BuildingFarMeshCellPath(directory, BuildingFarMeshCellKey(keys)), levels) &&
                    levels.keys == keys && levels.buildings.size() == keys.size())
                    for (size_t i = 0; i < data.buildings.size(); ++i)
                        if (data.buildings[i].levels.empty() && !levels.buildings[i].levels.empty())
                        {
                            const size_t last = std::min(levels.buildings[i].levels.size(), std::max<size_t>(settings.levels.size(), 1)) - 1;
                            data.buildings[i].levels.push_back(std::move(levels.buildings[i].levels[last]));
                        }
            }
            auto merge = std::make_shared<Merge>();
            merge->shell = shell;
            merge->groups.emplace_back().name = "Distant buildings";
            std::vector<std::map<std::string, Engine::Model::TerrainMeshData>> groupSurfaces(1);
            for (size_t i = 0; i < order.size(); ++i)
            {
                const auto& mesh = data.buildings[i];
                if (mesh.levels.empty()) continue;
                if (merge->groups.back().opaque.vertices.size() >= limit)
                {
                    merge->groups.emplace_back().name = "Distant buildings";
                    groupSurfaces.emplace_back();
                }
                auto& group = merge->groups.back();
                auto& surfaces = groupSurfaces.back();
                const auto& record = records[order[i].second];
                const glm::mat4 matrix = record.Matrix();
                const auto& farLevel = mesh.levels[std::min(mesh.levels.size() - 1, levelIndex)];
                Append(group.opaque, farLevel.vertices, farLevel.indices, matrix);
                for (const auto& surface : farLevel.surfaces)
                    Append(surfaces[surface.material], surface.vertices, surface.indices, matrix);
            }
            // The shells stay on the CPU: their block merges them (RunShellBlocks).
            if (shell)
            {
                for (size_t g = 0; g < merge->groups.size(); ++g) merge->groups[g].surfaces = std::move(groupSurfaces[g]);
                return merge;
            }
            for (size_t g = 0; g < merge->groups.size(); ++g)
            {
                auto& group = merge->groups[g];
                group.preparedOpaque = Mesh::PrepareTerrainGeometry(std::move(group.opaque));
                group.opaqueBuffers = MakeFarBuffers(factory, group.preparedOpaque);
                for (auto& [surfaceMaterial, surface] : groupSurfaces[g])
                {
                    auto& prepared = group.preparedSurfaces[surfaceMaterial] = Mesh::PrepareTerrainGeometry(std::move(surface));
                    group.surfaceBuffers[surfaceMaterial] = MakeFarBuffers(factory, prepared);
                }
            }
            return merge;
        });
    }
    // The counts of the cells not visited: as the last full pass found them.
    if (fullPass)
        m_distantCounts = {m_statistics.distantCells, m_statistics.distantShells, m_statistics.distantMissing};
    else
    {
        m_statistics.distantCells = m_distantCounts[0];
        m_statistics.distantShells = m_distantCounts[1];
        m_statistics.distantMissing = m_distantCounts[2];
    }
    // The blocks change only after a full pass, while cells load or leave, or while a block merges.
    if (fullPass || m_blocksBusy || !m_distantActive.empty() || !m_distantReleasing.empty() ||
        std::max(1, shellBlockCells) != m_blockCells)
        RunShellBlocks(scene, *manager, *parent, spanX, spanZ);
    else m_statistics.distantBlocks = m_blockCount;
}

// The shell cells merged by block: each block's wanted cells (shells loaded, past shellDistance, or
// still waiting for their level 2) merged on a worker into one mesh per material at the block's
// origin; shown, it replaces the block's previous objects and the cells' own level-2 objects.
void BuildingFarMeshes::RunShellBlocks(Engine::Scene::Scene& scene, TerrainManager& manager, Engine::Core::Object& parent,
    double spanX, double spanZ)
{
    const int size = std::max(1, shellBlockCells);
    if (size != m_blockCells)
    {
        // A new block size: the cells draw their boxes (or level 2) until the new blocks show.
        for (auto& [cell, distant] : m_distant)
            if (distant.inBlock && distant.objects.empty()) manager.SetFarStandInsCovered(cell, false);
        RemoveBlocks(scene);
        m_blockCells = size;
    }
    const auto blockOf = [size](GridCell cell) {
        const auto floorDiv = [size](int v) { return v >= 0 ? v / size : -((-v + size - 1) / size); };
        return GridCell{floorDiv(cell.first), floorDiv(cell.second)};
    };
    std::map<GridCell, std::vector<GridCell>> wantedBlocks;
    for (const auto& [cell, distant] : m_distant)
        if (distant.shellData && distant.releaseFrames < 0 && !distant.missing &&
            (distant.wantShell || distant.objects.empty()))
            wantedBlocks[blockOf(cell)].push_back(cell);   // m_distant is ordered: each list sorted
    for (const auto& [key, cells] : wantedBlocks) m_blocks[key];

    size_t running = 0;
    for (const auto& [key, block] : m_blocks) running += block.job.valid();
    m_blocksBusy = false;
    const size_t limit = size_t(std::max(10000, mergeVertexLimit));
    const bool opaqueMasks = CardsOpaque();
    const uint8_t category = FarCategory(0, true, true);
    auto* factory = WorkerBufferFactory(scene);
    for (auto it = m_blocks.begin(); it != m_blocks.end();)
    {
        const GridCell key = it->first;
        auto& block = it->second;
        const glm::dvec3 origin(double(key.first) * size * spanX, 0.0, double(key.second) * size * spanZ);
        std::vector<GridCell> before = block.shown;
        bool changed = false;
        if (block.job.valid() && block.job.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
        {
            std::shared_ptr<Merge> merge;
            try { merge = block.job.get(); }
            catch (const std::exception& failure) { std::fprintf(stderr, "[FarBuildings] shell block failed: %s\n", failure.what()); }
            --running;
            for (const uint64_t id : block.objects)
                if (auto* object = scene.FindObjectById(id)) scene.RemoveObject(object);
            block.objects.clear();
            if (merge)
                for (auto& group : merge->groups)
                {
                    if (const uint64_t id = AddFarObject(scene, parent, group.preparedOpaque, std::move(group.opaqueBuffers),
                            material, group.name, false, category, origin, opaqueMasks))
                        block.objects.push_back(id);
                    for (auto& [surfaceMaterial, data] : group.preparedSurfaces)
                        if (const uint64_t id = AddFarObject(scene, parent, data, std::move(group.surfaceBuffers[surfaceMaterial]),
                                surfaceMaterial, group.name + " glass", false, category, origin, opaqueMasks))
                            block.objects.push_back(id);
                }
            block.shown = block.objects.empty() ? std::vector<GridCell>() : block.jobCells;
            changed = true;
        }
        const auto found = wantedBlocks.find(key);
        const std::vector<GridCell> empty;
        const auto& wanted = found == wantedBlocks.end() ? empty : found->second;
        if (wanted.empty() && !block.job.valid())
        {
            // Nothing left to draw: no merge needed to clear it.
            for (const uint64_t id : block.objects)
                if (auto* object = scene.FindObjectById(id)) scene.RemoveObject(object);
            block.objects.clear();
            block.shown.clear();
            changed = true;
        }
        if (changed)
        {
            // Cells the block now draws: their boxes stay hidden and their level-2 objects go;
            // cells it dropped get their boxes back unless they draw something of their own.
            for (const GridCell& cell : block.shown)
            {
                const auto entry = m_distant.find(cell);
                if (entry == m_distant.end()) continue;
                auto& distant = entry->second;
                if (!distant.inBlock) manager.SetFarStandInsCovered(cell, true);
                distant.inBlock = true;
                if (distant.wantShell && !distant.objects.empty())
                {
                    for (const uint64_t id : distant.objects)
                        if (auto* object = scene.FindObjectById(id)) scene.RemoveObject(object);
                    distant.objects.clear();
                }
            }
            for (const GridCell& cell : before)
            {
                if (std::binary_search(block.shown.begin(), block.shown.end(), cell)) continue;
                const auto entry = m_distant.find(cell);
                if (entry == m_distant.end()) continue;
                auto& distant = entry->second;
                distant.inBlock = false;
                if (distant.objects.empty()) manager.SetFarStandInsCovered(cell, false);
            }
        }
        if (block.shown.empty() && block.objects.empty() && !block.job.valid() && wanted.empty())
        {
            it = m_blocks.erase(it);
            continue;
        }
        if (!block.objects.empty()) ++m_statistics.distantBlocks;
        if (wanted != block.shown) ++m_statistics.pending;
        m_blocksBusy |= wanted != block.shown || block.job.valid();
        if (wanted != block.shown && !wanted.empty() && !block.job.valid() && running < size_t(std::max(1, bakeJobs)))
        {
            ++running;
            std::vector<std::pair<glm::vec3, std::shared_ptr<const Merge>>> parts;
            for (const GridCell& cell : wanted)
                parts.emplace_back(glm::vec3(float(cell.first * spanX - origin.x), 0.f, float(cell.second * spanZ - origin.z)),
                    m_distant[cell].shellData);
            block.jobCells = wanted;
            block.job = std::async(std::launch::async, [parts = std::move(parts), limit, factory]() -> std::shared_ptr<Merge> {
                auto merge = std::make_shared<Merge>();
                merge->shell = true;
                merge->groups.emplace_back().name = "Distant buildings block";
                for (const auto& [offset, data] : parts)
                    for (const auto& source : data->groups)
                    {
                        if (merge->groups.back().opaque.vertices.size() >= limit)
                            merge->groups.emplace_back().name = "Distant buildings block";
                        auto& group = merge->groups.back();
                        AppendMoved(group.opaque, source.opaque, offset);
                        for (const auto& [surfaceMaterial, surface] : source.surfaces)
                            AppendMoved(group.surfaces[surfaceMaterial], surface, offset);
                    }
                for (auto& group : merge->groups)
                {
                    group.preparedOpaque = Mesh::PrepareTerrainGeometry(std::move(group.opaque));
                    group.opaqueBuffers = MakeFarBuffers(factory, group.preparedOpaque);
                    for (auto& [surfaceMaterial, surface] : group.surfaces)
                    {
                        auto& prepared = group.preparedSurfaces[surfaceMaterial] = Mesh::PrepareTerrainGeometry(std::move(surface));
                        group.surfaceBuffers[surfaceMaterial] = MakeFarBuffers(factory, prepared);
                    }
                }
                return merge;
            });
        }
        ++it;
    }
    m_blockCount = m_statistics.distantBlocks;
}
}
