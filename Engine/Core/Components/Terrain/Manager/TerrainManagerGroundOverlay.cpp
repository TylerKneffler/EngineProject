#include "Core/Components/Terrain/TerrainManager.h"

#include "Core/EngineExtensions.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"

#include <stdexcept>
#include <vector>

// A project's ground overlay (TerrainGroundOverlay.h): its carve applied to
// the procedural cells, following edits.
namespace Engine::Components
{
namespace
{
// Pause after the last edit before carved cells reload: dragging a control
// point changes the overlay every frame.
constexpr auto CarveSettle = std::chrono::milliseconds(400);

uint64_t CarveKey(const std::shared_ptr<const TerrainGroundCarve>& carve)
{
    return carve ? carve->Signature() : 0ull;
}

TerrainGroundOverlay::Factory& OverlayFactory()
{
    static TerrainGroundOverlay::Factory factory;
    return factory;
}
}

void TerrainGroundOverlay::Register(Factory factory)
{
    // One texture slot and one shader include: a second overlay would hide the first.
    if (OverlayFactory()) throw std::logic_error("A terrain ground overlay is already registered");
    OverlayFactory() = std::move(factory);
}

std::unique_ptr<TerrainGroundOverlay> TerrainGroundOverlay::Create(TerrainManager& manager)
{
    EngineExtensions::EnsureRegistered();
    return OverlayFactory() ? OverlayFactory()(manager) : nullptr;
}

std::shared_ptr<const TerrainGroundCarve> TerrainManager::GroundCarveState::Get() const
{
    std::lock_guard lock(mutex);
    return applied;
}

TerrainGroundOverlay::DistanceField TerrainManager::GetGroundOverlayDistance() const
{
    return m_groundOverlay ? m_groundOverlay->Distance() : TerrainGroundOverlay::DistanceField{};
}

void TerrainManager::GroundOverlayChanged()
{
    // Nothing built yet: carve from the start, no reload needed (applied by
    // FlushGroundCarving before any cell is built, so a burst of changes
    // builds the carve once).
    if (m_loaded.empty()) m_groundCarveNow = true;
    else
    {
        m_groundCarvePending = true;
        m_groundChangedAt = std::chrono::steady_clock::now();
    }
}

void TerrainManager::FlushGroundCarving()
{
    if (!m_groundCarveNow) return;
    m_groundCarveNow = false;
    if (m_loaded.empty()) ApplyGroundCarving();
    else
    {
        m_groundCarvePending = true;
        m_groundChangedAt = std::chrono::steady_clock::now();
    }
}

void TerrainManager::ApplyGroundCarving()
{
    m_groundCarvePending = false;
    m_groundCarveNow = false;
    const auto previous = m_groundCarve->Get();
    const auto next = m_groundOverlay ? m_groundOverlay->Carve() : nullptr;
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
        std::lock_guard lock(m_groundCarve->mutex);
        m_groundCarve->applied = next;
    }
    // Cached cells were built with the old carve.
    m_cacheSignature = m_baseCacheSignature ^ CarveKey(next);
}

void TerrainManager::UpdateGroundCarving()
{
    // The editor restoring a scene: carve once all of the overlay's objects are in.
    if (const auto* scene = Owner ? Owner->GetScene() : nullptr; scene && scene->IsIncrementalRestoreActive()) return;
    FlushGroundCarving();
    if (m_groundCarvePending && std::chrono::steady_clock::now() - m_groundChangedAt >= CarveSettle)
        ApplyGroundCarving();
}
}
