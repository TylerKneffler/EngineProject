#pragma once

#include "Core/Components/Terrain/Volume/TerrainVolume.h"
#include <array>
#include <memory>
#include <string>
#include <vector>

namespace Engine::Components
{
class Terrain;
struct TerrainStampShape;

// A shape added to or carved out of a volume terrain cell (a cave, an arch,
// an overhang): the edits the height field could not hold. Stored per cell,
// in the cell's space (TerrainManager: <cellDataDirectory>/<x>_<z>.volumeedit),
// and applied in order after the ground, each blended in over
// `blend` metres. An edit belongs to the cell holding its centre; the cells
// around it read it too, so it may cross into them but not past them (less
// than a cell across).
// A mesh's signed distance (negative inside) on a regular grid in the mesh's
// own space, baked once per mesh file (TerrainMeshDistance::Get) for mesh
// volume edits. The mesh should be closed (inside and outside are told apart
// by ray crossings); distances are exact within a few grid cells of the
// surface and clamped to that band beyond it.
struct TerrainMeshDistance
{
    glm::vec3 minimum{0.f}, maximum{0.f};   // the grid's corners (mesh space)
    glm::ivec3 size{0};                     // samples per axis
    float cell = 1.f;                       // metres between samples
    float band = 1.f;                       // distances are exact within this
    std::vector<float> distances;           // x fastest, then y, then z
    // Trilinear distance at a point in mesh space; outside the grid, the
    // distance to the grid plus the band.
    float Sample(const glm::vec3& p) const;
    // Baked on first use (thread-safe, cached by resolved path); null when the
    // mesh cannot be read or has no triangles.
    static std::shared_ptr<const TerrainMeshDistance> Get(const std::string& meshPath);
    // Bakes from triangles (positions, three per triangle), `samples` along
    // the longest side.
    static std::shared_ptr<TerrainMeshDistance> Bake(const std::vector<glm::vec3>& triangles, int samples = 48);
};

struct TerrainVolumeEdit
{
    enum class Shape { Sphere, Box, Capsule, Mesh };
    Shape shape = Shape::Sphere;
    bool subtract = true;          // carve out (else add rock)
    // Sphere: centre a. Capsule: from a to b. Box: centre a, half extents b,
    // turned `yaw` degrees about y, its edges rounded by `radius`. Mesh: the
    // mesh's origin at a, turned `yaw` degrees about y, scaled by b per axis
    // (`meshPath`, Assets-relative; its baked distance in `meshDistance`).
    glm::vec3 a{0.f}, b{0.f};
    float radius = 1.f;
    float yaw = 0.f;
    float blend = 1.f;
    // Volume terrain detail (1, 2 or 4): near the camera, chunks this edit
    // reaches are sampled this many times finer than the volume's spacing
    // (VolumeTerrain::detailDistance), so sharp, small shapes (a curb, a
    // manhole rim, a slab edge) keep their form instead of rounding over a
    // whole sample. 1: the volume's own spacing.
    int detail = 1;
    // Only marks the detail area: the ground is left as it is (a road's
    // carved trail, painted heights), sampled finer there.
    bool detailOnly = false;
    std::string meshPath;
    std::shared_ptr<const TerrainMeshDistance> meshDistance;   // resolved on first use
    // Mesh: merged into the terrain (TerrainMeshStamp.h, todo.md City 10c).
    // The mesh itself is drawn and collided (with `materialPath`, or else the
    // .material beside the mesh), the volume terrain is cut along its
    // footprint and joined to its border by a strip `band` metres wide. An
    // open mesh (a road piece) then leaves the density alone; a closed one
    // still adds or carves its shape there (distant levels, picking).
    bool stitch = false;
    float band = 1.f;
    std::string materialPath;
    std::shared_ptr<const TerrainStampShape> stampShape;        // resolved with the mesh

    // Signed distance to the shape, negative inside.
    float Distance(const glm::vec3& p) const;
    // Bounds of what the edit can change (the shape plus its blend).
    glm::vec3 Minimum() const;
    glm::vec3 Maximum() const;
    // Moved by `offset` (another cell's space).
    TerrainVolumeEdit Shifted(const glm::vec3& offset) const;
    // Resolves meshDistance (and stampShape when stitched) for a Mesh edit
    // (false: the mesh cannot be read).
    bool ResolveMesh();
    // Whether the edit changes the density (detail-only edits and stitched
    // open meshes do not).
    bool ChangesDensity() const;
    // A stitched mesh, ready to draw and cut the terrain.
    bool Stitched() const { return shape == Shape::Mesh && stitch && stampShape != nullptr; }
};
// A .volumeedit file: one edit per line, '#' starts a comment.
//   add|subtract|detail sphere  x y z  radius  blend
//   add|subtract|detail capsule ax ay az  bx by bz  radius  blend
//   add|subtract|detail box     x y z  hx hy hz  yaw  rounding  blend
//   add|subtract|detail mesh    "path"  x y z  yaw  sx sy sz  blend
// optionally followed by `detail N` (N = 1, 2 or 4; a `detail` line defaults
// to 2) and, for meshes, `stitch BAND` (merge the mesh into the terrain, a
// strip BAND metres wide) and `material "path"`. `detail` lines only mark
// finer sampling; they leave the ground.
// A missing file is an empty list (true); a malformed line fails.
bool LoadTerrainVolumeEdits(const std::string& path, std::vector<TerrainVolumeEdit>& edits);
bool SaveTerrainVolumeEdits(const std::string& path, const std::vector<TerrainVolumeEdit>& edits);

// What BuildTerrainVolume reads from a terrain: a copy, so a worker thread
// can build while the component lives on.
struct TerrainVolumeInput
{
    int cellsX = 0, cellsY = 0;
    float cellWidth = 1.f, cellDepth = 1.f;
    std::vector<float> heights;
    // The eight neighbours' heights (same grid), index (dz + 1) * 3 + dx + 1;
    // empty where unknown, and the border repeats there. The volume reads
    // past the cell's edge (its margin), so coarse levels follow the real
    // ground across the border and neighbouring cells agree there.
    std::array<std::vector<float>, 9> neighbourHeights;
    std::vector<TerrainVolumeEdit> edits;
    static TerrainVolumeInput From(const Terrain& terrain);
};
std::shared_ptr<TerrainVolume> BuildTerrainVolume(const TerrainVolumeInput& input,
    float spacing = 1.f, float band = 8.f);

// The density BuildTerrainVolume samples, at any point of the cell and of a
// margin `reach` metres past its edges: the ground from the heights (the
// neighbours' past the edges), then the edits that change the density, each
// within its bounds grown by `editPad` metres. BuildTerrainVolume applies an
// edit to every sample of a storage chunk it reaches; an edit changes the
// density past its bounds only away from the surface (in the air for rock,
// deep in the ground for carving), so with a pad of two of the volume's
// samples both agree wherever a surface crossing reads them. Detail chunks
// (VolumeTerrain::detailDistance) sample it finer than the volume's spacing.
// Thread-safe to read.
class TerrainDensityField
{
public:
    TerrainDensityField(const TerrainVolumeInput& input, float reach, float editPad = 0.f);
    bool Valid() const { return m_valid; }
    // Signed density in metres (positive inside the ground), unclamped.
    float At(const glm::vec3& position) const;
    // Whether an edit that changes the density reaches the box.
    bool EditsReach(const glm::vec3& low, const glm::vec3& high) const;
private:
    std::vector<float> m_heights;
    int m_wideX = 0, m_wideY = 0;
    float m_cellWidth = 1.f, m_cellDepth = 1.f, m_shiftX = 0.f, m_shiftZ = 0.f;
    std::vector<TerrainVolumeEdit> m_edits;
    std::vector<glm::vec3> m_lows, m_highs;   // each edit's bounds
    glm::vec3 m_editLow{0.f}, m_editHigh{0.f};
    bool m_valid = false;
};

// A height-field terrain cell as a density volume (volume terrain stage 3,
// .md/todo.md), the runtime twin of tools/terrain_volume.py:
//   * ground: (height - y) times the surface normal's y, so the density is
//     close to the distance to the ground on slopes too;
//   * then the edits (caves, arches; rock shapes are in the heights, written
//     there by the stamp brushes).
// The grid covers the cell at `spacing` metres, plus a margin past each edge
// that is read but not meshed (TerrainVolume::interiorFirst), from the
// lowest height less `band` to the highest height plus `band`.
// Only chunks near the surface are computed; chunks wholly above or below it
// are uniform (TerrainVolume's sparse storage). Densities are clamped to
// +-band.
std::shared_ptr<TerrainVolume> BuildTerrainVolume(const Terrain& terrain,
    float spacing = 1.f, float band = 8.f);
}
