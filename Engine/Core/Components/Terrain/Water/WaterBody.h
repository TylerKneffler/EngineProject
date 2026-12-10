#pragma once

#include "Core/Components/Component.h"
#include <glm/glm.hpp>
#include <chrono>
#include <cstdint>
#include <future>
#include <memory>
#include <string>
#include <vector>

class IGraphicsProvider;

namespace Engine::Components
{
class TerrainManager;

// Water cut to the shore (.md/bridges_plan.md "Water cut to the shore"): a
// sheet at this object's height drawn only where the terrain's top surface
// (TerrainField seed heights) lies below it and joins the open water past the
// map's edge (an inland hollow below the waterline stays dry), clipped along
// the shoreline, and open water past the terrain's edge out to outerReach. A plane through the
// whole map ran through anything below the waterline under land (a tunnel
// approach, a basement); this keeps it to the rivers and the sea. Built from
// the heights on a worker, in chunks (runtime child objects with this
// object's Material), and again whenever the terrain's heights change, so
// sculpting a shore moves the water.
class WaterBody final : public Engine::Core::Component
{
public:
    WaterBody();
    bool RequiresUpdate() const override { return false; }

    // Object holding the TerrainManager; empty: the scene's first.
    std::string terrainObjectName;
    // Metres above the water level the cut is made at: the water's edge runs
    // a little under the bank, so the shore never shows a gap.
    float shoreOverlap = .5f;
    // Height samples per side step (the terrain cells' grid spacing times this).
    int sampleStride = 2;
    // Terrain cells per chunk side (the pieces culled and rebuilt as one).
    int chunkCells = 8;
    // Metres of open water past the terrain's edge (0: none).
    float outerReach = 20000.f;
    // Half extent in cells when the terrain has no height archive (0: none).
    int cellExtent = 0;

    // Called each frame before drawing (SceneFramePreparation).
    void PrepareGeometry(IGraphicsProvider* provider);
    void OnDestroy() override;

    size_t GetChunkCount() const { return m_chunks.size(); }
    size_t GetTriangleCount() const { return m_triangles; }
    bool IsBuilding() const { return m_pending.valid(); }
    // Play waits for the first build (no dry riverbed at the start).
    bool IsReadyForPlay() const override { return !m_firstBuild; }
    const char* NotReadyReason() const override { return "building water"; }

    // The water over one cell's height grid ((countX + 1) x (countZ + 1)
    // heights, row by row in z, spacing apart from origin): triangles (x, z;
    // three per triangle) where the heights are below threshold, rows of
    // squares fully under it merged, the rest clipped along the threshold's
    // line (linear over each square's two triangles). stride: heights per
    // step. Appends to `out`.
    static void CellWater(const std::vector<float>& heights, int countX, int countZ, glm::vec2 spacing,
        glm::vec2 origin, float threshold, int stride, std::vector<glm::vec2>& out);

private:
    struct Built
    {
        std::vector<std::pair<glm::ivec2, std::vector<glm::vec2>>> chunks;   // chunk key, triangles (x, z)
    };
    TerrainManager* ResolveManager() const;
    void Clear();

    uint64_t m_signature = 0;
    uint64_t m_pendingSignature = 0;
    std::future<Built> m_pending;
    std::vector<uint64_t> m_chunks;
    size_t m_triangles = 0;
    bool m_firstBuild = true;   // no build taken yet (and a terrain to build from)
    std::chrono::steady_clock::time_point m_buildStart;
};
}
