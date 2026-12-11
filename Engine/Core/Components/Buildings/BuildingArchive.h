#pragma once

#include "Core/Serialization/Json.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// A map's assembled buildings, filed by terrain cell, so the TerrainManager makes each cell's
// BuildingAssembly objects when the cell loads and drops them when it unloads (the city's tens
// of thousands of buildings never all exist at once). A building is its settings, not its
// modules: the engine assembles it.
//   u64 magic "BLDGARCH", u32 version 1, i32 extent, i32 cellsX, i32 cellsY, f32 cellWidth,
//   f32 cellDepth, (2 extent + 1)^2 cell entries, rows of cells along +z from (-extent,
//   -extent): u64 offset, u32 stored bytes, u32 raw bytes (0: no buildings), then the cell
//   blocks: zlib of compact JSON text, an array of records
//     {"name", "position": [x, y, z] (cell-local), "yaw" (radians, about +y),
//      "pitch", "roll" (radians, about x and z; optional: a leaning building),
//      "building": {BuildingAssembly's serialized fields}}.
// TerrainManager::buildingArchive names one; a cell's own .buildings file (an editor edit,
// in the cell data directory) wins over its archive block.
namespace Engine::Components
{
class BuildingArchive
{
public:
    using Cell = std::pair<int, int>;
    using JsonValue = Engine::Serialization::JsonValue;
    struct Header
    {
        int extent = 0, cellsX = 32, cellsY = 32;
        float cellWidth = 1.f, cellDepth = 1.f;
    };
    struct Record
    {
        std::string name;
        glm::vec3 position{0.f};   // cell-local
        float yaw = 0.f;           // radians
        // A building off the vertical (leaning, toppled onto another): its object's rotation
        // about x and z (radians; Transform: Rz Ry Rx, so `pitch` tips it about its own front
        // edge, +: out over the street in front). Written only when not 0.
        float pitch = 0.f, roll = 0.f;
        // The record's frame in its cell (the object's local matrix without scale).
        glm::mat4 Matrix() const;
        JsonValue building;        // BuildingAssembly::Serialize()
        JsonValue ToJson() const;
        static bool FromJson(const JsonValue& value, Record& record);
    };

    // Writes one; cellRecords is asked for each cell in file order.
    static bool Write(const std::string& path, const Header& header,
        const std::function<std::vector<Record>(Cell)>& cellRecords);
    // Opens one for reading; null when missing or malformed.
    static std::shared_ptr<const BuildingArchive> Open(const std::string& path);
    const Header& GetHeader() const { return m_header; }
    bool Covers(Cell cell) const;
    // A cell's records. Thread-safe.
    bool ReadCell(Cell cell, std::vector<Record>& records) const;
    // The same as their JSON array (as a cell's .buildings file keeps them).
    bool ReadCellJson(Cell cell, JsonValue& records) const;
    // Cells with buildings.
    size_t CellsWithBuildings() const { return m_cellsWithBuildings; }

private:
    std::string m_path;
    Header m_header;
    struct Entry { uint64_t offset = 0; uint32_t stored = 0, raw = 0; };
    std::vector<Entry> m_entries;
    size_t m_cellsWithBuildings = 0;
};
}
