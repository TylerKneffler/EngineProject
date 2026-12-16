#pragma once

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

// Vertex colour strokes in the mesh's own space, for painting without a mouse.
// The Scene View's brush measures in pixels and shares the falloff.
namespace Engine::Editor::Paint
{
// A vertex brush's strength at a distance from 0 to 1 (its edge): full up to
// hardness, then down to 0. falloff: 0 hard, 1 linear, 2 smooth.
inline float VertexBrushFalloff(float distance, float hardness, int falloff)
{
    if (distance > 1.f) return 0.f;
    if (distance <= hardness) return 1.f;
    if (falloff == 0 || hardness >= 1.f) return 0.f;
    const float amount = (1.f - distance) / (1.f - hardness);
    return falloff == 2 ? amount * amount * (3.f - 2.f * amount) : amount;
}

struct VertexColorBrush
{
    float color[4]{ 1.f, 1.f, 1.f, 1.f };
    bool alpha = false;         // paint color[3] too
    float radius = .1f;         // mesh units
    float strength = 1.f;
    float hardness = .5f;
    int falloff = 2;
    bool mirrorX = false;
};

// Mixes the brush's colour into a vertex; false when it has it already.
template<class Vertex>
bool MixVertexColor(Vertex& vertex, const VertexColorBrush& brush, float amount)
{
    bool changed = false;
    for (int channel = 0; channel < (brush.alpha ? 4 : 3); ++channel)
    {
        float& value = vertex.color[channel];
        const float result = std::clamp(value + (brush.color[channel] - value) * amount, 0.f, 1.f);
        changed |= std::abs(result - value) > 1e-6f;
        value = result;
    }
    return changed;
}

// The masked vertices, at the brush's strength. Returns how many changed.
template<class Vertex>
size_t FillVertexColors(std::vector<Vertex>& vertices, const VertexColorBrush& brush, const std::vector<char>& mask)
{
    size_t changed = 0;
    for (size_t index = 0; index < vertices.size() && index < mask.size(); ++index)
        if (mask[index] && MixVertexColor(vertices[index], brush, brush.strength)) ++changed;
    return changed;
}

// One stroke along the points: a vertex is painted once, by its distance from
// the line, however close together the points are. An empty mask paints all.
template<class Vertex>
size_t StrokeVertexColors(std::vector<Vertex>& vertices, const VertexColorBrush& brush,
    const std::vector<glm::vec3>& points, const std::vector<char>& mask = {})
{
    if (points.empty() || !(brush.radius > 0.f)) return 0;
    const auto distanceTo = [&](const glm::vec3& position)
    {
        float nearest = glm::distance(position, points.front());
        for (size_t index = 1; index < points.size(); ++index)
        {
            const glm::vec3 along = points[index] - points[index - 1];
            const float length = glm::dot(along, along);
            const float t = length > 0.f ? std::clamp(glm::dot(position - points[index - 1], along) / length, 0.f, 1.f) : 0.f;
            nearest = std::min(nearest, glm::distance(position, points[index - 1] + along * t));
        }
        return nearest;
    };
    size_t changed = 0;
    for (size_t index = 0; index < vertices.size(); ++index)
    {
        if (!mask.empty() && (index >= mask.size() || !mask[index])) continue;
        const auto& stored = vertices[index].pos;
        const glm::vec3 position(stored[0], stored[1], stored[2]);
        float distance = distanceTo(position);
        if (brush.mirrorX) distance = std::min(distance, distanceTo({ -position.x, position.y, position.z }));
        const float amount = brush.strength * VertexBrushFalloff(distance / brush.radius, brush.hardness, brush.falloff);
        if (amount > 0.f && MixVertexColor(vertices[index], brush, amount)) ++changed;
    }
    return changed;
}
}
