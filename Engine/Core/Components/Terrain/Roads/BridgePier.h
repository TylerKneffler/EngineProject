#pragma once

#include "Core/Components/Component.h"
#include <glm/glm.hpp>
#include <cstdint>
#include <string>
#include <vector>

class IGraphicsProvider;

namespace Engine::Components
{
class TerrainManager;

// A bridge pier (.md/bridges_plan.md phase 2): an ordinary object a person
// places, moves or deletes by hand under a road's deck (Road::decks,
// RoadDecks). It builds its own column to fit: from below the ground at its
// position up to the deck's underside above it (the deck's top less the
// terrain's RoadDecks slab and girders), as wide as the deck there, turned
// across the road (alignToRoad) or by the object's own rotation. Moving it,
// or changing the deck, refits it. A runtime child mesh with a static mesh
// collider; nothing but the settings is saved.
//
// Styles:
//   Hammerhead  one column under a cap beam widening to the deck's width
//               (highway overpasses and viaducts);
//   Bent        two columns under a cap beam across the deck;
//   River       a masonry pier with pointed cutwaters at both ends, its long
//               side across the road (the water flows along it), battered.
class BridgePier final : public Engine::Core::Component
{
public:
    BridgePier();
    bool RequiresUpdate() const override { return false; }

    std::string style = "Hammerhead";
    // Object holding the TerrainManager; empty: the scene's first.
    std::string terrainObjectName;
    std::string material = "Engine/Core/Assets/City/Manhattan/Materials/curb_concrete.material";
    float columnWidth = 1.6f;   // across the road (a column, or a river pier's thickness along it: 4x)
    float columnDepth = 1.2f;   // along the road
    float capDepth = 1.4f;      // the cap beam's height
    float capInset = .5f;       // metres the cap stops short of the deck's edges
    float bury = 1.f;           // below the ground
    bool alignToRoad = true;    // across the road below; else the object's rotation
    bool colliders = true;

    // Called each frame before drawing (SceneFramePreparation).
    void PrepareGeometry(IGraphicsProvider* provider);
    void OnDestroy() override;

    // Why nothing is built (no deck above, ground not loaded); empty when built.
    const std::string& GetStatus() const { return m_status; }

    // The pier's triangles (three positions each) in its frame: x across the
    // road (+ right), y up from the ground, z along it; the deck's underside
    // at `underside` over the ground, its edges at -left and +right.
    std::vector<glm::vec3> BuildGeometry(float underside, float left, float right) const;

private:
    TerrainManager* ResolveManager() const;
    void Clear();

    // ResolveManager's last result (the manager's object id) and the name it was found by.
    mutable uint64_t m_managerObject = 0;
    mutable std::string m_managerName;
    uint64_t m_signature = 0;
    // "ground not loaded": the signature then and the loaded cells' revision (retried when it changes).
    uint64_t m_groundWaitSignature = 0, m_groundWaitRevision = 0;
    uint64_t m_child = 0;
    std::string m_status;
};
}
