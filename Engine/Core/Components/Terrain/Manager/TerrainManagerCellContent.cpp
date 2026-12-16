#include "Core/Components/Terrain/TerrainCellContent.h"

#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/EngineExtensions.h"
#include "Core/Scene/Object.h"

#include <algorithm>

// Content a project streams with the cells (TerrainCellContent), and the far
// stand-ins it replaces.
namespace Engine::Components
{
namespace
{
std::vector<TerrainCellContent::Factory>& Factories()
{
    static std::vector<TerrainCellContent::Factory> factories;
    return factories;
}
}

void TerrainCellContent::Register(Factory factory)
{
    if (factory) Factories().push_back(std::move(factory));
}

std::vector<std::unique_ptr<TerrainCellContent>> TerrainCellContent::CreateAll(TerrainManager& manager)
{
    EngineExtensions::EnsureRegistered();
    std::vector<std::unique_ptr<TerrainCellContent>> content;
    for (const auto& factory : Factories())
        if (auto created = factory(manager)) content.push_back(std::move(created));
    return content;
}

void TerrainManager::RestoreCellContent(Cell cell, Engine::Core::Object& cellObject)
{
    for (const auto& content : m_cellContent) content->RestoreCell(cell, cellObject);
}

bool TerrainManager::SaveCellContent(Cell cell, const Engine::Core::Object& cellObject) const
{
    bool written = false;
    for (const auto& content : m_cellContent) written = content->SaveCell(cell, cellObject) || written;
    return written;
}

bool TerrainManager::FarStandInsReplaced(const Terrain& terrain) const
{
    // A cell whose content has nothing there has nothing to wait for.
    if (!terrain.Owner) return false;
    return std::all_of(m_cellContent.begin(), m_cellContent.end(),
        [&](const auto& content) { return content->IsCellBuilt(*terrain.Owner); });
}

void TerrainManager::SetFarStandInsCovered(Cell cell, bool covered)
{
    if (covered) m_farStandInsCovered.insert(cell);
    else m_farStandInsCovered.erase(cell);
}

bool TerrainManager::FarStandInsShown(Cell cell) const
{
    const auto found = m_farObjectCells.find(cell);
    return found != m_farObjectCells.end() && found->second.standIns && !m_farStandInsReleased.count(cell);
}

bool TerrainManager::CellContentBuilt(Cell cell) const
{
    const auto* terrain = GetLoadedCell(cell.first, cell.second);
    return terrain && FarStandInsReplaced(*terrain);
}
}
