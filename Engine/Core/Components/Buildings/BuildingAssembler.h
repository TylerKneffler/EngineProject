#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <map>
#include <set>
#include <memory>
#include <string>
#include <vector>

namespace Engine::Components
{
// A facade kit as tools/building_kit.py writes it (Assets/Buildings/Kits/<Kit>/kit.json,
// .md/buildings_notes.md "Kit pieces"): the grid, the module per role, the options
// a role can swap to, distance levels, glass parts and the shared props.
struct BuildingKitDefinition
{
    struct Option { std::string name, asset; };
    // What can be laid over a bay (BuildingAssemblySpec::bayOverlays): the mesh, the
    // size it is authored at (the bay's width and height scale it; 0 keeps that axis),
    // whether it hangs from the bay's top or stands on its bottom, and an offset
    // (x as a share of the bay's width, y in metres).
    struct OverlayChoice
    {
        std::string mesh;
        glm::vec2 size{0.f};
        bool fromTop = false;
        glm::vec2 offset{0.f};
    };

    std::string path;            // the kit.json it was read from
    std::string name;
    float bay = 3.f, ground = 3.6f, floor = 3.f, crown = 1.f, firstFloorRaise = 0.f;
    std::string entrance = "centre";      // centre | left | right
    std::string groundDefault;            // role of the ground bays that are not the entrance
    std::vector<std::string> roof;        // roof props placed by seed (names in props)
    std::vector<std::pair<std::string, int>> overlays;   // role, bays it spans
    // Where an overlay goes (kit.json "overlayRules": role -> {chance, front}): the share of
    // buildings that get one, and of those the share on the street front (never over the
    // entrance); the rest go on a rear wall. Picked by the building's seed.
    struct OverlayRule { float chance = .55f, front = .2f; };
    std::map<std::string, OverlayRule> overlayRules;
    OverlayRule RuleOf(const std::string& role) const
    {
        const auto found = overlayRules.find(role);
        return found != overlayRules.end() ? found->second : OverlayRule{};
    }
    int blockBays = 0;                    // > 0: a curtain-wall tower (assembled in blocks)
    std::map<std::string, std::string> modules;                // role -> mesh
    std::map<std::string, std::vector<Option>> options;        // role -> its options (base first)
    std::map<std::string, std::string> slotNames;              // role -> "Windows", ...
    std::map<std::string, std::string> props;                  // name -> mesh
    std::map<std::string, OverlayChoice> overlayChoices;       // "Awning", "Fire escape", ...
    std::map<std::string, std::vector<std::string>> lods;      // mesh -> LOD 1, 2 ("" hidden)
    // A level mesh drawn on its own material, not its module's (kit.json "lodMaterials"): the far
    // cards, a module's front as one masked quad (tools/apocalypse_kit_tenement.py farcards).
    // Colliders never use these levels.
    std::map<std::string, std::string> lodMaterials;
    std::vector<float> lodDistances;
    std::map<std::string, std::string> glassParts;             // mesh -> its glass mesh
    std::string material, glassMaterial;
    // A modelled kit's second opaque part per module (frames, sills, cornice detail on a
    // trim sheet): mesh -> its trim mesh, drawn on trimMaterial with its own levels (lods).
    std::map<std::string, std::string> trimParts;
    std::string trimMaterial;
    std::set<std::string> trimOnly;   // meshes that are all trim (fire escape, tank): on trimMaterial
    // Doors are objects of their own (a script can open them): a module's door leaves, each
    // a prefab placed in the module's frame. The prefab's pivot is the hinge at the leaf's
    // foot, closed, its outside toward +z of the module.
    // swing: degrees it turns at open = 1 (kit.json "swing"; default by "hinge": left +90, right
    // -90, both into the building); lift: a roll gate's height (hinge "up": it rolls up).
    // parts: what the prefab draws (each mesh on its material, in the prefab's frame), for a
    // running building to draw its doors with its modules where their objects are not made
    // (BuildingAssembly::doorDistance). kit.json "parts" ([{mesh, material, offset, yaw}]),
    // else read from the prefab once (BuildingKitDoorParts).
    struct DoorPart { std::string mesh, material; glm::mat4 local{1.f}; };
    struct Door
    {
        std::string prefab; glm::vec3 position{0.f}; float yaw = 0.f, swing = 0.f, lift = 0.f;   // yaw: radians
        std::vector<DoorPart> parts;
    };
    std::map<std::string, std::vector<Door>> doors;            // mesh -> its doors
    // Corner and crown piece sizes (kit.json "pieces"): the wall's thickness (its
    // inside face behind the facade), how far the cornice projects, the corner
    // pier's half-width.
    // The stair core's size (x along the front, z back; kit "pieces" "core").
    struct Pieces { float wall = .3f, crownDepth = .5f, pierHalf = .25f; glm::vec2 core{2.6f, 5.6f}; } pieces;
    // The base course under the walls (kit.json "plinth"): a unit box (x 0..1 along the wall,
    // y 0..1 up, z -1..0 into the building) on its own material, laid under every outside wall of
    // the lowest tier (party walls left out) from `depth` (or the building's foundation) below the
    // ground floor to `height` above it, `proud` metres out from the facade and through the wall. Where the ground falls away
    // from the building it shows as the foundation; the building stands on it, not in the air.
    // No mesh: none.
    // stoop: the entrance module's own steps (from x, to x along the bay at its unscaled size,
    // how far out they reach): a building whose entrance stands above the street
    // (BuildingAssemblySpec::entranceDrop) gets a solid base under them and steps on down.
    struct Plinth
    {
        std::string mesh, material;
        float height = .05f, depth = 1.5f, proud = .06f;
        glm::vec3 stoop{0.f};
    } plinth;
    // Room the ground bays need out on the sidewalk (kit.json "frontRoom": {"ground": [reach,
    // role], "entrance": [reach, role]}): how far the kit's plain ground bay (a brownstone's
    // areaway railing) and its entrance (its stoop) stand out from the facade (m), and the
    // role laid instead where the building has less room in front
    // (BuildingAssemblySpec::frontRoom): a flush bay, a door at street level. "": none.
    struct FrontRoom
    {
        float groundReach = 0.f, entranceReach = 0.f;
        std::string ground, entrance;
    } frontRoom;
    // Broken walls (kit.json "ruin"): stubs of wall with a jagged end, drawn on the kit's wall
    // material, set against the intact bays beside a ruined facade's openings
    // (BuildingAssemblySpec::ruinOpenings). endLeft is broken at its left end (it stands at an
    // opening's right side), endRight at its right; `size` is the pieces' width and height (they
    // are scaled to a bay's share and a floor); `inner` their inside faces on `innerMaterial`.
    struct Ruin
    {
        std::string endLeft, endRight, innerMaterial;
        glm::vec2 size{1.9f, 3.3f};
        float share = .45f;                       // of the bay's width a stub takes
        std::map<std::string, std::string> inner; // mesh -> its inside face
    } ruin;
    // The glass parts' material with an interior (clear: the real floors show).
    std::string clearGlassMaterial;
    // The inside face of a wall module (kit.json "innerParts": module mesh -> a mesh of its
    // room-side faces, a hair into the room; tools/apocalypse_interiors.py --surfaces cuts them
    // from the modules): drawn over the module's own plain inside on the wall material of the
    // floor kit furnishing that storey (BuildingFloorKitDefinition::Surfaces), near the camera
    // only. A module without one, or a floor kit without a wall material, shows the kit's.
    std::map<std::string, std::string> innerParts;
    // The floor kits of its land use (kit.json "floorKits"): the ground floor's and the
    // floors' above (the Modular interior).
    std::string groundFloorKit, upperFloorKit;
    // What its buildings have inside unless a building sets its own (kit.json "interior", a
    // BuildingInterior; BuildingAssembly::interior -1 takes it): every kit building gets an
    // interior without per-building setup, a hero building overrides it.
    int interior = 0;

    bool IsTower() const { return blockBays > 0; }
    // The role's module, "" when the kit has none.
    const std::string& Module(const std::string& role) const;
    const std::string& Prop(const std::string& name) const;
    // Every mesh the kit can place for a role (its module and options).
    std::vector<Option> Choices(const std::string& role) const;
};

// Kit files are read once per path and change only when written again (the
// editor's Reload re-reads them). Returns null (and the reason) when the file
// cannot be read.
std::shared_ptr<const BuildingKitDefinition> LoadBuildingKit(const std::string& path,
    std::string* error = nullptr, bool reload = false);

// A floor kit (tools/building_kit.py write_floor_kits: Assets/Buildings/FloorKits/
// <Kit>/floorkit.json): what furnishes one floor of a building with the Modular
// interior. Its walls are a unit partition (x 0..1 along the wall, y 0..1 up, the
// wall's thickness centred on z = 0: stretched to any length and height) and a
// door frame (door.x wide, door.y high, its leaf open toward +z). Props stand
// with their back at z = 0 facing +z, centred on x; `size` is their footprint
// (width along x, depth along z).
//
// Layouts: "corridor" (rooms both sides of a corridor in front of the stair core,
// each a room type picked by weight that furnishes it at anchors) or "open" (items at
// the core, along the front and in rows; with room types, an office floor: the floor
// behind the core's front line is rooms (meeting rooms, restrooms, offices), each
// through a door from the open floor in front, a `corridor` wide way kept along them).
// Items "coreWall" stand with their backs on the core's front wall, a pair mirrored
// either side of its door (`offset.x` from the door's middle): elevator doors.
struct BuildingFloorKitDefinition
{
    // What draws a prop (or a door leaf): a mesh on its own material with its distance levels
    // (lods: the levels after `mesh`, switching at lodDistances), and a glass part. A prop made
    // of several (a desk with its chair) lists one per piece, each `offset` (x, y, z) and turned
    // `yaw` (radians) in the prop's frame. No material: drawn on the facade kit's (vertex colours).
    struct Part
    {
        std::string mesh, material;
        std::vector<std::string> lods;
        glm::vec2 lodDistances{40.f, 120.f};
        std::string glassMesh, glassMaterial;
        std::vector<std::string> glassLods;
        glm::vec3 offset{0.f};
        float yaw = 0.f;
    };
    struct Prop
    {
        std::string mesh;
        glm::vec2 size{1.f};
        float height = 1.f;          // m (an overturned prop lies on its back: this is its depth then)
        std::vector<Part> parts;     // empty: `mesh` on the facade kit's material
    };
    // The door leaf hung in each door frame (an object of its own near the camera, a script can
    // open it; instanced far off): its prefab, its parts (for the far draws), where its hinge
    // stands in the frame's frame (x along the wall from the frame's start, z across) and how
    // far it swings open (degrees at open = 1; the sign turns it into the room the frame faces).
    struct DoorLeaf
    {
        std::string prefab;
        std::vector<Part> parts;
        glm::vec3 hinge{.05f, 0.f, .0225f};
        float swing = -95.f;
    } doorLeaf;
    // Wrecked interiors (BuildingAssemblySpec::ruin 1 damaged, 2 partly collapsed): per level the
    // share of props removed (looted, burnt), knocked over on their side, pushed off their place
    // (moved and turned), partitions broken out, door leaves gone, and debris pieces per 10 m2
    // of floor (props of `debris`, strewn by seed).
    struct Damage
    {
        float removed = 0.f, tipped = 0.f, shifted = 0.f, walls = 0.f, doors = 0.f, debris = 0.f;
        float shift = .6f;   // m: how far a pushed prop moves at most
    };
    Damage damage[2];               // ruin 1, ruin 2
    std::vector<std::string> debris; // prop names (in props) strewn over a wrecked floor
    // An intact building left to itself (BuildingAssemblySpec::disarray; the kit's damage
    // "abandoned"): the same shares at disarray 1, scaled by it, and what lies about its floors
    // (damage "litter": papers, boxes, clothes; the debris props when empty).
    Damage abandoned;
    std::vector<std::string> litter;
    // A prop in a room: against the room's back (far from the door), front (the
    // door's wall), left or right wall (seen from the door), or in its centre;
    // `along` places it along that wall as a share of its length.
    struct RoomProp { std::string prop, at = "back"; float along = .5f; };
    struct RoomType
    {
        std::string name;
        float weight = 1.f, minWidth = 2.f, minDepth = 2.f;
        std::vector<RoomProp> props;
    };
    // An open layout's item: at "core" (one, `offset` from the core's door: along the
    // front, out toward it), "front" (along the front wall, `spacing.x` apart), "rows"
    // (a grid, `spacing` along the front and between rows) or "coreWall" (any layout: a
    // pair on the core's front wall, `offset.x` either side of its door's middle).
    struct Item { std::string prop, at = "rows"; glm::vec2 offset{0.f}, spacing{3.f}; };

    std::string path, name, use;
    bool open = false;          // layout "open" (else "corridor")
    float corridor = 1.6f;      // corridor width (m)
    float roomWidth = 3.6f;     // rooms along the corridor about this wide...
    float roomDepth = 6.5f;     // ...split again (a door through) past this depth
    float minDepth = 2.4f;      // shallower ground beside the corridor stays open
    float partition = .12f;     // wall thickness
    glm::vec2 door{1.f, 2.1f};
    std::string partitionMesh, doorMesh;
    // What the storey's surfaces are made of (floorkit.json "surfaces": material assets; "": the
    // facade kit's material, plain): `floor` the slab the storey stands on, `wall` its
    // partitions and the inside of its outside walls (the kit's innerParts over the bay
    // modules, "interior.lining" pieces laid on plain walls), `ceiling` a face hung under the
    // slab or roof above it (`ceilingMesh`, floorkit.json modules "ceiling": the slab's unit
    // triangle facing down, drawn with the slab's own placements), `trim` the door frames
    // (else `wall`), `core` the stair core's flight on that storey. Surface materials tile by
    // the world (Material::triplanarScale), the pieces being unit meshes stretched to size.
    struct Surfaces { std::string floor, wall, ceiling, trim, core; } surfaces;
    std::string ceilingMesh;
    // How far the faces laid over the structure show (m; floorkit.json "surfaces" "distance"):
    // the ceilings and the inside faces of outside walls. Beyond it the slab's underside and
    // the kit's plain inside show, as without them (and the far meshes never hold them).
    float surfaceDistance = 150.f;
    std::map<std::string, Prop> props;
    std::vector<RoomType> rooms;
    std::vector<Item> items;

    const Prop* FindProp(const std::string& prop) const;
};

// Floor kit files, read once per path like facade kits.
std::shared_ptr<const BuildingFloorKitDefinition> LoadBuildingFloorKit(const std::string& path,
    std::string* error = nullptr, bool reload = false);

// What an outline's edge is: a street facade (the kit's full facade: ground
// pieces, the entrance on edge 0, cornice), a rear or courtyard wall (windows,
// a plain parapet), a party wall (blind, built against a neighbour) or an alley
// wall (a rear wall facing another building across a narrow gap: windows, a service
// door, the first choice for a fire escape). An edge of the outline may be split into
// straight runs of different kinds (a wall half against its neighbour): the
// assembler keeps the point between them.
enum BuildingEdgeKind : int { EdgeStreet = 0, EdgeRear = 1, EdgeParty = 2, EdgeAlley = 3 };

// One tier of an outline building: an outline in the building frame (x, z),
// from a floor up to the next tier's (the last to the building's floors).
// Edge i runs outline[i] -> outline[i + 1]; the outline goes round so the
// building is on the right of each edge walked from above with +z toward you
// (the front edge (0, 0) -> (width, 0), the building back toward -z): its
// outward normal is (-dz, dx). Turned round when given the other way (edge 0
// stays the front). Courts are holes (light wells, courtyards): their walls
// face into them, rear walls.
struct BuildingTier
{
    int fromFloor = 0;
    std::vector<glm::vec2> outline;
    std::vector<int> edges;   // BuildingEdgeKind per edge (missing: edge 0 street, the rest rear)
    std::vector<std::vector<glm::vec2>> courts;
};

// What is built inside an outline building's shell (todo.md "Buildings: pieces,
// outlines and hollow shells", steps 3 and 5): nothing (the glass keeps its fake
// rooms), floor slabs at every floor line, slabs and a stair core, or those and
// each floor furnished from its floor kit (partitions, doors, props).
// How ruined a building is (BuildingAssemblySpec::ruin; tools/apocalypse_ruin_rule.py picks it
// for the setting's city, the inspector sets it by hand). Damaged stands whole (its rubble and
// broken glass are placed around it); partly collapsed loses its crown and roof props (its floors
// are already fewer: what is left of the walls stands open at the top, with broken wall pieces
// placed on it); collapsed assembles nothing (rubble fills its lot).
enum BuildingRuin : int { RuinNone = 0, RuinDamaged = 1, RuinPartlyCollapsed = 2, RuinCollapsed = 3 };

// InteriorKit (a building's setting only): the facade kit's (kit.json "interior").
enum BuildingInterior : int { InteriorKit = -1, InteriorNone = 0, InteriorFloors = 1, InteriorFloorsCore = 2, InteriorModular = 3 };

// Faces of an outline building: tier * BuildingTierFaces + edge (the outline's
// edges, then its courts' edges in order).
constexpr int BuildingTierFaces = 100;

// What a building is made of, besides its kit.
struct BuildingAssemblySpec
{
    float width = 7.6f;       // along the front (m)
    float depth = 22.f;       // back from the front (m)
    int floors = 5;           // counting the ground floor
    uint32_t seed = 0;
    std::string groundRole;   // ground bays that are not the entrance ("": the kit's)
    int podiumFloors = 0;     // towers: a podium this many floors high...
    float setback = 0.f;      // ...and the tower set back this far above it
    std::string extra;        // "", "Scaffolding", "Wall lamps", "Antenna"
    int entranceColumn = -1;  // the front's entrance bay (-1: the kit's rule: centre, left or right)
    // Sides with windows instead of a blind party wall (a corner lot, open
    // ground beside it): bit 1 the left side, bit 2 the right.
    int sideWindows = 0;
    // Service doors (the kit's ground.service, a steel door bay): 1 one on every alley wall,
    // the first rear wall and, by seed, a corner lot's other street faces; 0 none. The bay is
    // the interior's (where the corridor meets the wall, else nearest the core; never behind
    // the core), and the ground floor keeps the way in clear. Partitions meet windowed walls
    // on piers (no window is closed).

    int backDoors = 1;
    int ruin = RuinNone;      // BuildingRuin
    // How far below the ground floor its base course reaches (m; 0: the kit's plinth depth).
    float foundation = 0.f;
    // The kit's base course (plinth) under the outside walls; off: none, and no basement storeys.
    bool baseCourse = true;
    // The ground against the outside walls (a building seated in a slope): points along the
    // lowest tier's outline, in its order (x, z in the building frame; y the ground's height over
    // the ground floor), linear between neighbours. A masonry bay with the ground over its floor by
    // groundBlind or more is laid as the kit's plain wall (floor.blind: no window, door or
    // overlay). Empty: none.
    std::vector<glm::vec3> groundLine;
    float groundBlind = .8f;
    // How far below the ground floor the ground in front of the entrance lies (m): steps down to it.
    float entranceDrop = 0.f;
    // Clear ground in front of its street walls, out to the roadbed (m; 0: not limited). With
    // less than the kit's ground bays need (BuildingKitDefinition::FrontRoom) they are laid
    // flush, and the entrance steps stop short of it: turned along the facade, or left out.
    float frontRoom = 0.f;
    // Share of a ruined masonry building's upper bays that are broken out (-1: by its ruin, 0.06
    // damaged, 0.14 partly collapsed, which also loses part of its top floor).
    float ruinOpenings = -1.f;
    // How ransacked the furnished floors of a standing building are, 0..1 (the floor kit's
    // damage "abandoned" scaled by it: furniture gone, knocked over or shoved about, doors off,
    // litter over the floors). A damaged or partly collapsed building is wrecked by its ruin
    // instead, whichever is worse per share.
    float disarray = 0.f;
    // A section of the building broken away: on wall `face` (0 front, 1 right, 2 back, 3 left; a
    // tier's: tier * 100 + edge) from bay `column` and storey `floor` (0: the ground floor),
    // `columns` bays wide and `floors` storeys high (a tower's bays are its blocks). The wall goes
    // there, and behind it the floors above the lowest storey are cut back: the top storey's by
    // `depth` m, less with each storey down, so the rooms stand open on ledges (0: the wall
    // only). The roof goes too when it reaches the top storey. The stair core always stays, and
    // the lowest storey keeps its floor: a breach at the ground is a way in, and where the
    // ledges are long enough a fallen slab leans between them ("interior.ramp"), a way up beside
    // the stairs; other cut floors' edges sag ("interior.sag").
    struct Breach
    {
        int face = 0, column = 0, floor = 1;
        int columns = 2, floors = 2;
        float depth = 5.f;
    };
    std::vector<Breach> breaches;
    // Option per role (index into the kit's options; -1: picked by seed).
    std::map<std::string, int> choices;
    // An outline building (todo.md "Buildings: pieces, outlines and hollow
    // shells"): tiers from the ground up, each its own walls, corners and roof.
    // Empty: the rectangle (width, depth, podium and setback above).
    std::vector<BuildingTier> tiers;
    int interior = InteriorNone;   // BuildingInterior (outline buildings)
    // The Modular interior's floor kits (paths; "": the kit's for its land use).
    std::string groundFloorKit, floorKit;

    // A bay's own module: the bay is a face, a column along it and the floor its
    // module starts on (BuildingModulePlacement). An empty module removes the bay.
    struct BayOverride
    {
        int face = 0, column = 0, floor = 0;
        std::string module;
    };
    std::vector<BayOverride> overrides;

    // Something laid over a bay (an overlay choice of the kit, by name).
    struct BayOverlay
    {
        int face = 0, column = 0, floor = 0;
        std::string name;
    };
    std::vector<BayOverlay> bayOverlays;

    // A Modular interior edited by hand (the building tool's interior mode). Rooms are
    // numbered per floor as the floor kit lays them (BuildingModulePlacement::column), and a
    // room's pieces (partitions, doors, props) in the order it lays them (::piece).
    // A room's type instead of the kit's draw ("-": an empty room). The draw still runs, so
    // the floor's other rooms stay as they were.
    struct RoomType
    {
        int floor = 0, room = 0;
        std::string type;
    };
    std::vector<RoomType> roomTypes;
    // A laid piece changed: removed, its prop replaced by another of the floor kit's (by name;
    // its footprint centre and facing kept), or a prop moved or turned (at: its footprint
    // centre in the building frame (x, z); yaw: its facing as PutProp's).
    struct PieceEdit
    {
        int floor = 0, room = 0, piece = 0;
        bool remove = false;
        std::string prop;
        bool moved = false;
        glm::vec2 at{0.f};
        float yaw = 0.f;
    };
    std::vector<PieceEdit> pieceEdits;
    // A prop of the floor's kit (by name) put on a floor by hand.
    struct AddedProp
    {
        int floor = 0;
        std::string prop;
        glm::vec2 at{0.f};
        float yaw = 0.f;
    };
    std::vector<AddedProp> addedProps;
};

// Faces of a building. A setback tower's upper block numbers its faces 4-7
// (each block 4 more), so its bays never share a key with the podium's.
enum BuildingFace : int { FaceFront = 0, FaceRight = 1, FaceBack = 2, FaceLeft = 3, FaceNone = -1 };

// A module placed in the building's frame: x along the front from its left end,
// y up from the base, z out of the front (the building runs back to z = -depth).
// The module's matrix is translate(position) * rotateY(yaw) * scale(scale).
struct BuildingModulePlacement
{
    std::string mesh;
    std::string role;          // the kit role or "prop.<name>"
    glm::vec3 position{0.f};
    float yaw = 0.f;
    glm::vec3 scale{1.f};
    int face = FaceNone;       // FaceNone: not a bay (roof, corners, props)
    int column = 0, floor = 0;
    // A bay's extent on its face from position: along the face's x and up (0 0 for non-bays).
    glm::vec2 size{0.f};
    bool overlay = false;      // laid over a bay (fire escape, scaffolding)
    bool overridden = false;   // its mesh comes from a BayOverride (interior pieces: a PieceEdit)
    // Interior pieces: their number in their room (column) on their floor (PieceEdit::piece);
    // a prop added by hand: -2 - its index in addedProps. -1: neither.
    int piece = -1;
    bool noLeaf = false;       // an interior door frame whose leaf is gone (a wrecked floor)
    // Sheared pieces (corner fillers, crown caps, roof triangles) carry their
    // whole matrix: an affine map onto a parallelogram or triangle at any angle.
    bool hasMatrix = false;
    glm::mat4 matrix{1.f};

    glm::mat4 Matrix() const;
};

// Lays the kit onto a building's tiers (each outline's edges: bays fitted to each,
// the entrance on the front edge by the kit's rule, floors, crown, overlays, plain
// party walls, corners, roof and props, the interior), then the chosen options,
// bay overrides and overlays. A building without tiers is its rectangle as tiers
// (BuildingOutlineSpec): one path for both.
std::vector<BuildingModulePlacement> AssembleBuilding(const BuildingKitDefinition& kit,
    const BuildingAssemblySpec& spec);
// The floor kits a building's Modular interior uses: the ground floor's and the floors' above
// (the spec's, else the facade kit's). Either may be null.
std::shared_ptr<const BuildingFloorKitDefinition> BuildingGroundFloorKit(const BuildingKitDefinition& kit,
    const BuildingAssemblySpec& spec);
std::shared_ptr<const BuildingFloorKitDefinition> BuildingUpperFloorKit(const BuildingKitDefinition& kit,
    const BuildingAssemblySpec& spec);
// A door's key (BuildingAssembly door states): an interior door "i.<floor>.<room>.<piece>", a
// kit door "k.<face>.<column>.<floor>.<n>" (n: the module's nth leaf; non-bay modules face -1
// and their placement's index as column).
std::string BuildingInteriorDoorKey(int floor, int room, int piece);
std::string BuildingKitDoorKey(int face, int column, int floor, int leaf);
// The rectangle (width, depth) as a four-edge outline: front (0, 0) -> (width, 0), right,
// back, left, so its faces are 0-3 as before; the sides party walls unless `sideWindows`
// opens them; with a podium (podiumFloors, setback) a second tier set back above it.
// Empty for a degenerate rectangle.
std::vector<BuildingTier> BuildingRectangleTiers(const BuildingAssemblySpec& spec);
// The spec as the assembler takes it: its tiers, or its rectangle's (the set-back block's
// old faces 4-7 in overrides and overlays moved to tier 1's, 100-103).
BuildingAssemblySpec BuildingOutlineSpec(const BuildingAssemblySpec& spec);

// The outline as the assembler walks it: closing and repeated points dropped,
// straight-through points between edges of one kind merged (spikes whatever their kinds), turned
// to the building's direction (hole: the other way). `edges` follows the points.
std::vector<glm::vec2> CleanBuildingOutline(const std::vector<glm::vec2>& outline, std::vector<int>* edges,
    bool hole = false);
// The outline moved in by `distance` (a court's: away from the court), edge by
// edge, corners mitred (sharp ones clipped at four times the distance).
std::vector<glm::vec2> InsetBuildingOutline(const std::vector<glm::vec2>& ring, float distance);
// A door prefab's drawn parts (its objects' Mesh files on their Material assets, each in the
// prefab's frame), read once per path; empty when it cannot be read.
std::vector<BuildingKitDefinition::DoorPart> BuildingKitDoorParts(const std::string& prefab);
// Triangles (three points each, turned as the outline) covering an outline
// less its courts: roofs and floor slabs.
std::vector<glm::vec2> TriangulateBuildingOutline(const std::vector<glm::vec2>& outline,
    const std::vector<std::vector<glm::vec2>>& courts = {});

// A solid inside the building for its shadows (Material::shadowCasterOnly): per
// block or tier a prism of its outline moved in by `inset` (courts out by it),
// from the tier's base to `topGap` under its top floor line (a lower tier's roof
// stays above it), closed. Without it the sun crossed the hollow shell through
// hairline seams and windows on both sides and lit dashed rows and dots inside
// its shadow. Triangles (three points each) in the building frame; empty when
// nothing fits.
std::vector<glm::vec3> BuildingShadowProxyTriangles(const BuildingKitDefinition& kit,
    const BuildingAssemblySpec& spec, float inset = .5f, float topGap = .2f);

// The option a role shows (spec choice, else picked by seed); -1 when the role has none.
int ChosenBuildingOption(const BuildingKitDefinition& kit, const BuildingAssemblySpec& spec,
    const std::string& role);
}
