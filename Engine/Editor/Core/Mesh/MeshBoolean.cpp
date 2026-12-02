#include "pch.h"
#include "Engine/Editor/Core/Mesh/MeshBoolean.h"

#include <manifold/manifold.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <unordered_map>

namespace Engine::Editor
{
namespace
{
using Vertex = Engine::Components::Mesh::Vertex;

// Vertex properties carried through the boolean (interpolated on cut edges).
enum Property : int
{
    PosX = 0, NormalX = 3, U = 6, U1 = 8, ColorR = 10, TangentX = 14, PropertyCount = 18
};

// One part's triangles as Manifold properties, in the result's space.
void AppendPart(const MeshBooleanPart& part, manifold::MeshGL& mesh)
{
    const auto& vertices = *part.vertices;
    const glm::mat3 linear(part.transform);
    const glm::mat3 normalMatrix = glm::transpose(glm::inverse(linear));
    const bool mirrored = glm::determinant(linear) < 0.f;
    const uint32_t first = static_cast<uint32_t>(mesh.vertProperties.size() / PropertyCount);
    for (const Vertex& v : vertices)
    {
        const glm::vec3 p = glm::vec3(part.transform * glm::vec4(v.pos[0], v.pos[1], v.pos[2], 1.f));
        glm::vec3 n = normalMatrix * glm::vec3(v.normal[0], v.normal[1], v.normal[2]);
        if (glm::dot(n, n) > 0.f) n = glm::normalize(n);
        glm::vec3 t = linear * glm::vec3(v.tangent[0], v.tangent[1], v.tangent[2]);
        if (glm::dot(t, t) > 0.f) t = glm::normalize(t);
        const float values[PropertyCount]{ p.x, p.y, p.z, n.x, n.y, n.z, v.uv[0], v.uv[1], v.uv1[0], v.uv1[1],
            v.color[0], v.color[1], v.color[2], v.color[3], t.x, t.y, t.z, mirrored ? -v.tangent[3] : v.tangent[3] };
        mesh.vertProperties.insert(mesh.vertProperties.end(), values, values + PropertyCount);
    }
    const auto& indices = *part.indices;
    const size_t count = indices.empty() ? vertices.size() : indices.size();
    for (size_t i = 0; i + 2 < count; i += 3)
    {
        uint32_t a = indices.empty() ? uint32_t(i) : indices[i];
        uint32_t b = indices.empty() ? uint32_t(i + 1) : indices[i + 1];
        uint32_t c = indices.empty() ? uint32_t(i + 2) : indices[i + 2];
        if (a >= vertices.size() || b >= vertices.size() || c >= vertices.size()) continue;
        if (mirrored) std::swap(b, c);   // keep the faces turned outwards
        mesh.triVerts.insert(mesh.triVerts.end(), { first + a, first + b, first + c });
    }
}

// A solid from a MeshGL holding whole parts (welded); false if it is not closed.
bool Solid(manifold::MeshGL mesh, manifold::Manifold& solid)
{
    mesh.Merge();
    solid = manifold::Manifold(mesh);
    return solid.Status() == manifold::Manifold::Error::NoError;
}

std::string Describe(manifold::Manifold::Error error)
{
    using Error = manifold::Manifold::Error;
    switch (error)
    {
    case Error::NoError: return "no error";
    case Error::NonFiniteVertex: return "a vertex is not finite";
    case Error::NotManifold: return "not a closed solid";
    case Error::ResultTooLarge: return "the result is too large";
    case Error::Cancelled: return "cancelled";
    default: return "invalid geometry (error " + std::to_string(static_cast<int>(error)) + ")";
    }
}

size_t TriangleCount(const MeshBooleanPart& part)
{
    return (part.indices && !part.indices->empty() ? part.indices->size() : part.vertices->size()) / 3;
}
}

MeshBooleanResult BooleanMeshParts(const std::vector<MeshBooleanPart>& parts, MeshBooleanOperation operation,
    const std::vector<std::string>& operandNames, const MeshBooleanOptions& options)
{
    MeshBooleanResult result;
    size_t operands = 0;
    for (const auto& part : parts) operands = std::max(operands, part.operand + 1);
    const auto nameOf = [&](size_t operand) {
        return operand < operandNames.size() && !operandNames[operand].empty() ? operandNames[operand]
            : "Operand " + std::to_string(operand + 1);
    };
    if (operands < 2) { result.error = "A boolean needs at least two solids."; return result; }

    // Each part keeps its own original ID, so the result's faces find their part.
    const uint32_t firstId = manifold::Manifold::ReserveIDs(static_cast<uint32_t>(parts.size()));
    static const std::vector<uint32_t> noIndices;
    std::vector<manifold::Manifold> solids(operands);
    for (size_t operand = 0; operand < operands; ++operand)
    {
        std::vector<manifold::Manifold> pieces;
        manifold::MeshGL loose;
        loose.numProp = PropertyCount;
        for (size_t index = 0; index < parts.size(); ++index)
        {
            MeshBooleanPart part = parts[index];
            if (part.operand != operand || !part.vertices || part.vertices->empty()) continue;
            if (!part.indices) part.indices = &noIndices;
            result.sourceTriangles += TriangleCount(part);
            manifold::MeshGL mesh;
            mesh.numProp = PropertyCount;
            AppendPart(part, mesh);
            if (mesh.triVerts.empty()) continue;
            mesh.runIndex = { 0 };
            mesh.runOriginalID = { firstId + static_cast<uint32_t>(index) };
            manifold::Manifold piece;
            if (Solid(mesh, piece)) { pieces.push_back(std::move(piece)); continue; }
            // Open by itself: it may close up with the operand's other open parts.
            const uint32_t offset = static_cast<uint32_t>(loose.vertProperties.size() / PropertyCount);
            loose.runIndex.push_back(static_cast<uint32_t>(loose.triVerts.size()));
            loose.runOriginalID.push_back(firstId + static_cast<uint32_t>(index));
            loose.vertProperties.insert(loose.vertProperties.end(), mesh.vertProperties.begin(), mesh.vertProperties.end());
            for (const uint32_t vertex : mesh.triVerts) loose.triVerts.push_back(vertex + offset);
        }
        if (!loose.triVerts.empty())
        {
            manifold::Manifold piece;
            if (!Solid(loose, piece))
            {
                result.error = nameOf(operand) + " is not a closed solid (" +
                    (piece.Status() == manifold::Manifold::Error::NotManifold
                        ? std::string("open edges, or edges shared by more than two faces") : Describe(piece.Status())) + ").";
                return result;
            }
            pieces.push_back(std::move(piece));
        }
        if (pieces.empty()) { result.error = nameOf(operand) + " has no faces."; return result; }
        solids[operand] = pieces.size() == 1 ? pieces.front()
            : manifold::Manifold::BatchBoolean(pieces, manifold::OpType::Add);
    }

    manifold::Manifold solid;
    if (operation == MeshBooleanOperation::Union)
        solid = manifold::Manifold::BatchBoolean(solids, manifold::OpType::Add);
    else if (operation == MeshBooleanOperation::Intersect)
        solid = manifold::Manifold::BatchBoolean(solids, manifold::OpType::Intersect);
    else
    {
        std::vector<manifold::Manifold> cutters(solids.begin() + 1, solids.end());
        const manifold::Manifold cutter = cutters.size() == 1 ? cutters.front()
            : manifold::Manifold::BatchBoolean(cutters, manifold::OpType::Add);
        solid = solids.front().Boolean(cutter, manifold::OpType::Subtract);
    }
    if (solid.Status() != manifold::Manifold::Error::NoError)
    { result.error = "The boolean failed (" + Describe(solid.Status()) + ")."; return result; }
    const manifold::MeshGL out = solid.GetMeshGL();
    if (out.NumTri() == 0)
    {
        result.error = operation == MeshBooleanOperation::Intersect ? "The solids do not overlap: nothing is left."
            : "Nothing is left.";
        return result;
    }

    // Output groups, in the order the parts name their materials.
    std::vector<uint32_t> order;
    for (const auto& part : parts)
        if (std::find(order.begin(), order.end(), part.material) == order.end()) order.push_back(part.material);
    uint32_t targetMaterial = parts.front().material;
    for (const auto& part : parts)
        if (part.operand == 0) { targetMaterial = part.material; break; }
    std::vector<MeshBooleanResult::Output> outputs(order.size());
    for (size_t group = 0; group < order.size(); ++group) outputs[group].material = order[group];
    std::vector<std::unordered_map<uint64_t, uint32_t>> remap(order.size());   // (vertex, flipped) -> index

    for (size_t run = 0; run < out.NumRun(); ++run)
    {
        const uint32_t id = out.runOriginalID[run];
        if (id < firstId || id >= firstId + parts.size()) continue;
        const MeshBooleanPart& part = parts[id - firstId];
        uint32_t material = part.material;
        if (options.cutFacesUseTargetMaterial && part.operand != 0 && operation != MeshBooleanOperation::Union)
            material = targetMaterial;
        const size_t group = static_cast<size_t>(std::find(order.begin(), order.end(), material) - order.begin());
        auto& output = outputs[group];
        for (size_t triangle = out.runIndex[run]; triangle + 2 < out.runIndex[run + 1]; triangle += 3)
        {
            // A cutter's faces come out turned inside; their normals turn with them
            // (by the face, so it holds whether or not Manifold turned them).
            const auto position = [&](uint32_t vertex) {
                const float* q = &out.vertProperties[size_t(vertex) * out.numProp];
                return glm::vec3(q[PosX], q[PosX + 1], q[PosX + 2]);
            };
            const auto normal = [&](uint32_t vertex) {
                const float* q = &out.vertProperties[size_t(vertex) * out.numProp];
                return glm::vec3(q[NormalX], q[NormalX + 1], q[NormalX + 2]);
            };
            const uint32_t a = out.triVerts[triangle], b = out.triVerts[triangle + 1], c = out.triVerts[triangle + 2];
            const glm::vec3 face = glm::cross(position(b) - position(a), position(c) - position(a));
            const bool flipped = glm::dot(face, normal(a) + normal(b) + normal(c)) < 0.f;
            for (size_t corner = triangle; corner < triangle + 3; ++corner)
            {
                const uint32_t source = out.triVerts[corner];
                const uint64_t key = (uint64_t(source) << 1) | (flipped ? 1u : 0u);
                auto [found, added] = remap[group].try_emplace(key, static_cast<uint32_t>(output.vertices.size()));
                if (added)
                {
                    const float* p = &out.vertProperties[size_t(source) * out.numProp];
                    Vertex v{};
                    for (int axis = 0; axis < 3; ++axis) v.pos[axis] = p[PosX + axis];
                    glm::vec3 n(p[NormalX], p[NormalX + 1], p[NormalX + 2]);
                    n = glm::dot(n, n) > 0.f ? glm::normalize(n) : glm::vec3(0.f, 1.f, 0.f);
                    glm::vec3 t(p[TangentX], p[TangentX + 1], p[TangentX + 2]);
                    if (glm::dot(t, t) > 0.f) t = glm::normalize(t);
                    float handedness = p[TangentX + 3] < 0.f ? -1.f : 1.f;
                    if (flipped) { n = -n; handedness = -handedness; }
                    for (int axis = 0; axis < 3; ++axis) { v.normal[axis] = n[axis]; v.tangent[axis] = t[axis]; }
                    v.tangent[3] = handedness;
                    v.uv[0] = p[U]; v.uv[1] = p[U + 1];
                    v.uv1[0] = p[U1]; v.uv1[1] = p[U1 + 1];
                    for (int channel = 0; channel < 4; ++channel) v.color[channel] = p[ColorR + channel];
                    v.uvChannels[0][0] = v.uv[0]; v.uvChannels[0][1] = v.uv[1];
                    v.uvChannels[1][0] = v.uv1[0]; v.uvChannels[1][1] = v.uv1[1];
                    output.vertices.push_back(v);
                }
                output.indices.push_back(found->second);
            }
        }
    }
    for (auto& output : outputs)
    {
        if (output.indices.empty()) continue;
        result.triangles += output.indices.size() / 3;
        result.vertices += output.vertices.size();
        result.outputs.push_back(std::move(output));
    }
    result.ok = true;
    return result;
}
}
