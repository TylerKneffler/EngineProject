#include "Core/Components/Terrain/Data/TerrainPaintArchive.h"
#include "Core/Components/Terrain/Data/TerrainHeightArchive.h"

#include <miniz.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <thread>

namespace Engine::Components
{
namespace
{
constexpr uint64_t Magic = 0x41544e50524e5254ull; // TRNRPNTA
constexpr uint32_t Version = 1;

template<class T> void WriteValue(std::ofstream& out, const T& value)
{
    out.write(reinterpret_cast<const char*>(&value), sizeof(T));
}
template<class T> bool ReadValue(std::ifstream& in, T& value)
{
    return static_cast<bool>(in.read(reinterpret_cast<char*>(&value), sizeof(T)));
}
uint8_t Quantize(float value)
{
    return static_cast<uint8_t>(std::clamp(std::lround(value * 255.f), 0l, 255l));
}
// Moves a finished temporary file over its target. A reader may hold the
// target open for a moment (streaming workers read cells from it), which
// Windows refuses to replace: retried for a while before giving up.
bool ReplaceFile(const std::string& temporary, const std::string& target)
{
    std::error_code error;
    for (int attempt = 0; attempt < 100; ++attempt)
    {
        error.clear();
        std::filesystem::rename(temporary, target, error);
        if (!error) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return false;
}
}

int TerrainLayerRemap::NewIndexOf(int oldLayer) const
{
    for (size_t i = 0; i < sourceOf.size(); ++i)
        if (sourceOf[i] == oldLayer) return int(i);
    return -1;
}

bool TerrainLayerRemap::Valid() const
{
    if (sourceOf.empty() || fallbackLayer < 0 || size_t(fallbackLayer) >= sourceOf.size()) return false;
    std::vector<bool> used(oldCount, false);
    for (const int source : sourceOf)
    {
        if (source < 0) continue;
        if (size_t(source) >= oldCount || used[size_t(source)]) return false;
        used[size_t(source)] = true;
    }
    return true;
}

TerrainLayerRemap TerrainLayerRemap::Move(size_t count, size_t from, size_t to)
{
    TerrainLayerRemap remap;
    remap.oldCount = count;
    for (size_t i = 0; i < count; ++i) remap.sourceOf.push_back(int(i));
    if (from < count && to < count)
    {
        remap.sourceOf.erase(remap.sourceOf.begin() + std::ptrdiff_t(from));
        remap.sourceOf.insert(remap.sourceOf.begin() + std::ptrdiff_t(to), int(from));
    }
    return remap;
}

TerrainLayerRemap TerrainLayerRemap::Remove(size_t count, size_t layer, int fallback)
{
    TerrainLayerRemap remap;
    remap.oldCount = count;
    for (size_t i = 0; i < count; ++i)
        if (i != layer) remap.sourceOf.push_back(int(i));
    remap.fallbackLayer = remap.sourceOf.empty() ? 0
        : std::clamp(fallback, 0, int(remap.sourceOf.size()) - 1);
    return remap;
}

TerrainLayerRemap TerrainLayerRemap::Append(size_t count)
{
    TerrainLayerRemap remap;
    remap.oldCount = count;
    for (size_t i = 0; i < count; ++i) remap.sourceOf.push_back(int(i));
    remap.sourceOf.push_back(-1);
    return remap;
}

void TerrainLayerRemap::Apply(const float* in, size_t inCount, float* out) const
{
    const auto at = [&](int layer) { return layer >= 0 && size_t(layer) < inCount ? in[layer] : 0.f; };
    float kept = 0.f, removed = 0.f;
    for (size_t i = 0; i < NewCount(); ++i) kept += out[i] = at(sourceOf[i]);
    for (size_t layer = 0; layer < inCount; ++layer)
        if (NewIndexOf(int(layer)) < 0) removed += std::max(in[layer], 0.f);
    if (removed <= 0.f) return;
    if (kept > 0.f)
    {
        const float scale = (kept + removed) / kept;
        for (size_t i = 0; i < NewCount(); ++i) out[i] *= scale;
    }
    else if (size_t(fallbackLayer) < NewCount())
        out[fallbackLayer] = removed;
}

void TerrainLayerRemap::Apply(const uint8_t* in, size_t inCount, uint8_t* out) const
{
    const auto at = [&](int layer) { return layer >= 0 && size_t(layer) < inCount ? in[layer] : uint8_t(0); };
    int kept = 0, removed = 0;
    for (size_t i = 0; i < NewCount(); ++i) kept += out[i] = at(sourceOf[i]);
    for (size_t layer = 0; layer < inCount; ++layer)
        if (NewIndexOf(int(layer)) < 0) removed += in[layer];
    if (removed <= 0) return;
    const int total = std::min(kept + removed, 255 * int(NewCount()));
    if (kept > 0)
        for (size_t i = 0; i < NewCount(); ++i)
            out[i] = uint8_t(std::clamp(int(std::lround(double(out[i]) * total / kept)), 0, 255));
    else if (size_t(fallbackLayer) < NewCount())
        out[fallbackLayer] = uint8_t(std::min(total, 255));
}

bool TerrainPaintArchive::Remap(const std::string& input, const std::string& output, const TerrainLayerRemap& remap,
    const std::atomic<bool>* cancel, const std::function<void(size_t, size_t)>& progress, std::string* error)
{
    const auto fail = [&](const std::string& why) { if (error) *error = why; return false; };
    if (!remap.Valid() || remap.NewCount() > 255) return fail("invalid layer change");
    const auto archive = Open(input);
    if (!archive) return fail("cannot read the paint archive " + input);
    const Header& header = archive->m_header;
    if (size_t(header.layers) != remap.oldCount)
        return fail("the paint archive has " + std::to_string(header.layers) + " layers, the terrain " +
            std::to_string(remap.oldCount));
    const size_t cellCount = archive->m_entries.size();
    const size_t vertices = size_t(header.cellsX + 1) * (header.cellsY + 1);
    const size_t oldLayers = remap.oldCount, newLayers = remap.NewCount();
    std::vector<std::vector<uint8_t>> blocks(cellCount);
    std::vector<uint32_t> rawSizes(cellCount, 0);
    std::atomic<size_t> next{0}, done{0};
    std::atomic<bool> failed{false};
    const auto stopped = [&] { return failed.load() || (cancel && cancel->load()); };
    const auto work = [&]
    {
        std::ifstream in(input, std::ios::binary);
        if (!in) { failed = true; return; }
        std::vector<uint8_t> stored, raw, remapped;
        std::vector<uint8_t> vertexIn(oldLayers), vertexOut(newLayers);
        for (size_t index = next++; index < cellCount && !stopped(); index = next++)
        {
            const Entry& entry = archive->m_entries[index];
            if (entry.stored)
            {
                stored.resize(entry.stored);
                raw.resize(entry.raw);
                in.seekg(std::streamoff(entry.offset));
                mz_ulong length = entry.raw;
                if (!in.read(reinterpret_cast<char*>(stored.data()), entry.stored) ||
                    mz_uncompress(raw.data(), &length, stored.data(), entry.stored) != MZ_OK ||
                    length != entry.raw || raw.size() != vertices * (oldLayers + 1))
                { failed = true; break; }
                remapped.assign(vertices * (newLayers + 1), 0);
                for (size_t v = 0; v < vertices; ++v)
                {
                    for (size_t layer = 0; layer < oldLayers; ++layer) vertexIn[layer] = raw[layer * vertices + v];
                    remap.Apply(vertexIn.data(), oldLayers, vertexOut.data());
                    for (size_t layer = 0; layer < newLayers; ++layer) remapped[layer * vertices + v] = vertexOut[layer];
                    remapped[newLayers * vertices + v] = raw[oldLayers * vertices + v];   // lushness
                }
                length = mz_compressBound(mz_ulong(remapped.size()));
                auto& block = blocks[index];
                block.resize(length);
                if (mz_compress2(block.data(), &length, remapped.data(), mz_ulong(remapped.size()), 9) != MZ_OK)
                { failed = true; break; }
                block.resize(length);
                rawSizes[index] = uint32_t(remapped.size());
            }
            ++done;
        }
    };
    const unsigned threads = std::max(1u, std::min(8u, std::thread::hardware_concurrency()));
    std::vector<std::thread> pool;
    for (unsigned t = 1; t < threads; ++t) pool.emplace_back(work);
    if (progress)
    {
        std::thread own(work);
        size_t reported = SIZE_MAX;
        while (done < cellCount && !stopped())
        {
            if (done != reported) progress(reported = done, cellCount);
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        own.join();
    }
    else
        work();
    for (auto& thread : pool) thread.join();
    if (cancel && cancel->load()) return fail("cancelled");
    if (failed) return fail("the paint archive could not be read or compressed");

    const std::string temporary = output + ".remap.tmp";
    std::error_code fsError;
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out) return fail("cannot write " + temporary);
        WriteValue(out, Magic); WriteValue(out, Version);
        WriteValue(out, int32_t(header.extent)); WriteValue(out, int32_t(header.cellsX));
        WriteValue(out, int32_t(header.cellsY)); WriteValue(out, uint32_t(newLayers));
        uint64_t offset = uint64_t(out.tellp()) + cellCount * (sizeof(uint64_t) + 2 * sizeof(uint32_t));
        for (size_t i = 0; i < cellCount; ++i)
        {
            WriteValue(out, blocks[i].empty() ? uint64_t(0) : offset);
            WriteValue(out, uint32_t(blocks[i].size()));
            WriteValue(out, rawSizes[i]);
            offset += blocks[i].size();
        }
        for (const auto& block : blocks)
            out.write(reinterpret_cast<const char*>(block.data()), std::streamsize(block.size()));
        out.close();
        if (!out) { std::filesystem::remove(temporary, fsError); return fail("cannot write " + temporary); }
    }
    if ((cancel && cancel->load()) || !ReplaceFile(temporary, output))
    {
        std::filesystem::remove(temporary, fsError);
        return fail(cancel && cancel->load() ? "cancelled" : "cannot replace " + output);
    }
    if (progress) progress(cellCount, cellCount);
    return true;
}

bool TerrainPaintArchive::RemapEditFile(const std::string& path, int cellsX, int cellsY,
    const TerrainLayerRemap& remap)
{
    if (!remap.Valid()) return false;
    TerrainHeightArchive::EditEntries edits;
    if (!TerrainHeightArchive::ReadEditEntries(path, cellsX, cellsY, edits)) return false;
    const uint32_t newLayers = uint32_t(remap.NewCount());
    std::vector<float> out(newLayers);
    std::string bytes;
    const auto put = [&](const auto& value) {
        bytes.append(reinterpret_cast<const char*>(&value), sizeof(value));
    };
    // Version 4 (TerrainManager::SaveEdit): heights, weights, lushness.
    put(uint64_t(0x31544944454e5254ull)); put(uint32_t(4));
    put(uint32_t(cellsX)); put(uint32_t(cellsY)); put(newLayers);
    put(uint32_t(edits.heights.size())); put(uint32_t(edits.weights.size()));
    for (const auto& [index, height] : edits.heights) { put(index); put(height); }
    for (const auto& [index, weights] : edits.weights)
    {
        remap.Apply(weights.data(), weights.size(), out.data());
        put(index);
        for (const float weight : out) put(weight);
    }
    put(uint32_t(edits.lushness.size()));
    for (const auto& [index, value] : edits.lushness) { put(index); put(value); }
    const std::string temporary = path + ".remap.tmp";
    std::error_code error;
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        if (!file) return false;
        file.write(bytes.data(), std::streamsize(bytes.size()));
        file.close();
        if (!file) { std::filesystem::remove(temporary, error); return false; }
    }
    if (ReplaceFile(temporary, path)) return true;
    std::filesystem::remove(temporary, error);
    return false;
}

bool TerrainPaintArchive::Write(const std::string& path, const Header& header, const CellPaint& cellPaint,
    const std::function<void(size_t, size_t)>& progress)
{
    if (header.extent < 0 || header.cellsX < 1 || header.cellsY < 1 || header.layers < 1 || header.layers > 255)
        return false;
    const int side = header.extent * 2 + 1;
    const size_t cellCount = size_t(side) * side;
    const size_t vertices = size_t(header.cellsX + 1) * (header.cellsY + 1);
    const size_t layers = size_t(header.layers);
    std::vector<std::vector<uint8_t>> blocks(cellCount);
    std::vector<uint32_t> rawSizes(cellCount, 0);
    std::atomic<size_t> next{0}, done{0};
    std::atomic<bool> failed{false};
    const auto work = [&]
    {
        std::vector<float> weights, lushness;
        std::vector<uint8_t> raw;
        for (size_t index = next++; index < cellCount && !failed; index = next++)
        {
            const Cell cell{int(index % side) - header.extent, int(index / side) - header.extent};
            weights.clear();
            lushness.clear();
            if (cellPaint(cell, weights, lushness) && weights.size() == vertices * layers)
            {
                raw.assign(vertices * (layers + 1), 0);
                for (size_t v = 0; v < vertices; ++v)
                {
                    for (size_t layer = 0; layer < layers; ++layer)
                        raw[layer * vertices + v] = Quantize(weights[v * layers + layer]);
                    raw[layers * vertices + v] = lushness.size() == vertices ? Quantize(lushness[v]) : 0;
                }
                mz_ulong length = mz_compressBound(mz_ulong(raw.size()));
                auto& block = blocks[index];
                block.resize(length);
                if (mz_compress2(block.data(), &length, raw.data(), mz_ulong(raw.size()), 9) != MZ_OK)
                    failed = true;
                block.resize(length);
                rawSizes[index] = uint32_t(raw.size());
            }
            ++done;
        }
    };
    const unsigned threads = std::max(1u, std::thread::hardware_concurrency());
    std::vector<std::thread> pool;
    for (unsigned t = 1; t < threads; ++t) pool.emplace_back(work);
    if (progress)
    {
        // The calling thread reports while the workers run.
        std::thread own(work);
        size_t reported = SIZE_MAX;
        while (done < cellCount && !failed)
        {
            if (done != reported) progress(reported = done, cellCount);
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
        own.join();
    }
    else
        work();
    for (auto& thread : pool) thread.join();
    if (failed) return false;
    if (progress) progress(cellCount, cellCount);

    std::error_code error;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), error);
    const std::string temporary = path + ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        WriteValue(out, Magic); WriteValue(out, Version);
        WriteValue(out, int32_t(header.extent)); WriteValue(out, int32_t(header.cellsX));
        WriteValue(out, int32_t(header.cellsY)); WriteValue(out, uint32_t(header.layers));
        uint64_t offset = uint64_t(out.tellp()) + cellCount * (sizeof(uint64_t) + 2 * sizeof(uint32_t));
        for (size_t i = 0; i < cellCount; ++i)
        {
            WriteValue(out, blocks[i].empty() ? uint64_t(0) : offset);
            WriteValue(out, uint32_t(blocks[i].size()));
            WriteValue(out, rawSizes[i]);
            offset += blocks[i].size();
        }
        for (const auto& block : blocks)
            out.write(reinterpret_cast<const char*>(block.data()), std::streamsize(block.size()));
        if (!out) return false;
    }
    std::filesystem::rename(temporary, path, error);
    if (error)
    {
        error.clear();
        std::filesystem::remove(path, error);
        error.clear();
        std::filesystem::rename(temporary, path, error);
    }
    return !error;
}

std::shared_ptr<const TerrainPaintArchive> TerrainPaintArchive::Open(const std::string& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) return nullptr;
    auto archive = std::make_shared<TerrainPaintArchive>();
    archive->m_path = path;
    uint64_t magic = 0;
    uint32_t version = 0, layers = 0;
    int32_t extent = 0, cellsX = 0, cellsY = 0;
    if (!ReadValue(in, magic) || magic != Magic || !ReadValue(in, version) || version != Version ||
        !ReadValue(in, extent) || extent < 0 || extent > 4096 || !ReadValue(in, cellsX) || cellsX < 1 ||
        cellsX > 4096 || !ReadValue(in, cellsY) || cellsY < 1 || cellsY > 4096 || !ReadValue(in, layers) ||
        layers < 1 || layers > 255)
        return nullptr;
    archive->m_header = {extent, cellsX, cellsY, int(layers)};
    const size_t side = size_t(extent) * 2 + 1;
    archive->m_entries.resize(side * side);
    for (auto& entry : archive->m_entries)
        if (!ReadValue(in, entry.offset) || !ReadValue(in, entry.stored) || !ReadValue(in, entry.raw)) return nullptr;
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    const auto time = std::filesystem::last_write_time(path, error);
    archive->m_signature = (uint64_t(size) * 0x9e3779b97f4a7c15ull) ^
        uint64_t(time.time_since_epoch().count());
    const size_t raw = size_t(cellsX + 1) * (cellsY + 1) * (layers + 1);
    for (const auto& entry : archive->m_entries)
        if (entry.stored && (entry.offset + entry.stored > size || entry.raw != raw)) return nullptr;
    return archive;
}

bool TerrainPaintArchive::Covers(Cell cell) const
{
    return std::abs(cell.first) <= m_header.extent && std::abs(cell.second) <= m_header.extent;
}

bool TerrainPaintArchive::ReadCell(Cell cell, std::vector<float>& weights, std::vector<float>& lushness) const
{
    weights.clear();
    lushness.clear();
    if (!Covers(cell)) return false;
    const size_t side = size_t(m_header.extent) * 2 + 1;
    const Entry& entry = m_entries[size_t(cell.second + m_header.extent) * side + size_t(cell.first + m_header.extent)];
    if (!entry.stored) return false;
    std::vector<uint8_t> stored(entry.stored), raw(entry.raw);
    {
        std::ifstream in(m_path, std::ios::binary);
        if (!in) return false;
        in.seekg(std::streamoff(entry.offset));
        if (!in.read(reinterpret_cast<char*>(stored.data()), entry.stored)) return false;
    }
    mz_ulong length = entry.raw;
    if (mz_uncompress(raw.data(), &length, stored.data(), entry.stored) != MZ_OK || length != entry.raw)
        return false;
    const size_t vertices = size_t(m_header.cellsX + 1) * (m_header.cellsY + 1);
    const size_t layers = size_t(m_header.layers);
    weights.resize(vertices * layers);
    lushness.resize(vertices);
    for (size_t v = 0; v < vertices; ++v)
    {
        float sum = 0.f;
        for (size_t layer = 0; layer < layers; ++layer)
            sum += weights[v * layers + layer] = raw[layer * vertices + v] / 255.f;
        if (sum > 0.f)
            for (size_t layer = 0; layer < layers; ++layer) weights[v * layers + layer] /= sum;
        lushness[v] = raw[layers * vertices + v] / 255.f;
    }
    return true;
}
}
