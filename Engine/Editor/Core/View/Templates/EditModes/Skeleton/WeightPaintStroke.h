#pragma once

#include "Editor/Core/Paint/VertexColorStroke.h"
#include "Editor/Core/View/Templates/EditModes/Skeleton/WeightInfluence.h"
#include "Editor/Core/View/Templates/EditModes/Skeleton/WeightPaintSurface.h"

#include <cmath>
#include <functional>
#include <string>
#include <vector>

// What the weight brush does where it touches the mesh. The Scene View measures
// its brush in pixels, the skeleton commands in the mesh's own space.
namespace Engine::Editor::WeightPaintStroke
{
enum Operation { Add, Subtract, Replace, Smooth, Normalize, Erase };

struct Brush
{
    int operation = Add;
    float weight = 1.f;
    float strength = 1.f;       // with opacity, flow and pen pressure in it
    int falloff = 2;            // hard, linear, smooth
    float hardness = .5f;
};

// Full up to the hardness, then down to 0 at the radius. A hard brush is full all over.
inline float Falloff(const Brush& brush, float distance, float radius)
{
    if (distance > radius) return 0.f;
    if (brush.falloff == 0) return 1.f;
    const float hardness = std::clamp(brush.hardness, 0.f, .999f);
    const float edge = std::clamp((distance / radius - hardness) /
        (1.f - hardness), 0.f, 1.f);
    const float linear = 1.f - edge;
    return brush.falloff == 2
        ? linear * linear * (3.f - 2.f * linear) : linear;
}

// Each vertex's neighbours along the triangles' edges, for Smooth. With `weld`
// (WeightPaintSurface::WeldByPosition), vertices at one place share theirs.
using Neighbors = std::vector<std::vector<uint32_t>>;
inline Neighbors BuildNeighbors(const std::vector<uint32_t>& indices, size_t vertexCount,
    const std::vector<uint32_t>& weld = {})
{
    Neighbors neighbors(vertexCount);
    const size_t count = indices.empty() ? vertexCount : indices.size();
    for (size_t i = 0; i + 2 < count; i += 3)
    {
        uint32_t a = indices.empty() ? static_cast<uint32_t>(i) : indices[i];
        uint32_t b = indices.empty() ? static_cast<uint32_t>(i + 1) : indices[i + 1];
        uint32_t c = indices.empty() ? static_cast<uint32_t>(i + 2) : indices[i + 2];
        if (a >= vertexCount || b >= vertexCount || c >= vertexCount)
            continue;
        if (weld.size() == vertexCount) { a = weld[a]; b = weld[b]; c = weld[c]; }
        neighbors[a].push_back(b);
        neighbors[a].push_back(c);
        neighbors[b].push_back(a);
        neighbors[b].push_back(c);
        neighbors[c].push_back(a);
        neighbors[c].push_back(b);
    }
    for (size_t id = 0; id < weld.size() && weld.size() == vertexCount; ++id)
        if (weld[id] != id) neighbors[id] = neighbors[weld[id]];
    return neighbors;
}

// One vertex of `vertices` under the brush; `initial` has every vertex's weight
// for the bone before it. False when nothing changed.
template<class Vertex>
bool PaintVertex(std::vector<Vertex>& vertices, size_t index, int bone, float coverage,
    const std::vector<float>& initial, const Brush& brush, const Neighbors* neighbors,
    const std::vector<bool>& locked)
{
    if (coverage <= 0.f) return false;
    const float opacity = brush.strength * coverage;
    float target = initial[index];
    switch (brush.operation)
    {
    case Add: target += (std::max(target, brush.weight) -
        target) * opacity; break;
    case Subtract: target *= 1.f - brush.weight * opacity; break;
    case Replace: target += (brush.weight - target) * opacity; break;
    case Smooth:
        if (neighbors && !(*neighbors)[index].empty())
        {
            float average = 0.f;
            for (uint32_t neighbor : (*neighbors)[index])
                average += initial[neighbor];
            average /= static_cast<float>((*neighbors)[index].size());
            target += (average - target) * opacity;
        }
        break;
    case Normalize:
    {
        float total = 0.f;
        for (float value : vertices[index].weights0) total += value;
        for (float value : vertices[index].weights1) total += value;
        return std::abs(total - 1.f) > 1e-4f &&
            WeightInfluence::Set(vertices[index], bone, initial[index], locked);
    }
    case Erase: target *= 1.f - opacity; break;
    }
    if (std::abs(target - initial[index]) < 1e-5f) return false;
    return WeightInfluence::Set(vertices[index], bone, target, locked);
}

// Where a dab on the source bone lands on its mirror target: how strongly it
// covers each vertex there, empty with the reason in error when it does not
// reach the surface. All in world space. `tip` is the brush image's share at an
// offset from the dab's middle.
inline std::vector<float> MirrorCoverage(const WeightPaintSurface::Topology& topology,
    const std::vector<glm::vec3>& positions, const std::vector<float>& targetWeights,
    const MirrorWeightPaint::BoneFrame& source, const MirrorWeightPaint::BoneFrame& target,
    const glm::vec3& sourceCenter, float radius, bool square, const Brush& brush,
    const std::function<float(const glm::vec3&)>& tip, std::string& error)
{
    const glm::vec3 center = MirrorWeightPaint::MapPoint(source, target, sourceCenter);
    const auto nearerTarget = [&](const glm::vec3& point)
    {
        return MirrorWeightPaint::DistanceToBone(target, point) <
            MirrorWeightPaint::DistanceToBone(source, point);
    };
    const auto centroid = [&](size_t face)
    {
        const auto& tri = topology.faces[face];
        return (positions[tri[0]] + positions[tri[1]] + positions[tri[2]]) / 3.f;
    };
    float nearestDistance = INFINITY;
    float bestInfluence = -1.f;
    size_t hitFace = SIZE_MAX;
    for (size_t face = 0; face < topology.faces.size(); ++face)
    {
        const auto& tri = topology.faces[face];
        const uint32_t a = tri[0], b = tri[1], c = tri[2];
        if (a >= positions.size() || b >= positions.size() ||
            c >= positions.size()) continue;
        if (!nearerTarget(centroid(face))) continue;
        const auto closest = MirrorWeightPaint::ClosestPoint(
            center, positions[a], positions[b], positions[c]);
        const float distance = glm::length(closest.point - center);
        const float influence = (targetWeights[a] + targetWeights[b] +
            targetWeights[c]) / 3.f;
        const float tieTolerance = std::max(1e-4f, radius * .02f);
        if (distance < nearestDistance - tieTolerance ||
            (std::abs(distance - nearestDistance) <= tieTolerance &&
                influence > bestInfluence))
        {
            nearestDistance = distance;
            bestInfluence = influence;
            hitFace = face;
        }
    }
    if (hitFace == SIZE_MAX ||
        nearestDistance > std::max(radius * 2.f, target.length * .25f))
    {
        error = "No mesh surface was found at the mirrored brush position.";
        return {};
    }
    const auto distanceOf = [&](const glm::vec3& offset)
    {
        return !square ? glm::length(offset)
            : std::max({ std::abs(glm::dot(offset, target.x)),
                std::abs(glm::dot(offset, target.y)),
                std::abs(glm::dot(offset, target.z)) });
    };
    auto coverage = WeightPaintSurface::Coverage(topology, positions, hitFace, center,
        radius, distanceOf, [&](float distance, float edge) { return Falloff(brush, distance, edge); },
        [&](size_t face, const MirrorWeightPaint::TrianglePoint&) { return nearerTarget(centroid(face)); });
    bool reaches = false;
    for (size_t i = 0; i < coverage.size(); ++i)
    {
        if (MirrorWeightPaint::DistanceToBone(target, positions[i]) >
            MirrorWeightPaint::DistanceToBone(source, positions[i])) coverage[i] = 0.f;
        else if (tip) coverage[i] *= tip(positions[i] - center);
        reaches = reaches || coverage[i] > 0.f;
    }
    if (!reaches)
    {
        error = "The mirrored brush does not reach the target surface.";
        return {};
    }
    error.clear();
    return coverage;
}

// The face whose surface is nearest to a point; SIZE_MAX without one in reach.
inline size_t NearestFace(const WeightPaintSurface::Topology& topology,
    const std::vector<glm::vec3>& positions, const glm::vec3& point, float reach)
{
    size_t nearest = SIZE_MAX;
    for (size_t face = 0; face < topology.faces.size(); ++face)
    {
        const auto& tri = topology.faces[face];
        if (tri[0] >= positions.size() || tri[1] >= positions.size() || tri[2] >= positions.size()) continue;
        const auto closest = MirrorWeightPaint::ClosestPoint(point, positions[tri[0]], positions[tri[1]], positions[tri[2]]);
        const float distance = glm::length(closest.point - point);
        if (distance < reach || (nearest == SIZE_MAX && distance <= reach)) { reach = distance; nearest = face; }
    }
    return nearest;
}

// A stroke without a mouse: where each point touches the connected surface
// below it, every vertex by the strongest dab. Empty when no point touches it.
inline std::vector<float> StrokeCoverage(const WeightPaintSurface::Topology& topology,
    const std::vector<glm::vec3>& positions, const std::vector<glm::vec3>& points,
    float radius, const Brush& brush)
{
    std::vector<float> coverage;
    for (const glm::vec3& point : points)
    {
        const size_t face = NearestFace(topology, positions, point, radius);
        if (face == SIZE_MAX) continue;
        const auto dab = WeightPaintSurface::Coverage(topology, positions, face, point, radius,
            [](const glm::vec3& offset) { return glm::length(offset); },
            [&](float distance, float edge) { return Falloff(brush, distance, edge); },
            [](size_t, const MirrorWeightPaint::TrianglePoint&) { return true; });
        coverage.resize(positions.size(), 0.f);
        for (size_t i = 0; i < coverage.size(); ++i) coverage[i] = std::max(coverage[i], dab[i]);
    }
    return coverage;
}
}
