#pragma once
#include "Core/Components/Mesh/Mesh.h"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Mesh booleans (Tools > Mesh boolean; .md/todo.md "Editor modeling tools"
// phase 4): the geometry step, through the Manifold library. Operands are
// solids, each made of one or more parts (an object's meshes); the result is
// one vertex and index list per material, in the parts' common space.
//
// A part that is closed by itself is a solid of its own; the operand's other
// parts are welded together (coincident positions, vertices split at seams
// count as one) and must close up between them. An operand that is not closed
// fails with its name in the error.
namespace Engine::Editor
{
enum class MeshBooleanOperation : int
{
    Union = 0,       // everything
    Difference = 1,  // the first operand without the others
    Intersect = 2,   // only what every operand covers
};

struct MeshBooleanPart
{
    const std::vector<Engine::Components::Mesh::Vertex>* vertices = nullptr;
    const std::vector<uint32_t>* indices = nullptr;   // empty: a triangle list
    glm::mat4 transform{1.f};                         // into the result's space
    size_t operand = 0;                               // 0: the target
    uint32_t material = 0;                            // the output group its faces go to
};

struct MeshBooleanOptions
{
    // Faces a cutter leaves on the result (the walls of a hole) take the
    // target's material (the first part's) rather than the cutter's.
    bool cutFacesUseTargetMaterial = false;
};

struct MeshBooleanResult
{
    struct Output
    {
        uint32_t material = 0;
        std::vector<Engine::Components::Mesh::Vertex> vertices;
        std::vector<uint32_t> indices;
    };
    bool ok = false;
    std::string error;
    std::vector<Output> outputs;   // in the order the materials first appear in the parts
    size_t sourceTriangles = 0, triangles = 0, vertices = 0;
};

// operandNames: for errors ("<name> is not closed").
MeshBooleanResult BooleanMeshParts(const std::vector<MeshBooleanPart>& parts, MeshBooleanOperation operation,
    const std::vector<std::string>& operandNames, const MeshBooleanOptions& options = {});
}
