#pragma once

#include "Core/Components/Component.h"
#include "Core/Components/Terrain/Volume/TerrainVolume.h"
#include "Core/Components/Terrain/Editing/TerrainMeshStamp.h"
#include "Core/Components/Terrain/Volume/TerrainVolumeBuild.h"
#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Engine::Core { class Object; }
namespace Engine::Scene { class Scene; }

namespace Engine::Components
{
class Material;

// Terrain drawn from a density volume (TerrainVolume), in chunks of
// `chunkCells`^3 cells, each a runtime child object, all one sheet:
//   * Level of detail: a chunk shows level 0 (every sample) inside
//     `lod1Distance` metres of the camera, then 1, 2 and 3 (every 2nd, 4th,
//     8th sample) out to `lod2Distance`, `lod3Distance` and `drawDistance`.
//   * One layer: chunks tile exactly and are joined across levels
//     (MeshSurfaceNets with SurfaceNetsSeams: the finer chunk joins its edge
//     to the coarser chunk's vertices), so the surface never doubles, also
//     between cells. A chunk's mesh then depends on its neighbours' levels,
//     so levels are chosen for every volume in the scene together, from one
//     camera position that moves on in steps of `lodStepMetres` once the last
//     step is shown; the chunks that change are meshed on worker threads (at
//     most a few at once, nearest first) and all swap in on one frame. The
//     old mesh stays and the two cross-fade (overlapped, so no pixel shows
//     what is behind the terrain) by the camera's travel, not time: over
//     SceneSettings::lodTransitionFraction of the first level bound (or what
//     the camera's speed asks for), one progress for every chunk of the
//     step, so both sides of every seam choose old or new alike per pixel;
//     the next step waits for the fade. Cells join the next step once their
//     volume is built.
//   * Collision: level-0 chunks within `collisionDistance` get a hidden copy
//     with a MeshObjectCollider on a static RigidBody.
//   * Shading: the terrain's layered path (TerrainBatchAppearance):
//     `flatMaterial` on surfaces facing up, `steepMaterial` on steep faces,
//     overhangs and ceilings, blended by slope (`steepStart` .. `steepEnd`
//     in 1 - normal.y), `textureTiling` repeats over `worldExtent` metres.
// Volume terrain stages 1-3 (.md/todo.md); `volumeFile` (tools/terrain_volume.py)
// or the object's Terrain (fromTerrain).
class VolumeTerrain : public Engine::Core::Component
{
public:
    VolumeTerrain();
    ~VolumeTerrain() override;
    void Deserialize(const Engine::Serialization::JsonValue& value) override;
    void OnAfterDeserialize(Engine::Graphics::IGraphicsProvider* provider) override;
    void Update() override;
    void OnDestroy() override;
    // Reloads the volume and drops every chunk (they are remeshed as needed).
    void Rebuild();
    // fromTerrain: the input changed (edits, neighbours): builds again and
    // swaps the new chunks in once the view's are ready; the current ones
    // draw until then. A build under way is followed by another.
    void Refresh();
    const TerrainVolume* Volume() const { return m_volume.get(); }
    struct Stats
    {
        size_t chunksShown = 0, chunksMeshing = 0, colliders = 0;
        size_t triangles = 0;
        size_t chunksAtLevel[4] = {};
    };
    const Stats& GetStats() const { return m_stats; }
    // Review override (the LodCycle script): every chunk inside the cells'
    // edge rings meshes at this level (0..3) whatever the distance; -1 off.
    // Edge rings keep their own level (fixed edges), so cell edges never
    // change. Every scene's volumes start a new step when it changes.
    static void SetReviewLevel(int level);
    static int ReviewLevel();

    std::string volumeFile;
    // Stage 3: build the volume from this object's Terrain (its heights,
    // BuildTerrainVolume) instead of `volumeFile`, shade it with the
    // terrain's layers (painted weights on gentle ground, `steepLayer` on
    // steep faces) and hide the terrain's own mesh. The Terrain keeps serving
    // heights and paint to everything else.
    bool fromTerrain = false;
    int steepLayer = 4;
    float sampleSpacing = 1.f;
    // fromTerrain: the neighbours' heights (TerrainVolumeInput); the volume
    // reads past the cell's edge. Not serialized.
    std::array<std::vector<float>, 9> neighbourHeights;
    // fromTerrain: shapes added and carved (caves, arches), in this cell's
    // space: `editFile`'s (a .volumeedit), then `edits` (TerrainManager's,
    // the neighbours' included; not serialized).
    std::string editFile;
    std::vector<TerrainVolumeEdit> edits;
    // Cells of one grid (TerrainManager sets them; not serialized): volumes
    // of one group at neighbouring cells join into one sheet. A volume of no
    // group stands alone.
    const void* group = nullptr;
    int cellX = 0, cellZ = 0;
    // Faces of this cell on the map's outer edge (-x, +x, -z, +z; set by the
    // TerrainManager, not serialized): no skirt there, the terrain ends.
    std::array<bool, 4> mapEdge{};
    // fromTerrain: scanned rock over steep faces (a seamless rock tile,
    // projected from three sides at its terrainUvScale), tinted. Empty: none.
    std::string rockMaterial;
    glm::vec3 rockTint{1.f};
    std::string flatMaterial;
    std::string steepMaterial;
    float steepStart = 0.25f;
    float steepEnd = 0.45f;
    float textureTiling = 16.f;
    float worldExtent = 128.f;
    // Must divide 32 (cells share chunk boundaries) and the volume's width.
    int chunkCells = 32;
    // Fixed levels and edges (TerrainManager::volumeFixedEdges): chunks
    // along the cell's faces at BorderLevel, the rest at level 0, whatever
    // the distance; neighbouring cells count as missing for the seams, so
    // every cell closes on its own faces from the face samples, as the
    // distant nodes do, and its edges never depend on a neighbour.
    bool fixedEdges = false;
    float lod1Distance = 64.f;
    float lod2Distance = 128.f;
    float lod3Distance = 256.f;
    float drawDistance = 600.f;
    // Shape-driven levels (todo.md "Unified terrain LOD", Phase 2): a chunk
    // beyond lod1Distance takes the coarsest level whose geometric error
    // (how far its surface departs from full detail, measured per chunk when
    // the volume is installed) projects to at most this many pixels on a
    // 1080-line screen. Flat ground coarsens early, ridges keep their
    // triangles. 0: the fixed distances (or, with fixedEdges, full detail).
    // With fixedEdges the ring along the cell's faces keeps BorderLevel.
    float screenError = 0.f;
    float collisionDistance = 96.f;
    // Detail (fromTerrain): within this many metres of the camera, a chunk
    // that a volume edit with detail 2 or 4 reaches (TerrainVolumeEdit::detail;
    // the brushes' Detail option, detail-only marks, stamped meshes) is
    // sampled that many times finer than sampleSpacing, from the same density
    // the volume is built from, and joins the chunks around it seamlessly
    // (it owns the edges it shares with them), whatever their levels.
    // 0: no detail.
    float detailDistance = 48.f;
    // Collision only (TerrainManager: while distant terrain is on its
    // quadtree draws the cell): only level-0 chunks within collisionDistance are
    // meshed (kept to 1.5 x, as collision is), the rest not at all. Not
    // serialized; the manager sets it.
    bool collisionOnly = false;
    float lodStepMetres = 16.f;

    // A chunk's mesh: its level and its 26 neighbours' strides (0: none).
    struct Key
    {
        int level = -1;   // -1: not drawn
        // Detail factor (2 or 4) of a level-0 chunk sampled finer; 0: none.
        int detail = 0;
        // Neighbours' strides; a detail neighbour is -factor (finer than 1).
        std::array<int, 27> strides{};
        // The volumes of this cell and the cells around (seams read them).
        std::array<const void*, 9> cells{};
        // The external cuts reaching the chunk (SetExternalCuts), hashed: a chunk remeshes
        // when they change.
        uint64_t cuts = 0;
        bool operator==(const Key& other) const
        {
            return level == other.level && detail == other.detail && strides == other.strides &&
                cells == other.cells && cuts == other.cuts;
        }
        bool operator!=(const Key& other) const { return !(*this == other); }
    };

private:
    // A meshed chunk. The meshing job also builds the CPU mesh (bounds
    // included) and its buffers' bytes, and the GPU vertex buffer where the
    // backend can create one off the main thread; Update installs the rest
    // as each chunk arrives. The swap, which every cell of a group takes on
    // the same frame, then only switches meshes: installing ~100 chunks at
    // the swap held the main thread up to 96 ms (meadow walk, 2026-11-24).
    struct Built
    {
        Key key;
        size_t triangles = 0;
        std::unique_ptr<Mesh> mesh;
        std::shared_ptr<Engine::Graphics::IGraphicsBuffer> vertexBuffer;
        bool installed = false;
    };
    struct Chunk
    {
        glm::ivec3 index{0};                    // in this volume
        glm::ivec3 world{0};                    // in the group
        glm::vec3 minimum{0.f}, maximum{0.f};   // object space
        uint64_t cutSignature = 0, cutRevision = 0;   // Key::cuts, at the external cuts' revision
        Engine::Core::Object* object = nullptr;
        Mesh* mesh = nullptr;
        Engine::Core::Object* collision = nullptr;
        Key shown;                  // drawn now
        int slot = 0;               // the drawn mesh's runtime-LOD slot
        // The old mesh is held in the other slot while the step's cross-fade
        // runs (LevelSteps::fadeProgress); released when it ends. fadeStep:
        // the step it swapped in.
        bool fading = false;
        uint64_t fadeStep = 0;
        size_t triangles = 0;
        Key wanted;                 // for the step being prepared
        std::future<Built> job;
        Key jobKey;
        bool meshing = false;
        std::optional<Built> ready; // meshed for `wanted`, waiting for the swap
        // Geometric error (metres) of levels 0-3 against full detail, coarser
        // levels at least the finer ones' (screenError); set once measured.
        std::array<float, 4> error{};
        bool errorReady = false;
        // The finest detail (1, 2 or 4) of the edits reaching the chunk.
        int detail = 1;
    };
    void ReleaseChunks();
    void InstallBuilt(Built& built, Engine::Graphics::IGraphicsProvider* provider);
    // Sets up the chunk table for m_volume.
    void InstallVolume();
    // fromTerrain: the density being built on a worker thread.
    std::future<std::shared_ptr<TerrainVolume>> m_volumeJob;
    // fromTerrain: starts a build of the current input (false: no build slot
    // free, or no heights yet).
    bool StartBuild();
    // Another build is wanted once the one under way ends (Refresh).
    bool m_rebuildPending = false;
    // Chunks of the volume being replaced, drawn until the new ones show.
    std::vector<Chunk> m_retiring;
    void DropChunk(Chunk& chunk);
    // Level choice shared by the scene's volumes (VolumeTerrain.cpp).
    void Register();
    void Unregister();
    int LevelAt(const glm::ivec3& world, const glm::dvec3& camera) const;
    // screenError's level for a chunk (-1: not in use for it), and the
    // distance at which it would turn one level coarser (geomorph target).
    int ErrorLevel(const glm::ivec3& world, const glm::dvec3& camera) const;
    float ErrorMorphDistance(const Chunk& chunk, int level) const;
    bool IsRingChunk(const glm::ivec3& world) const;
    // Measures every chunk's level errors on a worker (InstallVolume).
    std::future<std::vector<std::array<float, 4>>> m_errorJob;
    bool m_drawn = true;
    // This volume's chunk at `world` (group chunk coordinates), or null.
    const Chunk* FindChunk(const glm::ivec3& world) const;
    int StrideAt(const glm::ivec3& world, const glm::dvec3& camera) const;
    // The detail factor a chunk of this volume shows (0: none).
    int DetailAt(const glm::ivec3& world, const glm::dvec3& camera) const;
    // fromTerrain: the input the shown volume was built from (detail chunks
    // sample its density), and the one being built.
    std::shared_ptr<const TerrainVolumeInput> m_input, m_buildInput;
    std::shared_ptr<const TerrainDensityField> m_density;
    // Stitched mesh stamps (TerrainVolumeEdit::stitch, TerrainMeshStamp.h):
    // the cuts every chunk of the installed volume is meshed with (its own
    // stamps and the neighbours' reaching in), and the drawn stamps this
    // cell owns (those whose centre lies in it), by placement.
    std::shared_ptr<const std::vector<TerrainStampCut>> m_stampCuts;
    // Cuts from outside the cell's edits (TerrainManager::SyncCollisionCuts: buildings' ground
    // pads), in the cell's space, and the revision they were given at.
    std::shared_ptr<const std::vector<TerrainStampCut>> m_externalCuts;
    uint64_t m_externalCutRevision = 0;
    std::map<std::string, Engine::Core::Object*> m_stampObjects;
    void SyncStampObjects();
    void ReleaseStampObjects();
    // The cuts reaching a chunk's box (object space); null when none.
    std::shared_ptr<const std::vector<TerrainStampCut>> StampCutsFor(const glm::vec3& minimum,
        const glm::vec3& maximum) const;
    // Detail is asked for once this volume's chunks have swapped in: a new
    // cell (or one rebuilt after an edit) shows at once, its detail chunks
    // follow in a later step instead of holding up the swap.
    bool m_detailAllowed = false;
    // The level whose spacing is a one-cell distant node's (-1: none), and
    // whether a chunk lies on the border with a cell that is not loaded.
    int BorderLevel() const;
    bool BordersDistant(const glm::ivec3& world) const;
    bool HasChunk(const glm::ivec3& world) const;
    void ChooseKeys(const glm::dvec3& camera);
    // The volumes of the cells around (index (dz + 1) * 3 + dx + 1) in the
    // step; null where there is none.
    std::array<std::shared_ptr<const TerrainVolume>, 9> m_cellVolumes;
    void SwapIn(const glm::vec3& eye);
public:
    // The volume built and every chunk showing what it wants (asked by the
    // TerrainManager for the cells around the viewer only).
    bool ChunksReady() const;
private:
    // Ends a held cross-fade; release: the other slot's mesh is retired.
    void EndCrossfade(Chunk& chunk, bool release);
    glm::ivec3 ChunkGrid() const;
    int ChunkYBase() const;
    glm::dvec3 Anchor() const;   // world position of the group's chunk (0, 0, 0)
    uint64_t m_keysStep = 0;     // the step m_chunks' wanted keys are for
    bool m_registered = false;

public:
    // A terrain's painted layer weights (fromTerrain), read by meshing jobs.
    struct Paint
    {
        int cellsX = 0, cellsY = 0;
        float cellWidth = 1.f, cellDepth = 1.f;
        size_t layers = 0;
        std::vector<float> weights;   // per grid vertex and layer
        std::vector<float> lushness;  // per grid vertex (may be empty)
    };
    // Scanned rock over steep faces (the triplanar rock path, Object.hlsl):
    // a layer-array slice after the painted layers, projected from three sides.
    struct RockSlice
    {
        int slice = -1;            // -1: none
        float repeatsPerMetre = .1f;
        glm::vec3 tint{1.f};
    };
    // What the near leaves of the distant quadtree shade with
    // (TerrainManager, distant terrain on): the same layers, rock and tiling.
    const std::vector<std::shared_ptr<Material>>& GetLayerMaterials() const { return m_layerMaterials; }
    const RockSlice& GetRock() const { return m_rock; }
    float GetTiling() const { return m_tiling; }
    float GetExtent() const { return m_extent; }
    // A chunk's paint (weights, steep layer, rock, lushness, the cell's 0..1
    // uv) on vertices in the cell's space.
    static void PaintVertices(std::vector<Mesh::Vertex>& vertices, const Paint& paint,
        int steepLayer, float start, float end, const RockSlice& rock);
    // Read by the shared level choice.
    bool PreparedFor(uint64_t step) const { return m_preparedStep == step; }
    // fromTerrain: its chunks are built (the first ones have swapped in).
    bool IsReady() const { return m_terrainHidden; }
    // Whether the chunks draw (TerrainManager hands a cell between its
    // chunks and the distant tiles in one frame, todo.md "Unified terrain
    // LOD" 4c): off, every chunk object is disabled; new chunks follow it.
    // Stitched cuts from outside the cell's edits (TerrainManager::SyncCollisionCuts), cell
    // space; the chunks they reach remesh. `revision` is the manager's, kept for its check.
    void SetExternalCuts(std::shared_ptr<const std::vector<TerrainStampCut>> cuts, uint64_t revision);
    uint64_t ExternalCutRevision() const { return m_externalCutRevision; }
    void SetDrawn(bool drawn);
    bool IsDrawn() const { return m_drawn; }
    // Ready and drawn: the cell's own chunks are what shows.
    bool IsShowing() const { return m_terrainHidden && m_drawn; }
    // ENGINE_VOLUME_TERRAIN_CHECK=1, after each swap: the shown chunks of
    // these volumes must be one closed sheet. Vertical lines every metre must
    // cross it an odd number of times (an even count is a hole or a doubled
    // layer) and every edge must be shared by two triangles; prints counts and
    // the first places that fail.
    static void CheckLayer(const std::vector<VolumeTerrain*>& volumes);
    // Edit mode: the scene clock stands still, so the editor starts each
    // frame of volume updates with this (TerrainManager::UpdateEditorStreaming).
    static void AdvanceEditorFrame();
    // Edit mode runs no component Update: once a frame the editor updates the
    // volumes no Terrain Manager does (a Terrain of its own) with this.
    // Nothing while the scene plays.
    static void UpdateEditorStandalone(Engine::Scene::Scene& scene);
    // Under a Terrain Manager, which updates it in edit mode.
    bool HasManager() const;
private:
    uint64_t m_preparedStep = 0;
    // Idle (VolumeTerrain::Update): the last full pass had nothing to finish,
    // mesh, install, fade or collide for step m_idleStep / m_idleShown; until
    // the step moves or the camera comes within collision reach the chunk
    // loops are skipped (every loaded cell walked its 64 chunks each frame,
    // ~16 % of the simulation thread at 300 cells, 2026-11-29).
    bool m_idle = false;
    uint64_t m_idleStep = 0, m_idleShown = 0;
    glm::vec3 m_idleMinimum{0.f}, m_idleMaximum{0.f};
    // The idle check's inputs, kept so it runs first in Update: the cell's
    // box in world space, the scene's level steps, the source terrain.
    glm::dvec3 m_idleWorldMinimum{0.0}, m_idleWorldMaximum{0.0};
    const void* m_idleScene = nullptr;
    void* m_idleSteps = nullptr;
    const class Terrain* m_idleTerrain = nullptr;
    // Every chunk wanted and shown at no level (a collision-only cell out of
    // reach): such a cell answers new steps without its loops.
    bool m_idleHidden = false;
    std::shared_ptr<const TerrainVolume> m_volume;
    std::shared_ptr<const Paint> m_paint;
    std::vector<std::shared_ptr<Material>> m_layerMaterials;
    RockSlice m_rock;
    float m_tiling = 16.f, m_extent = 128.f;
    // fromTerrain: the terrain's own mesh has been handed over (hidden).
    bool m_terrainHidden = false;
    // fromTerrain: the Terrain surface revision the volume was built from;
    // a newer one (height or paint edits) builds again.
    uint64_t m_terrainSurfaceRevision = 0;
    std::chrono::steady_clock::time_point m_buildStarted{};
    std::vector<Chunk> m_chunks;
    Stats m_stats;
    // Edit mode: when Update last ran (fades take wall time there).
    std::chrono::steady_clock::time_point m_editorTick{};
};

// A detail chunk's mesh (VolumeTerrain::detailDistance): the density on a
// lattice `factor` times finer than the volume's over the chunk (`cells`
// coarse cells from sample `first`) and a margin, meshed with the chunk's
// seams (`key`) in that lattice. `cellVolumes` are this cell's and its
// neighbours' volumes (index (dz + 1) * 3 + dx + 1), `field` the density the
// volume was built from. `shellOnly` visits only the fine cells near the
// surface (SurfaceNetsSeams::shellOnly; the same mesh, todo.md 10b); false
// walks every fine cell (the reference the tests compare with).
struct DetailMeshTimings { double fillMs = 0.0, meshMs = 0.0; };
void MeshDetailChunk(const TerrainVolume& volume,
    const std::array<std::shared_ptr<const TerrainVolume>, 9>& cellVolumes, const glm::ivec3& alignment,
    const glm::ivec2& cellSamples, const TerrainDensityField& field, const glm::ivec3& first, int cells,
    const VolumeTerrain::Key& key, int factor, std::vector<Mesh::Vertex>& vertices, std::vector<uint32_t>& indices,
    bool shellOnly = true, DetailMeshTimings* timings = nullptr);
}
