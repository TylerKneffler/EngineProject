#pragma once

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace Engine::Graphics { class IGraphicsProvider; class IGraphicsTexture; }

namespace Engine::Components
{
class TerrainManager;

// What an overlay does to the heights of procedural cells: immutable, read by
// streaming workers while the overlay builds the next one.
class TerrainGroundCarve
{
public:
    virtual ~TerrainGroundCarve() = default;
    // Part of the cells' cache signature.
    virtual uint64_t Signature() const = 0;
    // Changes a cell's heights (vertex grid at origin in the manager's space,
    // spacing cellWidth x cellDepth; weights: layerCount per vertex). True
    // when a height changed.
    virtual bool Carve(float originX, float originZ, int countX, int countY, float cellWidth, float cellDepth,
        const std::vector<float>& weights, size_t layerCount, std::vector<float>& heights) const = 0;
    // Whether it reaches the rectangle [low, high] (x, z).
    virtual bool CarvesArea(glm::vec2 low, glm::vec2 high) const = 0;
};

// Something a project draws into a TerrainManager's ground rather than on it
// (trails, roads): shaded per pixel on every terrain level, carved into the
// procedural cells and kept clear by the brushes. A project registers one
// factory (EngineExtensions.h) and every TerrainManager owns an instance; the
// engine has none. Shaded by Shaders/Object/ObjectGroundOverlay.hlsli, which
// the project replaces in its Engine/ folder.
class TerrainGroundOverlay
{
public:
    virtual ~TerrainGroundOverlay() = default;

    // The carve to apply now (null: none). Asked for once edits have settled;
    // the overlay calls TerrainManager::GroundOverlayChanged when it changes.
    virtual std::shared_ptr<const TerrainGroundCarve> Carve() { return nullptr; }

    // Metres to the overlay's nearest line at a point (manager space x, z),
    // for brush rules that keep clear of it (BrushRules::trailClearance).
    // Empty: nothing to keep clear of. Callable from any thread.
    using DistanceField = std::function<float(float x, float z)>;
    virtual DistanceField Distance() const { return {}; }

    // For the shader: an RGBA32F texture (null: draws nothing) and its
    // constants (ObjectData terrainTrailGrid, terrainTrailKeys).
    struct GpuData
    {
        const Engine::Graphics::IGraphicsTexture* texture = nullptr;
        glm::vec4 grid{0.f};
        glm::uvec4 keys{0u};
    };
    virtual GpuData Gpu(Engine::Graphics::IGraphicsProvider*) { return {}; }

    // Every editor frame, where scripts get no Update.
    virtual void UpdateEditor() {}

    using Factory = std::function<std::unique_ptr<TerrainGroundOverlay>(TerrainManager&)>;
    static void Register(Factory factory);
    static std::unique_ptr<TerrainGroundOverlay> Create(TerrainManager& manager);   // null without a factory
};
}
