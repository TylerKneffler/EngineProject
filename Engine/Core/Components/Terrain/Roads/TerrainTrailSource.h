#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

namespace Engine::Components
{
class TerrainManager;

// A component publishing a trail to a TerrainManager (the TerrainTrail and
// Road scripts): what components on the same object (RoadKit) need to find
// the trail in the manager's network without knowing the script.
class TerrainTrailSource
{
public:
    virtual ~TerrainTrailSource() = default;
    // The key the trail is published under (TerrainManager::SetTrail).
    virtual uint64_t GetTrailKey() const = 0;
    virtual TerrainManager* GetTrailManager() = 0;
    // The published centre line, in the manager's space.
    virtual const std::vector<glm::vec2>& GetTrailPolyline() const = 0;
    // Publishes again (a sibling changed what the trail carries).
    virtual void RepublishTrail() = 0;
};
}
