// Volume terrain detail chunks (VolumeTerrain::detailDistance, todo.md 10a/10b):
// the shell-only mesher (only fine cells near the surface) gives the very mesh
// the full walk gives, seams included, and the time a 4x chunk with a 16 m
// wall takes either way.
#include "Core/Components/Terrain/Volume/VolumeTerrain.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace Engine::Components;

namespace
{
int g_failures = 0;
void Check(bool ok, const char* what)
{
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++g_failures;
}

// A 128 m cell (64 x 64 quads of 2 m) of gently rolling ground around 10 m,
// with a 16 m wall (10 m to 26 m), turned 25 degrees, at detail 4.
TerrainVolumeInput WallCell()
{
    TerrainVolumeInput input;
    input.cellsX = input.cellsY = 64;
    input.cellWidth = input.cellDepth = 2.f;
    input.heights.resize(size_t(65) * 65);
    for (int z = 0; z <= 64; ++z)
        for (int x = 0; x <= 64; ++x)
            input.heights[size_t(z) * 65 + x] = 10.f + 1.5f * std::sin(x * .21f) + 1.2f * std::cos(z * .17f);
    TerrainVolumeEdit wall;
    wall.shape = TerrainVolumeEdit::Shape::Box;
    wall.subtract = false;
    wall.a = {32.f, 18.f, 30.f};
    wall.b = {14.f, 8.f, 1.2f};
    wall.yaw = 25.f;
    wall.radius = .2f;
    wall.blend = .5f;
    wall.detail = 4;
    input.edits.push_back(wall);
    // A small rubble mound beside it (a sphere the coarse samples barely see).
    TerrainVolumeEdit mound;
    mound.shape = TerrainVolumeEdit::Shape::Sphere;
    mound.subtract = false;
    mound.a = {18.f, 11.f, 44.f};
    mound.radius = 1.4f;
    mound.blend = .3f;
    mound.detail = 4;
    input.edits.push_back(mound);
    return input;
}

struct Case
{
    const char* name;
    int detail;   // the chunk's own
    // Neighbour strides by offset; default level 0 everywhere, none above.
    std::array<int, 27> strides;
};

std::array<int, 27> Strides(int fill)
{
    std::array<int, 27> s{};
    for (int dy = -1; dy <= 1; ++dy)
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx)
                s[size_t((dy + 1) * 9 + (dz + 1) * 3 + dx + 1)] = dy > 0 ? 0 : fill;
    s[13] = 1;
    return s;
}
size_t At(int dx, int dy, int dz) { return size_t((dy + 1) * 9 + (dz + 1) * 3 + dx + 1); }

bool SameVertex(const Mesh::Vertex& a, const Mesh::Vertex& b)
{
    return std::memcmp(a.pos, b.pos, sizeof(a.pos)) == 0 && std::memcmp(a.normal, b.normal, sizeof(a.normal)) == 0 &&
        std::memcmp(a.uv, b.uv, sizeof(a.uv)) == 0;
}
}

int main(int argc, char** argv)
{
    const bool timingOnly = argc > 1 && std::string(argv[1]) == "--timing";
    const TerrainVolumeInput input = WallCell();
    const auto volume = BuildTerrainVolume(input, 2.f, 8.f);
    Check(volume != nullptr, "wall cell builds a volume");
    if (!volume) return 1;
    const TerrainDensityField field(input, 10.f * volume->spacing, 2.f * volume->spacing);
    std::array<std::shared_ptr<const TerrainVolume>, 9> cellVolumes{};
    cellVolumes[4] = volume;
    const glm::ivec3 alignment = volume->interiorFirst;
    const glm::ivec2 cellSamples(volume->InteriorCells().x, volume->InteriorCells().z);
    const int cells = 32;
    // The chunk holding the wall: x, z 0..64 m, y 0..64 m above the bottom.
    const glm::ivec3 first = volume->interiorFirst + glm::ivec3(0, 1, 0) * cells;
    std::printf("volume %d x %d x %d samples, bottom %.0f m; chunk from sample (%d, %d, %d)\n",
        volume->sizeX, volume->sizeY, volume->sizeZ, volume->origin.y, first.x, first.y, first.z);

    std::vector<Case> cases;
    cases.push_back({"4x, level-0 neighbours", 4, Strides(1)});
    {
        auto s = Strides(1);
        s[At(-1, 0, 0)] = 2;     // a level-1 chunk west
        s[At(0, 0, -1)] = 4;     // level 2 north
        s[At(1, 0, 0)] = -4;     // a detail chunk east (owns the shared edges)
        s[At(0, 0, 1)] = 0;      // nothing south (the sheet ends, skirted)
        s[At(-1, 0, -1)] = 4;
        s[At(0, -1, 0)] = 2;
        cases.push_back({"4x, mixed neighbours", 4, s});
    }
    {
        auto s = Strides(1);
        s[At(1, 0, 0)] = -4;     // a 4x neighbour: this 2x chunk meshes at stride 2 in its lattice
        s[At(-1, 0, 0)] = 8;
        cases.push_back({"2x beside a 4x chunk", 2, s});
    }
    cases.push_back({"2x, level-0 neighbours", 2, Strides(1)});

    for (const Case& c : cases)
    {
        VolumeTerrain::Key key;
        key.level = 0;
        key.detail = c.detail;
        key.strides = c.strides;
        int factor = key.detail;
        for (int stride : key.strides)
            if (stride < 0) factor = std::max(factor, -stride);
        // Best of three each way.
        std::vector<Mesh::Vertex> fullVertices, shellVertices;
        std::vector<uint32_t> fullIndices, shellIndices;
        DetailMeshTimings full{1e30, 1e30}, shell{1e30, 1e30};
        for (int run = 0; run < (timingOnly ? 3 : 2); ++run)
        {
            DetailMeshTimings t;
            MeshDetailChunk(*volume, cellVolumes, alignment, cellSamples, field, first, cells, key, factor,
                fullVertices, fullIndices, false, &t);
            full.fillMs = std::min(full.fillMs, t.fillMs);
            full.meshMs = std::min(full.meshMs, t.meshMs);
            MeshDetailChunk(*volume, cellVolumes, alignment, cellSamples, field, first, cells, key, factor,
                shellVertices, shellIndices, true, &t);
            shell.fillMs = std::min(shell.fillMs, t.fillMs);
            shell.meshMs = std::min(shell.meshMs, t.meshMs);
        }
        std::printf("%s (lattice x%d): %zu triangles; full walk fill %.0f ms + mesh %.0f ms = %.0f ms; "
            "shell fill %.0f ms + mesh %.0f ms = %.0f ms\n", c.name, factor, fullIndices.size() / 3,
            full.fillMs, full.meshMs, full.fillMs + full.meshMs, shell.fillMs, shell.meshMs,
            shell.fillMs + shell.meshMs);
        if (timingOnly) continue;
        const std::string name = c.name;
        Check(fullIndices.size() > 3000, (name + ": the full walk finds the wall and the ground").c_str());
        Check(fullIndices == shellIndices, (name + ": shell mesh has the same triangles").c_str());
        bool same = fullVertices.size() == shellVertices.size();
        for (size_t i = 0; same && i < fullVertices.size(); ++i) same = SameVertex(fullVertices[i], shellVertices[i]);
        Check(same, (name + ": shell mesh has the same vertices (bit for bit)").c_str());
        // The seam vertices (within a coarse sample of the chunk's faces, or
        // past them: the neighbours' own) in particular.
        const glm::vec3 low = volume->origin + glm::vec3(first) * volume->spacing;
        const glm::vec3 high = low + glm::vec3(float(cells) * volume->spacing);
        size_t seam = 0, seamSame = 0;
        for (size_t i = 0; i < fullVertices.size(); ++i)
        {
            const auto& v = fullVertices[i];
            bool onFace = false;
            for (int axis = 0; axis < 3; ++axis)
                onFace = onFace || v.pos[axis] < low[axis] + volume->spacing ||
                    v.pos[axis] > high[axis] - volume->spacing;
            if (!onFace) continue;
            ++seam;
            seamSame += i < shellVertices.size() && SameVertex(v, shellVertices[i]);
        }
        std::printf("  %zu vertices on the chunk's faces, %zu identical\n", seam, seamSame);
        Check(seam > 0 && seam == seamSame, (name + ": seam vertices identical").c_str());
        Check(shell.meshMs < full.meshMs, (name + ": shell meshing is faster").c_str());
    }
    std::printf(g_failures ? "%d FAILED\n" : "all passed\n", g_failures);
    return g_failures ? 1 : 0;
}
