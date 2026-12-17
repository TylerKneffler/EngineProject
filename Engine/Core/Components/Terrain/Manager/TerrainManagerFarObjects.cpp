#include "Core/Rendering/Lod/CellHandover.h"
#include "Core/Components/Terrain/TerrainEvents.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Terrain/Objects/TerrainObjectLayer.h"
#include "Core/Components/Terrain/Editing/TerrainPlacementHandle.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Terrain/Objects/TerrainObjectArchive.h"
#include "Core/Components/Terrain/Data/TerrainSurfaceSample.h"
#include "Core/Scene/Object.h"
#include "Core/Rendering/Lod/DetailBudget.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/PrefabLod.h"
#include "Core/Components/Mesh/Impostor.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <algorithm>
#include <climits>
#include <map>
#include <cmath>
#include <thread>
#include <filesystem>
#include <mutex>

// Far objects: the trees (and other LOD-chained placements) of cells beyond
// the loaded window, drawn as their last LOD level only. Cells are computed
// once on background threads (terrain heights and paint, then the object
// layers' saved or generated placements) and cached. On the main thread they
// are grouped into blocks of farObjectBlockCells^2 cells, each one
// TerrainObjectLayer that the prefab instancer turns into a few instanced
// draws. A block leaves out cells that are loaded at full detail, so near
// and far representations never overlap.
namespace Engine::Components
{
namespace
{
using Cell = TerrainManager::Cell;
using JsonValue = Engine::Serialization::JsonValue;

struct FarObjectInputs
{
    int cellsX = 0, cellsY = 0;
    float cellWidth = 1.f, cellDepth = 1.f;
    std::function<void(Cell, Terrain&)> builder;
    TerrainManager::ObjectLayerGenerator generator;
    std::vector<std::string> layerNames;
    // Distance the loaded cells reach; far cells all lie beyond it.
    float nearReach = 0.f;
    // Move placements onto the far tiles' two-triangle cells. Off when far
    // cells draw their own heights (TerrainManager::farCellDetailPixels).
    bool snapToFarSurface = true;
    // TerrainManager::farObjectMeshes: placements keep their own asset (the
    // whole chain) instead of their last level.
    bool keepMeshes = false;
    // Ground queries of cells volume edits reach (ObjectLayerContext::field).
    std::shared_ptr<const TerrainField> field;
    // Far impostor distance by layer name from the manager's layer settings
    // (0: off); layers without settings use their own (farImpostors).
    std::map<std::string, float> impostorLayers;
};

// ENGINE_FAR_OBJECT_SURFACE=0 keeps far placements on full-detail heights.
bool FarObjectSurfaceSnap()
{
    static const bool enabled = [] {
        const char* value = std::getenv("ENGINE_FAR_OBJECT_SURFACE");
        return !(value && value[0] == '0');
    }();
    return enabled;
}

// Far blocks draw where far tiles do. At their finest level a far tile is two
// triangles per cell between the cell's corner heights (the far grid holds
// each cell's full-detail corners; TerrainFarLodEdges splits each quad along
// (x+1, y)-(x, y+1)). Placements are generated on the full-detail surface, so
// a tree in a valley floated over the far terrain's chord and one on a ridge
// sank into it. Moves each placement by (far surface - full surface) at its
// root. Coarser far levels further out leave a residue within their screen
// error.
void SnapToFarSurface(const Terrain& terrain, std::vector<TerrainObjectLayer::Placement>& placements)
{
    const int columns = terrain.cellsX, rows = terrain.cellsY;
    if (columns <= 0 || rows <= 0 ||
        terrain.heights.size() != static_cast<size_t>(columns + 1) * (rows + 1)) return;
    const float width = columns * terrain.cellWidth, depth = rows * terrain.cellDepth;
    const float h00 = terrain.heights.front();
    const float h10 = terrain.heights[static_cast<size_t>(columns)];
    const float h01 = terrain.heights[static_cast<size_t>(rows) * (columns + 1)];
    const float h11 = terrain.heights.back();
    for (auto& placement : placements)
    {
        const float x = std::clamp(placement.position.x, 0.f, width);
        const float z = std::clamp(placement.position.z, 0.f, depth);
        float full = 0.f;
        if (!SampleTerrainSurface(terrain.heights, columns, rows, terrain.cellWidth,
                terrain.cellDepth, x, z, full, nullptr)) continue;
        const float u = x / width, v = z / depth;
        const float farHeight = u + v <= 1.f
            ? h00 + u * (h10 - h00) + v * (h01 - h00)
            : h11 + (1.f - u) * (h01 - h11) + (1.f - v) * (h10 - h11);
        placement.position.y += farHeight - full;
    }
}

struct FarCellInput
{
    Cell cell;
    bool hasSavedTerrain = false;
    JsonValue savedTerrain;
    JsonValue savedLayers;
    // Set when the layers come only from the object archive: the job reads
    // them (file read, inflate, JSON: ~0.8 ms a cell, which on the main thread
    // made every cell crossing 20-35 ms for 3-4 frames; todo.md Step 0).
    std::shared_ptr<const TerrainObjectArchive> archive;
};

std::vector<TerrainObjectLayer::Placement> FarPlacements(
    const FarObjectInputs& inputs, const FarCellInput& input,
    std::map<std::string, float>* cullDistances = nullptr,
    std::map<std::string, float>* impostorDistances = nullptr,
    std::vector<TerrainObjectLayer::Placement>* standIns = nullptr)
{
    std::vector<TerrainObjectLayer::Placement> result;
    Engine::Core::Object terrainObject;
    auto* terrain = terrainObject.AddComponent<Terrain>();
    const bool needsCell = inputs.generator || inputs.snapToFarSurface;
    if (!needsCell) {}
    else if (input.hasSavedTerrain) terrain->Deserialize(input.savedTerrain);
    else if (inputs.builder)
    {
        terrain->Resize(inputs.cellsX, inputs.cellsY, inputs.cellWidth, inputs.cellDepth);
        inputs.builder(input.cell, *terrain);
    }
    else return result;

    // Saved layers win over generated ones of the same name, as in streaming.
    std::vector<std::pair<std::string, const JsonValue*>> layers;
    for (size_t i = 0; i < input.savedLayers.ArraySize(); ++i)
    {
        const auto& saved = input.savedLayers.ArrayAt(i);
        const auto name = saved["layerName"].AsString();
        if (!name.empty()) layers.emplace_back(name, &saved);
    }
    for (const auto& name : inputs.layerNames)
        if (!name.empty() && std::none_of(layers.begin(), layers.end(),
                [&](const auto& entry) { return entry.first == name; }))
            layers.emplace_back(name, nullptr);

    for (const auto& [name, saved] : layers)
    {
        Engine::Core::Object layerObject;
        auto* layer = layerObject.AddComponent<TerrainObjectLayer>();
        layer->layerName = name;
        if (saved) layer->Deserialize(*saved);
        else if (inputs.generator)
        {
            TerrainManager::ObjectLayerContext context;
            context.cell = input.cell;
            context.cellsX = terrain->cellsX;
            context.cellsY = terrain->cellsY;
            context.cellWidth = terrain->cellWidth;
            context.cellDepth = terrain->cellDepth;
            context.heights = &terrain->heights;
            context.weights = &terrain->weights;
            context.terrainLayerCount = terrain->layers.size();
            context.farObjects = true;
            if (inputs.field && inputs.field->HasEdits(input.cell)) context.field = inputs.field;
            inputs.generator(context, name, *layer);
        }
        // Ground cover (grass) has its own reach and no far representation;
        // layers kept near (farObjects off) neither.
        if (layer->conformToGround || layer->snapToGround || !layer->farObjects) continue;
        // Layers that fade out inside the loaded cells (rocks, logs, bushes)
        // can never show in a far cell.
        if (layer->viewDistance <= inputs.nearReach) continue;
        float impostorDistance = layer->farImpostors ? layer->farImpostorDistance : 0.f;
        if (const auto found = inputs.impostorLayers.find(name); found != inputs.impostorLayers.end())
            impostorDistance = found->second;
        // Whole chains (keepMeshes) keep their own levels.
        if (inputs.keepMeshes) impostorDistance = 0.f;
        // Layers not drawn in loaded cells stand in for something the cell makes when it
        // loads (assembled buildings): kept apart, so they leave with it (FarObjectCell).
        auto& out = !layer->drawNear && standIns ? *standIns : result;
        for (const auto& placement : layer->placements)
        {
            const auto profile = layer->GetObjectLodProfile(placement.asset);
            // Assets authored to vanish after their last level keep that
            // distance in the far block. Those that vanish inside the loaded
            // cells (near-only props) have no far representation; those
            // that reach further (cliff pieces, out to their layer's view
            // distance) would otherwise end at the edge of the loaded cells:
            // with 3 loaded rings an escarpment 560 m away was bare terrain.
            const bool culled = profile.cullAfterLastLod &&
                std::isfinite(profile.finalLodCullDistance) && profile.finalLodCullDistance > 0.f;
            if (culled && profile.finalLodCullDistance <= inputs.nearReach) continue;
            auto chain = profile.meshes;
            chain.erase(std::remove(chain.begin(), chain.end(), std::string{}), chain.end());
            // Only assets with a cheaper last level (a tree's card crown) draw far away,
            // or ones with their own reach (above): those draw as they are.
            if (chain.size() < 2 && !culled) continue;
            if (chain.empty()) chain.push_back(placement.asset);
            auto distant = placement;
            if (!(inputs.keepMeshes && !culled)) distant.asset = chain.back();
            if (culled && cullDistances)
            {
                auto& distance = (*cullDistances)[distant.asset];
                distance = std::max(distance, profile.finalLodCullDistance);
            }
            if (impostorDistance > 0.f && !culled && impostorDistances)
            {
                const auto [entry, added] = impostorDistances->try_emplace(distant.asset, impostorDistance);
                if (!added) entry->second = std::min(entry->second, impostorDistance);
            }
            out.push_back(std::move(distant));
        }
    }
    if (inputs.snapToFarSurface)
    {
        SnapToFarSurface(*terrain, result);
        if (standIns) SnapToFarSurface(*terrain, *standIns);
    }
    return result;
}

// A far block's inputs for BuildFarBlockPlacements: each member cell's offset
// in the block and its shared placements (FarObjectCell).
using BlockSources = std::vector<std::pair<glm::vec3,
    std::shared_ptr<const std::vector<TerrainObjectLayer::Placement>>>>;
// Thread-safe: reads only its arguments.
std::vector<TerrainObjectLayer::Placement> BuildFarBlockPlacements(const BlockSources& sources,
    const std::set<std::string>& beyondCull)
{
    size_t total = 0;
    for (const auto& [offset, placements] : sources) total += placements->size();
    std::vector<TerrainObjectLayer::Placement> result;
    result.reserve(total);
    uint64_t id = 0;
    for (const auto& [offset, placements] : sources)
        for (const auto& source : *placements)
        {
            if (!beyondCull.empty() && beyondCull.count(source.asset)) continue;
            auto& placement = result.emplace_back(source);
            placement.position += offset;
            placement.id = ++id;
        }
    return result;
}

// The impostor prefab of a far asset: what its prefab's Impostor component
// (on the prefab root) baked, or empty when it has none
// (Impostor::PlacementImpostor; cached by file time).
std::string FarImpostorAsset(const std::string& asset)
{
    return Engine::Components::Impostor::PlacementImpostor(asset);
}
}

void TerrainManager::RemoveFarBlockObjects(FarObjectBlock& block)
{
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    if (scene && block.object) scene->RemoveObject(block.object);
    block.object = nullptr;
    block.layer = nullptr;
}

void TerrainManager::InstallFarBlockPlacements(FarObjectBlock& block,
    FarBlockBuilt built, const std::map<std::string, float>& cullDistances,
    const std::set<std::string>& beyondCull, const std::map<std::string, float>& impostorDistances,
    uint64_t membership)
{
    if (auto* layer = block.layer; block.object && layer)
    {
        layer->objectLods.clear();
        for (const auto& [asset, distance] : cullDistances)
        {
            if (beyondCull.count(asset)) continue;
            auto& lod = layer->objectLods[asset];
            lod.cullAfterLastLod = true;
            lod.finalLodCullDistance = distance;
        }
        // Far impostors: the far level to the layer's impostor distance, the
        // impostor prefab past it.
        for (const auto& [asset, distance] : impostorDistances)
        {
            if (beyondCull.count(asset)) continue;
            const auto impostor = FarImpostorAsset(asset);
            if (impostor.empty()) continue;
            auto& lod = layer->objectLods[asset];
            lod.meshes = {asset, impostor};
            lod.distances = {distance};
        }
        layer->placements = std::move(built.trees);
        layer->MarkConfigurationDirty();
    }
    block.membership = membership;
    block.prepared = false;
}

std::set<std::string> TerrainManager::GetFarImpostorPrefabs() const
{
    std::set<std::string> result;
    const auto add = [&](const std::string& asset) {
        if (Engine::Serialization::PrefabLod::IsPrefab(asset))
            result.insert(Engine::Serialization::PrefabLod::Split(asset).base);
    };
    for (const auto& [cell, terrain] : m_loaded)
        if (terrain && terrain->Owner)
            for (auto* child : terrain->Owner->Children)
                if (auto* layer = child ? child->GetComponent<TerrainObjectLayer>() : nullptr)
                {
                    const auto* settings = GetObjectLayerSettings(layer->layerName);
                    if (!(settings ? settings->farImpostors && settings->farObjects : layer->farImpostors)) continue;
                    const std::string* last = nullptr;
                    for (const auto& placement : layer->placements)
                        if (!last || *last != placement.asset) { last = &placement.asset; add(placement.asset); }
                }
    for (const auto& [cell, farCell] : m_farObjectCells)
        for (const auto& [asset, distance] : farCell.impostorDistances) add(asset);
    return result;
}

void TerrainManager::FenceFarObjectJobs()
{
    for (auto& job : m_farObjectJobs)
        if (job.result.valid()) job.result.wait();
    for (auto& [key, block] : m_farObjectBlocks)
        if (block.build.valid()) block.build.wait();
    for (auto& build : m_farBlockDraining)
        if (build.valid()) build.wait();
    m_farBlockDraining.clear();
    m_farObjectJobs.clear();
    m_farObjectPending.clear();
}

namespace
{
// ENGINE_NEAR_OBJECT_BLOCKS=<n> overrides nearObjectBlockCells (1 = per cell), for A/B runs.
int ForcedNearObjectBlocks()
{
    static const int forced = []
    {
        const char* setting = std::getenv("ENGINE_NEAR_OBJECT_BLOCKS");
        return setting ? std::clamp(std::atoi(setting), 1, 8) : 0;
    }();
    return forced;
}
}

int TerrainManager::NearObjectBlockSize() const
{
    if (EditorCellsOnly()) return 1;
    return ForcedNearObjectBlocks() ? ForcedNearObjectBlocks() : std::clamp(nearObjectBlockCells, 1, 8);
}

int TerrainManager::FullDetailRadius() const
{
    return std::clamp(m_editorStreaming ? editorRadius : loadedRadius, 0, 32);
}

std::set<TerrainManager::Cell> TerrainManager::PlacementEditCells() const
{
    std::set<Cell> cells;
    const auto* scene = Owner ? Owner->GetScene() : nullptr;
    if (!scene || !m_editorStreaming) return cells;
    for (const auto* handle : scene->GetComponents<TerrainPlacementHandle>())
        if (const auto* layer = handle && handle->Owner ? handle->Owner->Parent : nullptr)
            for (const auto& [cell, terrain] : m_loaded)
                if (terrain && terrain->Owner == layer->Parent) { cells.insert(cell); break; }
    return cells;
}

bool TerrainManager::IsFarObjectLayer(const TerrainObjectLayer& layer) const
{
    return std::any_of(m_farObjectBlocks.begin(), m_farObjectBlocks.end(),
        [&](const auto& entry) { return entry.second.layer == &layer; });
}

TerrainManager::PlacementSource TerrainManager::FindPlacementSource(TerrainObjectLayer& drawnBy, uint64_t drawnId)
{
    auto* owner = drawnBy.Owner;
    auto* manager = owner && owner->Parent ? owner->Parent->GetComponent<TerrainManager>() : nullptr;
    if (!manager || !drawnId) return { owner, drawnId };   // a cell's own layer, or one without a terrain
    for (const auto& [key, block] : manager->m_nearObjectBlocks)
    {
        if (block.layer != &drawnBy) continue;
        const uint64_t member = drawnId >> 48u;
        if (!member || member > block.members.size()) return {};
        const auto loaded = manager->m_loaded.find(block.members[size_t(member - 1)]);
        if (loaded == manager->m_loaded.end() || !loaded->second || !loaded->second->Owner) return {};
        for (auto* child : loaded->second->Owner->Children)
        {
            auto* layer = child ? child->GetComponent<TerrainObjectLayer>() : nullptr;
            if (!layer || layer->layerName != key.second) continue;
            for (const auto& placement : layer->placements)
                if ((placement.id & 0xffffffffffffull) == (drawnId & 0xffffffffffffull))
                    return { child, placement.id };
        }
        return {};
    }
    for (const auto& [key, block] : manager->m_farObjectBlocks)
    {
        if (block.layer != &drawnBy) continue;
        const auto drawn = std::find_if(drawnBy.placements.begin(), drawnBy.placements.end(),
            [&](const auto& placement) { return placement.id == drawnId; });
        if (drawn == drawnBy.placements.end()) return {};
        const double spanX = double(manager->cellsX) * manager->cellWidth;
        const double spanZ = double(manager->cellsY) * manager->cellDepth;
        const glm::dvec3 position = owner->transform.position + glm::dvec3(drawn->position);
        const Cell cell{ int(std::floor(position.x / spanX)), int(std::floor(position.z / spanZ)) };
        PlacementSource found;
        found.loadedCell = !manager->m_loaded.count(cell);
        if (found.loadedCell) manager->LoadCell(cell, 1);
        const auto loaded = manager->m_loaded.find(cell);
        if (loaded == manager->m_loaded.end() || !loaded->second || !loaded->second->Owner) return {};
        // The same record: its place is the same, its asset another level of the same object.
        double nearest = .5;
        for (auto* child : loaded->second->Owner->Children)
        {
            auto* layer = child ? child->GetComponent<TerrainObjectLayer>() : nullptr;
            if (!layer || layer->conformToGround || layer->snapToGround) continue;
            layer->GetPlacementSignature();   // assigns missing ids
            for (const auto& placement : layer->placements)
            {
                const double distance = glm::length(glm::dvec3(placement.position) +
                    glm::dvec3(cell.first * spanX, 0.0, cell.second * spanZ) - position);
                if (distance < nearest) { nearest = distance; found.layer = child; found.id = placement.id; }
            }
        }
        return found;
    }
    return { owner, drawnId };
}

std::optional<glm::dvec3> TerrainManager::ViewEye() const
{
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    if (!scene) return std::nullopt;
    if (m_editorStreaming) return scene->editorCamera.transform.GetWorldPositionD();
    if (const auto* camera = scene->FindGameCamera(); camera && camera->Owner)
        return camera->Owner->transform.GetWorldPositionD();
    return std::nullopt;
}

void TerrainManager::ClearNearObjects()
{
    if (Owner && Owner->GetScene())
        for (auto& [key, block] : m_nearObjectBlocks)
            if (block.object) Owner->GetScene()->RemoveObject(block.object);
    m_nearObjectBlocks.clear();
    m_nearObjectsSettled = false;
}

bool TerrainManager::NearObjectsReady(Cell cell, const Terrain& terrain) const
{
    if (!terrain.Owner) return true;
    const int blockCells = NearObjectBlockSize();
    const auto floorDiv = [](int value, int divisor) {
        return value >= 0 ? value / divisor : -((-value + divisor - 1) / divisor);
    };
    const Cell blockKey{floorDiv(cell.first, blockCells), floorDiv(cell.second, blockCells)};
    for (const auto* child : terrain.Owner->Children)
    {
        const auto* layer = child ? child->GetComponent<TerrainObjectLayer>() : nullptr;
        if (!layer || !layer->suppressPrefabRendering || !layer->drawNear) continue;
        const auto found = m_nearObjectBlocks.find({blockKey, layer->layerName});
        if (found == m_nearObjectBlocks.end() || !found->second.prepared ||
            std::find(found->second.members.begin(), found->second.members.end(), cell) ==
                found->second.members.end()) return false;
    }
    return true;
}

// Near object blocks (TerrainManager::nearObjectBlockCells). Each loaded
// cell's prefab layers stop making instanced batches; one runtime layer per
// block and layer name holds their placements instead, with the member
// layers' settings. A block rebuilds when a member cell loads, unloads or
// changes its placements; the prefab instancer keeps the previous batches
// on screen until the new ones are ready, as it does for far blocks.
// Over at least 25 m of camera travel, or the distance the camera covers in
// lodTransitionSeconds if longer; a slow clock fallback (four times that)
// completes cells that load while the camera stands still.
float TerrainManager::HandoverProgress(const HandoverStart& start) const
{
    const auto* scene = Owner ? Owner->GetScene() : nullptr;
    const float seconds = scene ? std::clamp(scene->settings.lodTransitionSeconds, 0.f, 2.f) : 0.f;
    if (seconds <= 0.f) return 1.f;
    const float elapsed = std::chrono::duration<float>(std::chrono::steady_clock::now() - start.time).count();
    float travelled = 0.f;
    if (const auto eye = ViewEye()) travelled = float(glm::length(*eye - start.eye));
    const float width = std::max(25.f, TerrainEvents::cameraSpeed.load() * seconds);
    return std::clamp(std::max(travelled / width, elapsed / (4.f * seconds)), 0.f, 1.f);
}

void TerrainManager::TrackTrees()
{
    static const std::vector<glm::dvec2> points = [] {
        std::vector<glm::dvec2> result;
        const char* value = std::getenv("ENGINE_TRACK_TREES");
        if (!value) return result;
        std::string text = value;
        size_t at = 0;
        while (at < text.size())
        {
            const size_t end = std::min(text.find(';', at), text.size());
            const std::string item = text.substr(at, end - at);
            const size_t comma = item.find(',');
            if (comma != std::string::npos)
                result.emplace_back(std::atof(item.substr(0, comma).c_str()), std::atof(item.substr(comma + 1).c_str()));
            at = end + 1;
        }
        return result;
    }();
    if (points.empty()) return;
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    const auto* camera = scene ? scene->FindGameCamera() : nullptr;
    if (!camera || !camera->Owner) return;
    if (m_trackedTrees.size() != points.size())
    {
        m_trackedTrees.clear();
        for (const auto& point : points) m_trackedTrees.push_back({point});
    }
    const glm::dvec3 eye = camera->Owner->transform.GetWorldPositionD();
    const double spanX = cellsX * static_cast<double>(cellWidth), spanZ = cellsY * static_cast<double>(cellDepth);
    const float fraction = std::clamp(scene->settings.lodTransitionFraction, 0.f, 1.f);
    const auto smoothstep = [](float a, float b, float x) {
        const float t = std::clamp((x - a) / std::max(b - a, 1.e-6f), 0.f, 1.f);
        return t * t * (3.f - 2.f * t);
    };
    const int blockCells = std::clamp(farObjectBlockCells, 1, 32);
    const auto floorDiv = [](int value, int divisor) {
        return value >= 0 ? value / divisor : -((-value + divisor - 1) / divisor);
    };
    for (size_t i = 0; i < m_trackedTrees.size(); ++i)
    {
        auto& tree = m_trackedTrees[i];
        const Cell cell{int(std::floor(tree.point.x / spanX)), int(std::floor(tree.point.y / spanZ))};
        if (!tree.searched)
        {
            // The archive's placement nearest the point (the cell may not be loaded).
            tree.searched = true;
            if (const auto archive = GetObjectArchive())
            {
                std::vector<TerrainObjectArchive::Layer> layers;
                if (archive->ReadCell(cell, layers))
                {
                    double best = 4.0;
                    for (const auto& layer : layers)
                        for (const auto& placement : layer.placements)
                        {
                            const glm::dvec3 world = glm::dvec3(placement.position) +
                                glm::dvec3(cell.first * spanX, 0.0, cell.second * spanZ);
                            const double distance = glm::length(glm::dvec2(world.x, world.z) - tree.point);
                            if (distance < best)
                            {
                                best = distance;
                                tree.found = true;
                                tree.asset = placement.asset;
                                tree.layer = layer.name;
                                tree.position = world;
                            }
                        }
                }
            }
            std::printf("[Track] t%zu %s at %.1f,%.1f: %s\n", i, tree.found ? "found" : "no placement within 4 m of",
                tree.point.x, tree.point.y, tree.found ? tree.asset.c_str() : "");
        }
        if (!tree.found) continue;
        const float distance = float(glm::length(eye - tree.position));
        std::vector<float> lods;
        {
            std::lock_guard lock(TerrainEvents::drawDistanceMutex);
            if (const auto found = TerrainEvents::drawDistances.find(tree.asset); found != TerrainEvents::drawDistances.end())
                lods = found->second;
        }
        // The shader's bands (Object.hlsl ApplyGeometryFade, overlapped):
        // the share of each level's pixels drawn at this distance.
        float share[3] = {1.f, 0.f, 0.f};
        if (lods.size() == 1) lods = {lods[0], lods[0]};
        if (lods.size() >= 2)
        {
            const float speedHalf = std::floor(TerrainEvents::lodFadeExtraWidth.load());   // packed by the renderer
            const auto half = [&](float d) { return std::clamp(std::max(d * fraction * .5f, speedHalf), .5f, d * .5f); };
            const float first = smoothstep(lods[0] - half(lods[0]), lods[0] + half(lods[0]), distance);
            const float second = smoothstep(lods[1] - half(lods[1]), lods[1] + half(lods[1]), distance);
            const float firstIn = std::min(1.f, 2.f * first), firstOut = std::clamp(2.f * first - 1.f, 0.f, 1.f);
            const float secondIn = std::min(1.f, 2.f * second), secondOut = std::clamp(2.f * second - 1.f, 0.f, 1.f);
            share[0] = 1.f - firstOut;
            share[1] = distance < lods[1] - half(lods[1]) ? firstIn : 1.f - secondOut;
            share[2] = secondIn;
        }
        const auto loaded = m_loaded.find(cell);
        const bool ready = loaded != m_loaded.end() && loaded->second && NearObjectsReady(cell, *loaded->second);
        // What holds a loaded cell back from taking over (the far block keeps it until then):
        // layers still preparing, near blocks missing, unprepared or without the cell.
        if (loaded != m_loaded.end() && loaded->second && loaded->second->Owner &&
            (!ready || !m_farNearCovered.count(cell)) && scene->GetFrameIndex() % 60 == 0)
        {
            const int nearCells = NearObjectBlockSize();
            const Cell nearKey{floorDiv(cell.first, nearCells), floorDiv(cell.second, nearCells)};
            std::string waiting;
            for (const auto* child : loaded->second->Owner->Children)
            {
                const auto* layer = child ? child->GetComponent<TerrainObjectLayer>() : nullptr;
                if (!layer) continue;
                if (!layer->IsPrefabPreparationComplete(scene->GetGraphicsProvider()))
                    waiting += " [" + layer->layerName + ": preparing]";
                if (!layer->suppressPrefabRendering || !layer->drawNear) continue;
                const auto found = m_nearObjectBlocks.find({nearKey, layer->layerName});
                if (found == m_nearObjectBlocks.end()) waiting += " [" + layer->layerName + ": no near block]";
                else if (!found->second.prepared) waiting += " [" + layer->layerName + ": near block preparing]";
                else if (std::find(found->second.members.begin(), found->second.members.end(), cell) ==
                    found->second.members.end()) waiting += " [" + layer->layerName + ": not in near block]";
            }
            std::printf("[Track] f%llu t%zu stand-ins %s, waiting for%s\n",
                static_cast<unsigned long long>(scene->GetFrameIndex()), i,
                m_farStandInsReleased.count(cell) ? "released" : "kept",
                waiting.empty() ? " nothing (handover pending)" : waiting.c_str());
        }
        char handover[24] = "-";
        if (const auto started = m_handoverStart.find(cell); started != m_handoverStart.end())
        {
            std::snprintf(handover, sizeof(handover), "%.2f", HandoverProgress(started->second));
        }
        const Cell blockKey{floorDiv(cell.first, blockCells), floorDiv(cell.second, blockCells)};
        const auto block = m_farObjectBlocks.find(blockKey);
        // Who holds the cell: a member of its far block, of a near block
        // (2: prepared), and the handover value published for it (0-6, 7
        // unlisted).
        const bool farMember = block != m_farObjectBlocks.end() &&
            std::find(block->second.members.begin(), block->second.members.end(), cell) != block->second.members.end();
        int nearState = 0;
        for (const auto& [nearKey, nearBlock] : m_nearObjectBlocks)
            if (std::find(nearBlock.members.begin(), nearBlock.members.end(), cell) != nearBlock.members.end())
                nearState = std::max(nearState, nearBlock.prepared ? 2 : 1);
        int published = 7;
        {
            using Engine::Rendering::CellHandover;
            const auto& table = CellHandover::Get();
            const glm::dvec3 origin = Owner->transform.GetWorldPositionD();
            const int dx = int(std::floor((origin.x + (cell.first + .5) * spanX - table.grid.x) * table.grid.z));
            const int dz = int(std::floor((origin.z + (cell.second + .5) * spanZ - table.grid.y) * table.grid.z));
            if (std::abs(dx) <= CellHandover::Radius && std::abs(dz) <= CellHandover::Radius)
            {
                const uint32_t index = uint32_t((dz + CellHandover::Radius) * CellHandover::Side + dx + CellHandover::Radius);
                published = int(table.Value(index));
            }
        }
        std::printf("[Track] f%llu t%zu far %d near %d p %d\n", static_cast<unsigned long long>(scene->GetFrameIndex()), i,
            farMember ? 1 : 0, nearState, published);
        std::printf("[Track] f%llu t%zu d%.1f cell %d,%d loaded %d ready %d handover %s await %d covered %d block %s "
            "bands %.2f/%.2f/%.2f lods %.0f,%.0f\n",
            static_cast<unsigned long long>(scene->GetFrameIndex()), i, distance, cell.first, cell.second,
            loaded != m_loaded.end() ? 1 : 0, ready ? 1 : 0, handover, m_handoverAwaitBlock.count(cell) ? 1 : 0,
            m_farNearCovered.count(cell) ? 1 : 0,
            block == m_farObjectBlocks.end() ? "none" : block->second.prepared ? "ready" : "preparing",
            share[0], share[1], share[2], lods.size() >= 1 ? lods[0] : 0.f, lods.size() >= 2 ? lods[1] : 0.f);
    }
}

void TerrainManager::UpdateNearEdits(int blockCells)
{
    if (!m_editorStreaming || blockCells < 2) { m_nearEdits.clear(); return; }
    auto* scene = Owner->GetScene();
    std::set<const TerrainObjectLayer*> selected;
    for (const auto* handle : scene->GetComponents<TerrainPlacementHandle>())
        if (const auto* layer = handle ? handle->GetLayer() : nullptr) selected.insert(layer);
    const auto now = std::chrono::steady_clock::now();
    const auto floorDiv = [](int value, int divisor) {
        return value >= 0 ? value / divisor : -((-value + divisor - 1) / divisor);
    };
    for (const auto& entry : m_nearLayers)
    {
        auto [it, added] = m_nearEdits.try_emplace(entry.layer);
        auto& edit = it->second;
        const uint64_t revision = entry.layer->GetConfigurationRevision();
        if (added) edit.revision = revision;
        if (edit.revision != revision) { edit.revision = revision; edit.changed = now; }
        // A moment after the last change, so a brush stroke keeps its cells apart.
        constexpr auto settle = std::chrono::milliseconds(1500);
        const bool editing = selected.count(entry.layer) ||
            (edit.changed.time_since_epoch().count() && now - edit.changed < settle);
        const auto held = [&]() -> const NearObjectBlock* {
            const auto block = m_nearObjectBlocks.find({Cell{floorDiv(entry.cell.first, blockCells),
                floorDiv(entry.cell.second, blockCells)}, entry.layer->layerName});
            return block != m_nearObjectBlocks.end() && std::find(block->second.members.begin(),
                block->second.members.end(), entry.cell) != block->second.members.end() ? &block->second : nullptr;
        };
        switch (edit.state)
        {
        case NearEdit::Merged: if (editing) edit.state = held() ? NearEdit::Leaving : NearEdit::Own; break;
        case NearEdit::Leaving:
            if (!editing) edit.state = NearEdit::Joining;
            else if (entry.layer->IsPrefabPreparationComplete(scene->GetGraphicsProvider())) edit.state = NearEdit::Own;
            break;
        case NearEdit::Own: if (!editing) edit.state = NearEdit::Joining; break;
        case NearEdit::Joining:
            if (editing) edit.state = held() ? NearEdit::Leaving : NearEdit::Own;
            else if (const auto* block = held(); block && block->prepared) edit.state = NearEdit::Merged;
            break;
        }
    }
    // Every layer has its entry now: more entries than layers are ones of layers that went.
    if (m_nearEdits.size() == m_nearLayers.size()) return;
    std::set<const TerrainObjectLayer*> present;
    for (const auto& entry : m_nearLayers) present.insert(entry.layer);
    for (auto it = m_nearEdits.begin(); it != m_nearEdits.end(); )
        it = present.count(it->first) ? std::next(it) : m_nearEdits.erase(it);
}

void TerrainManager::UpdateNearObjects()
{
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    if (!scene) return;
    // ENGINE_DEBUG_BLOCK_REBUILD=<frames>: every that many frames, rebuild
    // every near and far object block with the same placements (reversed
    // order: same trees, a real rebuild). With the camera still, any change
    // on screen is the rebuild itself: a gap between the old and the new
    // batches (diagnostic for "trees disappear and reappear", 2026-11-27).
    static const uint64_t debugRebuild = [] {
        const char* value = std::getenv("ENGINE_DEBUG_BLOCK_REBUILD");
        return value ? static_cast<uint64_t>(std::max(0, std::atoi(value))) : 0ull; }();
    // Only once the far objects have settled (captures wait for that).
    static bool debugArmed = false;
    if (debugRebuild && !debugArmed) debugArmed = GetFarObjectStatus().settled;
    if (debugRebuild && debugArmed && scene->GetFrameIndex() % debugRebuild == 0)
    {
        const auto rebuild = [&](TerrainObjectLayer* layer, const char* kind) {
            if (!layer || layer->placements.size() < 2) return;
            std::reverse(layer->placements.begin(), layer->placements.end());
            layer->MarkConfigurationDirty();
            TerrainEvents::Log(scene->GetFrameIndex(), kind, 0, 0, -1);
        };
        for (auto& [key, block] : m_nearObjectBlocks) rebuild(block.layer, "debug_rebuild_near");
        for (auto& [key, block] : m_farObjectBlocks) rebuild(block.layer, "debug_rebuild_far");
    }
    TrackTrees();
    const int blockCells = NearObjectBlockSize();
    const bool active = blockCells >= 2;
    const auto floorDiv = [](int value, int divisor) {
        return value >= 0 ? value / divisor : -((-value + divisor - 1) / divisor);
    };
    // Nothing below changes while the loaded cells, their layers and what
    // decides a layer's block are the same as in the last run that left every
    // block built and prepared: one pass without the string-keyed map (it was
    // ~4 % of the simulation thread on the Midtown loop, 2026-12-06).
    // ENGINE_NEAR_OBJECTS_SKIP=0: every frame in full (A/B).
    static const bool skipUnchanged = [] { const char* v = std::getenv("ENGINE_NEAR_OBJECTS_SKIP"); return !(v && v[0] == '0'); }();
    {
        uint64_t key = 1469598103934665603ull;
        const auto mix = [&](uint64_t value) { key = (key ^ value) * 1099511628211ull; };
        mix(scene->GetComponentRevision<TerrainObjectLayer>());
        mix(m_loaded.size());
        for (const auto& [cell, terrain] : m_loaded)
        {
            mix(uint64_t(uint32_t(cell.first))); mix(uint64_t(uint32_t(cell.second)));
            mix(reinterpret_cast<uintptr_t>(terrain));
            mix(reinterpret_cast<uintptr_t>(terrain ? terrain->Owner : nullptr));
        }
        if (key != m_nearLayersKey)
        {
            m_nearLayers.clear();
            for (const auto& [cell, terrain] : m_loaded)
            {
                if (!terrain || !terrain->Owner) continue;
                for (auto* child : terrain->Owner->Children)
                    if (auto* layer = child ? child->GetComponent<TerrainObjectLayer>() : nullptr)
                        m_nearLayers.push_back({cell, child, layer});
            }
            m_nearLayersKey = key;
        }
    }
    UpdateNearEdits(blockCells);
    const auto editOf = [&](const TerrainObjectLayer* layer) {
        const auto found = m_nearEdits.find(layer);
        return found != m_nearEdits.end() ? found->second.state : NearEdit::Merged;
    };
    uint64_t inputs = 1469598103934665603ull;
    {
        const auto mix = [&](uint64_t value) { inputs = (inputs ^ value) * 1099511628211ull; };
        mix(uint64_t(blockCells));
        mix(m_loaded.size());
        for (const auto& [cell, terrain] : m_loaded)
        {
            if (!terrain || !terrain->Owner) continue;
            mix(uint64_t(uint32_t(cell.first))); mix(uint64_t(uint32_t(cell.second)));
            mix(reinterpret_cast<uintptr_t>(terrain));
        }
        for (const auto& entry : m_nearLayers)
        {
            auto* layer = entry.layer;
            mix(reinterpret_cast<uintptr_t>(layer));
            mix(layer->GetConfigurationRevision());
            mix(layer->placements.size());
            mix(uint64_t(editOf(layer)));
            mix(std::hash<std::string>{}(layer->layerName));
            mix(uint64_t(entry.object->layer));
            mix((layer->drawNear ? 1u : 0u) | (layer->conformToGround ? 2u : 0u) | (layer->snapToGround ? 4u : 0u) |
                (layer->HasPrefabPlacements() ? 8u : 0u) | (layer->suppressPrefabRendering ? 16u : 0u));
        }
    }
    if (skipUnchanged && m_nearObjectsSettled && inputs == m_nearObjectsInputs) return;
    m_nearObjectsInputs = inputs;
    m_nearObjectsSettled = false;
    struct Member { Cell cell; TerrainObjectLayer* layer; Engine::Core::Object* object; };
    std::map<std::pair<Cell, std::string>, std::vector<Member>> wanted;
    bool layersChanged = false;
    for (const auto& entry : m_nearLayers)
    {
        const Cell cell = entry.cell;
        auto* child = entry.object;
        auto* layer = entry.layer;
        {
            // Ground cover has its own renderer; only prefab placements batch.
            // Layers not drawn near (drawNear off) neither: their cells make no draws of them.
            const bool merge = active && layer->drawNear && !layer->conformToGround && !layer->snapToGround &&
                layer->HasPrefabPlacements();
            const NearEdit edit = merge ? editOf(layer) : NearEdit::Merged;
            const bool suppress = (merge && edit == NearEdit::Merged) || !layer->drawNear;
            if (layer->suppressPrefabRendering != suppress)
            {
                layer->suppressPrefabRendering = suppress;
                layer->MarkConfigurationDirty();
                layersChanged = true;
                // Not an edit of the layer's contents.
                if (const auto found = m_nearEdits.find(layer); found != m_nearEdits.end())
                    found->second.revision = layer->GetConfigurationRevision();
            }
            if (edit == NearEdit::Leaving || edit == NearEdit::Joining) layersChanged = true;   // not settled
            if (merge && edit != NearEdit::Own)
                wanted[{Cell{floorDiv(cell.first, blockCells), floorDiv(cell.second, blockCells)},
                    layer->layerName}].push_back({cell, layer, child});
        }
    }
    for (auto it = m_nearObjectBlocks.begin(); it != m_nearObjectBlocks.end(); )
    {
        if (wanted.count(it->first)) { ++it; continue; }
        if (it->second.object) scene->RemoveObject(it->second.object);
        it = m_nearObjectBlocks.erase(it);
    }
    if (wanted.empty()) { m_nearObjectsSettled = !layersChanged; return; }
    bool settled = !layersChanged;
    const double spanX = static_cast<double>(cellsX) * cellWidth;
    const double spanZ = static_cast<double>(cellsY) * cellDepth;
    auto* provider = scene->GetGraphicsProvider();
    for (auto& [key, members] : wanted)
    {
        uint64_t membership = 1469598103934665603ull;
        const auto mix = [&](uint64_t value) { membership = (membership ^ value) * 1099511628211ull; };
        for (const Member& member : members)
        {
            mix(static_cast<uint64_t>(static_cast<uint32_t>(member.cell.first)));
            mix(static_cast<uint64_t>(static_cast<uint32_t>(member.cell.second)));
            mix(reinterpret_cast<uintptr_t>(member.layer));
            mix(member.layer->GetConfigurationRevision());
            mix(member.layer->placements.size());
        }
        auto& block = m_nearObjectBlocks[key];
        if (block.object && block.membership == membership)
        {
            if (!block.prepared && block.layer && block.layer->IsPrefabPreparationComplete(provider))
                block.prepared = true;
            settled &= block.prepared;
            continue;
        }
        settled = false;
        const Cell blockCell = key.first;
        ++TerrainEvents::nearBlockRebuilds;
        TerrainEvents::Log(scene->GetFrameIndex(), "near_block", blockCell.first, blockCell.second, -1);
        if (!block.object)
        {
            block.object = scene->AddObject("Near objects " + std::to_string(blockCell.first) + "," +
                std::to_string(blockCell.second) + ": " + key.second);
            block.object->runtimeOnly = true;
            scene->MoveObject(block.object, Owner, Engine::Scene::Scene::ObjectPlacement::AsChild);
            block.object->transform.position = {
                static_cast<double>(blockCell.first) * blockCells * spanX, 0.0,
                static_cast<double>(blockCell.second) * blockCells * spanZ};
            block.layer = block.object->AddComponent<TerrainObjectLayer>();
            block.layer->layerName = key.second;
            block.layer->placementsChangeOnlyWhenMarked = true;
            block.layer->suppressPrefabColliders = true;
            block.layer->handoverRole = 1;   // a cell's own objects (CellHandover)
        }
        // Settings and project layer follow the member layers (all cells set
        // a layer name up the same way).
        const TerrainObjectLayer& source = *members.front().layer;
        block.object->layer = members.front().object->layer;
        auto& target = *block.layer;
        target.viewDistance = source.viewDistance;
        target.lod1Distance = source.lod1Distance;
        target.lod2Distance = source.lod2Distance;
        target.lodHysteresis = source.lodHysteresis;
        target.lodReferenceHeight = source.lodReferenceHeight;
        target.screenLodSelection = source.screenLodSelection;
        target.distanceLodOverride = source.distanceLodOverride;
        target.screenLod1Pixels = source.screenLod1Pixels;
        target.screenLod2Pixels = source.screenLod2Pixels;
        target.screenLodHysteresis = source.screenLodHysteresis;
        target.shadowDistance = source.shadowDistance;
        target.farShadowDistance = source.farShadowDistance;
        target.shadowFadeWidth = source.shadowFadeWidth;
        target.shadowLod = source.shadowLod;
        target.layerLodDistances = source.layerLodDistances;
        target.objectLods.clear();
        std::vector<TerrainObjectLayer::Placement> placements;
        size_t total = 0;
        for (const Member& member : members) total += member.layer->placements.size();
        placements.reserve(total);
        block.members.clear();
        uint64_t memberIndex = 0;
        for (const Member& member : members)
        {
            block.members.push_back(member.cell);
            for (const auto& [asset, lods] : member.layer->objectLods)
                target.objectLods.emplace(asset, lods);
            const glm::vec3 offset(
                static_cast<float>((member.cell.first - blockCell.first * blockCells) * spanX), 0.f,
                static_cast<float>((member.cell.second - blockCell.second * blockCells) * spanZ));
            ++memberIndex;
            for (auto placement : member.layer->placements)
            {
                placement.position += offset;
                // Unique within the block; the cell's own id stays in the low bits.
                placement.id = (memberIndex << 48u) | (placement.id & 0xffffffffffffull);
                placements.push_back(std::move(placement));
            }
        }
        target.placements = std::move(placements);
        target.MarkConfigurationDirty();
        block.membership = membership;
        block.prepared = false;
    }
    m_nearObjectsSettled = settled;
}

void TerrainManager::ClearFarObjects()
{
    FenceFarObjectJobs();
    m_farObjectCells.clear();
    m_farObjectStale.clear();
    m_farNearCovered.clear();
    for (auto& [key, block] : m_farObjectBlocks) RemoveFarBlockObjects(block);
    m_farObjectBlocks.clear();
    m_farScanCenter = { INT_MIN, INT_MIN };
    m_farScanRadius = -1;
    m_farScanCellCount = 0;
    m_farObjectQueue.clear();
    m_farObjectQueueNext = 0;
    m_farDirtyBlocks.clear();
    m_farUrgentBlocks.clear();
    m_handoverStart.clear();
    m_handoverAwaitBlock.clear();
    m_farStandInsReleased.clear();
}

// Rendering/CellHandover.h: the cells mid-handover, nearest first: fading
// cells at their progress, covered cells whose far block still draws them at
// 1, then loaded cells whose objects are not ready at 0 (their near objects
// stay hidden even if a block shows them a frame early).
void TerrainManager::PublishCellHandover(int centerX, int centerY)
{
    auto& handover = Engine::Rendering::CellHandover::Get();
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    handover.scene = scene;
    handover.Clear();
    if (!scene) return;
    const float seconds = std::clamp(scene->settings.lodTransitionSeconds, 0.f, 2.f);
    const auto now = std::chrono::steady_clock::now();
    struct Entry { Cell cell; float progress; int rank; };
    std::vector<Entry> entries;
    for (const auto& [cell, started] : m_handoverStart)
        entries.push_back({cell, seconds > 0.f ? HandoverProgress(started) : 1.f, 0});
    // Covered cells whose far block still draws them: hidden far trees
    // (p = 1). Only while the cell is still covered (it leaves the grid when
    // it is handed back, and its block rebuilds with it at once).
    for (const auto& [cell, block] : m_handoverAwaitBlock)
        if (m_farNearCovered.count(cell)) entries.push_back({cell, 1.f, 0});
    // Only cells within the loaded radius, where a handover will start once
    // they are ready: a loaded cell further out (the unload margin, or
    // uncovered while loaded) never starts one, and listing it at 0 hid its
    // near objects for good, bushes and rocks with no far level included
    // (objects vanished, 2026-11-27). Unlisted, they draw.
    // And only cells a near block holds: otherwise no near object draws
    // there yet and there is nothing to hide (fewer entries: the list holds
    // MaximumCells).
    std::set<Cell> blockMembers;
    for (const auto& [key, block] : m_nearObjectBlocks)
        blockMembers.insert(block.members.begin(), block.members.end());
    for (const auto& [cell, terrain] : m_loaded)
        if (!m_farNearCovered.count(cell) && !m_handoverStart.count(cell) && blockMembers.count(cell) &&
            std::max(std::abs(cell.first - centerX), std::abs(cell.second - centerY)) <= FullDetailRadius())
            entries.push_back({cell, 0.f, 1});
    const auto distance = [&](Cell cell) {
        return std::max(std::abs(cell.first - centerX), std::abs(cell.second - centerY)); };
    std::sort(entries.begin(), entries.end(), [&](const Entry& a, const Entry& b) {
        return a.rank != b.rank ? a.rank < b.rank : distance(a.cell) < distance(b.cell); });
    // Square cells (the shader takes one span); the camera cell's corner.
    const glm::dvec3 origin = Owner->transform.GetWorldPositionD();
    const double span = static_cast<double>(cellsX) * cellWidth;
    handover.grid = glm::vec3(static_cast<float>(origin.x + centerX * span),
        static_cast<float>(origin.z + centerY * span), static_cast<float>(1.0 / span));
    TerrainEvents::handoverWanted = static_cast<uint32_t>(entries.size());
    uint32_t outside = 0;
    for (const Entry& entry : entries)
        if (!handover.Set(entry.cell.first - centerX, entry.cell.second - centerY, entry.progress)) ++outside;
    TerrainEvents::handoverDropped = outside;   // beyond the grid (a larger loaded radius + margin)
    // ENGINE_HANDOVER_LOG=1 (diagnostic): the published grid each update.
    static const bool handoverLog = std::getenv("ENGINE_HANDOVER_LOG") != nullptr;
    if (handoverLog)
    {
        std::string line;
        for (const Entry& entry : entries)
            line += " " + std::to_string(entry.cell.first) + "," + std::to_string(entry.cell.second) + "=" +
                std::to_string(int(std::lround(std::clamp(entry.progress, 0.f, 1.f) * 6.f))) + "r" + std::to_string(entry.rank);
        std::printf("[Handover] f%llu center %d,%d grid %.1f,%.1f%s\n", static_cast<unsigned long long>(scene->GetFrameIndex()),
            centerX, centerY, handover.grid.x, handover.grid.y, line.c_str());
    }
}

TerrainManager::FarObjectStatus TerrainManager::GetFarObjectStatus() const
{
    FarObjectStatus status;
    status.computedCells = m_farObjectCells.size();
    status.queuedCells = m_farObjectQueue.size() - std::min(m_farObjectQueueNext, m_farObjectQueue.size());
    status.pendingCells = m_farObjectPending.size();
    status.blocks = m_farObjectBlocks.size();
    for (const auto& [key, block] : m_farObjectBlocks)
        if (!block.prepared || block.build.valid()) ++status.preparingBlocks;
    if (std::clamp(farObjectRadius, 0, 64) <= 0 || EditorCellsOnly()) return status;
    // Not scanned yet (no update since enabling or a reset): nothing known.
    const bool scanned = m_farScanRadius == std::clamp(farObjectRadius, 0, 64);
    status.settled = scanned && !status.queuedCells && !status.pendingCells &&
        m_farObjectJobs.empty() && m_farDirtyBlocks.empty() && m_farUrgentBlocks.empty() &&
        !status.preparingBlocks;
    return status;
}

void TerrainManager::UpdateFarObjects(int centerX, int centerY)
{
    FlushGroundCarving();
    if (!Owner || !Owner->GetScene()) return;
    const int radius = std::clamp(farObjectRadius, 0, 64);
    // Placements depend on the cell sources, builder, generator and layers.
    // The layers' far impostor settings too: a change recomputes the far cells.
    uint64_t impostorSignature = 0;
    for (const auto& [name, settings] : m_objectLayerSettings)
    {
        const float distance = settings.farImpostors ? settings.farImpostorDistance : 0.f;
        uint32_t bits = 0;
        std::memcpy(&bits, &distance, sizeof(bits));
        for (const char c : name) impostorSignature = (impostorSignature ^ static_cast<uint8_t>(c)) * 1099511628211ull;
        impostorSignature = (impostorSignature ^ bits) * 1099511628211ull;
    }
    const uint64_t signature = m_cacheSignature ^
        (static_cast<uint64_t>(m_objectLayerNames.size()) << 56) ^
        (m_objectLayerGenerator ? 0x9e3779b97f4a7c15ull : 0ull) ^
        (farObjectMeshes ? 0x5bd1e9955bd1e995ull : 0ull) ^ impostorSignature;
    if (radius <= 0 || EditorCellsOnly() || signature != m_farObjectSignature)
    {
        if (!m_farObjectCells.empty() || !m_farObjectBlocks.empty() ||
            !m_farObjectJobs.empty())
            ClearFarObjects();
        m_farObjectSignature = signature;
        if (radius <= 0 || EditorCellsOnly()) return;
    }
    const int blockCells = std::clamp(farObjectBlockCells, 1, 32);
    const auto floorDiv = [](int value, int divisor) {
        return value >= 0 ? value / divisor : -((-value + divisor - 1) / divisor);
    };
    const auto blockOf = [&](Cell cell) {
        return Cell{ floorDiv(cell.first, blockCells), floorDiv(cell.second, blockCells) };
    };
    const auto inRadius = [&](Cell cell) {
        return std::max(std::abs(cell.first - centerX), std::abs(cell.second - centerY)) <= radius;
    };

    // Collect finished jobs; their blocks have new data.
    for (auto it = m_farObjectJobs.begin(); it != m_farObjectJobs.end(); )
    {
        if (it->result.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        { ++it; continue; }
        try
        {
            for (auto& [cell, data] : it->result.get())
            {
                if (m_farObjectStale.erase(cell)) data.revision = ++m_farObjectRevision;
                m_farObjectCells[cell] = std::move(data);
            }
        }
        catch (...) {}
        for (const auto& cell : it->cells)
        {
            m_farObjectPending.erase(cell);
            m_farDirtyBlocks.insert(blockOf(cell));
        }
        it = m_farObjectJobs.erase(it);
    }

    const auto scanStart = std::chrono::steady_clock::now();
    const int centerBlockX = floorDiv(centerX, blockCells);
    const int centerBlockY = floorDiv(centerY, blockCells);
    const int blockMinX = floorDiv(centerX - radius, blockCells);
    const int blockMaxX = floorDiv(centerX + radius, blockCells);
    const int blockMinY = floorDiv(centerY - radius, blockCells);
    const int blockMaxY = floorDiv(centerY + radius, blockCells);
    auto* scene = Owner->GetScene();

    // The window moved (or the cell set changed): rebuild the queue of cells
    // still to compute, re-check every block in range once, and drop blocks
    // that left it. This is the only full scan, once per cell crossed.
    const size_t cellCount = m_cells.size() + m_proceduralCells.size();
    if (m_farScanCenter != Cell{centerX, centerY} || m_farScanRadius != radius ||
        m_farScanCellCount != cellCount)
    {
        // One cell on (same radius and cells): only the edge changed. Keep the
        // queued cells still in range and add the cells that entered, instead
        // of rescanning the whole square (16.6k cells, ~2.6 ms a crossing).
        const Cell oldCenter = m_farScanCenter;
        const bool stepped = m_farScanRadius == radius && m_farScanCellCount == cellCount &&
            oldCenter.first != INT_MIN && std::abs(oldCenter.first - centerX) <= 1 &&
            std::abs(oldCenter.second - centerY) <= 1;
        const auto inOld = [&](int x, int y) {
            return std::max(std::abs(x - oldCenter.first), std::abs(y - oldCenter.second)) <= radius;
        };
        m_farScanCenter = {centerX, centerY};
        m_farScanRadius = radius;
        m_farScanCellCount = cellCount;
        const auto wanted = [&](int x, int y) {
            return HasCell(x, y) && (!m_farObjectCells.count({x, y}) || m_farObjectStale.count({x, y})) && !m_farObjectPending.count({x, y});
        };
        if (stepped)
        {
            std::vector<Cell> kept;
            for (size_t i = m_farObjectQueueNext; i < m_farObjectQueue.size(); ++i)
            {
                const Cell cell = m_farObjectQueue[i];
                if (inRadius(cell) && wanted(cell.first, cell.second)) kept.push_back(cell);
            }
            for (int y = centerY - radius; y <= centerY + radius; ++y)
                for (int x = centerX - radius; x <= centerX + radius; ++x)
                    if (!inOld(x, y) && wanted(x, y)) kept.emplace_back(x, y);
            m_farObjectQueue = std::move(kept);
        }
        else
        {
            m_farObjectQueue.clear();
            for (int y = centerY - radius; y <= centerY + radius; ++y)
                for (int x = centerX - radius; x <= centerX + radius; ++x)
                    if (wanted(x, y)) m_farObjectQueue.emplace_back(x, y);
        }
        m_farObjectQueueNext = 0;
        // Nearest block first, then nearest cell, so blocks complete one
        // after another and each is prepared once.
        const auto rank = [&](Cell cell) {
            const Cell block = blockOf(cell);
            return std::pair{
                std::max(std::abs(block.first - centerBlockX), std::abs(block.second - centerBlockY)),
                std::max(std::abs(cell.first - centerX), std::abs(cell.second - centerY)) };
        };
        std::sort(m_farObjectQueue.begin(), m_farObjectQueue.end(), [&](Cell a, Cell b) {
            const Cell ba = blockOf(a), bb = blockOf(b);
            const auto ra = rank(a), rb = rank(b);
            if (ra.first != rb.first) return ra.first < rb.first;
            if (ba != bb) return ba < bb;
            return ra.second != rb.second ? ra.second < rb.second : a < b;
        });
        // Blocks whose cells all stayed inside (or outside) the far square
        // keep their members: re-checked from the cache. Blocks on the band
        // between the old and new squares walk their cells again.
        for (int by = blockMinY; by <= blockMaxY; ++by)
            for (int bx = blockMinX; bx <= blockMaxX; ++bx)
            {
                bool walk = !stepped;
                if (stepped)
                {
                    const int x0 = bx * blockCells, x1 = x0 + blockCells - 1;
                    const int y0 = by * blockCells, y1 = y0 + blockCells - 1;
                    const auto inside = [&](int cx, int cy) {
                        return x0 >= cx - radius && x1 <= cx + radius && y0 >= cy - radius && y1 <= cy + radius;
                    };
                    const auto outside = [&](int cx, int cy) {
                        return x1 < cx - radius || x0 > cx + radius || y1 < cy - radius || y0 > cy + radius;
                    };
                    walk = !((inside(centerX, centerY) && inside(oldCenter.first, oldCenter.second)) ||
                             (outside(centerX, centerY) && outside(oldCenter.first, oldCenter.second)));
                }
                if (walk) m_farUrgentBlocks.insert({bx, by});
                else m_farRecheckBlocks.insert({bx, by});
            }
        for (auto it = m_farObjectBlocks.begin(); it != m_farObjectBlocks.end(); )
        {
            const Cell key = it->first;
            if (key.first >= blockMinX && key.first <= blockMaxX &&
                key.second >= blockMinY && key.second <= blockMaxY) { ++it; continue; }
            RemoveFarBlockObjects(it->second);
            DrainFarBlockBuild(it->second);
            m_farDirtyBlocks.erase(key);
            m_farUrgentBlocks.erase(key);
            m_farRecheckBlocks.erase(key);
            it = m_farObjectBlocks.erase(it);
        }
    }

    // Schedule queued cells, a few small jobs at a time. Placement generation
    // builds each cell's terrain and object layers, so spread it over more
    // than two threads on wide CPUs: a 24 km world has ~16k far cells.
    // While a large backlog remains (the first fill of the far radius, or a
    // teleport) half the cores work on it: with 4 jobs the landscape's
    // 16,800 far cells took ~30 s of the load on a 32-thread CPU. In play,
    // where a cell crossing queues a row of cells, the small count keeps
    // the frame's own workers free.
    // ENGINE_FAR_OBJECT_JOBS=<n> fixes the count (for A/B runs).
    const auto scheduleStart = std::chrono::steady_clock::now();
    size_t scheduledCells = 0;
    const size_t backlog = m_farObjectQueue.size() - std::min(m_farObjectQueueNext, m_farObjectQueue.size());
    static const size_t fixedJobs = []
    {
        const char* setting = std::getenv("ENGINE_FAR_OBJECT_JOBS");
        return setting ? size_t(std::clamp(std::atoi(setting), 0, 64)) : size_t(0);
    }();
    const size_t maximumJobs = fixedJobs ? fixedJobs : backlog > 512u
        ? std::clamp<size_t>(std::thread::hardware_concurrency() / 2u, 2u, 16u)
        : std::clamp<size_t>(std::thread::hardware_concurrency() / 8u, 2u, 6u);
    constexpr size_t cellsPerJob = 8;
    if (m_farObjectJobs.size() < maximumJobs && m_farObjectQueueNext < m_farObjectQueue.size())
    {
        FarObjectInputs inputs;
        inputs.cellsX = cellsX; inputs.cellsY = cellsY;
        inputs.cellWidth = cellWidth; inputs.cellDepth = cellDepth;
        inputs.builder = m_proceduralBuilder;
        // Far terrain is meshed from the volume (no two-triangle far cells
        // to move placements onto).
        inputs.snapToFarSurface = false;
        inputs.generator = m_objectLayerGenerator;
        inputs.field = GetTerrainField();
        inputs.layerNames = m_objectLayerNames;
        inputs.nearReach = std::max(0, loadedRadius) * std::min(cellsX * cellWidth, cellsY * cellDepth);
        inputs.keepMeshes = farObjectMeshes;
        for (const auto& [name, settings] : m_objectLayerSettings)
            inputs.impostorLayers[name] = settings.farImpostors ? settings.farImpostorDistance : 0.f;
        while (m_farObjectJobs.size() < maximumJobs && m_farObjectQueueNext < m_farObjectQueue.size())
        {
            std::vector<FarCellInput> batch;
            FarObjectJob job;
            while (m_farObjectQueueNext < m_farObjectQueue.size() && batch.size() < cellsPerJob)
            {
                const Cell cell = m_farObjectQueue[m_farObjectQueueNext++];
                if ((m_farObjectCells.count(cell) && !m_farObjectStale.count(cell)) || m_farObjectPending.count(cell)) continue;
                FarCellInput input;
                input.cell = cell;
                if (const auto saved = m_cells.find(input.cell); saved != m_cells.end())
                {
                    input.hasSavedTerrain = true;
                    input.savedTerrain = saved->second;
                }
                // Archive-only cells: the job reads their layers.
                if (!m_objectLayers.count(input.cell) &&
                    !(UsesObjectFiles(input.cell) && ObjectFileCells().count(input.cell)) &&
                    m_proceduralCells.count(input.cell))
                {
                    if (auto archive = GetObjectArchive(); archive && archive->Covers(input.cell))
                        input.archive = std::move(archive);
                }
                else
                    GetSavedObjectLayers(input.cell, input.savedLayers);
                job.cells.push_back(input.cell);
                ++scheduledCells;
                m_farObjectPending.insert(input.cell);
                batch.push_back(std::move(input));
            }
            if (batch.empty()) break;
            job.result = std::async(std::launch::async,
                [inputs, batch = std::move(batch)]() mutable {
                    std::vector<std::pair<Cell, FarObjectCell>> cells;
                    for (auto& input : batch)
                    {
                        if (input.archive)
                        {
                            JsonValue layers;
                            if (input.archive->ReadCellLayers(input.cell, layers) && layers.ArraySize())
                                input.savedLayers = std::move(layers);
                            input.archive.reset();
                        }
                        FarObjectCell data;
                        try
                        {
                            std::vector<TerrainObjectLayer::Placement> standIns;
                            data.placements = std::make_shared<const std::vector<TerrainObjectLayer::Placement>>(
                                FarPlacements(inputs, input, &data.cullDistances, &data.impostorDistances,
                                    &standIns));
                            if (!standIns.empty())
                                data.standIns = std::make_shared<const std::vector<TerrainObjectLayer::Placement>>(
                                    std::move(standIns));
                        }
                        catch (...) {}
                        cells.emplace_back(input.cell, std::move(data));
                    }
                    return cells;
                });
            m_farObjectJobs.push_back(std::move(job));
        }
    }
    // ENGINE_FAR_OBJECT_LOG=1: the cells still being computed (a job that never returns holds
    // the far objects unsettled), every 300 frames.
    static const bool pendingLog = std::getenv("ENGINE_FAR_OBJECT_LOG") != nullptr;
    if (pendingLog && !m_farObjectPending.empty() && scene->GetFrameIndex() % 300 == 0)
    {
        std::string line;
        for (const Cell cell : m_farObjectPending)
            line += " " + std::to_string(cell.first) + "," + std::to_string(cell.second);
        std::printf("[FarObjects] f%llu %zu job(s), %zu queued, computing:%s\n",
            static_cast<unsigned long long>(scene->GetFrameIndex()), m_farObjectJobs.size(),
            m_farObjectQueue.size() - std::min(m_farObjectQueueNext, m_farObjectQueue.size()), line.c_str());
    }

    // A loaded cell takes over from the far block only once its own object
    // layers have built their instances; until then the far trees stay,
    // so trees never blink out while a cell streams in. Only loaded and
    // latched cells can change state, so only they are checked. Latching
    // keeps periodic source re-checks from rebuilding far blocks.
    const auto coveredStart = std::chrono::steady_clock::now();
    auto* provider = scene->GetGraphicsProvider();
    for (auto it = m_farNearCovered.begin(); it != m_farNearCovered.end(); )
    {
        const auto found = m_loaded.find(it->first);
        if (found != m_loaded.end() && found->second == it->second &&
            found->second && found->second->Owner) { ++it; continue; }
        m_farUrgentBlocks.insert(blockOf(it->first));
        m_farSyncBlocks.insert(blockOf(it->first));
        ++TerrainEvents::uncovered;
        TerrainEvents::Nearest(TerrainEvents::uncoveredNearest,
            std::max(std::abs(it->first.first - centerX), std::abs(it->first.second - centerY)));
        TerrainEvents::Log(scene->GetFrameIndex(), "uncover", it->first.first, it->first.second,
            std::max(std::abs(it->first.first - centerX), std::abs(it->first.second - centerY)));
        it = m_farNearCovered.erase(it);
    }
    // ENGINE_CELL_HANDOVER=0 swaps cells in one frame as before (A/B runs).
    static const bool handoverEnabled = [] {
        const char* value = std::getenv("ENGINE_CELL_HANDOVER");
        return !(value && value[0] == '0'); }();
    const float handoverSeconds = handoverEnabled
        ? std::clamp(scene->settings.lodTransitionSeconds, 0.f, 2.f) : 0.f;
    const auto handoverNow = std::chrono::steady_clock::now();
    const std::set<Cell> editCells = PlacementEditCells();
    for (const auto& [cell, terrain] : m_loaded)
    {
        if (!terrain || !terrain->Owner || m_farNearCovered.count(cell)) continue;
        bool complete = true;
        for (const auto* child : terrain->Owner->Children)
            if (const auto* layer = child ? child->GetComponent<TerrainObjectLayer>() : nullptr)
                if (!layer->IsPrefabPreparationComplete(provider)) { complete = false; break; }
        // With near blocks the cell's trees are drawn by its blocks.
        if (complete && !NearObjectsReady(cell, *terrain)) complete = false;
        const int cellDistance = std::max(std::abs(cell.first - centerX), std::abs(cell.second - centerY));
        if (!complete)
        {
            // A fade under way holds rather than restarts: a near block
            // re-preparing because a neighbour joined it reports "not ready"
            // for a few frames while it keeps drawing its previous batches,
            // which hold this cell. Cancelling made the trees of every cell in
            // the block vanish and fade in again (16-25 restarts per run at
            // 250 m/s, 2026-11-27). It completes once ready again.
            if (m_handoverStart.count(cell))
                TerrainEvents::Log(scene->GetFrameIndex(), "handover_hold", cell.first, cell.second, cellDistance);
            continue;
        }
        // Cross-fade from the far trees first (CellHandover); the far
        // block keeps the cell until the fade is done. Only within the loaded
        // radius: a cell kept by the unload margin is on its way out and stays
        // with the far trees (it finished its handover and unloaded a few
        // frames later).
        if (handoverSeconds > 0.f && !m_handoverStart.count(cell) &&
            cellDistance > FullDetailRadius() && !editCells.count(cell))
            continue;
        if (handoverSeconds > 0.f)
        {
            const glm::dvec3 startEye = ViewEye().value_or(glm::dvec3(0.0));
            const auto [entry, started] = m_handoverStart.emplace(cell, HandoverStart{handoverNow, startEye});
            if (started)
            {
                ++TerrainEvents::handoverStarted;
                TerrainEvents::Nearest(TerrainEvents::handoverNearest, cellDistance);
                TerrainEvents::Log(scene->GetFrameIndex(), "handover_start", cell.first, cell.second, cellDistance);
            }
            if (HandoverProgress(entry->second) < 1.f) continue;
            m_handoverStart.erase(cell);
            ++TerrainEvents::handoverFaded;
            TerrainEvents::Log(scene->GetFrameIndex(), "handover_done", cell.first, cell.second, cellDistance);
        }
        else
        {
            ++TerrainEvents::handoverAbrupt;
            TerrainEvents::Nearest(TerrainEvents::handoverNearest, cellDistance);
            TerrainEvents::Log(scene->GetFrameIndex(), "handover_abrupt", cell.first, cell.second, cellDistance);
        }
        // ENGINE_FAR_OBJECT_LOG=1: how close to the camera's cell a cell's own
        // trees take over from the far trees (in cells).
        static const bool takeoverLog = std::getenv("ENGINE_FAR_OBJECT_LOG") != nullptr;
        if (takeoverLog)
            std::printf("[FarObjects] takeover at %d cells\n",
                std::max(std::abs(cell.first - centerX), std::abs(cell.second - centerY)));
        m_farNearCovered[cell] = terrain;
        m_farUrgentBlocks.insert(blockOf(cell));
        if (handoverSeconds > 0.f) m_handoverAwaitBlock[cell] = blockOf(cell);
        else m_farSyncBlocks.insert(blockOf(cell));
    }
    for (auto it = m_handoverStart.begin(); it != m_handoverStart.end(); )
        it = m_loaded.count(it->first) ? std::next(it) : m_handoverStart.erase(it);
    // Far stand-ins (building boxes) leave a loaded cell once its buildings are built, not
    // when the whole cell hands over: that waits for every layer, and the box covered the
    // real building (and its rooms) for minutes while the ruins and ivy prepared. They
    // come back when the cell unloads. Changes apply this frame (sync), so there is no hole.
    for (auto it = m_farStandInsReleased.begin(); it != m_farStandInsReleased.end(); )
    {
        const auto found = m_loaded.find(*it);
        if (found != m_loaded.end() && found->second && found->second->Owner) { ++it; continue; }
        if (m_farStandInsCovered.count(*it)) { ++it; continue; }   // drawn by another system
        m_farUrgentBlocks.insert(blockOf(*it));
        m_farSyncBlocks.insert(blockOf(*it));
        it = m_farStandInsReleased.erase(it);
    }
    for (const auto& [cell, terrain] : m_loaded)
    {
        if (!terrain || !terrain->Owner || m_farStandInsReleased.count(cell)) continue;
        const auto farCell = m_farObjectCells.find(cell);
        if (farCell == m_farObjectCells.end() || !farCell->second.standIns) continue;
        if (!FarStandInsReplaced(*terrain)) continue;
        m_farStandInsReleased.insert(cell);
        m_farUrgentBlocks.insert(blockOf(cell));
        m_farSyncBlocks.insert(blockOf(cell));
    }
    // Cells not loaded that another system draws (SetFarStandInsCovered): released the same way.
    for (const Cell cell : m_farStandInsCovered)
    {
        if (m_farStandInsReleased.count(cell)) continue;
        const auto farCell = m_farObjectCells.find(cell);
        if (farCell == m_farObjectCells.end() || !farCell->second.standIns) continue;
        m_farStandInsReleased.insert(cell);
        m_farUrgentBlocks.insert(blockOf(cell));
        m_farSyncBlocks.insert(blockOf(cell));
    }
    TerrainEvents::handoverActive = static_cast<uint32_t>(m_handoverStart.size());

    // Re-evaluate changed blocks: a block shows its cells that are inside the
    // far radius, computed, and not covered at full detail.
    const double spanX = static_cast<double>(cellsX) * cellWidth;
    const double spanZ = static_cast<double>(cellsY) * cellDepth;
    const int projectLayer = Engine::Rendering::DetailBudget::Get().FindLayerOrDefault(
        farObjectProjectLayer);
    double gatherMs = 0.0;
    size_t localRebuilds = 0, rebuiltPlacements = 0, asyncRebuilds = 0, installedBuilds = 0;
    // ENGINE_FAR_BLOCK_ASYNC=0 builds every block on the main thread (A/B runs).
    static const bool asyncBlockBuilds = [] {
        const char* value = std::getenv("ENGINE_FAR_BLOCK_ASYNC");
        return !(value && value[0] == '0'); }();
    const auto evaluate = [&](Cell key, bool urgent, bool cached = false)
    {
        if (key.first < blockMinX || key.first > blockMaxX ||
            key.second < blockMinY || key.second > blockMaxY) return true;
        uint64_t membership = 1469598103934665603ull;
        std::vector<Cell> members;
        bool outstanding = false;
        const auto cachedBlock = m_farObjectBlocks.find(key);
        const bool reuse = cached && cachedBlock != m_farObjectBlocks.end() && cachedBlock->second.membersValid;
        if (reuse)
        {
            members = cachedBlock->second.members;
            for (const Cell cell : members)
            {
                const auto found = m_farObjectCells.find(cell);
                const bool standIns = found != m_farObjectCells.end() && found->second.standIns &&
                    !m_farStandInsReleased.count(cell);
                membership = (membership ^ (static_cast<uint64_t>(cell.first - key.first * blockCells) |
                    static_cast<uint64_t>(cell.second - key.second * blockCells) << 8 |
                    static_cast<uint64_t>(standIns ? 1 : 0) << 16 |
                    static_cast<uint64_t>(found != m_farObjectCells.end() ? found->second.revision : 0) << 20)) * 1099511628211ull;
            }
        }
        else
        for (int y = key.second * blockCells; y < (key.second + 1) * blockCells; ++y)
            for (int x = key.first * blockCells; x < (key.first + 1) * blockCells; ++x)
            {
                if (!inRadius({x, y}) || m_farNearCovered.count({x, y})) continue;
                const auto found = m_farObjectCells.find({x, y});
                if (found == m_farObjectCells.end())
                {
                    outstanding = outstanding || HasCell(x, y);
                    continue;
                }
                const bool standIns = found->second.standIns && !m_farStandInsReleased.count({x, y});
                if ((!found->second.placements || found->second.placements->empty()) && !standIns) continue;
                members.emplace_back(x, y);
                membership = (membership ^ (static_cast<uint64_t>(x - key.first * blockCells) |
                    static_cast<uint64_t>(y - key.second * blockCells) << 8 |
                    static_cast<uint64_t>(standIns ? 1 : 0) << 16 |
                    static_cast<uint64_t>(found->second.revision) << 20)) * 1099511628211ull;
            }
        // New data waits for the rest of the block; coverage and radius
        // changes apply at once so near and far never overlap or leave holes.
        if (outstanding && !urgent) return false;
        // How far the block lies from the camera's cell, in cells.
        const int gapCells = std::max({0, key.first * blockCells - centerX,
            centerX - ((key.first + 1) * blockCells - 1), key.second * blockCells - centerY,
            centerY - ((key.second + 1) * blockCells - 1)});
        // Assets with a cull distance (cliff pieces) leave blocks that lie
        // wholly beyond it, so those blocks carry no batches for them.
        std::map<std::string, float> cullDistances;
        std::map<std::string, float> impostorDistances;
        if (reuse)
        {
            cullDistances = cachedBlock->second.cullDistances;
            impostorDistances = cachedBlock->second.impostorDistances;
        }
        else
            for (const Cell& cell : members)
            {
                const auto& farCell = m_farObjectCells[cell];
                for (const auto& [asset, distance] : farCell.cullDistances)
                    cullDistances[asset] = std::max(cullDistances[asset], distance);
                for (const auto& [asset, distance] : farCell.impostorDistances)
                {
                    const auto [entry, added] = impostorDistances.try_emplace(asset, distance);
                    if (!added) entry->second = std::min(entry->second, distance);
                }
            }
        const double blockDistance = static_cast<double>(std::max(0, gapCells - 1)) * std::min(spanX, spanZ);
        std::set<std::string> beyondCull;
        for (const auto& [asset, distance] : cullDistances)
            if (blockDistance > distance) beyondCull.insert(asset);
        if (!cullDistances.empty())
            membership = (membership ^ (0x63756c6cull + beyondCull.size())) * 1099511628211ull;
        if (members.empty())
        {
            if (const auto found = m_farObjectBlocks.find(key); found != m_farObjectBlocks.end())
            {
                RemoveFarBlockObjects(found->second);
                DrainFarBlockBuild(found->second);
                m_farObjectBlocks.erase(found);
            }
            return true;
        }
        auto& block = m_farObjectBlocks[key];
        if (!reuse)
        {
            block.members = members;
            block.cullDistances = cullDistances;
            block.impostorDistances = impostorDistances;
            block.membersValid = !outstanding;
        }
        if (block.build.valid())
        {
            if (block.buildMembership == membership) return true;
            DrainFarBlockBuild(block);   // superseded
        }
        if (block.object && block.membership == membership) return true;
        if (!block.object)
        {
            block.object = scene->AddObject("Far objects " +
                std::to_string(key.first) + "," + std::to_string(key.second));
            block.object->runtimeOnly = true;
            block.object->layer = projectLayer;
            scene->MoveObject(block.object, Owner,
                Engine::Scene::Scene::ObjectPlacement::AsChild);
            block.object->transform.position = {
                static_cast<double>(key.first) * blockCells * spanX, 0.0,
                static_cast<double>(key.second) * blockCells * spanZ};
            block.layer = block.object->AddComponent<TerrainObjectLayer>();
            block.layer->layerName = "Far objects";
            block.layer->handoverRole = 2;   // far trees (CellHandover)
            // Nothing collides out there: far prefabs with colliders (the
            // city's building boxes) would otherwise make one per placement.
            block.layer->suppressPrefabColliders = true;
            // Single-level chains: the far assets are already the last LOD.
            // Out to the far canopy distance when there is one: past it
            // the terrain's canopy (from these same placements) takes over.
            block.layer->viewDistance = farCanopyDistance > 0.f ? farCanopyDistance : 100000.f;
            block.layer->lod1Distance = 100000.f;
            block.layer->lod2Distance = 100000.f;
            block.layer->shadowDistance = 0.f;
            // Far trees cast only into the far shadow cascade, which
            // bounds the range; near cascades cull them by their bounds.
            block.layer->farShadowDistance = block.layer->viewDistance;
            // Placements are only ever replaced below, then marked dirty.
            block.layer->placementsChangeOnlyWhenMarked = true;
        }
        // Whole chains (farObjectMeshes): the tree layer's switches and
        // height scaling, so a far tree changes level where a near one does.
        if (farObjectMeshes)
        {
            const TerrainObjectLayer::Settings* source = nullptr;
            for (const auto& [name, settings] : m_objectLayerSettings)
                if (settings.farObjects && (!source || settings.lod2Distance > source->lod2Distance))
                    source = &settings;
            if (source)
            {
                block.layer->layerLodDistances = true;
                block.layer->lod1Distance = source->lod1Distance;
                block.layer->lod2Distance = std::min(source->lod2Distance, block.layer->viewDistance);
                block.layer->lodReferenceHeight = source->lodReferenceHeight;
                block.layer->lodHysteresis = source->lodHysteresis;
            }
        }
        // The block's placements: its cells' (shared, read-only) placements
        // moved into the block. Copying ~17k placements (and the clustering
        // the far forest had then) took 5-8 ms of the main thread a
        // frame flying at 250 m/s (2026-11-26), so blocks away from the loaded
        // cells build on a worker and install when ready. Blocks next to them
        // build at once: a loaded cell's takeover must hide its far trees in
        // the same frame (no doubled trees, no hole).
        BlockSources sources;
        sources.reserve(members.size());
        for (const Cell& cell : members)
        {
            const auto& farCell = m_farObjectCells[cell];
            const glm::vec3 offset(static_cast<float>((cell.first - key.first * blockCells) * spanX), 0.f,
                static_cast<float>((cell.second - key.second * blockCells) * spanZ));
            if (farCell.placements && !farCell.placements->empty()) sources.push_back({offset, farCell.placements});
            if (farCell.standIns && !m_farStandInsReleased.count(cell)) sources.push_back({offset, farCell.standIns});
        }
        // On the main thread only when a coverage change needs this frame
        // (m_farSyncBlocks); before handover fades every block next to the
        // loaded cells did (the camera's block rebuilt ~1 frame in 5 at 250 m/s).
        const bool nearLoaded = m_farSyncBlocks.count(key) != 0;
        if (asyncBlockBuilds && !nearLoaded)
        {
            block.buildMembership = membership;
            block.buildCullDistances = cullDistances;
            block.buildImpostorDistances = impostorDistances;
            block.buildBeyondCull = beyondCull;
            block.build = std::async(std::launch::async,
                [sources = std::move(sources), beyondCull]() {
                    return FarBlockBuilt{BuildFarBlockPlacements(sources, beyondCull)};
                });
            ++asyncRebuilds;
            return true;
        }
        const auto gatherStart = std::chrono::steady_clock::now();
        FarBlockBuilt built{BuildFarBlockPlacements(sources, beyondCull)};
        gatherMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - gatherStart).count();
        rebuiltPlacements += built.trees.size();
        ++localRebuilds;
        InstallFarBlockPlacements(block, std::move(built), cullDistances, beyondCull, impostorDistances,
            membership);
        ++TerrainEvents::farBlockRebuilds;
        TerrainEvents::Log(scene->GetFrameIndex(), "far_block", key.first, key.second, gapCells);
        return true;
    };
    // ENGINE_FAR_OBJECT_LOG=1: where a slow update goes (rebuilt blocks,
    // their placements, and the preparation latch below).
    static const bool farLog = std::getenv("ENGINE_FAR_OBJECT_LOG") != nullptr;
    const auto rebuildStart = std::chrono::steady_clock::now();
    const size_t dirtyCount = m_farUrgentBlocks.size() + m_farDirtyBlocks.size();
    // A block that is still computing is not kept dirty: each finished job
    // marks its blocks again, and the last one triggers the full rebuild.
    for (const Cell key : m_farUrgentBlocks)
    {
        evaluate(key, true);
        m_farDirtyBlocks.erase(key);
        m_farRecheckBlocks.erase(key);
    }
    m_farUrgentBlocks.clear();
    for (const Cell key : m_farDirtyBlocks)
    {
        evaluate(key, false);
        m_farRecheckBlocks.erase(key);
    }
    m_farDirtyBlocks.clear();
    for (const Cell key : m_farRecheckBlocks)
        evaluate(key, true, true);
    m_farRecheckBlocks.clear();
    m_farSyncBlocks.clear();

    // Install finished worker builds; let superseded ones finish.
    for (auto& [key, block] : m_farObjectBlocks)
        if (block.build.valid() && block.build.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
        {
            FarBlockBuilt built;
            try { built = block.build.get(); }
            catch (...) { continue; }
            if (!block.layer) continue;
            InstallFarBlockPlacements(block, std::move(built), block.buildCullDistances,
                block.buildBeyondCull, block.buildImpostorDistances, block.buildMembership);
            ++installedBuilds;
            ++TerrainEvents::farBlockInstalls;
            TerrainEvents::Log(scene->GetFrameIndex(), "far_block_install", key.first, key.second, -1);
        }
    m_farBlockDraining.erase(std::remove_if(m_farBlockDraining.begin(), m_farBlockDraining.end(), [](auto& build) {
        return !build.valid() || build.wait_for(std::chrono::seconds(0)) == std::future_status::ready; }),
        m_farBlockDraining.end());

    const auto latchStart = std::chrono::steady_clock::now();
    size_t latched = 0, unprepared = 0;
    // Latch blocks whose instances finished preparing (see FarObjectBlock).
    for (auto& [key, block] : m_farObjectBlocks)
        if (!block.prepared && block.layer)
        {
            ++unprepared;
            if (block.layer->IsPrefabPreparationComplete(provider)) { block.prepared = true; ++latched; }
        }
    for (auto it = m_handoverAwaitBlock.begin(); it != m_handoverAwaitBlock.end(); )
    {
        const auto found = m_farObjectBlocks.find(it->second);
        const bool settled = found == m_farObjectBlocks.end() ||
            (found->second.prepared && !found->second.build.valid());
        it = settled || !m_farNearCovered.count(it->first) ? m_handoverAwaitBlock.erase(it) : std::next(it);
    }
    PublishCellHandover(centerX, centerY);
    if (farLog)
    {
        const auto now = std::chrono::steady_clock::now();
        const double rebuildMs = std::chrono::duration<double, std::milli>(latchStart - rebuildStart).count();
        const double latchMs = std::chrono::duration<double, std::milli>(now - latchStart).count();
        if (std::chrono::duration<double, std::milli>(now - scanStart).count() > 5.0)
            std::printf("[FarObjects] scan %.1f, schedule %zu cells %.1f, covered %.1f, rebuild %zu blocks %.1f "
                "(%zu here, %zu placements %.1f ms; %zu to workers, %zu installed), latch %zu/%zu %.1f ms\n",
                std::chrono::duration<double, std::milli>(scheduleStart - scanStart).count(),
                scheduledCells, std::chrono::duration<double, std::milli>(coveredStart - scheduleStart).count(),
                std::chrono::duration<double, std::milli>(rebuildStart - coveredStart).count(),
                dirtyCount, rebuildMs, localRebuilds, rebuiltPlacements, gatherMs,
                asyncRebuilds, installedBuilds, latched, unprepared, latchMs);
    }
}
}
