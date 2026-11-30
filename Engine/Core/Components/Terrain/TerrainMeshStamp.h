#pragma once

#include "Core/Components/Mesh/Mesh.h"
#include <glm/glm.hpp>
#include <memory>
#include <string>
#include <vector>

namespace Engine::Components
{
struct TerrainVolumeEdit;

// Stitched mesh stamps (.md/todo.md City stage 10c): a mesh volume edit with
// `stitch` set brings its own mesh (drawn and collided as it is: exact curbs,
// its own material and UVs), and the volume terrain makes way for it. Each
// terrain chunk is cut exactly along the stamp's footprint (its border seen
// from above, grown by the edit's band) and a strip is laid from that cut to
// the stamp's border, ramping from the terrain to the stamp's edge, so the
// two read as one continuous surface.
//
// The stamp's shape, from its mesh (cached per file):
//   * open mesh (a road piece: top, curbs, skirt): the border is its largest
//     loop of open edges (by area seen from above);
//   * closed mesh (a slab, a manhole block): the outline of its vertices seen
//     from above (convex hull); the strip then stays at the terrain's height
//     and the mesh's sides meet it.
// Only stamps without overhangs stitch cleanly (footprints are outlines seen
// from above).
struct TerrainStampShape
{
    bool open = false;
    // Mesh space, counter-clockwise seen from above (x, z). Points above one
    // another stay (the border running down a curb's face at a piece's end).
    std::vector<glm::vec3> border;
    glm::vec3 minimum{0.f}, maximum{0.f};   // the whole mesh
    // Cached by resolved path (thread-safe); null when the mesh cannot be
    // read or has no usable border.
    static std::shared_ptr<const TerrainStampShape> Get(const std::string& meshPath);
    // From triangles (three positions each); vertices are welded by position
    // first.
    static std::shared_ptr<TerrainStampShape> FromTriangles(const std::vector<glm::vec3>& positions);
};

// A stamp placed in a cell's space, ready to cut chunks.
struct TerrainStampCut
{
    // The placed border (inner edge of the strip).
    std::vector<glm::vec3> inner;
    // The footprint the terrain is cut along (x, z): the border grown by the
    // band, one point per border point.
    std::vector<glm::vec2> outer;
    // Closed stamps: the strip's inner edge takes the terrain's height.
    bool flat = false;
    glm::vec2 low{0.f}, high{0.f};   // the footprint's bounds (x, z)
    // Terrain triangles are cut only where their centre lies in this height
    // range (the stamp's own, grown by the band and a margin), so ground far
    // above or below (a cave under a road) is left whole.
    float yLow = 0.f, yHigh = 0.f;
};

// The cut for a stitched mesh edit (false: not one, or its shape is unknown).
bool PlaceTerrainStamp(const TerrainVolumeEdit& edit, TerrainStampCut& cut);

// The edit's placement as an object transform in the cell's space: position
// `edit.a`, turned edit.yaw degrees about y (Euler y, radians), scaled by
// edit.b.
glm::vec3 TerrainStampEulerRadians(const TerrainVolumeEdit& edit);

// Cuts a chunk's surface (cell space) along each stamp's footprint and adds
// the strips. All stamps are cut in one pass, so overlapping footprints act
// as one outline (the gap where two stamps' strips meet is closed). New
// vertices interpolate the attributes of the edge they lie on; strip vertices
// at a stamp's border are the terrain vertex across from them moved there
// (its normal kept: the strip shades as ground). Shared edges (chunk faces)
// are cut at the same points in both chunks, so the strips meet. `touched`
// (optional) receives every vertex of a cut triangle and every strip vertex
// (the caller keeps them from geomorphing). Returns whether anything changed.
bool StitchTerrainStamps(std::vector<Mesh::Vertex>& vertices, std::vector<uint32_t>& indices,
    const std::vector<TerrainStampCut>& cuts, std::vector<uint32_t>* touched = nullptr);
}
