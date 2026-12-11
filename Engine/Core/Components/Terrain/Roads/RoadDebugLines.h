#pragma once

#include "Core/Components/Component.h"
#include <cstdint>

class IGraphicsProvider;

namespace Engine::Components
{
class TerrainManager;

// Debugging aid (captures, ENGINE_DEBUG_ROADS=1; GameBackendCapture --debug-roads):
// every road's published path (its trail centre line) drawn as a flat unlit
// ribbon over it, coloured by stretch: at grade white, deck blue, open cut
// orange, covered (tunnel) red, gap magenta. Covered stretches are drawn at
// the ground over them, so a tunnel's course shows through the city. A runtime
// object under its TerrainManager's (holding the ribbon mesh), rebuilt when the roads change; never saved.
class RoadDebugLines final : public Engine::Core::Component
{
public:
    RoadDebugLines();
    bool RequiresUpdate() const override { return false; }

    float width = .6f;    // metres across the ribbon
    float lift = .6f;     // metres over the road (or the ground over a tunnel)

    // Called each frame before drawing (SceneFramePreparation).
    void PrepareGeometry(IGraphicsProvider* provider, TerrainManager& manager);
    void OnDestroy() override;
    // Whether the debug setting is on (ENGINE_DEBUG_ROADS).
    static bool Enabled();

private:
    void Clear();
    uint64_t m_signature = 0;     // built for
    uint64_t m_seen = 0;          // last seen, and when it last changed
    double m_seenAt = 0.0;
    uint64_t m_object = 0;
};
}
