#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Terrain/Data/TerrainSurfaceSample.h"
#include "Core/Components/Terrain/Volume/TerrainField.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Graphics/IGraphicsTexture.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <vector>

// Trails as scene data (TerrainTrails.h): publishers, the shaded and carved
// networks, and the renderer's texture.
namespace Engine::Components
{
namespace
{
// Pause after the last trail edit before carved cells reload: dragging a
// control point publishes every frame.
constexpr auto CarveSettle = std::chrono::milliseconds(400);

uint64_t CarveKey(const std::shared_ptr<const TerrainTrailNetwork>& network)
{
    return network && !network->Empty() ? network->Signature() : 0ull;
}
}

std::shared_ptr<const TerrainTrailNetwork> TerrainManager::TrailState::Live()
{
    if (dirty)
    {
        std::vector<TerrainTrail> trails;
        trails.reserve(sources.size());
        indexOf.clear();
        for (const auto& [key, source] : sources)
        {
            indexOf[key] = static_cast<int>(trails.size());
            trails.push_back(source);
        }
        // ENGINE_TRAIL_DUMP=<file>: the trails as published (points, widths,
        // road surfaces), for RoadSystemTests ROAD_TRAIL_DUMP to rebuild this
        // exact network on the CPU (TerrainTrailNetwork::Evaluate) and compare
        // it with the shader.
        if (const char* dump = std::getenv("ENGINE_TRAIL_DUMP"))
            if (FILE* file = std::fopen(dump, "w"))
            {
                std::fprintf(file, "radius %.9g\n", junctionRadius);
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
        TerrainTrailNetwork::DeriveCutCrossings(trails, groundAt, crossing);
        live = TerrainTrailNetwork::Build(std::move(trails), junctionRadius);
        dirty = false;
    }
    return live;
}

std::shared_ptr<const TerrainTrailNetwork> TerrainManager::GetTrails() const
{
    std::lock_guard lock(m_trailState->mutex);
    // While the editor restores a scene over many frames, the roads arrive a
    // few per frame: the last network stands until the restore ends (each
    // frame rebuilt the network, curbs and road kits for the roads so far,
    // and the city's 3,000 roads took the editor tens of minutes; 2026-12-03).
    const auto* scene = Owner ? Owner->GetScene() : nullptr;
    if (m_trailState->dirty && scene && scene->IsIncrementalRestoreActive())
    {
        if (m_trailState->live) return m_trailState->live;
        static const auto empty = TerrainTrailNetwork::Build({});
        return empty;
    }
    if (auto live = m_trailState->Live()) return live;
    static const auto empty = TerrainTrailNetwork::Build({});
    return empty;
}

int TerrainManager::GetTrailIndex(uint64_t key) const
{
    std::lock_guard lock(m_trailState->mutex);
    const auto* scene = Owner ? Owner->GetScene() : nullptr;
    if (!(m_trailState->dirty && scene && scene->IsIncrementalRestoreActive()))
        m_trailState->Live();   // the index is built with the network (as GetTrails holds it while restoring)
    const auto found = m_trailState->indexOf.find(key);
    return found == m_trailState->indexOf.end() ? -1 : found->second;
}

void TerrainManager::SetTrail(uint64_t key, TerrainTrail trail)
{
    {
        std::lock_guard lock(m_trailState->mutex);
        m_trailState->sources[key] = std::move(trail);
    }
    TrailsChanged();
}

void TerrainManager::SetCutCrossing(const TerrainTrailNetwork::CutCrossing& settings)
{
    // The seed ground (what the streets stand on), read through the field as it stands.
    const auto field = PeekTerrainField();
    bool changed;
    {
        std::lock_guard lock(m_trailState->mutex);
        auto& current = m_trailState->crossing;
        changed = current.headroom != settings.headroom || current.slab != settings.slab ||
            current.wallReach != settings.wallReach || (field && !m_trailState->groundAt);
        current = settings;
        if (field && !m_trailState->groundAt)
            m_trailState->groundAt = [field](float x, float z) -> std::optional<float> {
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
        changed = changed && !m_trailState->sources.empty();
    }
    if (changed) TrailsChanged();
}

void TerrainManager::SetTrailWatcher(uint64_t key, std::function<void()> watcher)
{
    if (watcher) m_trailWatchers[key] = std::move(watcher);
    else m_trailWatchers.erase(key);
}

void TerrainManager::SetRoadJunctionRadius(float radius)
{
    radius = std::max(radius, 0.f);
    if (radius == m_roadJunctionRadius) return;
    m_roadJunctionRadius = radius;
    bool any;
    {
        std::lock_guard lock(m_trailState->mutex);
        m_trailState->junctionRadius = radius;
        any = !m_trailState->sources.empty();
    }
    if (any) TrailsChanged();
}

void TerrainManager::RemoveTrail(uint64_t key)
{
    bool erased;
    {
        std::lock_guard lock(m_trailState->mutex);
        erased = m_trailState->sources.erase(key) > 0;
    }
    if (erased) TrailsChanged();
}

void TerrainManager::TrailsChanged()
{
    {
        std::lock_guard lock(m_trailState->mutex);
        m_trailState->dirty = true;
    }
    // Nothing built yet: carve from the start, no reload needed (applied by
    // FlushTrailCarving before any cell is built, so a burst of publishers
    // builds the network once).
    if (m_loaded.empty()) m_trailCarveNow = true;
    else
    {
        m_trailCarvePending = true;
        m_trailChangedAt = std::chrono::steady_clock::now();
    }
}

void TerrainManager::FlushTrailCarving()
{
    if (!m_trailCarveNow) return;
    m_trailCarveNow = false;
    if (m_loaded.empty()) ApplyTrailCarving();
    else
    {
        m_trailCarvePending = true;
        m_trailChangedAt = std::chrono::steady_clock::now();
    }
}

void TerrainManager::ApplyTrailCarving()
{
    m_trailCarvePending = false;
    m_trailCarveNow = false;
    std::shared_ptr<const TerrainTrailNetwork> previous, next;
    {
        std::lock_guard lock(m_trailState->mutex);
        previous = m_trailState->carved;
        next = m_trailState->Live();
    }
    if (CarveKey(previous) == CarveKey(next)) return;
    // Cells the old or new carve reaches reload. Unloaded before the switch,
    // so a cell's sculpt edit is saved against the carve it was made on.
    InvalidatePrepared();
    const double spanX = double(cellsX) * cellWidth, spanZ = double(cellsY) * cellDepth;
    std::vector<Cell> reload;
    for (const auto& [cell, terrain] : m_loaded)
    {
        if (!m_proceduralCells.count(cell)) continue;
        const glm::vec2 low(float(cell.first * spanX), float(cell.second * spanZ));
        const glm::vec2 high(float((cell.first + 1) * spanX), float((cell.second + 1) * spanZ));
        if ((previous && previous->CarvesArea(low, high)) || (next && next->CarvesArea(low, high)))
            reload.push_back(cell);
    }
    for (const Cell cell : reload) UnloadCell(cell);
    {
        std::lock_guard lock(m_trailState->mutex);
        m_trailState->carved = next;
    }
    // Cached cells were built with the old carve.
    m_cacheSignature = m_baseCacheSignature ^ CarveKey(next);
}

void TerrainManager::UpdateTrailCarving()
{
    // The editor restoring a scene: carve once its roads are all in.
    if (const auto* scene = Owner ? Owner->GetScene() : nullptr; scene && scene->IsIncrementalRestoreActive()) return;
    FlushTrailCarving();
    if (m_trailCarvePending && std::chrono::steady_clock::now() - m_trailChangedAt >= CarveSettle)
        ApplyTrailCarving();
}

TerrainManager::TrailGpuData TerrainManager::GetTrailGpuData(IGraphicsProvider* provider)
{
    const auto network = GetTrails();
    if (network == m_trailTextureNetwork && provider == m_trailTextureProvider &&
        m_farPalette.farColors == m_trailTexturePalette)
        return m_trailGpu;
    m_trailTextureNetwork = network;
    m_trailTexturePalette = m_farPalette.farColors;
    m_trailTextureProvider = provider;
    m_trailTexture.reset();
    m_trailGpu = {};
    if (network->Empty() || !provider) return m_trailGpu;
    auto* factory = provider->GetTextureFactory();
    if (!factory) return m_trailGpu;
    const auto layout = network->PackGpu(m_farPalette.farColors.data(), m_farPalette.farColors.size());
    m_trailTexture = factory->CreateTexture2D(layout.width, layout.height,
        reinterpret_cast<const uint8_t*>(layout.texels.data()), 1,
        Engine::Graphics::GraphicsTextureFormat::Rgba32Float, false);
    if (!m_trailTexture) return m_trailGpu;
    m_trailGpu.texture = m_trailTexture.get();
    m_trailGpu.grid = layout.grid;
    m_trailGpu.keys = layout.keys;
    return m_trailGpu;
}
}
