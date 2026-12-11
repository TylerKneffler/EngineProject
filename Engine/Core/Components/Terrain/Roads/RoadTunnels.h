#pragma once

#include "Core/Components/Component.h"
#include "Core/Components/Terrain/Roads/TerrainTrails.h"
#include <glm/glm.hpp>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

class IGraphicsProvider;

namespace Engine::Components
{
class TerrainManager;
struct TerrainVolumeEdit;

// Road tunnels (.md/bridges_plan.md "Tunnels", phase 4): the stretches of a
// TerrainManager's roads under the ground (TerrainTrail::tunnels, a Road's
// Tunnels) lined as a tube: a roadbed at the road's own heights carrying its
// markings (Material::roadMarkings), a curb on one side and a raised catwalk
// (the escape path) on the other, tiled walls with a light strip under the
// ceiling, the ceiling, and an entrance frame at each end, with mesh colliders.
// Outside a stretch's roofed part (TerrainTrail::tunnelRoofs) it is an open
// trench: the same roadbed, curb and catwalk between concrete retaining walls
// whose tops rise from a parapet at grade to the entrance frame's head.
// The bore that makes room for it is volume terrain (saved edits, authored
// once: BoreTunnels, the inspector's "Bore tunnels"); the liner covers its
// rough surface. Rebuilt when the roads or these settings change.
class RoadTunnels final : public Engine::Core::Component
{
public:
    RoadTunnels();
    bool RequiresUpdate() const override { return false; }

    // Object holding the TerrainManager; empty: this object's, else the scene's first.
    std::string terrainObjectName;
    std::string surfaceMaterial = "Engine/Core/Assets/Roads/Materials/deck_asphalt.material";
    std::string wallMaterial = "Engine/Core/Assets/Roads/Materials/tunnel_tile.material";
    std::string ceilingMaterial = "Engine/Core/Assets/Roads/Materials/tunnel_tile.material";
    std::string structureMaterial = "Engine/Core/Assets/City/Manhattan/Materials/curb_concrete.material";
    std::string lightMaterial = "Engine/Core/Assets/Roads/Materials/tunnel_light.material";
    // Standing water in a flooded tube (a Road's tunnelFlood).
    std::string waterMaterial = "Engine/Core/Assets/Roads/Materials/tunnel_water.material";
    float clearance = 4.8f;        // ceiling above the roadbed, metres
    int catwalkSide = 1;           // 1: right of the road (looking along it), -1: left, 0: none
    float catwalkWidth = .9f;
    float catwalkHeight = .8f;     // above the roadbed
    float curbWidth = .3f;         // the other side's
    float curbHeight = .25f;
    float lightHeight = .15f;      // height of each wall's light strip
    float lightDrop = .35f;        // its top below the ceiling
    float entranceFrame = 1.2f;      // width of the entrance frame round the opening
    // Metres the ceiling's middle rises over its edges (an arch to the
    // tube's crown); 0: flat, as the city's river tubes (the round tube's
    // top is their exhaust duct, over a flat ceiling).
    float crownRise = 0.f;
    float step = 4.f;              // metres between cross-sections (and at the road's points)
    bool colliders = true;
    float trenchWall = .6f;        // thickness of the open trench's retaining walls
    float trenchParapet = 1.1f;    // their top over the roadbed where the trench meets grade
    // Roads crossing an open cut (TerrainTrailNetwork::DeriveCutCrossings): a
    // deck over it where the cut leaves crossingHeadroom under a crossingSlab
    // thick deck, else the road ends at the cut.
    float crossingHeadroom = 4.3f;
    float crossingSlab = 1.2f;
    // The bore (BoreEdits): rock cleared round the liner (a volume edit's
    // soft edge leaves about a metre of rock inside its shape), a box
    // section at each entrance (cut-and-cover, where the cover is thin) and
    // a round tube between (shield-driven, the river tunnels' cast-iron
    // rings) with rock put back under the roadbed, and an open cut from
    // each entrance out to where the ground meets the road. An open trench
    // part is cut tight round its walls instead (the cut's edge inside them).
    float boreMargin = 1.6f;
    float boxSection = 12.f;       // metres of box section behind each entrance
    bool roundBore = true;         // round tube between them (else box all through)
    float cutWidening = .6f;       // metres the open cut is wider than the box bore, each side
    int boreDetail = 2;            // TerrainVolumeEdit::detail

    // Called each frame before drawing (SceneFramePreparation).
    void PrepareGeometry(IGraphicsProvider* provider);
    void OnDestroy() override;

    // Tunnels lined (one per tunnel stretch), for tools and tests.
    size_t GetTunnelCount() const { return m_tunnelCount; }

    // A tunnel's liner (manager space), three positions per triangle, each
    // facing into the tube (the entrances outward).
    struct Geometry
    {
        std::vector<glm::vec3> surface, walls, ceiling, structure, lights;
        // Standing water (the trail's tunnelFlood): wall to wall, facing up.
        std::vector<glm::vec3> water;
        // Per surface vertex: its road-space position (metres along the road,
        // metres across it, + right looking along): the roadbed's markings.
        std::vector<glm::vec2> surfaceRoad;
        // The open parts' ground: border loops (manager space, at the ground
        // beside the walls) the terrain is cut along (stitched), and each
        // one's lowest roadbed height (the cut reaches down past it).
        std::vector<std::vector<glm::vec3>> groundCuts;
        std::vector<float> groundCutFloors;
    };
    // The roofed parts of a tunnel stretch (the trail's tunnelRoofs within it,
    // overlapping ones merged, in order); the whole stretch when the trail
    // gives none (authored, TerrainTrail::roofsGiven off). The rest is open cut.
    static std::vector<TerrainTrail::DeckSpan> RoofsOf(const TerrainTrail& trail, const TerrainTrail::DeckSpan& span,
        float length);
    // The first of them (the bore's tube); empty at the stretch's start with none.
    static TerrainTrail::DeckSpan RoofOf(const TerrainTrail& trail, const TerrainTrail::DeckSpan& span, float length);
    // The top surface's height at (x, z) (none where unknown).
    using GroundQuery = std::function<std::optional<float>(float x, float z)>;
    // The liner over [span.from, span.to] of a road (a trail with a road
    // surface and heights); empty when it has neither. Roofed parts are lined
    // as a tube with a portal at each end; open parts are cuts between
    // retaining walls. With groundAt the walls' tops follow the ground beside
    // them and a headwall over each portal reaches the ground; without it they
    // rise from a parapet at an open end to the frame's head at a roof.
    // capAt: the highest the open cut's walls may reach at x, z (under a deck
    // crossing over the cut: its underside); none where nothing is over them.
    Geometry BuildTunnel(const TerrainTrail& trail, float length, const TerrainTrail::DeckSpan& span,
        const GroundQuery& groundAt = {}, const GroundQuery& capAt = {}) const;
    // Half widths of the tube's inside at a road half width: to the left wall
    // and to the right wall (metres from the centre, both positive).
    glm::vec2 InsideHalfWidths(float roadHalfWidth) const;
    // The bore for [span.from, span.to] of a road (manager space), in the
    // order to apply them: each round piece's capsule directly followed by
    // the box that puts the rock back under its roadbed (same bounds, so the
    // same owning cell). groundAt: the top surface's height at (x, z), for
    // the open cuts (none without it, or at an end where the road starts).
    std::vector<TerrainVolumeEdit> BoreEdits(const TerrainTrail& trail, float length,
        const TerrainTrail::DeckSpan& span, const GroundQuery& groundAt = {}) const;
    // Adds every tunnel's bore to the terrain's volume edits (saved with its
    // cells), skipping edits it already holds. Returns how many were added.
    size_t BoreTunnels();

    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;

private:
    TerrainManager* ResolveManager() const;
    void Clear();
    void ClearCuts();

    uint64_t m_networkSignature = 0;
    uint64_t m_settingsSignature = 0;
    std::vector<uint64_t> m_objects;
    size_t m_tunnelCount = 0;
    TerrainManager* m_cutManager = nullptr;   // where the open parts' ground cuts went
    // Each cell's cuts as last handed over, by content (only changed cells are
    // handed over again: each hand-over rebuilds that cell's terrain leaves).
    std::map<std::pair<int, int>, uint64_t> m_cutHashes;
    std::string m_boreStatus;   // the inspector's last "Bore tunnels" result
};
}
