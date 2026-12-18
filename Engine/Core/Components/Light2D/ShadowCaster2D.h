#pragma once

#include "Core/Components/Component.h"
#include "Core/Components/PropertyMacros.h"
#include <glm/glm.hpp>
#include <cstdint>
#include <string>
#include <vector>

namespace Engine::Components
{
// Blocks Light2D lights that cast shadows. Its outline is the object's Collider2D shape (a tilemap
// collider: the painted cells' outline), or without one its sprite's rectangle.
class ShadowCaster2D : public Engine::Core::Component
{
public:
    ShadowCaster2D();

    // Off: the object's own sprite or tilemap is not shadowed by its own outline (a wall's face stays lit).
    PROPERTY(Inspector, EditAnywhere, Category = "Shadow Caster 2D")
    bool selfShadows = false;

    // The outline in world space as segments (x0, y0, x1, y1).
    void CollectSegments(std::vector<glm::vec4>& segments);
    // Where the outline came from: "collider (Tilemap)", "sprite rectangle" or "nothing".
    std::string SourceName() const { return m_source; }
    size_t SegmentCount() const { return m_local.size(); }

private:
    void RebuildLocal();
    std::vector<glm::vec4> m_local;   // in the object's space
    uint64_t m_signature = 0;
    std::string m_source = "nothing";
};
}
