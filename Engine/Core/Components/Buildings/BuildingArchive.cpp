#include "Core/Components/Buildings/BuildingArchive.h"

#include <miniz.h>
#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace Engine::Components
{
namespace
{
constexpr uint64_t Magic = 0x4843524147444c42ull;   // BLDGARCH
constexpr uint32_t Version = 1;

template<class T> void WriteValue(std::ofstream& out, const T& value)
{
    out.write(reinterpret_cast<const char*>(&value), sizeof(T));
}
template<class T> bool ReadValue(std::ifstream& in, T& value)
{
    return static_cast<bool>(in.read(reinterpret_cast<char*>(&value), sizeof(T)));
}
}

BuildingArchive::JsonValue BuildingArchive::Record::ToJson() const
{
    JsonValue at = JsonValue::MakeArray(3);
    at.Push(JsonValue(position.x)).Push(JsonValue(position.y)).Push(JsonValue(position.z));
    JsonValue out = JsonValue::MakeObject();
    out.Set("name", JsonValue(name)).Set("position", std::move(at)).Set("yaw", JsonValue(yaw));
    if (pitch != 0.f) out.Set("pitch", JsonValue(pitch));
    if (roll != 0.f) out.Set("roll", JsonValue(roll));
    out.Set("building", building);
    return out;
}

glm::mat4 BuildingArchive::Record::Matrix() const
{
    // As Transform::ComposeLocalMatrix: translate, then z, y, x.
    glm::mat4 matrix = glm::translate(glm::mat4(1.f), position);
    if (roll != 0.f) matrix = glm::rotate(matrix, roll, glm::vec3(0.f, 0.f, 1.f));
    matrix = glm::rotate(matrix, yaw, glm::vec3(0.f, 1.f, 0.f));
    if (pitch != 0.f) matrix = glm::rotate(matrix, pitch, glm::vec3(1.f, 0.f, 0.f));
    return matrix;
}

bool BuildingArchive::Record::FromJson(const JsonValue& value, Record& record)
{
    if (!value.IsObject() || !value["building"].IsObject()) return false;
    const auto& at = value["position"];
    if (!at.IsArray() || at.ArraySize() != 3) return false;
    record.name = value["name"].IsString() ? value["name"].AsString() : std::string("Building");
    record.position = {at.ArrayAt(0).AsFloat(), at.ArrayAt(1).AsFloat(), at.ArrayAt(2).AsFloat()};
    record.yaw = value["yaw"].IsNumber() ? value["yaw"].AsFloat() : 0.f;
    record.pitch = value["pitch"].IsNumber() ? value["pitch"].AsFloat() : 0.f;
    record.roll = value["roll"].IsNumber() ? value["roll"].AsFloat() : 0.f;
    record.building = value["building"];
    return std::isfinite(record.position.x) && std::isfinite(record.position.y) &&
        std::isfinite(record.position.z) && std::isfinite(record.yaw) && std::isfinite(record.pitch) &&
        std::isfinite(record.roll);
}

bool BuildingArchive::Write(const std::string& path, const Header& header,
    const std::function<std::vector<Record>(Cell)>& cellRecords)
{
    if (header.extent < 0 || header.cellsX < 1 || header.cellsY < 1) return false;
    const size_t side = size_t(header.extent) * 2 + 1;
    std::vector<std::vector<uint8_t>> blocks(side * side);
    std::vector<Entry> entries(side * side);
    for (int z = -header.extent; z <= header.extent; ++z)
        for (int x = -header.extent; x <= header.extent; ++x)
        {
            const size_t index = size_t(z + header.extent) * side + size_t(x + header.extent);
            const auto records = cellRecords ? cellRecords({x, z}) : std::vector<Record>{};
            if (records.empty()) continue;
            JsonValue list = JsonValue::MakeArray(records.size());
            for (const auto& record : records) list.Push(record.ToJson());
            const std::string raw = Engine::Serialization::JsonWriteCompact(list);
            mz_ulong length = mz_compressBound(mz_ulong(raw.size()));
            blocks[index].resize(length);
            if (mz_compress2(blocks[index].data(), &length, reinterpret_cast<const unsigned char*>(raw.data()),
                    mz_ulong(raw.size()), 9) != MZ_OK)
                return false;
            blocks[index].resize(length);
            entries[index].stored = uint32_t(length);
            entries[index].raw = uint32_t(raw.size());
        }
    uint64_t offset = 8 + 4 + 4 * 3 + 4 * 2 + uint64_t(side * side) * 16;
    for (size_t i = 0; i < entries.size(); ++i)
        if (entries[i].stored)
        {
            entries[i].offset = offset;
            offset += entries[i].stored;
        }
    std::error_code error;
    const std::filesystem::path target(path);
    if (target.has_parent_path()) std::filesystem::create_directories(target.parent_path(), error);
    const std::string temporary = path + ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        WriteValue(out, Magic);
        WriteValue(out, Version);
        WriteValue(out, int32_t(header.extent));
        WriteValue(out, int32_t(header.cellsX));
        WriteValue(out, int32_t(header.cellsY));
        WriteValue(out, header.cellWidth);
        WriteValue(out, header.cellDepth);
        for (const auto& entry : entries)
        {
            WriteValue(out, entry.offset);
            WriteValue(out, entry.stored);
            WriteValue(out, entry.raw);
        }
        for (const auto& block : blocks)
            if (!block.empty()) out.write(reinterpret_cast<const char*>(block.data()), std::streamsize(block.size()));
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

std::shared_ptr<const BuildingArchive> BuildingArchive::Open(const std::string& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) return nullptr;
    auto archive = std::make_shared<BuildingArchive>();
    archive->m_path = path;
    uint64_t magic = 0;
    uint32_t version = 0;
    int32_t extent = 0, cellsX = 0, cellsY = 0;
    auto& h = archive->m_header;
    if (!ReadValue(in, magic) || magic != Magic || !ReadValue(in, version) || version != Version ||
        !ReadValue(in, extent) || extent < 0 || extent > 4096 || !ReadValue(in, cellsX) || cellsX < 1 ||
        !ReadValue(in, cellsY) || cellsY < 1 || !ReadValue(in, h.cellWidth) || !(h.cellWidth > 0.f) ||
        !ReadValue(in, h.cellDepth) || !(h.cellDepth > 0.f))
        return nullptr;
    h.extent = extent; h.cellsX = cellsX; h.cellsY = cellsY;
    const size_t side = size_t(extent) * 2 + 1;
    archive->m_entries.resize(side * side);
    for (auto& entry : archive->m_entries)
    {
        if (!ReadValue(in, entry.offset) || !ReadValue(in, entry.stored) || !ReadValue(in, entry.raw)) return nullptr;
        if (entry.stored) ++archive->m_cellsWithBuildings;
    }
    return archive;
}

bool BuildingArchive::Covers(Cell cell) const
{
    return std::abs(cell.first) <= m_header.extent && std::abs(cell.second) <= m_header.extent;
}

bool BuildingArchive::ReadCellJson(Cell cell, JsonValue& records) const
{
    records = JsonValue::MakeArray();
    if (!Covers(cell)) return false;
    const size_t side = size_t(m_header.extent) * 2 + 1;
    const Entry& entry = m_entries[size_t(cell.second + m_header.extent) * side + size_t(cell.first + m_header.extent)];
    if (!entry.stored) return true;
    std::vector<uint8_t> stored(entry.stored);
    std::string raw(entry.raw, '\0');
    {
        std::ifstream in(m_path, std::ios::binary);
        if (!in) return false;
        in.seekg(std::streamoff(entry.offset));
        if (!in.read(reinterpret_cast<char*>(stored.data()), entry.stored)) return false;
    }
    mz_ulong length = entry.raw;
    if (mz_uncompress(reinterpret_cast<unsigned char*>(raw.data()), &length, stored.data(), entry.stored) != MZ_OK ||
        length != entry.raw)
        return false;
    try { records = Engine::Serialization::JsonParse(raw); }
    catch (...) { records = JsonValue::MakeArray(); return false; }
    return records.IsArray();
}

bool BuildingArchive::ReadCell(Cell cell, std::vector<Record>& records) const
{
    records.clear();
    JsonValue list;
    if (!ReadCellJson(cell, list)) return false;
    records.reserve(list.ArraySize());
    for (size_t i = 0; i < list.ArraySize(); ++i)
    {
        Record record;
        if (Record::FromJson(list.ArrayAt(i), record)) records.push_back(std::move(record));
    }
    return true;
}
}
