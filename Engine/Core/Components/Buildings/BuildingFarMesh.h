#pragma once

#include "Core/Components/Mesh/Mesh.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace Engine::Components
{
class BuildingAssembly;

// A building's far meshes (HLOD): its shell (facades, corners, roofs, rooftop stair heads; no
// rooms, furniture or stair cores) merged into one mesh per level, as it looks from that level's
// distance, so a distant building is a few draws instead of hundreds of instanced parts. Real
// geometry, made coarser: opaque parts and blended glass are merged and simplified by vertex
// clustering (cells of `cluster` metres, kept apart by face direction so walls and floors stay
// flat), coloured per vertex from their materials (base colour times the texture's colour
// there; glass in `glassColour`); masked parts keep their own geometry and material. A building
// with an interior keeps its floor slabs and its clear glass (unsimplified, on its own
// material) in the levels below `floorLevels`, so its floors show through the windows as near
// it; never its furniture. Positions in the building's frame. The last level is the one distant
// cells draw.
struct BuildingFarMeshSettings
{
    struct Level
    {
        float sampleDistance = 200.f;   // each part shows the level it draws at this distance (m)
        float cluster = .15f;           // vertex clustering cell (m)
    };
    std::vector<Level> levels{{200.f, .5f}, {600.f, 1.5f}, {1500.f, 4.f}};
    glm::vec3 glassColour{.035f, .045f, .055f};   // linear: windows seen from afar (no rooms behind)
    // Levels below this show a building's floors through its clear glass (buildings with an
    // interior); the others merge the glass opaque in glassColour.
    int floorLevels = 2;
    // The facade shell (.md/building_impostor_plan.md, R4): one more level after `levels`, baked
    // only when enabled (existing caches keep their keys otherwise). Its bays are the kit's far
    // cards placed as the modules are (masked, on their own material); its walls the building's
    // outline per tier, exact (no clustering), in the kit's wall colour; behind the cards' window
    // holes a dark inner volume (the shadow proxy moved in by backingInset, in glassColour); the
    // rest (corners, crown, roof, roof props, overlays, bays without a card) as each part draws at
    // partsSample, clustered in cells of `cluster`. Glass parts stay out.
    struct Shell
    {
        bool enabled = false;
        float partsSample = 200.f;   // m: the distance level the non-card parts show
        float cluster = 1.f;         // m: their clustering cell
        float backingInset = .3f;    // m: the dark inner volume behind the window holes
    } shell;
};

struct BuildingFarMeshLevel
{
    // Opaque: vertex colours (Mesh::Vertex color), one material for every building.
    std::vector<Mesh::Vertex> vertices;
    std::vector<uint32_t> indices;
    // Blended or masked parts on their own materials, unsimplified.
    struct Surface
    {
        std::string material;
        std::vector<Mesh::Vertex> vertices;
        std::vector<uint32_t> indices;
    };
    std::vector<Surface> surfaces;
    size_t Triangles() const;
};

struct BuildingFarMesh
{
    // The settings' levels in order, then the facade shell when it is enabled.
    std::vector<BuildingFarMeshLevel> levels;
    glm::vec3 minimum{0.f}, maximum{0.f};   // building frame
    uint64_t sourceTriangles = 0;           // what the merged parts held before simplifying
};

// Bakes one (CPU only: meshes, materials and textures are read from their files and cached
// process-wide; safe from several threads). False with `error` when the kit cannot be read.
bool BakeBuildingFarMesh(const BuildingAssembly& building, const BuildingFarMeshSettings& settings,
    BuildingFarMesh& result, std::string& error);

// A hash of what a bake depends on in the building and the settings (its serialized fields,
// the levels): equal hashes bake equal meshes while the kits and assets are unchanged.
uint64_t BuildingFarMeshKey(const BuildingAssembly& building, const BuildingFarMeshSettings& settings);

// A cell's buildings' far meshes, stored together (BuildingFarMeshes' cache: one file per set
// of buildings, named by the hash of their keys). Vertices are stored compact (position,
// normal and colour in 20 bytes; kept surfaces with their UVs) and zlib-compressed.
struct BuildingFarMeshCell
{
    std::vector<uint64_t> keys;               // BuildingFarMeshKey of each building, sorted
    std::vector<BuildingFarMesh> buildings;   // in the same order
};
// A cell's file key from its buildings' keys, in any order (they are sorted: a cell's
// buildings are stored by key, so the runtime and an offline bake name it alike).
uint64_t BuildingFarMeshCellKey(std::vector<uint64_t> buildingKeys);
std::string BuildingFarMeshCellPath(const std::string& directory, uint64_t cellKey);
bool WriteBuildingFarMeshCell(const std::string& path, const BuildingFarMeshCell& cell);
bool ReadBuildingFarMeshCell(const std::string& path, BuildingFarMeshCell& cell);
}
