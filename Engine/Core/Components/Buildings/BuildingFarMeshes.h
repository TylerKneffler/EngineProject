#pragma once

#include "Core/Components/Buildings/BuildingFarMesh.h"
#include "Core/Components/Component.h"

#include <glm/glm.hpp>

#include <chrono>
#include <cstdint>
#include <future>
#include <array>
#include <map>
#include <set>
#include <memory>
#include <string>
#include <vector>

namespace Engine::Scene { class Scene; }

namespace Engine::Components
{
class BuildingAssembly;
class TerrainManager;

// Distant assembled buildings drawn as their far meshes (BuildingFarMesh, HLOD) instead of their
// instanced parts: a running scene's buildings past `nearDistance` from the game camera drop their
// parts (and interiors, doors, colliders) and show the merged, simplified mesh of their shell
// (with their floors behind clear glass in the nearer levels, no furniture); nearer ones draw as before. A streamed cell (the buildings under one
// object) whose buildings are all far draws as one mesh per material (one vertex-coloured, plus
// its glass), so a district is a few hundred draws instead of thousands of instanced parts.
//
// Far meshes are baked from the buildings' settings on worker threads the first time a cell is
// seen and kept in `cacheDirectory` (one file per cell's set of buildings, by their hash), so
// later runs load them. One per scene (on any object); without it buildings draw as before.
class BuildingFarMeshes final : public Engine::Core::Component
{
public:
    BuildingFarMeshes();

    bool enabled = true;
    float nearDistance = 150.f;        // m: buildings nearer draw their parts
    float levelDistance = 400.f;       // m: cells farther draw the second (coarser) level
    float level0Sample = 200.f, level0Cluster = .5f;   // what level 0 shows (m) and its cell (m)
    float level1Sample = 600.f, level1Cluster = 1.5f;
    float level2Sample = 1500.f, level2Cluster = 4.f;  // the distant cells' level
    glm::vec3 glassColour{.035f, .045f, .055f};       // windows in the far meshes (linear; no rooms behind)
    int floorLevels = 2;                               // far levels showing floors through clear glass
    // Most vertices in one merged far mesh object: a cell's buildings past it split into
    // several (one buffer of millions of vertices drew as spikes, 2026-12-07).
    int mergeVertexLimit = 1000000;
    int shadowLevels = 1;                              // far levels below this cast sun shadows
    // The far meshes' material (vertex colours); glass keeps its own.
    std::string material = "Engine/Core/Assets/Buildings/Materials/far_building.material";
    std::string cacheDirectory = ".local/cache/far_buildings";
    int bakeJobs = 6;                  // cells baked at once (each on its own worker)
    // When the scene starts (before its first frame): if the TerrainManager's building archive or
    // these settings changed since the cache was last baked (a stamp file in cacheDirectory), every
    // archive cell whose far mesh file is missing bakes then, and files no cell names are deleted.
    // The cache is build output (not in git): a fresh checkout bakes it on its first start.
    bool rebuildOnStart = true;
    int rebuildJobs = 0;               // workers for that bake (0: every core but two)
    int switchesPerFrame = 6;          // buildings changing between parts and far mesh a frame
    // Cells of the TerrainManager's building archive not loaded (or not built yet) within this
    // distance (m) draw their buildings' baked far meshes (coarsest level, from cacheDirectory)
    // in place of the archive's stand-in boxes; 0: boxes only.
    float distantDistance = 1500.f;
    // Building review (BuildingStandInMode, .md/building_impostor_plan.md): what every loaded building
    // draws whatever its distance. -1 Auto: by distance, or a cell's own BuildingStandIn; 0 its parts;
    // 1-3 far level 0-2; 4 the facade shell (BuildingFarMeshSettings::Shell, baked when shellLevel).
    int standInMode = -1;
    // The facade shell (R4): baked (into its own files beside the levels') and drawn by distance:
    // loaded cells past shellDistance draw it instead of their level, archive cells not loaded
    // draw it from shellDistance out to shellMaxDistance (level 2 nearer, their boxes beyond).
    bool shellLevel = false;
    float shellDistance = 1500.f;     // m
    float shellMaxDistance = 6000.f;  // m
    // Cells not loaded that draw their shells are merged into blocks of this many cells a side
    // (one mesh per material for the block, not per cell): out to shellMaxDistance that is most
    // of a city, ~1,800 cell objects a frame at 1 (the Midtown loop 9.7 -> 25-29 ms, RTX 4090,
    // 2026-12-11). 1: a block per cell.
    int shellBlockCells = 4;
    bool shellCardsOpaque = true;     // window cards opaque in the shells (alpha-tested ones flickered)
    float shellPartsSample = 1500.f;  // m: the shell draws past shellDistance
    float shellCluster = 2.f;         // m
    float shellBackingInset = .3f;    // m

    // Each frame before drawing (SceneFramePreparation), after the interiors.
    static void Update(Engine::Scene::Scene& scene);

    BuildingFarMeshSettings Settings() const;
    bool ShellsOn() const;   // shellLevel, or ENGINE_BUILDING_SHELLS for a run
    bool CardsOpaque() const;   // shellCardsOpaque, or ENGINE_BUILDING_SHELL_CARDS_OPAQUE for a run

    void Start() override;
    void Disabled() override;
    void OnDestroy() override;
    bool RequiresUpdate() const override { return false; }

    // pending: cells still loading or baking (queued ones too).
    struct Statistics { size_t cells = 0, ready = 0, baking = 0, pending = 0, merged = 0, farBuildings = 0, nearBuildings = 0, objects = 0;
        size_t distantCells = 0, distantMissing = 0, distantShells = 0, distantBlocks = 0;
        float shellReach = 0.f; };   // m: how far shells draw now (ShellReach)
    const Statistics& GetStatistics() const { return m_statistics; }

private:
    struct Merge;   // a cell's merged far meshes, built on a worker (BuildingFarMeshes.cpp)
    struct Building
    {
        uint64_t object = 0;
        uint64_t key = 0;
        glm::vec3 minimum{0.f}, maximum{0.f};   // world bounds of its far mesh
        bool isFar = false;                        // its parts dropped (BuildingAssembly::SetFarDrawn)
        // Looked up again when the scene's BuildingAssembly list changed
        // (m_indexRevision): a removed building takes its assembly with it.
        Engine::Core::Object* frameObject = nullptr;
        BuildingAssembly* frameAssembly = nullptr;
        uint64_t frameRevision = 0;
    };
    struct Cell
    {
        uint64_t object = 0;
        uint64_t key = 0;
        std::vector<uint64_t> members;           // its building objects, in scene order
        std::vector<Building> buildings;         // by key
        std::future<std::shared_ptr<BuildingFarMeshCell>> job;
        std::shared_ptr<BuildingFarMeshCell> data;
        bool failed = false;
        int level = -1;
        bool merged = false;
        uint64_t shown = 0;                      // signature of what its objects draw
        std::vector<bool> shownFar;              // which buildings its objects draw
        std::vector<uint64_t> objects;           // runtime far mesh objects
        // The next merge (built on a worker), shown once ready; the objects
        // above keep drawing until then.
        std::future<std::shared_ptr<Merge>> merging;
        bool settled = false;                    // draws what it should (no merge outstanding)
        int mode = -1;                           // BuildingStandInMode this run (standInMode or its BuildingStandIn)
    };
    // An archive cell not loaded (or loaded, its buildings not built yet) drawn from its baked
    // far meshes; the TerrainManager hides its stand-in boxes meanwhile (SetFarStandInsCovered).
    struct DistantCell
    {
        std::future<std::shared_ptr<Merge>> job;
        std::vector<uint64_t> objects;
        bool missing = false;                    // no baked file: its boxes stay
        bool shell = false;                      // its objects draw the shells (else level 2)
        bool jobShell = false;                   // the job loads the shells
        bool shellMissing = false;               // no shell file: level 2 instead
        int releaseFrames = -1;                  // counting down to removal once its boxes return
        // The shells (cell frame, not yet on the GPU), drawn by the cell's block (ShellBlock);
        // objects above then only hold level 2 while the block takes it over or gives it back.
        std::shared_ptr<const Merge> shellData;
        bool wantShell = false;                  // this frame: past shellDistance (with shells)
        bool inBlock = false;                    // its block's objects draw it
    };
    using GridCell = std::pair<int, int>;
    // shellBlockCells x shellBlockCells cells' shells merged into one mesh per material.
    struct ShellBlock
    {
        std::future<std::shared_ptr<Merge>> job;
        std::vector<uint64_t> objects;
        std::vector<GridCell> shown;             // cells the objects draw (sorted)
        std::vector<GridCell> jobCells;          // cells the job merges (sorted)
    };
    static TerrainManager* FindDistantManager(Engine::Scene::Scene& scene, uint64_t objectId);
    void RunDistant(Engine::Scene::Scene& scene, const glm::vec3& eye);
    // How far the shells draw: shellMaxDistance, stepped in toward shellDistance while video
    // memory is short and back out once it frees up (the project's geometry memory budget,
    // DetailBudgetSettings::geometryBudgetEnabled).
    float ShellReach();
    float m_shellReach = -1.f;                   // -1: not set yet (shellMaxDistance)
    std::chrono::steady_clock::time_point m_shellReachChanged{};
    bool m_shellReachShrunk = false;             // the last step was in
    void RunShellBlocks(Engine::Scene::Scene& scene, TerrainManager& manager, Engine::Core::Object& parent,
        double spanX, double spanZ);
    void RemoveDistant(Engine::Scene::Scene& scene, GridCell cell, DistantCell& distant);
    void RemoveBlocks(Engine::Scene::Scene& scene);
    std::map<GridCell, DistantCell> m_distant;
    std::map<GridCell, ShellBlock> m_blocks;
    // RunDistant's full pass (every cell in reach) runs when this changes: the loaded cells that
    // draw, the camera's 25 m square, the distances. Between passes only these cells are visited:
    // those still loading (with their distance at the last pass) and those being released.
    uint64_t m_distantKey = 0;
    std::vector<std::pair<float, GridCell>> m_distantActive;
    std::vector<GridCell> m_distantReleasing;
    std::array<size_t, 3> m_distantCounts{};   // distantCells, distantShells, distantMissing at the last pass
    bool m_blocksBusy = false;                   // a block merging or not matching its cells (RunShellBlocks runs again)
    size_t m_blockCount = 0;                     // blocks drawing at the last RunShellBlocks
    int m_blockCells = 0;                        // shellBlockCells the blocks were made with
    uint64_t m_distantManager = 0;               // the TerrainManager's object id
    uint64_t m_distantRoot = 0;                  // runtime object holding the distant meshes
    void Run(Engine::Scene::Scene& scene);
    void RemoveObjects(Engine::Scene::Scene& scene, Cell& cell);
    void StartMerge(Engine::Scene::Scene& scene, Cell& cell, std::vector<bool> shownFar, int level, uint64_t signature);
    void ShowMerge(Engine::Scene::Scene& scene, Cell& cell, Merge& merge);
    void ReleaseAll();
    void RebuildCache(Engine::Scene::Scene& scene);   // Start: the archive's cells baked when it changed
    // cacheDirectory on disk (resolved once per value): an Assets/ path lands in the checkout's
    // assets even before the directory exists, not under the working directory.
    const std::string& CacheDirectory();
    std::string m_cachePath, m_cachePathOf;

    std::map<uint64_t, Cell> m_cells;   // by cell object id
    Statistics m_statistics;
    // The scene's buildings (owner, cell id, own id), rebuilt when the
    // BuildingAssembly list changes; buildings by cell, rebuilt when that or
    // the set of enabled buildings changes (was every frame: ~2 id lookups a
    // building, 2026-12-06).
    struct IndexedBuilding { Engine::Core::Object* owner = nullptr; uint64_t cell = 0, id = 0; };
    std::vector<IndexedBuilding> m_index;
    uint64_t m_indexRevision = 0, m_byCellEnabled = 0;
    bool m_byCellValid = false;
    std::map<uint64_t, std::vector<uint64_t>> m_byCell;
    // Jobs of cells unloaded while baking or merging: a std::async future
    // blocks in its destructor, so they wait here (released once ready)
    // instead of stalling the frame that unloads the cell (up to 15 ms).
    std::vector<std::future<std::shared_ptr<BuildingFarMeshCell>>> m_retiringJobs;
    std::vector<std::future<std::shared_ptr<Merge>>> m_retiringMerges;
    void RetireFinishedJobs();
};
}
