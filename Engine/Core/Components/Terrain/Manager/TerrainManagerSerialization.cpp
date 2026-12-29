#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Terrain/Objects/TerrainObjectLayer.h"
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

namespace Engine::Components
{
TerrainManager::JsonValue TerrainManager::Serialize() const
{
    JsonValue out = Component::Serialize();
    out.Set("cellsX", JsonValue(cellsX)).Set("cellsY", JsonValue(cellsY))
        .Set("cellWidth", JsonValue(cellWidth)).Set("cellDepth", JsonValue(cellDepth))
        .Set("loadedRadius", JsonValue(loadedRadius))
        .Set("unloadMarginCells", JsonValue(unloadMarginCells))
        .Set("editorRadius", JsonValue(editorRadius))
        .Set("farRadius", JsonValue(farRadius))
        .Set("lod2Radius", JsonValue(lod2Radius))
        .Set("lod4Radius", JsonValue(lod4Radius))        .Set("maxLodChangesPerUpdate", JsonValue(maxLodChangesPerUpdate))
        .Set("maxLoadsPerUpdate", JsonValue(maxLoadsPerUpdate))
        .Set("maxUnloadsPerUpdate", JsonValue(maxUnloadsPerUpdate))
        .Set("asyncStreaming", JsonValue(asyncStreaming))
        .Set("prefetchAdjacentCells", JsonValue(prefetchAdjacentCells))
        .Set("proceduralOakMeadow", JsonValue(proceduralOakMeadow))
        .Set("maxPreparedCells", JsonValue(maxPreparedCells))
        .Set("maxUploadsPerUpdate", JsonValue(maxUploadsPerUpdate))
        .Set("farVolumeDetail", JsonValue(farVolumeDetail))
        .Set("farVolumeStepMetres", JsonValue(farVolumeStepMetres))
        .Set("farVolumeInstallMilliseconds", JsonValue(farVolumeInstallMilliseconds))
        .Set("virtualTexture", JsonValue(virtualTexture))
        .Set("distantGrass", JsonValue(distantGrass))
        .Set("virtualTextureLevels", JsonValue(virtualTextureLevels))
        .Set("virtualTextureResolution", JsonValue(virtualTextureResolution))
        .Set("virtualTextureTexelMillimetres", JsonValue(virtualTextureTexelMillimetres))
        .Set("farObjectRadius", JsonValue(farObjectRadius))
        .Set("maxCommitMilliseconds", JsonValue(maxCommitMilliseconds))
        .Set("farObjectBlockCells", JsonValue(farObjectBlockCells))
        .Set("farObjectMeshes", JsonValue(farObjectMeshes))
        .Set("nearObjectBlockCells", JsonValue(nearObjectBlockCells))
        .Set("volumeSampleSpacing", JsonValue(volumeSampleSpacing))
        .Set("volumeLod1Distance", JsonValue(volumeLod1Distance))
        .Set("volumeLod2Distance", JsonValue(volumeLod2Distance))
        .Set("volumeLod3Distance", JsonValue(volumeLod3Distance))
        .Set("volumeScreenError", JsonValue(volumeScreenError))
        .Set("volumeDetailDistance", JsonValue(volumeDetailDistance))
        .Set("volumeFixedEdges", JsonValue(volumeFixedEdges))
        .Set("volumeSteepLayer", JsonValue(volumeSteepLayer))
        .Set("volumeRockMaterial", JsonValue(volumeRockMaterial))
        .Set("farObjectProjectLayer", JsonValue(farObjectProjectLayer))
        .Set("farCanopyDistance", JsonValue(farCanopyDistance))
        .Set("batchFarCells", JsonValue(batchFarCells))
        .Set("fastRuntimeLighting", JsonValue(fastRuntimeLighting))
        .Set("longRangeShadows", JsonValue(longRangeShadows))
        .Set("longRangeShadowSoftness", JsonValue(longRangeShadowSoftness))
        .Set("stochasticTerrainVariation", JsonValue(stochasticTerrainVariation))
        .Set("terrainMacroColorEnabled", JsonValue(terrainMacroColorEnabled))
        .Set("macroColorMap", JsonValue(macroColorMap))
        .Set("macroColorNear", JsonValue(macroColorNear))
        .Set("macroColorFar", JsonValue(macroColorFar))
        .Set("distantPaint", JsonValue(distantPaint))
        .Set("canopyRelief", JsonValue(canopyRelief))
        .Set("paintResolution", JsonValue(paintResolution))
        .Set("reliefMapping", JsonValue(reliefMapping))
        .Set("reliefShadows", JsonValue(reliefShadows))
        .Set("reliefStrength", JsonValue(reliefStrength))
        .Set("reliefDistance", JsonValue(reliefDistance))
        .Set("reliefSteps", JsonValue(reliefSteps))
        .Set("measurementGrid", JsonValue(measurementGrid))
        .Set("generateColliders", JsonValue(generateColliders))
        .Set("streamCollidersByDistance",
            JsonValue(streamCollidersByDistance))
        .Set("manageAuthoredCellColliders", JsonValue(manageAuthoredCellColliders))
        .Set("streamedPrefabPath", JsonValue(streamedPrefabPath))
        .Set("reuseStreamedPrefabCells", JsonValue(reuseStreamedPrefabCells))
        .Set("streamedPrefabCellName", JsonValue(streamedPrefabCellName))
        .Set("streamedPrefabHalfExtent", JsonValue(streamedPrefabHalfExtent))
        .Set("streamedPrefabRadius", JsonValue(streamedPrefabRadius))
        .Set("colliderActivationDistance", JsonValue(colliderActivationDistance))
        .Set("cpuBudgetMiB", JsonValue(cpuBudgetMiB))
        .Set("gpuBudgetMiB", JsonValue(gpuBudgetMiB))
        .Set("cacheBudgetMiB", JsonValue(cacheBudgetMiB))
        .Set("viewerObjectName", JsonValue(viewerObjectName))
        .Set("viewerFollowsGameCamera", JsonValue(viewerFollowsGameCamera))
        .Set("cellDataDirectory", JsonValue(cellDataDirectory))
        .Set("objectArchive", JsonValue(objectArchive))
        .Set("heightArchive", JsonValue(heightArchive))
        .Set("paintArchive", JsonValue(paintArchive))
        .Set("cacheDirectory", JsonValue(cacheDirectory))
        .Set("defaultPaintLayer", JsonValue(defaultPaintLayer))
        .Set("layerRepeatMetres", JsonValue(layerRepeatMetres))
        .Set("archiveFarTerrain", JsonValue(archiveFarTerrain))
        .Set("archiveColorBrightness", JsonValue(archiveColorBrightness))
        .Set("steepMaterial", JsonValue(steepMaterial))
        .Set("canopyCrownTable", JsonValue(canopyCrownTable))
        .Set("runtimeBakeDirectory", JsonValue(runtimeBakeDirectory));
    out.Set("requireRuntimeBake", JsonValue(requireRuntimeBake));
    if (generatorSettings)
        out.Set("generatorSettings", SerializeLandscapeGeneratorSettings(*generatorSettings));
    JsonValue objectLayerNames = JsonValue::MakeArray();
    for (const auto& name : m_objectLayerNames)
        objectLayerNames.Push(JsonValue(name));
    out.Set("objectLayerNames", std::move(objectLayerNames));
    if (!m_objectLayerSettings.empty())
    {
        JsonValue settings = JsonValue::MakeArray();
        for (const auto& [name, layer] : m_objectLayerSettings)
            settings.Push(JsonValue::MakeObject().Set("name", JsonValue(name)).Set("settings", layer.Serialize()));
        out.Set("objectLayerSettings", std::move(settings));
    }
    // Procedural cells' objects: their files (written now when changed),
    // listed by revision so a snapshot can be restored (undo).
    SaveObjectFiles();
    // Painted foliage (TerrainFoliage.h): its files, listed by content.
    SaveFoliageFiles();
    if (!cellDataDirectory.empty())
    {
        std::set<Cell> foliageCells;
        for (const auto& [cell, foliage] : m_foliage)
            if (foliage && !foliage->Empty()) foliageCells.insert(cell);
        std::error_code error;
        if (std::filesystem::is_directory(CellDataFolder(), error))
            for (const auto& entry : std::filesystem::directory_iterator(CellDataFolder(), error))
            {
                int x = 0, z = 0;
                if (entry.path().extension() == ".foliage" &&
                    std::sscanf(entry.path().stem().string().c_str(), "%d_%d", &x, &z) == 2)
                    foliageCells.insert({x, z});
            }
        JsonValue foliage = JsonValue::MakeArray();
        for (const Cell cell : foliageCells)
            if (const auto painted = GetFoliage(cell); !painted->Empty())
                foliage.Push(JsonValue::MakeObject().Set("x", JsonValue(cell.first))
                    .Set("y", JsonValue(cell.second))
                    .Set("signature", JsonValue(std::to_string(painted->Signature()))));
        out.Set("foliageFiles", std::move(foliage));
    }
    if (!cellDataDirectory.empty())
    {
        JsonValue files = JsonValue::MakeArray();
        for (const Cell cell : ObjectFileCells())
            files.Push(JsonValue::MakeObject().Set("x", JsonValue(cell.first))
                .Set("y", JsonValue(cell.second))
                .Set("revision", JsonValue(std::to_string(ObjectFileRevision(cell)))));
        out.Set("objectFiles", std::move(files));
    }
    JsonValue objectLayerCells = JsonValue::MakeArray();
    for (const auto& [cell, stored] : m_objectLayers)
    {
        if (UsesObjectFiles(cell)) continue;
        JsonValue layers = stored;
        if (const auto loaded = m_loaded.find(cell); loaded != m_loaded.end())
        {
            layers = JsonValue::MakeArray();
            if (loaded->second && loaded->second->Owner)
                for (const auto* child : loaded->second->Owner->Children)
                    if (child)
                        if (const auto* layer = child->GetComponent<TerrainObjectLayer>())
                            layers.Push(layer->Serialize());
        }
        if (layers.ArraySize())
            objectLayerCells.Push(JsonValue::MakeObject()
                .Set("x", JsonValue(cell.first))
                .Set("y", JsonValue(cell.second))
                .Set("layers", std::move(layers)));
    }
    for (const auto& [cell, loaded] : m_loaded)
        if (!m_objectLayers.count(cell) && !UsesObjectFiles(cell) && loaded && loaded->Owner)
        {
            JsonValue layers = JsonValue::MakeArray();
            for (const auto* child : loaded->Owner->Children)
                if (child)
                    if (const auto* layer = child->GetComponent<TerrainObjectLayer>())
                        layers.Push(layer->Serialize());
            if (layers.ArraySize())
                objectLayerCells.Push(JsonValue::MakeObject()
                    .Set("x", JsonValue(cell.first))
                    .Set("y", JsonValue(cell.second))
                    .Set("layers", std::move(layers)));
        }
    out.Set("objectLayerCells", std::move(objectLayerCells));
    for (const auto& content : m_cellContent) content->Serialize(out);
    JsonValue cells = JsonValue::MakeArray();
    for (const auto& [cell, data] : m_cells)
    {
        const auto found = m_loaded.find(cell);
        cells.Push(JsonValue::MakeObject().Set("x", JsonValue(cell.first))
            .Set("y", JsonValue(cell.second))
            .Set("terrain", found == m_loaded.end() ? data : found->second->Serialize()));
    }
    std::set<Cell> inlineFallback;
    const auto dirtyEdits = m_dirtyProceduralEdits;
    for (const Cell cell : dirtyEdits)
    {
        const auto found = m_loaded.find(cell);
        if (found == m_loaded.end() || SaveEdit(cell, *found->second)) continue;
        inlineFallback.insert(cell);
        cells.Push(JsonValue::MakeObject().Set("x", JsonValue(cell.first))
            .Set("y", JsonValue(cell.second))
            .Set("terrain", found->second->Serialize()));
    }
    std::map<int, std::vector<int>> rows;
    for (const Cell cell : m_proceduralCells)
        if (!inlineFallback.count(cell)) rows[cell.second].push_back(cell.first);
    JsonValue runs = JsonValue::MakeArray();
    for (auto& [row, columns] : rows)
    {
        std::sort(columns.begin(), columns.end());
        for (size_t i = 0; i < columns.size(); )
        {
            const int start = columns[i];
            int end = start;
            while (++i < columns.size() && columns[i] == end + 1) end = columns[i];
            runs.Push(JsonValue::MakeObject().Set("y", JsonValue(row))
                .Set("start", JsonValue(start)).Set("end", JsonValue(end)));
        }
    }
    JsonValue edits = JsonValue::MakeArray();
    for (const Cell cell : m_editedProcedural)
        if (!inlineFallback.count(cell))
        {
            JsonValue edit = JsonValue::MakeObject().Set("x", JsonValue(cell.first))
                .Set("y", JsonValue(cell.second));
            if (const auto written = m_editSignatures.find(cell); written != m_editSignatures.end())
                edit.Set("signature", JsonValue(std::to_string(written->second)));
            edits.Push(std::move(edit));
        }
    // Volume edits (sculpted rock, carved holes): every cell's list, so a
    // scene snapshot (save, undo history) holds them. The cells' .volumeedit
    // files are their copy for the readers (volume cells, the field, far
    // tiles); Deserialize writes back any that differ.
    {
        std::set<Cell> owners = VolumeEditOwners();
        for (const auto& [cell, list] : m_volumeEdits)
            if (!list.empty()) owners.insert(cell);
        JsonValue volumeEdits = JsonValue::MakeArray();
        for (const Cell cell : owners)
        {
            const auto& list = GetVolumeEdits(cell);
            if (list.empty()) continue;
            JsonValue items = JsonValue::MakeArray();
            for (const auto& edit : list)
            {
                JsonValue numbers = JsonValue::MakeArray();
                for (float value : {float(static_cast<int>(edit.shape)), edit.subtract ? 1.f : 0.f,
                        edit.a.x, edit.a.y, edit.a.z, edit.b.x, edit.b.y, edit.b.z,
                        edit.radius, edit.yaw, edit.blend})
                    numbers.Push(JsonValue(value));
                // Detail, flags (1: detail only) and the mesh path, only
                // when any is set, so other edits save as before.
                if (edit.detail != 1 || edit.detailOnly || edit.shape == TerrainVolumeEdit::Shape::Mesh)
                {
                    numbers.Push(JsonValue(float(edit.detail)));
                    numbers.Push(JsonValue(edit.detailOnly ? 1.f : 0.f));
                    numbers.Push(JsonValue(edit.meshPath));
                    // Merged meshes: the strip's band (-1: not merged) and
                    // the material, only when either is set.
                    if (edit.stitch || !edit.materialPath.empty())
                    {
                        numbers.Push(JsonValue(edit.stitch ? edit.band : -1.f));
                        numbers.Push(JsonValue(edit.materialPath));
                    }
                }
                items.Push(std::move(numbers));
            }
            volumeEdits.Push(JsonValue::MakeObject().Set("x", JsonValue(cell.first))
                .Set("y", JsonValue(cell.second)).Set("edits", std::move(items)));
        }
        out.Set("volumeEdits", std::move(volumeEdits));
    }
    {
        JsonValue layers = JsonValue::MakeArray();
        for (const auto& layer : terrainLayers)
            layers.Push(JsonValue::MakeObject().Set("material", JsonValue(layer.material))
                .Set("preview", JsonValue::MakeArray().Push(JsonValue(layer.preview.x))
                    .Push(JsonValue(layer.preview.y)).Push(JsonValue(layer.preview.z))));
        out.Set("terrainLayers", std::move(layers));
        // The paint files' layout after layer edits (undo snapshots; see
        // TerrainManagerPaintLayers.cpp). None before the first edit.
        if (m_paintLayoutRevision)
            out.Set("paintLayoutRevision", JsonValue(std::to_string(m_paintLayoutRevision)));
    }
    out.Set("cellDataGeneration", JsonValue(CellDataGeneration()));
    out.Set("cells", std::move(cells))
        .Set("proceduralRuns", std::move(runs))
        .Set("editedCells", std::move(edits));
    return out;
}

void TerrainManager::Deserialize(const JsonValue& value)
{
    // A layer change still running was for the layers being replaced.
    StopPaintLayerJob();
    m_paintLayerReloadPending = false;
    for (auto& [cell, object] : m_streamedPrefabCells)
        if (Owner && Owner->GetScene()) Owner->GetScene()->RemoveObject(object);
    m_streamedPrefabCells.clear();
    for (auto* object : m_streamedPrefabPool)
        if (Owner && Owner->GetScene()) Owner->GetScene()->RemoveObject(object);
    m_streamedPrefabPool.clear();
    InvalidatePrepared();
    m_runtimeBakeActive = false;
    m_bakeIndex.clear();
    m_editorStreaming = false;
    m_haveLastCenter = false;
    for (auto& [group, batch] : m_renderBatches)
        if (Owner && Owner->GetScene()) Owner->GetScene()->RemoveObject(batch.object);
    m_renderBatches.clear();
    for (auto it = m_loaded.begin(); it != m_loaded.end(); )
    { Cell cell = it->first; ++it; UnloadCell(cell); }
    Component::Deserialize(value);
    cellsX = std::clamp(value["cellsX"].AsInt(), 1, 512);
    cellsY = std::clamp(value["cellsY"].AsInt(), 1, 512);
    cellWidth = std::max(.001f, value["cellWidth"].AsFloat());
    cellDepth = std::max(.001f, value["cellDepth"].AsFloat());
    loadedRadius = std::clamp(value["loadedRadius"].AsInt(), 0, 32);
    unloadMarginCells = value.Has("unloadMarginCells") ? std::clamp(value["unloadMarginCells"].AsInt(), 0, 8) : 1;
    editorRadius = value.Has("editorRadius")
        ? std::clamp(value["editorRadius"].AsInt(), 0, 32) : 6;
    farRadius = value.Has("farRadius") ? std::clamp(value["farRadius"].AsInt(), -1, 32) : 8;
    lod2Radius = value.Has("lod2Radius") ? std::clamp(value["lod2Radius"].AsInt(), 0, 32) : 8;
    lod4Radius = value.Has("lod4Radius") ? std::clamp(value["lod4Radius"].AsInt(), 0, 32) : 16;    maxLodChangesPerUpdate = value.Has("maxLodChangesPerUpdate")
        ? std::clamp(value["maxLodChangesPerUpdate"].AsInt(), 1, 64) : 4;
    maxLoadsPerUpdate = value.Has("maxLoadsPerUpdate")
        ? std::clamp(value["maxLoadsPerUpdate"].AsInt(), 1, 64) : 2;
    maxUnloadsPerUpdate = value.Has("maxUnloadsPerUpdate")
        ? std::clamp(value["maxUnloadsPerUpdate"].AsInt(), 1, 64) : 4;
    asyncStreaming = value.Has("asyncStreaming") && value["asyncStreaming"].AsBool();
    prefetchAdjacentCells = !value.Has("prefetchAdjacentCells") || value["prefetchAdjacentCells"].AsBool();
    proceduralOakMeadow = value.Has("proceduralOakMeadow") && value["proceduralOakMeadow"].AsBool();
    maxPreparedCells = value.Has("maxPreparedCells")
        ? std::clamp(value["maxPreparedCells"].AsInt(), 1, 64) : 4;
    maxUploadsPerUpdate = value.Has("maxUploadsPerUpdate")
        ? std::clamp(value["maxUploadsPerUpdate"].AsInt(), 1, 64) : 2;
    farVolumeDetail = value.Has("farVolumeDetail")
        ? std::clamp(value["farVolumeDetail"].AsFloat(), 1.f, 16.f) : 2.f;
    farVolumeStepMetres = value.Has("farVolumeStepMetres")
        ? std::clamp(value["farVolumeStepMetres"].AsFloat(), 1.f, 1000.f) : 32.f;
    farVolumeInstallMilliseconds = value.Has("farVolumeInstallMilliseconds")
        ? std::clamp(value["farVolumeInstallMilliseconds"].AsFloat(), .1f, 50.f) : 1.5f;
    virtualTexture = value.Has("virtualTexture") && value["virtualTexture"].AsBool();
    distantGrass = !value.Has("distantGrass") || value["distantGrass"].AsBool();
    virtualTextureLevels = value.Has("virtualTextureLevels")
        ? std::clamp(value["virtualTextureLevels"].AsInt(), 1, 12) : 6;
    virtualTextureResolution = value.Has("virtualTextureResolution")
        ? std::clamp(value["virtualTextureResolution"].AsInt(), 64, 4096) : 2048;
    virtualTextureTexelMillimetres = value.Has("virtualTextureTexelMillimetres")
        ? std::clamp(value["virtualTextureTexelMillimetres"].AsFloat(), .5f, 4000.f) : 4.f;
    maxCommitMilliseconds = value.Has("maxCommitMilliseconds")
        ? std::clamp(value["maxCommitMilliseconds"].AsFloat(), .1f, 100.f) : 2.f;
    farObjectRadius = value.Has("farObjectRadius")
        ? std::clamp(value["farObjectRadius"].AsInt(), 0, 64) : 0;
    farObjectBlockCells = value.Has("farObjectBlockCells")
        ? std::clamp(value["farObjectBlockCells"].AsInt(), 1, 32) : 8;
    farObjectMeshes = value.Has("farObjectMeshes") && value["farObjectMeshes"].AsBool();
    nearObjectBlockCells = value.Has("nearObjectBlockCells")
        ? std::clamp(value["nearObjectBlockCells"].AsInt(), 1, 8) : 1;
    volumeSampleSpacing = value.Has("volumeSampleSpacing")
        ? std::clamp(value["volumeSampleSpacing"].AsFloat(), .25f, 8.f) : 2.f;
    volumeLod1Distance = value.Has("volumeLod1Distance")
        ? std::clamp(value["volumeLod1Distance"].AsFloat(), 8.f, 4000.f) : 64.f;
    volumeLod2Distance = value.Has("volumeLod2Distance")
        ? std::clamp(value["volumeLod2Distance"].AsFloat(), volumeLod1Distance, 4000.f) : 128.f;
    volumeLod3Distance = value.Has("volumeLod3Distance")
        ? std::clamp(value["volumeLod3Distance"].AsFloat(), volumeLod2Distance, 4000.f) : 256.f;
    volumeScreenError = value.Has("volumeScreenError")
        ? std::clamp(value["volumeScreenError"].AsFloat(), 0.f, 64.f) : 12.f;
    volumeDetailDistance = value.Has("volumeDetailDistance")
        ? std::clamp(value["volumeDetailDistance"].AsFloat(), 0.f, 1000.f) : 48.f;
    volumeFixedEdges = !value.Has("volumeFixedEdges") || value["volumeFixedEdges"].AsBool();
    volumeSteepLayer = value.Has("volumeSteepLayer")
        ? std::clamp(value["volumeSteepLayer"].AsInt(), 0, 5) : 4;
    volumeRockMaterial = value.Has("volumeRockMaterial") ? value["volumeRockMaterial"].AsString() : std::string{};
    farObjectProjectLayer = value.Has("farObjectProjectLayer")
        ? value["farObjectProjectLayer"].AsString() : std::string("Trees");
    farCanopyDistance = value.Has("farCanopyDistance")
        ? std::clamp(value["farCanopyDistance"].AsFloat(), 0.f, 100000.f) : 0.f;
    batchFarCells = !value.Has("batchFarCells") || value["batchFarCells"].AsBool();
    fastRuntimeLighting = value.Has("fastRuntimeLighting") &&
        value["fastRuntimeLighting"].AsBool();
    longRangeShadows = !value.Has("longRangeShadows") ||
        value["longRangeShadows"].AsBool();
    longRangeShadowSoftness = value.Has("longRangeShadowSoftness")
        ? std::clamp(value["longRangeShadowSoftness"].AsFloat(), 0.1f, 20.f) : 1.5f;
    stochasticTerrainVariation = value.Has("stochasticTerrainVariation") &&
        value["stochasticTerrainVariation"].AsBool();
    terrainMacroColorEnabled = value.Has("terrainMacroColorEnabled") &&
        value["terrainMacroColorEnabled"].AsBool();
    macroColorMap = !value.Has("macroColorMap") || value["macroColorMap"].AsBool();
    macroColorNear = value.Has("macroColorNear")
        ? std::clamp(value["macroColorNear"].AsFloat(), 0.f, 100000.f) : 256.f;
    macroColorFar = value.Has("macroColorFar")
        ? std::clamp(value["macroColorFar"].AsFloat(), macroColorNear + 1.f, 100000.f) : 640.f;
    distantPaint = !value.Has("distantPaint") || value["distantPaint"].AsBool();
    canopyRelief = value.Has("canopyRelief")
        ? std::clamp(value["canopyRelief"].AsFloat(), 0.f, 1.f) : .6f;
    paintResolution = value.Has("paintResolution")
        ? std::clamp(value["paintResolution"].AsInt(), 0, 16) : 0;
    reliefMapping = !value.Has("reliefMapping") || value["reliefMapping"].AsBool();
    reliefShadows = value.Has("reliefShadows") && value["reliefShadows"].AsBool();
    reliefStrength = value.Has("reliefStrength") ? std::clamp(value["reliefStrength"].AsFloat(), 0.f, 4.f) : 1.f;
    reliefDistance = value.Has("reliefDistance") ? std::clamp(value["reliefDistance"].AsFloat(), 1.f, 100.f) : 15.f;
    reliefSteps = value.Has("reliefSteps") ? std::clamp(value["reliefSteps"].AsFloat(), 4.f, 64.f) : 16.f;
    measurementGrid = value.Has("measurementGrid") &&
        value["measurementGrid"].AsBool();
    generateColliders = value.Has("generateColliders") &&
        value["generateColliders"].AsBool();
    streamCollidersByDistance = !value.Has("streamCollidersByDistance") ||
        value["streamCollidersByDistance"].AsBool();
    manageAuthoredCellColliders = value.Has("manageAuthoredCellColliders") &&
        value["manageAuthoredCellColliders"].AsBool();
    streamedPrefabPath = value.Has("streamedPrefabPath")
        ? value["streamedPrefabPath"].AsString() : std::string{};
    reuseStreamedPrefabCells = value.Has("reuseStreamedPrefabCells") &&
        value["reuseStreamedPrefabCells"].AsBool();
    streamedPrefabCellName = value.Has("streamedPrefabCellName")
        ? value["streamedPrefabCellName"].AsString() : "Terrain Cell";
    streamedPrefabHalfExtent = value.Has("streamedPrefabHalfExtent")
        ? std::clamp(value["streamedPrefabHalfExtent"].AsInt(), 0, 128) : 0;
    streamedPrefabRadius = value.Has("streamedPrefabRadius")
        ? std::clamp(value["streamedPrefabRadius"].AsInt(), 0, 8) : 1;
    colliderActivationDistance = value.Has("colliderActivationDistance")
        ? std::clamp(value["colliderActivationDistance"].AsFloat(), 0.f, 100.f) : 1.f;
    m_authoredCollisionRevision = 0;
    m_authoredCollisionCells.clear();
    m_collisionViewerLocal.reset();
    cpuBudgetMiB = value.Has("cpuBudgetMiB")
        ? std::clamp(value["cpuBudgetMiB"].AsInt(), 1, 16384) : 512;
    gpuBudgetMiB = value.Has("gpuBudgetMiB")
        ? std::clamp(value["gpuBudgetMiB"].AsInt(), 1, 16384) : 256;
    cacheBudgetMiB = value.Has("cacheBudgetMiB")
        ? std::clamp(value["cacheBudgetMiB"].AsInt(), 1, 16384) : 1024;
    viewerObjectName = value["viewerObjectName"].AsString();
    viewerFollowsGameCamera = value.Has("viewerFollowsGameCamera") && value["viewerFollowsGameCamera"].AsBool();
    cellDataDirectory = value.Has("cellDataDirectory")
        ? value["cellDataDirectory"].AsString() : std::string{};
    objectArchive = value.Has("objectArchive") ? value["objectArchive"].AsString() : std::string{};
    for (const auto& content : m_cellContent) content->Deserialize(value);
    heightArchive = value.Has("heightArchive") ? value["heightArchive"].AsString() : std::string{};
    paintArchive = value.Has("paintArchive") ? value["paintArchive"].AsString() : std::string{};
    cacheDirectory = value.Has("cacheDirectory") ? value["cacheDirectory"].AsString() : std::string{};
    defaultPaintLayer = value.Has("defaultPaintLayer") ? value["defaultPaintLayer"].AsInt() : 0;
    layerRepeatMetres = value.Has("layerRepeatMetres") ? value["layerRepeatMetres"].AsFloat() : 2.f;
    archiveFarTerrain = !value.Has("archiveFarTerrain") || value["archiveFarTerrain"].AsBool();
    archiveColorBrightness = value.Has("archiveColorBrightness") ? value["archiveColorBrightness"].AsFloat() : .85f;
    steepMaterial = value.Has("steepMaterial") ? value["steepMaterial"].AsString() : std::string{};
    canopyCrownTable = value.Has("canopyCrownTable") ? value["canopyCrownTable"].AsString() : std::string{};
    generatorSettings.reset();
    if (value["generatorSettings"].IsObject())
        generatorSettings = DeserializeLandscapeGeneratorSettings(value["generatorSettings"]);
    terrainLayers.clear();
    if (value["terrainLayers"].IsArray())
        for (size_t i = 0; i < value["terrainLayers"].ArraySize(); ++i)
        {
            const auto& entry = value["terrainLayers"].ArrayAt(i);
            TerrainLayerSource layer;
            layer.material = entry["material"].AsString();
            if (entry["preview"].ArraySize() >= 3)
                layer.preview = {entry["preview"].ArrayAt(0).AsFloat(), entry["preview"].ArrayAt(1).AsFloat(),
                    entry["preview"].ArrayAt(2).AsFloat()};
            terrainLayers.push_back(std::move(layer));
        }
    m_archiveKey = 0;
    runtimeBakeDirectory = value.Has("runtimeBakeDirectory")
        ? value["runtimeBakeDirectory"].AsString() : std::string{};
    requireRuntimeBake = value.Has("requireRuntimeBake") &&
        value["requireRuntimeBake"].AsBool();
    m_cells.clear();
    m_objectLayerNames.clear();
    const auto& objectLayerNames = value["objectLayerNames"];
    for (size_t i = 0; i < objectLayerNames.ArraySize(); ++i)
    {
        const std::string name = objectLayerNames.ArrayAt(i).AsString();
        if (!name.empty() && std::find(m_objectLayerNames.begin(),
            m_objectLayerNames.end(), name) == m_objectLayerNames.end())
            m_objectLayerNames.push_back(name);
    }
    m_objectLayers.clear();
    m_objectLayerSettings.clear();
    const auto& layerSettings = value["objectLayerSettings"];
    for (size_t i = 0; i < layerSettings.ArraySize(); ++i)
    {
        const auto& entry = layerSettings.ArrayAt(i);
        if (!entry["name"].AsString().empty())
            m_objectLayerSettings[entry["name"].AsString()] =
                TerrainObjectLayer::Settings::Deserialize(entry["settings"]);
    }
    const auto& objectLayerCells = value["objectLayerCells"];
    for (size_t i = 0; i < objectLayerCells.ArraySize(); ++i)
    {
        const auto& entry = objectLayerCells.ArrayAt(i);
        if (entry["layers"].IsArray())
            m_objectLayers[{entry["x"].AsInt(), entry["y"].AsInt()}] =
                entry["layers"];
        const auto& layers = entry["layers"];
        for (size_t j = 0; j < layers.ArraySize(); ++j)
        {
            const std::string name = layers.ArrayAt(j)["layerName"].AsString();
            if (!name.empty() && std::find(m_objectLayerNames.begin(),
                m_objectLayerNames.end(), name) == m_objectLayerNames.end())
                m_objectLayerNames.push_back(name);
        }
    }
    m_proceduralCells.clear();
    m_editedProcedural.clear();
    m_dirtyProceduralEdits.clear();
    m_editSignatures.clear();
    const auto& entries = value["cells"];
    for (size_t i = 0; i < entries.ArraySize(); ++i)
    {
        const auto& entry = entries.ArrayAt(i);
        m_cells[{entry["x"].AsInt(), entry["y"].AsInt()}] = entry["terrain"];
    }
    const auto& runs = value["proceduralRuns"];
    for (size_t i = 0; i < runs.ArraySize(); ++i)
    {
        const auto& entry = runs.ArrayAt(i);
        const int y = entry["y"].AsInt();
        const int start = entry["start"].AsInt();
        const int end = entry["end"].AsInt();
        if (end < start || static_cast<int64_t>(end) - start > 1000000) continue;
        for (int64_t x = start; x <= end; ++x)
        {
            const Cell cell{static_cast<int>(x), y};
            if (!m_cells.count(cell)) m_proceduralCells.insert(cell);
        }
    }
    const auto& legacy = value["proceduralCells"];
    for (size_t i = 0; i < legacy.ArraySize(); ++i)
    {
        const auto& entry = legacy.ArrayAt(i);
        const Cell cell{entry["x"].AsInt(), entry["y"].AsInt()};
        if (!m_cells.count(cell)) m_proceduralCells.insert(cell);
    }
    // Object files: the scene's revisions (undo and redo bring them back);
    // older scenes' saved layers of file-backed cells move to files at the
    // next save.
    m_objectFileCells.reset();
    m_objectFileRevisions.clear();
    m_objectBaseline.clear();
    m_objectFilesPending.clear();
    for (const auto& [cell, layers] : m_objectLayers)
        if (UsesObjectFiles(cell)) m_objectFilesPending.insert(cell);
    // Listed files restore only within one cell data generation (undo); a
    // scene from before a regeneration leaves the re-seated files alone.
    const std::string listedGeneration = value.Has("cellDataGeneration")
        ? value["cellDataGeneration"].AsString() : std::string("0");
    const bool sameGeneration = listedGeneration == CellDataGeneration();
    if (sameGeneration && value.Has("objectFiles")) RestoreObjectFiles(value["objectFiles"]);
    if (sameGeneration && value.Has("foliageFiles")) RestoreFoliageFiles(value["foliageFiles"]);
    // Paint layer edits: the archive and edits back to this scene's layout.
    {
        uint64_t layout = 0;
        if (value.Has("paintLayoutRevision"))
            try { layout = std::stoull(value["paintLayoutRevision"].AsString()); } catch (...) {}
        if (sameGeneration) RestorePaintLayout(layout);
        else m_paintLayoutRevision = layout;
    }
    const auto& edits = value["editedCells"];
    for (size_t i = 0; i < edits.ArraySize(); ++i)
    {
        const auto& entry = edits.ArrayAt(i);
        const Cell cell{entry["x"].AsInt(), entry["y"].AsInt()};
        if (!m_proceduralCells.count(cell)) continue;
        m_editedProcedural.insert(cell);
        if (entry.Has("signature"))
            try { m_editSignatures[cell] = std::stoull(entry["signature"].AsString()); } catch (...) {}
    }
    // After the paint layout, which the files are written in.
    if (sameGeneration) RestoreEditFiles();
    else ForgetEditFiles();
    // The scene's volume edits (Serialize): cells whose file differs are
    // written back, and files of cells the scene has none for are removed.
    // Scenes saved before edits were kept here leave the files alone.
    if (sameGeneration && value.Has("volumeEdits"))
    {
        m_volumeEdits.clear();
        m_stampFootprints.clear();
        std::map<Cell, std::vector<TerrainVolumeEdit>> scene;
        const auto& cells = value["volumeEdits"];
        for (size_t i = 0; i < cells.ArraySize(); ++i)
        {
            const auto& entry = cells.ArrayAt(i);
            auto& list = scene[{entry["x"].AsInt(), entry["y"].AsInt()}];
            const auto& items = entry["edits"];
            for (size_t j = 0; j < items.ArraySize(); ++j)
            {
                const auto& n = items.ArrayAt(j);
                if (n.ArraySize() < 11) continue;
                const auto at = [&](size_t k) { return n.ArrayAt(k).AsFloat(); };
                TerrainVolumeEdit edit;
                edit.shape = static_cast<TerrainVolumeEdit::Shape>(std::clamp(int(std::lround(at(0))), 0, 3));
                edit.subtract = at(1) > .5f;
                edit.a = {at(2), at(3), at(4)};
                edit.b = {at(5), at(6), at(7)};
                edit.radius = at(8); edit.yaw = at(9); edit.blend = at(10);
                if (n.ArraySize() >= 14)
                {
                    const int detail = int(std::lround(at(11)));
                    edit.detail = detail >= 4 ? 4 : detail >= 2 ? 2 : 1;
                    edit.detailOnly = at(12) > .5f;
                    if (n.ArrayAt(13).IsString()) edit.meshPath = n.ArrayAt(13).AsString();
                }
                if (n.ArraySize() >= 16)
                {
                    edit.stitch = at(14) >= 0.f;
                    edit.band = std::max(at(14), 0.f);
                    if (n.ArrayAt(15).IsString()) edit.materialPath = n.ArrayAt(15).AsString();
                }
                if (edit.shape == TerrainVolumeEdit::Shape::Mesh) edit.ResolveMesh();
                list.push_back(edit);
            }
        }
        // Files keep six significant digits: equal within that.
        const auto close = [](float a, float b) { return std::abs(a - b) <= 1e-4f * std::max(1.f, std::abs(a)); };
        const auto closeVec = [&](const glm::vec3& a, const glm::vec3& b) {
            return close(a.x, b.x) && close(a.y, b.y) && close(a.z, b.z); };
        const auto same = [&](const std::vector<TerrainVolumeEdit>& a, const std::vector<TerrainVolumeEdit>& b) {
            if (a.size() != b.size()) return false;
            for (size_t i = 0; i < a.size(); ++i)
                if (a[i].shape != b[i].shape || a[i].subtract != b[i].subtract || !closeVec(a[i].a, b[i].a) ||
                    !closeVec(a[i].b, b[i].b) || !close(a[i].radius, b[i].radius) ||
                    !close(a[i].yaw, b[i].yaw) || !close(a[i].blend, b[i].blend) ||
                    a[i].detail != b[i].detail || a[i].detailOnly != b[i].detailOnly ||
                    a[i].meshPath != b[i].meshPath || a[i].stitch != b[i].stitch ||
                    (a[i].stitch && !close(a[i].band, b[i].band)) || a[i].materialPath != b[i].materialPath)
                    return false;
            return true;
        };
        std::set<Cell> cellsToSet;
        for (const Cell cell : VolumeEditOwners()) cellsToSet.insert(cell);
        for (const auto& [cell, list] : scene) cellsToSet.insert(cell);
        for (const Cell cell : cellsToSet)
        {
            const auto found = scene.find(cell);
            std::vector<TerrainVolumeEdit> wanted = found == scene.end()
                ? std::vector<TerrainVolumeEdit>{} : found->second;
            if (same(GetVolumeEdits(cell), wanted)) continue;
            SetVolumeEdits(cell, std::move(wanted));
        }
    }
}

void TerrainManager::OnAfterDeserialize(IGraphicsProvider* provider)
{
    m_provider = nullptr;
    // A map stored as archives builds its cells without a script, and shows
    // around the viewer (and far away) at once.
    const bool archive = ConfigureArchiveTerrain();
    if (provider && !DeferGraphicsPreparation(provider))
        PrepareGraphicsResources(provider);
    if (manageAuthoredCellColliders) return;
    if (archive)
    {
        PreviewArchiveMap();
        return;
    }
    if (asyncStreaming)
    {
        // The far-height grid may not be configured until after this component
        // is deserialized. Defer the larger fallback ring until normal updates.
        StreamCells(0, 0, loadedRadius);
        return;
    }
    if (farRadius <= loadedRadius)
        SyncLoadedCells(0, 0);
    else
    {
        const int radius = std::clamp(loadedRadius, 0, 32);
        for (int y = -radius; y <= radius; ++y)
            for (int x = -radius; x <= radius; ++x)
                if (HasCell(x, y)) LoadCell({x, y});
    }
}

void TerrainManager::PrepareGraphicsResources(IGraphicsProvider* provider)
{
    m_provider = provider;
}

std::vector<Engine::Core::Component::Action> TerrainManager::GetActions()
{
    const std::string playing = !Owner || !Owner->GetScene() ? "The terrain is not in a scene"
        : Owner->GetScene()->HasStarted() ? "Stop playing first" : "";
    return {
        { "Bake all terrain cells for runtime", "Write every cell's built mesh into the runtime bake directory", [this]
        {
            ActionResult result;
            result.changed = ChooseRuntimeBakeDirectory();
            const bool baked = BakeRuntimeTerrain();
            result.changed = result.changed || baked;
            result.failed = !baked;
            result.message = DescribeRuntimeBake(baked);
            return result;
        }, playing },
        { "Add center cell", "Add the terrain cell at 0, 0", [this]
        {
            const bool added = AddCell(0, 0);
            return ActionResult{ added, !added, added ? "Added cell 0, 0" : "Cell 0, 0 exists already" };
        } } };
}

bool TerrainManager::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    // A finished paint layer change is installed here, so marking the scene
    // edited records it as one undo step.
    bool changed = FinishPaintLayerJob(false);
    const int previousX = cellsX, previousY = cellsY;
    const float previousWidth = cellWidth, previousDepth = cellDepth;
    const bool priorAsync = asyncStreaming;
    if (ui.CollapsingHeader("View distance and quality"))
    {
        changed |= ui.SliderFloat("Distant terrain detail", &farVolumeDetail, 1.f, 16.f);
        ui.Tooltip("Distant terrain is meshed from the volume in square nodes (1 to 64 cells across, 32 x 32 samples each). A node splits while the viewer is within this many node sizes of it: higher keeps more detail further out and costs more triangles.");
        changed |= ui.DragFloat("Distant terrain step (m)", &farVolumeStepMetres, 1.f, 1.f, 1000.f);
        changed |= ui.DragFloat("Distant node install budget (ms)", &farVolumeInstallMilliseconds, .1f, .1f, 50.f);
        ui.Tooltip("Main-thread time per frame for installing built distant terrain nodes; at least one a frame.");
        changed |= ui.Checkbox("Grass colour and wind on distant terrain", &distantGrass);
        ui.Tooltip("Distant terrain takes the ground cover's colour and its wind gusts where grass is painted, so meadows past the blades keep reading as grass.");
        changed |= ui.Checkbox("Terrain virtual texture", &virtualTexture);
        ui.Tooltip("Blend the terrain layers once into a texture around the camera (DX12) instead of for every pixel every frame. Steep faces, rock and ground-cover shading stay per pixel.");
        changed |= ui.SliderInt("Virtual texture levels", &virtualTextureLevels, 1, 12);
        changed |= ui.SliderInt("Virtual texture resolution", &virtualTextureResolution, 64, 4096);
        changed |= ui.DragFloat("Virtual texture texel (mm)", &virtualTextureTexelMillimetres, .1f, .5f, 4000.f);
        ui.Tooltip("Texel size of the finest level; each further level doubles it. Levels x resolution x texel sets the reach.");
        ui.Tooltip("The distant nodes are chosen again after the viewer moves this far.");
        changed |= ui.Checkbox("Terrain follows game camera", &viewerFollowsGameCamera);
        ui.Tooltip("Stream terrain around whichever camera is the game camera (e.g. a PathCamera flying a route) instead of only the viewer object named below.");
        changed |= ui.SliderInt("Full detail distance (cells)", &loadedRadius, 0, 32);
        changed |= ui.SliderInt("Unload margin (cells)", &unloadMarginCells, 0, 8);
        ui.Tooltip("Cells load within the full detail distance and stay loaded until this many cells further away, so crossing back and forth over a cell edge never reloads it and a cell just passed is not dropped at once.");
        ui.Tooltip("Full-resolution terrain and interactive cells around the viewer. Distances are square grid radii: one cell spans Cells X * Cell width by Cells Y * Cell depth.");
        changed |= ui.SliderInt("Terrain loading distance (cells)", &farRadius, -1, 32);
        ui.Tooltip("Loaded terrain radius when distant terrain tiles are unavailable. -1 follows full detail distance. When distant tiles are active, only full-detail cells are loaded.");
        changed |= ui.SliderInt("Medium detail ends (cells)", &lod2Radius, 0, 32);
        ui.Tooltip("Loaded cells beyond full detail use half-resolution terrain (LOD 2) through this radius. Applies when distant terrain tiles are unavailable.");
        changed |= ui.SliderInt("Low detail ends (cells)", &lod4Radius, 0, 32);
        ui.Tooltip("Loaded cells beyond medium detail use quarter-resolution terrain (LOD 4) through this radius, then eighth-resolution terrain. Keep this at least as large as the medium detail radius.");
        changed |= ui.SliderInt("Far object distance (cells)", &farObjectRadius, 0, 64);
        changed |= ui.Checkbox("Far blocks draw meshes", &farObjectMeshes);
        ui.Tooltip("Trees beyond the loaded cells draw their whole detail chain with their layer's switch distances; off, the far blocks draw each tree's last level (its card crown) only.");
        ui.Tooltip("Beyond the full-detail cells, object layer placements with LOD chains (trees) draw as their last level (card crowns) out to this radius, batched into large blocks. 0 disables.");
        changed |= ui.DragFloat("Far canopy distance (m)", &farCanopyDistance, 10.f, 0.f, 100000.f);
        ui.Tooltip("Real trees draw out to this distance; past it the terrain shows the "
            "canopy splatted from the same placements. 0: trees to the far-object radius.");
        changed |= ui.SliderInt("Editor detail distance (cells)", &editorRadius, 0, 32);
        ui.Tooltip("Editable full-resolution cell radius around the Scene view camera, separate from play mode.");
        ui.Label("Object view, detail and shadow distances: Object layer settings, below.");
        ui.Label("Shadow quality and global shadow range: Preferences > Rendering > Realtime Shadows.");
    }
    if (ui.CollapsingHeader("Advanced streaming and memory", false))
    {
        changed |= ui.SliderInt("LOD changes per update", &maxLodChangesPerUpdate, 1, 64);
        changed |= ui.SliderInt("Loads per update", &maxLoadsPerUpdate, 1, 64);
        changed |= ui.SliderInt("Unloads per update", &maxUnloadsPerUpdate, 1, 64);
        changed |= ui.Checkbox("Async streaming", &asyncStreaming);
        changed |= ui.SliderInt("Prepared cell limit", &maxPreparedCells, 1, 64);
        changed |= ui.SliderInt("Uploads per update", &maxUploadsPerUpdate, 1, 64);
        changed |= ui.SliderInt("CPU terrain budget MiB", &cpuBudgetMiB, 1, 16384);
        changed |= ui.SliderInt("GPU terrain budget MiB", &gpuBudgetMiB, 1, 16384);
        changed |= ui.SliderInt("Mesh cache budget MiB", &cacheBudgetMiB, 1, 16384);
        changed |= ui.Checkbox("Batch far terrain cells", &batchFarCells);
        changed |= ui.SliderFloat("Volume sample spacing (m)", &volumeSampleSpacing, .25f, 8.f);
        bool levels = ui.Checkbox("Fixed terrain cell edges", &volumeFixedEdges);
        ui.Tooltip("Loaded cells keep fixed detail: full detail inside, the distant terrain's spacing in a ring along each cell's edges, and every cell closes on its own edges, so an edge never changes when a neighbour loads, unloads or changes detail (no gaps open along cell borders). The distances below apply only with this off.");
        levels |= ui.DragFloat("Volume full detail to (m)", &volumeLod1Distance, 1.f, 8.f, 4000.f);
        levels |= ui.DragFloat("Volume half detail to (m)", &volumeLod2Distance, 1.f, 8.f, 4000.f);
        levels |= ui.DragFloat("Volume quarter detail to (m)", &volumeLod3Distance, 1.f, 8.f, 4000.f);
        ui.Tooltip("Loaded terrain cells mesh every sample within the first distance, every 2nd, 4th and 8th beyond each. Larger is finer terrain further out, at more triangles and meshing work.");
        levels |= ui.DragFloat("Terrain screen error (px)", &volumeScreenError, .05f, 0.f, 64.f);
        ui.Tooltip("Shape-driven detail for all terrain: loaded chunks beyond the full-detail distance take the coarsest level, and distant tiles split only while their surface departs from the finer one by more than this many pixels (at 1080 lines). Flat ground coarsens early, ridges keep their triangles. Works with fixed cell edges too (inside the edge ring). 0: the distances above and the far detail setting.");
        levels |= ui.DragFloat("Volume detail distance (m)", &volumeDetailDistance, 1.f, 0.f, 1000.f);
        ui.Tooltip("Within this distance, terrain chunks reached by volume edits with Detail 2x or 4x (the volume tools' Detail option, Detail marks, mesh stamps) are sampled that much finer, so curbs, rims and slab edges keep their shape. Shown where cells draw their own terrain (distant terrain off). 0: off.");
        if (levels)
        {
            volumeLod2Distance = std::max(volumeLod2Distance, volumeLod1Distance);
            volumeLod3Distance = std::max(volumeLod3Distance, volumeLod2Distance);
            ApplyVolumeLevelDistances();
            changed = true;
        }
        changed |= ui.SliderInt("Volume steep layer", &volumeSteepLayer, 0, 5);
        char rock[512]{};
        std::memcpy(rock, volumeRockMaterial.data(), std::min(volumeRockMaterial.size(), sizeof(rock) - 1));
        if (ui.InputText("Volume rock material", rock, sizeof(rock)))
        {
            volumeRockMaterial = rock;
            changed = true;
        }
        ui.Tooltip("A .material asset of a seamless rock tile, projected onto the cells' steep faces. Cells "
            "take it when they load. Empty: the steep layer alone.");
    }
    if (ui.CollapsingHeader("Terrain appearance", false))
    {
        changed |= ui.Checkbox("Fast runtime terrain lighting", &fastRuntimeLighting);
        changed |= ui.Checkbox("Long-range sun shadows", &longRangeShadows);
        ui.Tooltip("Shadows cast by distant ridges and valleys beyond the realtime cascades. "
            "Ray-marched over the far height grid on a worker thread when the sun moves. "
            "Applies to runtime terrain with fast lighting and to distant tiles.");
        changed |= ui.DragFloat("Long-range shadow softness (deg)",
            &longRangeShadowSoftness, 0.05f, 0.1f, 20.f);
        changed |= ui.Checkbox("Stochastic terrain tile variation",
            &stochasticTerrainVariation);
        changed |= ui.Checkbox("Terrain macro color blend",
            &terrainMacroColorEnabled);
        ui.Tooltip("Beyond 512 m, loaded cells fade from texture detail to each layer's measured mean color.");
        changed |= ui.Checkbox("Macro color map", &macroColorMap);
        ui.Tooltip("Distant terrain colored from a map of the whole terrain: composed from the archives "
            "(the baked paint, steep faces and the tree canopy at 16 m), or by a scene script. "
            "Distant tiles use it everywhere; loaded cells blend to it between the two distances below.");
        if (macroColorMap)
        {
            changed |= ui.DragFloat("Macro color start (m)", &macroColorNear, 4.f, 0.f, 20000.f);
            ui.Tooltip("Camera distance where loaded cells start blending from their painted layers "
                "to the macro color map.");
            changed |= ui.DragFloat("Macro color full (m)", &macroColorFar, 4.f, 1.f, 20000.f);
            ui.Tooltip("Camera distance where loaded cells show only the macro color map. Keep it near "
                "the edge of the loaded cells (full detail distance) so they meet the distant tiles "
                "without a seam.");
            macroColorFar = std::max(macroColorFar, macroColorNear + 1.f);
            changed |= ui.Checkbox("Distant ground from paint", &distantPaint);
            ui.Tooltip("Distant tiles are shaded from the baked paint (the same layers, colours, "
                "lushness and ground cover as the loaded cells, at 16 m) instead of the averaged "
                "macro colour, and the loaded cells keep their layers to their edge.");
            changed |= ui.SliderFloat("Distant canopy relief", &canopyRelief, 0.f, 1.f);
            ui.Tooltip("Forested areas of the macro map shade as a bumpy canopy on distant tiles "
                "(tree-crown and clump relief plus crown occlusion), so wooded hills read as forest "
                "beyond the far trees. Fades out where a pixel covers more than a crown. "
                "0 turns it off.");
        }
        changed |= ui.Checkbox("Measurement grid (metres and cell borders)",
            &measurementGrid);
        changed |= ui.Checkbox("Near-camera relief (parallax)", &reliefMapping);
        ui.Tooltip("The ground's height maps shown as real depth near the camera. Each layer material's Height Scale "
            "sets its depth, as a share of its texture repeat; a layer without a height map stays flat.");
        if (reliefMapping)
        {
            changed |= ui.SliderFloat("Relief strength", &reliefStrength, 0.f, 4.f);
            ui.Tooltip("Multiplies the depth of every layer.");
            changed |= ui.DragFloat("Relief distance (m)", &reliefDistance, .5f, 1.f, 100.f);
            ui.Tooltip("Where the relief ends; it flattens over the last 40 %. Farther costs more.");
            changed |= ui.DragFloat("Relief steps", &reliefSteps, 1.f, 4.f, 64.f);
            ui.Tooltip("Most height lookups along a view ray. More keeps small stones whole at low angles; costs more.");
            changed |= ui.Checkbox("Relief shadows (costly)", &reliefShadows);
            ui.Tooltip("Stones and cracks shade each other from the sun, within the nearer part of the relief distance.");
        }
        static constexpr int paintSteps[] = {0, 2, 4, 8, 16};
        int paintStep = 0;
        while (paintStep < 4 && paintSteps[paintStep] < paintResolution) ++paintStep;
        const int shownStep = paintStep;
        if (ui.SliderInt(paintResolution ? ("Paint detail (" + std::to_string(paintResolution) +
                " per cell)##PaintDetail").c_str() : "Paint detail (vertices)##PaintDetail",
                &paintStep, 0, 4) && paintStep != shownStep)
        {
            paintResolution = paintSteps[paintStep];
            changed = true;
        }
    }
    if (ui.CollapsingHeader("Terrain collision", false))
    {
        changed |= ui.Checkbox("Generate terrain cell colliders",
            &generateColliders);
        changed |= ui.Checkbox("Enable only near terrain colliders",
            &streamCollidersByDistance);
        changed |= ui.Checkbox("Manage authored cell colliders", &manageAuthoredCellColliders);
        if (!streamedPrefabPath.empty())
        {
            ui.ValueLabel("Streamed cell prefab", streamedPrefabPath.c_str());
            changed |= ui.Checkbox("Reuse streamed prefab cells", &reuseStreamedPrefabCells);
            changed |= ui.SliderInt("Streamed grid half extent", &streamedPrefabHalfExtent, 0, 128);
            changed |= ui.SliderInt("Streamed prefab radius", &streamedPrefabRadius, 0, 8);
            ui.ValueLabel("Loaded prefab cells", std::to_string(m_streamedPrefabCells.size()).c_str());
        }
        changed |= ui.DragFloat("Collider edge distance (m)", &colliderActivationDistance, .05f, 0.f, 100.f);
        ui.ValueLabel("Active terrain collider cells", std::to_string(m_activeColliderCells).c_str());
    }
    if (ui.CollapsingHeader("Terrain layout and baking", false))
    {
        changed |= ui.SliderInt("Cells X", &cellsX, 1, 512);
        changed |= ui.SliderInt("Cells Y", &cellsY, 1, 512);
        changed |= ui.DragFloat("Cell width (m)", &cellWidth, .1f, .001f, 1000.f);
        changed |= ui.DragFloat("Cell depth (m)", &cellDepth, .1f, .001f, 1000.f);
        char archive[512]{};
        std::memcpy(archive, objectArchive.data(), std::min(objectArchive.size(), sizeof(archive) - 1));
        if (ui.InputText("Object archive", archive, sizeof(archive)))
        {
            objectArchive = archive;
            InvalidatePrepared();
            changed = true;
        }
        ui.Tooltip("Baked object placements (trees, rocks, bushes) of the procedural cells "
            "(world.objects). A cell's own .objects file (painted or edited) wins.");
        for (const auto& content : m_cellContent)
            if (content->DrawInspector(ui))
            {
                InvalidatePrepared();
                changed = true;
            }
        const auto pathField = [&](const char* label, std::string& value, const char* tip) {
            char text[512]{};
            std::memcpy(text, value.data(), std::min(value.size(), sizeof(text) - 1));
            if (ui.InputText(label, text, sizeof(text)))
            {
                value = text;
                m_archiveKey = 0;
                ConfigureArchiveTerrain();
                changed = true;
            }
            ui.Tooltip(tip);
        };
        pathField("Height archive", heightArchive, "The map's heights (world.heights): procedural cells read them "
            "here, no script needed. Tools > Terrain generator writes it.");
        ui.ValueLabel("Generator settings", generatorSettings
            ? "saved with the scene (edit in Tools > Terrain generator)" : "none (the generator's defaults)");
        pathField("Paint archive", paintArchive, "The map's baked paint (world.paint), per vertex weights of the "
            "terrain layers; cells it lacks are all the default layer.");
        pathField("Cell cache", cacheDirectory, "Where built cells are cached (keyed by the archives and layers).");
        changed |= DrawPaintLayers(ui);
        // Beyond the loaded cells (TerrainManagerArchiveMap.cpp); the macro
        // map rebuilds when these change (its key covers them).
        changed |= ui.Checkbox("Far terrain from archive", &archiveFarTerrain);
        ui.Tooltip("Distant terrain over the whole map from the height archive, coloured from the paint.");
        changed |= ui.DragFloat("Distant colour brightness", &archiveColorBrightness, .01f, .1f, 2.f);
        ui.Tooltip("Multiplier on the layers' colours far away: below 1 makes up for the occlusion and "
            "texture contrast near shading adds.");
        const auto textField = [&](const char* label, std::string& value, const char* tip) {
            char text[512]{};
            std::memcpy(text, value.data(), std::min(value.size(), sizeof(text) - 1));
            if (ui.InputText(label, text, sizeof(text))) { value = text; changed = true; }
            ui.Tooltip(tip);
        };
        textField("Steep material", steepMaterial, "Steep faces far away take this material's macro colour "
            "(the rock volume cells show there). Empty: the paint's colour.");
        textField("Canopy crowns", canopyCrownTable, "Tree crown table (Tools > Tree tools, Measure crowns): trees "
            "with a crown here cover the macro map as forest canopy.");
        char bakeDirectory[512]{};
        std::memcpy(bakeDirectory, runtimeBakeDirectory.data(),
            std::min(runtimeBakeDirectory.size(), sizeof(bakeDirectory) - 1));
        if (ui.InputText("Runtime bake directory", bakeDirectory,
            sizeof(bakeDirectory)))
        {
            runtimeBakeDirectory = bakeDirectory;
            changed = true;
        }
        changed |= ui.Checkbox("Require runtime terrain bake", &requireRuntimeBake);
        changed |= DrawAction(ui, "Bake all terrain cells for runtime");
        if (!m_bakeStatus.empty()) ui.Label(m_bakeStatus.c_str());
    }
    if (priorAsync != asyncStreaming) InvalidatePrepared();
    if (cellsX != previousX || cellsY != previousY ||
        cellWidth != previousWidth || cellDepth != previousDepth)
    {
        InvalidatePrepared();
        for (auto& [cell, data] : m_cells)
        {
            if (auto* loaded = GetLoadedCell(cell.first, cell.second))
            {
                loaded->Resize(cellsX, cellsY, cellWidth, cellDepth);
                loaded->Owner->transform.position = {
                        static_cast<double>(cell.first) * cellsX * cellWidth,
                    0.0, static_cast<double>(cell.second) * cellsY * cellDepth};
                    data = loaded->Serialize();
                }
                else
                {
                    Terrain temporary;
                    temporary.Deserialize(data);
                    temporary.Resize(cellsX, cellsY, cellWidth, cellDepth);
                    data = temporary.Serialize();
                }
            }
        }
        if (ui.CollapsingHeader("Terrain cells and object layers", false))
        {
            changed |= DrawAction(ui, "Add center cell");
            ui.Separator();
            ui.Label("Terrain object layers (one child per loaded cell)");
            char layerName[128]{};
            std::memcpy(layerName, m_newObjectLayerName.data(),
                std::min(m_newObjectLayerName.size(), sizeof(layerName) - 1));
            if (ui.InputText("New object layer", layerName, sizeof(layerName)))
            m_newObjectLayerName = layerName;
            if (ui.Button("Add object layer") && AddObjectLayer(m_newObjectLayerName))
            {
                m_newObjectLayerName = "Objects";
                changed = true;
            }
            for (size_t i = 0; i < m_objectLayerNames.size(); ++i)
            {
                const std::string name = m_objectLayerNames[i];
                ui.Label(name.c_str());
                ui.SameLine();
                const std::string button = "Remove##ObjectLayer" +
                std::to_string(i);
                if (ui.Button(button.c_str()))
                {
                    changed |= RemoveObjectLayer(name);
                    break;
                }
            }
        }
        changed |= DrawObjectLayerSettings(ui);
        if (changed) MarkConfigurationDirty();
        return changed;
    }


std::string TerrainManager::CellDataGeneration() const
{
    if (cellDataDirectory.empty()) return "0";
    std::ifstream file(std::filesystem::path(CellDataFolder()) / "cell_data.generation");
    std::string generation;
    if (!(file >> generation) || generation.empty()) return "0";
    return generation;
}

void TerrainManager::SetProceduralSquare(int halfExtent)
{
    halfExtent = std::clamp(halfExtent, 0, 4096);
    std::set<Cell> wanted;
    for (int y = -halfExtent; y <= halfExtent; ++y)
        for (int x = -halfExtent; x <= halfExtent; ++x)
            if (!m_cells.count({x, y})) wanted.insert({x, y});
    for (auto it = m_loaded.begin(); it != m_loaded.end(); )
    {
        const Cell cell = it->first;
        ++it;
        if (m_proceduralCells.count(cell) && !wanted.count(cell)) UnloadCell(cell);
    }
    m_proceduralCells = std::move(wanted);
    InvalidatePrepared();
    MarkConfigurationDirty();
}
}
