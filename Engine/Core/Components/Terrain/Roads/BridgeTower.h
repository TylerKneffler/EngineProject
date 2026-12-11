#pragma once

#include "Core/Components/Component.h"
#include "Core/Components/Terrain/Roads/BridgeParts.h"
#include <cstdint>
#include <string>
#include <vector>

class IGraphicsProvider;

namespace Engine::Components
{
// A steel bridge tower (.md/bridges_plan.md phase 5): an ordinary object a
// person places, moves or deletes; generated from its settings, for the
// suspension bridges whose towers are not modelled yet and for lift-span
// towers. In the object's frame: x across the bridge, y up from the tower's
// foot, z along the bridge. Two legs `width` apart (centre to centre),
// tapering to the top, joined by struts at `levels` heights above the deck
// and one under it, with X bracing between the struts (never across the
// roadway's clearance). Styles:
//   Portal   solid plated legs, deep struts (the Manhattan and Williamsburg towers' frame);
//   Lattice  open legs of four corner posts braced on every face (the George
//            Washington Bridge's unclad lattice);
//   Lift     a lift span's tower: Lattice legs, a sheave house on top.
// A saddle housing caps each leg. Runtime child mesh with a static mesh
// collider when `colliders`; nothing but the settings is saved.
class BridgeTower final : public Engine::Core::Component
{
public:
    BridgeTower();
    bool RequiresUpdate() const override { return false; }

    std::string style = "Portal";
    std::string material = "Engine/Core/Assets/Roads/Materials/bridge_steel.material";
    float height = 100.f;         // foot to the saddles
    float width = 30.f;           // leg centre to leg centre, across the bridge
    float legWidth = 4.f;         // a leg across the bridge, at the foot
    float legDepth = 8.f;         // a leg along the bridge, at the foot
    float taper = .35f;           // share of the leg's size lost by the top
    float deckHeight = 40.f;      // the deck's top over the foot
    float clearance = 7.f;        // kept open over the deck between the legs
    int levels = 3;               // struts above the deck's clearance
    float strutDepth = 3.f;       // a strut's height
    bool bracing = true;          // X bracing between the struts
    bool colliders = true;

    void PrepareGeometry(IGraphicsProvider* provider);
    void OnDestroy() override;

    BridgeParts::Part BuildGeometry() const;

private:
    void Clear();

    uint64_t m_signature = 0;
    std::vector<uint64_t> m_children;
};
}
