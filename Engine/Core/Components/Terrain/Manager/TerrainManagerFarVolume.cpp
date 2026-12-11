#include "Core/Components/Terrain/TerrainEvents.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Terrain/Objects/TerrainObjectLayer.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Terrain/Objects/TerrainBatchAppearance.h"
#include "Core/Components/Terrain/Volume/TerrainVolume.h"
#include "Core/Components/Terrain/Volume/TerrainVolumeBuild.h"
#include "Core/Components/Terrain/Volume/VolumeTerrain.h"
#include "Core/Rendering/Lod/DetailBudget.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// Distant terrain as volume (todo.md "Terrain: volume-first conversion",
// step 7): a quadtree of square nodes, 1 to 64 cells across, each meshed by
// surface nets from the terrain's density on a 32 x 32 grid (4 m apart for a
// one-cell node, 256 m for the largest). A node splits while the viewer is
// within `farVolumeDetail` of its own size, and nodes over loaded cells split
// down to single cells; a single loaded cell whose volume shows is left out,
// so the far nodes and the loaded volume cells tile the ground exactly.
//
// The density is the field's: seed heights (edited cells' heights, else the
// height archive's full detail, else the 128 m corner grid for nodes that
// coarse) and the volume edits of the cells a node reaches. Nodes join
// their neighbours without skirts: the quadtree is balanced 2:1 on sides and
// corners, and each node is meshed with its neighbours' sizes (FarSeams), so
// every edge between two nodes is meshed once, by the finer, from vertices
// both compute alike (BuildFarVolumeNode). They are coloured with the
// far palette (macro colour grid or height bands, rock on steep faces) and
// carry the 128 m corner grid as their occluder (the CPU occlusion buffer).
//
// The wanted set is chosen from the viewer's position in steps of
// `farVolumeStepMetres` (or when loaded cells or edits change); its nodes are
// built on worker threads, and the whole set swaps in once every node of it
// is ready, so the ground never opens while nodes are built.
namespace Engine::Components
{
namespace
{
constexpr int NodeGrid = 32;      // surface-nets cells across a node
constexpr int TopNodeCells = 64;  // largest node, in terrain cells
constexpr int TopNodeUnits = TopNodeCells * 2;   // in key units (TerrainManager::FarUnitsPerCell, asserted below)
constexpr int MaxFarJobs = 4;
std::atomic<int> g_farJobs{0};

struct FarJobSlot
{
    ~FarJobSlot() { g_farJobs.fetch_sub(1); }
};

bool FarVolumeLog()
{
    static const bool log = std::getenv("ENGINE_FAR_VOLUME_LOG") != nullptr;
    return log;
}
}

// Worker input for one node (copies and shared snapshots only).
struct TerrainManager::FarVolumeJobInput
{
    FarVolumeKey key;
    int cellsX = 32, cellsY = 32;
    float spanX = 128.f, spanZ = 128.f;
    int halfExtent = 0;
    std::shared_ptr<const std::vector<float>> grid;   // corner heights, (2h+2)^2
    std::shared_ptr<const FarCellDetail::Archive> archive;
    std::shared_ptr<const std::map<Cell, std::vector<float>>> patches;
    std::shared_ptr<const FarTerrainPalette> palette;
    std::vector<TerrainVolumeEdit> edits;             // node space
    std::vector<TerrainVolumeEdit> parentEdits;       // the parent's space (a coarser neighbour's samples)
    // How the node joins its neighbours, and the per-vertex morph distances
    // (todo.md "Unified terrain LOD", Phase 3): the distance at which a
    // node's parent would split into it and its siblings; at and past it
    // the vertices lie on the parent's surface. 0: no morph (a top node, or
    // the parent's error not known yet).
    FarSeams seams;
    // A near leaf: painted as its cell's chunks are.
    bool nearShaded = false;
    std::shared_ptr<const VolumeTerrain::Paint> paint;
    VolumeTerrain::RockSlice rock;
    int steepLayer = 4;
    float steepStart = .25f, steepEnd = .45f;
    glm::vec3 cellOffset{0.f};   // the node's origin in its cell's space
    // Near leaves: cuts to stitch (SetNearStitchCuts), in the node's space.
    std::vector<TerrainStampCut> stitch;
};

std::shared_ptr<TerrainManager::FarVolumeMesh> TerrainManager::BuildFarVolumeNode(
    const FarVolumeJobInput& in)
{
    auto result = std::make_shared<FarVolumeMesh>();
    const auto start = std::chrono::steady_clock::now();
    const int side = in.halfExtent * 2 + 2;
    if (!in.grid || in.grid->size() != static_cast<size_t>(side) * side) return result;
    static_assert(TopNodeUnits == TopNodeCells * FarUnitsPerCell, "TopNodeUnits follows FarUnitsPerCell");
    // Keys in units (FarUnitsPerCell a cell); spanX/Z stay a cell's metres.
    const float unitSpanX = in.spanX / FarUnitsPerCell, unitSpanZ = in.spanZ / FarUnitsPerCell;
    const float nodeMetres = in.key.size * unitSpanX;
    const float spacing = nodeMetres / NodeGrid;
    const double originX = static_cast<double>(in.key.x) * unitSpanX;
    const double originZ = static_cast<double>(in.key.z) * unitSpanZ;

    // Corner grid (cells' corners, 128 m), bilinear between them.
    const auto corner = [&](int x, int y) {
        x = std::clamp(x + in.halfExtent, 0, side - 1);
        y = std::clamp(y + in.halfExtent, 0, side - 1);
        return (*in.grid)[static_cast<size_t>(y) * side + x];
    };
    // A node's volume: its footprint and its eight neighbours' as one input
    // (the volume reads past the node's edges, its margin), at the node's
    // spacing. Every node builds its own so, and any two of one size agree
    // sample for sample where their lattices meet (the same heights, normals
    // and quantization); the parent's, built the same way, is what a node
    // twice this one's size beside it samples (its seams, below).
    const auto buildVolume = [&](const FarVolumeKey& key, const std::vector<TerrainVolumeEdit>& edits) {
        const float keySpacing = key.size * unitSpanX / NodeGrid;
        const double keyX = static_cast<double>(key.x) * unitSpanX, keyZ = static_cast<double>(key.z) * unitSpanZ;
        const auto height = FarHeights(in, keySpacing);
        TerrainVolumeInput input;
        input.cellsX = input.cellsY = NodeGrid;
        input.cellWidth = input.cellDepth = keySpacing;
        const auto fill = [&](int dx, int dz, std::vector<float>& heights) {
            heights.resize(static_cast<size_t>(NodeGrid + 1) * (NodeGrid + 1));
            for (int row = 0; row <= NodeGrid; ++row)
                for (int col = 0; col <= NodeGrid; ++col)
                    heights[static_cast<size_t>(row) * (NodeGrid + 1) + col] = height(
                        keyX + (dx * NodeGrid + col) * static_cast<double>(keySpacing),
                        keyZ + (dz * NodeGrid + row) * static_cast<double>(keySpacing));
        };
        fill(0, 0, input.heights);
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx)
                if (dx || dz) fill(dx, dz, input.neighbourHeights[static_cast<size_t>((dz + 1) * 3 + dx + 1)]);
        input.edits = edits;
        return BuildTerrainVolume(input, keySpacing, std::max(8.f, 2.f * keySpacing));
    };
    const auto volume = buildVolume(in.key, in.edits);
    if (!volume) return result;
    std::vector<Mesh::Vertex> surface;
    std::vector<uint32_t> indices;
    // Watertight (no skirts): the node is meshed with its neighbours' sizes
    // (FarSeams, chosen with 2:1 balance on sides and corners), so every
    // edge between two nodes is meshed once, by the finer of them (ties: the
    // one with the higher coordinates), joining its vertices to the
    // neighbour's, which it computes as the neighbour does: a node of its
    // size from the same samples (its margin), a coarser one from the
    // parent's volume, built the coarser node's way.
    SurfaceNetsSeams seams;
    seams.strides.fill(0);
    seams.strides[13] = 1;
    seams.alignment = volume->interiorFirst;
    const auto blockIndex = [](int dx, int dz) { return size_t(9 + (dz + 1) * 3 + dx + 1); };
    // ENGINE_FAR_SEAMS=0: every node on its own, open on all sides (A/B, the
    // crack check's control; ENGINE_FAR_SKIRT=<scale> hangs skirts there).
    static const bool joinNeighbours = [] {
        const char* value = std::getenv("ENGINE_FAR_SEAMS");
        return !(value && value[0] == '0'); }();
    bool coarser = false;
    for (int dz = -1; dz <= 1 && joinNeighbours; ++dz)
        for (int dx = -1; dx <= 1; ++dx)
        {
            if (!dx && !dz) continue;
            const uint8_t relation = in.seams.relation[size_t((dz + 1) * 3 + dx + 1)];
            int& entry = seams.strides[blockIndex(dx, dz)];
            if (relation == FarSeams::Finer) { entry = 1; seams.finer[blockIndex(dx, dz)] = true; }
            else if (relation == FarSeams::Equal) entry = 1;
            else if (relation == FarSeams::Coarser) { entry = 2; coarser = true; }
        }
    std::shared_ptr<TerrainVolume> parentVolume;
    if (coarser && in.key.size < TopNodeUnits)
    {
        const int parentSize = in.key.size * 2;
        const auto floorTo = [](int value, int step) {
            return value >= 0 ? value / step * step : -((-value + step - 1) / step) * step;
        };
        FarVolumeKey parent;
        parent.x = floorTo(in.key.x, parentSize);
        parent.z = floorTo(in.key.z, parentSize);
        parent.size = parentSize;
        parentVolume = buildVolume(parent, in.parentEdits);
        if (parentVolume)
        {
            seams.coarser = parentVolume.get();
            seams.coarserStride = 2;
            seams.coarserShift = glm::vec3(static_cast<float>((parent.x - in.key.x) * double(unitSpanX)), 0.f,
                static_cast<float>((parent.z - in.key.z) * double(unitSpanZ)));
            const glm::vec3 zero = (parentVolume->origin + seams.coarserShift - volume->origin) / volume->spacing;
            seams.coarserZero = glm::ivec3(glm::round(zero));
        }
    }
    // Skirts only for A/B runs (ENGINE_FAR_SKIRT=<scale>; they hang under
    // faces toward a missing node, which only the map's edge has).
    static const float skirtScale = [] {
        const char* value = std::getenv("ENGINE_FAR_SKIRT");
        return value && value[0] ? std::max(0.f, static_cast<float>(std::atof(value))) : 0.f; }();
    seams.skirt = (8.f * spacing + 4.f) * skirtScale;
    seams.skirtVertical = true;
    std::vector<SurfaceNetsSeams::VertexCell> vertexCells;
    seams.vertexCells = &vertexCells;
    // The map (cells -h..h) ends at its outer edge: a node over it meshes only
    // its part inside (the choice splits nodes until the edge falls on their
    // grid lines, fitsMap), open there.
    glm::ivec3 meshFirst = volume->interiorFirst, meshCells = volume->InteriorCells();
    if (in.halfExtent > 0)
    {
        const int low = -in.halfExtent * FarUnitsPerCell, high = (in.halfExtent + 1) * FarUnitsPerCell;
        seams.outerEdge = {in.key.x <= low, in.key.x + in.key.size >= high,
                           in.key.z <= low, in.key.z + in.key.size >= high};
        // Grid cells of the node inside [low, high) along one axis.
        const auto inside = [&](int start, int& from, int& to) {
            from = std::clamp((low - start) * NodeGrid / in.key.size, 0, NodeGrid);
            to = std::clamp((high - start) * NodeGrid / in.key.size, 0, NodeGrid);
        };
        int fromX, toX, fromZ, toZ;
        inside(in.key.x, fromX, toX);
        inside(in.key.z, fromZ, toZ);
        meshFirst.x += fromX; meshFirst.z += fromZ;
        meshCells.x = toX - fromX; meshCells.z = toZ - fromZ;
    }
    MeshSurfaceNets(*volume, meshFirst, meshCells, 1, seams, surface, indices);

    // Morph targets: each vertex's height on its node's parent's surface
    // less its node's own surface, both at its x/z (each surface bilinear on
    // its level's lattice, from the world origin), not less the vertex's
    // height. A vertex is morphed as the node whose cell made it: a function
    // of that node's level and the vertex alone, so a neighbour that copies
    // it (meshing the edges between them) moves it alike. The node's own
    // cells touching a finer neighbour, and a coarser neighbour's cells
    // (those the finer node copies), stay put; an equal neighbour's cells
    // take that node's morph distance. morph empty: none.
    std::vector<float> morph, morphRange;
    {
        const auto relationOf = [&](int block) {
            if (block == 13) return uint8_t(FarSeams::Equal);
            const int dx = block % 3 - 1, dz = (block / 3) % 3 - 1;
            return in.seams.relation[size_t((dz + 1) * 3 + dx + 1)];
        };
        const auto rangeOf = [&](int block) {
            if (block == 13) return in.seams.morph[4];
            const int dx = block % 3 - 1, dz = (block / 3) % 3 - 1;
            return in.seams.morph[size_t((dz + 1) * 3 + dx + 1)];
        };
        // Whether a cell (low sample, size) touches a finer neighbour's
        // footprint, edges and corners included.
        const auto touchesFiner = [&](const SurfaceNetsSeams::VertexCell& cell) {
            for (int dz = -1; dz <= 1; ++dz)
                for (int dx = -1; dx <= 1; ++dx)
                {
                    if ((!dx && !dz) || in.seams.relation[size_t((dz + 1) * 3 + dx + 1)] != FarSeams::Finer) continue;
                    const int x0 = volume->interiorFirst.x + dx * NodeGrid, z0 = volume->interiorFirst.z + dz * NodeGrid;
                    if (cell.low.x <= x0 + NodeGrid && cell.low.x + cell.size >= x0 &&
                        cell.low.z <= z0 + NodeGrid && cell.low.z + cell.size >= z0) return true;
                }
            return false;
        };
        bool any = false;
        morphRange.assign(surface.size(), 0.f);
        for (size_t v = 0; v < surface.size() && v < vertexCells.size(); ++v)
        {
            const auto& cell = vertexCells[v];
            if (relationOf(cell.block) != FarSeams::Equal || touchesFiner(cell)) continue;
            morphRange[v] = rangeOf(cell.block);
            any = any || morphRange[v] > 0.f;
        }
        if (any)
        {
            // The level's surface at world x, z: bilinear between its lattice
            // points (`step` apart from the origin), heights as that level
            // reads them.
            const auto ownHeight = FarHeights(in, spacing);
            const auto parentHeight = FarHeights(in, 2.f * spacing);
            const auto surfaceAt = [](const std::function<float(double, double)>& height, double step, double x, double z) {
                const double gx = std::floor(x / step), gz = std::floor(z / step);
                const float tx = static_cast<float>(x / step - gx), tz = static_cast<float>(z / step - gz);
                const double x0 = gx * step, z0 = gz * step;
                const float a = height(x0, z0), b = height(x0 + step, z0);
                const float c = height(x0, z0 + step), d = height(x0 + step, z0 + step);
                return (a + (b - a) * tx) * (1.f - tz) + (c + (d - c) * tx) * tz;
            };
            morph.assign(surface.size(), 0.f);
            for (size_t v = 0; v < surface.size(); ++v)
            {
                if (morphRange[v] <= 0.f) continue;
                const double x = originX + surface[v].pos[0], z = originZ + surface[v].pos[2];
                morph[v] = surfaceAt(parentHeight, 2.0 * spacing, x, z) - surfaceAt(ownHeight, spacing, x, z);
            }
        }
    }

    // Stitched cuts (curbs: SetNearStitchCuts): the leaf's ground is cut
    // along each footprint and ramps to its border; filled borders close it
    // where the stamp's own mesh is not drawn. Cut and new vertices keep
    // still (no morph), as the chunks' stitched vertices do.
    // ENGINE_NEAR_STITCH=0: leaves not cut; =nofill: cut, borders left open (A/B).
    static const int stitchMode = [] {
        const char* value = std::getenv("ENGINE_NEAR_STITCH");
        if (!value || !value[0]) return 2;
        return value[0] == '0' ? 0 : (value[0] == 'n' ? 1 : 2); }();
    if (!in.stitch.empty() && !indices.empty() && stitchMode > 0)
    {
        std::vector<uint32_t> touched;
        StitchTerrainStamps(surface, indices, in.stitch, &touched);
        // Each leaf fills its own square of a cut (neighbours share long ones).
        const glm::vec2 clipLow(0.f), clipHigh(nodeMetres);
        // Cuts filled in the collision chunks only (building pads) stay open here.
        const bool collisionOnly = std::any_of(in.stitch.begin(), in.stitch.end(),
            [](const TerrainStampCut& cut) { return cut.fill && cut.fillCollisionOnly; });
        std::vector<TerrainStampCut> drawnFills;
        if (collisionOnly)
            for (const auto& cut : in.stitch)
                if (cut.fill && !cut.fillCollisionOnly) drawnFills.push_back(cut);
        if (stitchMode > 1)
            FillTerrainStampInteriors(surface, indices, collisionOnly ? drawnFills : in.stitch, &touched, &clipLow, &clipHigh);
        if (!morph.empty()) morph.resize(surface.size(), 0.f);
        morphRange.resize(surface.size(), 0.f);
        for (const uint32_t v : touched)
            if (v < morphRange.size()) morphRange[v] = 0.f;
    }

    // A near leaf: the cell chunks' vertex format and paint (in the cell's
    // space for the paint, then back to the node's), its morph in the
    // chunks' geomorph channels (Object.hlsl VSMain: uvChannels3.z the
    // height to move, .w the switch distance, complete at 0.88 of it, signed
    // by the facing; uvChannels0.xy the target normal's x, z: its own).
    if (in.nearShaded)
    {
        for (auto& vertex : surface) { vertex.pos[0] += in.cellOffset.x; vertex.pos[2] += in.cellOffset.z; }
        if (in.paint)
            VolumeTerrain::PaintVertices(surface, *in.paint, in.steepLayer, in.steepStart, in.steepEnd, in.rock);
        for (size_t v = 0; v < surface.size(); ++v)
        {
            auto& vertex = surface[v];
            vertex.pos[0] -= in.cellOffset.x; vertex.pos[2] -= in.cellOffset.z;
            if (!morph.empty() && morphRange[v] > 0.f)
            {
                vertex.uvChannels[3][2] = morph[v];
                vertex.uvChannels[3][3] = (vertex.normal[1] < 0.f ? -1.f : 1.f) * morphRange[v] / .88f;
                vertex.uvChannels[0][0] = vertex.normal[0];
                vertex.uvChannels[0][1] = vertex.normal[2];
            }
        }
        if (!indices.empty())
            if (const auto bounds = Mesh::PrepareIndexedGeometry(surface, indices))
            {
                auto mesh = std::make_unique<Mesh>();
                if (mesh->SetPreparedIndexedGeometry(std::move(surface), std::move(indices), *bounds))
                    result->nearMesh = std::move(mesh);
            }
        result->buildMilliseconds = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count();
        return result;
    }

    // Occluder first: the node's 128 m corner grid (two triangles a cell; a
    // node smaller than a cell: one quad, the grid interpolated).
    auto& mesh = result->geometry;
    const int cells = std::max(1, in.key.size / FarUnitsPerCell);
    const double cellX0 = static_cast<double>(in.key.x) / FarUnitsPerCell;
    const double cellZ0 = static_cast<double>(in.key.z) / FarUnitsPerCell;
    const double cellsAcross = static_cast<double>(in.key.size) / FarUnitsPerCell;
    mesh.vertices.reserve(static_cast<size_t>(cells + 1) * (cells + 1) + surface.size());
    const auto macroUv = [&](double cellX, double cellZ, float* uv) {
        uv[0] = static_cast<float>((cellX + in.halfExtent) / (side - 1));
        uv[1] = static_cast<float>((cellZ + in.halfExtent) / (side - 1));
    };
    const auto cornerAt = [&](double cx, double cz) {
        const int x0 = static_cast<int>(std::floor(cx)), z0 = static_cast<int>(std::floor(cz));
        const float tx = static_cast<float>(cx - x0), tz = static_cast<float>(cz - z0);
        const float a = corner(x0, z0), b = corner(x0 + 1, z0), c = corner(x0, z0 + 1), d = corner(x0 + 1, z0 + 1);
        return (a + (b - a) * tx) * (1.f - tz) + (c + (d - c) * tx) * tz;
    };
    for (int row = 0; row <= cells; ++row)
        for (int col = 0; col <= cells; ++col)
        {
            const double cx = cellX0 + cellsAcross * col / cells, cz = cellZ0 + cellsAcross * row / cells;
            Mesh::TerrainVertex vertex{};
            vertex.pos[0] = static_cast<float>(nodeMetres * col / cells);
            vertex.pos[1] = cornerAt(cx, cz);
            vertex.pos[2] = static_cast<float>(nodeMetres * row / cells);
            vertex.normal[1] = 1.f;
            macroUv(cx, cz, vertex.uv);
            mesh.vertices.push_back(vertex);
        }
    for (int row = 0; row < cells; ++row)
        for (int col = 0; col < cells; ++col)
        {
            const uint32_t a = static_cast<uint32_t>(row * (cells + 1) + col);
            const uint32_t b = a + static_cast<uint32_t>(cells + 1);
            result->occluderIndices.insert(result->occluderIndices.end(), {a, b, a + 1, a + 1, b, b + 1});
        }
    result->occluderVertexCount = mesh.vertices.size();
    const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
    const auto& palette = *in.palette;
    for (size_t v = 0; v < surface.size(); ++v)
    {
        const auto& source = surface[v];
        Mesh::TerrainVertex vertex{};
        std::copy_n(source.pos, 3, vertex.pos);
        std::copy_n(source.normal, 3, vertex.normal);
        const double cellX = cellX0 + source.pos[0] / static_cast<double>(in.spanX);
        const double cellZ = cellZ0 + source.pos[2] / static_cast<double>(in.spanZ);
        macroUv(cellX, cellZ, vertex.uv);
        glm::vec3 color;
        if (!palette.SampleGridColor(static_cast<float>(cellX), static_cast<float>(cellZ), color))
        {
            float weights[6];
            TerrainHeightArchive::BlendHeightBands(source.pos[1], palette.heightBoundaries,
                palette.heightBlendHalfWidth, weights);
            color = glm::vec3(0.f);
            for (int layer = 0; layer < 6; ++layer) color += palette.farColors[layer] * weights[layer];
        }
        vertex.color[0] = color.r; vertex.color[1] = color.g; vertex.color[2] = color.b;
        vertex.color[3] = 1.f;
        palette.ApplySteep(vertex.color, vertex.normal[1]);
        // Morph in the uv as (metres to move, -switch distance): the near
        // leaves' encoding (morph distance / 0.88, complete at 0.88 of it),
        // so a vertex both kinds share moves alike. Distant tiles draw
        // nothing with their uv (the macro maps are sampled by world
        // position); one that does not morph keeps its macro uv (>= 0).
        // Object.hlsl VSTerrainMain.
        if (!morph.empty() && morphRange[v] > 0.f)
        {
            vertex.uv[0] = morph[v];
            vertex.uv[1] = -(morphRange[v] / .88f);
        }
        mesh.vertices.push_back(vertex);
    }
    mesh.indices.reserve(indices.size());
    for (const uint32_t index : indices) mesh.indices.push_back(base + index);
    result->buildMilliseconds = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - start).count();
    return result;
}


std::function<float(double, double)> TerrainManager::FarHeights(const FarVolumeJobInput& input, float spacing)
{
    struct State
    {
        FarVolumeJobInput in;
        int side = 0;
        bool fine = false;
        std::map<Cell, std::vector<float>> decoded;   // full-detail cells, decoded once
    };
    auto state = std::make_shared<State>();
    state->in.key = input.key;
    state->in.cellsX = input.cellsX; state->in.cellsY = input.cellsY;
    state->in.spanX = input.spanX; state->in.spanZ = input.spanZ;
    state->in.halfExtent = input.halfExtent;
    state->in.grid = input.grid; state->in.archive = input.archive; state->in.patches = input.patches;
    state->side = input.halfExtent * 2 + 2;
    state->fine = spacing < input.spanX;
    return [state](double x, double z) -> float {
        const auto& in = state->in;
        const int side = state->side;
        const bool fine = state->fine;
        auto& decoded = state->decoded;
        const auto corner = [&](int cx, int cz) {
            cx = std::clamp(cx + in.halfExtent, 0, side - 1);
            cz = std::clamp(cz + in.halfExtent, 0, side - 1);
            return (*in.grid)[static_cast<size_t>(cz) * side + cx];
        };
    const auto gridHeight = [&](double x, double z) {
        const double gx = x / in.spanX, gz = z / in.spanZ;
        const int x0 = static_cast<int>(std::floor(gx)), z0 = static_cast<int>(std::floor(gz));
        const float tx = static_cast<float>(gx - x0), tz = static_cast<float>(gz - z0);
        const float a = corner(x0, z0), b = corner(x0 + 1, z0);
        const float c = corner(x0, z0 + 1), d = corner(x0 + 1, z0 + 1);
        return (a + (b - a) * tx) * (1.f - tz) + (c + (d - c) * tx) * tz;
    };
    const auto cellHeights = [&](Cell cell) -> const std::vector<float>* {
        if (in.patches)
            if (const auto found = in.patches->find(cell); found != in.patches->end())
                return &found->second;
        if (!fine || !in.archive) return nullptr;
        auto [it, inserted] = decoded.try_emplace(cell);
        if (inserted && !in.archive->ReadCell(cell.first, cell.second, it->second)) it->second.clear();
        return it->second.empty() ? nullptr : &it->second;
    };
    const float sampleX = in.spanX / in.cellsX, sampleZ = in.spanZ / in.cellsY;
        const auto sample = [&](double x, double z) {
        const Cell cell{static_cast<int>(std::floor(x / in.spanX)), static_cast<int>(std::floor(z / in.spanZ))};
        if (const auto* heights = cellHeights(cell))
        {
            const double lx = x - cell.first * static_cast<double>(in.spanX);
            const double lz = z - cell.second * static_cast<double>(in.spanZ);
            const float fx = std::clamp(static_cast<float>(lx / sampleX), 0.f, float(in.cellsX));
            const float fz = std::clamp(static_cast<float>(lz / sampleZ), 0.f, float(in.cellsY));
            const int c0 = std::min(static_cast<int>(fx), in.cellsX - 1);
            const int r0 = std::min(static_cast<int>(fz), in.cellsY - 1);
            const float tx = fx - c0, tz = fz - r0;
            const auto at = [&](int c, int r) { return (*heights)[static_cast<size_t>(r) * (in.cellsX + 1) + c]; };
            return (at(c0, r0) + (at(c0 + 1, r0) - at(c0, r0)) * tx) * (1.f - tz) +
                (at(c0, r0 + 1) + (at(c0 + 1, r0 + 1) - at(c0, r0 + 1)) * tx) * tz;
        }
        return gridHeight(x, z);
    };
        return sample(x, z);
    };
}

float TerrainManager::MeasureFarNodeError(const FarVolumeJobInput& in)
{
    const int side = in.halfExtent * 2 + 2;
    if (!in.grid || in.grid->size() != static_cast<size_t>(side) * side) return 0.f;
    const float unitSpanX = in.spanX / FarUnitsPerCell, unitSpanZ = in.spanZ / FarUnitsPerCell;
    const float spacing = in.key.size * unitSpanX / NodeGrid;
    const double originX = static_cast<double>(in.key.x) * unitSpanX;
    const double originZ = static_cast<double>(in.key.z) * unitSpanZ;
    const auto own = FarHeights(in, spacing);
    const auto children = FarHeights(in, spacing * .5f);
    std::vector<float> grid(static_cast<size_t>(NodeGrid + 1) * (NodeGrid + 1));
    for (int row = 0; row <= NodeGrid; ++row)
        for (int col = 0; col <= NodeGrid; ++col)
            grid[static_cast<size_t>(row) * (NodeGrid + 1) + col] =
                own(originX + col * double(spacing), originZ + row * double(spacing));
    float worst = 0.f;
    for (int row = 0; row <= 2 * NodeGrid; ++row)
        for (int col = 0; col <= 2 * NodeGrid; ++col)
        {
            const int c0 = std::min(col / 2, NodeGrid - 1), r0 = std::min(row / 2, NodeGrid - 1);
            const float tx = (col - 2 * c0) * .5f, tz = (row - 2 * r0) * .5f;
            const auto at = [&](int c, int r) { return grid[static_cast<size_t>(r) * (NodeGrid + 1) + c]; };
            const float coarse = (at(c0, r0) + (at(c0 + 1, r0) - at(c0, r0)) * tx) * (1.f - tz) +
                (at(c0, r0 + 1) + (at(c0 + 1, r0 + 1) - at(c0, r0 + 1)) * tx) * tz;
            const float fine = children(originX + col * double(spacing) * .5, originZ + row * double(spacing) * .5);
            worst = std::max(worst, std::abs(fine - coarse));
        }
    return worst;
}

// TerrainManager::volumeScreenError, or ENGINE_TERRAIN_SCREEN_ERROR over it (A/B).
static float TerrainScreenErrorPixels(float property)
{
    static const float forced = [] {
        for (const char* name : {"ENGINE_FAR_SCREEN_ERROR", "ENGINE_TERRAIN_SCREEN_ERROR"})
            if (const char* value = std::getenv(name); value && value[0]) return static_cast<float>(std::atof(value));
        return -1.f; }();
    return forced >= 0.f ? forced : property;
}

void TerrainManager::DropNearLeaves(Cell cell)
{
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    bool wanted = false;
    for (auto it = m_farNodes.begin(); it != m_farNodes.end(); )
    {
        const FarVolumeKey key = it->first;
        if (!key.nearShaded || !key.OverlapsCell(cell.first, cell.second)) { ++it; continue; }
        if (it->second.job.valid()) it->second.job.wait();
        if (it->second.object && scene) scene->RemoveObject(it->second.object);
        wanted = wanted || std::binary_search(m_farWanted.begin(), m_farWanted.end(), key);
        m_farShown.erase(std::remove(m_farShown.begin(), m_farShown.end(), key), m_farShown.end());
        m_farBuildOrder.erase(std::remove(m_farBuildOrder.begin(), m_farBuildOrder.end(), key), m_farBuildOrder.end());
        it = m_farNodes.erase(it);
    }
    if (wanted) m_farWanted = m_farShown;   // chosen again without the cell
    ++m_farSelectionGeneration;   // a choice in flight may hold its leaves
    m_nearPaint.erase(cell);
    m_farDirty = true;
}

// Distant nodes: geometry prepared by the build job and own static buffers on
// every backend; ENGINE_FAR_PREPARED_INSTALL=0 restores the main-thread
// preparation and the content-cached buffers where workers cannot make them (A/B).
static bool FarPreparedInstall()
{
    static const bool enabled = [] {
        const char* value = std::getenv("ENGINE_FAR_PREPARED_INSTALL");
        return !(value && value[0] == '0'); }();
    return enabled;
}

// SceneSettings::terrainSeamlessSwaps; ENGINE_TERRAIN_SEAMLESS_SWAPS=0/1 overrides.
static bool TerrainSeamlessSwaps(const Engine::Scene::Scene& scene)
{
    static const char* overrideValue = std::getenv("ENGINE_TERRAIN_SEAMLESS_SWAPS");
    if (overrideValue && overrideValue[0]) return overrideValue[0] != '0';
    return scene.settings.terrainSeamlessSwaps;
}

TerrainManager::FarSelection TerrainManager::SelectFarNodes(const FarSelectionInput& in)
{
    FarSelection result;
    const glm::dvec3& eye = in.eye;
    const std::set<Cell>& shownCells = in.shownCells;
    const std::vector<FarVolumeKey>& shownBare = in.shownBare;
    static const std::map<FarVolumeKey, float> noErrors;
    const auto& errors = in.errors ? *in.errors : noErrors;
    const int halfExtent = in.halfExtentCells;
    const float spanX = in.spanX, spanZ = in.spanZ, detail = in.detail, threshold = in.threshold;
    const double pixelsPerRadian = in.pixelsPerRadian;
    const auto floorTo = [](int value, int step) {
        return value >= 0 ? value / step * step : -((-value + step - 1) / step) * step;
    };
    std::vector<FarVolumeKey> wanted;
    std::vector<FarVolumeKey> measure;   // nodes whose error is not known yet
    // Units (FarUnitsPerCell a cell).
    const int first = (-halfExtent - 1) * FarUnitsPerCell, last = (halfExtent + 1) * FarUnitsPerCell;
    const double unitSpanX = spanX / FarUnitsPerCell, unitSpanZ = spanZ / FarUnitsPerCell;
    // The map itself (cells -h..h): nothing is drawn past it, and a node
    // over its edge must have the edge on its grid lines, two or more of
    // them inside (BuildFarVolumeNode meshes that part), or it splits.
    const int mapLow = halfExtent > 0 ? -halfExtent * FarUnitsPerCell : first;
    const int mapHigh = last;
    const auto outsideMap = [&](const FarVolumeKey& key) {
        return key.x + key.size <= mapLow || key.x >= mapHigh || key.z + key.size <= mapLow || key.z >= mapHigh;
    };
    const auto fitsMap = [&](const FarVolumeKey& key) {
        const auto fits = [&](int start) {
            const int from = mapLow - start, to = mapHigh - start;   // the map, from the node's start
            for (const int offset : {from, to})
                if (offset > 0 && offset < key.size && offset * NodeGrid % key.size != 0) return false;
            const int inside = (std::min(to, key.size) - std::max(from, 0)) * NodeGrid / key.size;
            return inside >= 2;
        };
        return fits(key.x) && fits(key.z);
    };
    // Visits a node: splits it near the viewer or over loaded cells.
    const std::function<void(FarVolumeKey)> visit = [&](FarVolumeKey key) {
        if (outsideMap(key)) return;
        const double x0 = key.x * unitSpanX, x1 = (key.x + key.size) * unitSpanX;
        const double z0 = key.z * unitSpanZ, z1 = (key.z + key.size) * unitSpanZ;
        const double dx = std::max({x0 - eye.x, 0.0, eye.x - x1});
        const double dz = std::max({z0 - eye.z, 0.0, eye.z - z1});
        const double distance = std::sqrt(dx * dx + dz * dz);
        bool overLoaded = false, insideLoaded = false;
        for (const Cell cell : shownCells)
            if (key.OverlapsCell(cell.first, cell.second))
            {
                overLoaded = true;
                if (key.InsideCell(cell.first, cell.second)) { insideLoaded = true; break; }
            }
        // Inside a loaded cell the node is a near leaf, split by the same
        // error; one over a cell's edge splits to cell size.
        FarVolumeKey chosen = key;
        chosen.nearShaded = insideLoaded;
        // Hysteresis: a node shown whole splits only 13 % inside its
        // split distance, one split (or new) merges only 15 % beyond it,
        // so a camera near the boundary does not swap the set back and
        // forth (each swap a cross-fade; user, 2026-11-27).
        const bool shownWhole = std::binary_search(shownBare.begin(), shownBare.end(), chosen);
        const double splitAt = detail * key.size * unitSpanX * (shownWhole ? 0.87 : 1.15);
        bool split = distance < splitAt;
        // Shape-driven (volumeScreenError): split while the node's error
        // (against its children) projects past the threshold; the same
        // hysteresis (a whole node splits 15 % past it, a split one
        // merges 13 % inside it). Until measured, the distance rule.
        if (threshold > 0.f && key.size > 1 && (!overLoaded || insideLoaded))
        {
            if (const auto found = errors.find(key.Shape()); found != errors.end())
                split = double(found->second) * pixelsPerRadian / std::max(distance, 1.0) >
                    threshold * (shownWhole ? 1.15 : 0.87);
            else measure.push_back(key.Shape());
        }
        if (key.size > 1 && ((overLoaded && !insideLoaded) || split || !fitsMap(key)))
        {
            const int half = key.size / 2;
            for (int cz = 0; cz < 2; ++cz)
                for (int cx = 0; cx < 2; ++cx)
                    visit({key.x + cx * half, key.z + cz * half, half});
            return;
        }
        wanted.push_back(chosen);
    };
    for (int z = floorTo(first, TopNodeUnits); z < last; z += TopNodeUnits)
        for (int x = floorTo(first, TopNodeUnits); x < last; x += TopNodeUnits)
            visit({x, z, TopNodeUnits});
    // 2:1 balance (todo.md "Unified terrain LOD", Phase 3): no tile more
    // than twice the size of a tile along its edges or at its corners, so
    // neighbours differ by at most one level (the seams and morphs assume
    // it). Split until stable. ENGINE_FAR_BALANCE=0 skips it (A/B; the
    // seams then leave cracks where neighbours differ more).
    static const bool balanceTiles = [] {
        const char* value = std::getenv("ENGINE_FAR_BALANCE");
        return !(value && value[0] == '0'); }();
    if (balanceTiles)
    {
        const int width = last - first;
        std::vector<int> sizeAt;
        for (bool changed = true; changed;)
        {
            changed = false;
            sizeAt.assign(static_cast<size_t>(width) * width, 0);
            const auto slot = [&](int cx, int cz) -> int* {
                if (cx < first || cx >= last || cz < first || cz >= last) return nullptr;
                return &sizeAt[static_cast<size_t>(cz - first) * width + (cx - first)];
            };
            for (const FarVolumeKey& key : wanted)
                for (int cz = key.z; cz < key.z + key.size; ++cz)
                    for (int cx = key.x; cx < key.x + key.size; ++cx)
                        if (int* s = slot(cx, cz)) *s = key.size;
            std::vector<FarVolumeKey> next;
            next.reserve(wanted.size());
            for (const FarVolumeKey& key : wanted)
            {
                bool split = false;
                if (key.size > 1)
                    for (int i = 0; i < key.size && !split; ++i)
                        for (const auto [cx, cz] : {std::pair{key.x - 1, key.z + i}, std::pair{key.x + key.size, key.z + i},
                                 std::pair{key.x + i, key.z - 1}, std::pair{key.x + i, key.z + key.size},
                                 std::pair{key.x - 1, key.z - 1}, std::pair{key.x + key.size, key.z - 1},
                                 std::pair{key.x - 1, key.z + key.size}, std::pair{key.x + key.size, key.z + key.size}})
                            if (const int* s = slot(cx, cz); s && *s > 0 && *s * 2 < key.size) { split = true; break; }
                if (!split) { next.push_back(key); continue; }
                changed = true;
                const int half = key.size / 2;
                for (int cz = 0; cz < 2; ++cz)
                    for (int cx = 0; cx < 2; ++cx)
                    {
                        FarVolumeKey child{key.x + cx * half, key.z + cz * half, half};
                        if (outsideMap(child)) continue;
                        bool insideLoaded = false;
                        for (const Cell cell : shownCells)
                            if (child.InsideCell(cell.first, cell.second)) { insideLoaded = true; break; }
                        child.nearShaded = insideLoaded;
                        next.push_back(child);
                    }
            }
            wanted = std::move(next);
        }
    }
    // How each node joins its neighbours (FarSeams), in its key: a node
    // whose neighbours change is built again (both sets stay watertight).
    {
        const int width = last - first;
        std::vector<int> owner(static_cast<size_t>(width) * width, -1);
        const auto at = [&](int ux, int uz) -> int {
            if (ux < first || ux >= last || uz < first || uz >= last) return -1;
            return owner[static_cast<size_t>(uz - first) * width + (ux - first)];
        };
        for (size_t n = 0; n < wanted.size(); ++n)
            for (int uz = wanted[n].z; uz < wanted[n].z + wanted[n].size; ++uz)
                for (int ux = wanted[n].x; ux < wanted[n].x + wanted[n].size; ++ux)
                    if (ux >= first && ux < last && uz >= first && uz < last)
                        owner[static_cast<size_t>(uz - first) * width + (ux - first)] = static_cast<int>(n);
        // Morph distance: where the parent (shown whole) would split, by
        // its error (shape-driven) or by the distance rule; rounded to a
        // metre so a tiny change of view does not build nodes again.
        // ENGINE_FAR_MORPH=0: no per-vertex morph (A/B).
        static const bool farMorph = [] {
            const char* value = std::getenv("ENGINE_FAR_MORPH");
            return !(value && value[0] == '0'); }();
        const auto morphOf = [&](const FarVolumeKey& key) -> float {
            if (!farMorph || key.size >= TopNodeUnits || (key.nearShaded && key.size >= FarUnitsPerCell)) return 0.f;
            const int parentSize = key.size * 2;
            FarVolumeKey parent;
            parent.x = floorTo(key.x, parentSize);
            parent.z = floorTo(key.z, parentSize);
            parent.size = parentSize;
            double distance = 0.0;
            if (threshold > 0.f)
            {
                if (const auto found = errors.find(parent); found != errors.end())
                    distance = double(found->second) * pixelsPerRadian / (threshold * 1.15);
            }
            else distance = double(detail) * parentSize * spanX / FarUnitsPerCell * 0.87;
            return static_cast<float>(std::round(distance));
        };
        std::vector<float> morphs(wanted.size());
        for (size_t n = 0; n < wanted.size(); ++n) morphs[n] = morphOf(wanted[n]);
        for (size_t n = 0; n < wanted.size(); ++n)
        {
            FarVolumeKey& key = wanted[n];
            FarSeams seams;
            seams.relation[4] = FarSeams::Equal;
            seams.morph[4] = morphs[n];
            for (int dz = -1; dz <= 1; ++dz)
                for (int dx = -1; dx <= 1; ++dx)
                {
                    if (!dx && !dz) continue;
                    const size_t index = size_t((dz + 1) * 3 + dx + 1);
                    const int other = at(dx < 0 ? key.x - 1 : dx > 0 ? key.x + key.size : key.x,
                                         dz < 0 ? key.z - 1 : dz > 0 ? key.z + key.size : key.z);
                    if (other < 0) continue;
                    const int size = wanted[size_t(other)].size;
                    if (size == key.size)
                    {
                        seams.relation[index] = FarSeams::Equal;
                        seams.morph[index] = morphs[size_t(other)];
                    }
                    else if (size * 2 == key.size) seams.relation[index] = FarSeams::Finer;
                    else if (size == key.size * 2) seams.relation[index] = FarSeams::Coarser;
                }
            key.seams = seams.Hash();
            result.seams[key] = seams;
        }
    }
    std::sort(wanted.begin(), wanted.end());
    // Nearest first.
    result.buildOrder = wanted;
    std::sort(result.buildOrder.begin(), result.buildOrder.end(), [&](const FarVolumeKey& a, const FarVolumeKey& b) {
        const auto centre = [&](const FarVolumeKey& k) {
            return glm::dvec2((k.x + k.size * .5) * spanX - eye.x, (k.z + k.size * .5) * spanZ - eye.z);
        };
        return glm::length(centre(a)) < glm::length(centre(b));
    });
    result.wanted = std::move(wanted);
    result.measure = std::move(measure);
    return result;
}

void TerrainManager::ApplyFarSelection(FarSelection&& selection, float spanX, float spanZ)
{
    // Measure the nodes the choice met without an error (worker threads;
    // their arrival chooses again).
    for (const FarVolumeKey& key : selection.measure)
    {
        if (m_farErrorJobs.size() >= 16) break;
        if (m_farErrorJobs.count(key)) continue;
        auto input = std::make_shared<FarVolumeJobInput>();
        input->key = key;
        input->cellsX = cellsX; input->cellsY = cellsY;
        input->spanX = spanX; input->spanZ = spanZ;
        input->halfExtent = m_farHalfExtentCells;
        input->grid = m_farHeightsSnapshot;
        input->archive = m_farArchive;
        input->patches = m_farPatchHeights;
        m_farErrorJobs.emplace(key, std::async(std::launch::async, [input] { return MeasureFarNodeError(*input); }));
    }
    m_farSeams = std::move(selection.seams);
    m_farWanted = std::move(selection.wanted);
    m_farBuildOrder = std::move(selection.buildOrder);
}

void TerrainManager::UpdateFarTerrain(int centerX, int centerY,
    const Camera* camera, int, float)
{
    using FarClock = std::chrono::steady_clock;
    const auto updateStart = FarClock::now();
    m_lastFarUpdateTiming = {};
    if (!Owner || !m_farEnabled || m_farHeights.empty()) return;
    auto* scene = Owner->GetScene();
    if (!scene) return;
    const int side = m_farHalfExtentCells * 2 + 2;
    if (m_farHeights.size() != static_cast<size_t>(side) * side) return;
    const float spanX = cellsX * cellWidth, spanZ = cellsY * cellDepth;
    if (m_farArchiveJob.valid() &&
        m_farArchiveJob.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
    {
        m_farArchive = m_farArchiveJob.get();
        m_farStepValid = false;   // finer nodes now read the archive
        for (auto& [key, node] : m_farNodes) node.stale = true;
        m_farNodeErrors.clear();   // measured against the corner grid
    }

    // The viewer, in the manager's space.
    glm::dvec3 eye(centerX * static_cast<double>(spanX) + spanX * .5, 0.0,
        centerY * static_cast<double>(spanZ) + spanZ * .5);
    if (camera && camera->Owner)
        eye = glm::dvec3(glm::inverse(Owner->transform.GetWorldMatrixD()) *
            glm::dvec4(camera->Owner->transform.GetWorldPositionD(), 1.0));

    for (auto it = m_retiredNearMeshes.begin(); it != m_retiredNearMeshes.end(); )
        if (scene->GetFrameIndex() > it->first + 4) it = m_retiredNearMeshes.erase(it);
        else ++it;

    // Loaded cells whose ground the near leaves draw, within the kept
    // radius: a cell past it is about to unload once distant tiles cover it
    // (StreamCells). Ready: its volume built (layers and rock known).
    std::set<Cell> shownCells;
    const int nearRadius = KeptRadius();
    for (const auto& [cell, terrain] : m_loaded)
        if (std::max(std::abs(cell.first - centerX), std::abs(cell.second - centerY)) <= nearRadius &&
            terrain && terrain->Owner && terrain->Owner->enabled)
            if (const auto* volume = terrain->Owner->GetComponent<VolumeTerrain>();
                volume && volume->IsReady())
                shownCells.insert(cell);
    const bool loadedChanged = shownCells != m_farShownCells;
    // Near leaves read each cell's paint as of its surface revision; an
    // edit (heights or paint) builds the cell's leaves again.
    for (const Cell cell : shownCells)
        {
            const Terrain* terrain = m_loaded.at(cell);
            const uint64_t revision = terrain->GetSurfaceRevision();
            auto found = m_nearPaint.find(cell);
            if (found != m_nearPaint.end() && found->second.first == revision && found->second.second) continue;
            auto paint = std::make_shared<VolumeTerrain::Paint>();
            paint->cellsX = terrain->cellsX; paint->cellsY = terrain->cellsY;
            paint->cellWidth = terrain->cellWidth; paint->cellDepth = terrain->cellDepth;
            paint->layers = terrain->layers.size();
            paint->weights = terrain->weights;
            paint->lushness = terrain->lushness;
            const bool edited = found != m_nearPaint.end();
            m_nearPaint[cell] = {revision, std::move(paint)};
            if (edited) MarkFarVolumeDirty(cell);
        }

    // The loaded cells' layer materials and tiling: the distant path samples
    // them as detail on the macro colour (Object.hlsl, flag 4194304), so
    // distant ground is textured like the near cells. Nodes installed before
    // any cell loaded get them once a cell has.
    if (m_farLayerMaterials.empty())
        for (const auto& [cell, terrain] : m_loaded)
            if (terrain && !terrain->GetLayerMaterials().empty())
            {
                m_farLayerMaterials = terrain->GetLayerMaterials();
                m_farLayerTiling = terrain->textureTiling;
                // A ready volume's list adds its scanned rock slice: the
                // distant tiles then share the near leaves' layer arrays and
                // shade steep faces with the same rock.
                if (const auto* volume = terrain->Owner ? terrain->Owner->GetComponent<VolumeTerrain>() : nullptr;
                    volume && volume->IsReady() && volume->GetRock().slice >= 0 &&
                    volume->GetLayerMaterials().size() > size_t(volume->GetRock().slice))
                {
                    m_farLayerMaterials = volume->GetLayerMaterials();
                    m_farRock = volume->GetRock();
                }
                for (auto& [nodeKey, existing] : m_farNodes)
                    if (existing.object)
                        if (auto* appearance = existing.object->GetComponent<TerrainBatchAppearance>();
                            appearance && appearance->materials.empty())
                        {
                            appearance->materials = m_farLayerMaterials;
                            appearance->textureTiling = m_farLayerTiling;
                        }
                break;
            }
    // Install finished builds (a few a frame).
    const auto installStart = FarClock::now();
    int installs = 0;
    double geometryMs = 0, buffersMs = 0, readyMs = 0;
    for (auto& [key, node] : m_farNodes)
    {
        if (!node.job.valid() || node.job.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            continue;
        // A time budget, not a count: 1-4 installs took 3-14 ms on one frame
        // at cell crossings (todo.md Step 0).
        if (installs >= 1 && std::chrono::duration<double, std::milli>(FarClock::now() - installStart).count() >=
            std::max(farVolumeInstallMilliseconds, .1f)) break;
        auto built = node.job.get();
        ++installs;
        if (!built) continue;
        m_lastFarUpdateTiming.workerBuildMs += built->buildMilliseconds;
        if (key.nearShaded)
        {
            // A near leaf: a child of its cell (the cell's paint map, ground
            // cover and steep settings reach it as they reach the cell's
            // chunks), its mesh in a runtime-LOD slot as the chunks keep
            // theirs.
            const Cell cell{key.FirstCellX(), key.FirstCellZ()};
            const auto loaded = m_loaded.find(cell);
            Engine::Core::Object* cellObject = loaded != m_loaded.end() && loaded->second ? loaded->second->Owner : nullptr;
            const auto* volume = cellObject ? cellObject->GetComponent<VolumeTerrain>() : nullptr;
            auto* provider = scene->GetGraphicsProvider();
            auto* factory = provider ? provider->GetBufferFactory() : nullptr;
            node.built = true;
            node.stale = false;
            node.hasGeometry = false;
            if (!volume || !factory) continue;
            if (!node.object)
            {
                node.object = scene->AddObject("Terrain leaf " + std::to_string(key.x) + "," +
                    std::to_string(key.z) + " x" + std::to_string(key.size));
                node.object->runtimeOnly = true;
                scene->SetParentLocal(node.object, cellObject);
                node.object->transform.position = {
                    double(key.x - cell.first * FarUnitsPerCell) * spanX / FarUnitsPerCell, 0.0,
                    double(key.z - cell.second * FarUnitsPerCell) * spanZ / FarUnitsPerCell};
                auto* appearance = node.object->AddComponent<TerrainBatchAppearance>();
                appearance->materials = volume->GetLayerMaterials();
                appearance->textureTiling = volume->GetTiling();
                appearance->worldExtent = volume->GetExtent();
                appearance->debugLevel = key.size >= FarUnitsPerCell ? 1 : 0;
                node.mesh = node.object->AddComponent<Mesh>();
                node.mesh->PrepareGraphicsResources(provider);
                node.object->enabled = false;
            }
            if (built->nearMesh)
            {
                const auto& vertices = built->nearMesh->GetVertices();
                const auto& indices = built->nearMesh->GetIndices();
                std::shared_ptr<Engine::Graphics::IGraphicsBuffer> vertexBuffer = std::move(built->vertexBuffer);
                if (!vertexBuffer)
                    vertexBuffer = factory->CreateStaticVertexBufferDeferred(vertices.size() * sizeof(Mesh::Vertex), vertices.data());
                std::shared_ptr<Engine::Graphics::IGraphicsBuffer> indexBuffer = factory->CreateBuffer(
                    Engine::Graphics::IGraphicsBuffer::Usage::IndexBuffer, Engine::Graphics::IGraphicsBuffer::AccessMode::Upload,
                    indices.size() * sizeof(uint32_t), indices.data(), sizeof(uint32_t));
                node.vertexCount = vertices.size();
                built->nearMesh->InstallOwnBuffers(std::move(vertexBuffer), std::move(indexBuffer), factory);
                if (auto replaced = node.mesh->TakeRuntimeLod(0))
                    m_retiredNearMeshes.emplace_back(scene->GetFrameIndex(), std::move(replaced));
                node.mesh->StoreRuntimeLod(0, std::move(built->nearMesh));
                node.mesh->SelectRuntimeLod(0);
                node.hasGeometry = true;
            }
            ++m_farTileUploadCount;
            if (std::find(m_farShown.begin(), m_farShown.end(), key) != m_farShown.end())
                node.object->enabled = node.hasGeometry;
            continue;
        }
        if (!node.object)
        {
            node.object = scene->AddObject("Distant terrain " + std::to_string(key.x) + "," +
                std::to_string(key.z) + " x" + std::to_string(key.size));
            node.object->runtimeOnly = true;
            node.object->layer = Engine::Rendering::DetailBudget::Get().FindLayerOrDefault("Terrain");
            scene->MoveObject(node.object, Owner, Engine::Scene::Scene::ObjectPlacement::AsChild);
            node.object->transform.position = {key.x * static_cast<double>(spanX) / FarUnitsPerCell, 0.0,
                key.z * static_cast<double>(spanZ) / FarUnitsPerCell};
            node.mesh = node.object->AddComponent<Mesh>();
            auto* material = node.object->AddComponent<Material>();
            material->diffuseColor = {1.f, 1.f, 1.f};
            material->unlit = true;
            // Distant hills shade valleys through the far shadow cascade.
            material->castsShadows = true;
            auto* appearance = node.object->AddComponent<TerrainBatchAppearance>();
            appearance->distantVisual = true;
            int sizeLevel = 0;
            while ((1 << (sizeLevel + 1)) <= key.size) ++sizeLevel;
            appearance->debugLevel = 10 + sizeLevel;
            node.object->enabled = false;
        }
        if (auto* appearance = node.object->GetComponent<TerrainBatchAppearance>();
            appearance && appearance->materials.empty() && !m_farLayerMaterials.empty())
        {
            appearance->materials = m_farLayerMaterials;
            appearance->textureTiling = m_farLayerTiling;
        }
        const Mesh::TerrainMeshData& builtGeometry = built->preparedOnWorker ? built->prepared.geometry : built->geometry;
        node.vertexCount = builtGeometry.vertices.size();
        const bool hasGeometry = !builtGeometry.indices.empty();
        auto* provider = scene->GetGraphicsProvider();
        auto* factory = provider ? provider->GetBufferFactory() : nullptr;
        // Own buffers, created without a wait: the vertex upload is recorded
        // with the next frame (CreateStaticVertexBufferDeferred) and indices
        // go in an upload buffer. The content-cached path (AcquireMeshBuffer)
        // hashed every vertex and waited for the copy: 6-14 ms of the main
        // thread for 1-4 nodes on each cell crossing (todo.md Step 0).
        // Backends without worker buffers create the static vertex buffer
        // here (CreateStaticVertexBufferDeferred) instead of the content-cached
        // path: hashing every vertex was ~0.23 ms a node on Vulkan (2026-12-07).
        const bool ownBuffers = factory && (factory->SupportsWorkerThreadStaticVertexBufferCreation() ||
            FarPreparedInstall());
        const auto geometryStart = FarClock::now();
        auto workerVertexBuffer = std::move(built->vertexBuffer);
        const bool installed = hasGeometry && (built->preparedOnWorker
            ? node.mesh->SetTerrainGeometry(std::move(built->prepared), true, ownBuffers)
            : node.mesh->SetTerrainGeometry(std::move(built->geometry), false, true, ownBuffers));
        geometryMs += std::chrono::duration<double, std::milli>(FarClock::now() - geometryStart).count();
        if (installed)
        {
            const auto buffersStart = FarClock::now();
            node.mesh->occluderIndices = std::move(built->occluderIndices);
            node.mesh->occluderVertexCount = built->occluderVertexCount;
            if (ownBuffers)
            {
                const auto& vertices = node.mesh->GetTerrainVertices();
                const auto& indices = node.mesh->GetIndices();
                std::shared_ptr<Engine::Graphics::IGraphicsBuffer> vertexBuffer = workerVertexBuffer
                    ? std::move(workerVertexBuffer)
                    : std::shared_ptr<Engine::Graphics::IGraphicsBuffer>(factory->CreateStaticVertexBufferDeferred(
                        vertices.size() * sizeof(Mesh::TerrainVertex), vertices.data()));
                std::shared_ptr<Engine::Graphics::IGraphicsBuffer> indexBuffer = factory->CreateBuffer(
                    Engine::Graphics::IGraphicsBuffer::Usage::IndexBuffer, Engine::Graphics::IGraphicsBuffer::AccessMode::Upload,
                    indices.size() * sizeof(uint32_t), indices.data(), sizeof(uint32_t));
                node.mesh->InstallOwnTerrainBuffers(std::move(vertexBuffer), std::move(indexBuffer), factory);
            }
            const auto readyStart = FarClock::now();
            buffersMs += std::chrono::duration<double, std::milli>(readyStart - buffersStart).count();
            if (provider)
            {
                if (node.mesh->GetGpuBufferMemoryBytes() == 0)
                    node.mesh->CreateBuffer(factory);
                if (!node.mesh->IsReady()) node.mesh->OnAfterDeserialize(provider);
            }
            readyMs += std::chrono::duration<double, std::milli>(FarClock::now() - readyStart).count();
            node.hasGeometry = true;
        }
        else node.hasGeometry = false;
        node.built = true;
        node.stale = false;
        ++m_farTileUploadCount;
        // A node shown already (a rebuild after an edit) keeps drawing.
        if (std::find(m_farShown.begin(), m_farShown.end(), key) != m_farShown.end())
            node.object->enabled = node.hasGeometry;
    }
    m_lastFarUpdateTiming.uploadedTiles = static_cast<size_t>(installs);
    static const bool installLog = std::getenv("ENGINE_UPDATE_TYPE_LOG") != nullptr;
    if (installLog && installs)
        std::printf("[FarVolume] install %d nodes: geometry %.2f, buffers %.2f, ready %.2f ms\n",
            installs, geometryMs, buffersMs, readyMs);
    m_lastFarUpdateTiming.uploadMs = std::chrono::duration<double, std::milli>(
        FarClock::now() - installStart).count();

    // A new wanted set once the viewer has moved a step (or the loaded cells
    // or edits changed) and the last set is shown.
    const auto selectionStart = FarClock::now();
    const float threshold = TerrainScreenErrorPixels(volumeScreenError);
    const double pixelsPerRadian = 1080.0 / (2.0 * std::tan(glm::radians(
        std::clamp(camera ? camera->fov : 60.f, 1.f, 170.f)) * .5));
    for (auto it = m_farErrorJobs.begin(); it != m_farErrorJobs.end(); )
        if (it->second.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
        {
            m_farNodeErrors[it->first] = it->second.get();
            m_farDirty = true;
            it = m_farErrorJobs.erase(it);
        }
        else ++it;
    const bool swapPending = m_farWanted != m_farShown;
    const double stepMetres = std::max(farVolumeStepMetres, 1.f);
    const bool moved = !m_farStepValid ||
        glm::length(glm::dvec2(eye.x - m_farStep.x, eye.z - m_farStep.z)) >= stepMetres ||
        std::abs(eye.y - m_farStep.y) >= stepMetres;
    // A choice made on a worker: applied when it lands, unless the set it
    // was made for has changed under it (then chosen again).
    if (m_farSelectionJob.valid() &&
        m_farSelectionJob.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
    {
        FarSelection selection;
        bool chosen = false;
        try { selection = m_farSelectionJob.get(); chosen = true; }
        catch (...) {}
        m_farSelectionJob = {};
        if (chosen && m_farSelectionJobGeneration == m_farSelectionGeneration && m_farWanted == m_farShown)
            ApplyFarSelection(std::move(selection), spanX, spanZ);
        else m_farDirty = true;
    }
    if (!swapPending && !m_farSelectionJob.valid() && (moved || loadedChanged || m_farDirty))
    {
        m_farStep = eye;
        m_farStepValid = true;
        m_farShownCells = shownCells;
        m_farDirty = false;
        FarSelectionInput input;
        input.eye = eye;
        input.shownCells = shownCells;
        input.shownBare.reserve(m_farShown.size());
        for (const FarVolumeKey& key : m_farShown) input.shownBare.push_back(key.Bare());
        std::sort(input.shownBare.begin(), input.shownBare.end());
        input.errors = std::make_shared<const std::map<FarVolumeKey, float>>(m_farNodeErrors);
        input.halfExtentCells = m_farHalfExtentCells;
        input.spanX = spanX; input.spanZ = spanZ;
        input.detail = FarDetail();
        input.threshold = threshold;
        input.pixelsPerRadian = pixelsPerRadian;
        static const bool asyncSelection = [] {
            const char* value = std::getenv("ENGINE_FAR_SELECTION_ASYNC");
            return !(value && value[0] == '0'); }();
        // In play only: the editor and loading waits expect the set at once.
        if (asyncSelection && scene->HasStarted())
        {
            m_farSelectionJobGeneration = m_farSelectionGeneration;
            m_farSelectionJob = std::async(std::launch::async,
                [input = std::move(input)] { return SelectFarNodes(input); });
        }
        else ApplyFarSelection(SelectFarNodes(input), spanX, spanZ);
    }
    m_lastFarUpdateTiming.selectionMs = std::chrono::duration<double, std::milli>(
        FarClock::now() - selectionStart).count();

    // Start builds for wanted nodes that have none (or are stale).
    const auto preparationStart = FarClock::now();
    for (const FarVolumeKey& key : m_farBuildOrder)
    {
        if (g_farJobs.load() >= MaxFarJobs) break;
        auto& node = m_farNodes[key];
        if (node.job.valid() || (node.built && !node.stale)) continue;
        auto input = std::make_shared<FarVolumeJobInput>();
        input->key = key;
        input->cellsX = cellsX; input->cellsY = cellsY;
        input->spanX = spanX; input->spanZ = spanZ;
        input->halfExtent = m_farHalfExtentCells;
        input->grid = m_farHeightsSnapshot;
        input->archive = m_farArchive;
        input->patches = m_farPatchHeights;
        input->palette = m_farPaletteShared;
        if (const auto found = m_farSeams.find(key); found != m_farSeams.end()) input->seams = found->second;
        if (key.nearShaded)
        {
            const Cell cell{key.FirstCellX(), key.FirstCellZ()};
            if (const auto found = m_loaded.find(cell); found != m_loaded.end() && found->second && found->second->Owner)
                if (const auto* volume = found->second->Owner->GetComponent<VolumeTerrain>())
                {
                    input->nearShaded = true;
                    if (const auto paint = m_nearPaint.find(cell); paint != m_nearPaint.end())
                        input->paint = paint->second.second;
                    input->rock = volume->GetRock();
                    input->steepLayer = volume->steepLayer;
                    input->steepStart = volume->steepStart;
                    input->steepEnd = volume->steepEnd;
                    input->cellOffset = glm::vec3(
                        float(key.x - cell.first * FarUnitsPerCell) * spanX / FarUnitsPerCell, 0.f,
                        float(key.z - cell.second * FarUnitsPerCell) * spanZ / FarUnitsPerCell);
                    // Stitched cuts reaching the leaf (with a margin), from
                    // its cell and the eight around it, in the node's space.
                    const glm::vec2 origin(float(double(key.x) * spanX / FarUnitsPerCell),
                        float(double(key.z) * spanZ / FarUnitsPerCell));
                    const glm::vec2 low = origin - glm::vec2(1.f),
                        high = origin + glm::vec2(key.size * spanX / FarUnitsPerCell + 1.f);
                    for (int dz = -1; dz <= 1; ++dz)
                        for (int dx = -1; dx <= 1; ++dx)
                        {
                            const auto cellCuts = m_nearStitchCuts.find({cell.first + dx, cell.second + dz});
                            if (cellCuts == m_nearStitchCuts.end()) continue;
                            for (const auto& [source, sourceCuts] : cellCuts->second)
                            for (const auto& cut : *sourceCuts)
                            {
                                if (cut.high.x < low.x || cut.low.x > high.x || cut.high.y < low.y ||
                                    cut.low.y > high.y) continue;
                                TerrainStampCut shifted = cut;
                                const glm::vec3 shift(origin.x, 0.f, origin.y);
                                for (auto& p : shifted.inner) p -= shift;
                                for (auto& p : shifted.outer) p -= origin;
                                shifted.low -= origin;
                                shifted.high -= origin;
                                input->stitch.push_back(std::move(shifted));
                            }
                        }
                }
        }
        else
        {
            // A distant node: the tunnels' open cuts too (not the curbs' fine
            // ones), from every cell it covers and those around it, so a cut
            // is open before its cells load and from far away (2026-12-10:
            // cut walls stood in uncut ground at range and while loading).
            const glm::vec2 origin(float(double(key.x) * spanX / FarUnitsPerCell),
                float(double(key.z) * spanZ / FarUnitsPerCell));
            const glm::vec2 low = origin - glm::vec2(1.f),
                high = origin + glm::vec2(key.size * spanX / FarUnitsPerCell + 1.f);
            for (const auto& [cutCell, sources] : m_nearStitchCuts)
            {
                if (cutCell.first < key.FirstCellX() - 1 || cutCell.first > key.LastCellX() + 1 ||
                    cutCell.second < key.FirstCellZ() - 1 || cutCell.second > key.LastCellZ() + 1) continue;
                const auto tunnels = sources.find(NearCutSource::Tunnels);
                if (tunnels == sources.end() || !tunnels->second) continue;
                for (const auto& cut : *tunnels->second)
                {
                    if (cut.high.x < low.x || cut.low.x > high.x || cut.high.y < low.y || cut.low.y > high.y)
                        continue;
                    TerrainStampCut shifted = cut;
                    const glm::vec3 shift(origin.x, 0.f, origin.y);
                    for (auto& p : shifted.inner) p -= shift;
                    for (auto& p : shifted.outer) p -= origin;
                    shifted.low -= origin;
                    shifted.high -= origin;
                    input->stitch.push_back(std::move(shifted));
                }
            }
        }
        // Edits of the cells within a cell of the node, in the node's space.
        for (const Cell owner : VolumeEditOwners())
        {
            if (owner.first < key.FirstCellX() - 1 || owner.first > key.LastCellX() + 1 ||
                owner.second < key.FirstCellZ() - 1 || owner.second > key.LastCellZ() + 1) continue;
            // From the node's origin (units) to the owner cell's.
            const glm::vec3 offset((owner.first * FarUnitsPerCell - key.x) * spanX / FarUnitsPerCell, 0.f,
                (owner.second * FarUnitsPerCell - key.z) * spanZ / FarUnitsPerCell);
            for (const auto& edit : GetVolumeEdits(owner)) input->edits.push_back(edit.Shifted(offset));
        }
        // Beside a coarser node: the parent's edits too, in its space (the
        // parent's volume is that node's samples).
        if (std::find(input->seams.relation.begin(), input->seams.relation.end(), uint8_t(FarSeams::Coarser)) !=
            input->seams.relation.end())
        {
            const int parentSize = key.size * 2;
            const auto floorTo = [](int value, int step) {
                return value >= 0 ? value / step * step : -((-value + step - 1) / step) * step;
            };
            FarVolumeKey parent;
            parent.x = floorTo(key.x, parentSize);
            parent.z = floorTo(key.z, parentSize);
            parent.size = parentSize;
            for (const Cell owner : VolumeEditOwners())
            {
                if (owner.first < parent.FirstCellX() - 1 || owner.first > parent.LastCellX() + 1 ||
                    owner.second < parent.FirstCellZ() - 1 || owner.second > parent.LastCellZ() + 1) continue;
                const glm::vec3 offset((owner.first * FarUnitsPerCell - parent.x) * spanX / FarUnitsPerCell, 0.f,
                    (owner.second * FarUnitsPerCell - parent.z) * spanZ / FarUnitsPerCell);
                for (const auto& edit : GetVolumeEdits(owner)) input->parentEdits.push_back(edit.Shifted(offset));
            }
        }
        g_farJobs.fetch_add(1);
        auto* jobProvider = scene->GetGraphicsProvider();
        auto* jobFactory = jobProvider ? jobProvider->GetBufferFactory() : nullptr;
        // ENGINE_FAR_WORKER_BUFFERS=0 creates the vertex buffers on the main thread (A/B).
        static const bool workerBuffers = [] {
            const char* value = std::getenv("ENGINE_FAR_WORKER_BUFFERS");
            return !(value && value[0] == '0'); }();
        if (!workerBuffers || !jobFactory || !jobFactory->SupportsWorkerThreadStaticVertexBufferCreation())
            jobFactory = nullptr;
        node.job = std::async(std::launch::async, [input, jobFactory] {
            FarJobSlot slot;
            auto built = BuildFarVolumeNode(*input);
            // Winding, bounds and UV scale here, not at the install
            // (ENGINE_FAR_PREPARED_INSTALL=0: at the install, as before).
            if (built && !built->nearMesh && FarPreparedInstall())
            {
                built->prepared = Mesh::PrepareTerrainGeometry(std::move(built->geometry));
                built->preparedOnWorker = true;
            }
            if (!built || !jobFactory) return built;
            const Mesh::TerrainMeshData& geometry = built->preparedOnWorker ? built->prepared.geometry : built->geometry;
            if (built->nearMesh)
                built->vertexBuffer = jobFactory->CreateStaticVertexBuffer(
                    built->nearMesh->GetVertices().size() * sizeof(Mesh::Vertex), built->nearMesh->GetVertices().data());
            else if (!geometry.indices.empty() && !geometry.vertices.empty())
                built->vertexBuffer = jobFactory->CreateStaticVertexBuffer(
                    geometry.vertices.size() * sizeof(Mesh::TerrainVertex), geometry.vertices.data());
            return built;
        });
        ++m_lastFarUpdateTiming.queuedTiles;
    }
    m_lastFarUpdateTiming.preparationMs = std::chrono::duration<double, std::milli>(
        FarClock::now() - preparationStart).count();

    // A set cross-fade under way (AdvanceFarFade): run it on by the
    // camera's travel.
    if (m_farFading)
    {
        AdvanceFarFade(float(glm::length(eye - m_farFadeEye)));
        m_farFadeEye = eye;
    }
    // Swap the wanted set in once every node of it is built.
    if (m_farWanted != m_farShown && !m_farFading)
    {
        bool ready = true;
        for (const FarVolumeKey& key : m_farWanted)
        {
            const auto found = m_farNodes.find(key);
            if (found == m_farNodes.end() || !found->second.built) { ready = false; break; }
        }
        if (ready)
        {
            // Nodes in both sets stay as they are; the others cross-fade
            // over lodTransitionFraction of the nearest changed node's split
            // distance of travel (ENGINE_FAR_FADE=0 swaps in one frame).
            static const bool fadeEnabled = [] {
                const char* value = std::getenv("ENGINE_FAR_FADE");
                return !(value && value[0] == '0'); }();
            const float fadeSeconds = fadeEnabled ? std::clamp(scene->settings.lodTransitionFraction, 0.f, 1.f) : 0.f;
            std::vector<FarVolumeKey> incoming, outgoing;
            std::set_difference(m_farWanted.begin(), m_farWanted.end(), m_farShown.begin(), m_farShown.end(),
                std::back_inserter(incoming));
            std::set_difference(m_farShown.begin(), m_farShown.end(), m_farWanted.begin(), m_farWanted.end(),
                std::back_inserter(outgoing));
            // Seamless swaps: the whole set swaps in this frame (every node of
            // it is built), no cross-fade.
            const bool fade = !TerrainSeamlessSwaps(*scene) && fadeSeconds > 0.f && !m_farShown.empty() &&
                (!incoming.empty() || !outgoing.empty());
            for (const FarVolumeKey& key : m_farWanted)
            {
                auto& node = m_farNodes[key];
                if (!node.object) continue;
                node.object->enabled = node.hasGeometry;
                if (node.mesh) node.mesh->SetRuntimeVisibility(
                    fade && std::binary_search(incoming.begin(), incoming.end(), key) ? 0.f : 1.f);
            }
            for (const FarVolumeKey& key : outgoing)
                if (const auto found = m_farNodes.find(key); found != m_farNodes.end() && found->second.object)
                {
                    if (fade && found->second.mesh) found->second.mesh->SetRuntimeVisibility(1.f);
                    else found->second.object->enabled = false;
                }
            m_farShown = m_farWanted;
            // The quadtree draws all ground from the first set on: the
            // cells' chunks (collision, and the ground near the camera until
            // then) stop drawing.
            for (const auto& [cell, terrain] : m_loaded)
                if (terrain && terrain->Owner)
                    if (auto* volume = terrain->Owner->GetComponent<VolumeTerrain>())
                        volume->SetDrawn(false);
            m_lastFarUpdateTiming.appearedTiles = m_farShown.size();
            if (fade)
            {
                m_farFadeIn = std::move(incoming);
                m_farFadeOut = std::move(outgoing);
                m_farFadeProgress = 0.f;
                m_farFadeEye = eye;
                m_farFadeStart = FarClock::now();
                m_farFading = true;
                double split = 1.e9;
                for (const auto* set : {&m_farFadeIn, &m_farFadeOut})
                    for (const FarVolumeKey& key : *set)
                        split = std::min(split, double(FarDetail()) * key.size * spanX / FarUnitsPerCell);
                m_farFadeWidth = std::max({4.f, float(split) * fadeSeconds,
                    TerrainEvents::cameraSpeed.load() * std::clamp(scene->settings.lodTransitionSeconds, 0.f, 2.f)});
            }
            // Drop nodes no longer wanted (their builds finish first; fading
            // ones when their fade ends).
            for (auto it = m_farNodes.begin(); it != m_farNodes.end(); )
            {
                if (std::binary_search(m_farWanted.begin(), m_farWanted.end(), it->first) ||
                    it->second.job.valid() ||
                    (m_farFading && std::find(m_farFadeOut.begin(), m_farFadeOut.end(), it->first) != m_farFadeOut.end()))
                { ++it; continue; }
                if (it->second.object) scene->RemoveObject(it->second.object);
                it = m_farNodes.erase(it);
            }
            ++TerrainEvents::farSwaps;
            TerrainEvents::farNodesShown += static_cast<uint32_t>(m_farShown.size());
            if (FarVolumeLog())
            {
                size_t vertices = 0;
                for (const auto& key : m_farShown) vertices += m_farNodes[key].vertexCount;
                std::printf("[FarVolume] swapped in %zu nodes, %zu vertices\n", m_farShown.size(), vertices);
            }
        }
    }
    m_lastFarUpdateTiming.totalMs = std::chrono::duration<double, std::milli>(
        FarClock::now() - updateStart).count();
    static const bool partLog = std::getenv("ENGINE_UPDATE_TYPE_LOG") != nullptr;
    if (partLog && m_lastFarUpdateTiming.totalMs > 2.0)
        std::printf("[FarVolume] total %.1f: upload %zu nodes %.1f, selection %.1f, preparation %zu queued %.1f, shown %zu nodes\n",
            m_lastFarUpdateTiming.totalMs, m_lastFarUpdateTiming.uploadedTiles, m_lastFarUpdateTiming.uploadMs,
            m_lastFarUpdateTiming.selectionMs, m_lastFarUpdateTiming.queuedTiles, m_lastFarUpdateTiming.preparationMs,
            m_farShown.size());
}

uint64_t TerrainManager::FarSeams::Hash() const
{
    uint64_t hash = 1469598103934665603ull;
    const auto mix = [&](uint64_t value) { hash = (hash ^ value) * 1099511628211ull; };
    for (size_t n = 0; n < relation.size(); ++n)
    {
        uint32_t bits = 0;
        std::memcpy(&bits, &morph[n], sizeof(bits));
        mix(relation[n]);
        mix(bits);
    }
    return hash == 0 ? 1 : hash;   // 0: a bare key
}

// farVolumeDetail, or ENGINE_FAR_VOLUME_DETAIL over it (A/B runs).
float TerrainManager::FarDetail() const
{
    static const float forcedDetail = [] {
        const char* value = std::getenv("ENGINE_FAR_VOLUME_DETAIL");
        return value ? static_cast<float>(std::atof(value)) : 0.f;
    }();
    return std::max(forcedDetail > 0.f ? forcedDetail : farVolumeDetail, 1.f);
}

void TerrainManager::AdvanceFarFade(float travelled)
{
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    const float width = std::max(m_farFadeWidth, 1.e-3f);
    const float seconds = scene ? 4.f * std::clamp(scene->settings.lodTransitionSeconds, 0.f, 2.f) : 0.f;
    const float elapsed = std::chrono::duration<float>(std::chrono::steady_clock::now() - m_farFadeStart).count();
    m_farFadeProgress = std::min(1.f, std::max(m_farFadeProgress + travelled / width,
        seconds > 0.f ? elapsed / seconds : 1.f));
    // Overlapped: the new nodes are complete by the middle, then the old
    // ones leave (both from the start of the dither range, so a pixel both
    // cover draws the nearer: no hole where the two surfaces differ).
    for (const FarVolumeKey& key : m_farFadeIn)
        if (const auto found = m_farNodes.find(key); found != m_farNodes.end() && found->second.mesh)
            found->second.mesh->SetRuntimeVisibility(std::min(1.f, 2.f * m_farFadeProgress));
    for (const FarVolumeKey& key : m_farFadeOut)
        if (const auto found = m_farNodes.find(key); found != m_farNodes.end() && found->second.mesh)
            found->second.mesh->SetRuntimeVisibility(std::min(1.f, 2.f - 2.f * m_farFadeProgress));
    if (m_farFadeProgress < 1.f) return;
    // Done: the old nodes go (unless wanted again meanwhile).
    for (const FarVolumeKey& key : m_farFadeOut)
    {
        const auto found = m_farNodes.find(key);
        if (found == m_farNodes.end()) continue;
        if (found->second.mesh) found->second.mesh->SetRuntimeVisibility(1.f);
        if (std::binary_search(m_farShown.begin(), m_farShown.end(), key)) continue;
        if (found->second.object && scene) scene->RemoveObject(found->second.object);
        if (found->second.job.valid()) { found->second.object = nullptr; found->second.mesh = nullptr; continue; }
        m_farNodes.erase(found);
    }
    m_farFadeIn.clear();
    m_farFadeOut.clear();
    m_farFading = false;
}

void TerrainManager::FenceFarVolumeJobs()
{
    for (auto& [key, node] : m_farNodes)
        if (node.job.valid()) node.job.wait();
}

void TerrainManager::SetNearStitchCuts(Cell cell, std::shared_ptr<const std::vector<TerrainStampCut>> cuts,
    NearCutSource source)
{
    if (cuts && cuts->empty()) cuts.reset();
    auto found = m_nearStitchCuts.find(cell);
    const auto previous = found == m_nearStitchCuts.end() ? nullptr : [&]() {
        const auto entry = found->second.find(source);
        return entry == found->second.end() ? std::shared_ptr<const std::vector<TerrainStampCut>>() : entry->second; }();
    if (previous == cuts) return;
    if (source == NearCutSource::Tunnels) ++m_hiddenCutRevision;
    if (cuts) m_nearStitchCuts[cell][source] = std::move(cuts);
    else
    {
        found->second.erase(source);
        if (found->second.empty()) m_nearStitchCuts.erase(found);
    }
    if (CutsCollision(source)) ++m_collisionCutRevision;
    // Its leaves and its neighbours' (a cut reaches over the cell's faces).
    MarkFarVolumeDirty(cell);
}

void TerrainManager::ClearNearStitchCuts(NearCutSource source)
{
    for (auto it = m_nearStitchCuts.begin(); it != m_nearStitchCuts.end();)
    {
        if (it->second.erase(source))
        {
            MarkFarVolumeDirty(it->first);
            if (source == NearCutSource::Tunnels) ++m_hiddenCutRevision;
        }
        it = it->second.empty() ? m_nearStitchCuts.erase(it) : std::next(it);
    }
    if (CutsCollision(source)) ++m_collisionCutRevision;
}

size_t TerrainManager::GetNearStitchCutCount() const
{
    size_t count = 0;
    for (const auto& [cell, sources] : m_nearStitchCuts)
        for (const auto& [source, cuts] : sources) count += cuts ? cuts->size() : 0;
    return count;
}

void TerrainManager::SyncHiddenObjects()
{
    if (m_hiddenSyncedCuts == m_hiddenCutRevision && m_hiddenSyncedLoaded == m_loadedRevision) return;
    m_hiddenSyncedCuts = m_hiddenCutRevision;
    m_hiddenSyncedLoaded = m_loadedRevision;
    const float spanX = float(cellsX) * cellWidth, spanZ = float(cellsY) * cellDepth;
    if (spanX <= 0.f || spanZ <= 0.f) return;
    for (const auto& [cell, terrain] : m_loaded)
    {
        if (!terrain || !terrain->Owner) continue;
        // The open cuts of this cell and the eight around it that reach it (manager space).
        const glm::vec2 origin(float(cell.first) * spanX, float(cell.second) * spanZ);
        const glm::vec2 low = origin - glm::vec2(1.f), high = origin + glm::vec2(spanX, spanZ) + glm::vec2(1.f);
        std::vector<const TerrainStampCut*> reaching;
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx)
            {
                const auto found = m_nearStitchCuts.find({cell.first + dx, cell.second + dz});
                if (found == m_nearStitchCuts.end()) continue;
                const auto entry = found->second.find(NearCutSource::Tunnels);
                if (entry == found->second.end() || !entry->second) continue;
                for (const auto& cut : *entry->second)
                    if (!(cut.high.x < low.x || cut.low.x > high.x || cut.high.y < low.y || cut.low.y > high.y))
                        reaching.push_back(&cut);
            }
        for (auto* child : terrain->Owner->Children)
        {
            auto* layer = child ? child->GetComponent<TerrainObjectLayer>() : nullptr;
            if (!layer) continue;
            if (reaching.empty()) { layer->SetHiddenAreas(nullptr); continue; }
            // Manager space to the layer's: the cell's origin, then the layer's own transform.
            const glm::mat4 toLayer = glm::inverse(child->transform.GetLocalMatrix());
            auto areas = std::make_shared<std::vector<std::vector<glm::vec2>>>();
            for (const auto* cut : reaching)
            {
                std::vector<glm::vec2> area;
                area.reserve(cut->outer.size());
                for (const auto& p : cut->outer)
                {
                    const glm::vec4 local = toLayer * glm::vec4(p.x - origin.x, 0.f, p.y - origin.y, 1.f);
                    area.emplace_back(local.x, local.z);
                }
                areas->push_back(std::move(area));
            }
            layer->SetHiddenAreas(std::move(areas));
        }
    }
}

void TerrainManager::SyncCollisionCuts()
{
    const float spanX = float(cellsX) * cellWidth, spanZ = float(cellsY) * cellDepth;
    if (spanX <= 0.f || spanZ <= 0.f) return;
    for (const auto& [cell, terrain] : m_loaded)
    {
        auto* volume = terrain && terrain->Owner ? terrain->Owner->GetComponent<VolumeTerrain>() : nullptr;
        if (!volume || volume->ExternalCutRevision() == m_collisionCutRevision) continue;
        // The colliding cuts (buildings' pads, open road cuts) of this cell and the eight around it
        // that reach it, in its space.
        const glm::vec2 origin(float(cell.first) * spanX, float(cell.second) * spanZ);
        const glm::vec2 low = origin - glm::vec2(1.f), high = origin + glm::vec2(spanX, spanZ) + glm::vec2(1.f);
        auto cuts = std::make_shared<std::vector<TerrainStampCut>>();
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx)
            {
                const auto found = m_nearStitchCuts.find({cell.first + dx, cell.second + dz});
                if (found == m_nearStitchCuts.end()) continue;
                for (const auto& [source, sourceCuts] : found->second)
                {
                if (!CutsCollision(source) || !sourceCuts) continue;
                for (const auto& cut : *sourceCuts)
                {
                    if (cut.high.x < low.x || cut.low.x > high.x || cut.high.y < low.y || cut.low.y > high.y) continue;
                    TerrainStampCut shifted = cut;
                    for (auto& p : shifted.inner) p -= glm::vec3(origin.x, 0.f, origin.y);
                    for (auto& p : shifted.outer) p -= origin;
                    shifted.low -= origin;
                    shifted.high -= origin;
                    cuts->push_back(std::move(shifted));
                }
                }
            }
        volume->SetExternalCuts(cuts->empty() ? nullptr : std::move(cuts), m_collisionCutRevision);
    }
}

void TerrainManager::MarkFarVolumeDirty(Cell cell)
{
    for (auto& [key, node] : m_farNodes)
        if (cell.first >= key.FirstCellX() - 1 && cell.first <= key.LastCellX() + 1 &&
            cell.second >= key.FirstCellZ() - 1 && cell.second <= key.LastCellZ() + 1)
            node.stale = true;
    for (auto it = m_farNodeErrors.begin(); it != m_farNodeErrors.end(); )
        if (cell.first >= it->first.FirstCellX() - 1 && cell.first <= it->first.LastCellX() + 1 &&
            cell.second >= it->first.FirstCellZ() - 1 && cell.second <= it->first.LastCellZ() + 1)
            it = m_farNodeErrors.erase(it);
        else ++it;
    m_farDirty = true;
}

std::vector<Mesh*> TerrainManager::GetFarTileMeshes() const
{
    std::vector<Mesh*> meshes;
    for (const auto& key : m_farShown)
        if (const auto found = m_farNodes.find(key); !key.nearShaded && found != m_farNodes.end() &&
            found->second.object && found->second.object->enabled && found->second.mesh)
            meshes.push_back(found->second.mesh);
    return meshes;
}

size_t TerrainManager::GetVisibleFarTileCount() const { return GetFarTileMeshes().size(); }
size_t TerrainManager::GetDesiredFarTileCount() const { return m_farWanted.size(); }
size_t TerrainManager::GetBuiltFarTileCount() const
{
    size_t built = 0;
    for (const auto& [key, node] : m_farNodes) built += node.built;
    return built;
}
bool TerrainManager::AreDesiredFarTilesBuilt() const
{
    return !m_farEnabled || m_farHeights.empty() || (m_farStepValid && m_farWanted == m_farShown);
}
size_t TerrainManager::GetPreparingFarTileCount() const
{
    size_t preparing = 0;
    for (const auto& [key, node] : m_farNodes) preparing += node.job.valid();
    return preparing;
}
size_t TerrainManager::GetVisibleFarTileVertexCount() const
{
    size_t vertices = 0;
    for (const auto& key : m_farShown)
        if (const auto found = m_farNodes.find(key); found != m_farNodes.end() && found->second.hasGeometry)
            vertices += found->second.vertexCount;
    return vertices;
}
std::vector<TerrainManager::FarLevelUsage> TerrainManager::GetFarLevelUsage() const
{
    std::map<int, FarLevelUsage> levels;
    for (const auto& [key, node] : m_farNodes)
    {
        auto& usage = levels[key.size];
        usage.stride = key.size;
        ++usage.residentTiles;
        if (node.object && node.object->enabled) ++usage.visibleTiles;
        if (node.mesh) usage.gpuBytes += node.mesh->GetGpuBufferMemoryBytes();
    }
    std::vector<FarLevelUsage> result;
    for (const auto& [size, usage] : levels) result.push_back(usage);
    return result;
}

size_t TerrainManager::CountVisibleCoverageGaps(int centerX, int centerY, int radius) const
{
    // Cells within the radius that neither a showing volume nor a shown far
    // node covers.
    if (!m_farEnabled) return 0;
    size_t gaps = 0;
    for (int y = centerY - radius; y <= centerY + radius; ++y)
        for (int x = centerX - radius; x <= centerX + radius; ++x)
        {
            if (std::abs(x) > m_farHalfExtentCells || std::abs(y) > m_farHalfExtentCells) continue;
            if (m_farShownCells.count({x, y})) continue;
            bool covered = false;
            for (const auto& key : m_farShown)
                if (key.OverlapsCell(x, y)) { covered = true; break; }
            gaps += !covered;
        }
    return gaps;
}
}
