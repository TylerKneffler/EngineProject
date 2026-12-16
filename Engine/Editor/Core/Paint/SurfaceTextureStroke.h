#pragma once

#include "Editor/Core/Paint/MeshTexturePaint.h"
#include "Editor/Core/Paint/VertexColorStroke.h"
#include "Editor/Core/View/Templates/EditModes/Skeleton/MirrorWeightPaint.h"

#include <array>

// Texture strokes in the mesh's own space, for painting without a mouse. The
// Scene View's brush (MeshTexturePaint.h) measures in pixels; both put their
// colour on the texels with BlendTextureCoverage.
namespace Engine::Editor::Paint
{
struct SurfaceTextureBrush
{
    uint8_t color[4]{ 255, 255, 255, 255 };
    float radius = .1f;         // mesh units
    float strength = 1.f;
    float hardness = .5f;
    int falloff = 2;            // hard, linear, smooth
    int uvSet = 0;
    bool erase = false, alphaLock = false;
};

// The points of a stroke, close enough together for one even line.
inline std::vector<glm::vec3> SpacedPoints(const std::vector<glm::vec3>& points, float spacing)
{
    std::vector<glm::vec3> spaced;
    for (size_t index = 0; index < points.size(); ++index)
    {
        if (index)
        {
            const float length = glm::distance(points[index - 1], points[index]);
            const int steps = spacing > 0.f ? std::min(10000, static_cast<int>(std::ceil(length / spacing))) : 1;
            for (int step = 1; step < steps; ++step)
                spaced.push_back(glm::mix(points[index - 1], points[index], static_cast<float>(step) / static_cast<float>(steps)));
        }
        spaced.push_back(points[index]);
    }
    return spaced;
}

// The triangles of a mesh with what painting their texels needs.
template<class Vertex>
struct TextureFaces
{
    const std::vector<Vertex>& vertices;
    const std::vector<uint32_t>& indices;
    int uvSet = 0;

    size_t Count() const { return (indices.empty() ? vertices.size() : indices.size()) / 3; }
    bool Read(size_t face, std::array<glm::vec3, 3>& positions, std::array<glm::vec2, 3>& uvs) const
    {
        for (size_t corner = 0; corner < 3; ++corner)
        {
            const size_t id = indices.empty() ? face * 3 + corner : indices[face * 3 + corner];
            if (id >= vertices.size()) return false;
            const auto& vertex = vertices[id];
            const float* uv = uvSet == 0 ? vertex.uv : vertex.uv1;
            positions[corner] = { vertex.pos[0], vertex.pos[1], vertex.pos[2] };
            uvs[corner] = { uv[0], uv[1] };
            if (!std::isfinite(uv[0]) || !std::isfinite(uv[1])) return false;
        }
        return true;
    }
};

// The texture coordinate and the normal of the surface nearest to a point,
// within `reach`.
struct SurfacePoint { glm::vec2 uv{}; glm::vec3 normal{}; size_t face = 0; };
template<class Vertex>
std::optional<SurfacePoint> NearestSurface(const TextureFaces<Vertex>& faces, const glm::vec3& point, float reach)
{
    std::optional<SurfacePoint> nearest;
    std::array<glm::vec3, 3> p;
    std::array<glm::vec2, 3> uv;
    for (size_t face = 0; face < faces.Count(); ++face)
    {
        if (!faces.Read(face, p, uv)) continue;
        const glm::vec3 normal = glm::cross(p[1] - p[0], p[2] - p[0]);
        const float area = glm::length(normal);
        if (!(area > 0.f)) continue;
        const auto closest = MirrorWeightPaint::ClosestPoint(point, p[0], p[1], p[2]);
        const float distance = glm::distance(closest.point, point);
        if (distance > reach) continue;
        reach = distance;
        const glm::vec3& w = closest.barycentric;
        nearest = SurfacePoint{ uv[0] * w.x + uv[1] * w.y + uv[2] * w.z, normal / area, face };
    }
    return nearest;
}

inline size_t TexelAt(const glm::vec2& uv, uint32_t width, uint32_t height)
{
    const uint32_t x = std::min(width - 1, static_cast<uint32_t>((uv.x - std::floor(uv.x)) * width));
    const uint32_t y = std::min(height - 1, static_cast<uint32_t>((uv.y - std::floor(uv.y)) * height));
    return static_cast<size_t>(y) * width + x;
}

// Calls visit(texel, position) for the texels of a face; with a finite radius
// only for those around what the brush at `center` reaches.
template<class Visit>
void VisitFaceTexels(const std::array<glm::vec3, 3>& p, const std::array<glm::vec2, 3>& uv,
    uint32_t width, uint32_t height, const glm::vec3& center, float radius, Visit visit)
{
    const glm::vec2 size(static_cast<float>(width), static_cast<float>(height));
    const glm::vec2 a = uv[0] * size, b = uv[1] * size, c = uv[2] * size;
    const float area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
    if (!(std::abs(area) > 1e-6f)) return;
    glm::vec2 low = glm::min(a, glm::min(b, c)), high = glm::max(a, glm::max(b, c));
    if (std::isfinite(radius))
    {
        // How fast the texture runs along the face bounds what the brush reaches.
        const glm::vec3 e1 = p[1] - p[0], e2 = p[2] - p[0];
        const float c11 = glm::dot(e1, e1), c12 = glm::dot(e1, e2), c22 = glm::dot(e2, e2);
        const float determinant = c11 * c22 - c12 * c12;
        if (!(determinant > 0.f)) return;
        const glm::vec3 alongB = (e1 * c22 - e2 * c12) / determinant, alongC = (e2 * c11 - e1 * c12) / determinant;
        const glm::vec3 w = MirrorWeightPaint::ClosestPoint(center, p[0], p[1], p[2]).barycentric;
        const glm::vec2 middle = a * w.x + b * w.y + c * w.z;
        const glm::vec2 reach(glm::length(alongB * (b.x - a.x) + alongC * (c.x - a.x)) * radius,
            glm::length(alongB * (b.y - a.y) + alongC * (c.y - a.y)) * radius);
        low = glm::max(low, middle - reach);
        high = glm::min(high, middle + reach);
    }
    const glm::vec2 slopeB((c.y - a.y) / area, (a.x - c.x) / area), slopeC((a.y - b.y) / area, (b.x - a.x) / area);
    // Half a texel past each edge, so that neighbouring faces leave no seam.
    const float marginA = .5f * glm::length(slopeB + slopeC), marginB = .5f * glm::length(slopeB), marginC = .5f * glm::length(slopeC);
    for (float y = std::floor(low.y) + .5f; y < high.y + 1.f; y += 1.f)
        for (float x = std::floor(low.x) + .5f; x < high.x + 1.f; x += 1.f)
        {
            const glm::vec2 offset = glm::vec2(x, y) - a;
            const float wb = glm::dot(slopeB, offset), wc = glm::dot(slopeC, offset), wa = 1.f - wb - wc;
            if (wa < -marginA || wb < -marginB || wc < -marginC) continue;
            visit(TexelAt(glm::vec2(x, y) / size, width, height), p[0] * wa + p[1] * wb + p[2] * wc);
        }
}

// How strongly a stroke covers each texel, once however close together its
// points are. A dab stays on the side of the surface it touches. `mask` limits
// it to some faces; empty: all. False when no point touches the surface.
template<class Vertex>
bool CoverTextureStroke(const TextureFaces<Vertex>& faces, uint32_t width, uint32_t height,
    const std::vector<glm::vec3>& points, const SurfaceTextureBrush& brush, const std::vector<char>& mask,
    std::unordered_map<size_t, float>& coverage)
{
    if (!width || !height || !(brush.radius > 0.f)) return false;
    bool touched = false;
    std::array<glm::vec3, 3> p;
    std::array<glm::vec2, 3> uv;
    for (const glm::vec3& point : SpacedPoints(points, brush.radius * .2f))
    {
        const auto surface = NearestSurface(faces, point, brush.radius);
        if (!surface) continue;
        touched = true;
        for (size_t face = 0; face < faces.Count(); ++face)
        {
            if (!mask.empty() && (face >= mask.size() || !mask[face])) continue;
            if (!faces.Read(face, p, uv)) continue;
            const glm::vec3 normal = glm::cross(p[1] - p[0], p[2] - p[0]);
            if (glm::dot(normal, surface->normal) < -.2f * glm::length(normal)) continue;   // the far side of a thin part
            if (glm::distance(MirrorWeightPaint::ClosestPoint(point, p[0], p[1], p[2]).point, point) > brush.radius) continue;
            VisitFaceTexels(p, uv, width, height, point, brush.radius, [&](size_t texel, const glm::vec3& position)
            {
                const float amount = brush.strength * VertexBrushFalloff(glm::distance(position, point) / brush.radius,
                    brush.hardness, brush.falloff);
                if (amount <= 0.f) return;
                float& covered = coverage[texel];
                covered = std::max(covered, amount);
            });
        }
    }
    return touched;
}

// The whole of the masked faces, at the brush's strength.
template<class Vertex>
void CoverTextureFaces(const TextureFaces<Vertex>& faces, uint32_t width, uint32_t height,
    const SurfaceTextureBrush& brush, const std::vector<char>& mask, std::unordered_map<size_t, float>& coverage)
{
    std::array<glm::vec3, 3> p;
    std::array<glm::vec2, 3> uv;
    for (size_t face = 0; face < faces.Count() && face < mask.size(); ++face)
        if (mask[face] && faces.Read(face, p, uv))
            VisitFaceTexels(p, uv, width, height, {}, std::numeric_limits<float>::infinity(),
                [&](size_t texel, const glm::vec3&) { coverage[texel] = brush.strength; });
}
}
