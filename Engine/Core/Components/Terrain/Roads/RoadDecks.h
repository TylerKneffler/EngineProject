#pragma once

#include "Core/Components/Component.h"
#include "Core/Components/Terrain/Roads/TerrainTrails.h"
#include <glm/glm.hpp>
#include <cstdint>
#include <string>
#include <vector>

class IGraphicsProvider;

namespace Engine::Components
{
class TerrainManager;

// Bridge decks (.md/bridges_plan.md phase 1): the stretches of a
// TerrainManager's roads that leave the ground (TerrainTrail::decks, a Road's
// Decks) drawn as a deck: an asphalt roadbed at the road's own heights
// (TerrainTrail::heights), raised sidewalks over its W lanes, a parapet at
// each edge and a slab under it on girders, with mesh colliders. Rebuilt
// when the roads or these settings change. The roadbed draws the road's
// markings (Material::roadMarkings on its material). Piers are placed objects
// of their own.
class RoadDecks final : public Engine::Core::Component
{
public:
    RoadDecks();
    bool RequiresUpdate() const override { return false; }

    // Object holding the TerrainManager; empty: this object's, else the scene's first.
    std::string terrainObjectName;
    std::string surfaceMaterial = "Engine/Core/Assets/Roads/Materials/deck_asphalt.material";
    std::string structureMaterial = "Engine/Core/Assets/City/Manhattan/Materials/curb_concrete.material";
    float thickness = 1.2f;        // slab under the roadbed, metres
    float parapetHeight = 1.05f;   // above the sidewalk (or the roadbed without one)
    float parapetWidth = .4f;
    // Metres from each deck end over which the parapets rise from nothing to parapetHeight (a deck
    // starting at grade: no wall at the road's entrance); 0: full height to the ends.
    float parapetLead = 0.f;
    float sidewalkRaise = .18f;    // a sidewalk's top above the roadbed
    float step = 4.f;              // metres between cross-sections (and at the road's points)
    int girders = 5;               // beams under the slab, spread across it (0: none)
    float girderDepth = 1.3f;      // below the slab
    float girderWidth = .45f;
    // Decks shorter than this are slabs without girders (a street over a cut).
    float girderMinSpan = 25.f;
    bool colliders = true;

    // Called each frame before drawing (SceneFramePreparation).
    void PrepareGeometry(IGraphicsProvider* provider);
    void OnDestroy() override;

    // Deck pieces built (one per deck stretch), for tools and tests.
    size_t GetDeckCount() const { return m_deckCount; }

    // A deck's geometry (manager space): triangles of the asphalt top and of
    // the structure (sidewalks, parapets, slab, ends), three positions each.
    struct Geometry
    {
        std::vector<glm::vec3> surface, structure;
        // Per surface vertex: its road-space position (metres along the
        // road from its first point, metres across it, + right looking
        // along), where the roadbed draws the road's markings.
        std::vector<glm::vec2> surfaceRoad;
    };
    // The deck over [deck.from, deck.to] of a road (a trail with a road
    // surface and heights); empty when it has neither.
    Geometry BuildDeck(const TerrainTrail& trail, float length, const TerrainTrail::DeckSpan& deck) const;

private:
    TerrainManager* ResolveManager() const;
    void Clear();

    uint64_t m_networkSignature = 0;
    uint64_t m_settingsSignature = 0;
    std::vector<uint64_t> m_objects;
    size_t m_deckCount = 0;
};
}
