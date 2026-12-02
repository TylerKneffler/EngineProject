#include "Engine/Editor/Core/Mesh/MeshCombine.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>

namespace Engine::Editor
{
namespace
{
using Vertex = Engine::Components::Mesh::Vertex;

glm::vec3 Normalized(const glm::vec3& value, const glm::vec3& fallback)
{
    const float length = glm::length(value);
    return length > 1.e-8f ? value / length : fallback;
}

// The part's vertex in the result's space.
Vertex Transformed(const Vertex& source, const glm::mat4& transform,
    const glm::mat3& normalMatrix, float handedness)
{
    Vertex vertex = source;
    const glm::vec3 position = glm::vec3(transform *
        glm::vec4(source.pos[0], source.pos[1], source.pos[2], 1.f));
    const glm::vec3 normal = Normalized(normalMatrix *
        glm::vec3(source.normal[0], source.normal[1], source.normal[2]), glm::vec3(0.f, 1.f, 0.f));
    const glm::vec3 tangent = Normalized(glm::mat3(transform) *
        glm::vec3(source.tangent[0], source.tangent[1], source.tangent[2]), glm::vec3(1.f, 0.f, 0.f));
    for (int axis = 0; axis < 3; ++axis)
    {
        vertex.pos[axis] = position[axis];
        vertex.normal[axis] = normal[axis];
        vertex.tangent[axis] = tangent[axis];
    }
    vertex.tangent[3] = source.tangent[3] * handedness;
    return vertex;
}

bool Near(const float* a, const float* b, int count, float tolerance)
{
    for (int i = 0; i < count; ++i)
        if (std::abs(a[i] - b[i]) > tolerance) return false;
    return true;
}

// Everything but the position matches (the position is matched by distance).
bool SameAttributes(const Vertex& a, const Vertex& b)
{
    const glm::vec3 na(a.normal[0], a.normal[1], a.normal[2]);
    const glm::vec3 nb(b.normal[0], b.normal[1], b.normal[2]);
    return glm::dot(na, nb) > .9995f &&
        Near(a.uv, b.uv, 2, 1.e-5f) && Near(a.uv1, b.uv1, 2, 1.e-5f) &&
        Near(a.color, b.color, 4, 1.e-4f) && Near(a.tangent, b.tangent, 4, 1.e-3f) &&
        Near(a.joints0, b.joints0, 4, 0.f) && Near(a.weights0, b.weights0, 4, 1.e-5f) &&
        Near(a.joints1, b.joints1, 4, 0.f) && Near(a.weights1, b.weights1, 4, 1.e-5f) &&
        Near(&a.uvChannels[0][0], &b.uvChannels[0][0], 20, 1.e-5f);
}

struct CellKey
{
    int64_t x, y, z;
    bool operator==(const CellKey& other) const { return x == other.x && y == other.y && z == other.z; }
};
struct CellHash
{
    size_t operator()(const CellKey& key) const
    {
        return static_cast<size_t>((key.x * 73856093) ^ (key.y * 19349663) ^ (key.z * 83492791));
    }
};

CellKey Cell(const float* position, float size)
{
    return {static_cast<int64_t>(std::floor(position[0] / size)),
        static_cast<int64_t>(std::floor(position[1] / size)),
        static_cast<int64_t>(std::floor(position[2] / size))};
}

// Merges vertices within `distance` whose other attributes match; returns the
// old -> new index map and fills `welded`.
std::vector<uint32_t> Weld(const std::vector<Vertex>& vertices, float distance,
    std::vector<Vertex>& welded)
{
    const float cellSize = std::max(distance, 1.e-6f) * 2.f;
    std::unordered_map<CellKey, std::vector<uint32_t>, CellHash> cells;
    std::vector<uint32_t> remap(vertices.size());
    welded.clear();
    welded.reserve(vertices.size());
    for (size_t index = 0; index < vertices.size(); ++index)
    {
        const Vertex& vertex = vertices[index];
        const CellKey home = Cell(vertex.pos, cellSize);
        uint32_t found = UINT32_MAX;
        for (int64_t dx = -1; dx <= 1 && found == UINT32_MAX; ++dx)
            for (int64_t dy = -1; dy <= 1 && found == UINT32_MAX; ++dy)
                for (int64_t dz = -1; dz <= 1 && found == UINT32_MAX; ++dz)
                {
                    const auto cell = cells.find({home.x + dx, home.y + dy, home.z + dz});
                    if (cell == cells.end()) continue;
                    for (const uint32_t candidate : cell->second)
                        if (Near(welded[candidate].pos, vertex.pos, 3, distance) &&
                            SameAttributes(welded[candidate], vertex))
                        { found = candidate; break; }
                }
        if (found == UINT32_MAX)
        {
            found = static_cast<uint32_t>(welded.size());
            welded.push_back(vertex);
            cells[home].push_back(found);
        }
        remap[index] = found;
    }
    return remap;
}

// A triangle's corners, quantized and sorted: equal for coincident triangles
// whatever their winding or vertex order.
std::array<int64_t, 9> TriangleKey(const std::vector<Vertex>& vertices, const uint32_t* corners, float grid)
{
    std::array<std::array<int64_t, 3>, 3> points{};
    for (int corner = 0; corner < 3; ++corner)
        for (int axis = 0; axis < 3; ++axis)
            points[corner][axis] = static_cast<int64_t>(std::llround(vertices[corners[corner]].pos[axis] / grid));
    std::sort(points.begin(), points.end());
    std::array<int64_t, 9> key{};
    for (int corner = 0; corner < 3; ++corner)
        for (int axis = 0; axis < 3; ++axis)
            key[corner * 3 + axis] = points[corner][axis];
    return key;
}

struct TriangleKeyHash
{
    template<size_t Size>
    size_t operator()(const std::array<int64_t, Size>& key) const
    {
        size_t hash = 1469598103934665603ull;
        for (const int64_t value : key) { hash ^= static_cast<size_t>(value); hash *= 1099511628211ull; }
        return hash;
    }
};

glm::vec3 FaceNormal(const std::vector<Vertex>& vertices, const uint32_t* corners)
{
    const glm::vec3 a(vertices[corners[0]].pos[0], vertices[corners[0]].pos[1], vertices[corners[0]].pos[2]);
    const glm::vec3 b(vertices[corners[1]].pos[0], vertices[corners[1]].pos[1], vertices[corners[1]].pos[2]);
    const glm::vec3 c(vertices[corners[2]].pos[0], vertices[corners[2]].pos[1], vertices[corners[2]].pos[2]);
    return Normalized(glm::cross(b - a, c - a), glm::vec3(0.f));
}
}

MeshCombineResult CombineMeshParts(const std::vector<MeshCombinePart>& parts,
    const MeshCombineOptions& options)
{
    MeshCombineResult result;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    for (const MeshCombinePart& part : parts)
    {
        if (!part.vertices || part.vertices->empty()) continue;
        const auto& source = *part.vertices;
        const glm::mat3 linear(part.transform);
        const float determinant = glm::determinant(linear);
        if (!std::isfinite(determinant) || std::abs(determinant) < 1.e-12f) continue;
        const glm::mat3 normalMatrix = glm::transpose(glm::inverse(linear));
        // A mirrored part turns its triangles inside out: flip the winding back.
        const bool mirrored = determinant < 0.f;
        const auto base = static_cast<uint32_t>(vertices.size());
        for (const Vertex& vertex : source)
            vertices.push_back(Transformed(vertex, part.transform, normalMatrix, mirrored ? -1.f : 1.f));
        const size_t triangleCount = part.indices && !part.indices->empty()
            ? part.indices->size() / 3 : source.size() / 3;
        for (size_t triangle = 0; triangle < triangleCount; ++triangle)
        {
            uint32_t corners[3];
            for (int corner = 0; corner < 3; ++corner)
                corners[corner] = part.indices && !part.indices->empty()
                    ? (*part.indices)[triangle * 3 + corner] : static_cast<uint32_t>(triangle * 3 + corner);
            if (corners[0] >= source.size() || corners[1] >= source.size() || corners[2] >= source.size())
                continue;
            if (mirrored) std::swap(corners[1], corners[2]);
            for (const uint32_t corner : corners) indices.push_back(base + corner);
        }
        result.sourceVertices += source.size();
        result.sourceTriangles += triangleCount;
    }

    // Weld, then drop triangles that collapsed.
    if (options.weldVertices)
    {
        std::vector<Vertex> welded;
        const auto remap = Weld(vertices, std::max(options.weldDistance, 0.f), welded);
        for (uint32_t& index : indices) index = remap[index];
        result.weldedVertices = vertices.size() - welded.size();
        vertices = std::move(welded);
    }
    std::vector<uint32_t> kept;
    kept.reserve(indices.size());
    for (size_t triangle = 0; triangle + 2 < indices.size(); triangle += 3)
    {
        const uint32_t* corners = &indices[triangle];
        if (corners[0] == corners[1] || corners[1] == corners[2] || corners[0] == corners[2] ||
            glm::length(FaceNormal(vertices, corners)) < .5f)
        { ++result.degenerateTriangles; continue; }
        kept.insert(kept.end(), corners, corners + 3);
    }
    indices = std::move(kept);

    // Hidden faces: two coincident triangles facing each other's backs.
    if (options.removeHiddenFaces)
    {
        const float grid = std::max(options.weldDistance, 1.e-5f);
        std::unordered_map<std::array<int64_t, 9>, std::vector<size_t>, TriangleKeyHash> byKey;
        const size_t triangleCount = indices.size() / 3;
        for (size_t triangle = 0; triangle < triangleCount; ++triangle)
            byKey[TriangleKey(vertices, &indices[triangle * 3], grid)].push_back(triangle);
        std::vector<bool> removed(triangleCount, false);
        for (auto& [key, triangles] : byKey)
            for (size_t i = 0; i < triangles.size(); ++i)
            {
                if (removed[triangles[i]]) continue;
                const glm::vec3 normal = FaceNormal(vertices, &indices[triangles[i] * 3]);
                for (size_t j = i + 1; j < triangles.size(); ++j)
                    if (!removed[triangles[j]] &&
                        glm::dot(normal, FaceNormal(vertices, &indices[triangles[j] * 3])) < -.99f)
                    {
                        removed[triangles[i]] = removed[triangles[j]] = true;
                        result.hiddenTriangles += 2;
                        break;
                    }
            }
        // Quads: two coplanar triangles sharing an edge, keyed by their four
        // corners, so opposite quads split along other diagonals match too.
        using EdgeKey = std::array<int64_t, 6>;
        struct EdgeHash
        {
            size_t operator()(const EdgeKey& key) const
            {
                size_t hash = 1469598103934665603ull;
                for (const int64_t value : key) { hash ^= static_cast<size_t>(value); hash *= 1099511628211ull; }
                return hash;
            }
        };
        const auto point = [&](uint32_t index) {
            return std::array<int64_t, 3>{
                static_cast<int64_t>(std::llround(vertices[index].pos[0] / grid)),
                static_cast<int64_t>(std::llround(vertices[index].pos[1] / grid)),
                static_cast<int64_t>(std::llround(vertices[index].pos[2] / grid))};
        };
        std::unordered_map<EdgeKey, std::vector<size_t>, EdgeHash> byEdge;
        for (size_t triangle = 0; triangle < triangleCount; ++triangle)
        {
            if (removed[triangle]) continue;
            for (int edge = 0; edge < 3; ++edge)
            {
                auto a = point(indices[triangle * 3 + edge]), b = point(indices[triangle * 3 + (edge + 1) % 3]);
                if (b < a) std::swap(a, b);
                byEdge[{a[0], a[1], a[2], b[0], b[1], b[2]}].push_back(triangle);
            }
        }
        struct Quad { size_t first, second; glm::vec3 normal; };
        std::unordered_map<std::array<int64_t, 12>, std::vector<Quad>, TriangleKeyHash> quads;
        for (const auto& [edge, triangles] : byEdge)
        {
            if (triangles.size() != 2) continue;
            const size_t first = std::min(triangles[0], triangles[1]), second = std::max(triangles[0], triangles[1]);
            const glm::vec3 normal = FaceNormal(vertices, &indices[first * 3]);
            if (glm::dot(normal, FaceNormal(vertices, &indices[second * 3])) < .999f) continue;
            std::vector<std::array<int64_t, 3>> corners;
            for (const size_t triangle : {first, second})
                for (int corner = 0; corner < 3; ++corner)
                {
                    const auto p = point(indices[triangle * 3 + corner]);
                    if (std::find(corners.begin(), corners.end(), p) == corners.end()) corners.push_back(p);
                }
            if (corners.size() != 4) continue;
            std::sort(corners.begin(), corners.end());
            std::array<int64_t, 12> key{};
            for (int corner = 0; corner < 4; ++corner)
                for (int axis = 0; axis < 3; ++axis) key[corner * 3 + axis] = corners[corner][axis];
            quads[key].push_back({first, second, normal});
        }
        for (auto& [key, list] : quads)
            for (size_t i = 0; i < list.size(); ++i)
            {
                const Quad& a = list[i];
                if (removed[a.first] || removed[a.second]) continue;
                for (size_t j = i + 1; j < list.size(); ++j)
                {
                    const Quad& b = list[j];
                    if (removed[b.first] || removed[b.second] || glm::dot(a.normal, b.normal) > -.99f) continue;
                    removed[a.first] = removed[a.second] = removed[b.first] = removed[b.second] = true;
                    result.hiddenTriangles += 4;
                    break;
                }
            }
        if (result.hiddenTriangles)
        {
            std::vector<uint32_t> visible;
            visible.reserve(indices.size());
            for (size_t triangle = 0; triangle < triangleCount; ++triangle)
                if (!removed[triangle])
                    visible.insert(visible.end(), &indices[triangle * 3], &indices[triangle * 3] + 3);
            indices = std::move(visible);
        }
    }

    // Keep only the vertices the triangles use, in first-use order.
    std::vector<uint32_t> compact(vertices.size(), UINT32_MAX);
    result.vertices.reserve(vertices.size());
    result.indices.reserve(indices.size());
    for (const uint32_t index : indices)
    {
        if (compact[index] == UINT32_MAX)
        {
            compact[index] = static_cast<uint32_t>(result.vertices.size());
            result.vertices.push_back(vertices[index]);
        }
        result.indices.push_back(compact[index]);
    }
    return result;
}
}
