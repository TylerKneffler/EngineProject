#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Terrain/Objects/TerrainObjectArchive.h"
#include "Core/Components/Terrain/Objects/TerrainObjectLayer.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Components/Terrain/Objects/TerrainBatchAppearance.h"
#include "Core/Components/Terrain/Volume/VolumeTerrain.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Components/Physics/MeshObjectCollider.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Serialization/SceneSerializer.h"
#include <cstdlib>
#include <cstdio>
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

namespace Engine::Components
{
namespace
{
int StreamingRequestScore(int dx, int dy, int travelX, int travelY)
{
    return 4 * (dx * dx + dy * dy) -
        2 * (dx * std::clamp(travelX, -1, 1) +
            dy * std::clamp(travelY, -1, 1));
}
}

void TerrainManager::UpdateStreaming(int centerX, int centerY)
{
    m_collisionViewerLocal.reset();
    if (manageAuthoredCellColliders)
    { StreamPrefabCells(centerX, centerY); RefreshAuthoredCollisionCells(); RefreshColliderActivation(centerX, centerY); return; }
    if (m_editorStreaming) InvalidatePrepared();
    m_editorStreaming = false;
    m_prefetchCenter.reset();
    StreamCells(centerX, centerY);
}

// Near a cell's edge, the cells past it are prepared too.
void TerrainManager::PrefetchAhead(double cellX, double cellY)
{
    const int centerX = static_cast<int>(std::floor(cellX));
    const int centerY = static_cast<int>(std::floor(cellY));
    const double fractionX = cellX - centerX;
    const double fractionY = cellY - centerY;
    const int aheadX = fractionX >= .875 ? 1 : fractionX < .125 ? -1 : 0;
    const int aheadY = fractionY >= .875 ? 1 : fractionY < .125 ? -1 : 0;
    m_prefetchCenter = asyncStreaming && prefetchAdjacentCells && (aheadX || aheadY)
        ? std::optional<Cell>{{centerX + aheadX, centerY + aheadY}}
        : std::nullopt;
}

void TerrainManager::UpdateStreamingAtPosition(
    const glm::dvec3& worldPosition)
{
    if (!Owner) return;
    if (manageAuthoredCellColliders)
    { UpdateColliderStreamingAtPosition(worldPosition); return; }
    const glm::dvec3 local = glm::dvec3(
        glm::inverse(Owner->transform.GetWorldMatrixD()) *
        glm::dvec4(worldPosition, 1.0));
    const double spanX = static_cast<double>(cellsX) * cellWidth;
    const double spanY = static_cast<double>(cellsY) * cellDepth;
    if (spanX <= 0.0 || spanY <= 0.0) return;
    m_collisionViewerLocal = local;
    const double cellX = local.x / spanX;
    const double cellY = local.z / spanY;
    const int centerX = static_cast<int>(std::floor(cellX));
    const int centerY = static_cast<int>(std::floor(cellY));
    PrefetchAhead(cellX, cellY);
    if (m_editorStreaming) InvalidatePrepared();
    m_editorStreaming = false;
    using StreamClock = std::chrono::steady_clock;
    static const bool partLog = std::getenv("ENGINE_UPDATE_TYPE_LOG") != nullptr;
    const auto p0 = StreamClock::now();
    StreamCells(centerX, centerY);
    const auto p1 = StreamClock::now();
    CheckTerrainField();
    const auto farObjectsStart = StreamClock::now();
    UpdateNearObjects();
    const auto p3 = StreamClock::now();
    UpdateFarObjects(centerX, centerY);
    m_lastStreamingTiming.farObjectsMs = std::chrono::duration<double, std::milli>(
        StreamClock::now() - farObjectsStart).count();
    if (partLog)
    {
        const auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
        const auto end = StreamClock::now();
        if (ms(p0, end) > 5.0)
            std::printf("[TerrainUpdate] stream cells %.1f, field %.1f, near objects %.1f, far objects %.1f ms\n",
                ms(p0, p1), ms(p1, farObjectsStart), ms(farObjectsStart, p3), ms(p3, end));
    }
}

// Distant cover (G1): the first loaded cell with a published cover.
void TerrainManager::UpdateDistantCover()
{
    DistantCover cover;
    for (const auto& [cell, terrain] : m_loaded)
        if (terrain && terrain->groundCover.strength > 0.f && terrain->groundCover.layerMask)
        {
            cover.color = terrain->groundCover.color;
            cover.strength = terrain->groundCover.strength;
            cover.rootShade = terrain->groundCover.rootShade;
            cover.layerMask = terrain->groundCover.layerMask;
            break;
        }
    // Keep the last known cover while no loaded cell publishes one
    // (between streams), so the distant grass does not blink.
    if (cover.strength > 0.f) m_distantCover = cover;
}

void TerrainManager::UpdateEditorStreaming(const glm::dvec3& worldPosition,
    const Camera* camera, int viewportHeight, float aspect)
{
    if (!Owner || !Owner->GetScene() || Owner->GetScene()->HasStarted()) return;
    const glm::dvec3 local = glm::dvec3(
        glm::inverse(Owner->transform.GetWorldMatrixD()) *
        glm::dvec4(worldPosition, 1.0));
    const double spanX = static_cast<double>(cellsX) * cellWidth;
    const double spanZ = static_cast<double>(cellsY) * cellDepth;
    if (spanX <= 0.0 || spanZ <= 0.0) return;
    if (!m_editorStreaming) InvalidatePrepared();
    m_editorStreaming = true;
    if (m_groundOverlay) m_groundOverlay->UpdateEditor();
    UpdateNearObjects();
    m_prefetchCenter.reset();
    if (!EditorCellsOnly()) PrefetchAhead(local.x / spanX, local.z / spanZ);
    const int centerX = static_cast<int>(std::floor(local.x / spanX));
    const int centerY = static_cast<int>(std::floor(local.z / spanZ));
    if (manageAuthoredCellColliders)
    {
        m_collisionViewerLocal = local;
        StreamPrefabCells(centerX, centerY);
        RefreshAuthoredCollisionCells();
        RefreshColliderActivation(centerX, centerY);
        return;
    }
    StreamCells(centerX, centerY);
    UpdateFarObjects(centerX, centerY);
    UpdateDistantCover();
    UpdateArchiveMap(nullptr);
    if (m_farEnabled) UpdateFarTerrain(centerX, centerY, camera,
        viewportHeight, aspect);
    // Edit mode runs no component Update, so the cells' volumes never chose
    // finer levels as the scene view's camera came near: they choose here,
    // from the editor camera (VolumeTerrain::Update reads it when the scene
    // is not playing).
    VolumeTerrain::AdvanceEditorFrame();
    // From the scene's list: the cells' whole object tree was searched for them each frame.
    for (auto* volume : Owner->GetScene()->GetComponents<VolumeTerrain>())
    {
        const auto* parent = volume->Owner ? volume->Owner->Parent : nullptr;
        while (parent && parent != Owner) parent = parent->Parent;
        if (parent && volume->Owner->IsEnabledInHierarchy()) volume->Update();
    }
}

bool TerrainManager::TryGetHeightAtWorldPosition(
    const glm::dvec3& worldPosition, double& height) const
{
    if (!Owner || cellsX <= 0 || cellsY <= 0 ||
        cellWidth <= 0.f || cellDepth <= 0.f)
        return false;
    const glm::dvec3 local = glm::dvec3(
        glm::inverse(Owner->transform.GetWorldMatrixD()) *
        glm::dvec4(worldPosition, 1.0));
    const double spanX = static_cast<double>(cellsX) * cellWidth;
    const double spanZ = static_cast<double>(cellsY) * cellDepth;
    if (spanX <= 0.0 || spanZ <= 0.0)
        return false;
    const int cellX = static_cast<int>(std::floor(local.x / spanX));
    const int cellY = static_cast<int>(std::floor(local.z / spanZ));
    const Terrain* terrain = GetLoadedCell(cellX, cellY);
    if (!terrain || terrain->heights.size() !=
        static_cast<size_t>(cellsX + 1) * (cellsY + 1))
        return false;
    // Where volume edits reach the cell (a crater, an arch), the field's
    // surface: the first ground below a point a step above the query (under
    // an arch, the ground there, not the arch top), else the top surface.
    if (const auto& field = m_terrainField; field && field->HasEdits({cellX, cellY}))
    {
        auto surface = field->SurfaceAt(static_cast<float>(local.x),
            static_cast<float>(local.z), static_cast<float>(local.y) + 2.f);
        if (!surface) surface = field->SurfaceAt(static_cast<float>(local.x), static_cast<float>(local.z));
        if (surface)
        {
            height = (Owner->transform.GetWorldMatrixD() *
                glm::dvec4(local.x, surface->height, local.z, 1.0)).y;
            return std::isfinite(height);
        }
    }
    const double cellLocalX = local.x - static_cast<double>(cellX) * spanX;
    const double cellLocalZ = local.z - static_cast<double>(cellY) * spanZ;
    const double sampleX = std::clamp(cellLocalX /
        static_cast<double>(cellWidth), 0.0, static_cast<double>(cellsX));
    const double sampleZ = std::clamp(cellLocalZ /
        static_cast<double>(cellDepth), 0.0, static_cast<double>(cellsY));
    const int x0 = std::clamp(static_cast<int>(std::floor(sampleX)), 0, cellsX);
    const int z0 = std::clamp(static_cast<int>(std::floor(sampleZ)), 0, cellsY);
    const int x1 = std::min(cellsX, x0 + 1);
    const int z1 = std::min(cellsY, z0 + 1);
    const double tx = sampleX - static_cast<double>(x0);
    const double tz = sampleZ - static_cast<double>(z0);
    const auto sample = [&](int x, int z) {
        const size_t index = static_cast<size_t>(z) *
            static_cast<size_t>(cellsX + 1) + static_cast<size_t>(x);
        return static_cast<double>(terrain->heights[index]);
    };
    const double h00 = sample(x0, z0);
    const double h10 = sample(x1, z0);
    const double h01 = sample(x0, z1);
    const double h11 = sample(x1, z1);
    const double hx0 = h00 + (h10 - h00) * tx;
    const double hx1 = h01 + (h11 - h01) * tx;
    const double localHeight = hx0 + (hx1 - hx0) * tz;
    const glm::dvec4 world = Owner->transform.GetWorldMatrixD() *
        glm::dvec4(local.x, localHeight, local.z, 1.0);
    height = world.y;
    return std::isfinite(height);
}

void TerrainManager::StreamCells(int centerX, int centerY, int initialRadius)
{
    using ProfileClock = std::chrono::steady_clock;
    const auto profileStart = ProfileClock::now();
    auto phaseStart = profileStart;
    const auto record = [&](double& destination) {
        const auto now = ProfileClock::now();
        destination = std::chrono::duration<double, std::milli>(
            now - phaseStart).count();
        phaseStart = now;
    };
    m_lastStreamingTiming = {};
    UpdateGroundCarving();
    const auto* scene = Owner ? Owner->GetScene() : nullptr;
    const bool runtimeBudget = scene && scene->HasStarted();
    if (runtimeBudget && m_uploadBudgetFrame != scene->GetFrameIndex())
    {
        m_uploadBudgetFrame = scene->GetFrameIndex();
        m_nearFrameUploads = 0;
        m_farFrameUploads = 0;
    }
    const int frameCapacity = std::clamp(maxUploadsPerUpdate, 1, 64);
    const size_t alreadyUploaded = m_nearFrameUploads + m_farFrameUploads;
    const int frameRemaining = runtimeBudget ? static_cast<int>(
        alreadyUploaded < static_cast<size_t>(frameCapacity)
            ? frameCapacity - alreadyUploaded : 0) : frameCapacity;
    const uint64_t batchesBefore = m_renderBatchUploadCount;
    for (auto it = m_loaded.begin(); it != m_loaded.end(); )
    {
        Terrain* terrain = it->second;
        if (!terrain || !terrain->Owner || !terrain->Owner->GetScene())
        {
            it = m_loaded.erase(it);
            ++m_loadedRevision;
            continue;
        }
        ++it;
    }
    const int radius = initialRadius >= 0 ? std::clamp(initialRadius, 0, 32) :
        m_editorStreaming ? std::clamp(editorRadius, 0, 32) :
        std::clamp(m_farEnabled && !m_farHeights.empty() ? loadedRadius :
            std::max(loadedRadius, farRadius), 0, 32);
    const auto farCovers = [&](Cell cell) {
        // A shown distant volume node over the cell (TerrainManagerFarVolume),
        // fully faded in: not one still fading in under a set cross-fade
        // (refusing every cell while any fade ran kept cells from unloading
        // at all when flying, as swaps follow one another).
        // Keys are in sub-cell units (FarUnitsPerCell): every unit of the
        // cell must lie in such a node.
        const auto unitCovered = [&](int ux, int uz) {
            // Not a near leaf: it is the cell's child and goes with it.
            for (const auto& key : m_farShown)
                if (!key.nearShaded && key.ContainsUnit(ux, uz) &&
                    !(m_farFading && std::find(m_farFadeIn.begin(), m_farFadeIn.end(), key) != m_farFadeIn.end()))
                    if (const auto found = m_farNodes.find(key); found != m_farNodes.end() &&
                        found->second.object && found->second.object->enabled)
                        return true;
            return false;
        };
        for (int uz = 0; uz < FarUnitsPerCell; ++uz)
            for (int ux = 0; ux < FarUnitsPerCell; ++ux)
                if (!unitCovered(cell.first * FarUnitsPerCell + ux, cell.second * FarUnitsPerCell + uz)) return false;
        return true;
    };
    const auto wanted = [&](Cell cell) {
        const auto inside = [&](Cell center) {
            return std::abs(cell.first - center.first) <= radius &&
                std::abs(cell.second - center.second) <= radius;
        };
        return inside({centerX, centerY}) ||
            (m_prefetchCenter && inside(*m_prefetchCenter));
    };
    const Cell travel{m_haveLastCenter ? centerX - m_lastCenter.first : 0,
        m_haveLastCenter ? centerY - m_lastCenter.second : 0};
    m_lastCenter = {centerX, centerY};
    m_haveLastCenter = true;
    record(m_lastStreamingTiming.housekeepingMs);
    if (asyncStreaming)
    {
        StartPrepareWorker();
        std::lock_guard<std::mutex> lock(m_prepareMutex);
        for (auto it = m_prepareQueue.begin(); it != m_prepareQueue.end(); )
        {
            const Cell cell = it->cell;
            if (!wanted(cell) ||
                !HasCell(cell.first, cell.second))
            {
                m_preparingCells.erase(cell);
                it = m_prepareQueue.erase(it);
            }
            else
            {
                it->lodStride = DesiredPrepareLodStride(cell, centerX, centerY);
                ++it;
            }
        }
        const auto score = [&](Cell cell) {
            const int dx = cell.first - centerX, dy = cell.second - centerY;
            return StreamingRequestScore(dx, dy, travel.first, travel.second);
        };
        std::sort(m_prepareQueue.begin(), m_prepareQueue.end(),
            [&](const PrepareTask& a, const PrepareTask& b) {
                const int da = score(a.cell), db = score(b.cell);
                return da == db ? a.cell < b.cell : da < db;
            });
    }
    record(m_lastStreamingTiming.queueMs);
    int unloaded = 0;
    // Unload past the margin (unloadMarginCells): load and unload distances differ.
    const std::set<Cell> editCells = PlacementEditCells();
    const int keep = radius + (initialRadius >= 0 || EditorCellsOnly() ? 0 :
        std::clamp(unloadMarginCells, 0, 8));
    for (auto it = m_loaded.begin(); it != m_loaded.end() &&
        unloaded < std::clamp(maxUnloadsPerUpdate, 1, 64); )
    {
        const Cell cell = it->first;
        ++it;
        if ((std::abs(cell.first - centerX) > keep ||
            std::abs(cell.second - centerY) > keep) && !editCells.count(cell) &&
            (!m_farEnabled || farCovers(cell)))
        {
            UnloadCell(cell);
            ++unloaded;
        }
    }
    record(m_lastStreamingTiming.unloadMs);
    std::vector<Cell> pending;
    const int minX = std::min(centerX,
        m_prefetchCenter ? m_prefetchCenter->first : centerX) - radius;
    const int maxX = std::max(centerX,
        m_prefetchCenter ? m_prefetchCenter->first : centerX) + radius;
    const int minY = std::min(centerY,
        m_prefetchCenter ? m_prefetchCenter->second : centerY) - radius;
    const int maxY = std::max(centerY,
        m_prefetchCenter ? m_prefetchCenter->second : centerY) + radius;
    for (int y = minY; y <= maxY; ++y)
        for (int x = minX; x <= maxX; ++x)
            if (wanted({x, y}) && HasCell(x, y) && !GetLoadedCell(x, y) &&
                (!asyncStreaming || !m_preparingCells.count({x, y})))
                pending.emplace_back(x, y);
    const auto inCurrentWindow = [&](Cell cell) {
        return std::abs(cell.first - centerX) <= radius &&
            std::abs(cell.second - centerY) <= radius;
    };
    // Prefetch-only cells rank after every cell of the current window: their
    // results park until the viewer crosses into them, so scheduling them
    // first could leave the window's corners waiting indefinitely.
    const auto priority = [&](Cell cell) {
        const int dx = cell.first - centerX, dy = cell.second - centerY;
        return StreamingRequestScore(dx, dy, travel.first, travel.second) +
            (inCurrentWindow(cell) ? 0 : 1 << 20);
    };
    std::sort(pending.begin(), pending.end(), [&](Cell a, Cell b) {
        const int da = priority(a), db = priority(b);
        return da == db ? a < b : da < db;
    });
    record(m_lastStreamingTiming.candidatesMs);
    int loaded = 0;
    // Settled windows have no load requests; avoid walking all resident
    // meshes and locking both worker queues for a budget we will not use.
    const auto beforeLoads = pending.empty() ? MemoryUsage{} : GetMemoryUsage(false);
    const bool memoryFull =
        beforeLoads.CellCpuBytes() >= (static_cast<uint64_t>(std::max(1, cpuBudgetMiB)) << 20) ||
        beforeLoads.CellGpuBytes() >= (static_cast<uint64_t>(std::max(1, gpuBudgetMiB)) << 20);
    // Finished prefetch results waiting outside the current window do not
    // occupy worker slots, so they must not count against maxPreparedCells.
    size_t parkedPrefetches = 0;
    if (asyncStreaming && !pending.empty())
    {
        std::lock_guard<std::mutex> lock(m_prepareMutex);
        for (const auto& prepared : m_preparedCells)
            if (prepared.revision == m_prepareRevision &&
                !inCurrentWindow(prepared.cell) &&
                m_preparingCells.count(prepared.cell)) ++parkedPrefetches;
    }
    for (Cell cell : pending)
    {
        if (loaded >= std::clamp(maxLoadsPerUpdate, 1, 64)) break;
        if (runtimeBudget && !asyncStreaming && loaded >= frameRemaining) break;
        if (memoryFull) break;
        if (asyncStreaming)
        {
            if (m_preparingCells.size() >= parkedPrefetches +
                static_cast<size_t>(std::clamp(maxPreparedCells, 1, 64))) break;
            PrepareTask task;
            task.cell = cell;
            task.revision = m_prepareRevision;
            task.scene = Owner->GetScene();
            task.sceneGeneration = task.scene->CaptureSceneGeneration();
            task.cacheSignature = m_cacheSignature;
            task.cellsX = cellsX; task.cellsY = cellsY;
            task.cellWidth = cellWidth; task.cellDepth = cellDepth;
            task.lodStride = DesiredPrepareLodStride(cell, centerX, centerY);
            const auto saved = m_cells.find(cell);
            task.hasSaved = saved != m_cells.end();
            if (task.hasSaved) task.saved = saved->second;
            task.builder = m_proceduralBuilder;
            task.layerGenerator = m_objectLayerGenerator;
            if (task.layerGenerator && !task.hasSaved)
                if (auto field = GetTerrainField(); field && field->HasEdits(cell))
                    task.layerField = std::move(field);
            if (!task.hasSaved && !task.builder &&
                !(Owner->GetScene()->HasStarted() && requireRuntimeBake)) continue;
            task.cachePath = GetCacheFilePath(cell.first, cell.second);
            if ((m_runtimeBakeActive || requireRuntimeBake) &&
                Owner->GetScene()->HasStarted())
            {
                task.bakePath = GetRuntimeBakeArchivePath();
                if (const auto found = m_bakeIndex.find(cell);
                    found != m_bakeIndex.end())
                {
                    task.bakeOffset = found->second.offset;
                    task.bakeSize = found->second.size;
                }
            }
            task.requireBake = Owner->GetScene()->HasStarted() &&
                (m_runtimeBakeActive || requireRuntimeBake);
            task.edited = m_editedProcedural.count(cell) != 0;
            task.editPath = GetEditFilePath(cell);
            std::set<std::string> layerNames;
            // Archive-only cells are read by the worker (as the far blocks' jobs do).
            const bool archiveOnly = !m_objectLayers.count(cell) &&
                !(UsesObjectFiles(cell) && ObjectFileCells().count(cell)) && m_proceduralCells.count(cell);
            if (auto archive = archiveOnly ? GetObjectArchive() : nullptr; archive && archive->Covers(cell))
            {
                task.layerArchive = std::move(archive);
                task.extraLayerNames = m_objectLayerNames;
            }
            else
            {
                if (JsonValue saved; GetSavedObjectLayers(cell, saved))
                    for (size_t i = 0; i < saved.ArraySize(); ++i)
                    {
                        const auto& savedLayer = saved.ArrayAt(i);
                        const auto name = savedLayer["layerName"].AsString();
                        if (!name.empty() && layerNames.insert(name).second)
                            task.objectLayers.emplace_back(name, savedLayer);
                    }
                for (const auto& name : m_objectLayerNames)
                    if (!name.empty() && layerNames.insert(name).second)
                        task.objectLayers.emplace_back(name, JsonValue{});
            }
            {
                std::lock_guard<std::mutex> lock(m_prepareMutex);
                m_prepareQueue.push_back(std::move(task));
            }
            m_preparingCells[cell] = m_prepareRevision;
            m_prepareWake.notify_one();
            ++loaded;
        }
        else
        {
            LoadCell(cell, DesiredLodStride(cell, centerX, centerY));
            if (GetLoadedCell(cell.first, cell.second)) ++loaded;
        }
    }
    m_lastStreamingTiming.scheduledCells = loaded;
    record(m_lastStreamingTiming.loadOrScheduleMs);
    // Cells draw as volumes with their own levels (VolumeTerrain): there is
    // no height-grid mesh to re-stride.
    const int changed = 0;
    const int uploadCapacity = runtimeBudget
        ? std::max(0, frameRemaining - (asyncStreaming ? 0 : loaded))
        : std::clamp(maxUploadsPerUpdate, 1, 64);
    m_lastStreamingTiming.changedLods = changed;
    record(m_lastStreamingTiming.lodMs);
    int batchUploads = runtimeBudget
        ? std::max(0, uploadCapacity - changed) : 8;
    int preparedUploads = 0;
    if (asyncStreaming)
    {
        if (!runtimeBudget)
            batchUploads = std::max(0, uploadCapacity - changed);
        const int preparedBudget = batchUploads > 0
            ? std::min(batchUploads, std::max(1,
                batchUploads))
            : 0;
        preparedUploads = CommitPrepared(centerX, centerY, radius,
            preparedBudget);
        batchUploads -= preparedUploads;
    }
    m_lastStreamingTiming.committedCells = preparedUploads;
    record(m_lastStreamingTiming.commitMs);
    RefreshColliderActivation(centerX, centerY);
    record(m_lastStreamingTiming.colliderActivationMs);
    RefreshRenderBatches(batchUploads, centerX, centerY, radius);
    record(m_lastStreamingTiming.batchRefreshMs);
    if (runtimeBudget)
        m_nearFrameUploads += changed + preparedUploads +
            (asyncStreaming ? 0 : loaded) +
            static_cast<size_t>(m_renderBatchUploadCount - batchesBefore);
    TrimMemoryBudget(centerX, centerY);
    record(m_lastStreamingTiming.memoryTrimMs);
    m_lastStreamingTiming.totalMs =
        std::chrono::duration<double, std::milli>(
            phaseStart - profileStart).count();
}

int TerrainManager::KeptRadius() const
{
    return EditorCellsOnly() ? FullDetailRadius()
        : std::clamp(FullDetailRadius() + std::clamp(unloadMarginCells, 0, 8), 0, 32);
}

Engine::Core::Object* TerrainManager::StreamingViewer() const
{
    if (!Owner) return nullptr;
    if (viewerFollowsGameCamera)
        if (auto* scene = Owner->GetScene())
            if (const auto* camera = scene->FindGameCamera(); camera && camera->Owner)
                return camera->Owner;
    return viewerObjectName.empty() ? nullptr : Owner->FindObjectInSceneByName(viewerObjectName);
}

bool TerrainManager::IsReadyForPlay() const
{
    const auto* viewer = StreamingViewer();
    if (!viewer || !Owner) return true;
    const double spanX = cellsX * static_cast<double>(cellWidth), spanZ = cellsY * static_cast<double>(cellDepth);
    if (spanX <= 0.0 || spanZ <= 0.0) return true;
    const glm::dvec3 local = glm::dvec3(glm::inverse(Owner->transform.GetWorldMatrixD()) *
        glm::dvec4(viewer->transform.GetWorldPositionD(), 1.0));
    const int cx = int(std::floor(local.x / spanX)), cz = int(std::floor(local.z / spanZ));
    // The cells around the viewer (3 x 3): all loadedRadius rings took 20-60 s
    // to prepare their trees; the outer ones stream in with their handover
    // fades once play has started.
    const int radius = std::clamp(loadedRadius, 0, 1);
    for (int z = cz - radius; z <= cz + radius; ++z)
        for (int x = cx - radius; x <= cx + radius; ++x)
        {
            // Cells the world does not have (past its edge, or a review
            // scene's handful) never load: nothing to wait for.
            if (!HasCell(x, z)) continue;
            const auto found = m_loaded.find({x, z});
            if (found == m_loaded.end() || !found->second) { m_notReadyReason = "cell not loaded"; return false; }
            if (!NearObjectsReady({x, z}, *found->second)) { m_notReadyReason = "near objects"; return false; }
            if (const auto* owner = found->second->Owner)
                if (const auto* volume = owner->GetComponent<VolumeTerrain>(); volume && !volume->ChunksReady())
                { m_notReadyReason = "terrain meshes"; return false; }
        }
    if (!GetFarObjectStatus().settled) { m_notReadyReason = "far objects"; return false; }
    if (m_farFading) { m_notReadyReason = "far terrain fading"; return false; }
    if (m_farWanted != m_farShown || m_farSelectionJob.valid()) { m_notReadyReason = "far terrain set"; return false; }
    m_notReadyReason = "";
    return true;
}

std::string TerrainManager::EditorLoadingStatus() const
{
    const double spanX = cellsX * static_cast<double>(cellWidth), spanZ = cellsY * static_cast<double>(cellDepth);
    // Authored cells come with the scene, not from the streamed cells below.
    if (!m_editorStreaming || !Owner || !Owner->GetScene() || manageAuthoredCellColliders ||
        spanX <= 0.0 || spanZ <= 0.0) return {};
    const glm::dvec3 local = glm::dvec3(glm::inverse(Owner->transform.GetWorldMatrixD()) *
        glm::dvec4(Owner->GetScene()->editorCamera.transform.GetWorldPositionD(), 1.0));
    const int cx = int(std::floor(local.x / spanX)), cz = int(std::floor(local.z / spanZ));
    const int radius = FullDetailRadius();
    int total = 0, missing = 0, objects = 0, meshes = 0, fading = 0;
    for (int z = cz - radius; z <= cz + radius; ++z)
        for (int x = cx - radius; x <= cx + radius; ++x)
        {
            if (!HasCell(x, z)) continue;
            ++total;
            const auto found = m_loaded.find({x, z});
            if (found == m_loaded.end() || !found->second) { ++missing; continue; }
            const auto* owner = found->second->Owner;
            const auto* volume = owner ? owner->GetComponent<VolumeTerrain>() : nullptr;
            if (volume && !volume->ChunksReady()) ++meshes;
            else if (!NearObjectsReady({x, z}, *found->second)) ++objects;
            else if (m_handoverStart.count({x, z})) ++fading;
        }
    const auto cells = [total](int left, const char* what) {
        return std::string(what) + ", " + std::to_string(left) + " of " + std::to_string(total) + " cells left"; };
    if (missing) return cells(missing, "terrain");
    if (meshes) return cells(meshes, "terrain meshes");
    if (objects) return cells(objects, "near objects");
    if (const auto distant = GetFarObjectStatus(); !distant.settled)
        return "far objects, " + std::to_string(distant.queuedCells + distant.pendingCells) + " cells and " +
            std::to_string(distant.preparingBlocks) + " blocks left";
    if (fading) return cells(fading, "near objects fading in");
    if (m_farFading || m_farWanted != m_farShown || m_farSelectionJob.valid()) return "far terrain";
    return {};
}

void TerrainManager::Update()
{
    if (!Owner) return;
    // Streams cells, objects and meshes. A frame still recording beside this
    // update (pipelined frame, todo.md B1) is past its front half: it reads
    // the meshes' render states (buffers, instance data and blocks held by
    // its packet), the handover grid and terrain parameters from its packet,
    // and objects this update adds or removes change only at the commit
    // (fenced). So no wait here; the probe lists it (ENGINE_PIPELINE_FENCE_LOG).
    if (auto* scene = Owner->GetScene()) scene->ProbeRenderReaders("TerrainManager::Update");
    // View distance A/B runs: ENGINE_TERRAIN_LOADED_RADIUS=<cells> (full
    // detail) and ENGINE_FAR_CANOPY_DISTANCE=<m> (real trees before the
    // painted canopy) override the scene's values.
    {
        static const int forcedLoaded = [] {
            const char* value = std::getenv("ENGINE_TERRAIN_LOADED_RADIUS");
            return value && value[0] ? std::clamp(std::atoi(value), 0, 32) : -1; }();
        static const float forcedCanopy = [] {
            const char* value = std::getenv("ENGINE_FAR_CANOPY_DISTANCE");
            return value && value[0] ? std::max(0.f, float(std::atof(value))) : -1.f; }();
        if (forcedLoaded >= 0) loadedRadius = forcedLoaded;
        if (forcedCanopy >= 0.f) farCanopyDistance = forcedCanopy;
    }
    auto* viewer = StreamingViewer();
    if (!viewer) return;
    if (manageAuthoredCellColliders)
        UpdateColliderStreamingAtPosition(viewer->transform.GetWorldPositionD());
    else UpdateStreamingAtPosition(viewer->transform.GetWorldPositionD());
    SyncCollisionCuts();   // building pads into the loaded cells' collision chunks
    SyncHiddenObjects();   // placed objects in open road cuts not drawn
    UpdateDistantCover();
    {
        static const bool partLog = std::getenv("ENGINE_UPDATE_TYPE_LOG") != nullptr;
        const auto start = std::chrono::steady_clock::now();
        UpdateArchiveMap(viewer);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        if (partLog && ms > 2.0) std::printf("[TerrainUpdate] archive map %.1f ms\n", ms);
    }
}

void TerrainManager::Start()
{
    if (manageAuthoredCellColliders)
    {
        m_authoredCollisionRevision = 0;
        RefreshAuthoredCollisionCells();
        m_startingPrefabCells = true;
        Update();
        m_startingPrefabCells = false;
        return;
    }
    m_runtimeBakeActive = false;
    m_bakeIndex.clear();
    if (runtimeBakeDirectory.empty())
    {
        m_bakeStatus = requireRuntimeBake ?
            "Runtime bake required; set a bake directory and bake terrain" :
            "No runtime bake directory; using source terrain";
    }
    else
    {
        m_runtimeBakeActive = ReadRuntimeBakeIndex(
            GetRuntimeBakeArchivePath(), m_bakeIndex);
        if (!m_runtimeBakeActive) m_bakeIndex.clear();
        m_bakeStatus = m_runtimeBakeActive ? "Runtime terrain bake active" :
            requireRuntimeBake ? "Runtime bake required; use Bake all terrain cells" :
            "No complete runtime bake; using source terrain";
    }
    InvalidatePrepared();
    for (auto it = m_loaded.begin(); it != m_loaded.end(); )
    {
        const Cell cell = it->first;
        ++it;
        UnloadCell(cell);
    }
    for (auto& [group, batch] : m_renderBatches)
        if (Owner && Owner->GetScene()) Owner->GetScene()->RemoveObject(batch.object);
    m_renderBatches.clear();
    m_haveLastCenter = false;
}

}
