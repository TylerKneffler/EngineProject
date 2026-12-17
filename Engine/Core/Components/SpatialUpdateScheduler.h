#pragma once
#include "Core/Components/SpatialUpdate.h"
#include <unordered_set>
#include <vector>

namespace Engine::Scene { class Scene; }

namespace Engine::Components
{
// Ticks the scene's SpatialUpdate components whose region holds their viewer.
class SpatialUpdateScheduler
{
    struct Entry { SpatialUpdate* source; uint64_t revision; SpatialUpdateRegion region; };
    std::vector<Entry> m_entries;
    std::unordered_set<SpatialUpdate*> m_active;
    uint64_t m_structure=UINT64_MAX;
    uint64_t m_poll=0;
    Rendering::RenderSpatialIndex m_index;
public:
    size_t activeCount=0, dormantCount=0;
    // Dormant entries' revisions are checked one in DormantPollStride a frame
    // (active ones every frame): a dormant field's region only decides when
    // it wakes, a few frames late at worst.
    static constexpr uint64_t DormantPollStride=16;
    bool Tick(Engine::Scene::Scene& scene,bool editor);
};
}
