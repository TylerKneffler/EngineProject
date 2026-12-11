#pragma once
#include "Scripts/Landscape/TerrainTrail.h"
#include <functional>
#include <optional>
#include <string>
#include <vector>

// A road on a TerrainManager's ground (.md/todo.md "Road system"): a trail
// whose width and markings come from its lanes (RoadProfile.h). The road
// paves and carves its roadbed as a trail does, and the terrain draws its
// markings in road space, along the path: lane lines, double yellow centre
// lines, dashes, and at junctions (where other roads cross it or end on it,
// found by the trail network) crosswalks past the other road's curb and stop
// lines across the approaching lanes. With endLanes set the road morphs
// toward that cross-section along its length (widths and line offsets).
// halfWidth and edgeHalfWidth are unused: the lanes and softEdge set them.
class Road final : public TerrainTrail
{
public:
    Road();

    // Lanes from the left edge to the right, looking along the path from its
    // first point: e.g. "P2.4 T3.3< T3.3> P2.4" (RoadProfile.h).
    PROPERTY(Inspector, EditAnywhere, Category = "Road")
    std::string lanes = "P2.4 T3.3< T3.3> P2.4";
    // Lanes at the path's end (same syntax; empty: the same as lanes).
    PROPERTY(Inspector, EditAnywhere, Category = "Road")
    std::string endLanes;
    // Metres past the curb over which the road fades into the ground.
    PROPERTY(Inspector, EditAnywhere, Category = "Road", ClampMin = "0", ClampMax = "10")
    float softEdge = .5f;
    // Paint layer of the sidewalks (the lanes' W at either side: W4.5 P2.4 ...
    // W4.5), painted past the curb by the road; -1: W lanes are not painted.
    int sidewalkLayer = -1;
    // Curbs along its sides (RoadCurbs); off for highways and ramps, which
    // have barriers. It still counts as a junction arm, so other roads' curbs
    // stop at it.
    PROPERTY(Inspector, EditAnywhere, Category = "Road")
    bool curbs = true;
    // Metres over which a shallower road's bed sinks to this road's carve
    // depth where they meet (0: a step at its edge; at most 8).
    PROPERTY(Inspector, EditAnywhere, Category = "Road", ClampMin = "0", ClampMax = "8")
    float gradeLength = 6.f;
    // Decks (bridges): stretches, metres along the path from its first point,
    // that leave the ground and run at the control points' own heights:
    // "from-to" pairs separated by spaces, "end" for the path's end, e.g.
    // "120-480 610-end". Not carved or painted there, no junction with what
    // it passes over; the terrain's RoadDecks builds the deck.
    PROPERTY(Inspector, EditAnywhere, Category = "Bridge")
    std::string decks;
    // Tunnels: stretches as decks (same "from-to" form) that run under the
    // ground at the control points' own heights, through a bore; the ground
    // above is not painted or carved; the terrain's RoadTunnels builds the liner.
    PROPERTY(Inspector, EditAnywhere, Category = "Bridge")
    std::string tunnels;
    // The roofed parts of the tunnel stretches (same "from-to" form); the
    // rest is open cut (retaining walls, no roof). Empty: roofed all
    // through; "none": open cut all through.
    PROPERTY(Inspector, EditAnywhere, Category = "Bridge")
    std::string tunnelRoofs;
    // Metres of standing water over each tunnel's lowest roadbed point (a
    // flooded tube); 0: dry.
    PROPERTY(Inspector, EditAnywhere, Category = "Bridge")
    float tunnelFlood = 0.f;
    // Profile road (.md/bridges_plan.md "Profile roads"): the road runs at its
    // control points' own heights everywhere, and its stretches come from the
    // ground under it (the terrain's seed ground, across its whole width):
    // at grade; an open cut where it lies cutBelow or more under the ground
    // (retaining walls, the ground cut out, RoadTunnels); covered where
    // roofCover or more of ground stands over it all across (the tunnel
    // liner); a deck where it is deckAbove or more over the ground (RoadDecks).
    // Moving a point reshapes them. Decks, Tunnels and Tunnel Roofs above are
    // then ignored.
    PROPERTY(Inspector, EditAnywhere, Category = "Profile")
    bool profileHeights = false;
    PROPERTY(Inspector, EditAnywhere, Category = "Profile", ClampMin = "0.05", ClampMax = "5")
    float cutBelow = .3f;
    PROPERTY(Inspector, EditAnywhere, Category = "Profile", ClampMin = "1", ClampMax = "50")
    float roofCover = 6.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Profile", ClampMin = "0.2", ClampMax = "20")
    float deckAbove = 1.f;
    // Covered parts shorter than this stay open cut (no portal pair for a few metres).
    PROPERTY(Inspector, EditAnywhere, Category = "Profile", ClampMin = "0", ClampMax = "200")
    float minCovered = 20.f;
    // Open parts shorter than this between two covered ones stay covered (a dip
    // in the ground over a tunnel makes no pair of portals inside it).
    PROPERTY(Inspector, EditAnywhere, Category = "Profile", ClampMin = "0", ClampMax = "500")
    float minOpen = 30.f;
    // Metres past the road's edges the ground is read (its walls and catwalk).
    PROPERTY(Inspector, EditAnywhere, Category = "Profile", ClampMin = "0", ClampMax = "10")
    float profileMargin = 1.6f;
    PROPERTY(Inspector, EditAnywhere, Category = "Profile", ClampMin = "0.5", ClampMax = "20")
    float profileStep = 2.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Markings")
    bool crosswalks = true;
    PROPERTY(Inspector, EditAnywhere, Category = "Markings")
    bool stopLines = true;
    PROPERTY(Inspector, EditAnywhere, Category = "Markings", ClampMin = "0.05", ClampMax = "1")
    float lineWidth = .12f;
    PROPERTY(Inspector, EditAnywhere, Category = "Markings", ClampMin = "0.1", ClampMax = "50")
    float dashLength = 3.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Markings", ClampMin = "0", ClampMax = "100")
    float gapLength = 9.f;
    // Share of the paint worn away (0 fresh, 1 gone).
    PROPERTY(Inspector, EditAnywhere, Category = "Markings", Range = "0, 1")
    float wear = 0.f;
    // Gores: junction corners sharper than goreAngle degrees (a Y's wedge)
    // painted as islands: border lines and chevrons.
    PROPERTY(Inspector, EditAnywhere, Category = "Markings")
    bool gores = true;
    PROPERTY(Inspector, EditAnywhere, Category = "Markings", ClampMin = "5", ClampMax = "90")
    float goreAngle = 40.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Markings", ClampMin = "0.5", ClampMax = "20")
    float chevronSpacing = 3.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Markings", ClampMin = "0.05", ClampMax = "5")
    float chevronWidth = .45f;
    PROPERTY(Inspector, EditAnywhere, Category = "Markings", ClampMin = "0", ClampMax = "1")
    float goreLineWidth = .2f;

    // A profile road's stretches (profileHeights): the trail's decks, tunnels
    // and tunnel roofs from its heights against groundAt (the ground's height
    // at x, z; none where unknown, read as at grade). Replaces what is there.
    struct ProfileSettings
    {
        float cutBelow = .3f, roofCover = 6.f, deckAbove = 1.f, minCovered = 20.f, margin = 1.6f, step = 2.f;
        float minOpen = 30.f;
    };
    using GroundAt = std::function<std::optional<float>(float x, float z)>;
    static void ClassifyProfile(Engine::Components::TerrainTrail& trail, const GroundAt& groundAt,
        const ProfileSettings& settings);

    // The decks parsed (metres along a path of this length); false, with
    // error set, when decks does not parse.
    static bool ParseDecks(const std::string& spec, float length,
        std::vector<Engine::Components::TerrainTrail::DeckSpan>& out, std::string* error = nullptr);

    // Why the lanes did not parse (empty when they did).
    const std::string& GetProfileError() const { return m_profileError; }

    // Lane presets (Assets/Roads/road_presets.json): the inspector's Preset
    // list and new roads' lanes (the first is the default).
    struct Preset
    {
        std::string name, lanes, endLanes;
        bool curbs = true;
    };
    static const std::vector<Preset>& Presets();
    void ApplyPreset(const Preset& preset);
    // The preset matching lanes, end lanes and curbs; -1: none (custom).
    int CurrentPreset() const;

    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;

protected:
    void CustomizeTrail(Engine::Components::TerrainTrail& trail) const override;
    void MixSettings(uint64_t& hash) const override;
    bool KeepsHeights() const override;
    void ClassifyTrail(Engine::Components::TerrainTrail& trail, Engine::Components::TerrainManager& manager) const override;
    void MixManagerState(uint64_t& hash, const Engine::Components::TerrainManager& manager) const override;

private:
    mutable std::string m_profileError;
};
