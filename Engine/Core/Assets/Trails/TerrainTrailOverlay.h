#pragma once

#include "Core/Components/Terrain/TerrainGroundOverlay.h"
#include "Trails/TerrainTrails.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>

namespace Engine::Graphics { class IGraphicsProvider; class IGraphicsTexture; }

namespace Engine::Components
{
class TerrainManager;

// A terrain's trails and roads: polylines that scene objects publish, keyed
// by the publisher (TerrainTrail scripts: a SplinePath per trail object,
// drawn at startup and whenever its points move). The network is shaded per
// pixel on every terrain level (ObjectGroundOverlay.hlsli), carved into
// procedural cells as they build, and ground cover and placement rules keep
// off it. Not serialized: the trail objects are. Every TerrainManager has one.
class TerrainTrailOverlay final : public TerrainGroundOverlay
{
public:
    explicit TerrainTrailOverlay(TerrainManager& manager) : m_manager(manager) {}

    // A manager's trails (null for a null manager).
    static TerrainTrailOverlay* Of(const TerrainManager* manager);
    // A manager's current network: never null, safe to call and keep on any
    // thread. Loops should take it once rather than ask per sample.
    static std::shared_ptr<const TerrainTrailNetwork> Network(const TerrainManager& manager);

    void SetTrail(uint64_t key, TerrainTrail trail);
    void RemoveTrail(uint64_t key);
    // Called every editor frame, where scripts get no Update: a publisher
    // checks its points there and republishes on change.
    void SetTrailWatcher(uint64_t key, std::function<void()> watcher);
    void RemoveTrailWatcher(uint64_t key) { m_watchers.erase(key); }
    // The curb radius of road junction corners: the network fills the
    // roadbed out to it (TerrainTrailNetwork::Build). Set by what
    // draws this manager's curbs; 3 m without one.
    void SetRoadJunctionRadius(float radius);
    // How roads crossing another road's open cut are resolved (set by what builds the cuts;
    // TerrainTrailNetwork::DeriveCutCrossings): bridged or ended at the cut.
    void SetCutCrossing(const TerrainTrailNetwork::CutCrossing& settings);
    std::shared_ptr<const TerrainTrailNetwork> GetTrails() const;
    // The index in GetTrails()'s network of the trail published under a key
    // (-1: none). The network lists the trails in their keys' order.
    int GetTrailIndex(uint64_t key) const;

    std::shared_ptr<const TerrainGroundCarve> Carve() override;
    DistanceField Distance() const override;
    // The network as an RGBA32F texture (TerrainTrailNetwork::PackGpu).
    GpuData Gpu(Engine::Graphics::IGraphicsProvider* provider) override;
    void UpdateEditor() override;

private:
    // Marks the network for rebuild and tells the manager.
    void Changed();
    // Under m_mutex: the network, built from the sources if one changed. Built
    // on first read after a change (a city starts thousands of Road
    // publishers; building per SetTrail was quadratic).
    std::shared_ptr<const TerrainTrailNetwork> Live() const;
    // Under m_mutex: changed, but the editor is not to rebuild it yet.
    bool Held() const;

    TerrainManager& m_manager;
    mutable std::mutex m_mutex;
    std::map<uint64_t, TerrainTrail> m_sources;
    float m_junctionRadius = 3.f;
    // Crossings of open cuts derived before each build (the seed ground's height).
    TerrainTrailNetwork::CutCrossing m_crossing;
    std::function<std::optional<float>(float x, float z)> m_groundAt;
    mutable std::shared_ptr<const TerrainTrailNetwork> m_live;
    mutable std::unordered_map<uint64_t, int> m_indexOf;   // each source key's trail in m_live
    mutable bool m_dirty = false;

    std::map<uint64_t, std::function<void()>> m_watchers;
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> m_texture;
    Engine::Graphics::IGraphicsProvider* m_textureProvider = nullptr;
    std::shared_ptr<const TerrainTrailNetwork> m_textureNetwork;
    std::array<glm::vec3, 6> m_texturePalette{};
    GpuData m_gpu;
};
}
