#include "Editor/Core/Mesh/MeshEditGeometry.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <map>
#include <functional>
#include <numeric>
#include <unordered_set>
#include <glm/gtc/matrix_transform.hpp>
#include <utility>
#include <glm/glm.hpp>

namespace Engine::Editor
{
namespace
{
using Edge = std::pair<uint32_t, uint32_t>;
Edge SortedEdge(uint32_t a, uint32_t b)
{ return std::minmax(a, b); }

std::vector<Edge> Edges(const std::vector<uint32_t>& indices)
{
    std::set<Edge> unique;
    for (size_t i = 0; i + 2 < indices.size(); i += 3)
    {
        unique.insert(SortedEdge(indices[i], indices[i + 1]));
        unique.insert(SortedEdge(indices[i + 1], indices[i + 2]));
        unique.insert(SortedEdge(indices[i + 2], indices[i]));
    }
    return { unique.begin(), unique.end() };
}

glm::vec3 Position(const MeshEditGeometry::Vertex& v)
{ return { v.pos[0], v.pos[1], v.pos[2] }; }

void SetPosition(MeshEditGeometry::Vertex& v, glm::vec3 p)
{ v.pos[0] = p.x; v.pos[1] = p.y; v.pos[2] = p.z; }

MeshEditGeometry::Vertex Blend(const MeshEditGeometry::Vertex& a,
    const MeshEditGeometry::Vertex& b, float fraction)
{
    MeshEditGeometry::Vertex result = a;
    const auto blend = [fraction](float* destination, const float* other,
        size_t count)
    {
        for (size_t i = 0; i < count; ++i)
            destination[i] += (other[i] - destination[i]) * fraction;
    };
    blend(result.pos, b.pos, 3);
    blend(result.normal, b.normal, 3);
    blend(result.uv, b.uv, 2);
    blend(result.tangent, b.tangent, 4);
    blend(result.uv1, b.uv1, 2);
    blend(result.color, b.color, 4);
    const glm::vec3 normal(result.normal[0], result.normal[1], result.normal[2]);
    if (glm::dot(normal, normal) > 1e-12f)
    {
        const glm::vec3 unit = glm::normalize(normal);
        result.normal[0] = unit.x;
        result.normal[1] = unit.y;
        result.normal[2] = unit.z;
    }
    // A midpoint can have a different joint palette on either endpoint.
    // Preserve a valid influence set until weight painting handles remapping.
    return result;
}
}

MeshEditGeometry MeshEditGeometry::FromMesh(const Engine::Components::Mesh& mesh)
{
    MeshEditGeometry result{ mesh.GetVertices(), mesh.GetIndices() };
    if (result.indices.empty())
    {
        result.indices.reserve(result.vertices.size());
        for (uint32_t i = 0; i < result.vertices.size(); ++i)
            result.indices.push_back(i);
    }
    return result;
}

uint32_t MeshEditGeometry::EdgeCount() const
{ return static_cast<uint32_t>(Edges(indices).size()); }

std::vector<std::pair<uint32_t, uint32_t>> MeshEditGeometry::EdgeList() const
{ return Edges(indices); }

std::vector<std::pair<uint32_t, uint32_t>>
MeshEditGeometry::EdgeListFromIndices(const std::vector<uint32_t>& indices)
{ return Edges(indices); }

std::pair<uint32_t, uint32_t> MeshEditGeometry::EdgeAt(uint32_t edge) const
{
    const auto edges = Edges(indices);
    return edge < edges.size() ? edges[edge] : Edge{};
}

std::vector<uint32_t> MeshEditGeometry::SelectionVertices(int mode,
    const std::vector<uint32_t>& selected) const
{
    std::vector<uint32_t> ids;
    ids.reserve(selected.size() * (mode == 2 ? 3u : 2u));
    std::unordered_set<uint32_t> seen;
    const auto add = [&](uint32_t id)
    { if (seen.insert(id).second) ids.push_back(id); };
    const auto edges = mode == 1 ? Edges(indices) : std::vector<Edge>{};
    for (uint32_t id : selected)
    {
        if (mode == 0 && id < vertices.size()) add(id);
        else if (mode == 1 && id < edges.size())
        { add(edges[id].first); add(edges[id].second); }
        else if (mode == 2 && id < FaceCount())
            for (int corner = 0; corner < 3; ++corner)
                add(indices[id * 3 + corner]);
    }
    return ids;
}

bool MeshEditGeometry::TransformSelection(int mode,
    const std::vector<uint32_t>& selected,
    const std::array<float, 3>& translation,
    const std::array<float, 3>& rotation,
    const std::array<float, 3>& scale, int pivotMode,
    const std::array<float, 3>& customPivot, float snapStep,
    float rotationSnap, float scaleSnap, const SoftSelection* soft)
{
    const auto ids = SelectionVertices(mode, selected);
    if (ids.empty()) return false;
    for (float value : translation) if (!std::isfinite(value)) return false;
    for (float value : rotation) if (!std::isfinite(value)) return false;
    for (float value : scale) if (!std::isfinite(value) || value <= 0.f) return false;
    glm::vec3 pivot{};
    if (pivotMode == 3) pivot = { customPivot[0], customPivot[1], customPivot[2] };
    else if (pivotMode == 0)
    {
        for (uint32_t id : ids) pivot += Position(vertices[id]);
        pivot /= static_cast<float>(ids.size());
    }
    else if (pivotMode == 1)
    {
        glm::vec3 low(INFINITY), high(-INFINITY);
        for (uint32_t id : ids)
        { low = glm::min(low, Position(vertices[id])); high = glm::max(high, Position(vertices[id])); }
        pivot = (low + high) * .5f;
    }
    glm::vec3 move(translation[0], translation[1], translation[2]);
    if (std::isfinite(snapStep) && snapStep > 0.f)
        for (int axis = 0; axis < 3; ++axis)
            move[axis] = std::round(move[axis] / snapStep) * snapStep;
    glm::mat4 turn(1.f);
    for (int axis = 0; axis < 3; ++axis)
    {
        glm::vec3 basis{}; basis[axis] = 1.f;
        float angle = rotation[axis];
        if (std::isfinite(rotationSnap) && rotationSnap > 0.f)
            angle = std::round(angle / rotationSnap) * rotationSnap;
        turn = glm::rotate(turn, glm::radians(angle), basis);
    }
    glm::vec3 sizing(scale[0], scale[1], scale[2]);
    if (std::isfinite(scaleSnap) && scaleSnap > 0.f)
        for (int axis = 0; axis < 3; ++axis)
            sizing[axis] = 1.f + std::round((sizing[axis] - 1.f) /
                scaleSnap) * scaleSnap;
    if (sizing.x <= 0.f || sizing.y <= 0.f || sizing.z <= 0.f) return false;
    const auto moved = [&](const glm::vec3& position)
    {
        const glm::vec3 p = (position - pivot) * sizing;
        return pivot + glm::vec3(turn * glm::vec4(p, 1.f)) + move;
    };
    if (!soft || (soft->radius <= 0.f && soft->symmetryAxis < 0))
    {
        for (uint32_t id : ids) SetPosition(vertices[id], moved(Position(vertices[id])));
        return true;
    }
    // Soft selection: each vertex moves by its weight; symmetry: each moved
    // vertex's mirror image moves mirrored (by the same weight, unless it
    // moves more on its own).
    std::map<uint32_t, float> weight;
    std::map<uint32_t, glm::vec3> target;
    for (const auto& [id, w] : SoftWeights(mode, selected, *soft))
    {
        const glm::vec3 p = Position(vertices[id]);
        weight[id] = w;
        target[id] = p + (moved(p) - p) * w;
    }
    if (soft->symmetryAxis >= 0 && soft->symmetryAxis < 3)
    {
        const int axis = soft->symmetryAxis;
        const auto mirror = [axis](glm::vec3 p) { p[axis] = -p[axis]; return p; };
        std::map<std::array<int64_t, 3>, std::vector<uint32_t>> byPosition;
        const auto key = [](const glm::vec3& p) {
            return std::array<int64_t, 3>{ std::llround(p.x * 1.e4), std::llround(p.y * 1.e4),
                std::llround(p.z * 1.e4) };
        };
        for (uint32_t id = 0; id < vertices.size(); ++id) byPosition[key(Position(vertices[id]))].push_back(id);
        const auto sources = weight;
        for (const auto& [id, w] : sources)
        {
            const glm::vec3 p = Position(vertices[id]);
            if (std::abs(p[axis]) < 1.e-5f) continue;   // on the plane: its own image
            const auto found = byPosition.find(key(mirror(p)));
            if (found == byPosition.end()) continue;
            for (uint32_t image : found->second)
            {
                if (weight.count(image) && weight[image] >= w) continue;
                const glm::vec3 q = Position(vertices[image]);
                weight[image] = w;
                target[image] = q + (mirror(moved(mirror(q))) - q) * w;
            }
        }
    }
    for (const auto& [id, position] : target) SetPosition(vertices[id], position);
    return true;
}

bool MeshEditGeometry::DeleteSelection(int mode, const std::vector<uint32_t>& selected)
{
    if (selected.empty()) return false;
    const auto edges = mode == 1 ? Edges(indices) : std::vector<Edge>{};
    std::set<uint32_t> ids(selected.begin(), selected.end());
    std::set<Edge> selectedEdgeKeys;
    if (mode == 1)
        for (uint32_t id : ids)
            if (id < edges.size()) selectedEdgeKeys.insert(edges[id]);
    std::vector<uint32_t> output;
    for (uint32_t face = 0; face < FaceCount(); ++face)
    {
        const uint32_t* t = indices.data() + face * 3;
        bool erase = mode == 2 && ids.count(face);
        if (mode == 0)
            erase = ids.count(t[0]) || ids.count(t[1]) || ids.count(t[2]);
        if (mode == 1)
            erase = selectedEdgeKeys.count(SortedEdge(t[0], t[1])) ||
                selectedEdgeKeys.count(SortedEdge(t[1], t[2])) ||
                selectedEdgeKeys.count(SortedEdge(t[2], t[0]));
        if (!erase) output.insert(output.end(), t, t + 3);
    }
    if (output.empty() || output.size() == indices.size()) return false;
    indices = std::move(output);
    return true;
}

bool MeshEditGeometry::DuplicateFaces(const std::vector<uint32_t>& faces,
    const std::array<float, 3>& offset)
{
    if (faces.empty()) return false;
    for (float value : offset) if (!std::isfinite(value)) return false;
    const uint32_t count = FaceCount();
    for (uint32_t face : faces) if (face >= count) return false;
    std::map<uint32_t, uint32_t> copies;
    for (uint32_t face : std::set<uint32_t>(faces.begin(), faces.end()))
        for (int corner = 0; corner < 3; ++corner)
        {
            uint32_t source = indices[face * 3 + corner];
            if (!copies.count(source))
            {
                copies[source] = static_cast<uint32_t>(vertices.size());
                vertices.push_back(vertices[source]);
                SetPosition(vertices.back(), Position(vertices.back()) +
                    glm::vec3(offset[0], offset[1], offset[2]));
            }
            indices.push_back(copies[source]);
        }
    return true;
}

bool MeshEditGeometry::WeldVertices(const std::vector<uint32_t>& selected)
{
    std::set<uint32_t> ids(selected.begin(), selected.end());
    if (ids.size() < 2 || *ids.rbegin() >= vertices.size()) return false;
    glm::vec3 center{};
    for (uint32_t id : ids) center += Position(vertices[id]);
    center /= static_cast<float>(ids.size());
    const uint32_t target = *ids.begin();
    std::vector<uint32_t> output;
    for (size_t i = 0; i < indices.size(); i += 3)
    {
        std::array<uint32_t, 3> t{ indices[i], indices[i + 1], indices[i + 2] };
        for (uint32_t& id : t) if (ids.count(id)) id = target;
        if (t[0] != t[1] && t[1] != t[2] && t[2] != t[0])
            output.insert(output.end(), t.begin(), t.end());
    }
    if (output.empty()) return false;
    SetPosition(vertices[target], center);
    indices = std::move(output);
    return true;
}

bool MeshEditGeometry::FillBoundary(const std::vector<uint32_t>& selectedEdges)
{
    const auto edges = Edges(indices);
    std::map<Edge, int> incidence;
    for (size_t i = 0; i < indices.size(); i += 3)
        for (int j = 0; j < 3; ++j)
            ++incidence[SortedEdge(indices[i + j], indices[i + (j + 1) % 3])];
    std::map<uint32_t, std::vector<uint32_t>> adjacency;
    for (uint32_t id : std::set<uint32_t>(selectedEdges.begin(), selectedEdges.end()))
    {
        if (id >= edges.size() || incidence[edges[id]] != 1) return false;
        const auto [a, b] = edges[id];
        adjacency[a].push_back(b); adjacency[b].push_back(a);
    }
    if (adjacency.size() < 3) return false;
    for (const auto& [id, neighbors] : adjacency)
        if (neighbors.size() != 2) return false;
    std::vector<uint32_t> loop{ adjacency.begin()->first };
    uint32_t previous = UINT32_MAX, current = loop.front();
    do
    {
        const auto& neighbors = adjacency[current];
        uint32_t next = neighbors[0] == previous ? neighbors[1] : neighbors[0];
        previous = current; current = next;
        if (current != loop.front()) loop.push_back(current);
        if (loop.size() > adjacency.size()) return false;
    } while (current != loop.front());
    if (loop.size() != adjacency.size()) return false;
    // Follow the winding opposite to the existing face at the first edge.
    for (size_t i = 0; i < indices.size(); i += 3)
        for (int j = 0; j < 3; ++j)
            if (indices[i + j] == loop[0] && indices[i + (j + 1) % 3] == loop[1])
            { std::reverse(loop.begin(), loop.end()); i = indices.size(); break; }
    const glm::vec3 origin = Position(vertices[loop[0]]);
    glm::vec3 normal{};
    for (size_t i = 1; i + 1 < loop.size(); ++i)
        normal += glm::cross(Position(vertices[loop[i]]) - origin,
            Position(vertices[loop[i + 1]]) - origin);
    if (glm::length(normal) < 1e-6f) return false;
    normal = glm::normalize(normal);
    for (uint32_t id : loop)
        if (std::abs(glm::dot(Position(vertices[id]) - origin, normal)) > 1e-3f)
            return false;
    for (size_t i = 0; i < loop.size(); ++i)
    {
        const glm::vec3 a = Position(vertices[loop[i]]);
        const glm::vec3 b = Position(vertices[loop[(i + 1) % loop.size()]]);
        const glm::vec3 c = Position(vertices[loop[(i + 2) % loop.size()]]);
        if (glm::dot(glm::cross(b - a, c - b), normal) <= 1e-6f) return false;
    }
    for (size_t i = 1; i + 1 < loop.size(); ++i)
        indices.insert(indices.end(), { loop[0], loop[i], loop[i + 1] });
    return true;
}

bool MeshEditGeometry::BridgeBoundaries(const std::vector<uint32_t>& selectedEdges)
{
    const auto edges = Edges(indices);
    std::map<Edge, int> incidence;
    for (size_t i = 0; i < indices.size(); i += 3)
        for (int j = 0; j < 3; ++j)
            ++incidence[SortedEdge(indices[i + j], indices[i + (j + 1) % 3])];
    std::map<uint32_t, std::vector<uint32_t>> adjacency;
    for (uint32_t id : std::set<uint32_t>(selectedEdges.begin(), selectedEdges.end()))
    {
        if (id >= edges.size() || incidence[edges[id]] != 1) return false;
        auto [a, b] = edges[id];
        adjacency[a].push_back(b); adjacency[b].push_back(a);
    }
    for (const auto& [id, neighbors] : adjacency)
        if (neighbors.size() != 2) return false;
    std::vector<std::vector<uint32_t>> loops;
    std::set<uint32_t> visited;
    for (const auto& [start, neighbors] : adjacency)
    {
        if (visited.count(start)) continue;
        std::vector<uint32_t> loop{ start };
        uint32_t previous = UINT32_MAX, current = start;
        do
        {
            visited.insert(current);
            const auto& adjacent = adjacency[current];
            uint32_t next = adjacent[0] == previous ? adjacent[1] : adjacent[0];
            previous = current; current = next;
            if (current != start) loop.push_back(current);
            if (loop.size() > adjacency.size()) return false;
        } while (current != start);
        loops.push_back(std::move(loop));
    }
    if (loops.size() != 2 || loops[0].size() < 3 ||
        loops[0].size() != loops[1].size()) return false;
    auto& a = loops[0]; auto& b = loops[1];
    const auto followsFace = [&](const std::vector<uint32_t>& loop)
    {
        for (size_t i = 0; i < indices.size(); i += 3)
            for (int j = 0; j < 3; ++j)
                if (indices[i + j] == loop[0] &&
                    indices[i + (j + 1) % 3] == loop[1]) return true;
        return false;
    };
    if (followsFace(a)) std::reverse(a.begin(), a.end());
    if (!followsFace(b)) std::reverse(b.begin(), b.end());
    float best = INFINITY; size_t offset = 0;
    for (size_t shift = 0; shift < b.size(); ++shift)
        {
            float score = 0.f;
            for (size_t i = 0; i < a.size(); ++i)
            {
                size_t j = (shift + i) % b.size();
                glm::vec3 delta = Position(vertices[a[i]]) - Position(vertices[b[j]]);
                score += glm::dot(delta, delta);
            }
            if (score < best) { best = score; offset = shift; }
        }
    std::vector<uint32_t> aligned;
    for (size_t i = 0; i < b.size(); ++i)
        aligned.push_back(b[(offset + i) % b.size()]);
    for (size_t i = 0; i < a.size(); ++i)
    {
        size_t next = (i + 1) % a.size();
        indices.insert(indices.end(), { a[i], a[next], aligned[next],
            a[i], aligned[next], aligned[i] });
    }
    return true;
}

bool MeshEditGeometry::BevelEdge(uint32_t edge, float width)
{
    const auto edges = Edges(indices);
    if (edge >= edges.size() || !std::isfinite(width) || width <= 0.f || width >= .5f)
        return false;
    const auto [a, b] = edges[edge];
    std::vector<uint32_t> incident;
    for (uint32_t face = 0; face < FaceCount(); ++face)
    {
        const uint32_t* t = indices.data() + face * 3;
        if (std::find(t, t + 3, a) != t + 3 &&
            std::find(t, t + 3, b) != t + 3) incident.push_back(face);
    }
    if (incident.size() != 2) return false;
    std::array<uint32_t, 4> inset{};
    for (size_t side = 0; side < 2; ++side)
    {
        const uint32_t* t = indices.data() + incident[side] * 3;
        uint32_t c = *std::find_if(t, t + 3,
            [a, b](uint32_t id) { return id != a && id != b; });
        if (glm::length(glm::cross(Position(vertices[b]) - Position(vertices[a]),
            Position(vertices[c]) - Position(vertices[a]))) < 1e-6f) return false;
        inset[side * 2] = static_cast<uint32_t>(vertices.size());
        vertices.push_back(Blend(vertices[a], vertices[c], width));
        inset[side * 2 + 1] = static_cast<uint32_t>(vertices.size());
        vertices.push_back(Blend(vertices[b], vertices[c], width));
        for (int j = 0; j < 3; ++j)
            if (indices[incident[side] * 3 + j] == a)
                indices[incident[side] * 3 + j] = inset[side * 2];
            else if (indices[incident[side] * 3 + j] == b)
                indices[incident[side] * 3 + j] = inset[side * 2 + 1];
    }
    indices.insert(indices.end(), { inset[0], inset[1], inset[3],
        inset[0], inset[3], inset[2] });
    return true;
}

bool MeshEditGeometry::LoopCut(uint32_t edge)
{
    const auto edges = Edges(indices);
    if (edge >= edges.size()) return false;
    const auto target = edges[edge];
    std::map<Edge, std::vector<uint32_t>> edgeFaces;
    for (uint32_t face = 0; face < FaceCount(); ++face)
        for (int j = 0; j < 3; ++j)
            edgeFaces[SortedEdge(indices[face * 3 + j],
                indices[face * 3 + (j + 1) % 3])].push_back(face);
    const uint32_t incidentFaces = static_cast<uint32_t>(
        edgeFaces[target].size());
    if (incidentFaces == 2)
    {
        // Interior strip edges are resolved from a boundary end. Accept only
        // when the resulting cut actually inserts a midpoint on this edge.
        const glm::vec3 center = (Position(vertices[target.first]) +
            Position(vertices[target.second])) * .5f;
        const uint32_t* first = indices.data() + edgeFaces[target][0] * 3;
        const uint32_t other = *std::find_if(first, first + 3,
            [&](uint32_t id) { return id != target.first &&
                id != target.second; });
        const glm::vec3 edgeDirection = glm::normalize(
            Position(vertices[target.second]) - Position(vertices[target.first]));
        const glm::vec3 planeNormal = glm::normalize(glm::cross(
            Position(vertices[target.second]) - Position(vertices[target.first]),
            Position(vertices[other]) - Position(vertices[target.first])));
        const float targetLength = glm::length(
            Position(vertices[target.second]) - Position(vertices[target.first]));
        if (!std::isfinite(targetLength) || targetLength < 1e-6f ||
            !std::isfinite(planeNormal.x)) return false;
        for (uint32_t candidate = 0; candidate < edges.size(); ++candidate)
        {
            if (edgeFaces[edges[candidate]].size() != 1) continue;
            const auto [a, b] = edges[candidate];
            const glm::vec3 direction = Position(vertices[b]) -
                Position(vertices[a]);
            const float length = glm::length(direction);
            if (length < 1e-6f ||
                std::abs(glm::dot(direction / length, edgeDirection)) < .95f)
                continue;
            const glm::vec3 offset =
                (Position(vertices[a]) + Position(vertices[b])) * .5f - center;
            if (std::abs(glm::dot(offset, planeNormal)) > 1e-3f ||
                std::abs(glm::dot(offset, edgeDirection)) >
                    1.5f * std::max(targetLength, length)) continue;
            MeshEditGeometry attempt = *this;
            if (!attempt.LoopCut(candidate)) continue;
            for (size_t id = vertices.size(); id < attempt.vertices.size(); ++id)
                if (glm::length(Position(attempt.vertices[id]) - center) < 1e-5f)
                { *this = std::move(attempt); return true; }
        }
        return false;
    }
    if (incidentFaces != 1) return false;
    struct Quad { uint32_t u, v, right, left, first, second; };
    std::vector<Quad> strip;
    std::set<uint32_t> used;
    Edge front = edges[edge];
    for (;;)
    {
        const auto [a, b] = front;
        uint32_t face = UINT32_MAX, opposite = UINT32_MAX;
        for (uint32_t i : edgeFaces[front])
        {
            if (used.count(i)) continue;
            const uint32_t* t = indices.data() + i * 3;
            if (std::find(t, t + 3, a) == t + 3 ||
                std::find(t, t + 3, b) == t + 3) continue;
            if (face != UINT32_MAX) return false;
            face = i;
            opposite = *std::find_if(t, t + 3,
                [a, b](uint32_t id) { return id != a && id != b; });
        }
        if (face == UINT32_MAX) break;
        uint32_t secondFace = UINT32_MAX, fourth = UINT32_MAX,
            sharedEnd = UINT32_MAX;
        float bestParallel = -1.f;
        std::set<uint32_t> adjacent;
        for (uint32_t id : edgeFaces[SortedEdge(a, opposite)])
            adjacent.insert(id);
        for (uint32_t id : edgeFaces[SortedEdge(b, opposite)])
            adjacent.insert(id);
        for (uint32_t i : adjacent)
        {
            if (i == face || used.count(i)) continue;
            const uint32_t* t = indices.data() + i * 3;
            if (std::find(t, t + 3, opposite) == t + 3) continue;
            const bool hasA = std::find(t, t + 3, a) != t + 3;
            const bool hasB = std::find(t, t + 3, b) != t + 3;
            if (hasA == hasB) continue;
            uint32_t candidateFourth = *std::find_if(t, t + 3,
                [a, b, opposite](uint32_t id)
                { return id != a && id != b && id != opposite; });
            const glm::vec3 incoming = Position(vertices[b]) - Position(vertices[a]);
            const glm::vec3 outgoing = Position(vertices[opposite]) -
                Position(vertices[candidateFourth]);
            if (glm::length(incoming) < 1e-6f ||
                glm::length(outgoing) < 1e-6f) continue;
            const float parallel = std::abs(glm::dot(glm::normalize(incoming),
                glm::normalize(outgoing)));
            const glm::vec3 centerOffset =
                (Position(vertices[opposite]) +
                    Position(vertices[candidateFourth]) -
                    Position(vertices[a]) - Position(vertices[b])) * .5f;
            const float drift = std::abs(glm::dot(centerOffset,
                glm::normalize(incoming))) / glm::length(incoming);
            const float score = parallel - .25f * drift;
            if (score > bestParallel + 1e-4f)
            {
                bestParallel = score;
                secondFace = i;
                sharedEnd = hasA ? a : b;
                fourth = candidateFourth;
            }
            else if (std::abs(score - bestParallel) <= 1e-4f)
                return false;
        }
        if (secondFace == UINT32_MAX || fourth == UINT32_MAX) return false;
        const uint32_t* t = indices.data() + face * 3;
        uint32_t u = a, v = b;
        for (int j = 0; j < 3; ++j)
            if (t[j] == b && t[(j + 1) % 3] == a)
            { u = b; v = a; break; }
        const uint32_t* other = indices.data() + secondFace * 3;
        bool windingValid = false;
        for (int j = 0; j < 3; ++j)
            if (sharedEnd == u && other[j] == u &&
                other[(j + 1) % 3] == opposite) windingValid = true;
            else if (sharedEnd == v && other[j] == opposite &&
                other[(j + 1) % 3] == v) windingValid = true;
        if (!windingValid) return false;
        uint32_t left = sharedEnd == u ? fourth : opposite;
        uint32_t right = sharedEnd == u ? opposite : fourth;
        glm::vec3 normal = glm::cross(Position(vertices[v]) - Position(vertices[u]),
            Position(vertices[opposite]) - Position(vertices[u]));
        if (glm::length(normal) < 1e-6f ||
            std::abs(glm::dot(glm::normalize(normal), Position(vertices[fourth]) -
                Position(vertices[u]))) > 1e-3f) return false;
        const std::array<uint32_t, 4> boundary{ u, v, right, left };
        for (int j = 0; j < 4; ++j)
        {
            glm::vec3 p = Position(vertices[boundary[j]]);
            glm::vec3 q = Position(vertices[boundary[(j + 1) % 4]]);
            glm::vec3 r = Position(vertices[boundary[(j + 2) % 4]]);
            if (glm::dot(glm::cross(q - p, r - q), normal) <= 1e-6f)
                return false;
        }
        strip.push_back({ u, v, right, left, face, secondFace });
        used.insert(face); used.insert(secondFace);
        front = SortedEdge(left, right);
        if (strip.size() > FaceCount() / 2) return false;
    }
    if (strip.empty()) return false;
    std::map<Edge, uint32_t> midpoints;
    const auto midpoint = [&](uint32_t a, uint32_t b)
    {
        Edge key = SortedEdge(a, b);
        if (auto found = midpoints.find(key); found != midpoints.end())
            return found->second;
        uint32_t id = static_cast<uint32_t>(vertices.size());
        vertices.push_back(Blend(vertices[a], vertices[b], .5f));
        midpoints[key] = id;
        return id;
    };
    for (const Quad& quad : strip)
    {
        uint32_t m = midpoint(quad.u, quad.v);
        uint32_t q = midpoint(quad.left, quad.right);
        indices[quad.first * 3] = quad.u;
        indices[quad.first * 3 + 1] = m;
        indices[quad.first * 3 + 2] = q;
        indices[quad.second * 3] = quad.u;
        indices[quad.second * 3 + 1] = q;
        indices[quad.second * 3 + 2] = quad.left;
        indices.insert(indices.end(), { m, quad.v, quad.right,
            m, quad.right, q });
    }
    return true;
}

bool MeshEditGeometry::ExtrudeFace(uint32_t face, float distance)
{
    if (face >= FaceCount() || !std::isfinite(distance) || distance == 0.f)
        return false;
    const size_t offset = static_cast<size_t>(face) * 3;
    const std::array<uint32_t, 3> base{
        indices[offset], indices[offset + 1], indices[offset + 2] };
    const glm::vec3 a = Position(vertices[base[0]]);
    const glm::vec3 b = Position(vertices[base[1]]);
    const glm::vec3 c = Position(vertices[base[2]]);
    const glm::vec3 cross = glm::cross(b - a, c - a);
    if (glm::dot(cross, cross) < 1e-12f) return false;
    const glm::vec3 translation = glm::normalize(cross) * distance;
    std::array<uint32_t, 3> top{};
    for (size_t i = 0; i < 3; ++i)
    {
        top[i] = static_cast<uint32_t>(vertices.size());
        vertices.push_back(vertices[base[i]]);
        SetPosition(vertices.back(), Position(vertices.back()) + translation);
    }
    indices[offset] = top[0];
    indices[offset + 1] = top[1];
    indices[offset + 2] = top[2];
    for (size_t i = 0; i < 3; ++i)
    {
        const size_t next = (i + 1) % 3;
        const glm::vec3 edge = Position(vertices[base[next]]) -
            Position(vertices[base[i]]);
        const glm::vec3 wallNormal = glm::normalize(
            glm::cross(edge, translation));
        std::array<uint32_t, 4> wall{};
        const std::array<uint32_t, 4> source{
            base[i], base[next], top[next], top[i] };
        for (size_t corner = 0; corner < 4; ++corner)
        {
            wall[corner] = static_cast<uint32_t>(vertices.size());
            vertices.push_back(vertices[source[corner]]);
            vertices.back().normal[0] = wallNormal.x;
            vertices.back().normal[1] = wallNormal.y;
            vertices.back().normal[2] = wallNormal.z;
        }
        indices.insert(indices.end(), { wall[0], wall[1], wall[2],
            wall[0], wall[2], wall[3] });
    }
    return true;
}

bool MeshEditGeometry::InsetFace(uint32_t face, float amount)
{
    if (face >= FaceCount() || !std::isfinite(amount) ||
        amount <= 0.f || amount >= 1.f) return false;
    const size_t offset = static_cast<size_t>(face) * 3;
    const std::array<uint32_t, 3> base{
        indices[offset], indices[offset + 1], indices[offset + 2] };
    std::array<uint32_t, 3> inner{};
    for (size_t i = 0; i < 3; ++i)
    {
        const auto& a = vertices[base[i]];
        const auto& b = vertices[base[(i + 1) % 3]];
        const auto& c = vertices[base[(i + 2) % 3]];
        Vertex mid = Blend(Blend(a, b, .5f), c, 1.f / 3.f);
        inner[i] = static_cast<uint32_t>(vertices.size());
        vertices.push_back(Blend(a, mid, amount));
    }
    indices[offset] = inner[0];
    indices[offset + 1] = inner[1];
    indices[offset + 2] = inner[2];
    for (size_t i = 0; i < 3; ++i)
    {
        const size_t next = (i + 1) % 3;
        indices.insert(indices.end(), { base[i], base[next], inner[next],
            base[i], inner[next], inner[i] });
    }
    return true;
}

bool MeshEditGeometry::SplitEdge(uint32_t edge)
{
    const auto edges = Edges(indices);
    if (edge >= edges.size()) return false;
    const auto [a, b] = edges[edge];
    const uint32_t midpoint = static_cast<uint32_t>(vertices.size());
    vertices.push_back(Blend(vertices[a], vertices[b], .5f));
    std::vector<uint32_t> output;
    output.reserve(indices.size() + 6);
    for (size_t i = 0; i + 2 < indices.size(); i += 3)
    {
        const std::array<uint32_t, 3> triangle{
            indices[i], indices[i + 1], indices[i + 2] };
        bool split = false;
        for (size_t j = 0; j < 3; ++j)
        {
            const uint32_t first = triangle[j];
            const uint32_t second = triangle[(j + 1) % 3];
            if (SortedEdge(first, second) != edges[edge]) continue;
            const uint32_t third = triangle[(j + 2) % 3];
            output.insert(output.end(), { first, midpoint, third,
                midpoint, second, third });
            split = true;
            break;
        }
        if (!split) output.insert(output.end(), triangle.begin(), triangle.end());
    }
    indices = std::move(output);
    return true;
}

bool MeshEditGeometry::DeleteFace(uint32_t face)
{
    if (face >= FaceCount() || FaceCount() <= 1) return false;
    indices.erase(indices.begin() + static_cast<size_t>(face) * 3,
        indices.begin() + static_cast<size_t>(face) * 3 + 3);
    return true;
}

// --- Modeling tools, phase 3 ---------------------------------------------------------

namespace
{
// One id per distinct position (vertices split at seams share it): the lowest
// vertex index at that position, to 0.01 mm.
std::vector<uint32_t> PositionGroups(const std::vector<MeshEditGeometry::Vertex>& vertices)
{
    std::map<std::array<int64_t, 3>, uint32_t> first;
    std::vector<uint32_t> group(vertices.size());
    for (uint32_t id = 0; id < vertices.size(); ++id)
    {
        const auto& p = vertices[id].pos;
        const std::array<int64_t, 3> key{ std::llround(p[0] * 1.e5), std::llround(p[1] * 1.e5),
            std::llround(p[2] * 1.e5) };
        group[id] = first.emplace(key, id).first->second;
    }
    return group;
}

glm::vec3 FaceNormal(const std::vector<MeshEditGeometry::Vertex>& vertices,
    uint32_t a, uint32_t b, uint32_t c)
{
    return glm::cross(Position(vertices[b]) - Position(vertices[a]),
        Position(vertices[c]) - Position(vertices[a]));
}

// A vertex on the segment a -> b at `fraction`, its position computed from the
// endpoints in their groups' order: the same point for every vertex pair that
// spans those two positions (no crack across a seam).
MeshEditGeometry::Vertex EdgePoint(const std::vector<MeshEditGeometry::Vertex>& vertices,
    const std::vector<uint32_t>& group, uint32_t a, uint32_t b, float fraction)
{
    MeshEditGeometry::Vertex vertex = Blend(vertices[a], vertices[b], fraction);
    const bool forward = group[a] < group[b] || (group[a] == group[b] && a <= b);
    const glm::vec3 from = Position(vertices[forward ? a : b]), to = Position(vertices[forward ? b : a]);
    SetPosition(vertex, from + (to - from) * (forward ? fraction : 1.f - fraction));
    return vertex;
}

// Ear clipping of a simple polygon (counter-clockwise in 2D): triangles as
// indices into `points`; empty if it fails.
std::vector<std::array<uint32_t, 3>> Triangulate(const std::vector<glm::vec2>& points)
{
    std::vector<std::array<uint32_t, 3>> triangles;
    std::vector<uint32_t> remaining(points.size());
    std::iota(remaining.begin(), remaining.end(), 0u);
    const auto cross = [](glm::vec2 a, glm::vec2 b, glm::vec2 c) {
        return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    };
    size_t guard = 0;
    while (remaining.size() > 3 && guard++ < points.size() * points.size() + 8)
    {
        bool clipped = false;
        for (size_t i = 0; i < remaining.size(); ++i)
        {
            const uint32_t a = remaining[(i + remaining.size() - 1) % remaining.size()];
            const uint32_t b = remaining[i], c = remaining[(i + 1) % remaining.size()];
            if (cross(points[a], points[b], points[c]) <= 1.e-12f) continue;   // reflex or flat
            bool contains = false;
            for (const uint32_t other : remaining)
            {
                if (other == a || other == b || other == c) continue;
                const glm::vec2 p = points[other];
                if (cross(points[a], points[b], p) >= 0.f && cross(points[b], points[c], p) >= 0.f &&
                    cross(points[c], points[a], p) >= 0.f) { contains = true; break; }
            }
            if (contains) continue;
            triangles.push_back({ a, b, c });
            remaining.erase(remaining.begin() + static_cast<std::ptrdiff_t>(i));
            clipped = true;
            break;
        }
        if (!clipped) return {};
    }
    if (remaining.size() == 3)
    {
        if (cross(points[remaining[0]], points[remaining[1]], points[remaining[2]]) <= 1.e-12f) return {};
        triangles.push_back({ remaining[0], remaining[1], remaining[2] });
    }
    return triangles;
}

// A plane basis (u, v) for a normal.
void PlaneBasis(const glm::vec3& normal, glm::vec3& u, glm::vec3& v)
{
    u = glm::normalize(glm::cross(std::abs(normal.y) < .9f ? glm::vec3(0.f, 1.f, 0.f) : glm::vec3(1.f, 0.f, 0.f), normal));
    v = glm::cross(normal, u);
}

// Triangulates a closed loop of vertex ids lying roughly in a plane facing
// `normal` (the winding of the result follows the normal); false if it fails.
bool TriangulateLoop(const std::vector<MeshEditGeometry::Vertex>& vertices,
    const std::vector<uint32_t>& loop, const glm::vec3& normal, std::vector<uint32_t>& out)
{
    if (loop.size() < 3) return false;
    glm::vec3 u, v;
    PlaneBasis(glm::normalize(normal), u, v);
    std::vector<glm::vec2> points;
    for (const uint32_t id : loop) points.push_back({ glm::dot(Position(vertices[id]), u), glm::dot(Position(vertices[id]), v) });
    float area = 0.f;
    for (size_t i = 0; i < points.size(); ++i)
    {
        const glm::vec2 a = points[i], b = points[(i + 1) % points.size()];
        area += a.x * b.y - b.x * a.y;
    }
    std::vector<uint32_t> order(loop.size());
    std::iota(order.begin(), order.end(), 0u);
    if (area < 0.f)
    {
        std::reverse(order.begin(), order.end());
        std::reverse(points.begin(), points.end());
    }
    const auto triangles = Triangulate(points);
    if (triangles.empty()) return false;
    for (const auto& t : triangles)
    {
        uint32_t a = loop[order[t[0]]], b = loop[order[t[1]]], c = loop[order[t[2]]];
        // u x v = normal, so counter-clockwise in (u, v) faces the normal.
        out.insert(out.end(), { a, b, c });
    }
    return true;
}
}

bool MeshEditGeometry::Subdivide(const std::vector<uint32_t>& faces)
{
    const uint32_t count = FaceCount();
    std::set<uint32_t> chosen;
    for (const uint32_t face : faces) if (face < count) chosen.insert(face);
    if (chosen.empty()) return false;
    const auto group = PositionGroups(vertices);
    const auto key = [&](uint32_t a, uint32_t b) { return std::minmax(group[a], group[b]); };
    std::set<std::pair<uint32_t, uint32_t>> split;
    for (const uint32_t face : chosen)
        for (int corner = 0; corner < 3; ++corner)
            split.insert(key(indices[face * 3 + corner], indices[face * 3 + (corner + 1) % 3]));
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> midpoints;
    const auto midpoint = [&](uint32_t a, uint32_t b) {
        const auto pair = std::minmax(a, b);
        if (const auto found = midpoints.find(pair); found != midpoints.end()) return found->second;
        const auto id = static_cast<uint32_t>(vertices.size());
        vertices.push_back(EdgePoint(vertices, group, a, b, .5f));
        midpoints[pair] = id;
        return id;
    };
    std::vector<uint32_t> output;
    output.reserve(indices.size() * 2);
    for (uint32_t face = 0; face < count; ++face)
    {
        const std::array<uint32_t, 3> t{ indices[face * 3], indices[face * 3 + 1], indices[face * 3 + 2] };
        std::array<bool, 3> cut{};
        int cuts = 0;
        for (int i = 0; i < 3; ++i) cuts += (cut[i] = split.count(key(t[i], t[(i + 1) % 3])) > 0);
        if (cuts == 0) { output.insert(output.end(), t.begin(), t.end()); continue; }
        if (cuts == 3)
        {
            const uint32_t m0 = midpoint(t[0], t[1]), m1 = midpoint(t[1], t[2]), m2 = midpoint(t[2], t[0]);
            output.insert(output.end(), { t[0], m0, m2, m0, t[1], m1, m2, m1, t[2], m0, m1, m2 });
            continue;
        }
        // Rotate so edge 0 (t0 -> t1) is cut, and for two cuts edge 1 (t1 -> t2) too.
        int start = 0;
        for (int i = 0; i < 3; ++i)
            if (cut[i] && (cuts == 1 || cut[(i + 1) % 3])) { start = i; break; }
        const uint32_t a = t[start], b = t[(start + 1) % 3], c = t[(start + 2) % 3];
        const uint32_t ab = midpoint(a, b);
        if (cuts == 1) { output.insert(output.end(), { a, ab, c, ab, b, c }); continue; }
        const uint32_t bc = midpoint(b, c);
        output.insert(output.end(), { ab, b, bc, a, ab, bc, a, bc, c });
    }
    indices = std::move(output);
    return true;
}

bool MeshEditGeometry::Bisect(const std::array<float, 3>& pointValue, const std::array<float, 3>& normalValue,
    int keep, bool fill, const std::vector<uint32_t>* faces)
{
    glm::vec3 normal(normalValue[0], normalValue[1], normalValue[2]);
    const glm::vec3 point(pointValue[0], pointValue[1], pointValue[2]);
    if (!std::isfinite(normal.x + normal.y + normal.z + point.x + point.y + point.z) ||
        glm::length(normal) < 1.e-8f) return false;
    if (faces) keep = 0;   // a partial cut never removes geometry
    normal = glm::normalize(normal);
    const auto group = PositionGroups(vertices);
    constexpr float Epsilon = 1.e-5f;
    std::vector<float> distance(vertices.size());
    for (uint32_t id = 0; id < vertices.size(); ++id)
    {
        // By group, so every vertex at a position agrees.
        const float d = glm::dot(Position(vertices[group[id]]) - point, normal);
        distance[id] = std::abs(d) < Epsilon ? 0.f : d;
    }
    std::set<uint32_t> restricted;
    if (faces) for (const uint32_t face : *faces) if (face < FaceCount()) restricted.insert(face);
    if (faces && restricted.empty()) return false;
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> cuts;
    const auto cutPoint = [&](uint32_t a, uint32_t b) {
        const auto pair = std::minmax(a, b);
        if (const auto found = cuts.find(pair); found != cuts.end()) return found->second;
        const float fraction = distance[a] / (distance[a] - distance[b]);
        const auto id = static_cast<uint32_t>(vertices.size());
        vertices.push_back(EdgePoint(vertices, group, a, b, fraction));
        distance.push_back(0.f);
        cuts[pair] = id;
        return id;
    };
    std::vector<uint32_t> output;
    std::vector<int> side;   // per output triangle: +1, -1, or 0 (left alone)
    bool changed = false;
    const uint32_t count = FaceCount();
    for (uint32_t face = 0; face < count; ++face)
    {
        const std::array<uint32_t, 3> t{ indices[face * 3], indices[face * 3 + 1], indices[face * 3 + 2] };
        const bool active = !faces || restricted.count(face);
        bool positive = false, negative = false;
        for (const uint32_t id : t) { positive |= distance[id] > 0.f; negative |= distance[id] < 0.f; }
        if (!active || !(positive && negative))
        {
            output.insert(output.end(), t.begin(), t.end());
            side.push_back(!active ? 0 : (positive ? 1 : (negative ? -1 : 0)));
            continue;
        }
        // Split the polygon (with cut points inserted) into its two sides.
        std::vector<uint32_t> front, back;
        for (int i = 0; i < 3; ++i)
        {
            const uint32_t a = t[i], b = t[(i + 1) % 3];
            if (distance[a] >= 0.f) front.push_back(a);
            if (distance[a] <= 0.f) back.push_back(a);
            if ((distance[a] > 0.f && distance[b] < 0.f) || (distance[a] < 0.f && distance[b] > 0.f))
            {
                const uint32_t m = cutPoint(a, b);
                front.push_back(m);
                back.push_back(m);
            }
        }
        for (const auto* polygon : { &front, &back })
            for (size_t i = 1; i + 1 < polygon->size(); ++i)
            {
                output.insert(output.end(), { (*polygon)[0], (*polygon)[i], (*polygon)[i + 1] });
                side.push_back(polygon == &front ? 1 : -1);
            }
        changed = true;
    }
    // A partial cut: faces left alone that share a cut edge are split at the
    // same point (in two, or three), so no T-junction opens a crack.
    if (faces && !cuts.empty())
    {
        std::set<std::pair<uint32_t, uint32_t>> cutPositions;
        for (const auto& [pair, unused] : cuts) cutPositions.insert(std::minmax(group[pair.first], group[pair.second]));
        std::vector<uint32_t> split;
        std::vector<int> splitSide;
        for (size_t triangle = 0; triangle < side.size(); ++triangle)
        {
            const std::array<uint32_t, 3> t{ output[triangle * 3], output[triangle * 3 + 1], output[triangle * 3 + 2] };
            std::array<bool, 3> cut{};
            int count = 0;
            if (side[triangle] == 0)
                for (int i = 0; i < 3; ++i)
                {
                    const uint32_t a = t[i], b = t[(i + 1) % 3];
                    if (a < group.size() && b < group.size())
                        count += cut[i] = cutPositions.count(std::minmax(group[a], group[b])) > 0;
                }
            if (count == 0)
            {
                split.insert(split.end(), t.begin(), t.end());
                splitSide.push_back(side[triangle]);
                continue;
            }
            // The polygon with its cut points, as a fan from a corner.
            std::vector<uint32_t> polygon;
            for (int i = 0; i < 3; ++i)
            {
                polygon.push_back(t[i]);
                if (cut[i]) polygon.push_back(cutPoint(t[i], t[(i + 1) % 3]));
            }
            // Fan from the corner facing a single cut edge, else from a cut
            // point (a fan from a cut edge's end would be flat).
            size_t corner = 0;
            if (count == 1)
            {
                int edge = 0;
                while (!cut[edge]) ++edge;
                corner = static_cast<size_t>(std::find(polygon.begin(), polygon.end(), t[(edge + 2) % 3]) - polygon.begin());
            }
            else
                while (polygon[corner] < group.size()) ++corner;
            for (size_t i = 1; i + 1 < polygon.size(); ++i)
            {
                split.insert(split.end(), { polygon[corner], polygon[(corner + i) % polygon.size()],
                    polygon[(corner + i + 1) % polygon.size()] });
                splitSide.push_back(0);
            }
        }
        output = std::move(split);
        side = std::move(splitSide);
    }
    // Delete a side.
    if (keep == 1 || keep == 2)
    {
        const int removed = keep == 1 ? -1 : 1;
        std::vector<uint32_t> kept;
        for (size_t triangle = 0; triangle < side.size(); ++triangle)
            if (side[triangle] != removed)
                kept.insert(kept.end(), output.begin() + triangle * 3, output.begin() + triangle * 3 + 3);
            else changed = true;
        if (kept.empty()) return false;
        output = std::move(kept);
        // Fill: the open loops left on the plane, capped facing the removed side.
        if (fill)
        {
            const auto groups = PositionGroups(vertices);
            std::map<std::pair<uint32_t, uint32_t>, int> incidence;
            for (size_t i = 0; i + 2 < output.size(); i += 3)
                for (int j = 0; j < 3; ++j)
                    ++incidence[std::minmax(groups[output[i + j]], groups[output[i + (j + 1) % 3]])];
            // Boundary edges on the plane, as the faces wind them; the cap
            // runs each the other way.
            std::map<uint32_t, uint32_t> next;   // group -> group, reversed
            std::map<uint32_t, uint32_t> vertexOf;
            for (size_t i = 0; i + 2 < output.size(); i += 3)
                for (int j = 0; j < 3; ++j)
                {
                    const uint32_t a = output[i + j], b = output[i + (j + 1) % 3];
                    if (incidence[std::minmax(groups[a], groups[b])] != 1) continue;
                    if (std::abs(glm::dot(Position(vertices[a]) - point, normal)) > 1.e-4f ||
                        std::abs(glm::dot(Position(vertices[b]) - point, normal)) > 1.e-4f) continue;
                    next[groups[b]] = groups[a];
                    vertexOf[groups[a]] = a;
                    vertexOf[groups[b]] = b;
                }
            const glm::vec3 capNormal = keep == 1 ? -normal : normal;
            glm::vec3 u, v;
            PlaneBasis(capNormal, u, v);
            std::set<uint32_t> visited;
            for (const auto& [start, unused] : next)
            {
                if (visited.count(start)) continue;
                std::vector<uint32_t> loop;
                uint32_t current = start;
                while (!visited.count(current) && next.count(current))
                {
                    visited.insert(current);
                    loop.push_back(current);
                    current = next[current];
                }
                if (current != start || loop.size() < 3) continue;   // not a closed loop
                std::vector<uint32_t> capVertices;
                for (const uint32_t g : loop)
                {
                    Vertex vertex = vertices[vertexOf[g]];
                    const glm::vec3 p = Position(vertex);
                    vertex.normal[0] = capNormal.x; vertex.normal[1] = capNormal.y; vertex.normal[2] = capNormal.z;
                    vertex.uv[0] = glm::dot(p, u); vertex.uv[1] = glm::dot(p, v);
                    vertex.tangent[0] = u.x; vertex.tangent[1] = u.y; vertex.tangent[2] = u.z; vertex.tangent[3] = 1.f;
                    capVertices.push_back(static_cast<uint32_t>(vertices.size()));
                    vertices.push_back(vertex);
                }
                TriangulateLoop(vertices, capVertices, capNormal, output);
            }
        }
    }
    if (!changed) return false;
    indices = std::move(output);
    return true;
}

bool MeshEditGeometry::DissolveVertices(const std::vector<uint32_t>& selected)
{
    std::set<uint32_t> targets;
    {
        const auto group = PositionGroups(vertices);
        for (const uint32_t id : selected) if (id < vertices.size()) targets.insert(group[id]);
    }
    bool changed = false;
    for (const uint32_t target : targets)
    {
        const auto group = PositionGroups(vertices);
        // The fan around the vertex and its ring (the opposite edges, wound
        // as the faces wind them).
        std::vector<uint32_t> fan;
        std::map<uint32_t, std::pair<uint32_t, uint32_t>> ring;   // group -> (next group, vertex)
        glm::vec3 normal{};
        bool open = false;
        for (uint32_t face = 0; face < FaceCount(); ++face)
        {
            const uint32_t* t = indices.data() + face * 3;
            int corner = -1;
            for (int j = 0; j < 3; ++j) if (group[t[j]] == target) corner = j;
            if (corner < 0) continue;
            fan.push_back(face);
            const uint32_t b = t[(corner + 1) % 3], c = t[(corner + 2) % 3];
            if (ring.count(group[b])) open = true;
            ring[group[b]] = { group[c], b };
            normal += FaceNormal(vertices, t[0], t[1], t[2]);
        }
        if (open || fan.size() < 3) continue;
        std::vector<uint32_t> loop;
        uint32_t current = ring.begin()->first;
        for (size_t step = 0; step < ring.size(); ++step)
        {
            const auto found = ring.find(current);
            if (found == ring.end()) { loop.clear(); break; }
            loop.push_back(found->second.second);
            current = found->second.first;
        }
        if (loop.size() != ring.size() || current != ring.begin()->first) continue;   // a boundary vertex
        std::vector<uint32_t> filled;
        if (glm::length(normal) < 1.e-8f || !TriangulateLoop(vertices, loop, normal, filled)) continue;
        std::vector<uint32_t> output;
        std::set<uint32_t> removed(fan.begin(), fan.end());
        for (uint32_t face = 0; face < FaceCount(); ++face)
            if (!removed.count(face)) output.insert(output.end(), indices.begin() + face * 3, indices.begin() + face * 3 + 3);
        output.insert(output.end(), filled.begin(), filled.end());
        indices = std::move(output);
        changed = true;
    }
    return changed;
}

bool MeshEditGeometry::DissolveEdges(const std::vector<uint32_t>& selectedEdges)
{
    const auto edges = Edges(indices);
    const auto group = PositionGroups(vertices);
    std::set<std::pair<uint32_t, uint32_t>> dissolved;
    for (const uint32_t id : selectedEdges)
        if (id < edges.size()) dissolved.insert(std::minmax(group[edges[id].first], group[edges[id].second]));
    if (dissolved.empty()) return false;
    // Faces joined across a dissolved edge form one region.
    const uint32_t count = FaceCount();
    std::vector<uint32_t> parent(count);
    std::iota(parent.begin(), parent.end(), 0u);
    const std::function<uint32_t(uint32_t)> root = [&](uint32_t x) { return parent[x] == x ? x : parent[x] = root(parent[x]); };
    std::map<std::pair<uint32_t, uint32_t>, std::vector<uint32_t>> edgeFaces;
    for (uint32_t face = 0; face < count; ++face)
        for (int j = 0; j < 3; ++j)
            edgeFaces[std::minmax(group[indices[face * 3 + j]], group[indices[face * 3 + (j + 1) % 3]])].push_back(face);
    for (const auto& key : dissolved)
    {
        const auto found = edgeFaces.find(key);
        if (found == edgeFaces.end() || found->second.size() != 2) continue;
        parent[root(found->second[0])] = root(found->second[1]);
    }
    // A quad is two triangles across an implicit diagonal (coplanar, the
    // longest edge of both): dissolving an edge merges whole quads.
    const auto longest = [&](uint32_t face) {
        float best = -1.f;
        std::pair<uint32_t, uint32_t> edge{};
        for (int j = 0; j < 3; ++j)
        {
            const uint32_t a = indices[face * 3 + j], b = indices[face * 3 + (j + 1) % 3];
            const float length = glm::length(Position(vertices[a]) - Position(vertices[b]));
            if (length > best) { best = length; edge = std::minmax(group[a], group[b]); }
        }
        return edge;
    };
    for (const auto& [key, faces] : edgeFaces)
    {
        if (faces.size() != 2 || dissolved.count(key)) continue;
        const uint32_t* a = indices.data() + faces[0] * 3;
        const uint32_t* b = indices.data() + faces[1] * 3;
        const glm::vec3 na = FaceNormal(vertices, a[0], a[1], a[2]), nb = FaceNormal(vertices, b[0], b[1], b[2]);
        if (glm::length(na) < 1.e-12f || glm::length(nb) < 1.e-12f ||
            glm::dot(glm::normalize(na), glm::normalize(nb)) < .9999f) continue;
        if (longest(faces[0]) == key && longest(faces[1]) == key) parent[root(faces[0])] = root(faces[1]);
    }
    std::map<uint32_t, std::vector<uint32_t>> regions;
    for (uint32_t face = 0; face < count; ++face) regions[root(face)].push_back(face);
    // Only regions holding a dissolved edge change.
    std::set<uint32_t> touched;
    for (const auto& key : dissolved)
        if (const auto found = edgeFaces.find(key); found != edgeFaces.end() && found->second.size() == 2)
            touched.insert(root(found->second[0]));
    std::vector<uint32_t> output;
    std::set<uint32_t> replaced;
    bool changed = false;
    for (const auto& [regionRoot, region] : regions)
    {
        if (region.size() < 2 || !touched.count(regionRoot)) continue;
        std::set<uint32_t> inside(region.begin(), region.end());
        // The region's outline, wound as its faces are.
        std::map<uint32_t, std::pair<uint32_t, uint32_t>> next;   // group -> (next group, vertex)
        glm::vec3 normal{};
        bool valid = true;
        for (const uint32_t face : region)
        {
            const uint32_t* t = indices.data() + face * 3;
            normal += FaceNormal(vertices, t[0], t[1], t[2]);
            for (int j = 0; j < 3; ++j)
            {
                const uint32_t a = t[j], b = t[(j + 1) % 3];
                const auto& shared = edgeFaces[std::minmax(group[a], group[b])];
                const bool interior = std::count_if(shared.begin(), shared.end(),
                    [&](uint32_t f) { return inside.count(f) > 0; }) > 1;
                if (interior) continue;
                if (next.count(group[a])) valid = false;
                next[group[a]] = { group[b], a };
            }
        }
        if (!valid || next.size() < 3 || glm::length(normal) < 1.e-8f) continue;
        std::vector<uint32_t> loop;
        uint32_t current = next.begin()->first;
        for (size_t step = 0; step < next.size(); ++step)
        {
            const auto found = next.find(current);
            if (found == next.end()) { loop.clear(); break; }
            loop.push_back(found->second.second);
            current = found->second.first;
        }
        if (loop.size() != next.size() || current != next.begin()->first) continue;   // holes, several loops
        normal = glm::normalize(normal);
        // Roughly flat only.
        const glm::vec3 origin = Position(vertices[loop[0]]);
        float extent = 0.f, deviation = 0.f;
        for (const uint32_t id : loop)
        {
            extent = std::max(extent, glm::length(Position(vertices[id]) - origin));
            deviation = std::max(deviation, std::abs(glm::dot(Position(vertices[id]) - origin, normal)));
        }
        if (deviation > .02f * std::max(extent, 1.e-6f)) continue;
        // Drop outline vertices left in a straight line that no face outside
        // the region uses (a loop cut's points along a dissolved loop).
        std::set<uint32_t> usedOutside;
        for (uint32_t face = 0; face < count; ++face)
            if (!inside.count(face)) for (int j = 0; j < 3; ++j) usedOutside.insert(group[indices[face * 3 + j]]);
        std::vector<uint32_t> outline;
        for (size_t i = 0; i < loop.size(); ++i)
        {
            const uint32_t previous = loop[(i + loop.size() - 1) % loop.size()], here = loop[i],
                after = loop[(i + 1) % loop.size()];
            const glm::vec3 a = Position(vertices[here]) - Position(vertices[previous]);
            const glm::vec3 b = Position(vertices[after]) - Position(vertices[here]);
            const bool straight = glm::length(glm::cross(a, b)) <= 1.e-4f * glm::length(a) * glm::length(b) &&
                glm::dot(a, b) > 0.f;
            if (straight && !usedOutside.count(group[here])) continue;
            outline.push_back(here);
        }
        std::vector<uint32_t> filled;
        if (outline.size() < 3 || !TriangulateLoop(vertices, outline, normal, filled)) continue;
        replaced.insert(region.begin(), region.end());
        output.insert(output.end(), filled.begin(), filled.end());
        changed = true;
    }
    if (!changed) return false;
    for (uint32_t face = 0; face < count; ++face)
        if (!replaced.count(face)) output.insert(output.end(), indices.begin() + face * 3, indices.begin() + face * 3 + 3);
    indices = std::move(output);
    return true;
}

bool MeshEditGeometry::MirrorFaces(const std::vector<uint32_t>& faces, int axis,
    const std::array<float, 3>& pivot, bool weldSeam)
{
    if (axis < 0 || axis > 2 || !std::isfinite(pivot[axis])) return false;
    std::set<uint32_t> chosen;
    for (const uint32_t face : faces) if (face < FaceCount()) chosen.insert(face);
    if (chosen.empty()) return false;
    const float plane = pivot[axis];
    std::map<uint32_t, uint32_t> copies;
    const auto copyOf = [&](uint32_t id) {
        if (const auto found = copies.find(id); found != copies.end()) return found->second;
        // A vertex on the plane is its own image: welded back to it.
        if (weldSeam && std::abs(vertices[id].pos[axis] - plane) < 1.e-5f &&
            std::abs(vertices[id].normal[axis]) < 1.e-4f) return copies[id] = id;
        Vertex vertex = vertices[id];
        vertex.pos[axis] = 2.f * plane - vertex.pos[axis];
        vertex.normal[axis] = -vertex.normal[axis];
        vertex.tangent[axis] = -vertex.tangent[axis];
        vertex.tangent[3] = -vertex.tangent[3];   // a mirrored frame flips its handedness
        const auto copy = static_cast<uint32_t>(vertices.size());
        vertices.push_back(vertex);
        return copies[id] = copy;
    };
    for (const uint32_t face : chosen)
    {
        const uint32_t a = copyOf(indices[face * 3]), b = copyOf(indices[face * 3 + 1]),
            c = copyOf(indices[face * 3 + 2]);
        indices.insert(indices.end(), { a, c, b });   // mirrored: reversed winding
    }
    return true;
}

bool MeshEditGeometry::Smooth(int mode, const std::vector<uint32_t>& selected, float strength,
    int iterations, bool relax, bool keepBoundary)
{
    if (!std::isfinite(strength) || strength <= 0.f || iterations < 1) return false;
    strength = std::min(strength, 1.f);
    const auto group = PositionGroups(vertices);
    std::set<uint32_t> chosen;
    for (const uint32_t id : SelectionVertices(mode, selected)) chosen.insert(group[id]);
    if (chosen.empty()) return false;
    std::map<uint32_t, std::set<uint32_t>> neighbours;
    std::map<std::pair<uint32_t, uint32_t>, int> incidence;
    std::map<uint32_t, glm::vec3> normals;
    for (uint32_t face = 0; face < FaceCount(); ++face)
    {
        const uint32_t* t = indices.data() + face * 3;
        const glm::vec3 n = FaceNormal(vertices, t[0], t[1], t[2]);
        for (int j = 0; j < 3; ++j)
        {
            const uint32_t a = group[t[j]], b = group[t[(j + 1) % 3]];
            if (a == b) continue;
            neighbours[a].insert(b);
            neighbours[b].insert(a);
            ++incidence[std::minmax(a, b)];
            normals[a] += n;
        }
    }
    std::set<uint32_t> boundary;
    for (const auto& [edge, faces] : incidence)
        if (faces == 1) { boundary.insert(edge.first); boundary.insert(edge.second); }
    std::map<uint32_t, glm::vec3> position;
    for (uint32_t id = 0; id < vertices.size(); ++id) position.emplace(group[id], Position(vertices[group[id]]));
    bool changed = false;
    for (int step = 0; step < iterations; ++step)
    {
        auto next = position;
        for (const uint32_t g : chosen)
        {
            if ((keepBoundary && boundary.count(g)) || neighbours[g].empty()) continue;
            glm::vec3 average{};
            for (const uint32_t n : neighbours[g]) average += position[n];
            average /= static_cast<float>(neighbours[g].size());
            glm::vec3 delta = (average - position[g]) * strength;
            if (relax && glm::length(normals[g]) > 1.e-12f)
            {
                const glm::vec3 n = glm::normalize(normals[g]);
                delta -= n * glm::dot(delta, n);
            }
            if (glm::length(delta) > 1.e-9f) changed = true;
            next[g] = position[g] + delta;
        }
        position = std::move(next);
    }
    if (!changed) return false;
    for (uint32_t id = 0; id < vertices.size(); ++id)
        if (chosen.count(group[id])) SetPosition(vertices[id], position[group[id]]);
    return true;
}

std::vector<std::pair<uint32_t, float>> MeshEditGeometry::SoftWeights(int mode,
    const std::vector<uint32_t>& selected, const SoftSelection& soft) const
{
    std::vector<std::pair<uint32_t, float>> weights;
    const auto ids = SelectionVertices(mode, selected);
    if (ids.empty()) return weights;
    std::set<uint32_t> chosen(ids.begin(), ids.end());
    if (!(soft.radius > 0.f) || !std::isfinite(soft.radius))
    {
        for (const uint32_t id : ids) weights.push_back({ id, 1.f });
        return weights;
    }
    // The selection's points in a grid of the radius, for the nearest distance.
    const float cell = soft.radius;
    std::map<std::array<int64_t, 3>, std::vector<glm::vec3>> grid;
    const auto cellOf = [cell](const glm::vec3& p) {
        return std::array<int64_t, 3>{ static_cast<int64_t>(std::floor(p.x / cell)),
            static_cast<int64_t>(std::floor(p.y / cell)), static_cast<int64_t>(std::floor(p.z / cell)) };
    };
    for (const uint32_t id : ids) grid[cellOf(Position(vertices[id]))].push_back(Position(vertices[id]));
    for (uint32_t id = 0; id < vertices.size(); ++id)
    {
        if (chosen.count(id)) { weights.push_back({ id, 1.f }); continue; }
        const glm::vec3 p = Position(vertices[id]);
        const auto home = cellOf(p);
        float nearest = soft.radius;
        for (int64_t dx = -1; dx <= 1; ++dx)
            for (int64_t dy = -1; dy <= 1; ++dy)
                for (int64_t dz = -1; dz <= 1; ++dz)
                    if (const auto found = grid.find({ home[0] + dx, home[1] + dy, home[2] + dz }); found != grid.end())
                        for (const glm::vec3& q : found->second) nearest = std::min(nearest, glm::length(p - q));
        if (nearest >= soft.radius) continue;
        const float t = 1.f - nearest / soft.radius;
        float w = t * t * (3.f - 2.f * t);                           // smooth
        if (soft.falloff == 1) w = std::sqrt(std::max(0.f, 1.f - (1.f - t) * (1.f - t)));   // sphere
        else if (soft.falloff == 2) w = t;                           // linear
        else if (soft.falloff == 3) w = t * t;                       // sharp
        if (w > 1.e-4f) weights.push_back({ id, w });
    }
    return weights;
}
}
