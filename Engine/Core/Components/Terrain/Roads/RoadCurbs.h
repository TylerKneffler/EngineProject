#pragma once

#include "Core/Components/Component.h"
#include "Core/Components/Terrain/Editing/TerrainMeshStamp.h"
#include "Core/Components/Terrain/Roads/TerrainTrails.h"
#include <set>
#include <array>
#include <glm/glm.hpp>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <unordered_set>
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
// Junction nodes whose areas overlap are merged into one junction. Free road
// ends (capEnds) get a half circle round the roadbed's rounded end. Pieces
// meeting end to end are chained into one line.
std::vector<RoadCurbLine> BuildRoadCurbLines(const TerrainTrailNetwork& network, float cornerRadius = 3.f,
    float arcStep = .5f, bool capEnds = true);

// The roadbed inside each junction corner (road system phase 4): the
// triangle from where the two road edges meet to the curb arc's two tangent
// points, less the arc's circle (centre, radius), as BuildRoadCurbLines
// places the corner; with the road it belongs to.
struct RoadJunctionFill
{
    std::array<glm::vec2, 3> triangle;
    glm::vec2 centre{0.f};
    float radius = 0.f;
    uint32_t trail = 0;
    float angle = 0.f;   // radians between the corner's two road edges (a Y's gore is acute)
};
std::vector<RoadJunctionFill> BuildRoadJunctionFills(const TerrainTrailNetwork& network, float cornerRadius = 3.f,
    float arcStep = .5f);

// The junction geometry both of the above come from, computed once: the
// network build keeps it (TerrainTrailNetwork::CurbParts, for its junction
// radius and the default arc step), and BuildRoadCurbLines only chains its
// pieces when the radius and step match.
struct RoadCurbParts
{
    float cornerRadius = 0.f, arcStep = 0.f;
    std::vector<RoadCurbLine> corners, caps, edges;   // unchained pieces (closed false)
    std::vector<RoadJunctionFill> fills;
};
RoadCurbParts BuildRoadCurbParts(const TerrainTrailNetwork& network, float cornerRadius = 3.f, float arcStep = .5f);
// The parts' pieces chained into curb lines (caps included with capEnds).
std::vector<RoadCurbLine> ChainRoadCurbLines(const RoadCurbParts& parts, bool capEnds = true);
// Joins open curb ends within reach of each other (BuildRoadCurbLines does it;
// reach is under half the narrowest roadbed, so no road runs through a joined gap): what is left of
// junctions whose corners do not quite meet (a median's nose between two
// roadways, a corner past a bend), sub-metre gaps in the city. Gaps up to
// alongReach join when the gap runs along a curbed roadbed's edge (within
// alongTolerance of it, not into an uncurbed bed): curbs cut a few metres apart
// on another road's edge at a busy junction. caps: free-end caps whose half
// circles count as roadbed (as for CutRoadCurbsInRoadbeds).
void HealRoadCurbGaps(const TerrainTrailNetwork& network, std::vector<RoadCurbLine>& lines, float reach = 2.5f,
    const std::vector<RoadCurbLine>* caps = nullptr, float alongReach = 8.f, float alongTolerance = .5f);
// Cuts curb lines where they run more than margin metres into another curbed
// road's roadbed (roadways overlapping: a narrow street drawn over an
// avenue, two roads sharing a stretch), so each road's curb ends on the
// other's edge and HealRoadCurbGaps joins them round the union of the beds.
// Uncurbed roads (highways, ramps) cut nothing: curbs end at them.
// BuildRoadCurbLines does it between chaining and healing. sources: each
// result line's line index; cutEnds: each cut end made, with its cut's key
// (line index << 32 | the cut's ordinal along the line); caps: free-end caps
// (RoadCurbParts::caps) whose half circles count as roadbed; keepCuts: cuts
// (keys) left undone.
void CutRoadCurbsInRoadbeds(const TerrainTrailNetwork& network, std::vector<RoadCurbLine>& lines, float margin = .1f,
    std::vector<uint32_t>* sources = nullptr, std::vector<std::pair<glm::vec2, uint64_t>>* cutEnds = nullptr,
    const std::vector<RoadCurbLine>* caps = nullptr, const std::unordered_set<uint64_t>* keepCuts = nullptr);

// Draws curbs along a TerrainManager's roads: the curb lines swept with a
// curb profile (face from below the roadbed to just above the sidewalk, a
// top apron over the soft edge's ramp, a buried back), concrete, with mesh
// colliders. Built per terrain cell as cells load (heights from the loaded
// ground beside the curb), so the pieces stream with the terrain; the
// pieces of neighbouring cells share their cross-sections and join without
// seams. Rebuilt when the roads change. Each cell's curbs are split into
// chunks that dissolve out past viewDistance (a 15 cm curb is under a pixel
// there; from eye level its far pieces broke into flickering dashes where
// the coarser far terrain covered parts of it) and are disabled beyond it,
// colliders included.
//
// Stitched (stitch, on by default): the ground is cut along each curb
// segment's footprint, from the face's foot at the roadbed to the top's back
// edge, and ramps over stitchBand to those two edges, so road, curb and
// sidewalk meet exactly whatever the height grid does; the terrain fills
// the footprint itself (a slope inside the curb), so the ground stays closed
// where the curb is not drawn. Done in the distant quadtree's near leaves
// (TerrainManager::SetNearStitchCuts), the ground loaded cells show while
// distant terrain is on. The curb then needs no apron over the carve's ramp
// and no buried back.
class RoadCurbs final : public Engine::Core::Component
{
public:
    RoadCurbs();
    bool RequiresUpdate() const override { return false; }

    // Object holding the TerrainManager; empty: this object's, else the scene's first.
    std::string terrainObjectName;
    std::string material = "Engine/Core/Assets/City/Manhattan/Materials/curb_concrete.material";
    float cornerRadius = 3.f;
    float curbWidth = .15f;   // top of the curb stone
    float reveal = .02f;      // top above the sidewalk
    float bury = .12f;        // face below the roadbed
    bool colliders = true;
    bool capEnds = true;          // curb round free road ends
    float viewDistance = 120.f;   // metres; 0 draws curbs at any distance
    float fadeWidth = 30.f;       // metres of dissolve before viewDistance
    float chunkSize = 32.f;       // metres: the pieces that fade as one
    bool stitch = true;           // the ground is cut to the curb (above)
    float stitchBand = .5f;       // metres the ground ramps over to meet it

    // Called each frame before drawing (SceneFramePreparation).
    void PrepareGeometry(IGraphicsProvider* provider);
    void OnDestroy() override;

    // Cross-section points (x toward the sidewalk from the edge, y up from
    // the sidewalk ground) for a curb with this carve depth and apron.
    std::vector<glm::vec2> Profile(float depth, float apron) const;
    size_t GetLineCount() const { return m_lines.size(); }
    size_t GetBuiltCellCount() const;
    size_t GetBuiltChunkCount() const { return m_built.size(); }
    // Chunks drawn (enabled) after the last PrepareGeometry, and of those
    // the ones dissolving.
    size_t GetVisibleChunkCount() const { return m_visibleChunks; }
    size_t GetFadingChunkCount() const { return m_fadingChunks; }
    // Visibility of a piece at this distance from the camera (1 inside the
    // range, 0 past viewDistance).
    float VisibilityAt(float distance) const;

private:
    using Cell = std::pair<int, int>;
    // Terrain cell x, z, then the chunk's x, z within it.
    using ChunkKey = std::array<int, 4>;
    struct Chunk
    {
        uint64_t id = 0;
        glm::dvec3 centre{0.0};
        double radius = 0.0;
        // Its segments' footprints, manager space (stitch).
        std::vector<TerrainStampCut> cuts;
    };
    TerrainManager* ResolveManager() const;
    void Clear(TerrainManager* manager = nullptr);
    // Gives the manager the cuts of the cells whose chunks changed.
    void PublishCuts(TerrainManager& manager);
    bool BuildChunk(TerrainManager& manager, const ChunkKey& key, IGraphicsProvider* provider);
    void UpdateVisibility();

    uint64_t m_networkSignature = 0;
    uint64_t m_settingsSignature = 0;
    std::vector<RoadCurbLine> m_lines;
    // Per chunk: (line, segment) pairs whose middle lies in it.
    std::map<ChunkKey, std::vector<std::pair<uint32_t, uint32_t>>> m_segmentsByChunk;
    std::map<ChunkKey, Chunk> m_built;
    // Chunks to build: those in loaded cells not built yet, gathered when the
    // network or the loaded cells change (TerrainManager::
    // GetLoadedCellsRevision), not every frame: walking every chunk of the
    // city each frame was a quarter of the simulation thread (2026-12-02).
    // A chunk whose neighbouring ground is not loaded yet waits for the next
    // change.
    std::vector<ChunkKey> m_pending;
    uint64_t m_pendingRevision = 0;
    size_t m_visibleChunks = 0, m_fadingChunks = 0;
    std::set<Cell> m_cutCellsChanged;
};
}
