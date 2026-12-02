#pragma once
#include "Core/Components/Mesh/Mesh.h"
#include <glm/glm.hpp>
#include <cstddef>
#include <cstdint>
#include <vector>

// Combine objects into one mesh (Hierarchy | Combine Into Mesh, EditorState::
// CombineSelection): the geometry step. Parts are baked into one vertex and
// index list in the result's space; the editor groups parts by material first
// (one result mesh per material) and runs this once per group and LOD level.
namespace Engine::Editor
{
struct MeshCombineOptions
{
    // Merge vertices whose position (within weldDistance) and every other
    // attribute match: shared corners of touching parts become one vertex,
    // nothing visible changes.
    bool weldVertices = true;
    float weldDistance = 0.0005f;   // m
    // Remove pairs of coincident, opposite-facing triangles (faces hidden
    // between parts that touch, such as two modules' shared walls).
    bool removeHiddenFaces = true;
};

struct MeshCombinePart
{
    const std::vector<Engine::Components::Mesh::Vertex>* vertices = nullptr;
    // Empty: the vertices are a triangle list.
    const std::vector<uint32_t>* indices = nullptr;
    // Into the result's space (part world matrix relative to the pivot).
    glm::mat4 transform{1.f};
};

struct MeshCombineResult
{
    std::vector<Engine::Components::Mesh::Vertex> vertices;
    std::vector<uint32_t> indices;
    size_t sourceVertices = 0, sourceTriangles = 0;
    size_t weldedVertices = 0, hiddenTriangles = 0, degenerateTriangles = 0;
};

MeshCombineResult CombineMeshParts(const std::vector<MeshCombinePart>& parts,
    const MeshCombineOptions& options = {});
}
