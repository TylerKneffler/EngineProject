#pragma once

#include "Core/Components/Mesh/Mesh.h"
#include <glm/glm.hpp>
#include <cstdint>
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
    // Flat stamps: the strip's inner edge never lies lower than this (a building seated in a
    // slope: the ground meets its walls at its own height, never under the ground floor).
    float flatFloor = -1e30f;
    // With `fill`: the fill is dug this far under the border's lowest point (a building's
    // basement, or a little to seat it in the ground): walls from the border down and a
    // floor there, in place of the fill at the border (.md/buildings_notes.md "Seated").
    float pitDepth = 0.f;
    glm::vec2 low{0.f}, high{0.f};   // the footprint's bounds (x, z)
    // Terrain triangles are cut only where their centre lies in this height
    // range (the stamp's own, grown by the band and a margin), so ground far
    // above or below (a cave under a road) is left whole.
    float yLow = 0.f, yHigh = 0.f;
    // The terrain fills the border itself (FillTerrainStampInteriors), so the
    // ground stays closed where the stamp's mesh is not drawn (curbs past
    // their view distance).
    bool fill = false;
    // Filled in the collision chunks only (VolumeTerrain): near leaves leave the
    // drawn ground open inside. A building's pad: under its floor and inside its
    // base course it is never seen, and the fill was a quarter of the triangles a
    // pad adds to a near leaf (.md/buildings_notes.md "Ground pads").
    bool fillCollisionOnly = false;
    // The border is two rows of equal length, the second running back (a
    // curb's road side, then its sidewalk side): filled as a strip of quads
    // pairing point i with point n - 1 - i (a long or curved border), not a fan.
    bool fillStrip = false;
};

// A cut from any border loop (3D, either winding; made counter-clockwise),
// grown by `band` (at least 2 cm), its height range the border's grown by a
// margin. False with fewer than three points or no area.
bool MakeTerrainStampCut(std::vector<glm::vec3> border, float band, bool flat, TerrainStampCut& cut);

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

// After StitchTerrainStamps: closes the border of each cut with `fill` set
// (a fan over its points, wound as the surface's triangles are), its
// vertices taking the attributes of the nearest surface vertex and a face
// normal. Added vertices go to `touched`. With `clipLow`/`clipHigh` (x, z)
// the fill is clipped to that rectangle (a chunk's or tile's own square, so
// neighbours sharing a cut each fill their part once). Returns the
// triangles added.
size_t FillTerrainStampInteriors(std::vector<Mesh::Vertex>& vertices, std::vector<uint32_t>& indices,
    const std::vector<TerrainStampCut>& cuts, std::vector<uint32_t>* touched = nullptr,
    const glm::vec2* clipLow = nullptr, const glm::vec2* clipHigh = nullptr);

// The ground stitched stamps cover (todo.md City 10c step 6): each stamp's
// border seen from above (TerrainStampCut::inner in x, z: the area under its
// mesh) and its height range, in one space (a TerrainManager's). Grass and
// placement brushes keep off it unless set to grow there (GrassField::
// growOnStamps, BrushPlacement::onStamps: overgrowth on purpose). The band
// between the border and the cut is not covered: it is the terrain's own
// ground ramping up to the stamp (shaded as ground), where plants growing to
// the kerb read as the edge of the pavement. Immutable; a bin grid over the
// footprints keeps queries cheap with many stamps.
class TerrainStampFootprints
{
public:
    struct Footprint
    {
        std::vector<glm::vec2> outline;   // counter-clockwise, x, z
        glm::vec2 low{0.f}, high{0.f};    // the outline's bounds
        float yLow = 0.f, yHigh = 0.f;    // heights it covers (TerrainStampCut::yLow, yHigh)
    };
    // The footprint of a stamp's cut, moved by `offset` (a cell's corner).
    static Footprint FromCut(const TerrainStampCut& cut, const glm::vec3& offset = glm::vec3(0.f));
    static std::shared_ptr<const TerrainStampFootprints> Build(std::vector<Footprint> footprints);

    bool Empty() const { return m_footprints.empty(); }
    // Changes with the footprints (0 when empty): consumers rebuild on it.
    uint64_t Signature() const { return m_signature; }
    const std::vector<Footprint>& Footprints() const { return m_footprints; }
    // Whether a point lies under a stamp: inside its outline, or less than
    // `clearance` metres outside it, at a height in its range.
    bool Covers(const glm::vec3& point, float clearance = 0.f) const;

private:
    std::vector<Footprint> m_footprints;
    glm::vec2 m_origin{0.f};
    float m_binSize = 8.f;
    int m_binsX = 0, m_binsZ = 0;
    std::vector<uint32_t> m_binStart, m_binList;
    uint64_t m_signature = 0;
};
}
