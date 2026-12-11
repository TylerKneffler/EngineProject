#pragma once

#include "Core/Components/Component.h"
#include "Core/Components/Terrain/Roads/BridgeParts.h"
#include <cstdint>
#include <string>
#include <vector>

class IGraphicsProvider;

namespace Engine::Components
{
// A steel truss or arch span (.md/bridges_plan.md phase 5): an ordinary object
// a person places, moves or deletes, one per span, under or beside a road's
// deck (RoadDecks draws the roadway; this the structure). In the object's
// frame: the deck's top centre at the origin, the span along +z for `span`
// metres, x across. Two trusses `width` apart (centre to centre).
//   placement Through  the trusses stand beside the roadway, their top chords
//                      `height` over the deck, braced across over it where the
//                      roadway's clearance allows (swing and lift spans, the
//                      Queensboro's cantilevers);
//             Deck     the trusses hang under the deck (approach spans).
//   style     Pratt (verticals, diagonals sloping down towards mid-span),
//             Warren (alternating diagonals, no verticals).
//   profile   Flat; Camelback (top chord rising to mid-span); Cantilever
//             (deepest over the supports at both ends, shallow at mid-span:
//             the Queensboro); Arch (Deck only: two ribs springing `height`
//             under the deck at the ends and meeting it at mid-span, spandrel
//             columns up to the deck: Washington Bridge, Alexander Hamilton).
// Floor beams across under the deck at each panel point. Runtime child mesh,
// a static mesh collider when `colliders`; nothing but the settings is saved.
class BridgeTruss final : public Engine::Core::Component
{
public:
    BridgeTruss();
    bool RequiresUpdate() const override { return false; }

    std::string placement = "Through";
    std::string style = "Pratt";
    std::string profile = "Flat";
    std::string material = "Engine/Core/Assets/Roads/Materials/bridge_steel.material";
    float span = 80.f;
    float width = 16.f;           // truss centre to centre
    float height = 10.f;          // the trusses' depth (an arch's rise)
    float panel = 8.f;            // metres between panel points
    float member = .6f;           // a chord's size (verticals and diagonals thinner)
    float deckDepth = 1.2f;       // the deck's thickness under its top (floor beams below it)
    float clearance = 5.5f;       // over the deck: no bracing across lower than this
    bool colliders = true;

    void PrepareGeometry(IGraphicsProvider* provider);
    void OnDestroy() override;

    BridgeParts::Part BuildGeometry() const;
    // The truss's depth at t (0..1 along the span) for its profile.
    float DepthAt(float t) const;

private:
    void Clear();

    uint64_t m_signature = 0;
    std::vector<uint64_t> m_children;
};
}
