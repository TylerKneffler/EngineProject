#include "Core/Components/Terrain/Volume/TerrainVolume.h"

#include <algorithm>
#include <array>
#include <climits>
#include <tuple>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <functional>
#include <unordered_map>

namespace Engine::Components
{
namespace
{
constexpr uint64_t Magic = 0x314c4f56524e5254ull; // "TRNRVOL1"

std::shared_ptr<const TerrainVolume> ReadVolume(const std::string& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) return nullptr;
    const std::vector<char> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    size_t at = 0;
    const auto read = [&](auto& value)
    {
        if (at + sizeof(value) > bytes.size()) return false;
        std::memcpy(&value, bytes.data() + at, sizeof(value));
        at += sizeof(value);
        return true;
    };
    uint64_t magic = 0;
    uint32_t version = 0;
    int32_t size[3] = {};
    float spacing = 0.f, origin[3] = {}, units = 0.f;
    if (!read(magic) || !read(version) || !read(size) || !read(spacing) || !read(origin) || !read(units))
        return nullptr;
    if (magic != Magic || (version != 1 && version != 2) || spacing <= 0.f || units <= 0.f)
        return nullptr;
    for (int32_t extent : size)
        if (extent < 2 || extent > 65536) return nullptr;
    auto volume = std::make_shared<TerrainVolume>();
    volume->sizeX = size[0]; volume->sizeY = size[1]; volume->sizeZ = size[2];
    volume->spacing = spacing;
    volume->origin = {origin[0], origin[1], origin[2]};
    volume->unitsPerMetre = units;
    if (version == 2)
    {
        uint32_t chunkSamples = 0;
        if (!read(chunkSamples) || chunkSamples < 4 || chunkSamples > 128) return nullptr;
        volume->chunkSamples = static_cast<int>(chunkSamples);
    }
    const int c = volume->chunkSamples;
    volume->chunksX = (size[0] + c - 1) / c;
    volume->chunksY = (size[1] + c - 1) / c;
    volume->chunksZ = (size[2] + c - 1) / c;
    const size_t chunkCount = static_cast<size_t>(volume->chunksX) * volume->chunksY * volume->chunksZ;
    if (chunkCount > (size_t(1) << 22)) return nullptr;
    volume->chunks.resize(chunkCount);
    const size_t perChunk = static_cast<size_t>(c) * c * c;
    if (version == 2)
    {
        for (auto& chunk : volume->chunks)
        {
            uint8_t kind = 0;
            if (!read(kind)) return nullptr;
            if (kind == 0) { if (!read(chunk.uniform)) return nullptr; continue; }
            if (kind != 1 || at + perChunk * sizeof(int16_t) > bytes.size()) return nullptr;
            chunk.samples.resize(perChunk);
            std::memcpy(chunk.samples.data(), bytes.data() + at, perChunk * sizeof(int16_t));
            at += perChunk * sizeof(int16_t);
        }
        return at == bytes.size() ? volume : nullptr;
    }
    // Version 1: dense; cut into chunks (uniform where every sample agrees).
    const size_t count = static_cast<size_t>(size[0]) * size[1] * size[2];
    if (at + count * sizeof(int16_t) != bytes.size()) return nullptr;
    const auto dense = [&](int x, int y, int z)
    {
        x = std::min(x, size[0] - 1); y = std::min(y, size[1] - 1); z = std::min(z, size[2] - 1);
        int16_t value = 0;
        std::memcpy(&value, bytes.data() + at +
            ((static_cast<size_t>(y) * size[2] + z) * size[0] + x) * sizeof(int16_t), sizeof(value));
        return value;
    };
    for (int cy = 0; cy < volume->chunksY; ++cy)
        for (int cz = 0; cz < volume->chunksZ; ++cz)
            for (int cx = 0; cx < volume->chunksX; ++cx)
            {
                auto& chunk = volume->chunks[(static_cast<size_t>(cy) * volume->chunksZ + cz) * volume->chunksX + cx];
                chunk.samples.resize(perChunk);
                bool uniform = true;
                for (int y = 0; y < c; ++y)
                    for (int z = 0; z < c; ++z)
                        for (int x = 0; x < c; ++x)
                        {
                            const int16_t value = dense(cx * c + x, cy * c + y, cz * c + z);
                            chunk.samples[(static_cast<size_t>(y) * c + z) * c + x] = value;
                            uniform = uniform && value == chunk.samples[0];
                        }
                if (uniform) { chunk.uniform = chunk.samples[0]; chunk.samples.clear(); }
            }
    return volume;
}
}

float TerrainVolume::At(int x, int y, int z) const
{
    x = std::clamp(x, 0, sizeX - 1);
    y = std::clamp(y, 0, sizeY - 1);
    z = std::clamp(z, 0, sizeZ - 1);
    const int c = chunkSamples;
    const auto& chunk = chunks[(static_cast<size_t>(y / c) * chunksZ + z / c) * chunksX + x / c];
    const int16_t value = chunk.samples.empty() ? chunk.uniform
        : chunk.samples[(static_cast<size_t>(y % c) * c + z % c) * c + x % c];
    return static_cast<float>(value) / unitsPerMetre;
}

float TerrainVolume::Sample(const glm::vec3& position) const
{
    const glm::vec3 grid = (position - origin) / spacing;
    const glm::vec3 clamped = glm::clamp(grid, glm::vec3(0.f),
        glm::vec3(sizeX - 1.001f, sizeY - 1.001f, sizeZ - 1.001f));
    const glm::ivec3 cell = glm::ivec3(glm::floor(clamped));
    const glm::vec3 t = clamped - glm::vec3(cell);
    float result = 0.f;
    for (int corner = 0; corner < 8; ++corner)
    {
        const int dx = corner & 1, dy = (corner >> 1) & 1, dz = (corner >> 2) & 1;
        const float w = (dx ? t.x : 1.f - t.x) * (dy ? t.y : 1.f - t.y) * (dz ? t.z : 1.f - t.z);
        result += w * At(cell.x + dx, cell.y + dy, cell.z + dz);
    }
    return result;
}

size_t TerrainVolume::MemoryBytes() const
{
    size_t bytes = chunks.size() * sizeof(Chunk);
    for (const auto& chunk : chunks) bytes += chunk.samples.size() * sizeof(int16_t);
    return bytes;
}

std::shared_ptr<const TerrainVolume> TerrainVolume::Load(const std::string& path)
{
    static std::mutex mutex;
    static std::map<std::string, std::weak_ptr<const TerrainVolume>> cache;
    std::lock_guard lock(mutex);
    if (auto found = cache[path].lock()) return found;
    auto volume = ReadVolume(path);
    cache[path] = volume;
    return volume;
}

namespace
{
// Skirts: every edge used by one triangle (an open edge), where `open` says
// so (unset: all), extruded `skirt` metres into the ground along its
// vertices' normals, so a sheet that ends meets whatever continues it
// (a coarser block, a distant terrain node) without a gap.
void AddSkirts(std::vector<Mesh::Vertex>& vertices, std::vector<uint32_t>& indices, float skirt,
    const std::function<bool(const Mesh::Vertex&)>& open, bool vertical = false)
{
    if (skirt <= 0.f || indices.empty()) return;
    std::unordered_map<uint64_t, int> uses;
    const auto key = [](uint32_t a, uint32_t b)
    { return a < b ? (uint64_t(a) << 32) | b : (uint64_t(b) << 32) | a; };
    for (size_t t = 0; t + 2 < indices.size(); t += 3)
        for (int e = 0; e < 3; ++e)
            ++uses[key(indices[t + e], indices[t + (e + 1) % 3])];
    std::unordered_map<uint32_t, uint32_t> lowered;
    const auto lower = [&](uint32_t index)
    {
        if (const auto found = lowered.find(index); found != lowered.end()) return found->second;
        Mesh::Vertex vertex = vertices[index];
        if (vertical) vertex.pos[1] -= skirt;
        else for (int axis = 0; axis < 3; ++axis) vertex.pos[axis] -= vertex.normal[axis] * skirt;
        const uint32_t added = static_cast<uint32_t>(vertices.size());
        vertices.push_back(vertex);
        lowered.emplace(index, added);
        return added;
    };
    const size_t faces = indices.size();
    for (size_t t = 0; t + 2 < faces; t += 3)
        for (int e = 0; e < 3; ++e)
        {
            const uint32_t a = indices[t + e], b = indices[t + (e + 1) % 3];
            if (uses[key(a, b)] != 1) continue;
            if (open && (!open(vertices[a]) || !open(vertices[b]))) continue;
            const uint32_t la = lower(a), lb = lower(b);
            // The open edge runs a -> b in its triangle; the skirt runs it
            // b -> a, so it is wound the same way round.
            indices.insert(indices.end(), {b, a, la, b, la, lb});
        }
}

}

void MeshSurfaceNets(const TerrainVolume& volume, const glm::ivec3& first,
    const glm::ivec3& cells, int stride, float skirt,
    std::vector<Mesh::Vertex>& vertices, std::vector<uint32_t>& indices)
{
    vertices.clear();
    indices.clear();
    stride = std::max(stride, 1);
    if (cells.x < 1 || cells.y < 1 || cells.z < 1) return;
    const glm::ivec3 size(volume.sizeX, volume.sizeY, volume.sizeZ);
    // Coarse sample (i, j, k) is global sample first + (i, j, k) * stride.
    const auto global = [&](int i, int j, int k) { return first + glm::ivec3(i, j, k) * stride; };
    const auto inside = [&](const glm::ivec3& g) { return glm::all(glm::greaterThanEqual(g, glm::ivec3(0))) &&
        glm::all(glm::lessThan(g, size)); };
    const auto density = [&](int i, int j, int k)
    { const glm::ivec3 g = global(i, j, k); return volume.At(g.x, g.y, g.z); };
    // Cells -1 .. cells - 1 on every axis (the -1 layer joins the block's low
    // faces to its neighbours'); cell vertex table offset by one.
    const glm::ivec3 span = cells + 1;
    const auto slot = [&](int i, int j, int k)
    { return (static_cast<size_t>(j + 1) * span.z + (k + 1)) * span.x + (i + 1); };
    std::vector<uint32_t> cellVertex(static_cast<size_t>(span.x) * span.y * span.z, UINT32_MAX);
    constexpr std::array<std::array<int, 3>, 8> Corners{{
        {0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 0}, {0, 0, 1}, {1, 0, 1}, {0, 1, 1}, {1, 1, 1}}};
    constexpr std::array<std::array<int, 2>, 12> Edges{{
        {0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}}};
    const float cellSize = volume.spacing * stride;
    for (int j = -1; j < cells.y; ++j)
        for (int k = -1; k < cells.z; ++k)
            for (int i = -1; i < cells.x; ++i)
            {
                // Both corners of the cell must lie on the grid.
                if (!inside(global(i, j, k)) || !inside(global(i + 1, j + 1, k + 1))) continue;
                std::array<float, 8> d;
                int solid = 0;
                for (int c = 0; c < 8; ++c)
                {
                    d[c] = density(i + Corners[c][0], j + Corners[c][1], k + Corners[c][2]);
                    solid += d[c] > 0.f;
                }
                if (solid == 0 || solid == 8) continue;
                glm::vec3 sum(0.f);
                int crossings = 0;
                for (const auto& edge : Edges)
                {
                    const float a = d[edge[0]], b = d[edge[1]];
                    if ((a > 0.f) == (b > 0.f)) continue;
                    const float t = a / (a - b);
                    const glm::vec3 pa(Corners[edge[0]][0], Corners[edge[0]][1], Corners[edge[0]][2]);
                    const glm::vec3 pb(Corners[edge[1]][0], Corners[edge[1]][1], Corners[edge[1]][2]);
                    sum += pa + (pb - pa) * t;
                    ++crossings;
                }
                const glm::vec3 position = volume.origin +
                    (glm::vec3(global(i, j, k)) + sum / static_cast<float>(crossings) * static_cast<float>(stride)) *
                    volume.spacing;
                // Outward normal: down the density gradient, over the level's cell.
                const float h = cellSize * .5f;
                const glm::vec3 gradient(
                    volume.Sample(position + glm::vec3(h, 0.f, 0.f)) - volume.Sample(position - glm::vec3(h, 0.f, 0.f)),
                    volume.Sample(position + glm::vec3(0.f, h, 0.f)) - volume.Sample(position - glm::vec3(0.f, h, 0.f)),
                    volume.Sample(position + glm::vec3(0.f, 0.f, h)) - volume.Sample(position - glm::vec3(0.f, 0.f, h)));
                const glm::vec3 normal = glm::dot(gradient, gradient) > 1.e-12f
                    ? -glm::normalize(gradient) : glm::vec3(0.f, 1.f, 0.f);
                Mesh::Vertex vertex{};
                vertex.pos[0] = position.x; vertex.pos[1] = position.y; vertex.pos[2] = position.z;
                vertex.normal[0] = normal.x; vertex.normal[1] = normal.y; vertex.normal[2] = normal.z;
                vertex.uv[0] = position.x; vertex.uv[1] = position.z;
                vertex.color[0] = vertex.color[1] = vertex.color[2] = vertex.color[3] = 1.f;
                cellVertex[slot(i, j, k)] = static_cast<uint32_t>(vertices.size());
                vertices.push_back(vertex);
            }
    // Faces: a quad across every sign-changing edge whose base sample is in
    // the block, joining its four cells, wound so it faces the air (front
    // faces have cross(v1 - v0, v2 - v0) pointing out, as the terrain grid's).
    const auto position = [&](uint32_t index)
    { return glm::vec3(vertices[index].pos[0], vertices[index].pos[1], vertices[index].pos[2]); };
    const auto quad = [&](size_t sa, size_t sb, size_t sc, size_t sd, const glm::vec3& outward)
    {
        const uint32_t a = cellVertex[sa], b = cellVertex[sb], c = cellVertex[sc], d = cellVertex[sd];
        if (a == UINT32_MAX || b == UINT32_MAX || c == UINT32_MAX || d == UINT32_MAX) return;
        const glm::vec3 n = glm::cross(position(b) - position(a), position(c) - position(a)) +
            glm::cross(position(c) - position(a), position(d) - position(a));
        if (glm::dot(n, outward) >= 0.f)
            indices.insert(indices.end(), {a, b, c, a, c, d});
        else
            indices.insert(indices.end(), {a, c, b, a, d, c});
    };
    for (int j = 0; j < cells.y; ++j)
        for (int k = 0; k < cells.z; ++k)
            for (int i = 0; i < cells.x; ++i)
            {
                if (!inside(global(i, j, k))) continue;
                const bool here = density(i, j, k) > 0.f;
                if (inside(global(i + 1, j, k)) && here != (density(i + 1, j, k) > 0.f))
                    quad(slot(i, j - 1, k - 1), slot(i, j, k - 1), slot(i, j, k), slot(i, j - 1, k),
                         glm::vec3(here ? 1.f : -1.f, 0.f, 0.f));
                if (inside(global(i, j + 1, k)) && here != (density(i, j + 1, k) > 0.f))
                    quad(slot(i - 1, j, k - 1), slot(i, j, k - 1), slot(i, j, k), slot(i - 1, j, k),
                         glm::vec3(0.f, here ? 1.f : -1.f, 0.f));
                if (inside(global(i, j, k + 1)) && here != (density(i, j, k + 1) > 0.f))
                    quad(slot(i - 1, j - 1, k), slot(i, j - 1, k), slot(i, j, k), slot(i - 1, j, k),
                         glm::vec3(0.f, 0.f, here ? 1.f : -1.f));
            }
    AddSkirts(vertices, indices, skirt, {});
}

namespace
{
int FloorDiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

// A surface nets cell's vertex: the mean of its edge crossings. `g` is the
// cell's low corner (global sample), `stride` its size in samples. False
// when the surface does not pass through it or it leaves the grid.
template <class Density>
bool NetsVertex(const TerrainVolume& volume, const Density& density, const glm::ivec3& g, int stride,
    glm::vec3& position)
{
    const glm::ivec3 size(volume.sizeX, volume.sizeY, volume.sizeZ);
    if (glm::any(glm::lessThan(g, glm::ivec3(0))) ||
        glm::any(glm::greaterThanEqual(g + stride, size))) return false;
    constexpr std::array<std::array<int, 3>, 8> Corners{{
        {0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 0}, {0, 0, 1}, {1, 0, 1}, {0, 1, 1}, {1, 1, 1}}};
    constexpr std::array<std::array<int, 2>, 12> Edges{{
        {0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}}};
    std::array<float, 8> d;
    int solid = 0;
    for (int c = 0; c < 8; ++c)
    {
        d[c] = density(g + glm::ivec3(Corners[c][0], Corners[c][1], Corners[c][2]) * stride);
        solid += d[c] > 0.f;
    }
    if (solid == 0 || solid == 8) return false;
    glm::vec3 sum(0.f);
    int crossings = 0;
    for (const auto& edge : Edges)
    {
        const float a = d[edge[0]], b = d[edge[1]];
        if ((a > 0.f) == (b > 0.f)) continue;
        const float t = a / (a - b);
        const glm::vec3 pa(Corners[edge[0]][0], Corners[edge[0]][1], Corners[edge[0]][2]);
        const glm::vec3 pb(Corners[edge[1]][0], Corners[edge[1]][1], Corners[edge[1]][2]);
        sum += pa + (pb - pa) * t;
        ++crossings;
    }
    position = volume.origin + (glm::vec3(g) + sum / static_cast<float>(crossings) * static_cast<float>(stride)) *
        volume.spacing;
    return true;
}
}

void MeshSurfaceNets(const TerrainVolume& volume, const glm::ivec3& first, const glm::ivec3& cells, int stride,
    const SurfaceNetsSeams& seams, std::vector<Mesh::Vertex>& vertices, std::vector<uint32_t>& indices)
{
    vertices.clear();
    indices.clear();
    if (seams.vertexCells) seams.vertexCells->clear();
    stride = std::max(stride, 1);
    // Blocks must be two cells across or more: a block one cell thick puts
    // cells beside this block on its far face, whose neighbours this block
    // cannot see (they decide whether the sheet ends there).
    if (cells.x < 2 || cells.y < 2 || cells.z < 2) return;
    const glm::ivec3 size(volume.sizeX, volume.sizeY, volume.sizeZ);
    const auto inside = [&](const glm::ivec3& g) { return glm::all(glm::greaterThanEqual(g, glm::ivec3(0))) &&
        glm::all(glm::lessThan(g, size)); };
    const auto global = [&](int i, int j, int k) { return first + glm::ivec3(i, j, k) * stride; };
    // Which block a cell lies in (-1, 0, 1 per axis) and that block's level.
    const auto offsetOf = [&](int i, int j, int k)
    {
        return glm::ivec3(i < 0 ? -1 : i >= cells.x ? 1 : 0, j < 0 ? -1 : j >= cells.y ? 1 : 0,
            k < 0 ? -1 : k >= cells.z ? 1 : 0);
    };
    const auto neighbour = [&](const glm::ivec3& o)
    {
        if (o == glm::ivec3(0)) return stride;
        return seams.strides[size_t((o.y + 1) * 9 + (o.z + 1) * 3 + (o.x + 1))];
    };
    // Samples on the faces of a coarser block read that block's lattice
    // (trilinear between its samples), so both sides of a face see the same
    // surface: where a finer level saw rock the coarser one cannot (a fin
    // thinner than a coarse cell), its seam had nothing to join to and left a
    // hole. Away from coarser blocks samples are the volume's own.
    const glm::ivec3 blockSize = cells * stride;
    const auto raw = [&](const glm::ivec3& g)
    {
        if (seams.cellSamples.x > 0 && seams.cellSamples.y > 0)
        {
            const int cx = FloorDiv(g.x - seams.alignment.x, seams.cellSamples.x);
            const int cz = FloorDiv(g.z - seams.alignment.z, seams.cellSamples.y);
            if ((cx || cz) && std::abs(cx) <= 1 && std::abs(cz) <= 1)
                if (const TerrainVolume* other = seams.cellVolumes[size_t((cz + 1) * 3 + cx + 1)])
                {
                    const int dy = static_cast<int>(std::lround((volume.origin.y - other->origin.y) / volume.spacing));
                    return other->At(g.x - cx * seams.cellSamples.x, g.y + dy, g.z - cz * seams.cellSamples.y);
                }
        }
        return volume.At(g.x, g.y, g.z);
    };
    const auto density = [&](const glm::ivec3& g) -> float
    {
        // The blocks touching g, per axis (two on a face between blocks).
        int range[3][2];
        for (int axis = 0; axis < 3; ++axis)
        {
            const int rel = g[axis] - first[axis];
            const int b = FloorDiv(rel, blockSize[axis]);
            range[axis][0] = rel == b * blockSize[axis] ? b - 1 : b;
            range[axis][1] = b;
        }
        int coarsest = 0;
        for (int y = range[1][0]; y <= range[1][1]; ++y)
            for (int z = range[2][0]; z <= range[2][1]; ++z)
                for (int x = range[0][0]; x <= range[0][1]; ++x)
                {
                    if (std::abs(x) > 1 || std::abs(y) > 1 || std::abs(z) > 1) continue;
                    coarsest = std::max(coarsest, neighbour(glm::ivec3(x, y, z)));
                }
        if (coarsest <= 1) return raw(g);
        // The coarser lattice's samples, from the coarser block's own volume
        // where given (SurfaceNetsSeams::coarser).
        const bool fromCoarser = seams.coarser && coarsest == seams.coarserStride;
        const auto lattice = [&](const glm::ivec3& at) {
            if (!fromCoarser) return raw(at);
            const glm::ivec3 rel = at - seams.coarserZero;
            return seams.coarser->At(FloorDiv(rel.x, coarsest), FloorDiv(rel.y, coarsest), FloorDiv(rel.z, coarsest));
        };
        const glm::ivec3 a = g - seams.alignment;
        const glm::ivec3 base = glm::ivec3(FloorDiv(a.x, coarsest), FloorDiv(a.y, coarsest), FloorDiv(a.z, coarsest)) *
            coarsest;
        if (base == a) return lattice(g);
        const glm::vec3 t = glm::vec3(a - base) / static_cast<float>(coarsest);
        const glm::ivec3 b = seams.alignment + base;
        float result = 0.f;
        for (int corner = 0; corner < 8; ++corner)
        {
            const int dx = corner & 1, dy = (corner >> 1) & 1, dz = (corner >> 2) & 1;
            const float w = (dx ? t.x : 1.f - t.x) * (dy ? t.y : 1.f - t.y) * (dz ? t.z : 1.f - t.z);
            if (w > 0.f) result += w * lattice(b + glm::ivec3(dx, dy, dz) * coarsest);
        }
        return result;
    };
    // Densities on this block's lattice, cells -1 .. cells + 1, each read by
    // up to eight cells and three edges: computed once, on first use.
    const glm::ivec3 cacheSpan = cells + 3;
    std::vector<float> densityCache(size_t(cacheSpan.x) * cacheSpan.y * cacheSpan.z);
    std::vector<uint8_t> densityCached(densityCache.size(), 0);
    const auto cached = [&](const glm::ivec3& g) -> float
    {
        const glm::ivec3 rel = g - first;
        if (rel.x % stride || rel.y % stride || rel.z % stride) return density(g);
        const glm::ivec3 i = rel / stride + 1;
        if (glm::any(glm::lessThan(i, glm::ivec3(0))) || glm::any(glm::greaterThanEqual(i, cacheSpan)))
            return density(g);
        const size_t slot = (size_t(i.y) * cacheSpan.z + i.z) * cacheSpan.x + i.x;
        if (!densityCached[slot]) { densityCache[slot] = density(g); densityCached[slot] = 1; }
        return densityCache[slot];
    };
    // The block's faces (object space), for clipping toward missing blocks.
    const glm::vec3 low = volume.origin + glm::vec3(first) * volume.spacing;
    const glm::vec3 high = volume.origin + glm::vec3(first + cells * stride) * volume.spacing;

    // A vertex for the cell at `low` (`cells` samples) of block `o`; a
    // coarser block's cell takes its normal from that block's samples.
    const auto addVertex = [&](const glm::vec3& position, const glm::ivec3& low, int cellSamples, const glm::ivec3& o)
    {
        const float h = volume.spacing * cellSamples * .5f;
        const bool fromCoarser = seams.coarser && o != glm::ivec3(0) && cellSamples == seams.coarserStride * stride;
        const auto sample = [&](const glm::vec3& p) {
            return fromCoarser ? seams.coarser->Sample(p - seams.coarserShift) : volume.Sample(p); };
        const glm::vec3 gradient(
            sample(position + glm::vec3(h, 0.f, 0.f)) - sample(position - glm::vec3(h, 0.f, 0.f)),
            sample(position + glm::vec3(0.f, h, 0.f)) - sample(position - glm::vec3(0.f, h, 0.f)),
            sample(position + glm::vec3(0.f, 0.f, h)) - sample(position - glm::vec3(0.f, 0.f, h)));
        if (seams.vertexCells)
            seams.vertexCells->push_back({low, cellSamples, (o.y + 1) * 9 + (o.z + 1) * 3 + (o.x + 1)});
        const glm::vec3 normal = glm::dot(gradient, gradient) > 1.e-12f
            ? -glm::normalize(gradient) : glm::vec3(0.f, 1.f, 0.f);
        Mesh::Vertex vertex{};
        vertex.pos[0] = position.x; vertex.pos[1] = position.y; vertex.pos[2] = position.z;
        vertex.normal[0] = normal.x; vertex.normal[1] = normal.y; vertex.normal[2] = normal.z;
        vertex.uv[0] = position.x; vertex.uv[1] = position.z;
        vertex.color[0] = vertex.color[1] = vertex.color[2] = vertex.color[3] = 1.f;
        vertices.push_back(vertex);
        return static_cast<uint32_t>(vertices.size() - 1);
    };

    // Cells -1 .. cells on every axis: the block's own, and the layer around
    // it that seams join to.
    const glm::ivec3 span = cells + 2;
    const auto slot = [&](int i, int j, int k)
    { return (static_cast<size_t>(j + 1) * span.z + (k + 1)) * span.x + (i + 1); };
    std::vector<uint32_t> cellVertex(static_cast<size_t>(span.x) * span.y * span.z, UINT32_MAX);

    // Shell only (SurfaceNetsSeams::shellOnly): cells in tiles of TileCells^3
    // (from cell -1) are skipped where every sample their reads can reach lies
    // in bricks of BrickSamples^3 samples that are all rock or all air.
    constexpr int BrickSamples = 4, TileCells = 4;
    bool shell = seams.shellOnly;
    if (shell && seams.cellSamples.x > 0 && seams.cellSamples.y > 0)
        for (size_t n = 0; n < seams.cellVolumes.size(); ++n)
            if (n != 4 && seams.cellVolumes[n]) shell = false;
    const glm::ivec3 tiles = (span + TileCells - 1) / TileCells;
    std::vector<uint8_t> quiet;
    if (shell)
    {
        // Bricks: 1 all rock (> 0), 2 all air, 3 both.
        const glm::ivec3 bricks = (size + BrickSamples - 1) / BrickSamples;
        std::vector<uint8_t> brick(size_t(bricks.x) * bricks.y * bricks.z, 0);
        const int c = volume.chunkSamples;
        const bool aligned = c % BrickSamples == 0;
        for (int by = 0; by < bricks.y; ++by)
            for (int bz = 0; bz < bricks.z; ++bz)
                for (int bx = 0; bx < bricks.x; ++bx)
                {
                    const glm::ivec3 s0 = glm::ivec3(bx, by, bz) * BrickSamples;
                    const glm::ivec3 s1 = glm::min(s0 + BrickSamples, size);
                    uint8_t kind = 0;
                    if (aligned)
                    {
                        // The brick lies in one storage chunk.
                        const auto& chunk = volume.chunks[(size_t(s0.y / c) * volume.chunksZ + s0.z / c) *
                            volume.chunksX + s0.x / c];
                        if (chunk.samples.empty()) kind = chunk.uniform > 0 ? 1 : 2;
                        else
                            for (int y = s0.y; y < s1.y && kind != 3; ++y)
                                for (int z = s0.z; z < s1.z; ++z)
                                {
                                    const int16_t* row = chunk.samples.data() +
                                        (size_t(y % c) * c + z % c) * c;
                                    for (int x = s0.x; x < s1.x; ++x) kind |= row[x % c] > 0 ? 1 : 2;
                                }
                    }
                    else
                        for (int y = s0.y; y < s1.y; ++y)
                            for (int z = s0.z; z < s1.z; ++z)
                                for (int x = s0.x; x < s1.x; ++x) kind |= volume.At(x, y, z) > 0.f ? 1 : 2;
                    brick[(size_t(by) * bricks.z + bz) * bricks.x + bx] = kind;
                }
        int coarsestAround = stride;
        for (size_t n = 0; n < seams.strides.size(); ++n)
            if (n != 13) coarsestAround = std::max(coarsestAround, seams.strides[n]);
        quiet.assign(size_t(tiles.x) * tiles.y * tiles.z, 0);
        for (int ty = 0; ty < tiles.y; ++ty)
            for (int tz = 0; tz < tiles.z; ++tz)
                for (int tx = 0; tx < tiles.x; ++tx)
                {
                    // The tile's cells (inclusive) and the samples their
                    // corners read.
                    const glm::ivec3 lo = glm::ivec3(tx, ty, tz) * TileCells - 1;
                    const glm::ivec3 hi = glm::min(lo + TileCells - 1, cells);
                    glm::ivec3 sampleLow = first + lo * stride, sampleHigh = first + hi * stride + stride;
                    // Inside the block, away from its faces, a cell reads its
                    // own corners and nothing else. Near a face toward a
                    // coarser block n it may join that block's cell (n wide)
                    // and interpolate the coarsest lattice touching a point
                    // (c): 2c + stride around it covers both.
                    const bool inner = glm::all(glm::greaterThanEqual(lo, glm::ivec3(1))) &&
                        glm::all(glm::lessThanEqual(hi, cells - 2));
                    if (!inner)
                    {
                        const int wide = 2 * coarsestAround + stride;
                        int coarsest = stride;
                        for (int oy = -1; oy <= 1; ++oy)
                            for (int oz = -1; oz <= 1; ++oz)
                                for (int ox = -1; ox <= 1; ++ox)
                                {
                                    const glm::ivec3 o(ox, oy, oz);
                                    const glm::ivec3 blockLow = first + o * blockSize;
                                    const glm::ivec3 blockHigh = blockLow + blockSize;
                                    if (glm::any(glm::lessThan(blockHigh, sampleLow - wide)) ||
                                        glm::any(glm::greaterThan(blockLow, sampleHigh + wide))) continue;
                                    coarsest = std::max(coarsest, neighbour(o));
                                }
                        if (coarsest > stride)
                        {
                            const int margin = 2 * coarsest + stride;
                            sampleLow -= margin;
                            sampleHigh += margin;
                        }
                    }
                    // Wholly off the grid: no cell there has a vertex or an edge.
                    uint8_t& tileQuiet = quiet[(size_t(ty) * tiles.z + tz) * tiles.x + tx];
                    if (glm::any(glm::lessThan(sampleHigh, glm::ivec3(0))) ||
                        glm::any(glm::greaterThanEqual(sampleLow, size)))
                    {
                        tileQuiet = 1;
                        continue;
                    }
                    // Reads past the grid are clamped onto its edge samples.
                    const glm::ivec3 b0 = glm::clamp(sampleLow, glm::ivec3(0), size - 1) / BrickSamples;
                    const glm::ivec3 b1 = glm::clamp(sampleHigh, glm::ivec3(0), size - 1) / BrickSamples;
                    uint8_t kind = 0;
                    for (int y = b0.y; y <= b1.y && kind != 3; ++y)
                        for (int z = b0.z; z <= b1.z && kind != 3; ++z)
                            for (int x = b0.x; x <= b1.x; ++x)
                                kind |= brick[(size_t(y) * bricks.z + z) * bricks.x + x];
                    tileQuiet = kind == 1 || kind == 2;
                }
    }
    const auto skipped = [&](int i, int j, int k) {
        return shell && quiet[(size_t((j + 1) / TileCells) * tiles.z + (k + 1) / TileCells) * tiles.x +
            (i + 1) / TileCells];
    };
    // A coarser neighbour's cells, by their low corner (and the faces they
    // were clipped to), shared by every one of this block's cells inside them.
    std::map<std::tuple<int, int, int>, uint32_t> coarse;
    // A cell (low corner g, `size` samples) of block `o` that is the last
    // before a missing block along an axis has its vertex moved onto that
    // face: the sheet ends exactly on the border, and every block that uses
    // the cell moves it the same way.
    const auto snapped = [&](const glm::ivec3& o, const glm::ivec3& g, int size, glm::vec3 position)
    {
        // The faces snapped to (sample coordinate per axis, INT_MIN: none).
        int face[3] = {INT_MIN, INT_MIN, INT_MIN};
        for (int axis = 0; axis < 3; ++axis)
        {
            const int blockLow = first[axis] + o[axis] * blockSize[axis];
            const int blockHigh = blockLow + blockSize[axis];
            for (int side : {-1, 1})
            {
                const bool atFace = side > 0 ? g[axis] + size >= blockHigh : g[axis] <= blockLow;
                if (!atFace) continue;
                glm::ivec3 beyond = o;
                beyond[axis] += side;
                if (std::abs(beyond.x) > 1 || std::abs(beyond.y) > 1 || std::abs(beyond.z) > 1) continue;
                if (neighbour(beyond) > 0) continue;
                // Only where the surface goes on through that face (not the
                // air above the top block, say).
                const int u = (axis + 1) % 3, v = (axis + 2) % 3;
                glm::ivec3 corner = g;
                corner[axis] = side > 0 ? g[axis] + size : g[axis];
                int solid = 0;
                for (int c = 0; c < 4; ++c)
                {
                    glm::ivec3 at = corner;
                    at[u] += (c & 1) * size;
                    at[v] += (c >> 1) * size;
                    solid += cached(at) > 0.f;
                }
                if (solid == 0 || solid == 4) continue;
                face[axis] = side > 0 ? blockHigh : blockLow;
                position[axis] = volume.origin[axis] + static_cast<float>(face[axis]) * volume.spacing;
            }
        }
        // On the face, the vertex is placed from the crossings on the face
        // itself (the cell's edges lying in every face it snapped to), not
        // the whole cell's: whatever meshes the other side of the face (a
        // distant terrain node) sees the same face samples and so puts its
        // vertex at the same point, and the two sheets meet edge to edge.
        if (face[0] != INT_MIN || face[1] != INT_MIN || face[2] != INT_MIN)
        {
            glm::vec3 sum(0.f);
            int crossings = 0;
            for (int along = 0; along < 3; ++along)
                for (int c = 0; c < 4; ++c)
                {
                    const int u = (along + 1) % 3, v = (along + 2) % 3;
                    glm::ivec3 a = g;
                    a[u] += (c & 1) * size;
                    a[v] += (c >> 1) * size;
                    bool onFaces = face[along] == INT_MIN;
                    for (int axis = 0; onFaces && axis < 3; ++axis)
                        if (face[axis] != INT_MIN && a[axis] != face[axis]) onFaces = false;
                    if (!onFaces) continue;
                    glm::ivec3 b = a;
                    b[along] += size;
                    const float da = cached(a), db = cached(b);
                    if ((da > 0.f) == (db > 0.f)) continue;
                    const float t = da / (da - db);
                    sum += glm::vec3(a) + glm::vec3(b - a) * t;
                    ++crossings;
                }
            if (crossings) position = volume.origin + sum / static_cast<float>(crossings) * volume.spacing;
        }
        return position;
    };
    for (int j = -1; j <= cells.y; ++j)
        for (int k = -1; k <= cells.z; ++k)
            for (int i = -1; i <= cells.x; ++i)
            {
                const glm::ivec3 o = offsetOf(i, j, k);
                const glm::ivec3 g = global(i, j, k);
                if (g.y > seams.bandHigh || g.y + stride < seams.bandLow || skipped(i, j, k)) continue;
                // A cell in a missing block (past the draw distance, or a cell
                // that is not a volume) has no vertex: the sheet ends on the
                // face toward it (snapped, below).
                const int n = neighbour(o);
                if (o != glm::ivec3(0) && n <= 0) continue;
                glm::vec3 position;
                if (n > stride)
                {
                    // The coarser block's own vertex for the cell holding this one.
                    const glm::ivec3 a = g - seams.alignment;
                    const glm::ivec3 gc = seams.alignment +
                        glm::ivec3(FloorDiv(a.x, n), FloorDiv(a.y, n), FloorDiv(a.z, n)) * n;
                    const auto key = std::make_tuple(gc.x, gc.y, gc.z);
                    if (const auto found = coarse.find(key); found != coarse.end())
                    {
                        cellVertex[slot(i, j, k)] = found->second;
                        continue;
                    }
                    if (NetsVertex(volume, cached, gc, n, position))
                    {
                        const uint32_t index = addVertex(snapped(o, gc, n, position), gc, n, o);
                        coarse.emplace(key, index);
                        cellVertex[slot(i, j, k)] = index;
                        continue;
                    }
                    // The coarse cell misses the surface this level finds:
                    // fall back to this level's vertex.
                }
                if (!NetsVertex(volume, cached, g, stride, position)) continue;
                cellVertex[slot(i, j, k)] = addVertex(snapped(o, g, stride, position), g, stride, o);
            }

    // Faces: a quad across every sign-changing edge this block owns. An edge
    // belongs to the finest block among the four cells around it (a missing
    // block never), ties to the block with the highest coordinates (so blocks
    // of one level each take the edges whose base sample they hold, as
    // before); the owner joins its cells' vertices, which for coarser
    // neighbours are their own.
    const auto owns = [&](const std::array<glm::ivec3, 4>& around)
    {
        int bestStride = INT_MAX;
        glm::ivec3 best(-2);
        for (const auto& cell : around)
        {
            const glm::ivec3 o = offsetOf(cell.x, cell.y, cell.z);
            const int n = neighbour(o);
            const bool finer = o != glm::ivec3(0) &&
                seams.finer[size_t((o.y + 1) * 9 + (o.z + 1) * 3 + (o.x + 1))];
            const int w = n > 0 ? (finer ? 0 : n) : INT_MAX;
            if (w == INT_MAX) continue;
            const auto rank = std::make_tuple(o.y, o.z, o.x);
            if (w < bestStride || (w == bestStride && rank > std::make_tuple(best.y, best.z, best.x)))
            {
                bestStride = w;
                best = o;
            }
        }
        return best == glm::ivec3(0);
    };
    const auto position = [&](uint32_t index)
    { return glm::vec3(vertices[index].pos[0], vertices[index].pos[1], vertices[index].pos[2]); };
    const auto triangle = [&](uint32_t a, uint32_t b, uint32_t c)
    {
        if (a == b || b == c || a == c) return;   // collapsed onto a coarse vertex
        // Flattened onto a face by clipping.
        const glm::vec3 n = glm::cross(position(b) - position(a), position(c) - position(a));
        if (glm::dot(n, n) < 1.e-10f) return;
        indices.insert(indices.end(), {a, b, c});
    };
    const auto quad = [&](const std::array<glm::ivec3, 4>& around, const glm::vec3& outward)
    {
        if (!owns(around)) return;
        uint32_t v[4];
        int missing = -1;
        for (int c = 0; c < 4; ++c)
        {
            v[c] = cellVertex[slot(around[c].x, around[c].y, around[c].z)];
            if (v[c] != UINT32_MAX) continue;
            const glm::ivec3 o = offsetOf(around[c].x, around[c].y, around[c].z);
            // Only a missing block's cell may be left out, and only one: the
            // corner where the sheet turns along two faces of a missing block.
            if (missing >= 0 || o == glm::ivec3(0) || neighbour(o) > 0) return;
            missing = c;
        }
        if (missing >= 0)
        {
            const uint32_t a = v[(missing + 1) % 4], b = v[(missing + 2) % 4], c = v[(missing + 3) % 4];
            const glm::vec3 n = glm::cross(position(b) - position(a), position(c) - position(a));
            if (glm::dot(n, outward) >= 0.f) triangle(a, b, c);
            else triangle(a, c, b);
            return;
        }
        const glm::vec3 n = glm::cross(position(v[1]) - position(v[0]), position(v[2]) - position(v[0])) +
            glm::cross(position(v[2]) - position(v[0]), position(v[3]) - position(v[0]));
        if (glm::dot(n, outward) >= 0.f) { triangle(v[0], v[1], v[2]); triangle(v[0], v[2], v[3]); }
        else { triangle(v[0], v[2], v[1]); triangle(v[0], v[3], v[2]); }
    };
    for (int j = 0; j <= cells.y; ++j)
        for (int k = 0; k <= cells.z; ++k)
            for (int i = 0; i <= cells.x; ++i)
            {
                const glm::ivec3 g = global(i, j, k);
                if (skipped(i, j, k) || !inside(g) || g.y > seams.bandHigh || g.y + stride < seams.bandLow) continue;
                const bool here = cached(g) > 0.f;
                const auto crosses = [&](const glm::ivec3& step)
                {
                    const glm::ivec3 next = g + step * stride;
                    return inside(next) && here != (cached(next) > 0.f);
                };
                const float sign = here ? 1.f : -1.f;
                if (crosses({1, 0, 0}))
                    quad({glm::ivec3(i, j - 1, k - 1), glm::ivec3(i, j, k - 1), glm::ivec3(i, j, k),
                          glm::ivec3(i, j - 1, k)}, glm::vec3(sign, 0.f, 0.f));
                if (crosses({0, 1, 0}))
                    quad({glm::ivec3(i - 1, j, k - 1), glm::ivec3(i, j, k - 1), glm::ivec3(i, j, k),
                          glm::ivec3(i - 1, j, k)}, glm::vec3(0.f, sign, 0.f));
                if (crosses({0, 0, 1}))
                    quad({glm::ivec3(i - 1, j - 1, k), glm::ivec3(i, j - 1, k), glm::ivec3(i, j, k),
                          glm::ivec3(i - 1, j, k)}, glm::vec3(0.f, 0.f, sign));
            }
    // Faces toward a missing block on the same level (a cell that is not
    // loaded: distant terrain meshes it): the sheet ends there, so a skirt
    // closes it onto whatever draws beyond. Between loaded blocks the edges
    // join exactly, in the old sheet and in the new one alike (every chunk
    // of a step fades with one progress: VolumeTerrain LevelSteps), so no
    // skirt is needed there.
    // Faces on the map's outer edge stay open: the terrain ends there.
    if (seams.skirt > 0.f)
    {
        const auto missing = [&](int dx, int dz) {
            return seams.strides[size_t(1 * 9 + (dz + 1) * 3 + dx + 1)] == 0; };
        const bool lowX = missing(-1, 0) && !seams.outerEdge[0], highX = missing(1, 0) && !seams.outerEdge[1];
        const bool lowZ = missing(0, -1) && !seams.outerEdge[2], highZ = missing(0, 1) && !seams.outerEdge[3];
        if (lowX || highX || lowZ || highZ)
        {
            const float metres = volume.spacing * float(stride);
            AddSkirts(vertices, indices, seams.skirt, [&](const Mesh::Vertex& v) {
                return (lowX && v.pos[0] < low.x + metres) || (highX && v.pos[0] > high.x - metres) ||
                    (lowZ && v.pos[2] < low.z + metres) || (highZ && v.pos[2] > high.z - metres);
            }, seams.skirtVertical);
        }
    }
    // Skirt vertices: no cell of their own.
    if (seams.vertexCells) seams.vertexCells->resize(vertices.size());
}

void MeshSurfaceNets(const TerrainVolume& volume,
    std::vector<Mesh::Vertex>& vertices, std::vector<uint32_t>& indices)
{
    MeshSurfaceNets(volume, glm::ivec3(0), glm::ivec3(volume.sizeX - 1, volume.sizeY - 1, volume.sizeZ - 1),
        1, 0.f, vertices, indices);
}
}
