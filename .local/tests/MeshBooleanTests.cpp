// Mesh booleans, phase 4 (Engine/Editor/Core/Mesh/MeshBoolean through Manifold,
// and ObjectCombine's BooleanObjects): difference, union and intersect of
// boxes have the right volume, stay closed and keep normals facing out of
// the solid (a hole's walls included); faces keep their part's material (or
// the target's); an open operand fails by name; open parts that close up
// together make one solid; a mirrored part stays outward. Object level: the
// result is written and placed, the originals disabled.
// Writes Assets/Buildings/CityKitTest/BooleanTest (ignored).
#include "Engine/Editor/Core/Mesh/ObjectCombine.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/SceneSerializer.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <tuple>
#include <vector>

using Engine::Components::Material;
using Engine::Components::Mesh;
using Engine::Core::Object;
using Engine::Editor::BooleanMeshParts;
using Engine::Editor::MeshBooleanOperation;
using Engine::Editor::MeshBooleanOptions;
using Engine::Editor::MeshBooleanPart;
using Engine::Editor::MeshBooleanResult;
using Vertex = Mesh::Vertex;

namespace
{
int failures = 0, checks = 0;
void CheckAt(bool condition, const char* what, int line)
{
    ++checks;
    if (!condition) { ++failures; std::printf("FAILED (line %d): %s\n", line, what); }
}
#define Check(condition) CheckAt((condition), #condition, __LINE__)

const std::filesystem::path Assets = "Engine/Core/Assets";
const std::filesystem::path Folder = Assets / "Buildings/CityKitTest/BooleanTest";

glm::vec3 P(const Vertex& v) { return {v.pos[0], v.pos[1], v.pos[2]}; }
glm::vec3 N(const Vertex& v) { return {v.normal[0], v.normal[1], v.normal[2]}; }

struct Geometry { std::vector<Vertex> vertices; std::vector<uint32_t> indices; };

// An axis-aligned box, split at its corners (flat normals), faces outward.
// skip: a face (0..5) left out, -1 none; only: keep faces whose bit is set.
Geometry Box(glm::vec3 low, glm::vec3 high, int skip = -1, int only = 0x3f)
{
    Geometry g;
    const glm::vec3 normals[6] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    for (int face = 0; face < 6; ++face)
    {
        if (face == skip || !(only & (1 << face))) continue;
        const glm::vec3 n = normals[face];
        const int axis = face / 2;
        const int u = (axis + 1) % 3, w = (axis + 2) % 3;
        const auto base = static_cast<uint32_t>(g.vertices.size());
        for (int corner = 0; corner < 4; ++corner)
        {
            glm::vec3 p;
            p[axis] = n[axis] > 0.f ? high[axis] : low[axis];
            p[u] = (corner == 1 || corner == 2) ? high[u] : low[u];
            p[w] = (corner >= 2) ? high[w] : low[w];
            Vertex v{};
            for (int k = 0; k < 3; ++k) { v.pos[k] = p[k]; v.normal[k] = n[k]; }
            v.uv[0] = p[u]; v.uv[1] = p[w];
            v.tangent[u] = 1.f; v.tangent[3] = 1.f;
            for (int c = 0; c < 4; ++c) v.color[c] = 1.f;
            g.vertices.push_back(v);
        }
        uint32_t quad[6] = {0, 1, 2, 0, 2, 3};
        const glm::vec3 a = P(g.vertices[base]), b = P(g.vertices[base + 1]), c = P(g.vertices[base + 2]);
        if (glm::dot(glm::cross(b - a, c - a), n) < 0.f) { std::swap(quad[1], quad[2]); std::swap(quad[4], quad[5]); }
        for (const uint32_t corner : quad) g.indices.push_back(base + corner);
    }
    return g;
}

MeshBooleanPart Part(const Geometry& g, size_t operand, uint32_t material, glm::mat4 transform = glm::mat4(1.f))
{
    MeshBooleanPart part;
    part.vertices = &g.vertices;
    part.indices = &g.indices;
    part.operand = operand;
    part.material = material;
    part.transform = transform;
    return part;
}

double Volume(const MeshBooleanResult& result)
{
    double volume = 0.0;
    for (const auto& output : result.outputs)
        for (size_t t = 0; t + 2 < output.indices.size(); t += 3)
        {
            const glm::dvec3 a = P(output.vertices[output.indices[t]]), b = P(output.vertices[output.indices[t + 1]]),
                c = P(output.vertices[output.indices[t + 2]]);
            volume += glm::dot(a, glm::cross(b, c)) / 6.0;
        }
    return volume;
}

// Every edge, by position, borders exactly two faces (across all outputs) in
// opposite directions.
bool Closed(const MeshBooleanResult& result)
{
    using Key = std::tuple<long long, long long, long long>;
    const auto key = [](glm::vec3 p) {
        return Key(std::llround(p.x * 1.e4), std::llround(p.y * 1.e4), std::llround(p.z * 1.e4));
    };
    std::map<std::pair<Key, Key>, int> edges;
    for (const auto& output : result.outputs)
        for (size_t t = 0; t + 2 < output.indices.size(); t += 3)
            for (int e = 0; e < 3; ++e)
            {
                const Key a = key(P(output.vertices[output.indices[t + e]]));
                const Key b = key(P(output.vertices[output.indices[t + (e + 1) % 3]]));
                if (a == b) continue;
                ++edges[{a, b}];
            }
    for (const auto& [edge, count] : edges)
    {
        const auto back = edges.find({edge.second, edge.first});
        if (count != 1 || back == edges.end() || back->second != 1) return false;
    }
    return !edges.empty();
}

// Each triangle's vertex normals agree with its winding (out of the solid).
bool NormalsOut(const MeshBooleanResult& result)
{
    for (const auto& output : result.outputs)
        for (size_t t = 0; t + 2 < output.indices.size(); t += 3)
        {
            const Vertex& a = output.vertices[output.indices[t]];
            const Vertex& b = output.vertices[output.indices[t + 1]];
            const Vertex& c = output.vertices[output.indices[t + 2]];
            const glm::vec3 face = glm::cross(P(b) - P(a), P(c) - P(a));
            if (glm::length(face) < 1.e-8f) continue;
            for (const Vertex* v : {&a, &b, &c})
                if (glm::dot(glm::normalize(face), N(*v)) < .5f) return false;
        }
    return true;
}

const MeshBooleanResult::Output* OutputOf(const MeshBooleanResult& result, uint32_t material)
{
    for (const auto& output : result.outputs)
        if (output.material == material) return &output;
    return nullptr;
}

std::vector<Object*> MeshObjects(Object* root)
{
    std::vector<Object*> out;
    if (root->GetComponent<Mesh>()) out.push_back(root);
    for (auto* child : root->Children) for (auto* found : MeshObjects(child)) out.push_back(found);
    return out;
}
}

int main()
{
    Engine::Serialization::SceneSerializer::EnsureBuiltinsRegistered();
    const std::vector<std::string> names{ "Target", "Cutter" };
    const Geometry big = Box({0, 0, 0}, {2, 2, 2});
    const Geometry corner = Box({1, 1, 1}, {3, 3, 3});

    // Difference: a corner cut out of a 2 m cube.
    {
        const auto result = BooleanMeshParts({Part(big, 0, 0), Part(corner, 1, 1)}, MeshBooleanOperation::Difference, names);
        Check(result.ok);
        std::printf("difference: volume %.4f, %zu triangles, %zu outputs\n", Volume(result), result.triangles, result.outputs.size());
        Check(std::abs(Volume(result) - 7.0) < 1.e-3);
        Check(Closed(result));
        Check(NormalsOut(result));
        Check(result.outputs.size() == 2);
        // The notch's three walls come from the cutter: its material, normals facing into the notch.
        const auto* walls = OutputOf(result, 1);
        Check(walls && walls->indices.size() == 3 * 2 * 3);
        bool intoNotch = walls != nullptr;
        if (walls)
            for (const auto& v : walls->vertices)
                intoNotch &= glm::dot(N(v), glm::vec3(1.f)) > 0.f;   // +x, +y or +z: out of the solid, into the notch
        Check(intoNotch);

        MeshBooleanOptions options;
        options.cutFacesUseTargetMaterial = true;
        const auto single = BooleanMeshParts({Part(big, 0, 0), Part(corner, 1, 1)}, MeshBooleanOperation::Difference, names, options);
        Check(single.ok && single.outputs.size() == 1 && single.outputs[0].material == 0);
    }

    // A hole through: 8 - 2.
    {
        const Geometry drill = Box({.5f, -1.f, .5f}, {1.5f, 3.f, 1.5f});
        const auto result = BooleanMeshParts({Part(big, 0, 0), Part(drill, 1, 1)}, MeshBooleanOperation::Difference, names);
        Check(result.ok && std::abs(Volume(result) - 6.0) < 1.e-3 && Closed(result) && NormalsOut(result));
    }

    // Union and intersect.
    {
        const auto all = BooleanMeshParts({Part(big, 0, 0), Part(corner, 1, 1)}, MeshBooleanOperation::Union, names);
        Check(all.ok && std::abs(Volume(all) - 15.0) < 1.e-3 && Closed(all) && NormalsOut(all));
        const auto both = BooleanMeshParts({Part(big, 0, 0), Part(corner, 1, 1)}, MeshBooleanOperation::Intersect, names);
        Check(both.ok && std::abs(Volume(both) - 1.0) < 1.e-3 && Closed(both) && NormalsOut(both));
        const Geometry apart = Box({5, 5, 5}, {6, 6, 6});
        const auto none = BooleanMeshParts({Part(big, 0, 0), Part(apart, 1, 1)}, MeshBooleanOperation::Intersect, names);
        Check(!none.ok && !none.error.empty());
    }

    // An open target fails by name.
    {
        const Geometry open = Box({0, 0, 0}, {2, 2, 2}, 2);
        const auto result = BooleanMeshParts({Part(open, 0, 0), Part(corner, 1, 1)}, MeshBooleanOperation::Difference, names);
        std::printf("open: %s\n", result.error.c_str());
        Check(!result.ok && result.error.find("Target") != std::string::npos);
    }

    // Two open halves of one cube (three faces each) close up as one solid.
    {
        const Geometry halfA = Box({0, 0, 0}, {2, 2, 2}, -1, 0x15);   // +x, +y, +z
        const Geometry halfB = Box({0, 0, 0}, {2, 2, 2}, -1, 0x2a);   // -x, -y, -z
        const auto result = BooleanMeshParts({Part(halfA, 0, 0), Part(halfB, 0, 2), Part(corner, 1, 1)},
            MeshBooleanOperation::Difference, names);
        Check(result.ok && std::abs(Volume(result) - 7.0) < 1.e-3 && Closed(result));
        Check(OutputOf(result, 0) && OutputOf(result, 2));   // both halves' materials remain
    }

    // A mirrored part (negative scale) stays outward.
    {
        const glm::mat4 mirror = glm::scale(glm::mat4(1.f), glm::vec3(-1.f, 1.f, 1.f));
        const Geometry shifted = Box({-3, 1, 1}, {-1, 3, 3});   // mirrored: the 1..3 corner again
        const auto result = BooleanMeshParts({Part(big, 0, 0), Part(shifted, 1, 1, mirror)}, MeshBooleanOperation::Difference, names);
        Check(result.ok && std::abs(Volume(result) - 7.0) < 1.e-3 && NormalsOut(result));
    }

    // Object level: a cube with a slot cut, written and placed.
    {
        std::error_code error;
        std::filesystem::remove_all(Folder, error);
        Engine::Scene::Scene scene;
        const auto boxObject = [&](const std::string& name, const Geometry& g, glm::vec3 position, glm::vec3 colour) {
            Object* object = scene.AddObject(name);
            object->transform.position = position;
            auto vertices = g.vertices;
            auto indices = g.indices;
            object->AddComponent<Mesh>()->SetIndexedGeometry(std::move(vertices), std::move(indices));
            object->AddComponent<Material>()->diffuseColor = colour;
            return object;
        };
        Object* target = boxObject("Block", big, {10.f, 0.f, 0.f}, {.8f, .8f, .8f});
        Object* cutter = boxObject("Slot", Box({.5f, 1.f, -1.f}, {1.5f, 3.f, 3.f}), {10.f, 0.f, 0.f}, {1.f, 0.f, 0.f});
        Engine::Editor::ObjectBooleanSettings settings;
        settings.operation = MeshBooleanOperation::Difference;
        std::string report;
        Object* result = Engine::Editor::BooleanObjects(scene, {target, cutter}, settings, Folder, Assets, report);
        std::printf("%s\n", report.c_str());
        Check(result != nullptr);
        if (result)
        {
            Check(std::abs(result->transform.position.x - 10.0) < 1.e-5 && std::abs(result->transform.position.y) < 1.e-5);
            const auto meshes = MeshObjects(result);
            Check(meshes.size() == 2);   // block grey and slot red walls
            double volume = 0.0;
            for (auto* object : meshes)
            {
                const auto& vertices = object->GetComponent<Mesh>()->GetVertices();
                const auto& indices = object->GetComponent<Mesh>()->GetIndices();
                for (size_t t = 0; t + 2 < indices.size(); t += 3)
                    volume += glm::dot(glm::dvec3(P(vertices[indices[t]])),
                        glm::cross(glm::dvec3(P(vertices[indices[t + 1]])), glm::dvec3(P(vertices[indices[t + 2]])))) / 6.0;
                Check(object->GetComponent<Material>() != nullptr);
            }
            Check(std::abs(volume - 6.0) < 1.e-3);   // 8 - a 1 x 1 x 2 slot
            Check(!target->enabled && !cutter->enabled);
        }
        const auto problem = Engine::Editor::PreviewObjectBoolean({target});
        Check(!problem.problem.empty());
    }

    std::printf("MeshBoolean: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
