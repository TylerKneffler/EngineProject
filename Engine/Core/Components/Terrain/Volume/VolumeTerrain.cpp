#include "Core/Components/Terrain/Volume/VolumeTerrain.h"
#include "Core/Components/Terrain/TerrainEvents.h"

#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Physics/MeshObjectCollider.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Components/Terrain/Terrain.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Terrain/Objects/TerrainBatchAppearance.h"
#include "Core/Components/Terrain/Volume/TerrainVolumeBuild.h"
#include "Core/Scene/Object.h"
#include "Core/Rendering/Instancing/SharedMeshBuffers.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Scene/Scene.h"
#include <algorithm>
#include <cstring>
#include <chrono>
#include <atomic>
#include <map>
#include <deque>
#include <fstream>
#include <future>
#include <filesystem>
#include <unordered_map>
#include <tuple>
#include <mutex>
#include <cstdio>
#include <cstdlib>
#include <thread>

namespace Engine::Components
{
namespace
{
constexpr int LevelCount = 4;

// Shared by every volume (a landscape loads dozens of cells at once): density
// builds and chunk meshing jobs in flight, each capped.
std::atomic<int> g_builds{0};
std::atomic<int> g_meshJobs{0};
// GPU buffers of finished chunks are installed under one budget per frame
// for all volumes of a scene (main thread only): jobs finish in bursts.
// ENGINE_VOLUME_INSTALL_MS overrides the 2 ms.
struct InstallBudget
{
    uint64_t frame = UINT64_MAX;
    double usedMs = 0.0;
    int installs = 0;
};
std::map<const void*, InstallBudget> g_installBudgets;
// Replaced chunk meshes, released a few a frame (main thread only): a
// group's swap replaced ~100 at once and released their GPU buffers on the
// spot, up to 7 ms a cell (meadow walk, 2026-11-24).
struct RetiredMeshes
{
    uint64_t frame = UINT64_MAX;
    std::deque<std::unique_ptr<Engine::Components::Mesh>> meshes;
};
std::map<const void*, RetiredMeshes> g_retiredMeshes;
// The frame volumes step by: the scene clock while playing; in edit mode
// that clock stands still (every update read the same frame, so no level
// step was ever shown and the upload budget never renewed), so the editor
// advances a count of its own (VolumeTerrain::AdvanceEditorFrame).
std::atomic<uint64_t> g_editorFrame{0};
uint64_t FrameOf(const Engine::Scene::Scene& scene)
{
    return scene.HasStarted() ? scene.GetFrameIndex() : (uint64_t(1) << 63) | g_editorFrame.load();
}

void ReleaseRetiredMeshes(const void* scene, uint64_t frame)
{
    auto& retired = g_retiredMeshes[scene];
    if (retired.frame == frame) return;
    retired.frame = frame;
    const auto start = std::chrono::steady_clock::now();
    const size_t queued = retired.meshes.size();
    // Destroyed on a worker: each chunk mesh's committed D3D12 buffers took
    // ~1 ms to release on the main thread (23 m/s walk: 2058 meshes, a 1 ms
    // budget spent every frame, a backlog of up to 360). The meshes have no
    // owner object (no scene hooks), are no longer drawn, and command packets
    // that still bind their buffers hold references of their own.
    // ENGINE_VOLUME_ASYNC_RELEASE=0 releases on the main thread (A/B).
    static const bool async = [] {
        const char* value = std::getenv("ENGINE_VOLUME_ASYNC_RELEASE");
        return !(value && value[0] == '0');
    }();
    static std::future<void> releasing;
    if (async && !retired.meshes.empty() &&
        (!releasing.valid() || releasing.wait_for(std::chrono::seconds(0)) == std::future_status::ready))
    {
        if (releasing.valid()) releasing.get();
        releasing = std::async(std::launch::async,
            [meshes = std::move(retired.meshes)]() mutable { meshes.clear(); });
        retired.meshes.clear();
    }
    while (!retired.meshes.empty() && !async &&
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() < 1.0)
        retired.meshes.pop_front();
    static const bool log = std::getenv("ENGINE_VOLUME_TERRAIN_LOG") != nullptr;
    if (log && queued)
        std::printf("[VolumeRetire] frame %llu released %zu of %zu in %.2f ms\n",
            static_cast<unsigned long long>(frame), queued - retired.meshes.size(), queued,
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
}
double InstallBudgetMs()
{
    static const double budget = [] {
        const char* value = std::getenv("ENGINE_VOLUME_INSTALL_MS");
        return value && *value ? std::max(.1, std::atof(value)) : 2.0;
    }();
    return budget;
}
constexpr int MaxBuilds = 2;
int MaxMeshJobs()
{
    static const int jobs = std::clamp(static_cast<int>(std::thread::hardware_concurrency()) / 2, 1, 6);
    return jobs;
}
// Decrements a counter when a job ends, however it ends.
struct JobSlot
{
    std::atomic<int>* counter;
    ~JobSlot() { counter->fetch_sub(1); }
};

// Layer 0 (flat) and 1 (steep) weights in the terrain shader's vertex
// channels, by slope; uv for the paint map's place (unused without one).
void ApplySlopeWeights(std::vector<Mesh::Vertex>& vertices, float start, float end, float extent)
{
    start = std::min(start, end - 1.e-3f);
    for (auto& vertex : vertices)
    {
        const float t = std::clamp((1.f - vertex.normal[1] - start) / (end - start), 0.f, 1.f);
        const float steep = t * t * (3.f - 2.f * t);
        vertex.uvChannels[2][0] = 1.f - steep;
        vertex.uvChannels[2][1] = steep;
        vertex.uvChannels[2][2] = vertex.uvChannels[2][3] = 0.f;
        vertex.uvChannels[3][0] = vertex.uvChannels[3][1] = 0.f;
        vertex.uv[0] = std::clamp(vertex.pos[0] / std::max(extent, 1.f), 0.f, 1.f);
        vertex.uv[1] = std::clamp(vertex.pos[2] / std::max(extent, 1.f), 0.f, 1.f);
        // The terrain shader adds textured layers onto the vertex colour,
        // which carries untextured layers' colours (Terrain::BuildVertex):
        // none here.
        vertex.color[0] = vertex.color[1] = vertex.color[2] = 0.f;
        vertex.color[3] = 1.f;
    }
}

using RockSurface = VolumeTerrain::RockSlice;
// ENGINE_VOLUME_TERRAIN_LOG: paint time on meshing workers (microseconds)
// and vertices painted, over the run.
std::atomic<uint64_t> g_paintMicroseconds{0}, g_paintVertices{0};

// The paint at each vertex: the painter's (the paint rules at the vertex's
// own position, height and normal) or else the terrain's painted grid at its
// ground position; then the steep layer on steep faces, overhangs and
// ceilings, and the scanned rock blended over those (when there is one) by
// the same slope. Lushness (uvChannels1.w) as Terrain::BuildVertex has it.
void ApplyPaintWeights(std::vector<Mesh::Vertex>& vertices, const VolumeTerrain::Paint& paint,
    int steepLayer, float start, float end, const RockSurface& rock)
{
    start = std::min(start, end - 1.e-3f);
    const size_t layers = std::min<size_t>(paint.layers, 6);
    const auto grid = [&](const std::vector<float>& values, size_t stride, size_t layer,
        int col, int row, float tx, float tz)
    {
        const auto at = [&](int c, int r) {
            c = std::clamp(c, 0, paint.cellsX);
            r = std::clamp(r, 0, paint.cellsY);
            const size_t i = (size_t(r) * (paint.cellsX + 1) + c) * stride + layer;
            return i < values.size() ? values[i] : 0.f;
        };
        return (at(col, row) * (1 - tx) + at(col + 1, row) * tx) * (1 - tz) +
            (at(col, row + 1) * (1 - tx) + at(col + 1, row + 1) * tx) * tz;
    };
    for (size_t index = 0; index < vertices.size(); ++index)
    {
        auto& vertex = vertices[index];
        const float fx = std::clamp(vertex.pos[0] / paint.cellWidth, 0.f, float(paint.cellsX));
        const float fz = std::clamp(vertex.pos[2] / paint.cellDepth, 0.f, float(paint.cellsY));
        const int col = std::min(int(fx), paint.cellsX - 1), row = std::min(int(fz), paint.cellsY - 1);
        const float tx = fx - col, tz = fz - row;
        const float t = std::clamp((1.f - vertex.normal[1] - start) / (end - start), 0.f, 1.f);
        const float steep = t * t * (3.f - 2.f * t);
        for (size_t layer = 0; layer < 6; ++layer)
        {
            float w = 0.f;
            if (layer < layers) w = grid(paint.weights, paint.layers, layer, col, row, tx, tz);
            w = w * (1.f - steep) + (int(layer) == steepLayer ? steep : 0.f);
            vertex.uvChannels[2 + layer / 4][layer % 4] = w;
        }
        vertex.uvChannels[1][3] = paint.lushness.empty() ? 0.f : grid(paint.lushness, 1, 0, col, row, tx, tz);
        vertex.uv[0] = std::clamp(vertex.pos[0] / (paint.cellsX * paint.cellWidth), 0.f, 1.f);
        vertex.uv[1] = std::clamp(vertex.pos[2] / (paint.cellsY * paint.cellDepth), 0.f, 1.f);
        vertex.color[0] = vertex.color[1] = vertex.color[2] = 0.f;
        vertex.color[3] = 1.f;
        if (rock.slice >= 0)
        {
            // uvChannels4: repeats per metre, -, -(slice + 1), blend; tint in
            // uvChannels0.zw and uvChannels1.z.
            vertex.uvChannels[4][0] = rock.repeatsPerMetre;
            vertex.uvChannels[4][1] = 0.f;
            vertex.uvChannels[4][2] = -(static_cast<float>(rock.slice) + 1.f);
            vertex.uvChannels[4][3] = steep;
            vertex.uvChannels[0][2] = rock.tint.x;
            vertex.uvChannels[0][3] = rock.tint.y;
            vertex.uvChannels[1][2] = rock.tint.z;
        }
    }
}

// Geomorph targets (.md/lod_transition_research.md, plan 2): each vertex of a
// chunk at stride s also stores the next coarser level's surface (stride 2s)
// straight above or below it, and the distance at which the chunk becomes
// that level; Object.hlsl moves it there over the last 30 % of the range, so
// the level swap happens between matching shapes. uvChannels3.z: height to
// the coarse surface; uvChannels3.w: the switch distance, negative where the
// coarse surface faces down; uvChannels0.xy: the coarse normal's x, z.
// Vertices with no coarse surface over them keep 0 (no morph).
void ApplyGeomorphTargets(std::vector<Mesh::Vertex>& vertices, const TerrainVolume& volume,
    const glm::ivec3& first, int cells, int stride, float switchDistance)
{
    if (vertices.empty() || switchDistance <= 0.f) return;
    const int coarseStride = stride * 2;
    std::vector<Mesh::Vertex> coarse;
    std::vector<uint32_t> indices;
    MeshSurfaceNets(volume, first, glm::ivec3(std::max(cells / coarseStride, 1)), coarseStride, 0.f, coarse, indices);
    if (indices.size() < 3) return;
    // Coarse triangles binned by their x, z bounds on a grid of the coarse spacing.
    float minX = coarse[0].pos[0], minZ = coarse[0].pos[2], maxX = minX, maxZ = minZ;
    for (const auto& v : coarse)
    {
        minX = std::min(minX, v.pos[0]); maxX = std::max(maxX, v.pos[0]);
        minZ = std::min(minZ, v.pos[2]); maxZ = std::max(maxZ, v.pos[2]);
    }
    const float bin = std::max(volume.spacing * coarseStride, 1e-3f);
    const int binsX = std::max(1, int(std::ceil((maxX - minX) / bin)) + 1);
    const int binsZ = std::max(1, int(std::ceil((maxZ - minZ) / bin)) + 1);
    std::vector<std::vector<uint32_t>> bins(size_t(binsX) * binsZ);
    for (uint32_t t = 0; t + 2 < indices.size(); t += 3)
    {
        const auto& a = coarse[indices[t]], & b = coarse[indices[t + 1]], & c = coarse[indices[t + 2]];
        const int x0 = std::clamp(int((std::min({a.pos[0], b.pos[0], c.pos[0]}) - minX) / bin), 0, binsX - 1);
        const int x1 = std::clamp(int((std::max({a.pos[0], b.pos[0], c.pos[0]}) - minX) / bin), 0, binsX - 1);
        const int z0 = std::clamp(int((std::min({a.pos[2], b.pos[2], c.pos[2]}) - minZ) / bin), 0, binsZ - 1);
        const int z1 = std::clamp(int((std::max({a.pos[2], b.pos[2], c.pos[2]}) - minZ) / bin), 0, binsZ - 1);
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x) bins[size_t(z) * binsX + x].push_back(t);
    }
    size_t assigned = 0;
    double travel = 0.0;
    for (auto& vertex : vertices)
    {
        // Seams and skirts stay put: a block's outer ring of cells is shared
        // with its neighbours (the finer block meshes the seam from the
        // coarser block's outer vertices, SurfaceNetsSeams), and vertices
        // past the block are the neighbours' own. Each block morphs toward
        // its own coarse level, so moving them opened cracks (the lake's
        // sky-white staircases, 2026-11-27). The second ring morphs half
        // way so the frozen rim has no step.
        float rim = 1.f;
        for (int axis = 0; axis < 3; ++axis)
        {
            const float s = (vertex.pos[axis] - volume.origin[axis]) / volume.spacing - float(first[axis]);
            const float inward = std::min(s, float(cells) - s) / float(stride);   // cells to the nearer face
            rim = std::min(rim, std::clamp(inward - 1.f, 0.f, 1.f));
        }
        if (rim <= 0.f) continue;
        const float px = vertex.pos[0], pz = vertex.pos[2];
        const int bx = int((px - minX) / bin), bz = int((pz - minZ) / bin);
        if (bx < 0 || bz < 0 || bx >= binsX || bz >= binsZ) continue;
        float bestDelta = 0.f, bestDistance = std::numeric_limits<float>::max();
        glm::vec3 bestNormal(0.f, 1.f, 0.f);
        for (const uint32_t t : bins[size_t(bz) * binsX + bx])
        {
            const auto& a = coarse[indices[t]], & b = coarse[indices[t + 1]], & c = coarse[indices[t + 2]];
            const float d = (b.pos[2] - c.pos[2]) * (a.pos[0] - c.pos[0]) + (c.pos[0] - b.pos[0]) * (a.pos[2] - c.pos[2]);
            if (std::abs(d) < 1e-8f) continue;   // vertical in x, z
            const float wa = ((b.pos[2] - c.pos[2]) * (px - c.pos[0]) + (c.pos[0] - b.pos[0]) * (pz - c.pos[2])) / d;
            const float wb = ((c.pos[2] - a.pos[2]) * (px - c.pos[0]) + (a.pos[0] - c.pos[0]) * (pz - c.pos[2])) / d;
            const float wc = 1.f - wa - wb;
            const float slack = -1e-4f;
            if (wa < slack || wb < slack || wc < slack) continue;
            const float y = wa * a.pos[1] + wb * b.pos[1] + wc * c.pos[1];
            const float distance = std::abs(y - vertex.pos[1]);
            if (distance >= bestDistance) continue;
            bestDistance = distance;
            bestDelta = y - vertex.pos[1];
            bestNormal = glm::vec3(wa * a.normal[0] + wb * b.normal[0] + wc * c.normal[0],
                wa * a.normal[1] + wb * b.normal[1] + wc * c.normal[1],
                wa * a.normal[2] + wb * b.normal[2] + wc * c.normal[2]);
        }
        // Nothing under it, or a different sheet (an overhang's other side):
        // no morph rather than a long jump.
        if (bestDistance > volume.spacing * coarseStride * 2.f) continue;
        bestDelta *= rim;
        bestNormal = glm::mix(glm::vec3(vertex.normal[0], vertex.normal[1], vertex.normal[2]), bestNormal, rim);
        ++assigned;
        travel += std::abs(bestDelta);
        const float length = glm::length(bestNormal);
        if (length > 1e-6f) bestNormal /= length;
        vertex.uvChannels[3][2] = bestDelta;
        vertex.uvChannels[3][3] = bestNormal.y >= 0.f ? switchDistance : -switchDistance;
        vertex.uvChannels[0][0] = bestNormal.x;
        vertex.uvChannels[0][1] = bestNormal.z;
    }
    // ENGINE_VOLUME_TERRAIN_LOG=1: how many vertices got a coarse target and how far they move.
    static const bool log = std::getenv("ENGINE_VOLUME_TERRAIN_LOG") != nullptr;
    static std::atomic<uint64_t> jobs{0};
    if (log && (++jobs % 50) == 0)
        std::printf("[Geomorph] stride %d: %zu of %zu vertices morph, mean travel %.2f m\n", stride, assigned,
            vertices.size(), assigned ? travel / double(assigned) : 0.0);
}

// A detail chunk (VolumeTerrain::detailDistance): the density on a lattice
// `factor` times finer than the volume's, over the chunk and `Margin` coarse
// cells around it, then meshed there with the chunk's seams in that lattice.
//   * Samples on the coarse lattice are the coarse volume's own (this cell's or
//     a neighbour's), so the coarse vertices of the chunks around come out
//     exactly as those chunks compute them, and the sheets join.
//   * Other samples inside a detail chunk (this one or a detail neighbour)
//     come from the density the volume was built from, where the surface may
//     pass (the coarse cell crosses zero, lies within two coarse cells of it,
//     or a density edit reaches it); elsewhere, and outside detail chunks,
//     they interpolate the coarse lattice, which the mesher reads there anyway.
int FloorDiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
}

void MeshDetailChunk(const TerrainVolume& volume,
    const std::array<std::shared_ptr<const TerrainVolume>, 9>& cellVolumes, const glm::ivec3& alignment,
    const glm::ivec2& cellSamples, const TerrainDensityField& field, const glm::ivec3& first, int cells,
    const VolumeTerrain::Key& key, int factor, std::vector<Mesh::Vertex>& vertices, std::vector<uint32_t>& indices,
    bool shellOnly, DetailMeshTimings* timings)
{
    vertices.clear();
    indices.clear();
    // Coarse cells around the chunk: a coarser neighbour's vertex next to the
    // chunk reads its cell and half a cell more (normals), stride n: 1.5 n.
    int coarsest = 1;
    for (int stride : key.strides) coarsest = std::max(coarsest, stride);
    const int Margin = std::max(4, (3 * coarsest + 1) / 2 + 2);
    const auto coarse = [&](const glm::ivec3& g) -> float
    {
        if (cellSamples.x > 0 && cellSamples.y > 0)
        {
            const int cx = FloorDiv(g.x - alignment.x, cellSamples.x);
            const int cz = FloorDiv(g.z - alignment.z, cellSamples.y);
            if ((cx || cz) && std::abs(cx) <= 1 && std::abs(cz) <= 1)
                if (const TerrainVolume* other = cellVolumes[size_t((cz + 1) * 3 + cx + 1)].get())
                {
                    const int dy = static_cast<int>(std::lround((volume.origin.y - other->origin.y) / volume.spacing));
                    return other->At(g.x - cx * cellSamples.x, g.y + dy, g.z - cz * cellSamples.y);
                }
        }
        return volume.At(g.x, g.y, g.z);
    };
    // Detail chunks among the 27 (coarse sample boxes, closed).
    std::vector<std::pair<glm::ivec3, glm::ivec3>> detailBoxes;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx)
            {
                const int stride = key.strides[size_t((dy + 1) * 9 + (dz + 1) * 3 + dx + 1)];
                if (stride >= 0) continue;
                const glm::ivec3 low = first + glm::ivec3(dx, dy, dz) * cells;
                detailBoxes.emplace_back(low, low + glm::ivec3(cells));
            }
    const auto fillStart = std::chrono::steady_clock::now();
    const glm::ivec3 base = first - glm::ivec3(Margin);
    auto fine = std::make_shared<TerrainVolume>();
    fine->spacing = volume.spacing / float(factor);
    fine->origin = volume.origin + glm::vec3(base) * volume.spacing;
    fine->unitsPerMetre = volume.unitsPerMetre;
    const int across = (cells + 2 * Margin) * factor;
    fine->sizeX = fine->sizeY = fine->sizeZ = across + 1;
    fine->interiorFirst = glm::ivec3(Margin * factor);
    fine->interiorCells = glm::ivec3(cells * factor);
    const int c = fine->chunkSamples = 32;
    fine->chunksX = fine->chunksY = fine->chunksZ = (across + 1 + c - 1) / c;
    fine->chunks.resize(size_t(fine->chunksX) * fine->chunksY * fine->chunksZ);
    const float limit = std::min(8.f, 32767.f / std::max(volume.unitsPerMetre, 1.f));
    const auto quantize = [&](float metres)
    { return static_cast<int16_t>(std::lround(std::clamp(metres, -limit, limit) * fine->unitsPerMetre)); };
    const float nearSurface = 2.f * volume.spacing;
    // Coarse sample box -> object space, for the edits' bounds.
    const auto boxOf = [&](const glm::ivec3& low, const glm::ivec3& high, glm::vec3& a, glm::vec3& b) {
        a = volume.origin + glm::vec3(low) * volume.spacing;
        b = volume.origin + glm::vec3(high) * volume.spacing;
    };
    // Whether a coarse cell's fine samples need the density: the surface may
    // pass (corners differ in sign or lie near zero) or a density edit
    // reaches it (a small shape the coarse samples miss).
    const auto wantsDensity = [&](const glm::ivec3& ci, const std::array<float, 8>& corners)
    {
        bool solid = false, air = false;
        float nearest = 1e30f;
        for (float value : corners)
        {
            solid = solid || value > 0.f;
            air = air || value <= 0.f;
            nearest = std::min(nearest, std::abs(value));
        }
        if ((solid && air) || nearest < nearSurface) return true;
        glm::vec3 a, b;
        boxOf(ci, ci + glm::ivec3(1), a, b);
        return field.EditsReach(a, b);
    };
    const auto inDetail = [&](const glm::ivec3& ci)
    {
        for (const auto& [low, high] : detailBoxes)
            if (glm::all(glm::greaterThanEqual(ci, low)) && glm::all(glm::lessThan(ci, high))) return true;
        return false;
    };
    struct CoarseCell { bool density = false; std::array<float, 8> corners{}; };
    for (int cy = 0; cy < fine->chunksY; ++cy)
        for (int cz = 0; cz < fine->chunksZ; ++cz)
            for (int cx = 0; cx < fine->chunksX; ++cx)
            {
                auto& chunk = fine->chunks[(size_t(cy) * fine->chunksZ + cz) * fine->chunksX + cx];
                const glm::ivec3 f0 = glm::ivec3(cx, cy, cz) * c;
                // The coarse samples around this fine chunk: uniform there and
                // no detail chunk inside, it is uniform too.
                const glm::ivec3 c0 = base + glm::ivec3(glm::floor(glm::vec3(f0) / float(factor)));
                const glm::ivec3 c1 = base + glm::ivec3(glm::ceil(glm::vec3(f0 + c - 1) / float(factor)));
                float low = 1e30f, high = -1e30f;
                bool touchesDetail = false;
                for (int y = c0.y; y <= c1.y; ++y)
                    for (int z = c0.z; z <= c1.z; ++z)
                        for (int x = c0.x; x <= c1.x; ++x)
                        {
                            const float value = coarse({x, y, z});
                            low = std::min(low, value);
                            high = std::max(high, value);
                            touchesDetail = touchesDetail || inDetail({x, y, z});
                        }
                bool editsHere = false;
                if (touchesDetail)
                {
                    glm::vec3 a, b;
                    boxOf(c0, c1, a, b);
                    editsHere = field.EditsReach(a, b);
                }
                if (low == high && (!touchesDetail || (std::abs(low) >= nearSurface && !editsHere)))
                {
                    chunk.uniform = quantize(low);
                    continue;
                }
                chunk.samples.assign(size_t(c) * c * c, 0);
                // Coarse cells of this chunk, each decided once (a box from c0).
                const glm::ivec3 cellSpan = c1 - c0 + 1;
                std::vector<CoarseCell> cellsSeen(size_t(cellSpan.x) * cellSpan.y * cellSpan.z);
                std::vector<char> cellsDone(cellsSeen.size(), 0);
                for (int y = 0; y < c; ++y)
                    for (int z = 0; z < c; ++z)
                        for (int x = 0; x < c; ++x)
                        {
                            const glm::ivec3 f = f0 + glm::ivec3(x, y, z);
                            const glm::ivec3 ci = base + glm::ivec3(FloorDiv(f.x, factor), FloorDiv(f.y, factor),
                                FloorDiv(f.z, factor));
                            const glm::ivec3 rem = (base * factor + f) - ci * factor;
                            float value;
                            if (rem == glm::ivec3(0)) value = coarse(ci);
                            else
                            {
                                const glm::ivec3 local = glm::clamp(ci - c0, glm::ivec3(0), cellSpan - 1);
                                const size_t slot = (size_t(local.y) * cellSpan.z + local.z) * cellSpan.x + local.x;
                                CoarseCell& cell = cellsSeen[slot];
                                if (!cellsDone[slot])
                                {
                                    for (int k = 0; k < 8; ++k)
                                        cell.corners[size_t(k)] =
                                            coarse(ci + glm::ivec3(k & 1, (k >> 1) & 1, (k >> 2) & 1));
                                    cell.density = inDetail(ci) && wantsDensity(ci, cell.corners);
                                    cellsDone[slot] = 1;
                                }
                                if (cell.density)
                                    value = field.At(fine->origin + glm::vec3(f) * fine->spacing);
                                else
                                {
                                    const glm::vec3 t = glm::vec3(rem) / float(factor);
                                    value = 0.f;
                                    for (int k = 0; k < 8; ++k)
                                    {
                                        const int dx = k & 1, dy = (k >> 1) & 1, dz = (k >> 2) & 1;
                                        const float w = (dx ? t.x : 1.f - t.x) * (dy ? t.y : 1.f - t.y) *
                                            (dz ? t.z : 1.f - t.z);
                                        value += w * cell.corners[size_t(k)];
                                    }
                                }
                            }
                            chunk.samples[(size_t(y) * c + z) * c + x] = quantize(value);
                        }
            }
    const auto fillEnd = std::chrono::steady_clock::now();
    // The surface lies in the non-uniform fine chunks: their rows, a chunk's
    // samples to spare either way.
    int bandLow = INT_MAX, bandHigh = INT_MIN;
    for (int cy = 0; cy < fine->chunksY; ++cy)
        for (int cz = 0; cz < fine->chunksZ; ++cz)
            for (int cx = 0; cx < fine->chunksX; ++cx)
                if (!fine->chunks[(size_t(cy) * fine->chunksZ + cz) * fine->chunksX + cx].samples.empty())
                {
                    bandLow = std::min(bandLow, cy * c - c);
                    bandHigh = std::max(bandHigh, cy * c + 2 * c);
                }
    // The chunk's seams in the fine lattice: coarse neighbours at their
    // stride times factor, detail neighbours at factor / theirs.
    const int own = std::max(1, factor / std::max(key.detail, 1));
    SurfaceNetsSeams seams;
    for (size_t n = 0; n < seams.strides.size(); ++n)
    {
        const int stride = key.strides[n];
        seams.strides[n] = n == 13 ? own : stride > 0 ? stride * factor : stride < 0 ? std::max(1, factor / -stride) : 0;
    }
    seams.alignment = (alignment - base) * factor;
    seams.skirt = 2.f * fine->spacing * float(own) + 2.f;
    seams.skirtVertical = true;
    if (bandLow > bandHigh) return;   // no surface here
    seams.bandLow = bandLow;
    seams.bandHigh = bandHigh;
    seams.shellOnly = shellOnly;
    MeshSurfaceNets(*fine, glm::ivec3(Margin * factor), glm::ivec3(cells * factor / own), own, seams,
        vertices, indices);
    const auto meshEnd = std::chrono::steady_clock::now();
    const auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
    if (timings)
    {
        timings->fillMs = ms(fillStart, fillEnd);
        timings->meshMs = ms(fillEnd, meshEnd);
    }
    static const bool log = std::getenv("ENGINE_VOLUME_TERRAIN_LOG") != nullptr;
    if (log)
    {
        size_t dense = 0;
        for (const auto& chunk : fine->chunks) dense += !chunk.samples.empty();
        std::printf("[VolumeTerrain] detail fill %.0f ms (%zu of %zu fine chunks dense, margin %d), mesh %.0f ms, band %d..%d\n",
            ms(fillStart, fillEnd), dense, fine->chunks.size(), Margin, ms(fillEnd, meshEnd),
            seams.bandLow, seams.bandHigh);
    }
}

namespace
{
TerrainVolumeInput WithNeighbours(TerrainVolumeInput input,
    const std::array<std::vector<float>, 9>& heights, std::vector<TerrainVolumeEdit> edits)
{
    input.neighbourHeights = heights;
    input.edits = std::move(edits);
    return input;
}

float DistanceToBox(const glm::vec3& point, const glm::vec3& minimum, const glm::vec3& maximum)
{
    const glm::vec3 outside = glm::max(glm::max(minimum - point, point - maximum), glm::vec3(0.f));
    return glm::length(outside);
}


// Level choice shared by a scene's volumes. A chunk's mesh depends on its
// neighbours' levels (the seams), so every volume chooses from one camera
// position and the same set of volumes (a step), meshes what changes, and
// all show the step on one frame once every volume has it ready. The next
// step starts once that one is shown: when the camera has moved
// lodStepMetres, or volumes came or went.
using CellKey = std::tuple<const void*, int, int>;
struct LevelSteps
{
    std::map<CellKey, VolumeTerrain*> cells;     // volumes built
    std::map<CellKey, VolumeTerrain*> members;   // the step's volumes
    glm::dvec3 camera{0.0};
    uint64_t step = 0, shown = 0;
    bool dirty = false;
    bool swap = false;      // this frame shows `step`
    bool check = false;     // ENGINE_VOLUME_TERRAIN_CHECK: check the shown step next frame
    uint64_t frame = UINT64_MAX;
    // The shown step's cross-fade: every chunk that changed in it dissolves
    // from its old mesh to its new one with this one progress, by the
    // camera's travel since the swap over fadeWidth metres. One progress for
    // all, so at every seam both sides make the same old-or-new choice per
    // pixel (the old sheet and the new sheet are each consistent) and no
    // crack can open; the next step waits until the fade is done.
    bool fading = false;
    glm::dvec3 fadeEye{0.0};
    float fadeWidth = 1.f, fadeProgress = 1.f;
    // Clock fallback: a still camera (the editor, standing in the game)
    // finishes the fade over fadeSeconds; travel finishes it sooner. Travel
    // alone left the editor's first fade open forever, which held every later
    // step back: loaded terrain never showed (user, 2026-11-27).
    std::chrono::steady_clock::time_point fadeStart{};
    float fadeSeconds = 2.f;
};
std::map<const void*, LevelSteps> g_steps;   // by scene; main thread only
int g_reviewLevel = -1;   // VolumeTerrain::SetReviewLevel
// Pixels per radian of the camera at 1080 lines (screenError), from the
// game camera's field of view; updated every VolumeTerrain::Update.
float g_errorPixelsPerRadian = 935.f;

// VolumeTerrain::screenError, or ENGINE_NEAR_SCREEN_ERROR (loaded chunks only)
// or ENGINE_TERRAIN_SCREEN_ERROR over it (A/B).
float ScreenErrorPixels(float property)
{
    static const float forced = [] {
        for (const char* name : {"ENGINE_NEAR_SCREEN_ERROR", "ENGINE_TERRAIN_SCREEN_ERROR"})
            if (const char* value = std::getenv(name); value && value[0]) return static_cast<float>(std::atof(value));
        return -1.f; }();
    return forced >= 0.f ? forced : property;
}

// Per level, the largest height gap (metres) between a chunk's surface as
// that level samples it (every 2nd, 4th, 8th sample) and at full detail: the
// topmost air-to-ground crossing in each column within the chunk's height,
// coarse columns interpolated to the fine ones. Coarser levels count at
// least their finer level's, so a level choice is monotonic in distance.
std::array<float, LevelCount> ChunkLevelErrors(const TerrainVolume& volume, const glm::ivec3& first, int cells)
{
    std::array<float, LevelCount> errors{};
    const auto crossing = [&](int x, int z, int step) {
        float above = volume.At(x, first.y + cells + step, z);
        for (int y = first.y + cells; y >= first.y; y -= step)
        {
            const float here = volume.At(x, y, z);
            if (above < 0.f && here >= 0.f) return float(y) + float(step) * (here / (here - above));
            above = here;
        }
        return std::numeric_limits<float>::quiet_NaN();
    };
    const int side = cells + 1;
    std::vector<float> fine(size_t(side) * side);
    for (int z = 0; z < side; ++z)
        for (int x = 0; x < side; ++x)
            fine[size_t(z) * side + x] = crossing(first.x + x, first.z + z, 1);
    for (int level = 1; level < LevelCount; ++level)
    {
        const int step = 1 << level;
        if (step > cells) { errors[level] = errors[level - 1]; continue; }
        const int coarseSide = cells / step + 1;
        std::vector<float> coarse(size_t(coarseSide) * coarseSide);
        for (int z = 0; z < coarseSide; ++z)
            for (int x = 0; x < coarseSide; ++x)
                coarse[size_t(z) * coarseSide + x] = crossing(first.x + x * step, first.z + z * step, step);
        float worst = 0.f;
        for (int z = 0; z < side; ++z)
            for (int x = 0; x < side; ++x)
            {
                const float h = fine[size_t(z) * side + x];
                if (std::isnan(h)) continue;
                const int cx = std::min(x / step, coarseSide - 2), cz = std::min(z / step, coarseSide - 2);
                const float u = float(x - cx * step) / float(step), v = float(z - cz * step) / float(step);
                const float c00 = coarse[size_t(cz) * coarseSide + cx], c10 = coarse[size_t(cz) * coarseSide + cx + 1];
                const float c01 = coarse[size_t(cz + 1) * coarseSide + cx], c11 = coarse[size_t(cz + 1) * coarseSide + cx + 1];
                if (std::isnan(c00) || std::isnan(c10) || std::isnan(c01) || std::isnan(c11)) continue;
                const float hc = (c00 * (1.f - u) + c10 * u) * (1.f - v) + (c01 * (1.f - u) + c11 * u) * v;
                worst = std::max(worst, std::abs(hc - h));
            }
        errors[level] = std::max(errors[level - 1], worst * volume.spacing);
    }
    return errors;
}

void Advance(LevelSteps& steps, uint64_t frame, const glm::dvec3& eye, float stepMetres)
{
    if (steps.frame == frame) return;
    steps.frame = frame;
    steps.swap = false;
    if (steps.check)
    {
        steps.check = false;
        std::vector<VolumeTerrain*> volumes;
        for (const auto& [key, volume] : steps.members) volumes.push_back(volume);
        VolumeTerrain::CheckLayer(volumes);
    }
    if (steps.fading)
    {
        const float elapsed = std::chrono::duration<float>(std::chrono::steady_clock::now() - steps.fadeStart).count();
        steps.fadeProgress = std::min(1.f, std::max(
            float(glm::length(eye - steps.fadeEye)) / std::max(steps.fadeWidth, 1.e-3f),
            steps.fadeSeconds > 0.f ? elapsed / steps.fadeSeconds : 1.f));
        if (steps.fadeProgress >= 1.f) steps.fading = false;
        // Every volume ends this fade this frame (its chunks see progress 1)
        // before the next step may swap: a swap on the same frame restarted
        // the progress at 0 under chunks still fading from this step, which
        // then showed their mesh from two steps back beside neighbours that
        // showed the last step's: their edges missed and the water showed
        // through in lines along the chunk borders (2026-11-27).
        if (!steps.fading) return;
    }
    if (steps.shown == steps.step)
    {
        if (steps.cells.empty()) return;
        if (!steps.dirty && glm::length(eye - steps.camera) <= std::max(stepMetres, 0.f)) return;
        steps.camera = eye;
        steps.members = steps.cells;
        ++steps.step;
        steps.dirty = false;
        return;
    }
    for (const auto& [key, volume] : steps.members)
        if (!volume->PreparedFor(steps.step)) return;
    if (steps.fading) return;   // the last step's fade first (one progress per seam)
    steps.swap = true;
    steps.shown = steps.step;
    // The fade's width: the band's share of the first level bound, or what
    // the camera's speed asks for (lodTransitionSeconds of travel).
    if (!steps.members.empty())
    {
        const VolumeTerrain* first = steps.members.begin()->second;
        const auto* scene = first->Owner ? first->Owner->GetScene() : nullptr;
        const float fraction = scene ? std::clamp(scene->settings.lodTransitionFraction, 0.f, 1.f) : .12f;
        const float seconds = scene ? std::clamp(scene->settings.lodTransitionSeconds, 0.f, 2.f) : 0.f;
        steps.fadeWidth = std::max({2.f, first->lod1Distance * fraction, TerrainEvents::cameraSpeed.load() * seconds});
        steps.fadeSeconds = 4.f * seconds;
    }
    steps.fadeStart = std::chrono::steady_clock::now();
    steps.fadeEye = eye;
    steps.fadeProgress = 0.f;
    steps.fading = true;
    static const bool check = std::getenv("ENGINE_VOLUME_TERRAIN_CHECK") != nullptr;
    steps.check = check;
}
}

VolumeTerrain::VolumeTerrain()
{
    SetTypeName(COMPONENT_TYPE_NAME(VolumeTerrain));
    singlecomponent = true;
    RegisterField("volumeFile", volumeFile, "Volume");
    RegisterField("fromTerrain", fromTerrain, "Volume");
    RegisterField("steepLayer", steepLayer, "Volume");
    RegisterField("sampleSpacing", sampleSpacing, "Volume");
    RegisterField("rockMaterial", rockMaterial, "Volume");
    RegisterField("editFile", editFile, "Volume");
    RegisterField("flatMaterial", flatMaterial, "Shading");
    RegisterField("steepMaterial", steepMaterial, "Shading");
    RegisterField("steepStart", steepStart, "Shading");
    RegisterField("steepEnd", steepEnd, "Shading");
    RegisterField("textureTiling", textureTiling, "Shading");
    RegisterField("worldExtent", worldExtent, "Shading");
    RegisterField("chunkCells", chunkCells, "Detail");
    RegisterField("lod1Distance", lod1Distance, "Detail");
    RegisterField("lod2Distance", lod2Distance, "Detail");
    RegisterField("lod3Distance", lod3Distance, "Detail");
    RegisterField("drawDistance", drawDistance, "Detail");
    RegisterField("collisionDistance", collisionDistance, "Detail");
    RegisterField("detailDistance", detailDistance, "Detail");
    RegisterField("lodStepMetres", lodStepMetres, "Detail");
}

VolumeTerrain::~VolumeTerrain()
{
    Unregister();
    // Jobs hold the volume, not this component; just let them finish.
    for (auto* list : {&m_chunks, &m_retiring})
        for (auto& chunk : *list)
            if (chunk.job.valid()) chunk.job.wait();
}

void VolumeTerrain::Deserialize(const Engine::Serialization::JsonValue& value)
{
    Component::Deserialize(value);
    Rebuild();
}

void VolumeTerrain::OnAfterDeserialize(Engine::Graphics::IGraphicsProvider*)
{
    Rebuild();
}

void VolumeTerrain::OnDestroy()
{
    ReleaseChunks();
    ReleaseStampObjects();
}

void VolumeTerrain::ReleaseStampObjects()
{
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    if (scene)
        for (const auto& [key, object] : m_stampObjects) scene->RequestRemoveObject(object);
    m_stampObjects.clear();
}

void VolumeTerrain::SetExternalCuts(std::shared_ptr<const std::vector<TerrainStampCut>> cuts, uint64_t revision)
{
    m_externalCuts = std::move(cuts);
    m_externalCutRevision = revision;   // ChooseKeys rehashes each chunk's cuts
}

std::shared_ptr<const std::vector<TerrainStampCut>> VolumeTerrain::StampCutsFor(const glm::vec3& minimum,
    const glm::vec3& maximum) const
{
    if ((!m_stampCuts || m_stampCuts->empty()) && (!m_externalCuts || m_externalCuts->empty())) return nullptr;
    // Chunk triangles reach a little past the box (seams, skirts).
    const float pad = 32.f * (m_volume ? m_volume->spacing : 1.f);
    auto reaching = std::make_shared<std::vector<TerrainStampCut>>();
    for (const auto* list : {m_stampCuts.get(), m_externalCuts.get()})
        if (list)
            for (const auto& cut : *list)
                if (cut.high.x >= minimum.x - pad && cut.low.x <= maximum.x + pad &&
                    cut.high.y >= minimum.z - pad && cut.low.y <= maximum.z + pad &&
                    cut.yHigh >= minimum.y - pad && cut.yLow <= maximum.y + pad)
                    reaching->push_back(cut);
    if (reaching->empty()) return nullptr;
    return reaching;
}

void VolumeTerrain::SyncStampObjects()
{
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    if (!scene) return;
    // The stamps this cell draws: in a group, those whose centre lies in the
    // cell (the neighbours' copies reaching in are theirs), as
    // TerrainManager::AddVolumeEdit assigns them.
    std::map<std::string, const TerrainVolumeEdit*> wanted;
    if (m_input)
    {
        const float spanX = float(m_input->cellsX) * m_input->cellWidth;
        const float spanZ = float(m_input->cellsY) * m_input->cellDepth;
        for (const auto& edit : m_input->edits)
        {
            if (!edit.Stitched()) continue;
            if (group)
            {
                const glm::vec3 centre = (edit.Minimum() + edit.Maximum()) * .5f;
                if (centre.x < 0.f || centre.z < 0.f || centre.x >= spanX || centre.z >= spanZ) continue;
            }
            char key[1024];
            std::snprintf(key, sizeof(key), "%s|%s|%.9g %.9g %.9g|%.9g|%.9g %.9g %.9g", edit.meshPath.c_str(),
                edit.materialPath.c_str(), edit.a.x, edit.a.y, edit.a.z, edit.yaw, edit.b.x, edit.b.y, edit.b.z);
            wanted.emplace(key, &edit);
        }
    }
    for (auto it = m_stampObjects.begin(); it != m_stampObjects.end();)
    {
        if (wanted.count(it->first)) { ++it; continue; }
        scene->RequestRemoveObject(it->second);
        it = m_stampObjects.erase(it);
    }
    auto* provider = scene->GetGraphicsProvider();
    for (const auto& [key, edit] : wanted)
    {
        if (m_stampObjects.count(key)) continue;
        auto* object = scene->AddObject("Stamp " + std::filesystem::path(edit->meshPath).stem().string());
        object->runtimeOnly = true;
        scene->SetParentLocal(object, Owner);
        object->transform.position = glm::dvec3(edit->a);
        object->transform.rotation = TerrainStampEulerRadians(*edit);
        object->transform.scale = edit->b;
        try
        {
            auto* mesh = object->AddComponent<Mesh>();
            mesh->LoadFromFile(edit->meshPath);
            if (provider) mesh->CreateBuffer(provider->GetBufferFactory());
        }
        catch (const std::exception& error)
        {
            std::fprintf(stderr, "[VolumeTerrain] stamp %s: %s\n", edit->meshPath.c_str(), error.what());
            scene->RequestRemoveObject(object);
            continue;
        }
        // Its material: the edit's, else the .material beside the mesh.
        auto* material = object->AddComponent<Material>();
        std::string materialPath = edit->materialPath;
        if (materialPath.empty())
        {
            const std::string sibling =
                std::filesystem::path(edit->meshPath).replace_extension(".material").generic_string();
            std::error_code error;
            if (std::filesystem::exists(Mesh::ResolveFilePath(sibling), error)) materialPath = sibling;
        }
        if (!materialPath.empty() && !material->LoadFromFile(Mesh::ResolveFilePath(materialPath)))
            std::fprintf(stderr, "[VolumeTerrain] stamp material %s could not be read\n", materialPath.c_str());
        if (collisionDistance > 0.f)
        {
            auto* collider = object->AddComponent<MeshObjectCollider>();
            collider->convex = false;
            auto* body = object->AddComponent<RigidBody>();
            body->bodyType = "Static";
            body->useGravity = false;
            body->friction = .9f;
        }
        m_stampObjects.emplace(key, object);
    }
}

void VolumeTerrain::ReleaseChunks()
{
    Unregister();
    for (auto* list : {&m_chunks, &m_retiring})
    {
        for (auto& chunk : *list)
        {
            if (chunk.job.valid()) chunk.job.wait();
            DropChunk(chunk);
        }
        list->clear();
    }
}

bool VolumeTerrain::ChunksReady() const
{
    if (!m_volume) return !fromTerrain;   // a cell still building its volume
    for (const auto& chunk : m_chunks)
        if (chunk.wanted != chunk.shown || chunk.meshing) return false;
    return true;
}

void VolumeTerrain::DropChunk(Chunk& chunk)
{
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    if (scene)
    {
        if (chunk.object) scene->RequestRemoveObject(chunk.object);
        if (chunk.collision) scene->RequestRemoveObject(chunk.collision);
    }
    chunk.object = nullptr;
    chunk.collision = nullptr;
    chunk.mesh = nullptr;
    chunk.shown = Key{};
    chunk.slot = 0;
    chunk.triangles = 0;
    chunk.fading = false;
}

void VolumeTerrain::EndCrossfade(Chunk& chunk, bool release)
{
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    if (chunk.mesh)
    {
        chunk.mesh->EndRuntimeLodCrossfade();
        if (release && scene)
            if (auto replaced = chunk.mesh->TakeRuntimeLod(1 - chunk.slot))
                g_retiredMeshes[scene].meshes.push_back(std::move(replaced));
    }
    chunk.fading = false;
}

void VolumeTerrain::Rebuild()
{
    if (!Owner) return;
    // A build already under way (load calls Rebuild from Deserialize and
    // again from OnAfterDeserialize) is the same build: keep it and its
    // paint and materials.
    if (fromTerrain && m_volumeJob.valid()) return;
    ReleaseChunks();
    m_paint.reset();
    m_layerMaterials.clear();
    m_tiling = textureTiling;
    m_extent = worldExtent;
    if (fromTerrain)
    {
        // Built from the Terrain beside it; until that terrain has heights
        // (component load order) or a build slot is free, Update retries.
        m_volume.reset();
        m_rebuildPending = !StartBuild();
        // The volume draws the cell; the terrain's own mesh
        // keeps drawing until the volume covers the view (Update), then stays
        // for its data and queries only.
        m_terrainHidden = false;
        m_buildStarted = std::chrono::steady_clock::now();
        if (auto* mesh = Owner->GetComponent<Mesh>()) mesh->SetAnimationVisible(true);
        return;
    }
    m_input.reset();
    m_density.reset();
    m_volume = volumeFile.empty() ? nullptr : TerrainVolume::Load(Mesh::ResolveFilePath(volumeFile));
    if (!m_volume) return;
    // Layer materials, shared by every chunk (one set of layer arrays).
    if (!flatMaterial.empty() || !steepMaterial.empty())
        for (const std::string* path : {&flatMaterial, &steepMaterial})
        {
            auto material = std::make_shared<Material>();
            m_layerMaterials.push_back(
                !path->empty() && material->LoadFromFile(Mesh::ResolveFilePath(*path))
                    ? std::move(material) : nullptr);
        }
    InstallVolume();
}

void VolumeTerrain::Refresh()
{
    if (!fromTerrain) { Rebuild(); return; }
    if (!Owner) return;
    // A build under way read the old input: another follows it.
    if (m_volumeJob.valid() || !m_volume) { m_rebuildPending = true; return; }
    m_rebuildPending = !StartBuild();
}

bool VolumeTerrain::StartBuild()
{
    auto* terrain = Owner ? Owner->GetComponent<Terrain>() : nullptr;
    if (!terrain || terrain->heights.empty() || m_volumeJob.valid()) return false;
    if (g_builds.fetch_add(1) >= MaxBuilds) { g_builds.fetch_sub(1); return false; }
    m_terrainSurfaceRevision = terrain->GetSurfaceRevision();
    std::vector<TerrainVolumeEdit> allEdits;
    if (!editFile.empty() && !LoadTerrainVolumeEdits(Mesh::ResolveFilePath(editFile), allEdits))
        std::fprintf(stderr, "[VolumeTerrain] %s: malformed edit file %s\n", Owner->name.c_str(), editFile.c_str());
    allEdits.insert(allEdits.end(), edits.begin(), edits.end());
    static const bool log = std::getenv("ENGINE_VOLUME_TERRAIN_LOG") != nullptr;
    if (log)
    {
        int neighbours = 0;
        for (const auto& heights : neighbourHeights) neighbours += !heights.empty();
        std::printf("[VolumeTerrain] %s build: %zu edits, %d neighbour grids, edit file '%s'\n",
            Owner->name.c_str(), allEdits.size(), neighbours, editFile.c_str());
    }
    // The density is built on a worker from a copy of the terrain's data;
    // Update installs it (InstallVolume) when it is ready.
    auto input = std::make_shared<const TerrainVolumeInput>(
        WithNeighbours(TerrainVolumeInput::From(*terrain), neighbourHeights, std::move(allEdits)));
    m_buildInput = input;
    m_volumeJob = std::async(std::launch::async,
        [input, spacing = std::max(sampleSpacing, .25f)]
        { JobSlot slot{&g_builds}; return BuildTerrainVolume(*input, spacing); });
    auto paint = std::make_shared<Paint>();
    paint->cellsX = terrain->cellsX; paint->cellsY = terrain->cellsY;
    paint->cellWidth = terrain->cellWidth; paint->cellDepth = terrain->cellDepth;
    paint->layers = terrain->layers.size();
    paint->weights = terrain->weights;
    paint->lushness = terrain->lushness;
    m_paint = std::move(paint);
    m_layerMaterials = terrain->GetLayerMaterials();
    m_layerMaterials.resize(std::min<size_t>(m_layerMaterials.size(), 6));
    // Scanned rock: the slice after the painted layers. One material object
    // for every cell, so they share one set of layer arrays.
    m_rock = {};
    // ENGINE_VOLUME_ROCK=0: no scanned rock slice (A/B its shading cost).
    static const bool rockOff = [] {
        const char* value = std::getenv("ENGINE_VOLUME_ROCK");
        return value && value[0] == '0';
    }();
    if (!rockMaterial.empty() && !rockOff)
    {
        static std::mutex mutex;
        static std::map<std::string, std::shared_ptr<Material>> shared;
        std::lock_guard lock(mutex);
        auto& material = shared[rockMaterial];
        if (!material)
        {
            auto loaded = std::make_shared<Material>();
            if (loaded->LoadFromFile(Mesh::ResolveFilePath(rockMaterial))) material = std::move(loaded);
        }
        if (material)
        {
            m_rock.slice = static_cast<int>(m_layerMaterials.size());
            m_rock.repeatsPerMetre = material->terrainUvScale > 0.f ? material->terrainUvScale : .1f;
            m_rock.tint = rockTint;
            m_layerMaterials.push_back(material);
        }
    }
    m_tiling = terrain->textureTiling;
    m_extent = std::max(terrain->cellsX * terrain->cellWidth, terrain->cellsY * terrain->cellDepth);
    return true;
}

void VolumeTerrain::InstallVolume()
{
    if (!m_volume) return;
    const int cells = std::clamp(chunkCells, 4, 256);
    // Chunks tile the meshed interior; a volume's margin is only read.
    const glm::ivec3 grid = ChunkGrid();
    const int yBase = ChunkYBase();
    m_chunks.resize(static_cast<size_t>(grid.x) * grid.y * grid.z);
    size_t next = 0;
    for (int y = 0; y < grid.y; ++y)
        for (int z = 0; z < grid.z; ++z)
            for (int x = 0; x < grid.x; ++x)
            {
                auto& chunk = m_chunks[next++];
                chunk.index = {x, y, z};
                chunk.world = {cellX * grid.x + x, yBase + y, cellZ * grid.z + z};
                chunk.minimum = m_volume->origin +
                    glm::vec3(m_volume->interiorFirst + chunk.index * cells) * m_volume->spacing;
                chunk.maximum = chunk.minimum + glm::vec3(static_cast<float>(cells) * m_volume->spacing);
                chunk.detail = 1;
                if (m_input)
                    for (const auto& edit : m_input->edits)
                    {
                        if (edit.detail < 2) continue;
                        const glm::vec3 low = edit.Minimum(), high = edit.Maximum();
                        if (glm::all(glm::lessThanEqual(low, chunk.maximum)) &&
                            glm::all(glm::greaterThanEqual(high, chunk.minimum)))
                            chunk.detail = std::max(chunk.detail, edit.detail);
                    }
            }
    // Stitched stamps: the cuts chunks are meshed with, and the drawn meshes.
    {
        auto cuts = std::make_shared<std::vector<TerrainStampCut>>();
        if (m_input)
            for (const auto& edit : m_input->edits)
            {
                TerrainStampCut cut;
                if (PlaceTerrainStamp(edit, cut)) cuts->push_back(std::move(cut));
            }
        if (cuts->empty()) m_stampCuts.reset();
        else m_stampCuts = std::move(cuts);
        SyncStampObjects();
    }
    m_keysStep = 0;
    m_preparedStep = 0;
    m_detailAllowed = false;
    if (std::getenv("ENGINE_VOLUME_TERRAIN_LOG"))
    {
        size_t detailed = 0;
        for (const auto& chunk : m_chunks) detailed += chunk.detail > 1;
        std::printf("[VolumeTerrain] %s installed: %zu chunks, %zu with detail edits, %zu edits, density %s\n",
            Owner ? Owner->name.c_str() : "?", m_chunks.size(), detailed, m_input ? m_input->edits.size() : 0,
            m_density ? "yes" : "no");
    }
    // Each chunk's level errors (screenError), measured on a worker; until
    // then the chunks keep the distance (or fixed) levels.
    std::vector<glm::ivec3> firsts;
    firsts.reserve(m_chunks.size());
    for (const auto& chunk : m_chunks) firsts.push_back(m_volume->interiorFirst + chunk.index * cells);
    m_errorJob = std::async(std::launch::async, [volume = m_volume, firsts = std::move(firsts), cells] {
        std::vector<std::array<float, 4>> errors;
        errors.reserve(firsts.size());
        for (const auto& first : firsts) errors.push_back(ChunkLevelErrors(*volume, first, cells));
        return errors;
    });
    Register();
}

glm::ivec3 VolumeTerrain::ChunkGrid() const
{
    if (!m_volume) return glm::ivec3(0);
    const int cells = std::clamp(chunkCells, 4, 256);
    return (m_volume->InteriorCells() + cells - 1) / cells;
}

int VolumeTerrain::ChunkYBase() const
{
    if (!m_volume) return 0;
    const float size = std::clamp(chunkCells, 4, 256) * m_volume->spacing;
    return static_cast<int>(std::floor(m_volume->origin.y / size + .5f));
}

glm::dvec3 VolumeTerrain::Anchor() const
{
    // World position of the group's chunk (0, 0, 0): this cell's first chunk,
    // less the cells before it.
    const glm::dvec3 world = Owner->transform.GetWorldPositionD();
    const glm::ivec3 grid = ChunkGrid();
    const double size = std::clamp(chunkCells, 4, 256) * static_cast<double>(m_volume->spacing);
    const glm::dvec3 first = glm::dvec3(m_volume->origin) +
        glm::dvec3(m_volume->interiorFirst) * static_cast<double>(m_volume->spacing);
    return world + glm::dvec3(first.x - cellX * grid.x * size, 0.0, first.z - cellZ * grid.z * size);
}

int VolumeTerrain::LevelAt(const glm::ivec3& world, const glm::dvec3& camera) const
{
    if (collisionOnly)
    {
        const double size = std::clamp(chunkCells, 4, 256) * static_cast<double>(m_volume->spacing);
        const glm::dvec3 low = Anchor() + glm::dvec3(world) * size;
        const glm::dvec3 outside = glm::max(glm::max(low - camera, camera - (low + size)), glm::dvec3(0.0));
        const auto* chunk = FindChunk(world);
        const double reach = collisionDistance * (chunk && chunk->shown.level == 0 ? 1.5 : 1.0);
        return glm::length(outside) <= reach ? 0 : -1;
    }
    if (fixedEdges)
    {
        const glm::ivec3 grid = ChunkGrid();
        if (grid.x <= 0 || grid.z <= 0) return -1;
        const int lx = world.x - cellX * grid.x, lz = world.z - cellZ * grid.z;
        const bool ring = lx == 0 || lz == 0 || lx == grid.x - 1 || lz == grid.z - 1;
        const int border = BorderLevel();
        if (ring && border >= 0) return border;
        if (g_reviewLevel < 0)
            if (const int level = ErrorLevel(world, camera); level >= 0) return level;
        return std::max(g_reviewLevel, 0);
    }
    const double size = std::clamp(chunkCells, 4, 256) * static_cast<double>(m_volume->spacing);
    const glm::dvec3 low = Anchor() + glm::dvec3(world) * size;
    const glm::dvec3 outside = glm::max(glm::max(low - camera, camera - (low + size)), glm::dvec3(0.0));
    const double distance = glm::length(outside);
    const float bounds[LevelCount] = {lod1Distance, lod2Distance, lod3Distance, drawDistance};
    // The first level whose bound, scaled, reaches the chunk (LevelCount: none).
    const auto levelWithin = [&](double scale) {
        for (int level = 0; level < LevelCount; ++level)
            if (distance <= bounds[level] * scale) return level;
        return LevelCount;
    };
    // Hysteresis (user, 2026-11-27: "a buffer between load and unload"): a
    // chunk keeps its shown level while it is within 10 % of a bound; it
    // turns coarser only 10 % past the bound and finer only 10 % inside it,
    // so a camera near a bound does not swap it back and forth. The shown
    // level is shared state: neighbours computing this chunk's stride for
    // their seams (StrideAt) get the same answer. Geomorph (Object.hlsl)
    // completes by 0.88 of the bound, before either switch point.
    int level = levelWithin(1.0);
    if (const auto* chunk = FindChunk(world); chunk && chunk->shown.level >= 0)
        level = std::clamp(chunk->shown.level, levelWithin(1.1), levelWithin(0.9));
    if (level < LevelCount)
        if (const int shaped = ErrorLevel(world, camera); shaped >= 0) level = shaped;
    if (g_reviewLevel >= 0 && level < LevelCount) level = g_reviewLevel;
    if (level >= LevelCount) return -1;
    // A chunk on the border with distant terrain (a neighbouring cell that is
    // not loaded) meshes at the distant nodes' spacing (a one-cell node:
    // NodeGrid = 32 cells across the cell), so its border samples are the
    // node's and both put their border vertices at the same points
    // (MeshSurfaceNets snaps them onto the face from the face's own crossings).
    const int border = BorderLevel();
    return border >= 0 && BordersDistant(world) ? border : level;
}

void VolumeTerrain::PaintVertices(std::vector<Mesh::Vertex>& vertices, const Paint& paint,
    int steepLayer, float start, float end, const RockSlice& rock)
{
    ApplyPaintWeights(vertices, paint, steepLayer, start, end, rock);
}

void VolumeTerrain::SetDrawn(bool drawn)
{
    if (drawn == m_drawn) return;
    m_drawn = drawn;
    for (auto& chunk : m_chunks)
        if (chunk.object && chunk.mesh && chunk.shown.level >= 0) chunk.object->enabled = drawn;
}

bool VolumeTerrain::IsRingChunk(const glm::ivec3& world) const
{
    const glm::ivec3 grid = ChunkGrid();
    if (grid.x <= 0 || grid.z <= 0) return false;
    const int lx = world.x - cellX * grid.x, lz = world.z - cellZ * grid.z;
    return lx == 0 || lz == 0 || lx == grid.x - 1 || lz == grid.z - 1;
}

int VolumeTerrain::ErrorLevel(const glm::ivec3& world, const glm::dvec3& camera) const
{
    const float threshold = ScreenErrorPixels(screenError);
    if (threshold <= 0.f || !m_volume) return -1;
    const Chunk* chunk = FindChunk(world);
    if (!chunk || !chunk->errorReady) return -1;
    const double size = std::clamp(chunkCells, 4, 256) * static_cast<double>(m_volume->spacing);
    const glm::dvec3 low = Anchor() + glm::dvec3(world) * size;
    const glm::dvec3 outside = glm::max(glm::max(low - camera, camera - (low + size)), glm::dvec3(0.0));
    const double distance = glm::length(outside);
    // Full detail near the camera (collision, paint): lod1Distance.
    if (distance <= lod1Distance) return 0;
    // The coarsest level whose error projects within threshold * scale.
    const auto levelFor = [&](double scale) {
        for (int level = LevelCount - 1; level > 0; --level)
            if (double(chunk->error[size_t(level)]) * g_errorPixelsPerRadian <= threshold * scale * distance)
                return level;
        return 0;
    };
    int level = levelFor(1.0);
    // Hysteresis as the distance bounds': finer only 10 % inside, coarser 10 % past.
    if (chunk->shown.level >= 0) level = std::clamp(chunk->shown.level, levelFor(0.9), levelFor(1.1));
    return level;
}

float VolumeTerrain::ErrorMorphDistance(const Chunk& chunk, int level) const
{
    const float threshold = ScreenErrorPixels(screenError);
    if (threshold <= 0.f || !chunk.errorReady || level < 0 || level + 1 >= LevelCount) return 0.f;
    if (fixedEdges && IsRingChunk(chunk.world)) return 0.f;
    // Where the next level's error projects to the threshold (it turns
    // coarser 10 % past it); the vertices meet that surface by 0.88 of it.
    const float switchAt = chunk.error[size_t(level + 1)] * g_errorPixelsPerRadian / threshold * 1.1f;
    return std::max(switchAt, lod1Distance);
}

const VolumeTerrain::Chunk* VolumeTerrain::FindChunk(const glm::ivec3& world) const
{
    for (const auto& chunk : m_chunks)
        if (chunk.world == world) return &chunk;
    return nullptr;
}

int VolumeTerrain::BorderLevel() const
{
    const int across = m_volume ? m_volume->InteriorCells().x : 0;
    for (int level = 0; level < LevelCount; ++level)
        if ((32 << level) == across) return level;
    return -1;
}

bool VolumeTerrain::BordersDistant(const glm::ivec3& world) const
{
    const glm::ivec3 grid = ChunkGrid();
    if (grid.x <= 0 || grid.z <= 0) return false;
    const int lx = world.x - cellX * grid.x, lz = world.z - cellZ * grid.z;
    const int sx = lx == 0 ? -1 : lx == grid.x - 1 ? 1 : 0;
    const int sz = lz == 0 ? -1 : lz == grid.z - 1 ? 1 : 0;
    if (!sx && !sz) return false;
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    const auto steps = g_steps.find(scene);
    if (steps == g_steps.end()) return false;
    const auto missing = [&](int dx, int dz) {
        return !steps->second.members.count({group ? group : Owner, cellX + dx, cellZ + dz});
    };
    return (sx && missing(sx, 0)) || (sz && missing(0, sz)) || (sx && sz && missing(sx, sz));
}

bool VolumeTerrain::HasChunk(const glm::ivec3& world) const
{
    const glm::ivec3 grid = ChunkGrid();
    const glm::ivec3 local = world - glm::ivec3(cellX * grid.x, ChunkYBase(), cellZ * grid.z);
    return glm::all(glm::greaterThanEqual(local, glm::ivec3(0))) && glm::all(glm::lessThan(local, grid));
}

int VolumeTerrain::StrideAt(const glm::ivec3& world, const glm::dvec3& camera) const
{
    const glm::ivec3 grid = ChunkGrid();
    if (grid.x <= 0 || grid.z <= 0) return 0;
    const int x = FloorDiv(world.x, grid.x), z = FloorDiv(world.z, grid.z);
    const VolumeTerrain* volume = this;
    // Fixed edges: another cell's chunks never join this cell's sheet (it
    // closes on its own faces, as toward a cell that is not loaded).
    if (fixedEdges && (x != cellX || z != cellZ)) return 0;
    if (x != cellX || z != cellZ)
    {
        auto* scene = Owner ? Owner->GetScene() : nullptr;
        const auto steps = g_steps.find(scene);
        if (steps == g_steps.end()) return 0;
        const auto found = steps->second.members.find({group ? group : Owner, x, z});
        if (found == steps->second.members.end()) return 0;
        volume = found->second;
    }
    if (!volume->m_volume || !volume->HasChunk(world)) return 0;
    const int level = LevelAt(world, camera);
    if (level < 0) return 0;
    // A detail chunk is finer than any whole stride: -factor.
    if (level == 0)
        if (const int detail = volume->DetailAt(world, camera)) return -detail;
    return 1 << level;
}

int VolumeTerrain::DetailAt(const glm::ivec3& world, const glm::dvec3& camera) const
{
    if (!(detailDistance > 0.f) || collisionOnly || !m_density || !m_volume || !m_detailAllowed) return 0;
    const Chunk* chunk = FindChunk(world);
    if (!chunk || chunk->detail < 2) return 0;
    if (LevelAt(world, camera) != 0) return 0;
    if (BorderLevel() >= 0 && BordersDistant(world)) return 0;
    const double size = std::clamp(chunkCells, 4, 256) * static_cast<double>(m_volume->spacing);
    const glm::dvec3 low = Anchor() + glm::dvec3(world) * size;
    const glm::dvec3 outside = glm::max(glm::max(low - camera, camera - (low + size)), glm::dvec3(0.0));
    // Hysteresis as for levels: a shown detail chunk keeps it 10 % further.
    const double reach = detailDistance * (chunk->shown.detail > 0 ? 1.1 : 1.0);
    if (glm::length(outside) > reach) return 0;
    return chunk->detail;
}

void VolumeTerrain::Register()
{
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    if (!scene) return;
    auto& steps = g_steps[scene];
    steps.cells[{group ? group : Owner, cellX, cellZ}] = this;
    steps.dirty = true;
    m_registered = true;
}

void VolumeTerrain::Unregister()
{
    if (!m_registered) return;
    m_registered = false;
    for (auto& [scene, steps] : g_steps)
    {
        for (auto* map : {&steps.cells, &steps.members})
            for (auto it = map->begin(); it != map->end(); )
                it = it->second == this ? map->erase(it) : std::next(it);
        steps.dirty = true;
    }
}

void VolumeTerrain::ChooseKeys(const glm::dvec3& camera)
{
    // The step's cells around this one.
    m_cellVolumes = {};
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    const auto steps = g_steps.find(scene);
    for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx)
        {
            const VolumeTerrain* other = this;
            if (dx || dz)
            {
                other = nullptr;
                if (steps != g_steps.end())
                    if (const auto found = steps->second.members.find({group ? group : Owner, cellX + dx, cellZ + dz});
                        found != steps->second.members.end())
                        other = found->second;
            }
            if (other && other->m_volume && other->m_volume->spacing == m_volume->spacing &&
                other->m_volume->InteriorCells().x == m_volume->InteriorCells().x &&
                other->m_volume->InteriorCells().z == m_volume->InteriorCells().z)
                m_cellVolumes[size_t((dz + 1) * 3 + dx + 1)] = other->m_volume;
        }
    for (auto& chunk : m_chunks)
    {
        Key key;
        for (size_t i = 0; i < key.cells.size(); ++i) key.cells[i] = m_cellVolumes[i].get();
        key.level = LevelAt(chunk.world, camera);
        key.detail = key.level == 0 ? DetailAt(chunk.world, camera) : 0;
        if (key.level >= 0)
            for (int dy = -1; dy <= 1; ++dy)
                for (int dz = -1; dz <= 1; ++dz)
                    for (int dx = -1; dx <= 1; ++dx)
                        key.strides[size_t((dy + 1) * 9 + (dz + 1) * 3 + dx + 1)] =
                            (dx || dy || dz) ? StrideAt(chunk.world + glm::ivec3(dx, dy, dz), camera)
                            : key.detail ? -key.detail : 1 << key.level;
        if (chunk.cutRevision != m_externalCutRevision)
        {
            // The external cuts reaching it (as StampCutsFor finds them), hashed by shape.
            uint64_t signature = 0;
            if (m_externalCuts)
            {
                const float pad = 32.f * (m_volume ? m_volume->spacing : 1.f);
                signature = 1469598103934665603ull;
                const auto mix = [&](float value) {
                    uint32_t bits; std::memcpy(&bits, &value, sizeof(bits));
                    signature = (signature ^ bits) * 1099511628211ull; };
                for (const auto& cut : *m_externalCuts)
                {
                    if (cut.high.x < chunk.minimum.x - pad || cut.low.x > chunk.maximum.x + pad ||
                        cut.high.y < chunk.minimum.z - pad || cut.low.y > chunk.maximum.z + pad ||
                        cut.yHigh < chunk.minimum.y - pad || cut.yLow > chunk.maximum.y + pad) continue;
                    for (const auto& p : cut.inner) { mix(p.x); mix(p.y); mix(p.z); }
                    mix(cut.outer.empty() ? 0.f : cut.outer.front().x);
                    mix(cut.fill ? 1.f : 0.f);
                }
                if (signature == 1469598103934665603ull) signature = 0;
            }
            chunk.cutSignature = signature;
            chunk.cutRevision = m_externalCutRevision;
        }
        key.cuts = chunk.cutSignature;
        chunk.wanted = key;
        if (chunk.ready && chunk.ready->key != key) chunk.ready.reset();
    }
    static const bool log = std::getenv("ENGINE_VOLUME_TERRAIN_LOG") != nullptr;
    if (log)
    {
        size_t detailed = 0;
        for (const auto& chunk : m_chunks) detailed += chunk.wanted.detail > 0;
        if (detailed)
            std::printf("[VolumeTerrain] %s keys: %zu detail chunks wanted\n",
                Owner ? Owner->name.c_str() : "?", detailed);
    }
}

// SceneSettings::terrainSeamlessSwaps; ENGINE_TERRAIN_SEAMLESS_SWAPS=0/1 overrides.
static bool TerrainSeamlessSwaps(const Engine::Scene::Scene& scene)
{
    static const char* overrideValue = std::getenv("ENGINE_TERRAIN_SEAMLESS_SWAPS");
    if (overrideValue && overrideValue[0]) return overrideValue[0] != '0';
    return scene.settings.terrainSeamlessSwaps;
}

void VolumeTerrain::SwapIn(const glm::vec3& eye)
{
    using SwapClock = std::chrono::steady_clock;
    double dropMs = 0.0, createMs = 0.0, storeMs = 0.0, retireMs = 0.0;
    auto* scene = Owner->GetScene();
    auto* provider = scene ? scene->GetGraphicsProvider() : nullptr;
    uint32_t levelChanges = 0, seamChanges = 0;
    for (auto& chunk : m_chunks)
    {
        if (chunk.wanted == chunk.shown) continue;
        if (chunk.wanted.level != chunk.shown.level)
        {
            ++levelChanges;
            if (TerrainEvents::LogEnabled() && scene)
            {
                const glm::dvec3 corner = Owner->transform.GetWorldPositionD() + glm::dvec3(chunk.minimum);
                char kind[32];
                std::snprintf(kind, sizeof(kind), "chunk_level_%d_to_%d", chunk.shown.level, chunk.wanted.level);
                TerrainEvents::Log(scene->GetFrameIndex(), kind, int(std::floor(corner.x / 8.0)),
                    int(std::floor(corner.z / 8.0)), -1);
            }
        }
        else ++seamChanges;
        if (chunk.wanted.level < 0 || !chunk.ready || !chunk.ready->mesh)
        {
            const auto dropStart = SwapClock::now();
            DropChunk(chunk);   // streamed out, or nothing to draw
            dropMs += std::chrono::duration<double, std::milli>(SwapClock::now() - dropStart).count();
            chunk.shown = chunk.wanted;
            chunk.ready.reset();
            continue;
        }
        Built built = std::move(*chunk.ready);
        chunk.ready.reset();
        chunk.triangles = built.triangles;
        const bool fade = chunk.object && chunk.mesh;
        const auto createStart = SwapClock::now();
        if (!chunk.object)
        {
            const auto& i = chunk.index;
            chunk.object = scene->AddObject("Volume chunk " + std::to_string(i.x) + "," +
                std::to_string(i.y) + "," + std::to_string(i.z));
            chunk.object->runtimeOnly = true;
            scene->SetParentLocal(chunk.object, Owner);   // keep the chunk at the cell's origin
            if (!m_layerMaterials.empty())
            {
                auto* appearance = chunk.object->AddComponent<TerrainBatchAppearance>();
                appearance->materials = m_layerMaterials;
                appearance->textureTiling = m_tiling;
                appearance->worldExtent = m_extent;
            }
            chunk.mesh = chunk.object->AddComponent<Mesh>();
            if (provider) chunk.mesh->PrepareGraphicsResources(provider);
        }
        createMs += std::chrono::duration<double, std::milli>(SwapClock::now() - createStart).count();
        const auto storeStart = SwapClock::now();
        // Normally installed when it arrived (Update); a late one here.
        if (!built.installed && provider) InstallBuilt(built, provider);
        auto geometry = std::move(built.mesh);
        // Two slots in turn: the new mesh cross-fades in over the old one
        // with the step's progress (LevelSteps). Steps wait for the fade, so
        // a held one here is a step that ended early: end it.
        if (fade && chunk.fading) EndCrossfade(chunk, false);
        const int slot = fade ? 1 - chunk.slot : 0;
        // The level this replaces goes to the retired queue, released later.
        if (auto replaced = chunk.mesh->TakeRuntimeLod(slot))
            g_retiredMeshes[scene].meshes.push_back(std::move(replaced));
        chunk.mesh->StoreRuntimeLod(slot, std::move(geometry));
        // Seamless (SceneSettings::terrainSeamlessSwaps): the new level,
        // built and installed, replaces the old one in this frame (every
        // chunk of the step swaps here together); the old one goes to the
        // retired queue, released once the frames in flight are done. Its
        // vertices meet the coarser surface near the switch (geomorph), so
        // the swap is between matching shapes.
        const bool seamless = TerrainSeamlessSwaps(*scene);
        if (fade && !seamless && chunk.mesh->BeginRuntimeLodCrossfade(slot))
        {
            chunk.fading = true;
            chunk.fadeStep = g_steps[scene].shown;
            chunk.mesh->SetRuntimeLodCrossfade(0.f, 1.f);
        }
        else
        {
            chunk.mesh->SelectRuntimeLod(slot);
            chunk.fading = false;
            if (fade && seamless)
                if (auto replaced = chunk.mesh->TakeRuntimeLod(1 - slot))
                    g_retiredMeshes[scene].meshes.push_back(std::move(replaced));
        }
        chunk.slot = slot;
        storeMs += std::chrono::duration<double, std::milli>(SwapClock::now() - storeStart).count();
        chunk.object->enabled = m_drawn;
        chunk.shown = chunk.wanted;
        if (auto* appearance = chunk.object->GetComponent<TerrainBatchAppearance>())
            appearance->debugLevel = chunk.shown.level;
        // The collision copy follows the new mesh (Update rebuilds it) when
        // the chunk leaves level 0. At level 0 a new mesh differs only along
        // its seams (a neighbour's level changed): keep the cooked collider,
        // which was re-cooked on every such swap (post-physics p99 0.3 -> 7 ms).
        if (chunk.collision && chunk.shown.level != 0)
        {
            scene->RequestRemoveObject(chunk.collision);
            chunk.collision = nullptr;
        }
    }
    (void)eye;
    // A replaced volume's chunks go; (fromTerrain) the terrain's mesh hands over.
    const auto retireStart = SwapClock::now();
    for (auto& chunk : m_retiring) DropChunk(chunk);
    m_retiring.clear();
    retireMs = std::chrono::duration<double, std::milli>(SwapClock::now() - retireStart).count();
    TerrainEvents::chunkLevelChanges += levelChanges;
    TerrainEvents::chunkSeamChanges += seamChanges;
    ++TerrainEvents::volumeStepSwaps;
    static const bool logSwap = std::getenv("ENGINE_VOLUME_TERRAIN_LOG") != nullptr;
    if (logSwap && dropMs + createMs + storeMs + retireMs > 1.0)
        std::fprintf(stderr, "[VolumeSwap] drop %.1f create %.1f store %.1f retire %.1f ms\n", dropMs, createMs, storeMs, retireMs);
    // The new volume shows: its detail chunks may follow (a new step).
    if (!m_detailAllowed)
    {
        m_detailAllowed = true;
        if (std::any_of(m_chunks.begin(), m_chunks.end(), [](const Chunk& chunk) { return chunk.detail > 1; }))
            if (Owner && Owner->GetScene()) g_steps[Owner->GetScene()].dirty = true;
    }
    if (fromTerrain && !m_terrainHidden)
        {
            // The cell is drawn by its chunks from now on (a Terrain has no
            // height mesh; hide any other mesh on the object).
            if (auto* mesh = Owner->GetComponent<Mesh>()) mesh->SetAnimationVisible(false);
            m_terrainHidden = true;
            ++TerrainEvents::cellHandovers;
            // ENGINE_VOLUME_TERRAIN_LOG=1: when each cell handed over.
            static const bool log = std::getenv("ENGINE_VOLUME_TERRAIN_LOG") != nullptr;
            if (log)
            {
                size_t triangles = 0;
                for (const auto& chunk : m_chunks)
                    if (chunk.shown.level >= 0) triangles += chunk.triangles;
                std::printf("[VolumeTerrain] %s ready after %.1f s: %zu chunks, %zu triangles, %.1f MB density; "
                    "paint so far %.1f ms over %llu vertices\n",
                    Owner->name.c_str(), std::chrono::duration<double>(
                        std::chrono::steady_clock::now() - m_buildStarted).count(),
                    m_chunks.size(), triangles, m_volume->MemoryBytes() / 1.e6,
                    g_paintMicroseconds.load() / 1000.0, static_cast<unsigned long long>(g_paintVertices.load()));
            }
        }
}

void VolumeTerrain::InstallBuilt(Built& built, Engine::Graphics::IGraphicsProvider* provider)
{
    if (built.installed || !built.mesh || !provider) return;
    static const bool logInstalls = std::getenv("ENGINE_VOLUME_TERRAIN_LOG") != nullptr;
    const auto installStart = std::chrono::steady_clock::now();
    const size_t vertexCount = built.mesh->GetVertices().size(), indexCount = built.mesh->GetIndices().size();
    const bool onWorker = static_cast<bool>(built.vertexBuffer);
    auto* factory = provider->GetBufferFactory();
    const auto& vertices = built.mesh->GetVertices();
    const auto& indices = built.mesh->GetIndices();
    std::shared_ptr<Engine::Graphics::IGraphicsBuffer> vertexBuffer = std::move(built.vertexBuffer);
    if (!vertexBuffer)
        vertexBuffer = factory->CreateStaticVertexBufferDeferred(vertices.size() * sizeof(Mesh::Vertex), vertices.data());
    std::shared_ptr<Engine::Graphics::IGraphicsBuffer> indexBuffer = factory->CreateBuffer(
        Engine::Graphics::IGraphicsBuffer::Usage::IndexBuffer, Engine::Graphics::IGraphicsBuffer::AccessMode::Upload,
        indices.size() * sizeof(uint32_t), indices.data(), sizeof(uint32_t));
    built.mesh->InstallOwnBuffers(std::move(vertexBuffer), std::move(indexBuffer), factory);
    built.installed = true;
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - installStart).count();
    if (logInstalls && ms > .5)
        std::fprintf(stderr, "[VolumeInstall] %.2f ms, %zu vertices, %zu indices, vertex buffer from worker %d\n",
            ms, vertexCount, indexCount, onWorker ? 1 : 0);
}

void VolumeTerrain::AdvanceEditorFrame() { ++g_editorFrame; }

bool VolumeTerrain::HasManager() const
{
    if (group) return true;   // set by the manager on its cells
    for (const auto* parent = Owner ? Owner->Parent : nullptr; parent; parent = parent->Parent)
        if (parent->GetComponent<TerrainManager>()) return true;
    return false;
}

void VolumeTerrain::UpdateEditorStandalone(Engine::Scene::Scene& scene)
{
    if (scene.HasStarted()) return;
    // Collected first: an update adds chunk objects to the scene.
    std::vector<VolumeTerrain*> standalone;
    for (auto* volume : scene.GetComponents<VolumeTerrain>())
        if (volume->Owner && !volume->HasManager() && volume->Owner->IsEnabledInHierarchy())
            standalone.push_back(volume);
    // Managers' streaming advances the frame too: here only when none did
    // since the last call.
    static uint64_t lastFrame = 0;
    if (!standalone.empty() && g_editorFrame.load() == lastFrame) AdvanceEditorFrame();
    lastFrame = g_editorFrame.load();
    for (auto* volume : standalone) volume->Update();
}

void VolumeTerrain::SetReviewLevel(int level)
{
    level = level < 0 ? -1 : std::min(level, LevelCount - 1);
    if (level == g_reviewLevel) return;
    g_reviewLevel = level;
    for (auto& [scene, steps] : g_steps) steps.dirty = true;
}

int VolumeTerrain::ReviewLevel() { return g_reviewLevel; }

namespace
{
// The game camera's world position and field of view, found once a frame
// for every volume (each cell searched the scene's cameras twice a frame).
struct FrameView { glm::dvec3 eye{0.0}; float fov = 60.f; };
FrameView ViewOfFrame(Engine::Scene::Scene& scene)
{
    static const void* cachedScene = nullptr;
    static uint64_t cachedFrame = UINT64_MAX;
    static FrameView view;
    if (cachedScene == &scene && cachedFrame == FrameOf(scene)) return view;
    cachedScene = &scene;
    cachedFrame = FrameOf(scene);
    view.eye = glm::dvec3(scene.editorCamera.transform.GetWorldPosition());
    view.fov = 60.f;
    if (scene.HasStarted())
        if (auto* camera = scene.FindGameCamera(); camera && camera->Owner)
        {
            view.eye = camera->Owner->transform.GetWorldPositionD();
            view.fov = camera->fov;
        }
    return view;
}
}

void VolumeTerrain::Update()
{
    // Idle (m_idle): nothing to do until the level step moves, the source
    // changes or the camera comes within collision reach. Checked first:
    // every loaded cell ran the whole update every frame (~16 % of the
    // simulation thread at 300 cells, 2026-11-29).
    if (m_idle && Owner && Owner->GetScene() == m_idleScene && m_idleSteps)
    {
        auto& scene = *Owner->GetScene();
        auto& steps = *static_cast<LevelSteps*>(m_idleSteps);
        const glm::dvec3 eye = ViewOfFrame(scene).eye;
        Advance(steps, FrameOf(scene), eye, lodStepMetres);
        const double reach = double(collisionDistance) * 1.5 + 1.0;
        const auto outside = [&](const glm::dvec3& point) {
            return glm::length(point - glm::clamp(point, m_idleWorldMinimum, m_idleWorldMaximum)) > reach; };
        const bool quiet = !m_volumeJob.valid() && !m_rebuildPending && !m_errorJob.valid() &&
            (!fromTerrain || !m_idleTerrain || m_idleTerrain->GetSurfaceRevision() == m_terrainSurfaceRevision) &&
            outside(eye);
        // A collision-only cell out of reach of the step's camera wants no
        // level in any step (LevelAt): it is keyed and prepared for a new
        // step at once, and no fade concerns it. While flying the steps move
        // and fade almost every frame, which kept every cell on the full path.
        if (quiet && m_idleHidden && collisionOnly && outside(steps.camera))
        {
            if (m_keysStep != steps.step) { m_keysStep = steps.step; m_preparedStep = steps.step; }
            m_idleStep = steps.step;
            m_idleShown = steps.shown;
            return;
        }
        if (quiet && steps.step == m_idleStep && steps.shown == m_idleShown && !steps.swap && !steps.fading)
            return;
    }
    m_idle = false;
    using UpdateClock = std::chrono::steady_clock;
    const auto updateStart = UpdateClock::now();
    double installMs = 0.0, swapMs = 0.0, collisionMs = 0.0;
    double arrivalMs = 0.0, uploadMs = 0.0, keysMs = 0.0, launchMs = 0.0;
    int launched = 0;
    int collisionsBuilt = 0;
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    if (scene && fromTerrain && m_terrainSurfaceRevision)
        if (const auto* terrain = Owner->GetComponent<Terrain>();
            terrain && terrain->GetSurfaceRevision() != m_terrainSurfaceRevision)
        {
            // The heights or paint changed (brushes, seam stitching).
            m_terrainSurfaceRevision = terrain->GetSurfaceRevision();
            Refresh();
        }
    if (scene && fromTerrain)
    {
        if (m_volumeJob.valid() && m_volumeJob.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
        {
            auto built = m_volumeJob.get();
            // Stale (the input changed while it was built): build again.
            if (!m_rebuildPending && built)
            {
                // A replacement: the current chunks draw until the new ones
                // swap in.
                for (auto& chunk : m_chunks)
                {
                    if (chunk.job.valid()) chunk.job.wait();
                    m_retiring.push_back(std::move(chunk));
                }
                m_chunks.clear();
                m_volume = std::move(built);
                // Detail chunks sample the density this volume was built from
                // (its margin of 9 samples is as far as they read).
                m_input = m_buildInput;
                m_density = m_input
                    ? std::make_shared<const TerrainDensityField>(*m_input, 10.f * m_volume->spacing,
                        2.f * m_volume->spacing) : nullptr;
                const auto installStart = UpdateClock::now();
                InstallVolume();
                installMs = std::chrono::duration<double, std::milli>(UpdateClock::now() - installStart).count();
            }
        }
        if (!m_volumeJob.valid() && m_rebuildPending) m_rebuildPending = !StartBuild();
    }
    if (!scene || !m_volume) return;
    // The camera, in the world and in the volume's space.
    const FrameView frameView = ViewOfFrame(*scene);
    const glm::dvec3 eyeWorld = frameView.eye;
    const glm::vec3 eye = glm::vec3(glm::inverse(Owner->transform.GetWorldMatrixD()) * glm::dvec4(eyeWorld, 1.0));
    // Edit mode has no game clock (its delta is 0, so fades never ended):
    // the time since this volume's last update instead.
    float delta = std::clamp(scene->GetDeltaTime(), 0.f, .1f);
    if (!scene->HasStarted())
    {
        const auto now = UpdateClock::now();
        delta = m_editorTick.time_since_epoch().count() == 0 ? 0.f
            : std::clamp(std::chrono::duration<float>(now - m_editorTick).count(), 0.f, .1f);
        m_editorTick = now;
    }

    {
        const float fov = frameView.fov;
        g_errorPixelsPerRadian = 1080.f / (2.f * std::tan(glm::radians(std::clamp(fov, 1.f, 170.f)) * .5f));
    }
    if (m_errorJob.valid() && m_errorJob.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
    {
        auto errors = m_errorJob.get();
        if (errors.size() == m_chunks.size())
        {
            for (size_t i = 0; i < errors.size(); ++i) { m_chunks[i].error = errors[i]; m_chunks[i].errorReady = true; }
            if (ScreenErrorPixels(screenError) > 0.f) g_steps[scene].dirty = true;   // choose levels again
        }
    }
    auto& steps = g_steps[scene];
    Advance(steps, FrameOf(*scene), eyeWorld, lodStepMetres);
    ReleaseRetiredMeshes(scene, FrameOf(*scene));
    const auto self = steps.members.find({group ? group : Owner, cellX, cellZ});
    const bool member = self != steps.members.end() && self->second == this;

    // Finished meshing jobs: kept if still wanted.
    const auto arrivalStart = UpdateClock::now();
    for (auto& chunk : m_chunks)
        if (chunk.meshing && chunk.job.valid() &&
            chunk.job.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
        {
            chunk.meshing = false;
            Built built = chunk.job.get();
            if (built.key == chunk.wanted && chunk.wanted != chunk.shown) chunk.ready = std::move(built);
        }
    arrivalMs = std::chrono::duration<double, std::milli>(UpdateClock::now() - arrivalStart).count();
    if (member && m_keysStep != steps.step)
    {
        const auto keysStart = UpdateClock::now();
        ChooseKeys(steps.camera);
        m_keysStep = steps.step;
        keysMs = std::chrono::duration<double, std::milli>(UpdateClock::now() - keysStart).count();
    }
    if (member && steps.swap && m_keysStep == steps.shown)
    {
        const auto swapStart = UpdateClock::now();
        SwapIn(eye);
        swapMs = std::chrono::duration<double, std::milli>(UpdateClock::now() - swapStart).count();
    }

    // Finished chunks' GPU buffers, nearest first, under the shared budget,
    // so the swap never installs them.
    if (auto* provider = scene->GetGraphicsProvider())
    {
        auto& budget = g_installBudgets[scene];
        if (budget.frame != FrameOf(*scene))
            budget = {FrameOf(*scene), 0.0, 0};
        std::vector<std::pair<float, size_t>> arrived;
        for (size_t i = 0; i < m_chunks.size(); ++i)
            if (m_chunks[i].ready && !m_chunks[i].ready->installed && m_chunks[i].ready->mesh)
                arrived.emplace_back(DistanceToBox(eye, m_chunks[i].minimum, m_chunks[i].maximum), i);
        std::sort(arrived.begin(), arrived.end());
        for (const auto& [distance, i] : arrived)
        {
            if (budget.installs > 0 && budget.usedMs >= InstallBudgetMs()) break;
            const auto installStart = UpdateClock::now();
            InstallBuilt(*m_chunks[i].ready, provider);
            const double spent = std::chrono::duration<double, std::milli>(UpdateClock::now() - installStart).count();
            budget.usedMs += spent;
            uploadMs += spent;
            ++budget.installs;
        }
    }

    // Mesh what the step being prepared needs, nearest first.
    bool prepared = member && m_keysStep == steps.step;
    std::vector<std::pair<float, size_t>> wanting;
    for (size_t i = 0; i < m_chunks.size(); ++i)
    {
        const auto& chunk = m_chunks[i];
        if (chunk.wanted == chunk.shown || chunk.wanted.level < 0) continue;
        if (chunk.ready && chunk.ready->key == chunk.wanted)
        {
            // Meshed; prepared once its buffers are in.
            if (!chunk.ready->installed && chunk.ready->mesh) prepared = false;
            continue;
        }
        prepared = false;
        if (!chunk.meshing) wanting.emplace_back(DistanceToBox(eye, chunk.minimum, chunk.maximum), i);
    }
    m_preparedStep = prepared ? steps.step : 0;
    std::sort(wanting.begin(), wanting.end());
    const auto launchStart = UpdateClock::now();
    const int cells = std::clamp(chunkCells, 4, 256);
    for (const auto& [distance, i] : wanting)
    {
        if (g_meshJobs.fetch_add(1) >= MaxMeshJobs()) { g_meshJobs.fetch_sub(1); break; }
        auto& chunk = m_chunks[i];
        const Key key = chunk.wanted;
        const int stride = 1 << key.level;
        // Chunks tile exactly; the seams join levels (SurfaceNetsSeams).
        const glm::ivec3 first = m_volume->interiorFirst + chunk.index * cells;
        const glm::ivec3 span(std::max(cells / stride, 1));
        SurfaceNetsSeams seams;
        seams.strides = key.strides;
        // Detail neighbours (-factor): present and finer than this chunk.
        for (size_t n = 0; n < seams.strides.size(); ++n)
            if (seams.strides[n] < 0) { seams.strides[n] = 1; seams.finer[n] = true; }
        seams.alignment = m_volume->interiorFirst;
        seams.cellSamples = glm::ivec2(m_volume->InteriorCells().x, m_volume->InteriorCells().z);
        // Edges toward cells that are not loaded end on distant terrain:
        // skirted, as the distant nodes' own edges are (TerrainManagerFarVolume).
        // Vertical (in the cell's border plane): along the normals a slope's
        // skirt reached sideways under the neighbour's coarser distant
        // surface and poked up through it, flickering against it (user,
        // 2026-11-28).
        seams.skirt = 2.f * m_volume->spacing * float(stride) + 2.f;
        seams.skirtVertical = true;
        // A chunk on the map's outer edge: no skirt there, the terrain ends.
        {
            const glm::ivec3 interior = m_volume->InteriorCells();
            seams.outerEdge = {mapEdge[0] && chunk.index.x == 0, mapEdge[1] && (chunk.index.x + 1) * cells >= interior.x,
                               mapEdge[2] && chunk.index.z == 0, mapEdge[3] && (chunk.index.z + 1) * cells >= interior.z};
        }
        auto cellVolumes = m_cellVolumes;   // held by the job
        const float start = steepStart, end = steepEnd, extent = m_extent;
        const bool weights = !m_layerMaterials.empty();
        const int steep = steepLayer;
        const RockSurface rock = m_rock;
        auto* provider = scene->GetGraphicsProvider();
        auto* bufferFactory = provider ? provider->GetBufferFactory() : nullptr;
        const bool workerBuffer = bufferFactory &&
            bufferFactory->SupportsWorkerThreadStaticVertexBufferCreation();
        // Geomorph (ApplyGeomorphTargets): toward the next level, which takes
        // over past this level's distance; not the last level, nor a border
        // chunk held at the distant nodes' level. ENGINE_TERRAIN_GEOMORPH=0 off.
        static const bool geomorph = [] {
            const char* value = std::getenv("ENGINE_TERRAIN_GEOMORPH");
            return !(value && value[0] == '0'); }();
        const float levelBounds[LevelCount] = {lod1Distance, lod2Distance, lod3Distance, drawDistance};
        // Fixed edges: levels never change, so nothing to morph toward.
        const float errorMorph = ErrorMorphDistance(chunk, key.level);
        const bool morphs = geomorph && (!fixedEdges || errorMorph > 0.f) && key.level >= 0 &&
            key.level + 1 < LevelCount && !(BorderLevel() >= 0 && BordersDistant(chunk.world));
        const float morphDistance = !morphs ? 0.f : errorMorph > 0.f ? errorMorph : levelBounds[key.level];
        auto stampCuts = StampCutsFor(chunk.minimum, chunk.maximum);
        // External cuts with a filled border (buildings' ground pads): closed by this chunk
        // within its own square, and only by the chunk whose height holds the pad, so the
        // chunks above and beside it do not fill it again.
        std::shared_ptr<std::vector<TerrainStampCut>> fillCuts;
        if (m_externalCuts)
            for (const auto& cut : *m_externalCuts)
            {
                if (!cut.fill || cut.inner.empty() || cut.high.x < chunk.minimum.x || cut.low.x > chunk.maximum.x ||
                    cut.high.y < chunk.minimum.z || cut.low.y > chunk.maximum.z) continue;
                const float pad = cut.inner.front().y;
                if (pad < chunk.minimum.y || pad >= chunk.maximum.y) continue;
                if (!fillCuts) fillCuts = std::make_shared<std::vector<TerrainStampCut>>();
                fillCuts->push_back(cut);
            }
        const glm::vec2 fillLow(chunk.minimum.x, chunk.minimum.z), fillHigh(chunk.maximum.x, chunk.maximum.z);
        if (key.detail > 0 && m_density)
        {
            // Detail: meshed from a lattice `factor` times finer (the finest
            // among it and its detail neighbours), where it owns every edge it
            // shares with coarser neighbours.
            int factor = key.detail;
            for (int neighbourStride : key.strides)
                if (neighbourStride < 0) factor = std::max(factor, -neighbourStride);
            const glm::ivec3 alignment = m_volume->interiorFirst;
            const glm::ivec2 cellSamples(m_volume->InteriorCells().x, m_volume->InteriorCells().z);
            chunk.job = std::async(std::launch::async,
                [volume = m_volume, density = m_density, paint = m_paint, first, key, factor, alignment,
                 cellSamples, start, end, extent, weights, steep, rock, cellVolumes, bufferFactory, workerBuffer,
                 cells, stampCuts, fillCuts, fillLow, fillHigh]() mutable
                {
                    JobSlot slot{&g_meshJobs};
                    Built built;
                    built.key = key;
                    std::vector<Mesh::Vertex> vertices;
                    std::vector<uint32_t> indices;
                    const auto detailStart = std::chrono::steady_clock::now();
                    MeshDetailChunk(*volume, cellVolumes, alignment, cellSamples, *density, first, cells, key,
                        factor, vertices, indices);
                    if (stampCuts)
                    {
                        std::vector<uint32_t> stitched;
                        StitchTerrainStamps(vertices, indices, *stampCuts, &stitched);
                        if (fillCuts) FillTerrainStampInteriors(vertices, indices, *fillCuts, &stitched, &fillLow, &fillHigh);
                    }
                    static const bool detailLog = std::getenv("ENGINE_VOLUME_TERRAIN_LOG") != nullptr;
                    if (detailLog)
                        std::printf("[VolumeTerrain] detail chunk (%d, %d, %d) x%d: %zu triangles, %.0f ms\n",
                            first.x, first.y, first.z, factor, indices.size() / 3,
                            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - detailStart).count());
                    if (paint) ApplyPaintWeights(vertices, *paint, steep, start, end, rock);
                    else if (weights) ApplySlopeWeights(vertices, start, end, extent);
                    if (indices.empty()) return built;
                    const auto bounds = Mesh::PrepareIndexedGeometry(vertices, indices);
                    if (!bounds) return built;
                    built.triangles = indices.size() / 3;
                    auto mesh = std::make_unique<Mesh>();
                    if (!mesh->SetPreparedIndexedGeometry(std::move(vertices), std::move(indices), *bounds))
                        return built;
                    const auto& meshVertices = mesh->GetVertices();
                    if (workerBuffer)
                        built.vertexBuffer = bufferFactory->CreateStaticVertexBuffer(
                            meshVertices.size() * sizeof(Mesh::Vertex), meshVertices.data());
                    built.mesh = std::move(mesh);
                    return built;
                });
            chunk.jobKey = key;
            chunk.meshing = true;
            ++launched;
            continue;
        }
        chunk.job = std::async(std::launch::async,
            [volume = m_volume, paint = m_paint, first, span, stride, seams, key, start, end, extent,
             weights, steep, rock, cellVolumes, bufferFactory, workerBuffer, cells, morphDistance,
             stampCuts, fillCuts, fillLow, fillHigh]() mutable
            {
                JobSlot slot{&g_meshJobs};
                for (size_t i = 0; i < cellVolumes.size(); ++i)
                    seams.cellVolumes[i] = i == 4 ? nullptr : cellVolumes[i].get();
                Built built;
                built.key = key;
                std::vector<Mesh::Vertex> vertices;
                std::vector<uint32_t> indices;
                MeshSurfaceNets(*volume, first, span, stride, seams, vertices, indices);
                // Stitched stamps: cut along their footprints, strips to their borders.
                std::vector<uint32_t> stitched;
                if (stampCuts) StitchTerrainStamps(vertices, indices, *stampCuts, &stitched);
                if (stampCuts && fillCuts)
                    FillTerrainStampInteriors(vertices, indices, *fillCuts, &stitched, &fillLow, &fillHigh);
                if (paint)
                {
                    const auto paintStart = std::chrono::steady_clock::now();
                    ApplyPaintWeights(vertices, *paint, steep, start, end, rock);
                    g_paintMicroseconds += uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(
                        std::chrono::steady_clock::now() - paintStart).count());
                    g_paintVertices += vertices.size();
                }
                else if (weights) ApplySlopeWeights(vertices, start, end, extent);
                if (morphDistance > 0.f && !indices.empty())
                {
                    ApplyGeomorphTargets(vertices, *volume, first, cells, stride, morphDistance);
                    // The cut and the strips stay where they meet the stamp.
                    for (const uint32_t v : stitched)
                        if (v < vertices.size()) vertices[v].uvChannels[3][2] = vertices[v].uvChannels[3][3] = 0.f;
                }
                if (indices.empty()) return built;
                const auto bounds = Mesh::PrepareIndexedGeometry(vertices, indices);
                if (!bounds) return built;
                built.triangles = indices.size() / 3;
                auto mesh = std::make_unique<Mesh>();
                if (!mesh->SetPreparedIndexedGeometry(std::move(vertices), std::move(indices), *bounds))
                    return built;
                // Each chunk is unique: its own buffers, not the shared
                // content cache (see Mesh::InstallOwnBuffers).
                const auto& meshVertices = mesh->GetVertices();
                if (workerBuffer)
                    built.vertexBuffer = bufferFactory->CreateStaticVertexBuffer(
                        meshVertices.size() * sizeof(Mesh::Vertex), meshVertices.data());
                built.mesh = std::move(mesh);
                return built;
            });
        chunk.jobKey = key;
        chunk.meshing = true;
        ++launched;
    }
    launchMs = std::chrono::duration<double, std::milli>(UpdateClock::now() - launchStart).count();

    // Fades, collision near the camera, stats.
    m_stats = {};
    for (auto& chunk : m_chunks)
    {
        if (chunk.fading && chunk.mesh)
        {
            // Overlapped: the incoming level is complete by the middle of
            // the step's fade, then the outgoing one leaves; done, the old
            // mesh goes.
            // Only the shown step's fade is under way; a chunk still fading
            // from an earlier one is done.
            const float progress = steps.fading && chunk.fadeStep == steps.shown ? steps.fadeProgress : 1.f;
            chunk.mesh->SetRuntimeLodCrossfade(std::min(1.f, 2.f * progress), std::min(1.f, 2.f - 2.f * progress));
            if (progress >= 1.f) EndCrossfade(chunk, true);
        }
        const float distance = DistanceToBox(eye, chunk.minimum, chunk.maximum);
        if (chunk.collision && (distance > collisionDistance * 1.5f || chunk.shown.level != 0))
        {
            scene->RequestRemoveObject(chunk.collision);
            chunk.collision = nullptr;
        }
        else if (!chunk.collision && chunk.shown.level == 0 && chunk.mesh && chunk.triangles &&
            distance <= collisionDistance)
            if (const Mesh* shown = chunk.mesh->GetRuntimeLodMesh(chunk.slot))
            {
                const auto collisionStart = UpdateClock::now();
                ++collisionsBuilt;
                const auto& i = chunk.index;
                chunk.collision = scene->AddObject("Volume collision " + std::to_string(i.x) + "," +
                    std::to_string(i.y) + "," + std::to_string(i.z));
                chunk.collision->runtimeOnly = true;
                scene->SetParentLocal(chunk.collision, Owner);
                auto* mesh = chunk.collision->AddComponent<Mesh>();
                mesh->SetIndexedGeometry(shown->GetVertices(), shown->GetIndices());
                mesh->SetAnimationVisible(false);   // collision only, never drawn
                auto* collider = chunk.collision->AddComponent<MeshObjectCollider>();
                collider->convex = false;
                auto* body = chunk.collision->AddComponent<RigidBody>();
                body->bodyType = "Static";
                body->useGravity = false;
                body->friction = .9f;
                body->restitution = 0.f;
                collisionMs += std::chrono::duration<double, std::milli>(UpdateClock::now() - collisionStart).count();
            }
        if (chunk.object && chunk.shown.level >= 0)
        {
            ++m_stats.chunksShown;
            m_stats.triangles += chunk.triangles;
            ++m_stats.chunksAtLevel[chunk.shown.level];
        }
        m_stats.colliders += chunk.collision != nullptr;
        m_stats.chunksMeshing += chunk.meshing;
    }
    // Idle from here until the step moves (see m_idle).
    {
        // Not before the cell has handed over (SwapIn sets m_terrainHidden,
        // which the distant quadtree waits for to draw its near leaves).
        bool busy = (fromTerrain && !m_terrainHidden) ||
            launched > 0 || m_stats.chunksMeshing > 0 || m_stats.colliders > 0 ||
            m_volumeJob.valid() || m_rebuildPending || m_errorJob.valid() ||
            (member && (m_keysStep != steps.step || m_preparedStep != steps.step));
        glm::vec3 low(3.0e38f), high(-3.0e38f);
        for (const auto& chunk : m_chunks)
        {
            busy = busy || chunk.fading || chunk.meshing ||
                (chunk.ready && !chunk.ready->installed && chunk.ready->mesh);
            low = glm::min(low, chunk.minimum);
            high = glm::max(high, chunk.maximum);
        }
        m_idle = !busy && !m_chunks.empty();
        m_idleHidden = true;
        for (const auto& chunk : m_chunks)
            if (chunk.wanted.level >= 0 || chunk.shown.level >= 0 || chunk.mesh) { m_idleHidden = false; break; }
        m_idleStep = steps.step;
        m_idleShown = steps.shown;
        m_idleMinimum = low;
        m_idleMaximum = high;
        m_idleScene = scene;
        m_idleSteps = &steps;
        m_idleTerrain = Owner->GetComponent<Terrain>();
        // The box in world space (the volume's transform is static).
        const glm::dmat4 world = Owner->transform.GetWorldMatrixD();
        glm::dvec3 worldLow(3.0e38), worldHigh(-3.0e38);
        for (int corner = 0; corner < 8; ++corner)
        {
            const glm::dvec3 local((corner & 1) ? high.x : low.x, (corner & 2) ? high.y : low.y,
                (corner & 4) ? high.z : low.z);
            const glm::dvec3 point = glm::dvec3(world * glm::dvec4(local, 1.0));
            worldLow = glm::min(worldLow, point);
            worldHigh = glm::max(worldHigh, point);
        }
        m_idleWorldMinimum = worldLow;
        m_idleWorldMaximum = worldHigh;
    }
    // ENGINE_VOLUME_TERRAIN_LOG=1: updates that took a while, and on what.
    static const bool logSlow = std::getenv("ENGINE_VOLUME_TERRAIN_LOG") != nullptr;
    const double totalMs = std::chrono::duration<double, std::milli>(UpdateClock::now() - updateStart).count();
    if (logSlow && scene)
    {
        // All volumes of a frame together.
        static std::map<const void*, std::tuple<uint64_t, double, int>> frames;
        static std::map<const void*, size_t> s_logColliders, s_logMeshed;
        auto& [frame, sum, count] = frames[scene];
        if (frame != scene->GetFrameIndex())
        {
            if (sum > 3.0)
                std::printf("[VolumeTerrain] frame %llu all volumes %.1f ms over %d updates\n",
                    static_cast<unsigned long long>(frame), sum, count);
            // Every 600 frames: colliders and meshed chunks over all volumes
            // (collisionOnly keeps level 0 near the camera only).
            if (frame % 600 == 0)
                std::printf("[VolumeTerrain] frame %llu colliders %zu, chunks with a mesh %zu\n",
                    static_cast<unsigned long long>(frame), s_logColliders[scene], s_logMeshed[scene]);
            s_logColliders[scene] = s_logMeshed[scene] = 0;
            frame = scene->GetFrameIndex(); sum = 0.0; count = 0;
        }
        sum += totalMs; ++count;
        s_logColliders[scene] += m_stats.colliders;
        for (const auto& chunk : m_chunks) s_logMeshed[scene] += chunk.shown.level >= 0 && chunk.mesh;
    }
    if (logSlow && totalMs > 1.0 && Owner)
        std::printf("[VolumeTerrain] %s frame %llu update %.1f ms: install %.1f, swap %.1f, collision %.1f (%d built), arrivals %.1f, uploads %.1f, keys %.1f, launch %.1f (%d jobs)\n",
            Owner->name.c_str(), static_cast<unsigned long long>(scene ? scene->GetFrameIndex() : 0),
            totalMs, installMs, swapMs, collisionMs, collisionsBuilt, arrivalMs, uploadMs, keysMs, launchMs, launched);
}


namespace
{
// ENGINE_VOLUME_TERRAIN_DUMP=<folder>: the first check that finds a hole
// writes the cells around it there (their volumes as v2 .volume files and
// each chunk's shown level and seams), so it can be meshed again offline.
void DumpVolume(const std::string& path, const TerrainVolume& v)
{
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    const auto write = [&](const auto& value) { file.write(reinterpret_cast<const char*>(&value), sizeof(value)); };
    write(uint64_t(0x314c4f56524e5254ull));
    write(uint32_t(2));
    write(int32_t(v.sizeX)); write(int32_t(v.sizeY)); write(int32_t(v.sizeZ));
    write(v.spacing); write(v.origin.x); write(v.origin.y); write(v.origin.z); write(v.unitsPerMetre);
    write(uint32_t(v.chunkSamples));
    for (const auto& chunk : v.chunks)
    {
        if (chunk.samples.empty()) { write(uint8_t(0)); write(chunk.uniform); continue; }
        write(uint8_t(1));
        file.write(reinterpret_cast<const char*>(chunk.samples.data()), chunk.samples.size() * sizeof(int16_t));
    }
}
}

void VolumeTerrain::CheckLayer(const std::vector<VolumeTerrain*>& volumes)
{
    // Every shown triangle of every volume, in world space relative to the
    // first volume (doubles, then floats near the origin).
    if (volumes.empty() || !volumes.front()->Owner) return;
    const auto started = std::chrono::steady_clock::now();
    const glm::dvec3 base = volumes.front()->Owner->transform.GetWorldPositionD();
    std::vector<glm::vec3> corners;
    struct Area { glm::vec2 low, high; const VolumeTerrain* volume; };
    std::vector<Area> areas;
    for (const auto* volume : volumes)
    {
        if (!volume->m_volume || !volume->Owner) continue;
        const glm::dmat4 world = volume->Owner->transform.GetWorldMatrixD();
        const auto& v = *volume->m_volume;
        const glm::vec3 low = v.origin + glm::vec3(v.interiorFirst) * v.spacing;
        const glm::vec3 high = low + glm::vec3(v.InteriorCells()) * v.spacing;
        const glm::dvec3 a = glm::dvec3(world * glm::dvec4(glm::dvec3(low), 1.0)) - base;
        const glm::dvec3 b = glm::dvec3(world * glm::dvec4(glm::dvec3(high), 1.0)) - base;
        areas.push_back({glm::vec2(std::min(a.x, b.x), std::min(a.z, b.z)),
            glm::vec2(std::max(a.x, b.x), std::max(a.z, b.z)), volume});
        for (const auto& chunk : volume->m_chunks)
        {
            if (!chunk.mesh || chunk.shown.level < 0 || !chunk.object || !chunk.object->enabled) continue;
            const Mesh* mesh = chunk.mesh->GetRuntimeLodMesh(chunk.slot);
            if (!mesh) continue;
            const auto& vertices = mesh->GetVertices();
            for (uint32_t index : mesh->GetIndices())
            {
                const auto& p = vertices[index].pos;
                corners.push_back(glm::vec3(glm::dvec3(world * glm::dvec4(p[0], p[1], p[2], 1.0)) - base));
            }
        }
    }
    if (corners.empty() || areas.empty()) return;
    glm::vec2 low(1e30f), high(-1e30f);
    for (const auto& area : areas) { low = glm::min(low, area.low); high = glm::max(high, area.high); }
    // Triangles bucketed by x, z bounds (2 m buckets).
    constexpr float Bucket = 2.f;
    const int across = int(std::ceil((high.x - low.x) / Bucket)) + 1, deep = int(std::ceil((high.y - low.y) / Bucket)) + 1;
    std::vector<std::vector<uint32_t>> buckets(size_t(across) * deep);
    const auto bucketOf = [&](float x, float z) {
        return size_t(std::clamp(int((z - low.y) / Bucket), 0, deep - 1)) * across +
            size_t(std::clamp(int((x - low.x) / Bucket), 0, across - 1));
    };
    for (uint32_t t = 0; t + 2 < corners.size(); t += 3)
    {
        const glm::vec3 a = glm::min(corners[t], glm::min(corners[t + 1], corners[t + 2]));
        const glm::vec3 b = glm::max(corners[t], glm::max(corners[t + 1], corners[t + 2]));
        for (float z = std::floor((a.z - low.y) / Bucket) * Bucket + low.y; z <= b.z; z += Bucket)
            for (float x = std::floor((a.x - low.x) / Bucket) * Bucket + low.x; x <= b.x; x += Bucket)
                buckets[bucketOf(x + .5f * Bucket, z + .5f * Bucket)].push_back(t);
    }
    const auto areaName = [&](float x, float z) {
        for (const auto& area : areas)
            if (x >= area.low.x && x <= area.high.x && z >= area.low.y && z <= area.high.y)
                return area.volume->Owner->name;
        return std::string("?");
    };
    // Columns every metre, off the grid's lines, inside the cells (not
    // within a metre of the outer edge of them all).
    size_t columns = 0, holes = 0, doubled = 0, otherEven = 0, printed = 0;
    glm::vec2 firstHole(1e30f);
    for (const auto& area : areas)
        for (float z = area.low.y + .5137f; z < area.high.y; z += 1.f)
            for (float x = area.low.x + .5211f; x < area.high.x; x += 1.f)
            {
                if (x < low.x + 1.f || x > high.x - 1.f || z < low.y + 1.f || z > high.y - 1.f) continue;
                std::vector<float> hits;
                for (uint32_t t : buckets[bucketOf(x, z)])
                {
                    const glm::vec3 &a = corners[t], &b = corners[t + 1], &c = corners[t + 2];
                    const float area2 = (b.x - a.x) * (c.z - a.z) - (c.x - a.x) * (b.z - a.z);
                    if (std::abs(area2) < 1e-9f) continue;
                    const float u = ((b.x - x) * (c.z - z) - (c.x - x) * (b.z - z)) / area2;
                    const float v = ((c.x - x) * (a.z - z) - (a.x - x) * (c.z - z)) / area2;
                    const float w = 1.f - u - v;
                    if (u < 0.f || v < 0.f || w < 0.f) continue;
                    hits.push_back(a.y * u + b.y * v + c.y * w);
                }
                ++columns;
                if (hits.size() % 2 == 1) continue;
                std::sort(hits.begin(), hits.end());
                bool close = false;
                for (size_t i = 1; i < hits.size(); ++i) close = close || hits[i] - hits[i - 1] < 1.f;
                const char* kind = hits.empty() ? "hole" : close ? "doubled" : "even";
                if (hits.empty() && firstHole.x > 1e29f) firstHole = glm::vec2(x, z);
                ++(hits.empty() ? holes : close ? doubled : otherEven);
                if (printed++ < 30)
                {
                    std::printf("[VolumeTerrain check]   %s at %.1f, %.1f (world %.1f, %.1f) in %s, %zu crossings\n",
                        kind, x, z, x + base.x, z + base.z, areaName(x, z).c_str(), hits.size());
                    // The first few: does the density have a surface there,
                    // and what do the column's chunks show?
                    if (printed <= 4)
                        for (const auto& owner : areas)
                        {
                            if (x < owner.low.x || x > owner.high.x || z < owner.low.y || z > owner.high.y) continue;
                            const auto* volume = owner.volume;
                            const glm::dmat4 inverse = glm::inverse(volume->Owner->transform.GetWorldMatrixD());
                            const glm::vec3 local(inverse * glm::dvec4(base + glm::dvec3(x, 0.0, z), 1.0));
                            const auto& v = *volume->m_volume;
                            int changes = 0;
                            float last = v.Sample(glm::vec3(local.x, v.origin.y, local.z));
                            for (int j = 1; j < v.sizeY; ++j)
                            {
                                const float d = v.Sample(glm::vec3(local.x, v.origin.y + j * v.spacing, local.z));
                                changes += (d > 0.f) != (last > 0.f);
                                last = d;
                            }
                            std::printf("[VolumeTerrain check]     density: %d sign changes over y %.0f..%.0f\n",
                                changes, v.origin.y, v.origin.y + (v.sizeY - 1) * v.spacing);
                            for (const auto& chunk : volume->m_chunks)
                                if (local.x >= chunk.minimum.x && local.x <= chunk.maximum.x &&
                                    local.z >= chunk.minimum.z && local.z <= chunk.maximum.z)
                                    std::printf("[VolumeTerrain check]     chunk %d,%d,%d (world %d,%d,%d): shown %d, "
                                        "wanted %d, %zu triangles, object %s, meshing %d, ready %d\n",
                                        chunk.index.x, chunk.index.y, chunk.index.z, chunk.world.x, chunk.world.y,
                                        chunk.world.z, chunk.shown.level, chunk.wanted.level, chunk.triangles,
                                        chunk.object ? (chunk.object->enabled ? "on" : "off") : "none",
                                        int(chunk.meshing), int(chunk.ready.has_value()));
                        }
                }
            }
    static bool dumped = false;
    const char* dumpFolder = std::getenv("ENGINE_VOLUME_TERRAIN_DUMP");
    // ENGINE_VOLUME_TERRAIN_DUMP_HOLES: only a check with at least this many.
    const char* dumpHoles = std::getenv("ENGINE_VOLUME_TERRAIN_DUMP_HOLES");
    if (dumpFolder && !dumped && firstHole.x < 1e29f && holes >= size_t(dumpHoles ? std::atoi(dumpHoles) : 1))
    {
        dumped = true;
        std::error_code error;
        std::filesystem::create_directories(dumpFolder, error);
        const glm::dvec3 hole = base + glm::dvec3(firstHole.x, 0.0, firstHole.y);
        std::ofstream holes(std::string(dumpFolder) + "/hole.txt");
        holes << hole.x << ' ' << hole.z << '\n';
        for (const auto* volume : volumes)
        {
            const glm::dvec3 at = volume->Owner->transform.GetWorldPositionD();
            const auto& v = *volume->m_volume;
            const double span = v.InteriorCells().x * double(v.spacing);
            if (hole.x < at.x - span || hole.x > at.x + 2 * span || hole.z < at.z - span || hole.z > at.z + 2 * span)
                continue;
            const std::string name = std::string(dumpFolder) + "/cell_" + std::to_string(volume->cellX) + "_" +
                std::to_string(volume->cellZ);
            DumpVolume(name + ".volume", v);
            std::ofstream chunks(name + ".chunks");
            const glm::ivec3 cells = v.InteriorCells();
            chunks << v.interiorFirst.x << ' ' << v.interiorFirst.y << ' ' << v.interiorFirst.z << ' '
                   << cells.x << ' ' << cells.y << ' ' << cells.z << ' ' << volume->cellX << ' ' << volume->cellZ << ' '
                   << at.x << ' ' << at.y << ' ' << at.z << ' ' << volume->chunkCells << '\n';
            for (const auto& chunk : volume->m_chunks)
            {
                chunks << chunk.index.x << ' ' << chunk.index.y << ' ' << chunk.index.z << ' ' << chunk.shown.level;
                for (int stride : chunk.shown.strides) chunks << ' ' << stride;
                chunks << '\n';
            }
        }
        std::printf("[VolumeTerrain check] dumped the cells around %.1f, %.1f to %s\n", hole.x, hole.z, dumpFolder);
    }
    // Edges: shared by exactly two triangles; open ones are sorted by where
    // they lie (cell borders between volumes, the outer edge, inside a cell).
    std::unordered_map<uint64_t, int> uses;
    const auto key = [&](const glm::vec3& p) {
        const auto q = glm::ivec3(glm::round((p - glm::vec3(low.x, -4096.f, low.y)) * 64.f));
        return (uint64_t(uint32_t(q.x) & 0x3fffff) << 42) | (uint64_t(uint32_t(q.y) & 0x1fffff) << 21) |
            uint64_t(uint32_t(q.z) & 0x1fffff);
    };
    std::unordered_map<uint64_t, glm::vec3> where;
    for (size_t t = 0; t + 2 < corners.size(); t += 3)
        for (int e = 0; e < 3; ++e)
        {
            uint64_t a = key(corners[t + e]), b = key(corners[t + (e + 1) % 3]);
            if (a == b) continue;
            if (b < a) std::swap(a, b);
            const uint64_t edge = a * 0x9E3779B97F4A7C15ull ^ b;
            if (++uses[edge] == 1) where[edge] = (corners[t + e] + corners[t + (e + 1) % 3]) * .5f;
        }
    size_t openInside = 0, openBorder = 0, openOuter = 0, overused = 0, edgePrinted = 0;
    for (const auto& [edge, count] : uses)
    {
        if (count > 2) { ++overused; continue; }
        if (count != 1) continue;
        const glm::vec3 m = where[edge];
        if (m.x < low.x + .05f || m.x > high.x - .05f || m.z < low.y + .05f || m.z > high.y - .05f) { ++openOuter; continue; }
        bool border = false;
        for (const auto& area : areas)
            border = border || std::abs(m.x - area.low.x) < .05f || std::abs(m.x - area.high.x) < .05f ||
                std::abs(m.z - area.low.y) < .05f || std::abs(m.z - area.high.y) < .05f;
        ++(border ? openBorder : openInside);
        if (edgePrinted++ < 20)
            std::printf("[VolumeTerrain check]   open edge (%s) at %.1f, %.1f, %.1f (world %.1f, %.1f) in %s\n",
                border ? "cell border" : "inside", m.x, m.y, m.z, m.x + base.x, m.z + base.z, areaName(m.x, m.z).c_str());
    }
    std::printf("[VolumeTerrain check] %zu volumes, %zu triangles: columns %zu, holes %zu, doubled %zu, other even %zu; "
        "open edges inside %zu, on cell borders %zu, outer %zu; edges in 3+ triangles %zu (%.0f ms)\n",
        volumes.size(), corners.size() / 3, columns, holes, doubled, otherEven, openInside, openBorder, openOuter,
        overused, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());
    std::fflush(stdout);
}
}
