// Decal (Engine/Core/Components/Decals/Decal.h): the CPU clipping core and the
// saved settings. Build: cmake --build --preset devoptimized --target DecalTests
#include "Core/Components/Decals/Decal.h"
#include <glm/gtc/matrix_transform.hpp>
#include <cmath>
#include <cstdio>
#include <vector>

using Engine::Components::Decal;
using Vertex = Engine::Components::Mesh::Vertex;

namespace
{
int failures = 0;
void Check(bool condition, const char* what)
{
    if (!condition) { std::printf("FAIL: %s\n", what); ++failures; }
}

// A square of side `size` centred on `centre`, spanned by u and v, facing u x v.
void Square(std::vector<Decal::Triangle>& out, glm::vec3 centre, glm::vec3 u, glm::vec3 v, float size)
{
    const glm::vec3 n = glm::normalize(glm::cross(u, v));
    const float h = size * .5f;
    const glm::vec3 a = centre - u * h - v * h, b = centre + u * h - v * h;
    const glm::vec3 c = centre + u * h + v * h, d = centre - u * h + v * h;
    out.push_back({{a, b, c}, n});
    out.push_back({{a, c, d}, n});
}

float Area(const std::vector<Vertex>& vertices, const glm::mat4& world)
{
    float area = 0.f;
    for (size_t i = 0; i + 2 < vertices.size(); i += 3)
    {
        glm::vec3 p[3];
        for (int k = 0; k < 3; ++k)
            p[k] = glm::vec3(world * glm::vec4(vertices[i + k].pos[0], vertices[i + k].pos[1], vertices[i + k].pos[2], 1.f));
        area += .5f * glm::length(glm::cross(p[1] - p[0], p[2] - p[0]));
    }
    return area;
}

bool Near(float a, float b, float tolerance = 1e-3f) { return std::abs(a - b) <= tolerance; }
}

int main()
{
    // A wall facing +Z, larger than the decal: exactly the decal's square is painted.
    {
        Decal decal;
        decal.width = 1.f; decal.height = .5f; decal.depth = .5f; decal.surfaceOffset = .01f;
        std::vector<Decal::Triangle> wall;
        Square(wall, {0, 0, 0}, {1, 0, 0}, {0, 1, 0}, 4.f);
        std::vector<Vertex> vertices;
        const size_t count = decal.BuildFromTriangles(wall, glm::mat4(1.f), vertices);
        Check(count > 0, "wall: triangles painted");
        Check(Near(Area(vertices, glm::mat4(1.f)), .5f), "wall: painted area is width x height");
        bool uvInside = true, lifted = true, topIsV0 = false, rightIsU1 = false;
        for (const auto& v : vertices)
        {
            uvInside = uvInside && v.uv[0] >= -1e-4f && v.uv[0] <= 1.0001f && v.uv[1] >= -1e-4f && v.uv[1] <= 1.0001f;
            lifted = lifted && Near(v.pos[2], .01f, 1e-4f) && Near(v.normal[2], 1.f, 1e-4f);
            if (Near(v.pos[1], .25f) && Near(v.uv[1], 0.f)) topIsV0 = true;
            // Seen from +Z in the engine's left-handed space, local -X is on the right.
            if (Near(v.pos[0], -.5f) && Near(v.uv[0], 1.f)) rightIsU1 = true;
        }
        Check(uvInside, "wall: UVs inside 0..1");
        Check(lifted, "wall: lifted by the offset, normal along +Z");
        Check(topIsV0, "wall: image top (v = 0) at +Y");
        Check(rightIsU1, "wall: image right (u = 1) at -X");
        // Winding kept: the clipped triangles turn the same way as the source.
        const glm::vec3 turn = glm::cross(glm::vec3(vertices[1].pos[0], vertices[1].pos[1], vertices[1].pos[2]) -
            glm::vec3(vertices[0].pos[0], vertices[0].pos[1], vertices[0].pos[2]),
            glm::vec3(vertices[2].pos[0], vertices[2].pos[1], vertices[2].pos[2]) -
            glm::vec3(vertices[0].pos[0], vertices[0].pos[1], vertices[0].pos[2]));
        Check(turn.z > 0.f, "wall: winding kept");
    }
    // A wall facing away, a wall out of the box's depth, and one nearly edge-on: nothing.
    {
        Decal decal;
        std::vector<Decal::Triangle> away, far, edgeOn;
        Square(away, {0, 0, 0}, {0, 1, 0}, {1, 0, 0}, 4.f);
        Square(far, {0, 0, .3f}, {1, 0, 0}, {0, 1, 0}, 4.f);
        Square(edgeOn, {0, 0, 0}, {1, 0, 0}, glm::normalize(glm::vec3(0, .1f, 1.f)), 4.f);
        std::vector<Vertex> vertices;
        Check(decal.BuildFromTriangles(away, glm::mat4(1.f), vertices) == 0, "facing away: nothing");
        Check(decal.BuildFromTriangles(far, glm::mat4(1.f), vertices) == 0, "outside depth: nothing");
        Check(decal.BuildFromTriangles(edgeOn, glm::mat4(1.f), vertices) == 0, "edge-on (84 deg): nothing");
        decal.maximumAngle = 89.f;
        Check(decal.BuildFromTriangles(edgeOn, glm::mat4(1.f), vertices) > 0, "edge-on with 89 deg: painted");
    }
    // A decal tilted 45 degrees over a corner (floor and wall): it folds onto both.
    {
        Decal decal;
        decal.width = 1.f; decal.height = 1.f; decal.depth = 2.f; decal.surfaceOffset = 0.f;
        std::vector<Decal::Triangle> corner;
        Square(corner, {0, 0, 2.f}, {1, 0, 0}, {0, 0, -1}, 4.f);   // floor y = 0 facing +Y (x by -z)
        Square(corner, {0, 2.f, 0}, {1, 0, 0}, {0, 1, 0}, 4.f);    // wall z = 0 facing +Z
        const glm::mat4 world = glm::rotate(glm::mat4(1.f), glm::radians(-45.f), glm::vec3(1, 0, 0));
        std::vector<Vertex> vertices;
        decal.BuildFromTriangles(corner, world, vertices);
        float floorArea = 0.f, wallArea = 0.f;
        for (size_t i = 0; i + 2 < vertices.size(); i += 3)
        {
            std::vector<Vertex> one(vertices.begin() + i, vertices.begin() + i + 3);
            const glm::vec3 normal = glm::mat3(world) * glm::vec3(one[0].normal[0], one[0].normal[1], one[0].normal[2]);
            (normal.y > .9f ? floorArea : wallArea) += Area(one, world);
        }
        Check(Near(floorArea, .7071f) && Near(wallArea, .7071f), "corner: folds onto floor and wall");
    }
    // Moved and turned with the surface: the same painted area.
    {
        Decal decal;
        decal.width = 2.f; decal.height = 1.f;
        glm::mat4 world = glm::translate(glm::mat4(1.f), {10.f, 3.f, -7.f});
        world = glm::rotate(world, glm::radians(30.f), glm::normalize(glm::vec3(1, 2, 0)));
        std::vector<Decal::Triangle> wall;
        Square(wall, glm::vec3(world[3]), glm::vec3(world[0]), glm::vec3(world[1]), 6.f);
        std::vector<Vertex> vertices;
        decal.BuildFromTriangles(wall, world, vertices);
        Check(Near(Area(vertices, world), 2.f), "turned: painted area is width x height");
    }
    // Saved settings round-trip.
    {
        Decal decal;
        decal.image = "Engine/Core/Assets/Textures/test.png";
        decal.tint = {.2f, .4f, .6f}; decal.opacity = .7f; decal.width = 2.5f; decal.height = 1.25f;
        decal.depth = .3f; decal.surfaceOffset = .02f; decal.maximumAngle = 70.f;
        decal.projectOnTerrain = false; decal.targetObjectName = "Wall"; decal.terrainSpacing = .5f;
        Decal loaded;
        loaded.Deserialize(decal.Serialize());
        Check(loaded.image == decal.image && loaded.tint == decal.tint && loaded.opacity == decal.opacity &&
            loaded.width == decal.width && loaded.height == decal.height && loaded.depth == decal.depth &&
            loaded.surfaceOffset == decal.surfaceOffset && loaded.maximumAngle == decal.maximumAngle &&
            !loaded.projectOnTerrain && loaded.targetObjectName == "Wall" && loaded.terrainSpacing == .5f,
            "settings round-trip");
    }
    std::printf(failures ? "DecalTests: %d failure(s)\n" : "DecalTests: all passed\n", failures);
    return failures ? 1 : 0;
}
