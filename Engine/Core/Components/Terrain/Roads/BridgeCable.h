#pragma once

#include "Core/Components/Component.h"
#include "Core/Components/Terrain/Roads/BridgeParts.h"
#include <glm/glm.hpp>
#include <cstdint>
#include <string>
#include <vector>

class IGraphicsProvider;

namespace Engine::Components
{
// One main cable of a suspension bridge over one span (.md/bridges_plan.md
// phase 5): an ordinary object a person places, moves or deletes, one per
// cable and span (a bridge with four cables and three spans has twelve). In
// the object's frame the cable leaves the origin (a tower saddle or an
// anchorage) along +z and arrives `span` metres on at height `rise`, sagging
// `sag` metres under the straight line at mid-span: a parabola, the shape of
// a cable carrying an even deck. It builds:
//   - the cable, with a band at each suspender;
//   - vertical suspenders down to the deck (`deckHeight`, metres below the
//     origin's level, taken along the span as a straight line to `deckRise`);
//   - diagonal stays fanning from the span's ends down to the deck (Brooklyn);
//   - the maintenance handropes: two ropes on stanchions over the cable's top.
// Runtime child meshes; the cable and its bands collide when `colliders` is
// on, so a person can stand on it. Nothing but the
// settings is saved.
class BridgeCable final : public Engine::Core::Component
{
public:
    BridgeCable();
    bool RequiresUpdate() const override { return false; }

    std::string cableMaterial = "Engine/Core/Assets/Roads/Materials/cable_paint.material";
    std::string riggingMaterial = "Engine/Core/Assets/Roads/Materials/cable_paint.material";
    float span = 486.3f;          // metres along +z to the far end
    float rise = 0.f;             // the far end's height over the origin
    float sag = 38.f;             // mid-span drop under the straight line
    float diameter = .4f;         // the cable's
    float deckHeight = 40.f;      // the deck (suspenders' feet) this far below the origin
    float deckRise = 0.f;         // the deck's height change over the span
    float deckCrown = 0.f;        // the deck's rise at mid-span over that line (a cambered deck)
    float suspenderSpacing = 2.3f;  // metres; 0: none
    float suspenderDiameter = .06f;
    float suspenderClearance = .5f; // no suspender where the cable is nearer the deck than this
    int startStays = 0;           // diagonal stays fanning from the origin end
    int endStays = 0;             // from the far end
    float stayReach = 120.f;      // metres along the deck the farthest stay lands
    float stayOffset = 0.f;       // metres in from the end the stays leave (a tower's face)
    float stayDiameter = .05f;
    bool handropes = true;
    float handropeHeight = 1.f;   // over the cable's top
    float handropeSpread = .45f;  // each rope this far to the side of the cable's centre
    float handropeDiameter = .03f;
    float stanchionSpacing = 9.f;
    float step = 2.f;             // metres between the cable's cross-sections
    int sides = 12;               // around the cable
    bool colliders = true;

    // Called each frame before drawing (SceneFramePreparation).
    void PrepareGeometry(IGraphicsProvider* provider);
    void OnDestroy() override;

    // The built geometry in the object's frame: triangles (three vertices
    // each) with a normal per vertex. `cable` is the cable, its bands and
    // the stanchions (the walkable part); `rigging` the suspenders, stays and
    // handropes.
    using Part = BridgeParts::Part;
    struct Geometry
    {
        Part cable, rigging;
        size_t suspenders = 0, stays = 0, stanchions = 0;
    };
    Geometry BuildGeometry() const;

    // Heights over the origin at `z` metres along the span (clamped): the
    // cable's centre line and the deck under it.
    float CableHeightAt(float z) const;
    float DeckHeightAt(float z) const;

private:
    void Clear();

    uint64_t m_signature = 0;
    std::vector<uint64_t> m_children;
};
}
