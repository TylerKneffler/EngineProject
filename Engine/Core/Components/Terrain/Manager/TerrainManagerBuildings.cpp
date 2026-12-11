#include "Core/Components/Terrain/TerrainManager.h"

#include "Core/Components/Buildings/BuildingArchive.h"
#include "Core/Components/Buildings/BuildingAssembly.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"

#include <filesystem>
#include <fstream>

// Assembled buildings streamed with the cells (TerrainManager::buildingArchive): a cell's
// BuildingAssembly objects are made when it loads and go with it when it unloads. In the
// editor a cell whose buildings changed (moved, edited, added under the cell, deleted) writes
// them to its .buildings file in the cell data directory, which wins over the archive.
namespace Engine::Components
{
namespace
{
uint64_t HashText(const std::string& text)
{
    uint64_t hash = 1469598103934665603ull;
    for (const unsigned char c : text) hash = (hash ^ c) * 1099511628211ull;
    return hash;
}
}

std::shared_ptr<const BuildingArchive> TerrainManager::GetBuildingArchive() const
{
    if (buildingArchive.empty()) return nullptr;
    if (m_buildingArchiveOpened != buildingArchive)
    {
        m_buildingArchiveOpened = buildingArchive;
        m_buildingArchive = BuildingArchive::Open(Engine::Components::Mesh::ResolveFilePath(buildingArchive));
        if (m_buildingArchive)
        {
            const auto& header = m_buildingArchive->GetHeader();
            if (header.cellsX != cellsX || header.cellsY != cellsY ||
                header.cellWidth != cellWidth || header.cellDepth != cellDepth)
                m_buildingArchive.reset();   // filed for another grid
        }
    }
    return m_buildingArchive;
}

std::string TerrainManager::GetBuildingFilePath(Cell cell) const
{
    return cellDataDirectory.empty() ? std::string{} :
        (std::filesystem::path(cellDataDirectory) /
            (std::to_string(cell.first) + "_" + std::to_string(cell.second) + ".buildings")).string();
}

bool TerrainManager::GetSavedCellBuildings(Cell cell, JsonValue& records) const
{
    records = JsonValue::MakeArray();
    if (const auto found = m_cellBuildings.find(cell); found != m_cellBuildings.end())
    {
        records = found->second;
        return records.ArraySize() > 0;
    }
    const std::string path = GetBuildingFilePath(cell);
    std::error_code error;
    if (!path.empty() && std::filesystem::exists(path, error))
    {
        try
        {
            const JsonValue file = Engine::Serialization::AssetParseFile(path);
            if (file["buildings"].IsArray())
            {
                records = file["buildings"];
                m_cellBuildings[cell] = records;
                return records.ArraySize() > 0;
            }
        }
        catch (...) {}
    }
    const auto archive = GetBuildingArchive();
    return archive && archive->ReadCellJson(cell, records) && records.ArraySize() > 0;
}

bool TerrainManager::FarStandInsReplaced(const Terrain& terrain) const
{
    // The cell's buildings (RestoreCellBuildings: children of the cell object) have built
    // their draws; a cell with none has nothing to wait for.
    if (!terrain.Owner) return false;
    auto* scene = terrain.Owner->GetScene();
    const uint64_t revision = scene ? scene->GetComponentRevision<BuildingAssembly>() : 0;
    if (m_cellBuildingLists.size() > 4096) m_cellBuildingLists.clear();   // unloaded cells' entries
    auto& list = m_cellBuildingLists[terrain.Owner];
    if (!scene || list.revision != revision)
    {
        list.revision = revision;
        list.buildings.clear();
        for (const auto* child : terrain.Owner->Children)
            if (const auto* building = child ? child->GetComponent<BuildingAssembly>() : nullptr)
                list.buildings.emplace_back(child, building);
    }
    for (const auto& [child, building] : list.buildings)
        if (child->IsEnabledInHierarchy() && !building->IsBuilt()) return false;
    return true;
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

bool TerrainManager::CellBuildingsBuilt(Cell cell) const
{
    const auto* terrain = GetLoadedCell(cell.first, cell.second);
    return terrain && FarStandInsReplaced(*terrain);
}

TerrainManager::JsonValue TerrainManager::CollectCellBuildings(const Engine::Core::Object& cellObject)
{
    JsonValue records = JsonValue::MakeArray();
    for (const auto* child : cellObject.Children)
    {
        const auto* building = child ? child->GetComponent<BuildingAssembly>() : nullptr;
        if (!building) continue;
        BuildingArchive::Record record;
        record.name = child->name;
        record.position = glm::vec3(child->transform.position);
        record.yaw = child->transform.rotation.y;
        record.pitch = child->transform.rotation.x;
        record.roll = child->transform.rotation.z;
        record.building = building->Serialize();
        records.Push(record.ToJson());
    }
    return records;
}

void TerrainManager::RestoreCellBuildings(Cell cell, Engine::Core::Object& cellObject)
{
    auto* scene = cellObject.GetScene();
    m_buildingBaseline.erase(cell);
    if (!scene) return;
    JsonValue records;
    if (GetSavedCellBuildings(cell, records))
        for (size_t i = 0; i < records.ArraySize(); ++i)
        {
            BuildingArchive::Record record;
            if (!BuildingArchive::Record::FromJson(records.ArrayAt(i), record)) continue;
            auto* child = scene->AddObject(record.name);
            child->runtimeOnly = true;
            scene->SetParentLocal(child, &cellObject);
            child->transform.position = glm::dvec3(record.position);
            child->transform.rotation = {record.pitch, record.yaw, record.roll};
            auto* building = child->AddComponent<BuildingAssembly>();
            building->Deserialize(record.building);
            building->OnAfterDeserialize(scene->GetGraphicsProvider());
        }
    // What it loaded with, to tell an edit at unload or save (the editor's only).
    if (!scene->HasStarted())
        m_buildingBaseline[cell] = HashText(Engine::Serialization::JsonWriteCompact(CollectCellBuildings(cellObject)));
}

bool TerrainManager::SaveCellBuildings(Cell cell, const Engine::Core::Object& cellObject) const
{
    const auto* scene = cellObject.GetScene();
    if (!scene || scene->HasStarted()) return false;   // play writes none
    const auto baseline = m_buildingBaseline.find(cell);
    if (baseline == m_buildingBaseline.end()) return false;
    const JsonValue records = CollectCellBuildings(cellObject);
    const uint64_t hash = HashText(Engine::Serialization::JsonWriteCompact(records));
    if (hash == baseline->second) return false;
    m_cellBuildings[cell] = records;   // what the cell loads with next, file or not
    baseline->second = hash;
    const std::string path = GetBuildingFilePath(cell);
    if (path.empty()) return true;   // no cell data directory: this session only
    JsonValue file = JsonValue::MakeObject();
    file.Set("buildings", records);
    std::error_code error;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), error);
    const std::string temporary = path + ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        const std::string bytes = Engine::Serialization::AssetWriteBinary(file);
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!out) return false;
    }
    std::filesystem::rename(temporary, path, error);
    if (error)
    {
        error.clear();
        std::filesystem::remove(path, error);
        error.clear();
        std::filesystem::rename(temporary, path, error);
        if (error) { std::filesystem::remove(temporary, error); return false; }
    }
    return true;
}
}
