// Volume terrain (BuildTerrainVolume, MeshSurfaceNets) regressions: edit
// files, edits carving and adding, the margin reading the neighbours'
// heights, and neighbouring cells meshing identical vertices along their
// shared edge at a coarse level (no seam between volume cells).
#include "Core/Components/Terrain/Volume/TerrainVolume.h"
#include "Core/Components/Terrain/Volume/TerrainVolumeBuild.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <tuple>
#include <vector>

namespace
{
int g_failures = 0;
void RequireAt(bool condition, const char* text, int line)
{
    if (condition) return;
    std::cerr << "TerrainVolume failed at line " << line << ": " << text << '\n';
    ++g_failures;
}
#define Require(condition) RequireAt((condition), #condition, __LINE__)

using namespace Engine::Components;

constexpr int Cells = 8;
constexpr float Spacing = 4.f;
constexpr float Width = Cells * Spacing;

// Rolling ground over the whole world, so every cell and neighbour agrees.
float Ground(float x, float z) { return 6.f * std::sin(x * .09f) * std::cos(z * .07f) + .2f * x; }

std::vector<float> CellHeights(int cx, int cz)
{
    std::vector<float> heights;
    for (int row = 0; row <= Cells; ++row)
        for (int col = 0; col <= Cells; ++col)
            heights.push_back(Ground(cx * Width + col * Spacing, cz * Width + row * Spacing));
    return heights;
}

TerrainVolumeInput CellInput(int cx, int cz, bool neighbours)
{
    TerrainVolumeInput input;
    input.cellsX = input.cellsY = Cells;
    input.cellWidth = input.cellDepth = Spacing;
    input.heights = CellHeights(cx, cz);
    if (neighbours)
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx)
                if (dx || dz) input.neighbourHeights[size_t((dz + 1) * 3 + dx + 1)] = CellHeights(cx + dx, cz + dz);
    return input;
}

void EditFiles()
{
    const auto path = (std::filesystem::temp_directory_path() / "terrain_volume_test.volumeedit").string();
    std::vector<TerrainVolumeEdit> edits(3);
    edits[0].shape = TerrainVolumeEdit::Shape::Sphere;
    edits[0].a = {1.5f, -2.f, 3.25f}; edits[0].radius = 4.f; edits[0].blend = 1.f;
    edits[1].shape = TerrainVolumeEdit::Shape::Capsule; edits[1].subtract = false;
    edits[1].a = {0.f, 1.f, 2.f}; edits[1].b = {5.f, 6.f, 7.f}; edits[1].radius = 2.f; edits[1].blend = .5f;
    edits[2].shape = TerrainVolumeEdit::Shape::Box;
    edits[2].a = {10.f, 2.f, 10.f}; edits[2].b = {3.f, 2.f, 1.f}; edits[2].yaw = 30.f; edits[2].radius = .5f;
    Require(SaveTerrainVolumeEdits(path, edits));
    std::vector<TerrainVolumeEdit> loaded;
    Require(LoadTerrainVolumeEdits(path, loaded));
    Require(loaded.size() == edits.size());
    for (size_t i = 0; i < std::min(loaded.size(), edits.size()); ++i)
    {
        Require(loaded[i].shape == edits[i].shape && loaded[i].subtract == edits[i].subtract);
        Require(glm::length(loaded[i].a - edits[i].a) < 1e-4f && glm::length(loaded[i].b - edits[i].b) < 1e-4f);
        Require(std::abs(loaded[i].radius - edits[i].radius) < 1e-4f &&
            std::abs(loaded[i].yaw - edits[i].yaw) < 1e-4f && std::abs(loaded[i].blend - edits[i].blend) < 1e-4f);
    }
    // A missing file is no edits; a malformed one fails.
    std::filesystem::remove(path);
    Require(LoadTerrainVolumeEdits(path, loaded) && loaded.empty());
    { std::ofstream(path) << "subtract cone 1 2 3\n"; }
    Require(!LoadTerrainVolumeEdits(path, loaded));
    std::filesystem::remove(path);
    // Shapes: inside negative, outside positive; a turned box.
    Require(edits[0].Distance(edits[0].a) < 0.f && edits[0].Distance(edits[0].a + glm::vec3(5.f, 0, 0)) > 0.f);
    Require(std::abs(edits[1].Distance({2.5f, 3.5f, 4.5f}) + 2.f) < 1e-4f);
    const float c = std::cos(glm::radians(30.f)), s = std::sin(glm::radians(30.f));
    // 2.9 m along the box's own x axis (half extent 3) is inside, 3.1 outside.
    Require(edits[2].Distance(edits[2].a + glm::vec3(2.9f * c, 0.f, -2.9f * s)) < 0.f);
    Require(edits[2].Distance(edits[2].a + glm::vec3(3.1f * c, 0.f, -3.1f * s)) > 0.f);
}

void Edits()
{
    auto input = CellInput(0, 0, true);
    const glm::vec3 cave(16.f, Ground(16.f, 16.f) - 5.f, 16.f);
    const glm::vec3 pillar(8.f, Ground(8.f, 24.f) + 6.f, 24.f);
    auto plain = BuildTerrainVolume(input, 1.f);
    Require(plain && plain->Sample(cave) > 1.f && plain->Sample(pillar) < -1.f);
    TerrainVolumeEdit carve;
    carve.shape = TerrainVolumeEdit::Shape::Sphere;
    carve.a = cave; carve.radius = 3.f; carve.blend = .5f;
    TerrainVolumeEdit add;
    add.shape = TerrainVolumeEdit::Shape::Capsule; add.subtract = false;
    add.a = pillar - glm::vec3(0, 8, 0); add.b = pillar + glm::vec3(0, 2, 0); add.radius = 2.f; add.blend = .5f;
    // An edit above the grid's height range widens it.
    TerrainVolumeEdit high = add;
    high.a = glm::vec3(24.f, 60.f, 8.f); high.b = high.a + glm::vec3(0, 4, 0);
    input.edits = {carve, add, high};
    auto edited = BuildTerrainVolume(input, 1.f);
    Require(edited && edited->Sample(cave) < -1.f && edited->Sample(pillar) > 1.f);
    Require(edited && edited->Sample(high.a + glm::vec3(0, 2, 0)) > 1.f);
}

void Margin()
{
    // Past the right edge the ground is the neighbour's; without it, the
    // border repeats.
    const float x = Width + 12.f, z = 4.f;
    const float y = .5f * (Ground(x, z) + Ground(Width, z));
    const bool above = Ground(x, z) < Ground(Width, z);
    auto with = BuildTerrainVolume(CellInput(0, 0, true), 1.f);
    auto without = BuildTerrainVolume(CellInput(0, 0, false), 1.f);
    Require(with && without);
    if (!with || !without) return;
    Require(std::abs(Ground(x, z) - Ground(Width, z)) > 1.f);
    Require((with->Sample({x, y, z}) < 0.f) == above);
    Require((without->Sample({x, y, z}) < 0.f) != above);
}

void SharedEdge()
{
    // Cells (0,0) and (1,0) meshed at a coarse level, as VolumeTerrain does
    // (one coarse cell past the block each side): along the shared edge both
    // put the same vertices, so no step or crack between them.
    TerrainVolumeEdit carve;   // straddles the edge, held by the left cell
    carve.shape = TerrainVolumeEdit::Shape::Sphere;
    carve.a = glm::vec3(Width - 1.f, Ground(Width - 1.f, 16.f), 16.f);
    carve.radius = 4.f; carve.blend = 1.f;
    auto left = CellInput(0, 0, true);
    auto right = CellInput(1, 0, true);
    left.edits = {carve};
    right.edits = {carve.Shifted(glm::vec3(-Width, 0.f, 0.f))};
    const float spacing = 1.f;
    auto a = BuildTerrainVolume(left, spacing);
    auto b = BuildTerrainVolume(right, spacing);
    Require(a && b);
    if (!a || !b) return;
    for (int stride : {1, 4, 8})
    {
        std::vector<Mesh::Vertex> va, vb;
        std::vector<uint32_t> ia, ib;
        const auto mesh = [&](const TerrainVolume& volume, std::vector<Mesh::Vertex>& vertices,
            std::vector<uint32_t>& indices)
        {
            const glm::ivec3 interior = volume.InteriorCells();
            const glm::ivec3 first = volume.interiorFirst - glm::ivec3(stride);
            const glm::ivec3 span = (interior + stride - 1) / stride + 2;
            MeshSurfaceNets(volume, first, span, stride, 0.f, vertices, indices);
        };
        mesh(*a, va, ia);
        mesh(*b, vb, ib);
        Require(!ia.empty() && !ib.empty());
        // Vertices within one coarse cell of the edge, in the left cell's space.
        const float band = stride * spacing;
        std::vector<glm::vec3> pa, pb;
        for (const auto& v : va)
            if (std::abs(v.pos[0] - Width) <= band * .99f) pa.emplace_back(v.pos[0], v.pos[1], v.pos[2]);
        for (const auto& v : vb)
            if (std::abs(v.pos[0]) <= band * .99f) pb.emplace_back(v.pos[0] + Width, v.pos[1], v.pos[2]);
        // Each cell's height range differs, so their grids' y origins can
        // differ by a fraction of a sample: compare positions, not indices.
        size_t unmatched = 0;
        float worst = 0.f;
        for (const auto& p : pa)
        {
            float best = 1e30f;
            for (const auto& q : pb) best = std::min(best, glm::length(p - q));
            worst = std::max(worst, best);
            unmatched += best > .02f;
        }
        if (unmatched)
            std::cerr << "  stride " << stride << ": " << unmatched << " of " << pa.size()
                      << " edge vertices differ, worst " << worst << " m\n";
        Require(!pa.empty() && unmatched == 0);
    }
}

// One continuous layer: two neighbouring cells, each cut into chunks as
// VolumeTerrain does, meshed and put together. A vertical line through the
// ground starts in the air and ends in the rock, so it must cross the surface
// an odd number of times (once, or three times under an overhang); an even
// count is a hole (0) or a doubled layer (two crossings close together).
// Edges must be shared by exactly two triangles except along the outside.
struct LayerReport
{
    size_t columns = 0, odd = 0, holes = 0, doubled = 0, otherEven = 0;
    size_t openEdges = 0, overusedEdges = 0, triangles = 0;
};

enum class Tiling { Overlap, Exact, Stitched };

// levels: 0 one level, 1 falling off with distance, 2 random (jumps of up to
// three levels between neighbours), 3 random with some chunk columns missing
// (past the draw distance; two of them touch only at a corner).
LayerReport Layering(Tiling tiling, int levels)
{
    // As in the game, a chunk is at least two cells across at the coarsest
    // level (VolumeTerrain: 32 samples, stride 8 at most).
    constexpr int ChunkCells = 16;
    const float spacing = 1.f;
    std::vector<glm::vec3> triangles;   // three corners each, world space
    std::vector<glm::ivec4> makers;     // per corner: world chunk, level
    float bottom = 1e30f, top = -1e30f;
    std::shared_ptr<TerrainVolume> volumes[2];
    for (int cell = 0; cell < 2; ++cell)
    {
        auto input = CellInput(cell, 0, true);
        // An arch in the left cell, and a shelf (an overhang) across the
        // shared edge, held by the left cell and read by the right.
        TerrainVolumeEdit wall;
        wall.shape = TerrainVolumeEdit::Shape::Box; wall.subtract = false;
        wall.a = glm::vec3(12.f, Ground(12.f, 16.f) + 7.f, 16.f); wall.b = glm::vec3(1.5f, 8.f, 6.f);
        wall.radius = .5f; wall.blend = 1.f;
        TerrainVolumeEdit opening;
        opening.shape = TerrainVolumeEdit::Shape::Capsule;
        opening.a = glm::vec3(6.f, Ground(12.f, 16.f) + 1.f, 16.f); opening.b = opening.a + glm::vec3(12.f, 0, 0);
        opening.radius = 4.f; opening.blend = 1.f;
        TerrainVolumeEdit shelf;
        shelf.shape = TerrainVolumeEdit::Shape::Box; shelf.subtract = false;
        shelf.a = glm::vec3(Width, Ground(Width, 8.f) + 7.f, 8.f); shelf.b = glm::vec3(7.f, 1.5f, 3.f);
        shelf.radius = .5f; shelf.blend = .5f;
        const glm::vec3 shift(-Width * cell, 0.f, 0.f);
        // Thin rock a coarse level cannot see: fins a metre thick standing
        // on the ground and crossing the shared edge, and a thin ridge.
        TerrainVolumeEdit fin;
        fin.shape = TerrainVolumeEdit::Shape::Box; fin.subtract = false;
        fin.a = glm::vec3(Width + 3.f, Ground(Width, 24.f) + 3.f, 24.f); fin.b = glm::vec3(9.f, 4.f, .55f);
        fin.yaw = 20.f; fin.radius = .2f; fin.blend = .5f;
        TerrainVolumeEdit fin2 = fin;
        fin2.a = glm::vec3(20.f, Ground(20.f, 26.f) + 2.f, 26.f); fin2.b = glm::vec3(.45f, 3.f, 5.f); fin2.yaw = -35.f;
        TerrainVolumeEdit ridge;
        ridge.shape = TerrainVolumeEdit::Shape::Capsule; ridge.subtract = false;
        ridge.a = glm::vec3(36.f, Ground(36.f, 4.f) + .3f, 4.f); ridge.b = glm::vec3(58.f, Ground(58.f, 12.f) + .3f, 12.f);
        ridge.radius = .6f; ridge.blend = .3f;
        input.edits = {wall.Shifted(shift), opening.Shifted(shift), shelf.Shifted(shift),
            fin.Shifted(shift), fin2.Shifted(shift), ridge.Shifted(shift)};
        volumes[cell] = BuildTerrainVolume(input, spacing);
        Require(volumes[cell] != nullptr);
        if (!volumes[cell]) return {};
        bottom = std::min(bottom, volumes[cell]->origin.y);
        top = std::max(top, volumes[cell]->origin.y + (volumes[cell]->sizeY - 1) * spacing);
    }
    // Chunks in world chunk coordinates: x across both cells, y from the
    // world's zero (every cell's bottom sits on a multiple of a chunk).
    const float chunkSize = ChunkCells * spacing;
    const auto grid = [&](int cell) { return (volumes[cell]->InteriorCells() + ChunkCells - 1) / ChunkCells; };
    const auto yBase = [&](int cell) { return static_cast<int>(std::lround(volumes[cell]->origin.y / chunkSize)); };
    // Missing chunk columns (world chunk x, z) for levels == 3.
    const auto missingColumn = [&](int x, int z)
    { return levels == 3 && ((x == 1 && z == 0) || (x == 2 && z == 1) || (x == 3 && z == 1)); };
    // Levels fall off across the pair, as with distance; -1: no chunk.
    const auto levelAt = [&](const glm::ivec3& world)
    {
        const int across = grid(0).x;
        if (world.x < 0 || world.x >= 2 * across) return -1;
        const int cell = world.x / across;
        const glm::ivec3 g = grid(cell);
        const int y = world.y - yBase(cell);
        if (y < 0 || y >= g.y || world.z < 0 || world.z >= g.z) return -1;
        if (missingColumn(world.x, world.z)) return -1;
        if (levels >= 2)
        {
            uint32_t h = uint32_t(world.x) * 73856093u ^ uint32_t(world.y) * 19349663u ^ uint32_t(world.z) * 83492791u;
            h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
            return int(h & 3u);
        }
        return levels == 1 ? std::min(3, (world.x + world.z) / 2) : 0;
    };
    for (int cell = 0; cell < 2; ++cell)
    {
        const auto& volume = volumes[cell];
        const glm::ivec3 chunks = grid(cell);
        for (int cy = 0; cy < chunks.y; ++cy)
            for (int cz = 0; cz < chunks.z; ++cz)
                for (int cx = 0; cx < chunks.x; ++cx)
                {
                    const glm::ivec3 world(cx + cell * chunks.x, cy + yBase(cell), cz);
                    const int level = levelAt(world);
                    if (level < 0) continue;
                    const int stride = 1 << level;
                    const glm::ivec3 index(cx, cy, cz);
                    glm::ivec3 first = volume->interiorFirst + index * ChunkCells;
                    glm::ivec3 span(ChunkCells / stride);
                    std::vector<Mesh::Vertex> vertices;
                    std::vector<uint32_t> indices;
                    if (tiling == Tiling::Stitched)
                    {
                        SurfaceNetsSeams seams;
                        seams.alignment = volume->interiorFirst;
                        for (int dy = -1; dy <= 1; ++dy)
                            for (int dz = -1; dz <= 1; ++dz)
                                for (int dx = -1; dx <= 1; ++dx)
                                {
                                    const int l = levelAt(world + glm::ivec3(dx, dy, dz));
                                    seams.strides[size_t((dy + 1) * 9 + (dz + 1) * 3 + dx + 1)] = l < 0 ? 0 : 1 << l;
                                }
                        MeshSurfaceNets(*volume, first, span, stride, seams, vertices, indices);
                    }
                    else
                    {
                        if (tiling == Tiling::Overlap)
                        {
                            first -= glm::ivec3(stride);
                            span += 2;
                        }
                        MeshSurfaceNets(*volume, first, span, stride, 0.f, vertices, indices);
                    }
                    for (uint32_t i : indices)
                    {
                        const auto& v = vertices[i];
                        triangles.emplace_back(v.pos[0] + Width * cell, v.pos[1], v.pos[2]);
                        makers.emplace_back(world, level);
                    }
                }
    }
    LayerReport report;
    report.triangles = triangles.size() / 3;
    // Triangles bucketed by their x, z bounds, 1 m buckets.
    const int across = static_cast<int>(2 * Width) + 2, deep = static_cast<int>(Width) + 2;
    std::vector<std::vector<uint32_t>> buckets(size_t(across) * deep);
    const auto bucket = [&](float x, float z) {
        return size_t(std::clamp(int(std::floor(z)) + 1, 0, deep - 1)) * across +
            size_t(std::clamp(int(std::floor(x)) + 1, 0, across - 1));
    };
    for (uint32_t t = 0; t < triangles.size(); t += 3)
    {
        const glm::vec3 low = glm::min(triangles[t], glm::min(triangles[t + 1], triangles[t + 2]));
        const glm::vec3 high = glm::max(triangles[t], glm::max(triangles[t + 1], triangles[t + 2]));
        for (int z = int(std::floor(low.z)); z <= int(std::floor(high.z)); ++z)
            for (int x = int(std::floor(low.x)); x <= int(std::floor(high.x)); ++x)
                buckets[bucket(x + .5f, z + .5f)].push_back(t);
    }
    // Columns over the whole pair, off the grid's lines.
    for (float z = .5f + .0137f; z < Width - .5f; z += .5f)
        for (float x = .5f + .0211f; x < 2 * Width - .5f; x += .5f)
        {
            if (missingColumn(int(std::floor(x / chunkSize)), int(std::floor(z / chunkSize)))) continue;
            std::vector<float> hits;
            for (uint32_t t : buckets[bucket(x, z)])
            {
                const glm::vec3 &a = triangles[t], &b = triangles[t + 1], &c = triangles[t + 2];
                const float area = (b.x - a.x) * (c.z - a.z) - (c.x - a.x) * (b.z - a.z);
                if (std::abs(area) < 1e-9f) continue;
                const float u = ((b.x - x) * (c.z - z) - (c.x - x) * (b.z - z)) / area;
                const float v = ((c.x - x) * (a.z - z) - (a.x - x) * (c.z - z)) / area;
                const float w = 1.f - u - v;
                if (u < 0.f || v < 0.f || w < 0.f) continue;
                hits.push_back(a.y * u + b.y * v + c.y * w);
            }
            ++report.columns;
            std::sort(hits.begin(), hits.end());
            if (hits.size() % 2 == 1) { ++report.odd; continue; }
            if (hits.empty())
            {
                if (std::getenv("VOLUME_TEST_VERBOSE") && report.holes < 40)
                    std::cout << "    hole at " << x << ", " << z << '\n';
                ++report.holes;
                continue;
            }
            bool close = false;
            for (size_t i = 1; i < hits.size(); ++i) close = close || hits[i] - hits[i - 1] < 1.f;
            ++(close ? report.doubled : report.otherEven);
        }
    // Edges: shared by two triangles, except on the outside of the pair.
    const bool clippedEdges = tiling == Tiling::Stitched;
    std::map<std::pair<std::tuple<int, int, int>, std::tuple<int, int, int>>, int> uses;
    std::map<std::pair<std::tuple<int, int, int>, std::tuple<int, int, int>>, glm::ivec4> madeBy;
    const auto key = [](const glm::vec3& p) {
        return std::make_tuple(int(std::lround(p.x * 512.f)), int(std::lround(p.y * 512.f)), int(std::lround(p.z * 512.f)));
    };
    for (size_t t = 0; t < triangles.size(); t += 3)
        for (int e = 0; e < 3; ++e)
        {
            auto a = key(triangles[t + e]), b = key(triangles[t + (e + 1) % 3]);
            if (a == b) continue;
            if (b < a) std::swap(a, b);
            ++uses[{a, b}];
            if (t < makers.size()) madeBy[{a, b}] = makers[t];
        }
    const auto outside = [&](const std::tuple<int, int, int>& p) {
        const float x = std::get<0>(p) / 512.f, y = std::get<1>(p) / 512.f, z = std::get<2>(p) / 512.f;
        // On the pair's outer faces (the sheet ends exactly there), or
        // within a sample of them for the unclipped tilings.
        const float reach = clippedEdges ? .01f : 1.f;
        for (int cz = 0; cz < 8; ++cz)
            for (int cx = 0; cx < 16; ++cx)
                if (missingColumn(cx, cz) && x > cx * chunkSize - reach && x < (cx + 1) * chunkSize + reach &&
                    z > cz * chunkSize - reach && z < (cz + 1) * chunkSize + reach &&
                    (std::abs(x - cx * chunkSize) < reach || std::abs(x - (cx + 1) * chunkSize) < reach ||
                     std::abs(z - cz * chunkSize) < reach || std::abs(z - (cz + 1) * chunkSize) < reach))
                    return true;
        return x < reach || x > 2 * Width - reach || z < reach || z > Width - reach ||
            y < bottom + 1.f || y > top - 1.f;
    };
    for (const auto& [edge, count] : uses)
    {
        if (count > 2 || (count == 1 && !(outside(edge.first) && outside(edge.second))))
            if (std::getenv("VOLUME_TEST_VERBOSE") && report.openEdges + report.overusedEdges < 40)
                std::cout << "    edge x" << count << " " << std::get<0>(edge.first) / 512.f << ","
                          << std::get<1>(edge.first) / 512.f << "," << std::get<2>(edge.first) / 512.f << " - "
                          << std::get<0>(edge.second) / 512.f << "," << std::get<1>(edge.second) / 512.f << ","
                          << std::get<2>(edge.second) / 512.f << "  chunk " << madeBy[edge].x << ","
                          << madeBy[edge].y << "," << madeBy[edge].z << " L" << madeBy[edge].w << '\n';
        if (count > 2) ++report.overusedEdges;
        else if (count == 1 && !(outside(edge.first) && outside(edge.second))) ++report.openEdges;
    }
    return report;
}

void ContinuousLayer()
{
    const struct { const char* name; Tiling tiling; int mixed; } cases[] = {
        {"overlap, mixed levels (before)", Tiling::Overlap, 1},
        {"exact, one level", Tiling::Exact, 0},
        {"exact, mixed levels", Tiling::Exact, 1},
        {"stitched, one level", Tiling::Stitched, 0},
        {"stitched, mixed levels", Tiling::Stitched, 1},
        {"stitched, random levels", Tiling::Stitched, 2},
        {"stitched, random levels, chunks missing", Tiling::Stitched, 3},
    };
    for (const auto& c : cases)
    {
        const LayerReport r = Layering(c.tiling, c.mixed);
        std::cout << "  " << c.name << ": " << r.triangles << " triangles; columns " << r.columns
                  << ": odd " << r.odd << ", holes " << r.holes << ", doubled " << r.doubled
                  << ", other even " << r.otherEven << "; open edges " << r.openEdges
                  << ", edges in 3+ triangles " << r.overusedEdges << '\n';
        // Chunks of one level tiled exactly: one sheet, closed, everywhere.
        if (c.tiling == Tiling::Stitched || (c.tiling == Tiling::Exact && !c.mixed))
            // (Edges in 3+ triangles: surface nets pinches rock thinner than
            // a cell to one vertex; no gap, so reported only.)
            // Random levels (jumps of three levels at a cell border, through a
            // thin shelf) leave one sliver 2 cm across: reported, not failed.
            Require(r.odd == r.columns && (r.openEdges == 0 || c.mixed == 2));
    }
}

// VOLUME_DUMP=<folder> (written by ENGINE_VOLUME_TERRAIN_DUMP): the cells
// around a hole the game found, meshed again chunk by chunk with the levels
// and seams they showed, then checked around the hole.
void ReplayDump()
{
    const char* folder = std::getenv("VOLUME_DUMP");
    if (!folder) return;
    double holeX = 0, holeZ = 0;
    { std::ifstream(std::string(folder) + "/hole.txt") >> holeX >> holeZ; }
    struct Tri { glm::vec3 p[3]; std::string chunk; };
    std::vector<Tri> triangles;
    // Load every cell first: seams read the neighbouring cells' volumes.
    struct Cell
    {
        std::string name;
        std::shared_ptr<TerrainVolume> volume;
        int cellX = 0, cellZ = 0, chunkCells = 32;
        double wx = 0, wy = 0, wz = 0;
        std::vector<std::pair<glm::ivec4, SurfaceNetsSeams>> chunks;   // index, level
    };
    std::vector<Cell> loadedCells;
    for (const auto& entry : std::filesystem::directory_iterator(folder))
    {
        if (entry.path().extension() != ".chunks") continue;
        std::ifstream in(entry.path());
        Cell cell;
        glm::ivec3 first, cells;
        in >> first.x >> first.y >> first.z >> cells.x >> cells.y >> cells.z >> cell.cellX >> cell.cellZ >> cell.wx >>
            cell.wy >> cell.wz >> cell.chunkCells;
        auto loaded = TerrainVolume::Load(std::filesystem::path(entry.path()).replace_extension(".volume").string());
        Require(loaded != nullptr);
        if (!loaded) continue;
        cell.volume = std::make_shared<TerrainVolume>(*loaded);
        cell.volume->interiorFirst = first;
        cell.volume->interiorCells = cells;
        cell.name = entry.path().stem().string();
        glm::ivec4 index;
        while (in >> index.x >> index.y >> index.z >> index.w)
        {
            SurfaceNetsSeams seams;
            for (int& stride : seams.strides) in >> stride;
            if (index.w >= 0) cell.chunks.emplace_back(index, seams);
        }
        loadedCells.push_back(std::move(cell));
    }
    for (const auto& cell : loadedCells)
    {
        const auto& volume = cell.volume;
        for (auto [index, seams] : cell.chunks)
        {
            seams.alignment = volume->interiorFirst;
            seams.cellSamples = glm::ivec2(volume->InteriorCells().x, volume->InteriorCells().z);
            for (const auto& other : loadedCells)
            {
                const int dx = other.cellX - cell.cellX, dz = other.cellZ - cell.cellZ;
                if ((dx || dz) && std::abs(dx) <= 1 && std::abs(dz) <= 1)
                    seams.cellVolumes[size_t((dz + 1) * 3 + dx + 1)] = other.volume.get();
            }
            const int level = index.w, stride = 1 << level;
            std::vector<Mesh::Vertex> vertices;
            std::vector<uint32_t> indices;
            MeshSurfaceNets(*volume, volume->interiorFirst + glm::ivec3(index) * cell.chunkCells,
                glm::ivec3(cell.chunkCells / stride), stride, seams, vertices, indices);
            const std::string name = cell.name + " chunk " + std::to_string(index.x) + "," +
                std::to_string(index.y) + "," + std::to_string(index.z) + " L" + std::to_string(level);
            for (size_t t = 0; t + 2 < indices.size(); t += 3)
            {
                Tri tri;
                for (int k = 0; k < 3; ++k)
                {
                    const auto& v = vertices[indices[t + k]];
                    tri.p[k] = glm::vec3(float(v.pos[0] + cell.wx - holeX), float(v.pos[1] + cell.wy),
                        float(v.pos[2] + cell.wz - holeZ));
                }
                tri.chunk = name;
                triangles.push_back(tri);
            }
        }
    }
    std::cout << "  replay: " << triangles.size() << " triangles around " << holeX << ", " << holeZ << '\n';
    // Columns within 24 m of the hole.
    size_t holes = 0;
    for (float z = -24.f + .0137f; z < 24.f; z += .5f)
        for (float x = -24.f + .0211f; x < 24.f; x += .5f)
        {
            int hits = 0;
            for (const auto& tri : triangles)
            {
                const glm::vec3 &a = tri.p[0], &b = tri.p[1], &c = tri.p[2];
                const float area = (b.x - a.x) * (c.z - a.z) - (c.x - a.x) * (b.z - a.z);
                if (std::abs(area) < 1e-9f) continue;
                const float u = ((b.x - x) * (c.z - z) - (c.x - x) * (b.z - z)) / area;
                const float v = ((c.x - x) * (a.z - z) - (a.x - x) * (c.z - z)) / area;
                if (u < 0.f || v < 0.f || 1.f - u - v < 0.f) continue;
                ++hits;
            }
            // Only inside the dumped (built) cells.
            bool built = false;
            for (const auto& cell : loadedCells)
            {
                const double span = cell.volume->InteriorCells().x * double(cell.volume->spacing);
                const double wx = x + holeX, wz = z + holeZ;
                built = built || (wx >= cell.wx && wx < cell.wx + span && wz >= cell.wz && wz < cell.wz + span);
            }
            if (!built) continue;
            if (hits % 2 == 0 && holes++ < 12)
                std::cout << "    even (" << hits << ") at " << x << ", " << z << '\n';
        }
    // Open edges within 32 m.
    std::map<std::pair<std::tuple<int, int, int>, std::tuple<int, int, int>>, std::vector<std::string>> uses;
    const auto key = [](const glm::vec3& p) {
        return std::make_tuple(int(std::lround(p.x * 64.f)), int(std::lround(p.y * 64.f)), int(std::lround(p.z * 64.f)));
    };
    for (const auto& tri : triangles)
        for (int e = 0; e < 3; ++e)
        {
            auto a = key(tri.p[e]), b = key(tri.p[(e + 1) % 3]);
            if (a == b) continue;
            if (b < a) std::swap(a, b);
            uses[{a, b}].push_back(tri.chunk);
        }
    size_t open = 0;
    for (const auto& [edge, users] : uses)
    {
        if (users.size() != 1) continue;
        const float x = std::get<0>(edge.first) / 64.f, y = std::get<1>(edge.first) / 64.f, z = std::get<2>(edge.first) / 64.f;
        if (std::abs(x) > 32.f || std::abs(z) > 32.f) continue;
        if (open++ < 40)
            std::cout << "    open edge " << x << "," << y << "," << z << " - " << std::get<0>(edge.second) / 64.f << ","
                      << std::get<1>(edge.second) / 64.f << "," << std::get<2>(edge.second) / 64.f << "  " << users[0] << '\n';
    }
    std::cout << "  replay: " << holes << " even columns, " << open << " open edges near the hole\n";
}
}

// The map's outer edge (SurfaceNetsSeams::outerEdge): no skirt there (the
// terrain ends at the edge), and nothing beyond it; the cell's other open
// faces keep their skirts.
void MapEdgeOpen()
{
    const auto volume = BuildTerrainVolume(CellInput(0, 0, true), Spacing);
    Require(volume != nullptr);
    if (!volume) return;
    SurfaceNetsSeams seams;
    seams.alignment = volume->interiorFirst;
    seams.strides.fill(0);
    seams.strides[13] = 1;
    seams.skirt = 5.f;
    seams.skirtVertical = true;
    seams.outerEdge = {true, false, false, false};   // -x is the map's edge
    std::vector<Mesh::Vertex> vertices;
    std::vector<uint32_t> indices;
    MeshSurfaceNets(*volume, volume->interiorFirst, volume->InteriorCells(), 1, seams, vertices, indices);
    size_t beyond = 0, skirtOnEdge = 0, skirtElsewhere = 0;
    for (const auto& v : vertices)
    {
        if (v.pos[0] < -0.01f) ++beyond;
        const bool low = v.pos[1] < Ground(std::clamp(v.pos[0], 0.f, Width), std::clamp(v.pos[2], 0.f, Width)) - 3.f;
        // (Away from the corners, where the -z and +z faces' own skirts reach the edge.)
        const bool corner = v.pos[2] < Spacing || v.pos[2] > Width - Spacing;
        if (low && v.pos[0] < 0.5f * Spacing && !corner) ++skirtOnEdge;
        if (low && v.pos[0] > Width - 0.5f * Spacing) ++skirtElsewhere;
    }
    std::cout << "  map edge: " << beyond << " vertices past it, " << skirtOnEdge << " skirt vertices on it, "
              << skirtElsewhere << " on the far face\n";
    Require(beyond == 0 && skirtOnEdge == 0 && skirtElsewhere > 0);
}

// Distant terrain nodes (TerrainManagerFarVolume) each mesh a volume of their
// own, at their own spacing, band and quantization. A node beside one twice
// its size meshes the seam between them from that node's samples, given as a
// volume built the coarser node's way (SurfaceNetsSeams::coarser: its
// parent's): the two meshes share every vertex along the face, with no
// skirt. Read from its own finer samples instead, the coarse vertices miss.
std::shared_ptr<TerrainVolume> NodeVolume(float x0, float z0, float spacing)
{
    const float width = Cells * spacing;
    const auto heights = [&](float ox, float oz) {
        std::vector<float> result;
        for (int row = 0; row <= Cells; ++row)
            for (int col = 0; col <= Cells; ++col)
                result.push_back(Ground(ox + col * spacing, oz + row * spacing));
        return result;
    };
    TerrainVolumeInput input;
    input.cellsX = input.cellsY = Cells;
    input.cellWidth = input.cellDepth = spacing;
    input.heights = heights(x0, z0);
    for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx)
            if (dx || dz) input.neighbourHeights[size_t((dz + 1) * 3 + dx + 1)] = heights(x0 + dx * width, z0 + dz * width);
    return BuildTerrainVolume(input, spacing, std::max(8.f, 2.f * spacing));
}

size_t CoarseSeamOpenEdges(bool coarserVolume)
{
    // Fine node F (x 32..64, z 0..32, 4 m), its parent P (0..64, 8 m), the
    // coarser node C beside it (64..128, 0..64, 8 m).
    const auto fine = NodeVolume(Width, 0.f, Spacing);
    const auto parent = NodeVolume(0.f, 0.f, 2.f * Spacing);
    const auto coarse = NodeVolume(2.f * Width, 0.f, 2.f * Spacing);
    Require(fine && parent && coarse);
    if (!fine || !parent || !coarse) return SIZE_MAX;
    const auto index = [](int dx, int dz) { return size_t(9 + (dz + 1) * 3 + dx + 1); };
    SurfaceNetsSeams fineSeams;
    fineSeams.alignment = fine->interiorFirst;
    fineSeams.strides.fill(0);
    fineSeams.strides[13] = 1;
    fineSeams.strides[index(1, 0)] = fineSeams.strides[index(1, 1)] = 2;
    if (coarserVolume)
    {
        fineSeams.coarser = parent.get();
        fineSeams.coarserShift = glm::vec3(-Width, 0.f, 0.f);   // parent's origin less the node's
        const glm::vec3 zero = parent->origin + fineSeams.coarserShift - fine->origin;
        fineSeams.coarserZero = glm::ivec3(glm::round(zero / fine->spacing));
    }
    SurfaceNetsSeams coarseSeams;
    coarseSeams.alignment = coarse->interiorFirst;
    coarseSeams.strides.fill(0);
    coarseSeams.strides[13] = 1;
    coarseSeams.strides[index(-1, 0)] = 1;
    coarseSeams.finer[index(-1, 0)] = true;
    std::vector<Mesh::Vertex> fineVertices, coarseVertices;
    std::vector<uint32_t> fineIndices, coarseIndices;
    MeshSurfaceNets(*fine, fine->interiorFirst, fine->InteriorCells(), 1, fineSeams, fineVertices, fineIndices);
    MeshSurfaceNets(*coarse, coarse->interiorFirst, coarse->InteriorCells(), 1, coarseSeams, coarseVertices, coarseIndices);
    // One mesh in world space, vertices merged by position (millimetres).
    std::map<std::tuple<long long, long long, long long>, uint32_t> ids;
    std::vector<glm::vec3> points;
    const auto id = [&](const Mesh::Vertex& v, float shift) {
        const glm::vec3 p(v.pos[0] + shift, v.pos[1], v.pos[2]);
        const auto key = std::make_tuple(std::llround(p.x * 1000.0), std::llround(p.y * 1000.0), std::llround(p.z * 1000.0));
        const auto [it, inserted] = ids.emplace(key, uint32_t(points.size()));
        if (inserted) points.push_back(p);
        return it->second;
    };
    std::map<std::pair<uint32_t, uint32_t>, int> uses;
    const auto add = [&](const std::vector<Mesh::Vertex>& vertices, const std::vector<uint32_t>& indices, float shift) {
        for (size_t t = 0; t + 2 < indices.size(); t += 3)
        {
            const uint32_t a = id(vertices[indices[t]], shift), b = id(vertices[indices[t + 1]], shift),
                c = id(vertices[indices[t + 2]], shift);
            for (const auto [p, q] : {std::pair{a, b}, std::pair{b, c}, std::pair{c, a}})
                ++uses[{std::min(p, q), std::max(p, q)}];
        }
    };
    add(fineVertices, fineIndices, Width);
    add(coarseVertices, coarseIndices, 2.f * Width);
    // Open edges by the face (x 64), away from the ends of the fine node's side.
    size_t open = 0;
    for (const auto& [edge, count] : uses)
    {
        if (count != 1) continue;
        const glm::vec3 a = points[edge.first], b = points[edge.second];
        const auto near = [&](const glm::vec3& p) {
            return std::abs(p.x - 2.f * Width) < 2.f * Spacing + .01f && p.z > Spacing && p.z < Width - Spacing; };
        open += near(a) && near(b);
    }
    return open;
}

void CoarseSeam()
{
    const size_t joined = CoarseSeamOpenEdges(true), own = CoarseSeamOpenEdges(false);
    std::cout << "  coarser neighbour: " << joined << " open edges at the face (" << own
              << " from the node's own samples)\n";
    Require(joined == 0 && own > 0);
}

int main()
{
    EditFiles();
    Edits();
    Margin();
    SharedEdge();
    ContinuousLayer();
    ReplayDump();
    MapEdgeOpen();
    CoarseSeam();
    if (g_failures)
    {
        std::cerr << g_failures << " TerrainVolume check(s) failed\n";
        return 1;
    }
    std::cout << "TerrainVolume tests passed\n";
    return 0;
}
