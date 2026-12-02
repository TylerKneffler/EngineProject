// Combine into mesh (Engine/Editor/Core/Mesh/MeshCombine): transforms, welding,
// hidden faces between touching parts, mirrored parts' winding.
#include "Engine/Editor/Core/Mesh/MeshCombine.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <cstdio>
#include <vector>

using Engine::Editor::CombineMeshParts;
using Engine::Editor::MeshCombineOptions;
using Engine::Editor::MeshCombinePart;
using Vertex = Engine::Components::Mesh::Vertex;

namespace
{
int failures = 0, checks = 0;
void Check(bool condition, const char* what)
{
    ++checks;
    if (!condition) { ++failures; std::printf("FAILED: %s\n", what); }
}

// A unit cube on [0,1]^3: 4 vertices a face (its normal, uv), two triangles each.
void Cube(std::vector<Vertex>& vertices, std::vector<uint32_t>& indices)
{
    const float faces[6][4][3] = {
        {{1,0,0},{1,1,0},{1,1,1},{1,0,1}}, {{0,0,1},{0,1,1},{0,1,0},{0,0,0}},
        {{0,1,0},{0,1,1},{1,1,1},{1,1,0}}, {{0,0,1},{0,0,0},{1,0,0},{1,0,1}},
        {{0,0,1},{1,0,1},{1,1,1},{0,1,1}}, {{1,0,0},{0,0,0},{0,1,0},{1,1,0}}};
    const float normals[6][3] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    for (int face = 0; face < 6; ++face)
    {
        const auto base = static_cast<uint32_t>(vertices.size());
        for (int corner = 0; corner < 4; ++corner)
        {
            Vertex vertex{};
            for (int axis = 0; axis < 3; ++axis)
            {
                vertex.pos[axis] = faces[face][corner][axis];
                vertex.normal[axis] = normals[face][axis];
            }
            vertex.uv[0] = corner == 1 || corner == 2 ? 1.f : 0.f;
            vertex.uv[1] = corner >= 2 ? 1.f : 0.f;
            vertex.tangent[0] = 1.f; vertex.tangent[3] = 1.f;
            vertices.push_back(vertex);
        }
        for (const uint32_t corner : {0u, 1u, 2u, 0u, 2u, 3u}) indices.push_back(base + corner);
    }
}

glm::vec3 Position(const Vertex& v) { return {v.pos[0], v.pos[1], v.pos[2]}; }
glm::vec3 Normal(const Vertex& v) { return {v.normal[0], v.normal[1], v.normal[2]}; }

// +1 when every triangle's winding agrees with its vertex normals, -1 when
// every one disagrees, 0 when mixed.
int WindingAgreement(const std::vector<Vertex>& vertices, const std::vector<uint32_t>& indices)
{
    int agree = 0, disagree = 0;
    for (size_t t = 0; t + 2 < indices.size(); t += 3)
    {
        const glm::vec3 a = Position(vertices[indices[t]]), b = Position(vertices[indices[t + 1]]),
            c = Position(vertices[indices[t + 2]]);
        (glm::dot(glm::cross(b - a, c - a), Normal(vertices[indices[t]])) > 0.f ? agree : disagree)++;
    }
    return disagree == 0 ? 1 : agree == 0 ? -1 : 0;
}
}

int main()
{
    std::vector<Vertex> cube;
    std::vector<uint32_t> cubeIndices;
    Cube(cube, cubeIndices);
    const int sourceWinding = WindingAgreement(cube, cubeIndices);
    Check(sourceWinding != 0, "the test cube winds consistently");

    // Two cubes apart: nothing welds or hides; the second is moved.
    {
        MeshCombinePart a{&cube, &cubeIndices, glm::mat4(1.f)};
        MeshCombinePart b{&cube, &cubeIndices, glm::translate(glm::mat4(1.f), glm::vec3(5.f, 0.f, 0.f))};
        const auto result = CombineMeshParts({a, b});
        Check(result.indices.size() == 2 * cubeIndices.size(), "apart: all triangles kept");
        Check(result.vertices.size() == 48, "apart: 24 corners (face-split) per cube");
        Check(result.hiddenTriangles == 0 && result.weldedVertices == 0, "apart: nothing welded or hidden");
        float maxX = -1.e9f;
        for (const auto& v : result.vertices) maxX = std::max(maxX, v.pos[0]);
        Check(std::abs(maxX - 6.f) < 1.e-5f, "apart: second cube moved to x 5..6");
        Check(WindingAgreement(result.vertices, result.indices) == sourceWinding, "apart: winding kept");
    }
    // Two cubes sharing the face x = 1: its two copies face each other and go.
    {
        MeshCombinePart a{&cube, &cubeIndices, glm::mat4(1.f)};
        MeshCombinePart b{&cube, &cubeIndices, glm::translate(glm::mat4(1.f), glm::vec3(1.f, 0.f, 0.f))};
        const auto result = CombineMeshParts({a, b});
        Check(result.hiddenTriangles == 4, "touching: the shared face's 4 triangles removed");
        Check(result.indices.size() == 2 * cubeIndices.size() - 12, "touching: 20 triangles left");
        MeshCombineOptions keep;
        keep.removeHiddenFaces = false;
        Check(CombineMeshParts({a, b}, keep).indices.size() == 2 * cubeIndices.size(),
            "touching, hidden faces kept when asked");
    }
    // A mirrored part keeps its outward winding and normals.
    {
        MeshCombinePart mirrored{&cube, &cubeIndices, glm::scale(glm::mat4(1.f), glm::vec3(-1.f, 1.f, 1.f))};
        const auto result = CombineMeshParts({mirrored});
        Check(WindingAgreement(result.vertices, result.indices) == sourceWinding, "mirrored: winding flipped back");
        bool outward = true;
        for (const auto& v : result.vertices)
        {
            const glm::vec3 centre(-.5f, .5f, .5f);
            if (glm::dot(Normal(v), Position(v) - centre) <= 0.f) outward = false;
        }
        Check(outward, "mirrored: normals still point out");
    }
    // Rotation turns the normals; non-uniform scale keeps them perpendicular.
    {
        const glm::mat4 rotate = glm::rotate(glm::mat4(1.f), glm::radians(90.f), glm::vec3(0.f, 1.f, 0.f));
        const auto result = CombineMeshParts({{&cube, &cubeIndices, rotate * glm::scale(glm::mat4(1.f), glm::vec3(3.f, 1.f, 1.f))}});
        bool unit = true;
        for (const auto& v : result.vertices) unit &= std::abs(glm::length(Normal(v)) - 1.f) < 1.e-4f;
        Check(unit, "scaled: normals stay unit length");
        Check(WindingAgreement(result.vertices, result.indices) == sourceWinding, "rotated: winding kept");
    }
    // Welding: an identical copy welds fully (and then hides nothing: same
    // facing); a copy with other uvs does not weld.
    {
        MeshCombineOptions weldOnly;
        weldOnly.removeHiddenFaces = false;
        const auto same = CombineMeshParts({{&cube, &cubeIndices}, {&cube, &cubeIndices}}, weldOnly);
        Check(same.vertices.size() == 24 && same.weldedVertices == 24, "identical copy welds onto the first");
        auto other = cube;
        for (auto& v : other) v.uv[0] += .5f;
        const auto different = CombineMeshParts({{&cube, &cubeIndices}, {&other, &cubeIndices}}, weldOnly);
        Check(different.vertices.size() == 48, "a copy with other uvs keeps its vertices");
        // Unindexed input is a triangle list.
        std::vector<Vertex> list;
        for (const uint32_t index : cubeIndices) list.push_back(cube[index]);
        const auto fromList = CombineMeshParts({{&list, nullptr}});
        Check(fromList.indices.size() == cubeIndices.size() && fromList.vertices.size() == 24,
            "triangle list welds back to 24 corners");
    }
    std::printf("MeshCombine: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
