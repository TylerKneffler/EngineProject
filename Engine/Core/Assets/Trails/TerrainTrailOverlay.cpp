#include "Trails/TerrainTrailOverlay.h"

#include "Core/Components/Terrain/Data/TerrainSurfaceSample.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Terrain/Volume/TerrainField.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Graphics/IGraphicsTexture.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

namespace Engine::Components
{
namespace
{
struct OverlayRegistration
{
    OverlayRegistration()
    {
        TerrainGroundOverlay::Register(
            [](TerrainManager& manager) { return std::make_unique<TerrainTrailOverlay>(manager); });
    }
} registration;

std::shared_ptr<const TerrainTrailNetwork> EmptyNetwork()
{
    static const auto empty = TerrainTrailNetwork::Build({});
    return empty;
}
}

TerrainTrailOverlay* TerrainTrailOverlay::Of(const TerrainManager* manager)
{
    // The only overlay this project registers.
    return manager ? static_cast<TerrainTrailOverlay*>(manager->GetGroundOverlay()) : nullptr;
}

std::shared_ptr<const TerrainTrailNetwork> TerrainTrailOverlay::Network(const TerrainManager& manager)
{
    const auto* overlay = Of(&manager);
    return overlay ? overlay->GetTrails() : EmptyNetwork();
}

std::shared_ptr<const TerrainTrailNetwork> TerrainTrailOverlay::Live() const
{
    if (m_dirty)
    {
        std::vector<TerrainTrail> trails;
        trails.reserve(m_sources.size());
        m_indexOf.clear();
        for (const auto& [key, source] : m_sources)
        {
            m_indexOf[key] = static_cast<int>(trails.size());
            trails.push_back(source);
        }
        // ENGINE_TRAIL_DUMP=<file>: the trails as published (points, widths,
        // road surfaces), for RoadSystemTests ROAD_TRAIL_DUMP to rebuild this
        // exact network on the CPU (TerrainTrailNetwork::Evaluate) and compare
        // it with the shader.
        if (const char* dump = std::getenv("ENGINE_TRAIL_DUMP"))
            if (FILE* file = std::fopen(dump, "w"))
            {
                std::fprintf(file, "radius %.9g\n", m_junctionRadius);
                for (const auto& t : trails)
                {
                    std::fprintf(file, "T %.9g %.9g %.9g %.9g %d %u %.9g %.9g %d %zu", t.core, t.edge, t.strength, t.depth,
                        t.layer, t.crossableLayers, t.sidewalkLeft, t.sidewalkRight, t.sidewalkLayer, t.points.size());
                    for (const auto& p : t.points) std::fprintf(file, " %.9g %.9g", p.x, p.y);
                    std::fprintf(file, " %zu", t.sidewalkSpans.size());
                    for (const auto& s : t.sidewalkSpans) std::fprintf(file, " %.9g %.9g %.9g %.9g", s.from, s.to, s.left, s.right);
                    if (const auto* r = t.road.get())
                    {
                        std::fprintf(file, " R %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %d %d %.9g %.9g %.9g %.9g %.9g %.9g %.9g %d %zu",
                            r->halfWidth0, r->halfWidth1, r->forward0.x, r->forward0.y, r->forward1.x, r->forward1.y,
                            r->backward0.x, r->backward0.y, r->backward1.x, r->backward1.y, r->dash, r->gap,
                            int(r->crosswalks), int(r->stopLines), r->crosswalkOffset, r->crosswalkDepth, r->barWidth,
                            r->barSpacing, r->stopGap, r->stopWidth, r->wear, int(r->curbs), r->lines.size());
                        for (const auto& l : r->lines)
                            std::fprintf(file, " %.9g %.9g %.9g %d %d", l.offset0, l.offset1, l.width, int(l.dashed), int(l.yellow));
                    }
                    else std::fprintf(file, " N");
                    std::fprintf(file, "\n");
                }
                std::fclose(file);
            }
        TerrainTrailNetwork::DeriveCutCrossings(trails, m_groundAt, m_crossing);
        m_live = TerrainTrailNetwork::Build(std::move(trails), m_junctionRadius);
        m_dirty = false;
    }
    return m_live;
}

bool TerrainTrailOverlay::Held() const
{
    // While the editor restores a scene over many frames, the roads arrive a
    // few per frame: the last network stands until the restore ends (each
    // frame rebuilt the network, curbs and road kits for the roads so far,
    // and the city's 3,000 roads took the editor tens of minutes; 2026-12-03).
    const auto* scene = m_manager.Owner ? m_manager.Owner->GetScene() : nullptr;
    return m_dirty && scene && scene->IsIncrementalRestoreActive();
}

std::shared_ptr<const TerrainTrailNetwork> TerrainTrailOverlay::GetTrails() const
{
    std::lock_guard lock(m_mutex);
    const auto network = Held() ? m_live : Live();
    return network ? network : EmptyNetwork();
}

int TerrainTrailOverlay::GetTrailIndex(uint64_t key) const
{
    std::lock_guard lock(m_mutex);
    if (!Held()) Live();   // the index is built with the network
    const auto found = m_indexOf.find(key);
    return found == m_indexOf.end() ? -1 : found->second;
}

void TerrainTrailOverlay::SetTrail(uint64_t key, TerrainTrail trail)
{
    {
        std::lock_guard lock(m_mutex);
        m_sources[key] = std::move(trail);
    }
    Changed();
}

void TerrainTrailOverlay::RemoveTrail(uint64_t key)
{
    bool erased;
    {
        std::lock_guard lock(m_mutex);
        erased = m_sources.erase(key) > 0;
    }
    if (erased) Changed();
}

void TerrainTrailOverlay::SetCutCrossing(const TerrainTrailNetwork::CutCrossing& settings)
{
    // The seed ground (what the streets stand on), read through the field as it stands.
    const auto field = m_manager.PeekTerrainField();
    bool changed;
    {
        std::lock_guard lock(m_mutex);
        changed = m_crossing.headroom != settings.headroom || m_crossing.slab != settings.slab ||
            m_crossing.wallReach != settings.wallReach || (field && !m_groundAt);
        m_crossing = settings;
        if (field && !m_groundAt)
            m_groundAt = [field](float x, float z) -> std::optional<float> {
                const auto cell = field->CellAt(x, z);
                std::vector<float> heights;
                const auto& layout = field->Layout();
                float height = 0.f;
                if (!field->ReadSeedHeights(cell, heights) || !SampleTerrainSurface(heights, layout.cellsX,
                        layout.cellsY, layout.cellWidth, layout.cellDepth, x - cell.first * layout.SpanX(),
                        z - cell.second * layout.SpanZ(), height))
                    return std::nullopt;
                return height;
            };
        changed = changed && !m_sources.empty();
    }
    if (changed) Changed();
}

void TerrainTrailOverlay::SetRoadJunctionRadius(float radius)
{
    radius = std::max(radius, 0.f);
    bool any;
    {
        std::lock_guard lock(m_mutex);
        if (radius == m_junctionRadius) return;
        m_junctionRadius = radius;
        any = !m_sources.empty();
    }
    if (any) Changed();
}

void TerrainTrailOverlay::SetTrailWatcher(uint64_t key, std::function<void()> watcher)
{
    if (watcher) m_watchers[key] = std::move(watcher);
    else m_watchers.erase(key);
}

void TerrainTrailOverlay::UpdateEditor()
{
    // Trail objects follow their moved points (a copy: a watcher may change
    // the trails, never the watchers).
    const auto watchers = m_watchers;
    for (const auto& [key, watcher] : watchers) watcher();
}

void TerrainTrailOverlay::Changed()
{
    {
        std::lock_guard lock(m_mutex);
        m_dirty = true;
    }
    m_manager.GroundOverlayChanged();
}

std::shared_ptr<const TerrainGroundCarve> TerrainTrailOverlay::Carve()
{
    std::lock_guard lock(m_mutex);
    const auto network = Live();
    return network && !network->Empty() ? network : nullptr;
}

TerrainGroundOverlay::DistanceField TerrainTrailOverlay::Distance() const
{
    const auto network = GetTrails();
    if (network->Empty()) return {};
    return [network](float x, float z) { return network->Distance(x, z); };
}

TerrainGroundOverlay::GpuData TerrainTrailOverlay::Gpu(Engine::Graphics::IGraphicsProvider* provider)
{
    const auto network = GetTrails();
    const auto& palette = m_manager.GetFarLayerColors();
    if (network == m_textureNetwork && provider == m_textureProvider && palette == m_texturePalette) return m_gpu;
    m_textureNetwork = network;
    m_texturePalette = palette;
    m_textureProvider = provider;
    m_texture.reset();
    m_gpu = {};
    if (network->Empty() || !provider) return m_gpu;
    auto* factory = provider->GetTextureFactory();
    if (!factory) return m_gpu;
    const auto layout = network->PackGpu(palette.data(), palette.size());
    m_texture = factory->CreateTexture2D(layout.width, layout.height,
        reinterpret_cast<const uint8_t*>(layout.texels.data()), 1,
        Engine::Graphics::GraphicsTextureFormat::Rgba32Float, false);
    if (!m_texture) return m_gpu;
    m_gpu.texture = m_texture.get();
    m_gpu.grid = layout.grid;
    m_gpu.keys = layout.keys;
    return m_gpu;
}
}
