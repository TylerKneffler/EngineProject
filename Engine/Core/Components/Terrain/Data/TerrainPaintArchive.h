#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// A map's baked material paint: every cell's layer weights and lushness per
// grid vertex, as if the whole map had been painted by hand. The terrain
// loads it as its paint (Terrain::weights / lushness); nothing repaints the
// ground by rules at runtime, and hand paint (a cell's .terrainedit) goes on
// top of it.
//   u64 magic "TRNRPNTA", u32 version 1, i32 extent, i32 cellsX, i32 cellsY,
//   u32 layer count,
//   (2 extent + 1)^2 cell entries, rows of cells along +z from (-extent,
//     -extent): u64 offset, u32 stored bytes, u32 raw bytes (0: no paint),
//   the cell blocks (zlib), raw: one plane per layer, then lushness, each
//     (cellsX + 1) * (cellsY + 1) u8 values (value / 255), rows along +z.
namespace Engine::Components
{
// How a terrain's paint layers change (the TerrainManager inspector's
// add, remove and reorder): new layer i takes old layer sourceOf[i] (-1: a
// new, empty layer). Old layers no new one takes are removed: at each vertex
// their weight goes to the layers left there in proportion (renormalized),
// or to fallbackLayer (a new index) where none is left. Lushness is not a
// layer and never changes.
struct TerrainLayerRemap
{
    size_t oldCount = 0;
    std::vector<int> sourceOf;
    int fallbackLayer = 0;
    size_t NewCount() const { return sourceOf.size(); }
    // The new index of an old layer; -1 when it is removed.
    int NewIndexOf(int oldLayer) const;
    bool Valid() const;
    // Layer `from` moved to position `to`, the others keeping their order.
    static TerrainLayerRemap Move(size_t count, size_t from, size_t to);
    // Layer `layer` removed; fallback: the new index for vertices it covered alone.
    static TerrainLayerRemap Remove(size_t count, size_t layer, int fallback);
    // An empty layer appended.
    static TerrainLayerRemap Append(size_t count);
    // One vertex: `in` holds inCount weights (missing ones count as 0), `out`
    // receives NewCount(). Weights no layer was removed from are copied as
    // they are.
    void Apply(const float* in, size_t inCount, float* out) const;
    // The same on 8-bit weights (the archive's planes), totals kept.
    void Apply(const uint8_t* in, size_t inCount, uint8_t* out) const;
};

class TerrainPaintArchive
{
public:
    using Cell = std::pair<int, int>;
    struct Header
    {
        int extent = 0, cellsX = 32, cellsY = 32, layers = 1;
    };
    // A cell's paint: `layers` weights per vertex (vertex-major) and one
    // lushness per vertex. False: the cell has none.
    using CellPaint = std::function<bool(Cell, std::vector<float>& weights, std::vector<float>& lushness)>;

    // Writes an archive; `cellPaint` runs on worker threads (it must be
    // thread-safe). progress (optional, on the calling thread) receives cells
    // done and total.
    static bool Write(const std::string& path, const Header& header, const CellPaint& cellPaint,
        const std::function<void(size_t, size_t)>& progress = {});

    // Rewrites `input` with its layers remapped (one block per cell, on worker
    // threads, lushness untouched) into `output`, which may be `input`: the
    // file is written beside it and renamed over it only when complete, so a
    // cancel (`cancel` set) or a failure leaves `output` as it was. progress
    // (optional, on the calling thread) receives cells done and total. False
    // with `error` set when the archive is unreadable, its layer count is not
    // remap.oldCount, or the write fails or is cancelled.
    static bool Remap(const std::string& input, const std::string& output, const TerrainLayerRemap& remap,
        const std::atomic<bool>* cancel = nullptr, const std::function<void(size_t, size_t)>& progress = {},
        std::string* error = nullptr);
    // Remaps the paint of a cell's sparse edit (.terrainedit, see
    // TerrainManager::SaveEdit): every weight entry, written to a temporary
    // file and renamed over the original, with the new layer count (readers
    // refuse a count that is not the terrain's). Heights and lushness stay.
    // False when unreadable or not written (the file is then unchanged).
    static bool RemapEditFile(const std::string& path, int cellsX, int cellsY, const TerrainLayerRemap& remap);

    // Opens one for reading; null when missing or malformed.
    static std::shared_ptr<const TerrainPaintArchive> Open(const std::string& path);
    const Header& GetHeader() const { return m_header; }
    bool Covers(Cell cell) const;
    // A cell's paint (weights renormalized per vertex). Thread-safe.
    bool ReadCell(Cell cell, std::vector<float>& weights, std::vector<float>& lushness) const;
    // Changes whenever the file does (size and write time).
    uint64_t Signature() const { return m_signature; }

private:
    std::string m_path;
    Header m_header;
    struct Entry { uint64_t offset = 0; uint32_t stored = 0, raw = 0; };
    std::vector<Entry> m_entries;
    uint64_t m_signature = 0;
};
}
