#include "Core/Rendering/SceneRenderer/Frame/TerrainDrawRecord.h"

#include "Core/Rendering/SceneRenderer.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Terrain/Terrain.h"
#include "Core/Components/Terrain/Objects/TerrainBatchAppearance.h"
#include "Core/Components/Terrain/Data/TerrainLayerArrays.h"
#include "Core/Components/Terrain/Volume/VolumeTerrain.h"
#include "Core/Scene/Object.h"

#include <algorithm>
#include <cstring>
#include <typeinfo>
#include <glm/gtc/packing.hpp>

namespace Engine::Rendering
{
namespace
{
void ResetValues(TerrainDrawRecord::Values& values)
{
    // Bytewise comparison: zero the padding too, then the defaults.
    std::memset(&values, 0, sizeof(values));
    values.debugLevel = -1;
    values.textureTiling = 4.f;
    values.standaloneExtent = -1.f;
}

bool SameRecord(const TerrainDrawRecord& a, const TerrainDrawRecord& b)
{
    return std::memcmp(&a.values, &b.values, sizeof(a.values)) == 0 &&
        a.arrayTextures == b.arrayTextures && a.paintTexture == b.paintTexture;
}

// TerrainLayerArrays::Acquire once per material set and preparation: it locks
// the arrays cache and compares every entry (0.18 ms a frame for ~290 items in
// Midtown, which share a few sets). Owner thread, within HoldFrameTerrainRecords.
struct AcquireMemo
{
    using Arrays = Engine::Components::TerrainLayerArrays::Arrays;
    struct Entry
    {
        std::array<const Engine::Components::Material*, Engine::Components::TerrainLayerArrays::MaxSlices> materials{};
        size_t count = 0;
        const Arrays* arrays = nullptr;
    };
    std::vector<Entry> entries;
    const Arrays* Acquire(const std::vector<std::shared_ptr<Engine::Components::Material>>& materials,
        Engine::Graphics::IGraphicsProvider* provider)
    {
        // Acquire reads at most MaxSlices materials; longer lists go uncached.
        if (materials.size() > Engine::Components::TerrainLayerArrays::MaxSlices)
            return Engine::Components::TerrainLayerArrays::Acquire(materials, provider);
        Entry key;
        key.count = materials.size();
        for (size_t i = 0; i < key.count; ++i) key.materials[i] = materials[i].get();
        for (const auto& entry : entries)
            if (entry.count == key.count && entry.materials == key.materials) return entry.arrays;
        key.arrays = Engine::Components::TerrainLayerArrays::Acquire(materials, provider);
        entries.push_back(key);
        return key.arrays;
    }
};
thread_local AcquireMemo* t_acquireMemo = nullptr;
}

// The component reads PrepareTerrainMaterial made per draw before A6, in the
// same order and with the same conditions. False: not a terrain draw.
bool SceneRenderer::BuildTerrainDrawRecord(const FrameRenderItem& item,
    IGraphicsProvider* provider, TerrainRecordSlot::Components& cached, TerrainDrawRecord& out)
{
    using namespace Engine::Components;
    auto* object = item.object;
    auto* mesh = item.mesh;
    if (!mesh || !object || !item.terrainSurface) return false;
    // The cached lookups hold while the object and parent are the same, their
    // component counts too, and every cached component is still listed (a
    // removed one, or an add matched by a removal, changes one of these).
    // A cached component is still this object's (listed: so it is live) and
    // of the type it had when looked up.
    const auto listed = [](const Engine::Core::Object* owner, const Engine::Core::Component* component,
        const std::type_info* type)
    {
        return !component || (std::find(owner->Components.begin(), owner->Components.end(),
            component) != owner->Components.end() && type && typeid(*component) == *type);
    };
    const auto typeOf = [](const Engine::Core::Component* component) -> const std::type_info*
    {
        return component ? &typeid(*component) : nullptr;
    };
    auto* parent = object->Parent;
    if (cached.object != object || cached.objectCount != object->Components.size() ||
        !listed(object, cached.terrain, cached.types[0]) || !listed(object, cached.batch, cached.types[1]))
    {
        cached.object = object;
        cached.objectCount = object->Components.size();
        cached.terrain = object->GetComponent<Terrain>();
        cached.batch = object->GetComponent<TerrainBatchAppearance>();
        cached.types[0] = typeOf(cached.terrain);
        cached.types[1] = typeOf(cached.batch);
        cached.parent = nullptr;   // look the parent up again too
        cached.parentCount = 0;
    }
    if (cached.parent != parent || (parent && (cached.parentCount != parent->Components.size() ||
        !listed(parent, cached.parentTerrain, cached.types[2]) ||
        !listed(parent, cached.parentVolume, cached.types[3]))) || (!parent && cached.parentCount))
    {
        cached.parent = parent;
        cached.parentCount = parent ? parent->Components.size() : 0;
        cached.parentTerrain = parent ? parent->GetComponent<Terrain>() : nullptr;
        cached.parentVolume = parent ? parent->GetComponent<VolumeTerrain>() : nullptr;
        cached.types[2] = typeOf(cached.parentTerrain);
        cached.types[3] = typeOf(cached.parentVolume);
    }
    auto* terrain = static_cast<Terrain*>(cached.terrain);
    auto* batch = static_cast<TerrainBatchAppearance*>(cached.batch);
    auto* parentTerrain = static_cast<Terrain*>(cached.parentTerrain);
    auto* parentVolume = static_cast<VolumeTerrain*>(cached.parentVolume);
    if (!terrain && !batch) return false;
    auto& v = out.values;
    v.hasTerrain = terrain != nullptr;
    v.hasBatch = batch != nullptr;
    v.distantVisual = batch && batch->distantVisual;
    v.debugLevel = batch && batch->debugLevel >= 0 ? batch->debugLevel : -1;
    v.textureTiling = terrain ? terrain->textureTiling : batch->textureTiling;
    if (terrain)
        v.standaloneExtent = std::max(terrain->cellsX * terrain->cellWidth, terrain->cellsY * terrain->cellDepth);
    else if (batch->worldExtent > 0.f)
        v.standaloneExtent = batch->worldExtent;
    v.terrainReliefMapping = terrain && terrain->reliefMapping;
    v.terrainReliefShadows = terrain && terrain->reliefShadows;
    if (terrain) v.terrainRelief = { terrain->reliefStrength, terrain->reliefDistance, terrain->reliefSteps };
    // Compact terrain vertices carry no layer weights: only a cell with a
    // paint map (Terrain::compactMesh) can be shaded with its layers.
    // Distant terrain tiles carry no layers at all (vertex colour only), so
    // their compact vertices still take the distant-terrain path.
    if (mesh->UsesTerrainVertexFormat() && (!terrain || !terrain->HasPaintMap()) && !v.distantVisual)
    {
        v.layersOff = true;
        return true;
    }

    const auto& materials = terrain ? terrain->GetArrayMaterials() : batch->materials;
    constexpr size_t maxLayers = TerrainLayerArrays::MaxLayers;
    static_assert(maxLayers <= 6, "TerrainDrawRecord holds six layers");
    v.materialCount = uint32_t(materials.size());
    v.layerCount = uint32_t(std::min<size_t>(materials.size(), maxLayers));
    bool textured = false;
    for (size_t layer = 0; layer < v.layerCount; ++layer)
    {
        const auto* material = materials[layer].get();
        const uint32_t bit = 1u << layer;
        // x: roughness and normal scale as two halves; y: the lush tint
        // (Material::PackTerrainLushTint) and bit 27, regular tiling
        // (Object.hlsl TerrainLayerRoughness / NormalScale / LushTint / Regular).
        const uint32_t surface = glm::packHalf2x16(glm::vec2(
            material ? material->roughnessFactor : 1.f, material ? material->normalScale : 1.f));
        const uint32_t lush = Material::PackTerrainLushTint(material) |
            (material && material->terrainRegularTiling ? (1u << 27) : 0u);
        float surfaceBits = 0.f, lushBits = 0.f;
        std::memcpy(&surfaceBits, &surface, sizeof(surface));
        std::memcpy(&lushBits, &lush, sizeof(lush));
        v.layerParams[layer] = {
            surfaceBits,
            lushBits,
            material ? material->terrainHeightBlendStrength : 0.f,
            material ? material->terrainUvScale : 1.f };
        if (!material) continue;
        v.macroColorSet |= bit;
        v.macroColors[layer] = glm::vec4(
            glm::length(material->terrainMacroColor) > 0.f
                ? material->terrainMacroColor : material->diffuseColor, 0.f);
        if (material->baseColorTexture) v.mapMasks.w |= bit;
        if (material->normalTexture) v.mapMasks.x |= bit;
        if (material->metallicRoughnessTexture || material->occlusionTexture) v.mapMasks.y |= bit;
        if (material->heightTexture && material->terrainHeightBlendStrength > 0.f) v.mapMasks.z |= bit;
        textured |= material->baseColorTexture || material->normalTexture ||
            material->metallicRoughnessTexture || material->occlusionTexture ||
            material->heightTexture;
    }
    v.textured = textured;
    // Layers are shaded from three Texture2DArrays (slots 12-14, slice = layer).
    // Until they are built the shader shows each layer's mean color.
    const auto* arrays = !textured ? nullptr
        : t_acquireMemo ? t_acquireMemo->Acquire(materials, provider)
        : TerrainLayerArrays::Acquire(materials, provider);
    if (arrays)
    {
        v.arrays = true;
        v.albedoMask = arrays->albedoMask;
        out.arrayTextures = { arrays->albedoHeight, arrays->normal, arrays->roughAo };
        // Measured means replace the material's flat color when no macro
        // color was authored; relief depth per layer (w) where a height map exists.
        for (size_t layer = 0; layer < v.layerCount; ++layer)
            if (const auto* material = materials[layer].get();
                material && glm::length(material->terrainMacroColor) <= 0.f &&
                (arrays->albedoMask & (1u << layer)))
                v.macroColors[layer] = glm::vec4(arrays->meanAlbedo[layer], 0.f);
        for (size_t layer = 0; layer < v.layerCount; ++layer)
            if (const auto* material = materials[layer].get();
                material && (arrays->heightMask & (1u << layer)))
                v.macroColors[layer].w = std::max(material->heightScale, 0.f);
        // The triplanar rock (VolumeTerrain::rockMaterial), a slice of its own.
        if (const int slice = parentVolume ? parentVolume->GetRock().slice : -1;
            slice >= 0 && size_t(slice) < materials.size() && materials[slice] && (arrays->heightMask & (1u << slice)))
            v.rockRelief = std::clamp(materials[slice]->heightScale, 0.f, .5f);
    }

    // Ground cover colours tint the ground under and beyond the cover. A
    // volume chunk (a batch under its cell) takes its cell's cover.
    const auto* coverTerrain = terrain ? terrain : parentTerrain;
    if (coverTerrain && coverTerrain->groundCover.strength > 0.f && coverTerrain->groundCover.layerMask)
    {
        const auto& cover = coverTerrain->groundCover;
        v.coverSet = true;
        v.coverColor = glm::vec4(cover.color, std::clamp(cover.strength, 0.f, 1.f));
        v.coverRange = glm::vec4(cover.fadeStart, cover.fadeEnd,
            static_cast<float>(cover.layerMask & 63u), std::clamp(cover.rootShade, 0.f, 1.f));
    }
    // Paint map (slot 15) replaces the vertex weights where a cell has one.
    if (terrain && textured)
        out.paintTexture = terrain->GetPaintTextureOwner(provider);
    // A volume chunk of a cell takes the cell's paint map too (its vertex
    // weights coarsen with its level; per pixel they do not), with the
    // cell's steep layer blended in per pixel.
    if (!terrain && batch && !batch->distantVisual && textured && parent)
        if (auto* cell = parentTerrain)
            if ((out.paintTexture = cell->GetPaintTextureOwner(provider)))
                if (const auto* volume = parentVolume)
                {
                    v.steepSet = true;
                    v.steep = glm::vec4(volume->steepStart, volume->steepEnd,
                        static_cast<float>(std::clamp(volume->steepLayer, 0, 5)), 1.f);
                }
    v.paint = out.paintTexture != nullptr;
    return true;
}

void SceneRenderer::HoldFrameTerrainRecords()
{
    const uint64_t stamp = ++m_terrainRecordStamp;
    TerrainDrawRecord fresh;
    AcquireMemo memo;
    t_acquireMemo = &memo;
    struct ClearMemo { ~ClearMemo() { t_acquireMemo = nullptr; } } clearMemo;
    for (auto& item : m_frameRenderItems)
    {
        item.terrainRecord = nullptr;
        if (!item.terrainSurface || !item.mesh || !item.object) continue;
        auto& slot = m_terrainRecordCache[item.mesh];
        if (slot.stamp == stamp)
        {
            item.terrainRecord = slot.record.get();
            continue;
        }
        slot.stamp = stamp;
        ResetValues(fresh.values);
        fresh.arrayTextures = {};
        fresh.paintTexture.reset();
        if (!BuildTerrainDrawRecord(item, m_graphicsProvider, slot.components, fresh))
        {
            slot.record.reset();
            continue;
        }
        if (!slot.record || !SameRecord(*slot.record, fresh))
        {
            slot.record = std::make_shared<const TerrainDrawRecord>(fresh);
            ++m_terrainRecordBuilds;
        }
        m_frameTerrainRecords.push_back(slot.record);
        item.terrainRecord = slot.record.get();
    }
    // Meshes no longer drawn (streamed out, LOD meshes replaced).
    if ((stamp & 63u) == 0)
        for (auto it = m_terrainRecordCache.begin(); it != m_terrainRecordCache.end();)
            it = it->second.stamp == stamp ? std::next(it) : m_terrainRecordCache.erase(it);
}
}
