#pragma once
#include <future>

#include "Core/Components/Buildings/BuildingAssembler.h"
#include "Core/Components/Component.h"
#include "Core/Components/Mesh/InstancedPartDraws.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace Engine::Scene { class Scene; }

namespace Engine::Components
{
// A building assembled from a facade kit (.md/buildings_notes.md "Putting a
// building together" 4): kit, rectangle, floors, seed, the option per role and
// per-bay overrides are its settings, saved with the scene; the modules are
// laid out live (AssembleBuilding) and drawn instanced, not an object per
// module. The building's frame is its object's: x along the front from its
// left end, y up, +z out of the front, the building back to z = -depth.
//
// Drawing: each distinct module mesh (per distance level, and its glass part)
// is one instanced draw of every placement of it in this building. In a
// running scene the draws are shared prefab parts (SharedPrefabParts), so all
// assembled buildings using a module draw it together; in the editor each
// building keeps its own runtime objects under it (picking, live edits).
class BuildingAssembly final : public Engine::Core::Component
{
public:
    BuildingAssembly();

    std::string kitAsset = "Assets/Buildings/Kits/BrickTenement/kit.json";
    float width = 7.6f;
    float depth = 22.f;
    int floors = 5;
    uint32_t seed = 0;
    std::string groundRole;
    int podiumFloors = 0;
    float setback = 0.f;
    std::string extra;
    int entranceColumn = -1;   // -1: the kit's rule
    int sideWindows = 0;       // windowed sides: 1 left, 2 right (a corner lot)
    int backDoors = 1;         // service doors on alley, rear and side walls (BuildingAssemblySpec::backDoors)
    int ruin = 0;              // BuildingRuin: 0 intact, 1 damaged, 2 partly collapsed, 3 collapsed
    // How far below the ground floor its concrete base course reaches (m; the kit's "plinth"):
    // a building raised onto sloping ground stands on it where the ground falls away (set by
    // tools/apocalypse_ground_rule.py). 0: the kit's depth.
    float foundation = 0.f;
    // Lay the kit's concrete base course (kit.json "plinth") under the outside walls, down to
    // the foundation. Off: the walls stand on the ground floor's line, seated in the ground by
    // the ground stamp (groundFollow, groundDepth), with no base course or basement storeys.
    bool baseCourse = true;
    // How far below the ground floor the street in front of the entrance lies (m): the entrance
    // gets concrete steps down to it (set by tools/apocalypse_ground_rule.py). 0: none.
    float entranceDrop = 0.f;
    // Clear ground in front of its street walls, out to the roadbed (m; 0: not limited): where
    // the kit's stoop or areaway railing would stand in the road, the ground bays are laid flush
    // and the entrance steps turn along the facade (BuildingAssemblySpec::frontRoom).
    float frontRoom = 0.f;
    // The ground meeting the building (TerrainManager near stitch cuts, source Buildings): the
    // volume terrain is cut exactly along its ground-floor outline and laid as a level pad
    // `groundDrop` below the ground floor (-1: entranceDrop, so the entrance steps land on it),
    // ramping to the terrain round it over `groundBand` metres. Drawn and collided alike. With
    // groundFill off the pad is left open under the building (a basement brings its own floor).
    bool stampGround = false;
    float groundBand = 2.5f;
    float groundDrop = -1.f;
    bool groundFill = true;
    // Seated in the ground: the outline is cut into the terrain at the terrain's own height
    // (never under the ground floor) instead of a level pad ramping out over groundBand, so
    // the ground meets the walls as it lies (a building sunk into a slope).
    bool groundFollow = false;
    // How far under the ground floor the ground is dug out inside the outline (m): walls down
    // from the outline and a floor in the terrain's collision (the basement's depth, or a
    // little to seat the building). 0: the fill at the pad.
    float groundDepth = 0.f;
    // The ground against its outside walls (BuildingAssemblySpec::groundLine: points along the
    // ground-floor outline, x and z in its frame, y the ground over the ground floor; set by
    // tools/apocalypse_ground_rule.py from the terrain): a masonry bay the ground covers by
    // groundBlind or more over its floor is laid as plain wall instead of its window or door.
    std::vector<glm::vec3> groundLine;
    float groundBlind = .8f;
    // Share of a ruined (damaged or partly collapsed) masonry building's upper bays broken out,
    // in clusters; -1: by its ruin.
    float ruinOpenings = -1.f;
    // How ransacked its furnished floors are, 0..1 (BuildingAssemblySpec::disarray).
    float disarray = 0.f;
    // Sections broken out of it (BuildingAssemblySpec::Breach): walls, floors and rooms gone.
    std::vector<BuildingAssemblySpec::Breach> breaches;
    // Option per role (-1 or missing: by seed).
    std::map<std::string, int> choices;
    std::vector<BuildingAssemblySpec::BayOverride> overrides;
    std::vector<BuildingAssemblySpec::BayOverlay> bayOverlays;
    // An outline building's tiers (BuildingTier; building frame). Empty: the
    // rectangle (width, depth).
    std::vector<BuildingTier> tiers;
    // A rectangle building as its outline from now on (the building tool's outline mode):
    // tiers from the rectangle (BuildingRectangleTiers: the podium's set-back block a second
    // tier, its bays' overrides and overlays moved with it), podium, setback and side windows
    // cleared (the tiers and edge kinds hold them). False when it already has tiers.
    bool MakeOutline();
    // Rebuilds after the tiers (or floors) changed in place.
    void OutlineChanged() { Rebuild(); }
    // What is built inside (BuildingInterior: -1 the facade kit's default (kit.json
    // "interior": Modular for every kit, so every building has an interior without setup),
    // 0 the shell, 1 floors, 2 floors and a stair core, 3 those furnished from floor kits).
    // A hero building sets its own. With an interior the glass is clear and, in a running
    // scene, the building gets colliders (shell, floors, stairs, partitions, furniture) when
    // `colliders` is on.
    int interior = InteriorKit;
    // Modular: the floor kits of the ground floor and of the floors above (floorkit.json
    // paths; "": the facade kit's for its land use).
    std::string groundFloorKit, floorKit;
    // The Modular interior edited by hand (the building tool's interior mode, I): rooms' types,
    // laid pieces removed, replaced, moved or turned, and props added (BuildingAssemblySpec).
    std::vector<BuildingAssemblySpec::RoomType> roomTypes;
    std::vector<BuildingAssemblySpec::PieceEdit> pieceEdits;
    std::vector<BuildingAssemblySpec::AddedProp> addedProps;
    bool HasInteriorEdits() const { return !roomTypes.empty() || !pieceEdits.empty() || !addedProps.empty(); }
    // A room's type by hand ("": the kit's draw again; "-": empty). Its pieces' edits go: the
    // room is laid anew.
    void SetRoomType(int floor, int room, const std::string& type);
    // The edit of a laid piece (made when missing), and dropping it.
    BuildingAssemblySpec::PieceEdit& EditPiece(int floor, int room, int piece);
    bool ClearPieceEdit(int floor, int room, int piece);
    // Rebuilds after the interior lists changed in place.
    void InteriorChanged() { Rebuild(); }
    // The interior's structure (floors, partitions, stairs, doors) is always built. In a running
    // scene its furnishings (furniture, debris) are only while someone could look in: within
    // `interiorDistance` (m) of the camera and in its view (or within InteriorNearDistance, so
    // turning round finds them there). Zoom never moves that distance (fair visibility: what
    // hides a player inside is the same zoomed in or not). 0: always furnished.
    // The distance is measured to each floor (its storey's height band over the footprint),
    // so a tall tower furnishes only the floors within reach (FloorsWithin).
    float interiorDistance = 1000.f;
    // Its colliders (and interior door objects) only within this distance of the camera (m;
    // 0: always with the interior), measured to each floor like the interior distance.
    float colliderDistance = 60.f;
    // ...and only on the floors within this height of the camera (m, above and below; 0: the
    // collider distance): a player reaches the floors round the one they stand on.
    float colliderHeight = 12.f;
    // Floors in one placement block of the interior's draws (each block is tested as a whole
    // before its pieces; a tower's build makes a part per block, mesh and level).
    int floorsPerBlock = 4;
    // Running: the building draws every door leaf (the kit's and the interior's) with its modules,
    // at its state, near or far. Within this distance of the camera (m) the kit's doors are also
    // objects of their own (collider, Door state for a door script), which do not draw
    // (Mesh::SetDrawnByOther); interior leaves are, with the colliders (colliderDistance).
    // 0: objects whenever the building exists (each one a prefab instance: in a city that was
    // most of a cell's load). The editor shows them all as objects, drawn by themselves.
    float doorDistance = 60.f;
    // Doors' state (kit doors and the interior's): each door's own (doorStates, by its key:
    // BuildingInteriorDoorKey / BuildingKitDoorKey) or, without one, picked by seed: this share of
    // them stands open (a ruined building's more), by a random amount from half to fully open.
    float doorOpenShare = .3f;
    float ruinDoorOpenShare = .6f;   // the share open in a damaged or partly collapsed building
    struct DoorState { std::string door; float open = 0.f; };
    std::vector<DoorState> doorStates;
    // A door's state by hand (0 closed .. 1 open; < 0 drops it: the seed's again).
    void SetDoorState(const std::string& door, float open);
    // A door's state: its own, else the seed's.
    float DoorOpen(const std::string& door) const;
    bool colliders = true;
    // A solid inside the shell drawn into the shadow maps only
    // (BuildingShadowProxyTriangles), so sun does not cross the hollow building.
    bool shadowProxy = true;
    // The building's outline box (a little outside the walls) as a camera occluder by its far
    // side: it hides what stands behind the building, never its own rooms (seen through windows).
    bool occluder = true;

    BuildingAssemblySpec Spec() const;
    // The interior as built: `interior`, or the kit's default when it is InteriorKit.
    int BuiltInterior() const;
    // Running: the floors furnished now and those with colliders and door objects (first,
    // last; first > last: none). Everything in the editor or with the distance 0.
    glm::ivec2 FurnishedFloors() const { return m_furnishedFloors; }
    glm::ivec2 ColliderFloors() const { return m_colliderFloors; }
    // The floors whose storeys come within `reach` of a point in the building's frame
    // (sideways to the footprint's circle, up and down to the storey's height band), first
    // and last (first > last: none); every floor when reach is 0 or reaches them all.
    // height > 0: the floors within that height of the point (at most reach).
    glm::ivec2 FloorsWithin(const glm::vec3& point, float reach, float height = 0.f);
    // Whether its furnishings are built now: always in the editor; running, while open.
    bool FurnishingsBuilt() const;
    bool InteriorOpen() const { return m_interiorOpen; }
    // Built (or failed: it will not try again until something changes), its draws in place.
    bool IsBuilt() const { return m_built != 0; }
    bool CollidersOpen() const { return m_collidersOpen; }
    // Drawn by its far mesh (BuildingFarMeshes): no parts, interior, doors or colliders of its own
    // until set back, when it builds them again.
    void SetFarDrawn(bool isFar);
    bool FarDrawn() const { return m_farDrawn; }
    // Its own parts are built and drawn (not far, built).
    bool ShowsParts() const { return !m_farDrawn && m_built != 0 && m_built != FarBuilt; }

    // Each frame before drawing (SceneFramePreparation): opens the interiors the game camera
    // could look into and closes the rest (built and dropped within a few per frame, the
    // nearest first). Editor scenes keep every interior.
    static void UpdateInteriors(Engine::Scene::Scene& scene);
    // The ground pads (stampGround) of buildings that changed, moved, came or went, published
    // to their TerrainManager per cell. Each frame, editor included.
    static void UpdateGroundStamps(Engine::Scene::Scene& scene);
    // A building's collision, as its colliders are made (any thread): pieces are module mesh
    // paths placed by matrix (an empty path: a furnishing's unit footprint box). The triangles
    // of every piece, indexed; and the physics shape (RigidBody::PrepareBoxesAndTriangles):
    // pieces that are closed boxes as boxes, the rest as triangles.
    using CollisionPiece = std::pair<std::string, glm::mat4>;
    static void GatherCollisionTriangles(const std::vector<CollisionPiece>& pieces,
        std::vector<glm::vec3>& points, std::vector<uint32_t>& indices);
    static std::shared_ptr<void> PrepareCollisionShape(const std::vector<CollisionPiece>& pieces,
        const glm::vec3& scale, size_t& boxes, size_t& shapeTriangles);
    static constexpr float InteriorNearDistance = 40.f;   // m: open whatever the view
    static constexpr double InteriorCloseDelay = 3.0;     // s out of view before closing
    static constexpr int InteriorChangesPerFrame = 3;
    static constexpr int DoorChangesPerFrame = 4;      // buildings whose doors come or go a frame
    // Floors built past the ones within reach, above and below, so a camera climbing the
    // stairs rebuilds every few floors, not at each (and twice this before it shrinks).
    static constexpr int FloorWindowMargin = 2;
    static glm::ivec2 AllFloors() { return {-(1 << 20), 1 << 20}; }
    std::shared_ptr<const BuildingKitDefinition> Kit() const;
    // The module placements (building frame), empty when the kit cannot be read.
    std::vector<BuildingModulePlacement> Assemble() const;
    // What the building draws, as parts: a mesh on a material at one distance level (or every
    // one) at each transform (building frame). Shell parts first, then the streamed ones
    // (`stream`: furnishings, drawn door leaves). shell: include the shell; furnished: the
    // furniture and debris; leafObjects: interior door leaves are objects (not drawn here);
    // kitDoorObjects: the kit's doors are objects (not drawn here). Parts drawing the same
    // placements share their transforms.
    struct DrawPart
    {
        std::string mesh, material;
        int band = -1;        // -1: every distance; else the level of a `bands`-level chain
        int bands = 1;
        glm::vec2 distances{0.f};   // where band 0 ends and band 1 ends (m)
        std::shared_ptr<const std::vector<glm::mat4>> transforms;
        bool castShadows = true;
        bool stream = false;
        bool door = false;    // a door leaf: drawn with the door draws (a state change redraws only them)
    };
    std::vector<DrawPart> DrawParts(const BuildingKitDefinition& kit,
        const std::vector<BuildingModulePlacement>& placements, bool shell, bool furnished,
        bool leafObjects, bool kitDoorObjects, const std::vector<DrawPart>* listedShell = nullptr) const;
    // The shell's parts (the placed modules, not the furnishings or door leaves), from the kit
    // and placements alone: made on the placements' job, beside them (a tower's ~1,200 parts
    // from ~50,000 placements were 5-16 ms of the scene thread when it came near, 2026-12-08).
    // clearGlass: with an interior (the glass shows the real floors). groundKit, upperKit: the
    // Modular interior's floor kits (null: none), whose surfaces the storeys' structure draws on
    // (BuildingFloorKitDefinition::Surfaces: floors, partitions, linings, door frames and the
    // core on their materials; ceilings and the bay modules' insides as faces over them).
    static std::vector<DrawPart> ShellParts(const BuildingKitDefinition& kit,
        const std::vector<BuildingModulePlacement>& placements, bool clearGlass, int floorsPerBlock,
        const BuildingFloorKitDefinition* groundKit = nullptr, const BuildingFloorKitDefinition* upperKit = nullptr);
    uint64_t ShellPartsKey(uint64_t placementsKey) const;
    // A bay's override (adds or replaces it); an empty module removes the bay.
    void SetBayOverride(int face, int column, int floor, const std::string& module);
    bool ClearBayOverride(int face, int column, int floor);
    // Lays an overlay choice of the kit over a bay, or takes it off.
    bool SetBayOverlay(int face, int column, int floor, const std::string& name, bool on);
    bool HasBayOverlay(int face, int column, int floor, const std::string& name) const;
    // The front's entrance bay (-1: the kit's rule).
    void SetEntranceColumn(int column);

    struct Statistics { size_t placements = 0, parts = 0, objects = 0, colliderTriangles = 0, colliderBoxes = 0, doors = 0; bool shared = false; };
    const Statistics& GetStatistics() const { return m_statistics; }
    const std::string& GetError() const { return m_error; }

    void OnAfterDeserialize(IGraphicsProvider* provider) override;
    void PrepareGraphicsResources(IGraphicsProvider* provider) override;
    void Enabled() override;
    void Disabled() override;
    void OnDestroy() override;
    JsonValue Serialize() const override;
    void Deserialize(const JsonValue& value) override;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;
    bool RequiresUpdate() const override { return false; }

private:
    // The shell's signature: everything but what streams with the camera.
    uint64_t Signature(IGraphicsProvider* provider, bool shared) const;
    // What streams with the camera (furnishings, door objects or drawn leaves, colliders): a
    // change rebuilds only that, so the shell's shared parts stay attached (a whole rebuild
    // re-lists every shared part the building uses, across all buildings).
    uint64_t StreamSignature() const;
    // The part of it the streamed draws depend on (the furnishings): a stream change that
    // leaves it alone (colliders, door objects) only spawns and removes objects.
    uint64_t FurnishSignature() const;
    void Rebuild();
    void RebuildStream();
    bool UpdateBounds();
    void Clear();
    void ClearStream();
    // shell: the whole building; else only the streamed draws, doors and colliders.
    void Build(IGraphicsProvider* provider, bool shared, bool shell = true);
    // Only the streamed objects (door objects, colliders), the draws kept: playing, a change
    // of the collider floors or the door distance redrew every furnishing (~1,000 parts, 5-15 ms
    // a tower on the Midtown walk, 2026-12-08).
    void BuildStreamObjects(IGraphicsProvider* provider);
    // The placements a build uses: all, or without the furnishings off the furnished floors
    // (into storage).
    const std::vector<BuildingModulePlacement>& BuiltPlacements(std::vector<BuildingModulePlacement>& storage);
    void UpdateColliders(const BuildingKitDefinition& kit, const std::vector<BuildingModulePlacement>& placements);

    void BuildShadowProxy(IGraphicsProvider* provider, const BuildingKitDefinition& kit);
    void BuildDoors(IGraphicsProvider* provider, const BuildingKitDefinition& kit,
        const std::vector<BuildingModulePlacement>& placements, const BuildingFloorKitDefinition* groundKit,
        const BuildingFloorKitDefinition* upperKit);
    void BuildColliders(const BuildingKitDefinition& kit, const std::vector<BuildingModulePlacement>& placements);

    InstancedPartDraws m_draws;        // the shell: modules, structure, glass
    InstancedPartDraws m_streamDraws;  // furnishings (StreamSignature)
    InstancedPartDraws m_doorDraws;    // drawn door leaves at their state (DoorSignature)
    uint64_t m_doorsBuilt = 0;
    // A running build left out parts whose meshes were still loading
    // (InstancedPartDraws::MeshesPending); UpdateInteriors builds again when
    // they have arrived.
    bool m_meshesPending = false;
    void UpdateMeshesPending();
    void BuildArrivedMeshes();
    // The door leaves' states: a change redraws only the door draws (objects and furnishings stay).
    uint64_t DoorSignature() const;
    // Running: the building draws the door leaves; in the editor the door objects draw themselves.
    bool LeavesDrawn() const;
    void BuildDoorLeaves(IGraphicsProvider* provider, bool shared);
    uint64_t m_collision = 0;   // the runtime collision object (0: none)
    // Running, colliders are made on a job (BuildColliders) and added when it is done.
    struct ColliderBuild
    {
        std::vector<glm::vec3> points;
        std::vector<uint32_t> indices;
        std::shared_ptr<void> shape;   // RigidBody::PrepareBoxesAndTriangles
        std::shared_ptr<void> mesh;    // the collider mesh's vertices, validated (BuildingAssembly.cpp)
        glm::vec3 scale{1.f};
        size_t boxes = 0, shapeTriangles = 0;   // of the shape: box pieces, triangles of the rest
    };
    std::future<ColliderBuild> m_colliderJob;
    uint64_t m_colliderGeneration = 0, m_colliderJobGeneration = 0;
    uint64_t m_colliderKey = 0;   // placements, furnishings and scale of the colliders there or coming
    void RemoveColliders();
    void CollectColliders();
    void AddColliderObject(ColliderBuild&& build);
    uint64_t m_shadowProxy = 0; // the runtime shadow proxy object (0: none)
    std::vector<uint64_t> m_doors;  // the runtime door objects (kit doors)
    // Where the kit's doors go (building frame), made with the modules; their objects are made
    // near the camera (doorDistance) or always in the editor.
    struct DoorSpot
    {
        std::string prefab, key;
        glm::vec3 position{0.f}, rotation{0.f}, scale{1.f};   // closed
        float swing = 0.f, lift = 0.f, open = 0.f;
        // A kit door's drawn parts (the kit's; valid while Build holds the kit), else null.
        const std::vector<BuildingKitDefinition::DoorPart>* parts = nullptr;
    };
    std::vector<DoorSpot> m_doorSpots;
    bool m_doorsOpen = false;
    // Interior door leaves are objects (m_doorSpots) only near the camera (with the colliders) or
    // in the editor; otherwise drawn with the building, instanced, at their state.
    bool InteriorDoorObjects() const;
    // The kit's doors are objects (in the editor, with no doorDistance, or near the camera);
    // otherwise Build draws them with the modules.
    bool KitDoorObjects() const;
    // The placed modules' kit doors (closed pose, opening, state), in placement order.
    std::vector<DoorSpot> KitDoorSpots(const BuildingKitDefinition& kit,
        const std::vector<BuildingModulePlacement>& placements) const;
    // m_doorSpots from m_doorSpawnNext on. Playing, within the scene's door
    // spawn budget (SceneSettings::doorSpawnBudgetMs) shared by every
    // building this frame; UpdateInteriors carries on with the rest next frame
    // (a building with hundreds of interior doors took 30-80 ms at once).
    void SpawnDoors(IGraphicsProvider* provider);
    size_t m_doorSpawnNext = 0;
    uint64_t m_doorSpotsKey = 0;   // the spots m_doors were spawned for (BuildDoors; 0: none)
    void ClearDoors();
    // Every module placement (furnishings included) of the last build, kept for the
    // builds that follow until a setting or kit changes (PlacementsKey): a streamed
    // rebuild (interior distance, door leaves, arrived meshes) does not assemble the
    // building again (1-2 ms each in the city, 2026-12-06). Released by Clear.
    const std::vector<BuildingModulePlacement>& AllPlacements();
    uint64_t PlacementsKey() const;
    std::vector<BuildingModulePlacement> m_placements;
    uint64_t m_placementsKey = 0;
    // Running, placements to make (a building coming near) are assembled on a job;
    // PrepareGraphicsResources builds once they arrived (CollectAssembly, from
    // UpdateInteriors), the far mesh drawing the building meanwhile (ShowsParts).
    // ENGINE_BUILDING_ASYNC_ASSEMBLY=0: assembled in place (A/B).
    bool PlacementsReady();
    void CollectAssembly();
    struct Assembled { std::vector<BuildingModulePlacement> placements; std::vector<DrawPart> shellParts; };
    std::future<Assembled> m_assembling;
    uint64_t m_assemblingKey = 0, m_assemblyFailedKey = 0, m_assemblingShellKey = 0;
    // The shell's parts for m_placements (ShellParts), while ShellPartsKey stays m_shellPartsKey;
    // released once the shell is drawn with every mesh.
    std::vector<DrawPart> m_shellParts;
    uint64_t m_shellPartsKey = 0;
    uint64_t m_built = 0, m_streamBuilt = 0, m_furnishBuilt = 0;
    static constexpr uint64_t FarBuilt = 2;   // m_built while far drawn (signatures are odd)
    bool m_farDrawn = false;
    bool m_interiorOpen = false, m_collidersOpen = false;
    double m_lastWanted = -1.0;                 // when it last wanted its interior (s)
    glm::vec3 m_boundsCentre{0.f};              // the building's bounding sphere (its frame)
    float m_boundsRadius = -1.f;
    // With the bounds: the footprint's circle (x, z; its frame), the kit's storey heights and
    // the interior as built (UpdateInteriors reads them a frame for every building).
    glm::vec2 m_footprintCentre{0.f};
    float m_footprintRadius = 0.f, m_groundHeight = 3.6f, m_floorHeight = 3.f;
    int m_resolvedInterior = InteriorNone;
    // Running: the floors furnished, and with colliders and interior door objects.
    glm::ivec2 m_furnishedFloors{-(1 << 20), 1 << 20}, m_colliderFloors{-(1 << 20), 1 << 20};
    static bool FloorIn(glm::ivec2 floors, int floor) { return floors.x <= floor && floor <= floors.y; }
    // The floor a height in the building's frame stands in (ground floor 0, basements below).
    int FloorAt(float y) const;
    Statistics m_statistics;
    std::string m_error;
    std::string m_selectedRole;   // inspector: the role whose module a new bay override uses
};
}
