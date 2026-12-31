#pragma once

#include "Core/Components/Script.h"
#include "Core/Components/SpatialUpdate.h"
#include "Core/Components/PropertyMacros.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Mesh/MeshInstanceLayerData.h"
#include "Core/Components/Terrain/Objects/TerrainObjectLayer.h"
#include "Core/Components/Terrain/Objects/TerrainFoliage.h"
#include "Grass/GrassPerformance.h"
#include <chrono>
#include <optional>
#include <map>
#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace Engine::Components
{
class Material;
class Terrain;
class TerrainField;
class TerrainObjectLayer;
class TerrainManager;
class TerrainStampFootprints;
}

namespace Engine::Scene { class Scene; }

// Deterministic tiles sharing species geometry. Only compact placement records
// are prepared on the CPU; all blade vertex transforms run on the GPU.
class GrassField final : public Engine::Core::Script, public Engine::Components::SpatialUpdate,
    public Engine::Components::ObjectLodProvider, public Engine::Components::TerrainFoliageSource
{
public:
    GrassField();

    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Assets")
    std::string shortMesh = "Assets/Mesh/Grass/meadow_short.obj";
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Assets")
    std::string tallMesh = "Assets/Mesh/Grass/field_tall.obj";
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Assets")
    std::string shortMeshLod1 = "Assets/Mesh/Grass/meadow_short_lod1.obj";
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Assets")
    std::string shortMeshLod2 = "Assets/Mesh/Grass/meadow_short_lod2.obj";
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Assets")
    std::string tallMeshLod1 = "Assets/Mesh/Grass/field_tall_lod1.obj";
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Assets")
    std::string tallMeshLod2 = "Assets/Mesh/Grass/field_tall_lod2.obj";
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Viewer")
    std::string viewerObjectName = "Grass Test Capsule";
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Viewer")
    bool useEditorCamera = false;
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Viewer", ClampMin = "2")
    float visibleRadius = 11.f;
    // Multiplier on the grass reach from the owner's project layer.
    float DetailRadiusScale() const;
    // Scale of this field's outer radius. A far ring (innerRadius > 0) keeps
    // its authored reach: it is the cheap layer that carries grass into the
    // distance, and with the detail budget at its floor the scaled ring ended
    // ~50 m out. Its inner edge still follows the detailed field's scale.
    float OuterRadiusScale() const { return innerRadius > 0.f ? 1.f : DetailRadiusScale(); }
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Tiles", ClampMin = "1")
    float tileSize = 4.f;
    // Lower bound of the detail budget's effect on this field's radius
    // (DetailRadiusScale). 0.5 lets a loaded budget halve the reach; 1 keeps
    // the authored radius. Not serialized; set by the scene's driver.
    float minimumRadiusScale = .5f;
    // Each plant picks its detail level by its own distance (see
    // Mesh::perPlacementLod), so large tiles do not thin the cover underfoot.
    // Not serialized; set by the scene's driver.
    bool perPlantDetail = false;
    // Grass and accents fade out at this share of the field's reach; shrubs
    // and bushes use all of it. Not serialized; set by the scene's driver.
    float fineReachFraction = 1.f;
    // GPU blade mode (GrassBlades.h): the fine grass (short and tall patches
    // and the tall fields) is generated on the GPU from this cell's height and
    // grass paint, which the field hands to the scene's GrassBlades; the CPU
    // tiles keep only accents, shrubs and bushes. Not serialized; set by the
    // scene's driver.
    bool gpuBlades = false;
    // Far blades (GPU blades only): past the fine grass's reach fewer, wider
    // blades carry the meadow on to this distance (metres), about a pixel or
    // two wide each. As far as the cells with this field are loaded. Replaces
    // the far tuft ring and the sheets. 0: none. Not scaled by the detail budget.
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | LOD", ClampMin = "0", ClampMax = "4000")
    float farBladeReach = 0.f;
    // How the GPU grass is drawn, nearest first, separated by semicolons, the
    // last for all farther rings: "blades", "clumps" (tufts of eight blades)
    // or "cards" (see-through strips of five). The first is the fine grass,
    // each next one a ring out to farBladeReach.
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | LOD")
    std::string bladeStyles = "blades";
    // GPU blades per square metre near the viewer: of the short sward, and of
    // the tall fields (the patch densities below are the mesh grass's).
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | LOD", ClampMin = "0", ClampMax = "1200")
    float shortBladesPerSquareMeter = 300.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | LOD", ClampMin = "0", ClampMax = "1200")
    float tallBladesPerSquareMeter = 350.f;
    // GPU blades stand at full density to this distance (metres) and thin with
    // its square beyond, at every range: twice the distance is four times the
    // blades from there on.
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | LOD", ClampMin = "1", ClampMax = "30")
    float fullBladeDistance = 7.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Tiles", ClampMin = "0")
    float shortPatchesPerSquareMeter = .5f;
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Tiles", ClampMin = "0")
    float tallPatchesPerSquareMeter = .16f;
    // Tall-grass fields: where a terrain-space noise (period tallFieldSize,
    // over about tallFieldCoverage of the ground) is in, tall patches grow at
    // up to tallFieldDensity per square metre, densest in a field's heart, and
    // the short patches thin to shortUnderTallShare of their density there.
    // Fields have edges, and the short meadow stays between them. 0 density:
    // no fields.
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Tall fields", ClampMin = "0")
    float tallFieldDensity = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Tall fields", ClampMin = "1")
    float tallFieldSize = 24.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Tall fields", ClampMin = "0", ClampMax = "1")
    float tallFieldCoverage = .5f;
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Tall fields", ClampMin = "0", ClampMax = "1")
    float shortUnderTallShare = .3f;
    // Blade heights (GPU blades): metres, shortest and tallest of the sward and
    // of the tall fields.
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Blade height", ClampMin = "0.02")
    float shortBladeMinimum = .15f;
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Blade height", ClampMin = "0.02")
    float shortBladeMaximum = .45f;
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Blade height", ClampMin = "0.02")
    float tallBladeMinimum = .7f;
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Blade height", ClampMin = "0.02")
    float tallBladeMaximum = 1.05f;
    // Rolling Perlin noise on the height, in world space: 0 none, 1 from
    // nearly nothing to double. The period is the size of a rise (metres).
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Blade height", ClampMin = "0", ClampMax = "1")
    float heightNoise = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Blade height", ClampMin = "1")
    float heightNoiseSize = 14.f;
    // Height beside a road (a trail or stitched stamp) as a share of the
    // height streetDistance metres away and beyond: below 1 the city's
    // verges and lots stay low while parks and open country grow out. 1: the
    // same everywhere.
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Blade height", ClampMin = "0.05", ClampMax = "1")
    float streetHeight = 1.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Blade height", ClampMin = "1", ClampMax = "120")
    float streetDistance = 60.f;
    // Wildflowers and weeds scattered through the grass: semicolon-separated
    // LOD0 meshes. "<name>_lod1.obj"/"<name>_lod2.obj" siblings are used when
    // present (tools/generate_meadow_accents.py writes all three).
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Accents")
    std::string accentMeshes;
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Accents", ClampMin = "0")
    float accentPatchesPerSquareMeter = 0.f;
    // Procedural accents grow in drifts: each cell of this size (metres)
    // favours one species and has its own richness.
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Accents", ClampMin = "1")
    float accentDriftSize = 7.f;
    // Low ground-cover shrubs (semicolon-separated LOD0 meshes with optional
    // _lod1/_lod2 siblings, as for accents; tools/generate_meadow_grass.py).
    // Procedural shrubs grow in thickets that close over the ground.
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Shrubs")
    std::string shrubMeshes;
    // Shrubs per square metre at the heart of a thicket.
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Shrubs", ClampMin = "0")
    float shrubPatchesPerSquareMeter = 0.f;
    // Typical distance between thickets (metres): the period of the thicket noise.
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Shrubs", ClampMin = "1")
    float shrubThicketSize = 9.f;
    // Roughly the share of the ground that thickets cover (0..1).
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Shrubs", ClampMin = "0", ClampMax = "1")
    float shrubCoverage = .3f;
    // Larger, solid bushes (about 1-2 m; semicolon-separated LOD0 meshes with
    // optional _lod1/_lod2 siblings; tools/generate_meadow_grass.py). They
    // grow in loose clusters with a few scattered singles, and grass thins
    // beneath them.
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Bushes")
    std::string bushMeshes;
    // Bushes per square metre at the heart of a cluster.
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Bushes", ClampMin = "0")
    float bushesPerSquareMeter = 0.f;
    // Typical distance between bush clusters (metres).
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Bushes", ClampMin = "1")
    float bushClusterSize = 16.f;
    // Roughly the share of the ground inside bush clusters (0..1).
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Bushes", ClampMin = "0", ClampMax = "1")
    float bushCoverage = .25f;
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Tiles")
    int seed = 18731;
    // Retained for scene compatibility; placement publication is capped at one
    // tile per refresh and shares the scene's preparation/upload budget.
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Tiles", ClampMin = "1", ClampMax = "16")
    int maxTileBuildsPerUpdate = 4;
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Tiles", ClampMin = "0.1", ClampMax = "16")
    float tileWorkBudgetMs = 2.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Lighting")
    bool castShadows = false;
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Lighting")
    std::string shaderPath = "Assets/Shaders/GrassFootBend.hlsl";
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Assets")
    std::string materialPath;
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Lighting", ClampMin = "0", ClampMax = "1")
    float windStrength = 1.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | LOD", ClampMin = "0")
    float fadeDuration = .35f;
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | LOD")
    bool gpuLodSelection = true;
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Tiles")
    bool allowProceduralGeneration = false;
    // Procedural patches grow only where these terrain paint layers (bit per
    // layer index) together hold at least half the weight. 0 grows anywhere.
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Tiles")
    int proceduralLayerMask = 0;
    // Foliage layer (TerrainFoliage.h) whose painted density this field
    // grows by: empty reads its own object layer's (a far ring names the
    // meadow's, so painting the meadow paints both).
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Tiles")
    std::string foliageLayer;
    // Grow on the ground under merged mesh stamps (roads, slabs, plazas;
    // TerrainStampFootprints) too: overgrowth on purpose. Off, the field keeps
    // off them (their band, the terrain ramping up to the stamp, still grows).
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Tiles")
    bool growOnStamps = false;
    // TerrainFoliageSource: the density before painting (the paint layers
    // of proceduralLayerMask, on open ground facing up) and the layer read.
    float FoliageBaseline(const Engine::Components::Terrain& cell, const glm::vec3& local,
        const glm::vec3& normal) const override;
    std::string FoliageLayerName() const override;
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Tiles")
    bool retainDormantTiles = false;
    // Legacy tile fade width (metres), used only when distanceFadeFraction is 0.
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | LOD", ClampMin = "0")
    float distanceFadeWidth = 2.f;
    // Share of the grass radius over which each plant shrinks into the ground
    // at the range edge (per placement, on the GPU). 0 falls back to fading
    // whole tiles over distanceFadeWidth.
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | LOD", ClampMin = "0", ClampMax = "0.9")
    float distanceFadeFraction = .3f;
    // Share of plants still drawn where the range fade begins: from a fifth
    // of the radius the share falls to this, and the survivors widen so the
    // cover looks as dense. Fewer plants at range lets LODs keep more detail
    // and the radius reach further. 1 disables thinning.
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | LOD", ClampMin = "0.1", ClampMax = "1")
    float distanceThinning = .45f;
    // Far ring: when > 0 this field only grows beyond this distance (metres),
    // fading in over innerFadeWidth where a detailed field fades out. Used
    // for a cheap distant layer (large tiles, simple tufts) that carries the
    // grass out past the detailed range. Its plants do not thin with
    // distance, and it leaves the ground tint to the detailed field.
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | LOD", ClampMin = "0")
    float innerRadius = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | LOD", ClampMin = "0.5")
    float innerFadeWidth = 10.f;
    // Sheets: above 0 the field grows no plants but this many see-through
    // sheets that follow the ground, each showing the grass that reaches its
    // height (materialPath's texture: grass seen from above, alpha its height;
    // tools/generate_grass_sheet.py). For distances where the gaps between
    // sheets are under a pixel or two (set innerRadius). Heights follow the
    // tall fields and the blade heights above, as the GPU blades' do.
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Sheets", ClampMin = "0", ClampMax = "12")
    int sheetLayers = 0;
    // Metres the texture covers before it repeats.
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Sheets", ClampMin = "0.5")
    float sheetTextureSize = 16.f;
    // Metres the texture is bent by, so its repeats do not line up.
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Sheets", ClampMin = "0", ClampMax = "8")
    float sheetWarp = 3.f;
    // Grid the sheets follow the ground on (metres).
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Sheets", ClampMin = "0.5", ClampMax = "32")
    float sheetSpacing = 4.f;
    // Brightness at the roots as a share of the tips': light lost in the grass.
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Sheets", ClampMin = "0", ClampMax = "1")
    float sheetRootShade = .5f;
    // How strongly the terrain under and beyond procedural grass takes the
    // grass colour (darker roots between plants, the blade colour past the
    // grass range). 0 leaves the terrain layer untouched.
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Ground", ClampMin = "0", ClampMax = "1")
    float groundTintStrength = .5f;
    // Root colour between plants as a share of the mean grass colour.
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Ground", ClampMin = "0", ClampMax = "1")
    float groundRootShade = .55f;
    // Brightness of the ground past the grass, per colour channel, as a share of
    // the blades' mean colour: a field shades itself, so it looks darker than
    // its blades. Match it to what stands there last (the sheets, else the blades).
    PROPERTY(Inspector, EditAnywhere, Category = "Grass | Ground")
    glm::vec3 groundColorScale{.45f, .45f, .45f};

    std::map<std::string, Engine::Components::ObjectLodProfileData>
        GetObjectLodProfiles() const override;
    void Start() override;
    void Update() override;
    bool RequiresUpdate() const override { return false; }
    // Ground cover lives in the project's grass detail budget.
    const char* PreferredDetailLayer() const override { return "Grass"; }
    uint64_t SpatialRegionRevision() const override;
    Engine::Components::SpatialUpdateRegion DescribeSpatialRegion() override;
    bool TickSpatialRegion(bool editor) override { return editor ? RefreshEditorPreview():Refresh(); }
    void LeaveSpatialRegion() override;
    void OnDestroy() override;
    bool RefreshEditorPreview();
    const Engine::Grass::GrassPerformance& GetLastPerformance() const
    { return m_performance; }
    // Tests and tools: the procedural placements of one tile (cell space),
    // as a build makes them, without loading meshes.
    std::vector<Engine::Components::TerrainObjectLayer::Placement> GenerateTileForTesting(int x, int z);

private:
    using Tile = std::pair<int, int>;
    using Source = std::vector<Engine::Components::Mesh::Vertex>;
    // Species 0 is shortMesh, 1 tallMesh, then each accent, then each shrub
    // (m_accentSpecies and m_shrubSpecies count the loaded ones). Every species owns
    // one vertex range of the shared per-LOD source mesh and one instance range
    // per tile. Unknown authored assets render as species 0.
    std::vector<std::string> m_speciesAssets;
    std::map<std::string, size_t> m_speciesIndex;
    // [species][lod]
    std::vector<std::vector<std::shared_ptr<const Source>>> m_speciesVertices;
    std::vector<std::shared_ptr<Engine::Components::Mesh>> m_sourceMeshes;
    Engine::Graphics::IGraphicsBufferFactory* m_loadedFactory = nullptr;
    glm::vec3 m_sourceMinimum{0}, m_sourceMaximum{0};
    using Placement = Engine::Components::TerrainObjectLayer::Placement;
    using Clock = std::chrono::steady_clock;
    struct TileState;
    // The sheets over one tile (sheetLayers), relative to its tile object.
    std::unique_ptr<Engine::Components::Mesh> BuildSheets(Tile tile, float originHeight) const;
    struct TileState
    {
        Engine::Core::Object* object = nullptr;
        Engine::Components::Mesh* mesh = nullptr;
        Engine::Components::Material* material = nullptr; // the tile object's own
        uint64_t desiredRefresh = 0; // m_refreshSerial of the last Refresh that wanted it
        int desiredLod = 0;
        bool castsShadows = false;
        float distanceSquared = 0;
        float visibility = 0;
        float appearance = 0;
        // Ground height at the tile centre (terrain-local). The tile object
        // sits there and its placements are stored relative to it, so the
        // tile origin that LOD selection and fades measure from is on the
        // ground among its plants, not at height 0 (tens to hundreds of
        // metres away on high terrain, which put every plant in LOD2).
        float originHeight = 0;
    };
    struct BuildJob
    {
        BuildJob() {}   // or GCC and Clang find std::optional<BuildJob> cannot make one
        Tile tile;
        int lod = 0;
        uint64_t signature = 0;
        std::vector<Placement> placements;
        size_t placement = 0;
        Engine::Components::MeshInstanceLayerData instanceLayer;
        std::vector<uint32_t> speciesCounts;
        uint32_t totalCount=0;
        bool prepared=false;
        glm::vec3 minimum{0}, maximum{0};
    };
    std::map<Tile, TileState> m_tiles;
    // Retired tile objects, emptied and disabled, for the next tile that
    // comes into range. Walking retires and creates a few tiles nearly every
    // frame; adding and removing scene objects for them changed the scene
    // structure on ~85 % of walking frames, and every such frame costs the
    // renderer its prepared transforms and lookup tables (several ms).
    std::vector<TileState> m_freeTiles;
    const Engine::Components::TerrainObjectLayer::PreparedTiles* m_placementTiles=nullptr;
    std::optional<BuildJob> m_build;
    const Engine::Components::TerrainObjectLayer* m_indexedLayer = nullptr;
    uint64_t m_placementRevision = 0;
    const Placement* m_placementData = nullptr;
    size_t m_placementCount = 0;
    float m_indexedTileSize = 0;
    uint64_t m_placementSignature = 0;
    Engine::Grass::GrassPerformance m_performance;
    bool m_loaded = false;
    std::string m_loadedMaterialPath, m_resolvedMaterialPath;
    Clock::time_point m_lastRefresh{};
    bool m_authoredPreviewHidden = false;
    uint64_t m_lastGenerationSignature = 0;
    uint64_t m_refreshSerial = 0;
    bool m_hasGenerationSignature = false;
    // [species][lod]
    std::vector<std::vector<std::string>> m_loadedSpeciesPaths;
    size_t m_accentSpecies = 0, m_shrubSpecies = 0, m_bushSpecies = 0;
    // Accent and shrub LOD chains, re-resolved only when their lists change.
    struct LodChains
    {
        std::string source;
        bool resolved = false;
        std::vector<std::vector<std::string>> chains;
    };
    mutable LodChains m_accentLods, m_shrubLods, m_bushLods;
    const std::vector<std::vector<std::string>>& ResolveLodChains(
        const std::string& list, LodChains& cache) const;
    const std::vector<std::vector<std::string>>& AccentLods() const
    { return ResolveLodChains(accentMeshes, m_accentLods); }
    const std::vector<std::vector<std::string>>& ShrubLods() const
    { return ResolveLodChains(shrubMeshes, m_shrubLods); }
    const std::vector<std::vector<std::string>>& BushLods() const
    { return ResolveLodChains(bushMeshes, m_bushLods); }
    // 0 outside thickets, 1 at their heart (terrain-local metres).
    float ShrubThicket(float x, float z) const;
    // The same thicket noise for bush clusters.
    float BushCluster(float x, float z) const;
    float TallField(float x, float z) const;
    float ThicketNoise(float x, float z, float size, float coverage, uint32_t salt) const;
    size_t SpeciesOf(const std::string& asset) const;
    Engine::Core::Object* m_cachedViewer = nullptr;
    Engine::Components::Terrain* m_cachedTerrain = nullptr;
    // DescribeSpatialRegion's height range of m_cachedTerrain, and what it
    // was taken from (the terrain, its heights and configuration revision).
    const void* m_heightRangeTerrain = nullptr;
    const float* m_heightRangeData = nullptr;
    size_t m_heightRangeCount = 0;
    uint64_t m_heightRangeRevision = 0;
    float m_heightRangeLow = 0.f, m_heightRangeHigh = 0.f;
    // The terrain field where volume edits reach this cell (null: the cell
    // is its heights), its cell origin, and the field revision it is from.
    std::shared_ptr<const Engine::Components::TerrainField> m_field;
    float m_fieldOriginX = 0.f, m_fieldOriginZ = 0.f;
    uint64_t m_fieldRevision = 0;
    const void* m_fieldTerrain = nullptr;
    void RefreshField();
    Engine::Components::TerrainObjectLayer* m_cachedLayer = nullptr;
    Engine::Scene::Scene* m_cachedScene = nullptr;
    std::string m_cachedViewerName;
    // ResolveCachedReferences: the terrain's manager (with the pointers) and
    // the streaming viewer it gave this frame (found once a frame).
    Engine::Components::TerrainManager* m_cachedManager = nullptr;
    uint64_t m_cachedViewerFrame = UINT64_MAX;
    // SpatialRegionRevision: the path strings' hash, again only when they change.
    mutable std::string m_regionViewer, m_regionShader, m_regionMaterial;
    mutable uint64_t m_regionStringsHash = 0;
    mutable bool m_regionStringsValid = false;
    uint64_t m_cachedStructureRevision = 0;

    // Ground tint (Terrain::GroundCover): mean grass colour per mesh pair.
    std::string m_coverColorSource;
    std::string m_coverShortMesh, m_coverTallMesh;   // the pair m_coverColorSource was measured for
    glm::vec3 m_coverColor{0.f};
    float GrassRadius() const;
    void PublishGroundCover();

    std::vector<float> m_lodDistances;
    bool m_useGpuLodSelection = false;
    bool LoadSources();
    bool ResolveSources();
    // What the last successful LoadSources saw; unchanged means nothing to do.
    const void* m_sourcesFactory = nullptr;
    const void* m_sourcesLayer = nullptr;
    uint64_t m_sourcesRevision = 0, m_sourcesLayerRevision = 0;
    bool m_sourcesReady = false;
    bool Refresh();
    // Blade mode: hand this cell's grids to the scene's GrassBlades.
    void SyncGpuBlades();
    // Blade height share at the cell's height samples (streetHeight).
    std::vector<float> StreetHeights(const glm::vec3& corner, const std::vector<float>& heights) const;
    void ReleaseGpuBlades();
    const void* m_bladeTerrain = nullptr;
    uint64_t m_bladeTerrainRevision = 0;
    // The terrain manager's trail network signature (0 without trails):
    // tiles and blades keep off the trails and rebuild when it changes.
    uint64_t TrailSignature() const;
    // The stitched stamps around this cell (TerrainManager::GetStampFootprints;
    // null without a manager) and their signature (0: none): tiles and blades
    // keep off them and rebuild when they change.
    std::shared_ptr<const Engine::Components::TerrainStampFootprints> StampFootprints() const;
    uint64_t StampSignature() const;
    // This cell's painted foliage revision (TerrainManager::GetFoliageRevision).
    uint64_t FoliageRevision() const;
    bool ResolveCachedReferences();
    bool EnsureAuthoredPreviewHidden();
    void ClearTiles();
    void SuspendTiles();
    void RefreshPlacementIndex();
    void BeginBuild(Tile tile, int lod, uint64_t signature);
    // A tile's procedural placements: candidates per world column (so the
    // same plants grow for any tile size), on every surface the terrain
    // field has there (open ground, faces, ceilings), kept where the foliage
    // density allows.
    void GenerateTile(Tile tile, std::vector<Placement>& out);
    bool AdvanceBuild(Clock::time_point deadline);
    bool ActivateTileLod(TileState& tile, int lod);
    uint64_t ComputeGenerationSignature() const;

    float SampleHeight(float localX, float localZ, glm::vec3* normal = nullptr) const;
};
