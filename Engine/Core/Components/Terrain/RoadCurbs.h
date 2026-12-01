#pragma once

#include "Core/Components/Component.h"
#include "Core/Components/Terrain/TerrainTrails.h"
#include <glm/glm.hpp>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

class IGraphicsProvider;

namespace Engine::Components
{
class TerrainManager;

// A curb line (.md/todo.md "Road system" phase 3): a connected polyline along
// road edges and around junction corners (manager space x, z), with the
// direction toward the sidewalk at each point, and the road's carve depth
// and soft edge there (the curb's face spans the carve, its top apron the
// soft edge's ramp). Closed lines go round a block.
struct RoadCurbLine
{
    std::vector<glm::vec2> points;
    std::vector<glm::vec2> toSidewalk; // unit, per point
    std::vector<float> depth, apron;   // per point
    bool closed = false;
};

// The curb lines of every road in a trail network: each road side along its
// roadbed edge, stopping at junctions, where neighbouring arms join with an
// arc of cornerRadius tangent to both edges (arms nearly opposite, the far
// side of a T, and bends where two roads meet end to end join straight).
// Pieces meeting end to end are chained into one line.
std::vector<RoadCurbLine> BuildRoadCurbLines(const TerrainTrailNetwork& network, float cornerRadius = 3.f,
    float arcStep = .5f);

// Draws curbs along a TerrainManager's roads: the curb lines swept with a
// curb profile (face from below the roadbed to just above the sidewalk, a
// top apron over the soft edge's ramp, a buried back), concrete, with mesh
// colliders. Built per terrain cell as cells load (heights from the loaded
// ground beside the curb), so the pieces stream with the terrain; the
// pieces of neighbouring cells share their cross-sections and join without
// seams. Rebuilt when the roads change.
class RoadCurbs final : public Engine::Core::Component
{
public:
    RoadCurbs();
    bool RequiresUpdate() const override { return false; }

    // Object holding the TerrainManager; empty: this object's, else the scene's first.
    std::string terrainObjectName;
    std::string material = "Engine/Core/Assets/City/Manhattan/Materials/blockout_concrete.material";
    float cornerRadius = 3.f;
    float curbWidth = .15f;   // top of the curb stone
    float reveal = .02f;      // top above the sidewalk
    float bury = .12f;        // face below the roadbed
    bool colliders = true;

    // Called each frame before drawing (SceneFramePreparation).
    void PrepareGeometry(IGraphicsProvider* provider);
    void OnDestroy() override;

    // Cross-section points (x toward the sidewalk from the edge, y up from
    // the sidewalk ground) for a curb with this carve depth and apron.
    std::vector<glm::vec2> Profile(float depth, float apron) const;
    size_t GetLineCount() const { return m_lines.size(); }
    size_t GetBuiltCellCount() const { return m_built.size(); }

private:
    using Cell = std::pair<int, int>;
    TerrainManager* ResolveManager() const;
    void Clear();
    bool BuildCell(TerrainManager& manager, Cell cell, IGraphicsProvider* provider);

    uint64_t m_networkSignature = 0;
    uint64_t m_settingsSignature = 0;
    std::vector<RoadCurbLine> m_lines;
    // Per cell: (line, segment) pairs whose middle lies in it.
    std::map<Cell, std::vector<std::pair<uint32_t, uint32_t>>> m_segmentsByCell;
    std::map<Cell, uint64_t> m_built; // cell: generated object id
};
}
