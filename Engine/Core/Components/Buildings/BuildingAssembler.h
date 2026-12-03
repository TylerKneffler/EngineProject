#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <map>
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
    int blockBays = 0;                    // > 0: a curtain-wall tower (assembled in blocks)
    std::map<std::string, std::string> modules;                // role -> mesh
    std::map<std::string, std::vector<Option>> options;        // role -> its options (base first)
    std::map<std::string, std::string> slotNames;              // role -> "Windows", ...
    std::map<std::string, std::string> props;                  // name -> mesh
    std::map<std::string, OverlayChoice> overlayChoices;       // "Awning", "Fire escape", ...
    std::map<std::string, std::vector<std::string>> lods;      // mesh -> LOD 1, 2 ("" hidden)
    std::vector<float> lodDistances;
    std::map<std::string, std::string> glassParts;             // mesh -> its glass mesh
    std::string material, glassMaterial;
    // Corner and crown piece sizes (kit.json "pieces"): the wall's thickness (its
    // inside face behind the facade), how far the cornice projects, the corner
    // pier's half-width.
    // The stair core's size (x along the front, z back; kit "pieces" "core").
    struct Pieces { float wall = .3f, crownDepth = .5f, pierHalf = .25f; glm::vec2 core{2.6f, 5.6f}; } pieces;
    // The glass parts' material with an interior (clear: the real floors show).
    std::string clearGlassMaterial;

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

// What an outline's edge is: a street facade (the kit's full facade: ground
// pieces, the entrance on edge 0, cornice), a rear or courtyard wall (windows,
// a plain parapet) or a party wall (blind, built against a neighbour).
enum BuildingEdgeKind : int { EdgeStreet = 0, EdgeRear = 1, EdgeParty = 2 };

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
// outlines and hollow shells", step 3): nothing (the glass keeps its fake
// rooms), floor slabs at every floor line, or slabs and a stair core.
enum BuildingInterior : int { InteriorNone = 0, InteriorFloors = 1, InteriorFloorsCore = 2 };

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
    // Option per role (index into the kit's options; -1: picked by seed).
    std::map<std::string, int> choices;
    // An outline building (todo.md "Buildings: pieces, outlines and hollow
    // shells"): tiers from the ground up, each its own walls, corners and roof.
    // Empty: the rectangle (width, depth, podium and setback above).
    std::vector<BuildingTier> tiers;
    int interior = InteriorNone;   // BuildingInterior (outline buildings)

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
    bool overridden = false;   // its mesh comes from a BayOverride
    // Sheared pieces (corner fillers, crown caps, roof triangles) carry their
    // whole matrix: an affine map onto a parallelogram or triangle at any angle.
    bool hasMatrix = false;
    glm::mat4 matrix{1.f};

    glm::mat4 Matrix() const;
};

// Lays the kit onto a rectangular building (building_kit.assemble /
// assemble_tower, the Python reference): bays fitted to each face, the entrance
// by the kit's rule, floors, crown, overlays, blind sides and windowed back (or
// curtain wall on all four sides), roof slab and props, the chosen options and
// extra, then the bay overrides.
std::vector<BuildingModulePlacement> AssembleBuilding(const BuildingKitDefinition& kit,
    const BuildingAssemblySpec& spec);

// The outline as the assembler walks it: closing and repeated points dropped,
// straight-through points merged (their edges' kinds: the street's wins), turned
// to the building's direction (hole: the other way). `edges` follows the points.
std::vector<glm::vec2> CleanBuildingOutline(const std::vector<glm::vec2>& outline, std::vector<int>* edges,
    bool hole = false);
// The outline moved in by `distance` (a court's: away from the court), edge by
// edge, corners mitred (sharp ones clipped at four times the distance).
std::vector<glm::vec2> InsetBuildingOutline(const std::vector<glm::vec2>& ring, float distance);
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
