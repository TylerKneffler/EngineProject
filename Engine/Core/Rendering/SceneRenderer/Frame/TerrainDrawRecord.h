#pragma once
#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <memory>

namespace Engine::Graphics { class IGraphicsTexture; }

namespace Engine::Rendering
{
// What a terrain draw reads from its object's Terrain / TerrainBatchAppearance,
// its layer materials, its parent cell (a volume chunk: paint map, ground
// cover, steep layer) and the layer arrays (plan A6, todo.md "frame as a
// pipeline"). Built in frame preparation (SceneRenderer::HoldFrameTerrainRecords,
// owner thread) for every terrain item and kept while nothing in it changes;
// recording (SceneRendererDrawPreparation::PrepareTerrainMaterial) reads only
// this, the packet's TerrainManagerFrame and the pass flags. The packet holds
// the records, and through them the GPU textures.
struct TerrainDrawRecord
{
    // Plain values, compared bytewise to keep an unchanged record (zeroed
    // before filling, so padding compares equal).
    struct Values
    {
        bool hasTerrain = false, hasBatch = false, distantVisual = false;
        // Compact vertices without a paint map, not distant: no layer shading
        // (only the level debug colour applies).
        bool layersOff = false;
        bool textured = false, arrays = false;
        bool coverSet = false, paint = false, steepSet = false;
        bool terrainReliefMapping = false, terrainReliefShadows = false;   // standalone terrain
        glm::vec3 terrainRelief{ 1.f, 0.f, 0.f };   // standalone terrain: strength, distance, steps
        float rockRelief = 0.f;           // the rock slice's height scale (0: none or no height map)
        int debugLevel = -1;
        uint32_t layerCount = 0;          // min(materials, MaxLayers)
        uint32_t materialCount = 0;       // materials.size() (far rock slice check)
        uint32_t albedoMask = 0;          // the arrays' (far rock)
        glm::uvec4 mapMasks{ 0u };        // OR'ed into terrainMapMasks
        std::array<glm::vec4, 6> layerParams{};
        std::array<glm::vec4, 6> macroColors{};
        uint32_t macroColorSet = 0;       // bit per layer whose macro colour is written
        glm::vec4 coverColor{ 0.f }, coverRange{ 0.f };
        glm::vec4 steep{ 0.f };
        float textureTiling = 4.f;
        // A standalone terrain's or batch's world extent (used without a
        // manager); negative: none.
        float standaloneExtent = -1.f;
    } values;
    // Layer arrays (slots 12-14) and the paint map (slot 15: the cell's own,
    // or the parent cell's for a volume chunk).
    std::array<std::shared_ptr<Engine::Graphics::IGraphicsTexture>, 3> arrayTextures;
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> paintTexture;
};
}
