#include "Core/Rendering/Lod/DetailBudget.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Terrain/Objects/TerrainObjectArchive.h"
#include "Core/Components/Terrain/Objects/TerrainObjectLayer.h"
#include "Core/Serialization/PrefabLod.h"
#include "Core/Components/Terrain/Data/TerrainSurfaceSample.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Components/Terrain/Objects/TerrainBatchAppearance.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Components/Physics/MeshObjectCollider.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Serialization/SceneSerializer.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <type_traits>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <set>
#include <stdexcept>
#include <utility>

namespace
{
template<class T> bool WriteBinary(std::ofstream& file, const T& value)
{
    static_assert(std::is_trivially_copyable_v<T>);
    file.write(reinterpret_cast<const char*>(&value), sizeof(value));
    return static_cast<bool>(file);
}
template<class T> bool ReadBinary(std::ifstream& file, T& value)
{
    static_assert(std::is_trivially_copyable_v<T>);
    file.read(reinterpret_cast<char*>(&value), sizeof(value));
    return static_cast<bool>(file);
}

}

namespace Engine::Components
{
static bool LoadEditFile(const std::string& path, Terrain& terrain);
TerrainManager::TerrainManager()
{
    SetTypeName(COMPONENT_TYPE_NAME(TerrainManager));
    singlecomponent = true;
    m_cellContent = TerrainCellContent::CreateAll(*this);
    m_groundOverlay = TerrainGroundOverlay::Create(*this);
}

TerrainManager::~TerrainManager()
{
    StopPaintLayerJob();
    FenceBackgroundWork();
}

void TerrainManager::FenceBackgroundWork()
{
    FenceFarObjectJobs();
    if (m_macroJob.valid()) m_macroJob.wait();
    if (m_archiveFarJob.valid()) m_archiveFarJob.wait();
    FenceFarVolumeJobs();
    {
        std::lock_guard<std::mutex> lock(m_prepareMutex);
        m_stopPrepareWorker = true;
        ++m_prepareRevision;
        m_prepareQueue.clear();
    }
    m_prepareWake.notify_one();
    if (m_prepareWorker.joinable()) m_prepareWorker.join();
    {
        std::lock_guard<std::mutex> lock(m_prepareMutex);
        m_preparedCells.clear();
        m_preparingCells.clear();
        m_stopPrepareWorker = false;
        ++m_prepareRevision;
    }
}

bool TerrainManager::HasCell(int x, int y) const
{
    return m_cells.count({x, y}) != 0 || m_proceduralCells.count({x, y}) != 0;
}

void TerrainManager::SetProceduralBuilder(std::function<void(Cell, Terrain&)> builder)
{
    m_archiveBuilder = false;
    m_archiveKey = 0;
    InstallBuilder(std::move(builder));
}

void TerrainManager::InstallBuilder(std::function<void(Cell, Terrain&)> builder)
{
    InvalidatePrepared();
    m_proceduralBuilder = {};
    if (!builder) return;
    // Every procedural cell (streamed, baked, an edit's baseline, the field
    // and far objects' sources) is carved by the ground overlay the same way.
    // The applied carve, not the overlay's newest, so a cell matches the cache
    // signature it is saved under (ApplyGroundCarving).
    m_proceduralBuilder = [builder = std::move(builder), state = m_groundCarve](Cell cell, Terrain& terrain)
    {
        builder(cell, terrain);
        const auto carve = state->Get();
        if (!carve) return;
        const float originX = cell.first * terrain.cellsX * terrain.cellWidth;
        const float originZ = cell.second * terrain.cellsY * terrain.cellDepth;
        if (carve->Carve(originX, originZ, terrain.cellsX, terrain.cellsY, terrain.cellWidth,
                terrain.cellDepth, terrain.weights, terrain.layers.size(), terrain.heights))
            terrain.Rebuild();
    };
}

void TerrainManager::SetObjectLayerGenerator(ObjectLayerGenerator generator)
{
    InvalidatePrepared();
    m_objectLayerGenerator = std::move(generator);
}

void TerrainManager::SetStaticCache(std::string directory, uint64_t signature)
{
    FlushGroundCarving();
    // The applied carve is part of what a cached cell holds.
    m_baseCacheSignature = signature;
    if (const auto carve = m_groundCarve->Get()) signature ^= carve->Signature();
    if (m_cacheSignature != signature || m_cacheDirectory != directory)
    {
        InvalidatePrepared();
        for (auto it = m_loaded.begin(); it != m_loaded.end(); )
        {
            const Cell cell = it->first;
            ++it;
            if (m_proceduralCells.count(cell)) UnloadCell(cell);
        }
    }
    m_cacheDirectory = std::move(directory);
    m_cacheSignature = signature;
    uint64_t bytes = 0;
    std::error_code error;
    const std::filesystem::path activeCache =
        std::filesystem::path(m_cacheDirectory) / std::to_string(m_cacheSignature);
    if (!m_cacheDirectory.empty() && std::filesystem::exists(activeCache, error))
        for (std::filesystem::recursive_directory_iterator it(activeCache,
                 std::filesystem::directory_options::skip_permission_denied, error), end;
             it != end && !error; it.increment(error))
            if (it->is_regular_file(error) && it->path().extension() == ".terrainmesh")
                bytes += it->file_size(error);
    m_cacheReservedBytes.store(bytes);
}

// As Mesh::ResolveFilePath, for a folder that may not exist yet: it goes into
// the assets its first existing parent is in, not beside them.
static std::string ResolveDataFolder(const std::string& folder)
{
    const std::filesystem::path wanted(folder);
    std::error_code error;
    std::filesystem::path missing;
    for (std::filesystem::path parent = wanted; !parent.empty(); parent = parent.parent_path())
    {
        const std::filesystem::path found(Mesh::ResolveFilePath(parent.string()));
        if (std::filesystem::exists(found, error))
            return (missing.empty() ? found : found / missing).generic_string();
        if (parent == parent.parent_path()) break;
        missing = missing.empty() ? parent.filename() : parent.filename() / missing;
    }
    return folder;
}

std::string TerrainManager::GetRuntimeBakeFilePath(Cell cell) const
{
    if (runtimeBakeDirectory.empty()) return {};
    return (std::filesystem::path(ResolveDataFolder(runtimeBakeDirectory)) /
        std::to_string(m_cacheSignature) /
        (std::to_string(cell.first) + "_" + std::to_string(cell.second) +
            ".terrainmesh")).string();
}

std::string TerrainManager::GetRuntimeBakeArchivePath() const
{
    if (runtimeBakeDirectory.empty()) return {};
    return (std::filesystem::path(ResolveDataFolder(runtimeBakeDirectory)) /
        (std::to_string(m_cacheSignature) + ".terrainpack")).string();
}

bool TerrainManager::ReadRuntimeBakeIndex(const std::string& path,
    std::map<Cell, BakeEntry>& entries) const
{
    entries.clear();
    std::ifstream file(path, std::ios::binary);
    uint64_t magic = 0, signature = 0;
    uint32_t version = 0, count = 0;
    if (!file || !ReadBinary(file, magic) ||
        magic != 0x31304b41504e5254ull || // TRNPAK01
        !ReadBinary(file, version) || version != 1 ||
        !ReadBinary(file, signature) || signature != m_cacheSignature ||
        !ReadBinary(file, count) || count != GetCellCount()) return false;
    std::error_code error;
    const uint64_t fileSize = std::filesystem::file_size(path, error);
    const uint64_t dataStart = 24ull + static_cast<uint64_t>(count) * 24;
    if (error || fileSize < dataStart) return false;
    std::vector<std::pair<uint64_t, uint64_t>> ranges;
    ranges.reserve(count);
    for (uint32_t i = 0; i < count; ++i)
    {
        int32_t x = 0, y = 0;
        BakeEntry entry;
        if (!ReadBinary(file, x) || !ReadBinary(file, y) ||
            !ReadBinary(file, entry.offset) || !ReadBinary(file, entry.size) ||
            !HasCell(x, y) || entry.offset < dataStart ||
            entry.size == 0 || entry.size > (256ull << 20) ||
            entry.offset > fileSize || entry.size > fileSize - entry.offset ||
            !entries.emplace(Cell{x, y}, entry).second) return false;
        ranges.emplace_back(entry.offset, entry.offset + entry.size);
    }
    std::sort(ranges.begin(), ranges.end());
    uint64_t next = dataStart;
    for (const auto& range : ranges)
    {
        if (range.first != next) return false;
        next = range.second;
    }
    if (entries.size() != GetCellCount() || next != fileSize) return false;
    std::map<std::string, int64_t> materialStamps;
    for (const auto& [cell, entry] : entries)
        if (!Terrain::CacheMaterialsMatchRange(file, m_cacheSignature,
            cellsX, cellsY, entry.offset, entry.size, materialStamps))
            return false;
    return true;
}

bool TerrainManager::ReadBakedCellHeights(Cell cell,
    std::vector<float>& heights, std::vector<float>* weights,
    uint32_t* weightLayerCount) const
{
    if (!m_runtimeBakeActive || !HasCell(cell.first, cell.second))
        return false;
    const auto found = m_bakeIndex.find(cell);
    return found != m_bakeIndex.end() &&
        Terrain::ReadCacheHeightsRange(GetRuntimeBakeArchivePath(),
            m_cacheSignature, cellsX, cellsY, heights,
            found->second.offset, found->second.size,
            weights, weightLayerCount);
}

// One indexed file preserves random cell reads without thousands of
// filesystem entries. The temporary file is committed only when complete.
struct TerrainManager::RuntimeBake
{
    std::filesystem::path target, temporary, cellTemporary;
    // Folders the bake made, the innermost first: they go again without one.
    std::vector<std::filesystem::path> folders;
    std::ofstream packed;
    std::vector<Cell> cells;
    size_t done = 0;
    std::map<Cell, BakeEntry> index;
    uint64_t signature = 0, revision = 0;
    bool reuseExistingCells = false, ended = false, succeeded = false;

    ~RuntimeBake()
    {
        packed.close();
        std::error_code error;
        std::filesystem::remove(temporary, error);
        std::filesystem::remove(cellTemporary, error);
        if (!succeeded)
            for (const auto& folder : folders) std::filesystem::remove(folder, error);   // only when empty
    }
};

bool TerrainManager::ChooseRuntimeBakeDirectory()
{
    if (!runtimeBakeDirectory.empty()) return false;
    runtimeBakeDirectory = !cellDataDirectory.empty()
        ? cellDataDirectory + "/BakedCells"
        : "Assets/TerrainBakes";
    return true;
}

std::string TerrainManager::DescribeRuntimeBake(bool succeeded) const
{
    return succeeded ? m_bakeStatus + ": " + GetRuntimeBakeArchivePath()
        : GetCellCount() ? "The bake to " + runtimeBakeDirectory + " failed. " + m_bakeStatus
        : "There are no terrain cells to bake";
}

TerrainManager::RuntimeBakeStatus TerrainManager::GetRuntimeBakeStatus(const RuntimeBake& bake)
{
    return { bake.done, bake.cells.size(), bake.succeeded };
}

bool TerrainManager::BakeRuntimeTerrain(bool reuseExistingCells)
{
    const auto bake = BeginRuntimeBake(reuseExistingCells);
    if (!bake) return false;
    while (StepRuntimeBake(*bake)) {}
    return bake->succeeded;
}

std::shared_ptr<TerrainManager::RuntimeBake> TerrainManager::BeginRuntimeBake(bool reuseExistingCells)
{
    FlushGroundCarving();
    if (!Owner || !Owner->GetScene() || Owner->GetScene()->HasStarted() ||
        runtimeBakeDirectory.empty() ||
        (m_proceduralCells.empty() && m_cells.empty())) return nullptr;
    auto bake = std::make_shared<RuntimeBake>();
    bake->target = GetRuntimeBakeArchivePath();
    bake->temporary = bake->target.string() + ".tmp";
    bake->cellTemporary = bake->target.string() + ".cell";
    bake->cells = GetCells();
    bake->signature = m_cacheSignature;
    bake->revision = GetConfigurationRevision();
    bake->reuseExistingCells = reuseExistingCells;
    m_bakeStatus = "The file could not be written: " + bake->temporary.string();
    std::error_code error;
    for (auto folder = bake->target.parent_path(); !folder.empty() && folder != folder.parent_path() &&
        !std::filesystem::exists(folder, error); folder = folder.parent_path())
        bake->folders.push_back(folder);
    std::filesystem::create_directories(bake->target.parent_path(), error);
    if (error) return nullptr;
    bake->packed.open(bake->temporary, std::ios::binary | std::ios::trunc);
    const uint64_t magic = 0x31304b41504e5254ull;
    const uint32_t version = 1;
    const uint32_t count = static_cast<uint32_t>(bake->cells.size());
    auto& packed = bake->packed;
    if (!packed || !WriteBinary(packed, magic) ||
        !WriteBinary(packed, version) ||
        !WriteBinary(packed, m_cacheSignature) || !WriteBinary(packed, count))
        return nullptr;
    const std::vector<char> emptyIndex(static_cast<size_t>(count) * 24);
    packed.write(emptyIndex.data(),
        static_cast<std::streamsize>(emptyIndex.size()));
    if (!packed) return nullptr;
    return bake;
}

bool TerrainManager::StepRuntimeBake(RuntimeBake& bake)
{
    if (bake.ended) return false;
    bake.ended = true;      // unless another cell follows
    if (!Owner || !Owner->GetScene() || Owner->GetScene()->HasStarted() ||
        bake.signature != m_cacheSignature || bake.revision != GetConfigurationRevision())
    {
        m_bakeStatus = "The terrain was edited or played while it baked";
        return false;
    }
    auto& packed = bake.packed;
    const auto& cellTemporary = bake.cellTemporary;
    std::error_code error;
    if (bake.done < bake.cells.size())
    {
        const Cell cell = bake.cells[bake.done];
        m_bakeStatus = "Cell " + std::to_string(cell.first) + "," + std::to_string(cell.second) + " could not be written";
        std::string sourcePath;
        std::vector<float> legacyHeights;
        if (bake.reuseExistingCells && Terrain::ReadCacheHeights(
            GetRuntimeBakeFilePath(cell), m_cacheSignature, cellsX,
            cellsY, legacyHeights))
            sourcePath = GetRuntimeBakeFilePath(cell);
        else
        {
            Engine::Core::Object object;
            auto* terrain = object.AddComponent<Terrain>();
            const auto saved = m_cells.find(cell);
            if (saved != m_cells.end()) terrain->Deserialize(saved->second);
            else
            {
                if (!m_proceduralBuilder) return false;
                terrain->Resize(cellsX, cellsY, cellWidth, cellDepth);
                m_proceduralBuilder(cell, *terrain);
            }
            if (m_editedProcedural.count(cell))
            {
                if (const auto* loaded = GetLoadedCell(cell.first, cell.second))
                {
                    terrain->heights = loaded->heights;
                    terrain->weights = loaded->weights;
                    terrain->Rebuild();
                }
                else if (!LoadEdit(cell, *terrain)) return false;
            }
            if (!terrain->SaveCache(cellTemporary.string(), m_cacheSignature))
            {
                m_bakeStatus = "Bake failed at cell " +
                    std::to_string(cell.first) + "," + std::to_string(cell.second);
                return false;
            }
            sourcePath = cellTemporary.string();
        }
        const uint64_t size = std::filesystem::file_size(sourcePath, error);
        if (error || !size || size > (256ull << 20)) return false;
        const uint64_t offset = static_cast<uint64_t>(packed.tellp());
        std::ifstream source(sourcePath, std::ios::binary);
        packed << source.rdbuf();
        if (!source || !packed ||
            static_cast<uint64_t>(packed.tellp()) != offset + size) return false;
        source.close();
        bake.index[cell] = {offset, size};
        if (sourcePath == cellTemporary.string())
            std::filesystem::remove(cellTemporary, error);
        if (++bake.done < bake.cells.size())
        {
            bake.ended = false;
            return true;
        }
    }
    m_bakeStatus = "The file could not be finished: " + bake.target.string();
    packed.seekp(24);
    for (const auto& [cell, entry] : bake.index)
    {
        const int32_t x = cell.first, y = cell.second;
        if (!WriteBinary(packed, x) || !WriteBinary(packed, y) ||
            !WriteBinary(packed, entry.offset) ||
            !WriteBinary(packed, entry.size)) return false;
    }
    packed.close();
    std::map<Cell, BakeEntry> verified;
    if (!packed || !ReadRuntimeBakeIndex(bake.temporary.string(), verified))
        return false;
    std::filesystem::rename(bake.temporary, bake.target, error);
    if (error)
    {
        error.clear();
        std::filesystem::remove(bake.target, error);
        error.clear();
        std::filesystem::rename(bake.temporary, bake.target, error);
    }
    if (error) return false;
    bake.succeeded = true;
    m_bakeStatus = "Baked " + std::to_string(bake.cells.size()) +
        " terrain cells into one file";
    return false;
}

bool TerrainManager::HasCompleteRuntimeBake() const
{
    if (runtimeBakeDirectory.empty() || !GetCellCount()) return false;
    std::map<Cell, BakeEntry> entries;
    return ReadRuntimeBakeIndex(GetRuntimeBakeArchivePath(), entries);
}

bool TerrainManager::ReserveCacheWrite(const std::string& path,
    const Terrain& terrain)
{
    if (path.empty()) return false;
    std::error_code error;
    if (std::filesystem::exists(path, error)) return true;
    // Match Terrain::SaveCache's header, layer records, and three vectors.
    // Reserve the exact encoded size before the worker or baker writes.
    uint64_t reservation = 45 + 3 * sizeof(uint64_t) +
        terrain.heights.size() * (sizeof(float) + 24ull) +
        terrain.weights.size() * sizeof(float);
    for (const auto& layer : terrain.layers)
        reservation += sizeof(uint32_t) + layer.material.size() +
            5 * sizeof(float) + sizeof(int64_t);
    const uint64_t limit = static_cast<uint64_t>(std::max(0, cacheBudgetMiB)) << 20;
    uint64_t used = m_cacheReservedBytes.load();
    while (used <= limit && reservation <= limit - used)
        if (m_cacheReservedBytes.compare_exchange_weak(used, used + reservation))
            return true;
    return false;
}

TerrainManager::MemoryUsage TerrainManager::GetMemoryUsage(bool includeFar) const
{
    MemoryUsage usage;
    usage.cacheBytes = m_cacheReservedBytes.load();
    for (const auto& [cell, terrain] : m_loaded)
    {
        if (!terrain || !terrain->Owner) continue;
        usage.cpuBytes += terrain->heights.capacity() * sizeof(float) +
            terrain->weights.capacity() * sizeof(float) +
            terrain->layers.capacity() * sizeof(Terrain::Layer);
        for (const auto& layer : terrain->layers)
            usage.cpuBytes += layer.material.capacity();
        if (const auto* mesh = terrain->Owner->GetComponent<Mesh>())
        {
            usage.cpuBytes += mesh->GetCpuMeshMemoryBytes() +
                mesh->GetUploadShadowMemoryBytes();
            usage.gpuBytes += mesh->GetGpuBufferMemoryBytes();
        }
    }
    for (const auto& [group, batch] : m_renderBatches)
        if (batch.object)
            if (const auto* mesh = batch.object->GetComponent<Mesh>())
            {
                usage.cpuBytes += mesh->GetCpuMeshMemoryBytes() +
                    mesh->GetUploadShadowMemoryBytes();
                usage.gpuBytes += mesh->GetGpuBufferMemoryBytes();
            }
    usage.cpuBytes += m_farHeights.capacity() * sizeof(float);
    if (m_farHeightsSnapshot)
        usage.cpuBytes += m_farHeightsSnapshot->capacity() * sizeof(float);
    if (includeFar)
    for (const auto& [key, node] : m_farNodes)
        if (node.mesh)
        {
            const uint64_t cpu = node.mesh->GetCpuMeshMemoryBytes() + node.mesh->GetUploadShadowMemoryBytes();
            const uint64_t gpu = node.mesh->GetGpuBufferMemoryBytes();
            usage.cpuBytes += cpu; usage.farCpuBytes += cpu;
            usage.gpuBytes += gpu; usage.farGpuBytes += gpu;
        }
    std::lock_guard<std::mutex> lock(m_prepareMutex);
    for (const auto& prepared : m_preparedCells)
    {
        const auto& data = prepared.terrain;
        usage.preparedBytes += (data.heights.capacity() + data.weights.capacity() +
            data.lushness.capacity() + data.paintWeights.capacity()) * sizeof(float) +
            data.layers.capacity() * sizeof(Terrain::Layer);
    }
    usage.cpuBytes += usage.preparedBytes;
    return usage;
}

uint64_t TerrainManager::GetTerrainTextureMemoryBytes() const
{
    std::set<const Texture*> unique;
    uint64_t bytes = 0;
    const auto countTexture = [&](const std::shared_ptr<Texture>& texture) {
        if (!texture || !texture->GetGraphicsTexture() ||
            !unique.insert(texture.get()).second) return;
        bytes += Engine::Graphics::GraphicsTextureChainBytes(texture->GetFormat(),
            texture->GetWidth(), texture->GetHeight(), texture->GetMipLevels());
    };
    for (const auto& [cell, terrain] : m_loaded)
        if (terrain && terrain->Owner)
            for (const auto& material : terrain->GetLayerMaterials())
                if (material)
                {
                    countTexture(material->baseColorTexture);
                    countTexture(material->metallicRoughnessTexture);
                    countTexture(material->normalTexture);
                    countTexture(material->heightTexture);
                    countTexture(material->occlusionTexture);
                    countTexture(material->emissiveTexture);
                }
    return bytes;
}

void TerrainManager::TrimMemoryBudget(int centerX, int centerY)
{
    const uint64_t cpuLimit = static_cast<uint64_t>(std::max(1, cpuBudgetMiB)) << 20;
    const uint64_t gpuLimit = static_cast<uint64_t>(std::max(1, gpuBudgetMiB)) << 20;
    for (;;)
    {
        const auto usage = GetMemoryUsage(false);
        if ((usage.CellCpuBytes() <= cpuLimit && usage.CellGpuBytes() <= gpuLimit) ||
            m_loaded.empty()) break;
        auto farthest = m_loaded.end();
        int distance = -1;
        for (auto it = m_loaded.begin(); it != m_loaded.end(); ++it)
        {
            const int d = std::max(std::abs(it->first.first - centerX),
                std::abs(it->first.second - centerY));
            if (d > distance) { distance = d; farthest = it; }
        }
        if (farthest == m_loaded.end()) break;
        UnloadCell(farthest->first);
        RefreshRenderBatches(0, centerX, centerY, 0);
    }
}

void TerrainManager::StartPrepareWorker()
{
    if (m_prepareWorker.joinable()) return;
    m_prepareWorker = std::thread([this] { PrepareLoop(); });
}

void TerrainManager::InvalidatePrepared()
{
    std::lock_guard<std::mutex> lock(m_prepareMutex);
    ++m_prepareRevision;
    m_prepareQueue.clear();
    m_preparedCells.clear();
    m_preparingCells.clear();
}

void TerrainManager::PrepareLoop()
{
    for (;;)
    {
        PrepareTask task;
        {
            std::unique_lock<std::mutex> lock(m_prepareMutex);
            m_prepareWake.wait(lock, [this] {
                return m_stopPrepareWorker || !m_prepareQueue.empty();
            });
            if (m_stopPrepareWorker) return;
            task = std::move(m_prepareQueue.front());
            m_prepareQueue.pop_front();
        }
        PreparedCell result;
        result.cell = task.cell;
        result.revision = task.revision;
        result.sceneGeneration = task.sceneGeneration;
        const auto cancelled = [&] {
            return m_stopPrepareWorker.load(std::memory_order_acquire) ||
                task.revision != m_prepareRevision.load(std::memory_order_acquire) ||
                (task.scene && task.scene->CaptureSceneGeneration() !=
                    task.sceneGeneration);
        };
        if (cancelled()) continue;
        try
        {
            Engine::Core::Object object;
            auto* terrain = object.AddComponent<Terrain>();
            if (task.prepared)
            {
                result.cacheHit = task.preparedCacheHit;
                if (!terrain->InstallPrepared(std::move(*task.prepared), nullptr))
                    throw std::runtime_error("Invalid prepared terrain cell");
            }
            else
            {
                const bool baked = !task.bakePath.empty() && task.bakeSize &&
                    terrain->LoadCacheRange(task.bakePath,
                        task.cacheSignature, nullptr, task.bakeOffset,
                        task.bakeSize);
                if (task.requireBake && !baked)
                    throw std::runtime_error("Missing or stale runtime terrain bake");
                if (cancelled()) continue;
                result.cacheHit = baked;
                if (!baked && task.hasSaved) terrain->Deserialize(task.saved);
                else if (!baked)
                {
                    result.cacheHit = !task.cachePath.empty() &&
                        terrain->LoadCache(task.cachePath,
                            task.cacheSignature, nullptr);
                    if (!result.cacheHit && task.builder)
                    {
                        terrain->Resize(task.cellsX, task.cellsY,
                            task.cellWidth, task.cellDepth);
                        task.builder(task.cell, *terrain);
                        terrain->Rebuild();
                        if (ReserveCacheWrite(task.cachePath, *terrain))
                            terrain->SaveCache(task.cachePath, task.cacheSignature);
                    }
                }
                if (!baked && task.edited && !task.editPath.empty())
                    LoadEditFile(task.editPath, *terrain);
            }
            if (cancelled()) continue;
            result.terrain = terrain->TakePrepared();
            result.objectLayers = std::move(task.preparedLayers);
            if (task.layerArchive)
            {
                std::set<std::string> layerNames;
                if (JsonValue saved; task.layerArchive->ReadCellLayers(task.cell, saved))
                    for (size_t i = 0; i < saved.ArraySize(); ++i)
                    {
                        const auto& savedLayer = saved.ArrayAt(i);
                        const auto name = savedLayer["layerName"].AsString();
                        if (!name.empty() && layerNames.insert(name).second)
                            task.objectLayers.emplace_back(name, savedLayer);
                    }
                for (const auto& name : task.extraLayerNames)
                    if (!name.empty() && layerNames.insert(name).second)
                        task.objectLayers.emplace_back(name, JsonValue{});
            }
            for (auto& [name, saved] : task.objectLayers)
            {
                if (cancelled()) break;
                auto layer = std::make_unique<TerrainObjectLayer>();
                if (!saved.IsNull()) layer->Deserialize(saved);
                layer->layerName = name;
                if (saved.IsNull() && task.layerGenerator)
                {
                    ObjectLayerContext context;
                    context.cell = task.cell;
                    context.cellsX = result.terrain.cellsX;
                    context.cellsY = result.terrain.cellsY;
                    context.cellWidth = result.terrain.cellWidth;
                    context.cellDepth = result.terrain.cellDepth;
                    context.heights = &result.terrain.heights;
                    context.weights = &result.terrain.weights;
                    context.terrainLayerCount = result.terrain.layers.size();
                    context.field = task.layerField;
                    const size_t before = layer->placements.size();
                    task.layerGenerator(context, name, *layer);
                    if (layer->placements.size() != before)
                    {
                        layer->MarkConfigurationDirty();
                        layer->GetPreparedTiles(4.f);
                    }
                }
                if (!layer->HasLoadedPreparedData()) layer->GetPreparedTiles(4.f);
                result.objectLayers.push_back(std::move(layer));
            }
        }
        catch (...) { result.terrain.heights.clear(); }
        {
            std::lock_guard<std::mutex> lock(m_prepareMutex);
            if (!cancelled() && task.revision == m_prepareRevision)
                m_preparedCells.push_back(std::move(result));
        }
    }
}

int TerrainManager::CommitPrepared(int centerX, int centerY, int radius,
    int uploadBudget)
{
    const int limit = std::clamp(uploadBudget, 0, 64);
    int uploaded = 0;
    const auto commitBudgetStart = std::chrono::steady_clock::now();
    const auto commitBudget = std::chrono::duration<double, std::milli>(
        std::clamp(maxCommitMilliseconds, .1f, 100.f));
    for (; uploaded < limit; )
    {
        // Spread commits over updates: a burst of cells arriving together
        // (fast flight) would otherwise stall one frame for many ms.
        if (uploaded > 0 &&
            std::chrono::steady_clock::now() - commitBudgetStart >= commitBudget) break;
        PreparedCell prepared;
        {
            std::lock_guard<std::mutex> lock(m_prepareMutex);
            if (m_preparedCells.empty()) break;
            const auto inWindow = [&](Cell cell, Cell center) {
                return std::abs(cell.first - center.first) <= radius &&
                    std::abs(cell.second - center.second) <= radius;
            };
            auto ready = std::find_if(m_preparedCells.begin(),
                m_preparedCells.end(), [&](const PreparedCell& candidate) {
                    const bool current = inWindow(candidate.cell, {centerX, centerY});
                    const bool prefetched = m_prefetchCenter &&
                        inWindow(candidate.cell, *m_prefetchCenter);
                    return candidate.revision != m_prepareRevision ||
                        current || !prefetched;
                });
            if (ready == m_preparedCells.end()) break;
            prepared = std::move(*ready);
            m_preparedCells.erase(ready);
            if (prepared.revision != m_prepareRevision) continue;
            const auto found = m_preparingCells.find(prepared.cell);
            if (found != m_preparingCells.end() &&
                found->second == prepared.revision) m_preparingCells.erase(found);
        }
        const Cell cell = prepared.cell;
        if (!Owner || !Owner->GetScene() ||
            Owner->GetScene()->CaptureSceneGeneration() !=
                prepared.sceneGeneration ||
            !HasCell(cell.first, cell.second) ||
            m_loaded.count(cell) ||
            std::abs(cell.first - centerX) > radius ||
            std::abs(cell.second - centerY) > radius ||
            prepared.terrain.heights.empty()) continue;
        const auto commitStart = std::chrono::steady_clock::now();
        auto* object = Owner->GetScene()->AddObject("Terrain cell " +
            std::to_string(cell.first) + "," + std::to_string(cell.second));
        object->runtimeOnly = true;
        object->layer = Engine::Rendering::DetailBudget::Get().FindLayerOrDefault("Terrain");
        Owner->GetScene()->MoveObject(object, Owner,
            Engine::Scene::Scene::ObjectPlacement::AsChild);
        object->transform.position = {
            static_cast<double>(cell.first) * cellsX * cellWidth, 0.0,
            static_cast<double>(cell.second) * cellsY * cellDepth};
        auto* terrain = object->AddComponent<Terrain>();
        if (!terrain->InstallPrepared(std::move(prepared.terrain), nullptr))
        {
            Owner->GetScene()->RemoveObject(object);
            continue;
        }
        if (prepared.cacheHit) ++m_cacheHits;
        m_loaded[cell] = terrain;
        ++m_loadedRevision;
        const auto terrainInstalled = std::chrono::steady_clock::now();
        for (auto& preparedLayer : prepared.objectLayers)
        {
            auto* child = Owner->GetScene()->AddObject(preparedLayer->layerName);
            child->runtimeOnly = true;
            child->layer = Engine::Rendering::DetailBudget::Get().FindLayerOrDefault("Props");
            Owner->GetScene()->SetParentLocal(child, object);
            child->AddComponent<TerrainObjectLayer>()->InstallPrepared(
                std::move(*preparedLayer));
        }
        const auto layersInstalled = std::chrono::steady_clock::now();
        RestoreObjectLayers(cell, *object);
        SetObjectBaseline(cell, *object);
        RestoreCellContent(cell, *object);
        const auto sceneInstalled = std::chrono::steady_clock::now();
        m_lastStreamingTiming.commitTerrainMs += std::chrono::duration<double, std::milli>(
            terrainInstalled - commitStart).count();
        m_lastStreamingTiming.commitLayersMs += std::chrono::duration<double, std::milli>(
            layersInstalled - terrainInstalled).count();
        m_lastStreamingTiming.commitRestoreMs += std::chrono::duration<double, std::milli>(
            sceneInstalled - layersInstalled).count();
        Stitch(cell);
        const auto stitched = std::chrono::steady_clock::now();
        const auto lodInstalled = std::chrono::steady_clock::now();
        terrain->FinalizePreparedGraphics(m_provider);
        const auto graphicsReady = std::chrono::steady_clock::now();
        ConfigureCellPhysics(*object);
        const auto physicsReady = std::chrono::steady_clock::now();
        const auto elapsed = [](auto begin, auto end) {
            return std::chrono::duration<double, std::milli>(end - begin).count();
        };
        m_lastStreamingTiming.commitSceneMs +=
            elapsed(commitStart, sceneInstalled);
        m_lastStreamingTiming.commitStitchMs +=
            elapsed(sceneInstalled, stitched);
        m_lastStreamingTiming.commitLodMs +=
            elapsed(stitched, lodInstalled);
        m_lastStreamingTiming.commitGraphicsMs +=
            elapsed(lodInstalled, graphicsReady);
        m_lastStreamingTiming.commitPhysicsMs +=
            elapsed(graphicsReady, physicsReady);
        ++uploaded;
    }
    return uploaded;
}

std::string TerrainManager::GetCacheFilePath(int x, int y) const
{
    return m_cacheDirectory.empty() ? std::string{} :
        (std::filesystem::path(m_cacheDirectory) /
            std::to_string(m_cacheSignature) /
            (std::to_string(x) + "_" + std::to_string(y) +
                ".terrainmesh")).string();
}

bool TerrainManager::BakeProceduralCell(int x, int y, bool force)
{
    FlushGroundCarving();
    if (!Owner || !Owner->GetScene() || !m_proceduralBuilder ||
        m_cacheDirectory.empty()) return false;
    const auto path = GetCacheFilePath(x, y);
    auto* object = Owner->GetScene()->AddObject("Terrain bake cell");
    object->runtimeOnly = true;
    auto* terrain = object->AddComponent<Terrain>();
    bool result = !force && terrain->LoadCache(path, m_cacheSignature, nullptr);
    if (!result)
    {
        terrain->Resize(cellsX, cellsY, cellWidth, cellDepth);
        m_proceduralBuilder({x, y}, *terrain);
        terrain->OnAfterDeserialize(nullptr);
        result = ReserveCacheWrite(path, *terrain) &&
            terrain->SaveCache(path, m_cacheSignature);
    }
    Owner->GetScene()->RemoveObject(object);
    return result;
}

std::vector<TerrainManager::Cell> TerrainManager::GetCells() const
{
    std::vector<Cell> result;
    for (const auto& [cell, data] : m_cells) result.push_back(cell);
    result.insert(result.end(), m_proceduralCells.begin(), m_proceduralCells.end());
    return result;
}

Terrain* TerrainManager::GetLoadedCell(int x, int y) const
{
    const auto found = m_loaded.find({x, y});
    return found == m_loaded.end() ? nullptr : found->second;
}

bool TerrainManager::SaveEdit(Cell cell, const Terrain& terrain) const
{
    if (cellDataDirectory.empty() || !m_proceduralBuilder) return false;
    Terrain baseline;
    baseline.Resize(cellsX, cellsY, cellWidth, cellDepth);
    m_proceduralBuilder(cell, baseline);
    if (baseline.heights.size() != terrain.heights.size() ||
        baseline.weights.size() != terrain.weights.size() ||
        baseline.layers.size() != terrain.layers.size() ||
        baseline.layers.size() > 6) return false;
    std::error_code error;
    std::filesystem::create_directories(CellDataFolder(), error);
    if (error) return false;
    const auto target = std::filesystem::path(CellDataFolder()) /
        (std::to_string(cell.first) + "_" + std::to_string(cell.second) + ".terrainedit");
    RememberEditFile(cell);
    const auto temporary = target.string() + ".tmp";
    std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
    if (!file) return false;
    const uint64_t magic = 0x31544944454e5254ull; // TRNEDIT1
    // 2 (2026-11-25): erosion entries (index, flow, deposition) after the
    // weights; 3 (same day): none again, erosion no longer kept per vertex;
    // 4 (2026-11-30): lushness entries (index, value) after the weights.
    const uint32_t version = 4;
    const uint32_t x = static_cast<uint32_t>(terrain.cellsX);
    const uint32_t y = static_cast<uint32_t>(terrain.cellsY);
    const uint32_t layerCount = static_cast<uint32_t>(terrain.layers.size());
    uint32_t heightCount = 0, weightCount = 0;
    for (size_t i = 0; i < terrain.heights.size(); ++i)
    {
        heightCount += terrain.heights[i] != baseline.heights[i];
        bool different = false;
        for (size_t layer = 0; layer < layerCount; ++layer)
            different |= terrain.weights[i * layerCount + layer] !=
                baseline.weights[i * layerCount + layer];
        weightCount += different;
    }
    bool valid = WriteBinary(file, magic) && WriteBinary(file, version) &&
        WriteBinary(file, x) && WriteBinary(file, y) &&
        WriteBinary(file, layerCount) && WriteBinary(file, heightCount) &&
        WriteBinary(file, weightCount);
    for (uint32_t i = 0; valid && i < terrain.heights.size(); ++i)
        if (terrain.heights[i] != baseline.heights[i])
            valid = WriteBinary(file, i) && WriteBinary(file, terrain.heights[i]);
    for (uint32_t i = 0; valid && i < terrain.heights.size(); ++i)
    {
        bool different = false;
        for (size_t layer = 0; layer < layerCount; ++layer)
            different |= terrain.weights[i * layerCount + layer] !=
                baseline.weights[i * layerCount + layer];
        if (!different) continue;
        valid = WriteBinary(file, i);
        for (size_t layer = 0; valid && layer < layerCount; ++layer)
            valid = WriteBinary(file, terrain.weights[i * layerCount + layer]);
    }
    // Lushness painted over the baseline's (the paint archive's).
    const auto lushAt = [](const Terrain& source, size_t i) {
        return i < source.lushness.size() ? source.lushness[i] : 0.f;
    };
    uint32_t lushCount = 0;
    for (size_t i = 0; i < terrain.heights.size(); ++i) lushCount += lushAt(terrain, i) != lushAt(baseline, i);
    valid = valid && WriteBinary(file, lushCount);
    for (uint32_t i = 0; valid && i < terrain.heights.size(); ++i)
        if (lushAt(terrain, i) != lushAt(baseline, i))
            valid = WriteBinary(file, i) && WriteBinary(file, lushAt(terrain, i));
    file.close();
    valid &= static_cast<bool>(file);
    bool committed = false;
    if (valid)
    {
        std::filesystem::rename(temporary, target, error);
        if (error)
        {
            error.clear();
            std::filesystem::remove(target, error);
            error.clear();
            std::filesystem::rename(temporary, target, error);
        }
        committed = !error;
    }
    if (!committed) std::filesystem::remove(temporary, error);
    if (committed)
    {
        m_dirtyProceduralEdits.erase(cell);
        RecordEditFile(cell);
    }
    return committed;
}

static bool LoadEditFile(const std::string& path, Terrain& terrain)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    uint64_t magic = 0;
    uint32_t version = 0, x = 0, y = 0, layerCount = 0;
    uint32_t heightCount = 0, weightCount = 0;
    if (!ReadBinary(file, magic) || magic != 0x31544944454e5254ull ||
        !ReadBinary(file, version) || version < 1 || version > 4 ||
        !ReadBinary(file, x) || x != static_cast<uint32_t>(terrain.cellsX) ||
        !ReadBinary(file, y) || y != static_cast<uint32_t>(terrain.cellsY) ||
        !ReadBinary(file, layerCount) || layerCount == 0 ||
        layerCount > terrain.layers.size() ||
        !ReadBinary(file, heightCount) || heightCount > terrain.heights.size() ||
        !ReadBinary(file, weightCount) || weightCount > terrain.heights.size())
        return false;
    auto heights = terrain.heights;
    auto weights = terrain.weights;
    for (uint32_t n = 0; n < heightCount; ++n)
    {
        uint32_t index = 0;
        float value = 0.f;
        if (!ReadBinary(file, index) || index >= heights.size() ||
            !ReadBinary(file, value)) return false;
        heights[index] = value;
    }
    for (uint32_t n = 0; n < weightCount; ++n)
    {
        uint32_t index = 0;
        if (!ReadBinary(file, index) || index >= heights.size()) return false;
        const size_t destination = static_cast<size_t>(index) *
            terrain.layers.size();
        std::fill_n(weights.begin() + destination,
            terrain.layers.size(), 0.f);
        for (uint32_t layer = 0; layer < layerCount; ++layer)
            if (!ReadBinary(file, weights[destination + layer])) return false;
    }
    // Version 2's erosion entries (index, flow, deposition): skipped.
    if (version == 2)
    {
        uint32_t erosionCount = 0;
        if (!ReadBinary(file, erosionCount) || erosionCount > heights.size()) return false;
        file.seekg(static_cast<std::streamoff>(erosionCount) * 12, std::ios::cur);
        if (!file) return false;
    }
    auto lushness = terrain.lushness;
    if (version >= 4)
    {
        uint32_t lushCount = 0;
        if (!ReadBinary(file, lushCount) || lushCount > heights.size()) return false;
        if (lushCount && lushness.size() != heights.size()) lushness.resize(heights.size(), 0.f);
        for (uint32_t n = 0; n < lushCount; ++n)
        {
            uint32_t index = 0;
            float value = 0.f;
            if (!ReadBinary(file, index) || index >= heights.size() || !ReadBinary(file, value)) return false;
            lushness[index] = std::clamp(value, 0.f, 1.f);
        }
    }
    char trailing = 0;
    if (file.read(&trailing, 1) || !file.eof()) return false;
    terrain.heights = std::move(heights);
    terrain.weights = std::move(weights);
    terrain.lushness = std::move(lushness);
    terrain.Rebuild();
    return true;
}

std::string TerrainManager::CellDataFolder() const
{
    return cellDataDirectory.empty() ? std::string{} : ResolveDataFolder(cellDataDirectory);
}

std::string TerrainManager::GetEditFilePath(Cell cell) const
{
    return cellDataDirectory.empty() ? std::string{} :
        (std::filesystem::path(CellDataFolder()) /
            (std::to_string(cell.first) + "_" + std::to_string(cell.second) +
                ".terrainedit")).string();
}

bool TerrainManager::LoadEdit(Cell cell, Terrain& terrain) const
{
    const auto path = GetEditFilePath(cell);
    return !path.empty() && LoadEditFile(path, terrain);
}

void TerrainManager::LoadCell(Cell cell, int lodStride)
{
    FlushGroundCarving();
    if (!Owner || !Owner->GetScene() || !HasCell(cell.first, cell.second) || m_loaded.count(cell)) return;
    const auto saved = m_cells.find(cell);
    if (saved == m_cells.end() && !m_proceduralBuilder &&
        !(Owner->GetScene()->HasStarted() && requireRuntimeBake)) return;
    auto* object = Owner->GetScene()->AddObject("Terrain cell " +
        std::to_string(cell.first) + "," + std::to_string(cell.second));
    object->runtimeOnly = true;
    object->layer = Engine::Rendering::DetailBudget::Get().FindLayerOrDefault("Terrain");
    Owner->GetScene()->MoveObject(object, Owner,
        Engine::Scene::Scene::ObjectPlacement::AsChild);
    object->transform.position = {
        static_cast<double>(cell.first) * cellsX * cellWidth, 0.0,
        static_cast<double>(cell.second) * cellsY * cellDepth};
    auto* terrain = object->AddComponent<Terrain>();
    const auto cachePath = GetCacheFilePath(cell.first, cell.second);
    const std::string bakePath = (m_runtimeBakeActive || requireRuntimeBake) &&
        Owner->GetScene()->HasStarted()
        ? GetRuntimeBakeArchivePath() : std::string{};
    const auto bakeEntry = m_bakeIndex.find(cell);
    bool ready = !bakePath.empty() && bakeEntry != m_bakeIndex.end() &&
        terrain->LoadCacheRange(bakePath, m_cacheSignature, m_provider,
            bakeEntry->second.offset, bakeEntry->second.size);
    if (Owner->GetScene()->HasStarted() &&
        (m_runtimeBakeActive || requireRuntimeBake) && !ready)
    {
        Owner->GetScene()->RemoveObject(object);
        return;
    }
    const bool baked = ready;
    if (ready) ++m_cacheHits;
    if (!ready && saved != m_cells.end()) terrain->Deserialize(saved->second);
    else if (!ready)
    {
        ready = !cachePath.empty() &&
            terrain->LoadCache(cachePath, m_cacheSignature, m_provider);
        if (ready) ++m_cacheHits;
        if (!ready)
        {
            terrain->Resize(cellsX, cellsY, cellWidth, cellDepth);
            try { m_proceduralBuilder(cell, *terrain); }
            catch (const std::exception& error)
            {
                // The height archive was replaced while this scene is open (the
                // terrain generator does it): the cell stays out until a reload.
                if (!std::exchange(m_reportedBuildFailure, true))
                    std::fprintf(stderr, "[TerrainManager] cell %d,%d not loaded: %s\n",
                        cell.first, cell.second, error.what());
                Owner->GetScene()->RemoveObject(object);
                return;
            }
        }
    }
    if (!ready)
    {
        terrain->OnAfterDeserialize(m_provider);
        if (saved == m_cells.end() && ReserveCacheWrite(cachePath, *terrain))
            terrain->SaveCache(cachePath, m_cacheSignature);
    }
    if (!baked && m_editedProcedural.count(cell)) LoadEdit(cell, *terrain);
    m_loaded[cell] = terrain;
    ++m_loadedRevision;
    RestoreObjectLayers(cell, *object);
    SetObjectBaseline(cell, *object);
    RestoreCellContent(cell, *object);
    Stitch(cell);
    ConfigureCellPhysics(*object);
}

int TerrainManager::DesiredLodStride(Cell cell, int centerX, int centerY) const
{
    if (m_editorStreaming) return 1;
    const int distance = std::max(std::abs(cell.first - centerX),
        std::abs(cell.second - centerY));
    int stride = distance <= loadedRadius ? 1 :
        distance <= lod2Radius ? 2 : distance <= lod4Radius ? 4 : 8;    // Match Terrain::SetMeshLodStride: unsupported strides otherwise consume
    // the LOD/upload budget every frame without ever changing the mesh.
    while (stride > 1 && (cellsX < stride || cellsY < stride ||
        cellsX % stride || cellsY % stride)) stride /= 2;
    return stride;
}

int TerrainManager::DesiredPrepareLodStride(Cell cell, int centerX,
    int centerY) const
{
    if (m_prefetchCenter &&
        (std::abs(cell.first - centerX) > loadedRadius ||
            std::abs(cell.second - centerY) > loadedRadius))
        return DesiredLodStride(cell, m_prefetchCenter->first,
            m_prefetchCenter->second);
    return DesiredLodStride(cell, centerX, centerY);
}

void TerrainManager::UnloadCell(Cell cell)
{
    const auto found = m_loaded.find(cell);
    if (found == m_loaded.end()) return;
    DropNearLeaves(cell);   // its children
    Terrain* terrain = found->second;
    // Cell data files (edits, objects) are the editor's: play (a game, a
    // capture) never writes them.
    const bool playing = Owner && Owner->GetScene() && Owner->GetScene()->HasStarted();
    if (playing) m_dirtyProceduralEdits.erase(cell);
    if (!playing && m_editedProcedural.count(cell) && m_dirtyProceduralEdits.count(cell) &&
        !SaveEdit(cell, *terrain))
    {
        m_cells[cell] = terrain->Serialize();
        m_proceduralCells.erase(cell);
        m_editedProcedural.erase(cell);
        m_dirtyProceduralEdits.erase(cell);
    }
    if (!m_proceduralCells.count(cell)) m_cells[cell] = terrain->Serialize();
    auto* object = terrain->Owner;
    if (object && UsesObjectFiles(cell))
    {
        if (playing)
        {
            m_objectBaseline.erase(cell);
            if (!ObjectFileCells().count(cell)) m_objectLayers.erase(cell);
        }
        else
        {
            // Its objects go to its file if they changed; unchanged ones are
            // generated again (or read from its file) next time.
            const auto baseline = m_objectBaseline.find(cell);
            if (baseline != m_objectBaseline.end() && baseline->second != HashCellObjects(*object))
            {
                const JsonValue layers = CollectObjectLayers(*object);
                if (WriteObjectFile(cell, &layers)) InvalidateFarObjectCell(cell);
            }
            m_objectBaseline.erase(cell);
            if (!ObjectFileCells().count(cell)) m_objectLayers.erase(cell);
        }
    }
    else if (object)
    {
        const auto before = m_objectLayers.find(cell);
        const std::string saved = !playing && before != m_objectLayers.end()
            ? Engine::Serialization::AssetWriteBinary(before->second) : std::string();
        CaptureObjectLayers(cell, *object);
        if (const auto after = m_objectLayers.find(cell); !playing && after != m_objectLayers.end() &&
            Engine::Serialization::AssetWriteBinary(after->second) != saved)
            InvalidateFarObjectCell(cell);
    }
    if (object) SaveCellContent(cell, *object);
    for (const auto& content : m_cellContent) content->ForgetCell(cell);
    m_loaded.erase(found);
    ++m_loadedRevision;
    if (object && object->GetScene()) object->GetScene()->RemoveObject(object);
}


}

