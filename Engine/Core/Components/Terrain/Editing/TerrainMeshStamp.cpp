#include "Core/Components/Terrain/Editing/TerrainMeshStamp.h"

#include "Core/Components/Terrain/Volume/TerrainVolumeBuild.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <tuple>
#include <unordered_map>

namespace Engine::Components
{
namespace
{
float Cross2(const glm::vec2& a, const glm::vec2& b) { return a.x * b.y - a.y * b.x; }

float SignedArea(const std::vector<glm::vec2>& points)
{
    float area = 0.f;
    for (size_t i = 0; i < points.size(); ++i)
        area += Cross2(points[i], points[(i + 1) % points.size()]);
    return .5f * area;
}

std::vector<glm::vec2> Flat(const std::vector<glm::vec3>& points)
{
    std::vector<glm::vec2> flat;
    flat.reserve(points.size());
    for (const auto& p : points) flat.emplace_back(p.x, p.z);
    return flat;
}

// Convex hull (x, z), counter-clockwise (Andrew's monotone chain).
std::vector<size_t> Hull(const std::vector<glm::vec3>& points)
{
    std::vector<size_t> order(points.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return points[a].x < points[b].x || (points[a].x == points[b].x && points[a].z < points[b].z); });
    if (order.size() < 3) return order;
    const auto turn = [&](size_t o, size_t a, size_t b) {
        return Cross2(glm::vec2(points[a].x - points[o].x, points[a].z - points[o].z),
            glm::vec2(points[b].x - points[o].x, points[b].z - points[o].z)); };
    std::vector<size_t> hull(2 * order.size());
    size_t k = 0;
    for (size_t i = 0; i < order.size(); ++i)
    {
        while (k >= 2 && turn(hull[k - 2], hull[k - 1], order[i]) <= 0.f) --k;
        hull[k++] = order[i];
    }
    for (size_t i = order.size() - 1, lower = k + 1; i-- > 0;)
    {
        while (k >= lower && turn(hull[k - 2], hull[k - 1], order[i]) <= 0.f) --k;
        hull[k++] = order[i];
    }
    hull.resize(k > 1 ? k - 1 : k);
    return hull;
}

using Vertex = Mesh::Vertex;
constexpr size_t VertexFloats = sizeof(Vertex) / sizeof(float);
static_assert(sizeof(Vertex) % sizeof(float) == 0, "terrain vertices are all floats");

Vertex Lerp(const Vertex& a, const Vertex& b, float t)
{
    Vertex result = a;
    const auto* fa = reinterpret_cast<const float*>(&a);
    const auto* fb = reinterpret_cast<const float*>(&b);
    auto* fr = reinterpret_cast<float*>(&result);
    for (size_t i = 0; i < VertexFloats; ++i) fr[i] = fa[i] + (fb[i] - fa[i]) * t;
    glm::vec3 normal(result.normal[0], result.normal[1], result.normal[2]);
    const float length = glm::length(normal);
    if (length > 1e-6f) normal /= length;
    else normal = glm::vec3(0.f, 1.f, 0.f);
    result.normal[0] = normal.x; result.normal[1] = normal.y; result.normal[2] = normal.z;
    return result;
}

glm::vec3 Position(const Vertex& v) { return {v.pos[0], v.pos[1], v.pos[2]}; }
glm::vec2 Flat(const Vertex& v) { return {v.pos[0], v.pos[2]}; }

bool PositionLess(const Vertex& a, const Vertex& b)
{
    return std::tie(a.pos[0], a.pos[1], a.pos[2]) < std::tie(b.pos[0], b.pos[1], b.pos[2]);
}

bool InsidePolygon(const std::vector<glm::vec2>& polygon, const glm::vec2& p)
{
    bool inside = false;
    for (size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++)
    {
        const glm::vec2& a = polygon[i], & b = polygon[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x)
            inside = !inside;
    }
    return inside;
}

// Points of a terrain triangle being cut: the original edge a point lies on
// (its two original vertices), so a split of any part of that edge is
// computed from the whole edge, the same way in the chunk across it.
struct EdgeOf
{
    uint32_t a = UINT32_MAX, b = UINT32_MAX;   // UINT32_MAX: inside the triangle
};
}

std::shared_ptr<TerrainStampShape> TerrainStampShape::FromTriangles(const std::vector<glm::vec3>& positions)
{
    const size_t count = positions.size() / 3;
    if (!count) return nullptr;
    auto shape = std::make_shared<TerrainStampShape>();
    shape->minimum = glm::vec3(1e30f);
    shape->maximum = glm::vec3(-1e30f);
    for (const auto& p : positions)
    {
        shape->minimum = glm::min(shape->minimum, p);
        shape->maximum = glm::max(shape->maximum, p);
    }
    const float extent = glm::length(shape->maximum - shape->minimum);
    if (!(extent > 0.f) || !std::isfinite(extent)) return nullptr;
    // Weld by position (imported meshes split vertices along hard edges).
    const float quantum = std::max(extent * 1e-6f, 1e-5f);
    std::map<std::tuple<long long, long long, long long>, uint32_t> weld;
    std::vector<glm::vec3> welded;
    std::vector<uint32_t> corner(count * 3);
    for (size_t i = 0; i < count * 3; ++i)
    {
        const glm::vec3& p = positions[i];
        const auto key = std::make_tuple(std::llround(p.x / quantum), std::llround(p.y / quantum),
            std::llround(p.z / quantum));
        auto [found, added] = weld.emplace(key, uint32_t(welded.size()));
        if (added) welded.push_back(p);
        corner[i] = found->second;
    }
    // Open edges: used by one triangle (either way round).
    std::map<std::pair<uint32_t, uint32_t>, int> uses;
    for (size_t t = 0; t < count; ++t)
        for (int k = 0; k < 3; ++k)
        {
            const uint32_t a = corner[t * 3 + k], b = corner[t * 3 + (k + 1) % 3];
            if (a == b) continue;
            ++uses[{std::min(a, b), std::max(a, b)}];
        }
    std::unordered_multimap<uint32_t, uint32_t> next;   // open edges, as the triangles run
    for (size_t t = 0; t < count; ++t)
        for (int k = 0; k < 3; ++k)
        {
            const uint32_t a = corner[t * 3 + k], b = corner[t * 3 + (k + 1) % 3];
            if (a != b && uses[{std::min(a, b), std::max(a, b)}] == 1) next.emplace(a, b);
        }
    // Chain them into loops; keep the one with the largest area seen from above.
    std::vector<uint32_t> best;
    float bestArea = 0.f;
    while (!next.empty())
    {
        auto start = next.begin();
        std::vector<uint32_t> loop{start->first};
        uint32_t at = start->second;
        next.erase(start);
        while (at != loop.front() && loop.size() <= welded.size())
        {
            loop.push_back(at);
            const auto found = next.find(at);
            if (found == next.end()) { loop.clear(); break; }   // not closed
            at = found->second;
            next.erase(found);
        }
        if (loop.size() < 3) continue;
        std::vector<glm::vec3> points;
        for (uint32_t i : loop) points.push_back(welded[i]);
        const float area = std::abs(SignedArea(Flat(points)));
        if (area > bestArea) { bestArea = area; best = std::move(loop); }
    }
    const float minimumArea = 1e-4f * std::max(extent * extent, 1e-6f);
    if (bestArea > minimumArea)
    {
        shape->open = true;
        for (uint32_t i : best) shape->border.push_back(welded[i]);
    }
    else
    {
        // Closed: the outline seen from above.
        for (size_t i : Hull(welded)) shape->border.push_back(glm::vec3(welded[i].x, shape->minimum.y, welded[i].z));
        if (shape->border.size() < 3 || std::abs(SignedArea(Flat(shape->border))) <= minimumArea) return nullptr;
    }
    // Counter-clockwise in (x, z), without repeated points. Points above one
    // another stay (the border running down a curb's face): seen from above
    // that part has no length, and the strip closes it with one triangle.
    if (SignedArea(Flat(shape->border)) < 0.f) std::reverse(shape->border.begin(), shape->border.end());
    for (size_t i = 0; i < shape->border.size() && shape->border.size() > 3;)
    {
        const size_t j = (i + 1) % shape->border.size();
        if (glm::length(shape->border[i] - shape->border[j]) < quantum)
            shape->border.erase(shape->border.begin() + std::ptrdiff_t(j));
        else ++i;
    }
    return shape;
}

std::shared_ptr<const TerrainStampShape> TerrainStampShape::Get(const std::string& meshPath)
{
    if (meshPath.empty()) return nullptr;
    static std::mutex mutex;
    static std::map<std::string, std::shared_ptr<const TerrainStampShape>> cache;
    const std::string key = Mesh::ResolveFilePath(meshPath);
    {
        std::lock_guard lock(mutex);
        if (const auto found = cache.find(key); found != cache.end()) return found->second;
    }
    std::shared_ptr<const TerrainStampShape> shape;
    try
    {
        Mesh mesh;
        mesh.LoadFromFile(meshPath);
        const auto& vertices = mesh.GetVertices();
        const auto& indices = mesh.GetIndices();
        std::vector<glm::vec3> positions;
        const auto add = [&](size_t i) {
            if (i < vertices.size()) positions.emplace_back(vertices[i].pos[0], vertices[i].pos[1], vertices[i].pos[2]);
        };
        if (!indices.empty())
        {
            for (size_t i = 0; i + 2 < indices.size(); i += 3)
                if (indices[i] < vertices.size() && indices[i + 1] < vertices.size() && indices[i + 2] < vertices.size())
                    for (int k = 0; k < 3; ++k) add(indices[i + k]);
        }
        else
            for (size_t i = 0; i < vertices.size() / 3 * 3; ++i) add(i);
        shape = FromTriangles(positions);
        if (!shape) std::fprintf(stderr, "[TerrainMeshStamp] %s: no border found\n", meshPath.c_str());
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "[TerrainMeshStamp] mesh %s: %s\n", meshPath.c_str(), error.what());
    }
    std::lock_guard lock(mutex);
    return cache.emplace(key, shape).first->second;
}

glm::vec3 TerrainStampEulerRadians(const TerrainVolumeEdit& edit)
{
    return glm::vec3(0.f, glm::radians(edit.yaw), 0.f);
}

bool PlaceTerrainStamp(const TerrainVolumeEdit& edit, TerrainStampCut& cut)
{
    if (edit.shape != TerrainVolumeEdit::Shape::Mesh || !edit.stitch || !edit.stampShape) return false;
    const TerrainStampShape& shape = *edit.stampShape;
    if (shape.border.size() < 3) return false;
    // The same frame as the mesh edit's density (TerrainVolumeBuild.cpp
    // MeshWorld) and the drawn object (Euler y): turned yaw about y, scaled.
    const float angle = glm::radians(edit.yaw), c = std::cos(angle), s = std::sin(angle);
    const glm::vec3 scale = edit.b;
    const auto place = [&](const glm::vec3& local) {
        const glm::vec3 scaled = local * scale;
        return edit.a + glm::vec3(c * scaled.x + s * scaled.z, scaled.y, -s * scaled.x + c * scaled.z);
    };
    std::vector<glm::vec3> border;
    for (const auto& point : shape.border) border.push_back(place(point));
    if (!MakeTerrainStampCut(std::move(border), edit.band, !shape.open, cut)) return false;
    float yLow = 1e30f, yHigh = -1e30f;
    for (int corner = 0; corner < 8; ++corner)
    {
        const glm::vec3 local((corner & 1) ? shape.maximum.x : shape.minimum.x,
            (corner & 2) ? shape.maximum.y : shape.minimum.y, (corner & 4) ? shape.maximum.z : shape.minimum.z);
        const float y = place(local).y;
        yLow = std::min(yLow, y); yHigh = std::max(yHigh, y);
    }
    const float margin = std::max(std::max(edit.band, .02f), 2.f) + 2.f;
    cut.yLow = yLow - margin;
    cut.yHigh = yHigh + margin;
    return true;
}

bool MakeTerrainStampCut(std::vector<glm::vec3> border, float band, bool flat, TerrainStampCut& cut)
{
    cut = {};
    if (border.size() < 3 || std::abs(SignedArea(Flat(border))) < 1e-8f) return false;
    cut.flat = flat;
    cut.inner = std::move(border);
    // A mirroring scale (or a border given clockwise) turns the loop round.
    if (SignedArea(Flat(cut.inner)) < 0.f) std::reverse(cut.inner.begin(), cut.inner.end());
    // Grown by the band: each point along the mitre of its two edges'
    // outward normals (counter-clockwise: (dz, -dx)).
    // At least 2 cm: where the border runs straight down (a curb's face at a
    // piece's end) the strip closes it with a triangle from a terrain vertex
    // beside it, which needs the footprint a little outside the border.
    band = std::max(band, .02f);
    const size_t n = cut.inner.size();
    cut.outer.resize(n);
    for (size_t i = 0; i < n; ++i)
    {
        const glm::vec2 p(cut.inner[i].x, cut.inner[i].z);
        // The nearest points before and after with another x, z (a curb's
        // vertical step has none), so points above one another grow alike.
        const auto flatAt = [&](size_t k) { return glm::vec2(cut.inner[k % n].x, cut.inner[k % n].z); };
        glm::vec2 previous = p, following = p;
        for (size_t k = 1; k < n && glm::length(previous - p) <= 1e-6f; ++k) previous = flatAt(i + n - k);
        for (size_t k = 1; k < n && glm::length(following - p) <= 1e-6f; ++k) following = flatAt(i + k);
        const auto outward = [](glm::vec2 d) {
            const float length = glm::length(d);
            return length > 1e-9f ? glm::vec2(d.y, -d.x) / length : glm::vec2(0.f);
        };
        const glm::vec2 n0 = outward(p - previous), n1 = outward(following - p);
        glm::vec2 mitre = n0 + n1;
        const float length = glm::length(mitre);
        mitre = length > 1e-6f ? mitre / length : n0;
        const float along = std::max(glm::dot(mitre, n0), .25f);   // sharp corners: at most 4 x band
        cut.outer[i] = p + mitre * (band / along);
    }
    cut.low = glm::vec2(1e30f);
    cut.high = glm::vec2(-1e30f);
    for (const auto& p : cut.outer) { cut.low = glm::min(cut.low, p); cut.high = glm::max(cut.high, p); }
    float yLow = 1e30f, yHigh = -1e30f;
    for (const auto& p : cut.inner) { yLow = std::min(yLow, p.y); yHigh = std::max(yHigh, p.y); }
    const float margin = std::max(band, 2.f) + 2.f;
    cut.yLow = yLow - margin;
    cut.yHigh = yHigh + margin;
    return true;
}

namespace
{
// Whether a polygon (x, z; counter-clockwise) turns the same way at every corner
// (collinear points, such as strip points along an edge, allowed).
bool ConvexInPlan(const std::vector<glm::vec3>& polygon)
{
    const size_t n = polygon.size();
    for (size_t i = 0; i < n; ++i)
    {
        const glm::vec3& a = polygon[i], & b = polygon[(i + 1) % n], & c = polygon[(i + 2) % n];
        const float cross = (b.x - a.x) * (c.z - b.z) - (b.z - a.z) * (c.x - b.x);
        if (cross < -1e-6f) return false;
    }
    return true;
}

// Ear clipping of a simple polygon (vertex indices, counter-clockwise in x, z): triangles
// (a, b, c) counter-clockwise. Collinear corners are dropped without a triangle.
void EarClipInPlan(const std::vector<Mesh::Vertex>& vertices, std::vector<uint32_t> ring,
    std::vector<uint32_t>& triangles)
{
    const auto at = [&](uint32_t v) { return glm::vec2(vertices[v].pos[0], vertices[v].pos[2]); };
    const auto cross = [](glm::vec2 a, glm::vec2 b, glm::vec2 c) {
        return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); };
    size_t guard = ring.size() * ring.size() + 8;
    while (ring.size() > 3 && guard-- > 0)
    {
        const size_t n = ring.size();
        bool clipped = false;
        for (size_t i = 0; i < n && !clipped; ++i)
        {
            const uint32_t ia = ring[(i + n - 1) % n], ib = ring[i], ic = ring[(i + 1) % n];
            const glm::vec2 a = at(ia), b = at(ib), c = at(ic);
            const float turn = cross(a, b, c);
            if (std::abs(turn) <= 1e-7f) { ring.erase(ring.begin() + std::ptrdiff_t(i)); clipped = true; break; }
            if (turn < 0.f) continue;   // reflex
            bool inside = false;
            for (size_t k = 0; k < n && !inside; ++k)
            {
                const uint32_t v = ring[k];
                if (v == ia || v == ib || v == ic) continue;
                const glm::vec2 p = at(v);
                if (p == a || p == b || p == c) continue;
                inside = cross(a, b, p) >= 0.f && cross(b, c, p) >= 0.f && cross(c, a, p) >= 0.f;
            }
            if (inside) continue;
            triangles.insert(triangles.end(), {ia, ib, ic});
            ring.erase(ring.begin() + std::ptrdiff_t(i));
            clipped = true;
        }
        if (!clipped) break;   // not simple: leave the rest open
    }
    if (ring.size() == 3 && std::abs(cross(at(ring[0]), at(ring[1]), at(ring[2]))) > 1e-7f)
        triangles.insert(triangles.end(), {ring[0], ring[1], ring[2]});
}
}

size_t FillTerrainStampInteriors(std::vector<Mesh::Vertex>& vertices, std::vector<uint32_t>& indices,
    const std::vector<TerrainStampCut>& cuts, std::vector<uint32_t>* touched, const glm::vec2* clipLow,
    const glm::vec2* clipHigh)
{
    if (vertices.empty() || indices.size() < 3) return 0;
    // The surface's winding: whether its upward triangles (by their vertex
    // normal) list their corners so that (b - a) x (c - a) points up.
    bool upPositive = true;
    for (size_t t = 0; t + 2 < indices.size(); t += 3)
    {
        const glm::vec3 a = Position(vertices[indices[t]]), b = Position(vertices[indices[t + 1]]),
            c = Position(vertices[indices[t + 2]]);
        const glm::vec3 face = glm::cross(b - a, c - a);
        if (vertices[indices[t]].normal[1] < .7f || std::abs(face.y) < 1e-6f) continue;
        upPositive = face.y > 0.f;
        break;
    }
    const size_t surfaceCount = vertices.size();
    // A surface vertex lending its attributes to a fill point (paint is
    // applied by position afterwards where the caller paints).
    const auto nearestTo = [&](const glm::vec3& point) {
        size_t nearest = 0;
        float best = 1e30f;
        const glm::vec2 flat(point.x, point.z);
        for (size_t v = 0; v < surfaceCount; ++v)
        {
            const float d = glm::length(Flat(vertices[v]) - flat);
            if (d < best) { best = d; nearest = v; }
        }
        return nearest;
    };
    // Candidates for points the stitch put along a border's edges (its strip
    // vertices): the fill takes them in, so no T-junction is left where
    // fill and strip meet.
    std::vector<uint32_t> candidates;
    if (touched)
        for (const uint32_t v : *touched)
            if (v < surfaceCount) candidates.push_back(v);
    size_t added = 0;
    for (const auto& cut : cuts)
    {
        if (!cut.fill || cut.inner.size() < 3) continue;
        if (clipLow && clipHigh && (cut.high.x < clipLow->x || cut.low.x > clipHigh->x ||
            cut.high.y < clipLow->y || cut.low.y > clipHigh->y)) continue;
        const auto count = static_cast<uint32_t>(cut.inner.size());
        // Strip points on each border edge k (inner[k] to inner[k + 1]), by
        // their share along it.
        std::vector<std::vector<std::pair<float, glm::vec3>>> onEdge(count);
        for (const uint32_t v : candidates)
        {
            const glm::vec3 x = Position(vertices[v]);
            if (x.x < cut.low.x || x.x > cut.high.x || x.z < cut.low.y || x.z > cut.high.y) continue;
            for (uint32_t k = 0; k < count; ++k)
            {
                const glm::vec3& a = cut.inner[k], & b = cut.inner[(k + 1) % count];
                // A flat cut's strip points take the terrain's height: matched in (x, z).
                const glm::vec3 plan = cut.flat ? glm::vec3(1.f, 0.f, 1.f) : glm::vec3(1.f);
                const glm::vec3 d = (b - a) * plan;
                const float lengthSquared = glm::dot(d, d);
                if (lengthSquared < 1e-12f) continue;
                const float t = glm::dot((x - a) * plan, d) / lengthSquared;
                if (t <= 1e-4f || t >= 1.f - 1e-4f) continue;
                if (glm::length((x - a) * plan - d * t) > 2e-4f) continue;
                onEdge[k].push_back({t, x});
                break;
            }
        }
        for (auto& points : onEdge)
        {
            std::sort(points.begin(), points.end(), [](const auto& l, const auto& r) { return l.first < r.first; });
            points.erase(std::unique(points.begin(), points.end(),
                [](const auto& l, const auto& r) { return std::abs(l.first - r.first) < 1e-6f; }), points.end());
        }
        // A flat cut's corners at the height the stitch gave them (the terrain's, never
        // under flatFloor), where this chunk has them.
        std::vector<glm::vec3> border = cut.inner;
        if (cut.flat)
            for (auto& corner : border)
            {
                float top = -1e30f;
                for (const uint32_t v : candidates)
                {
                    const glm::vec3 x = Position(vertices[v]);
                    if (std::abs(x.x - corner.x) <= 2e-4f && std::abs(x.z - corner.z) <= 2e-4f) top = std::max(top, x.y);
                }
                if (top > -1e29f) corner.y = top;
                else corner.y = std::max(corner.y, cut.flatFloor);
            }
        // The border's pieces, each counter-clockwise in (x, z): a strip's
        // quads (i, i + 1, n - 2 - i, n - 1 - i), else the whole border.
        // A piece's edges that are border edges carry their strip points.
        std::vector<std::vector<glm::vec3>> pieces;
        const auto walk = [&](std::vector<glm::vec3>& piece, uint32_t from, uint32_t to) {
            piece.push_back(border[from]);
            if ((from + 1) % count == to)
                for (const auto& [t, x] : onEdge[from]) piece.push_back(x);
        };
        if (cut.fillStrip && count % 2 == 0)
            for (uint32_t i = 0; i + 1 < count / 2; ++i)
            {
                const uint32_t j = count - 1 - i;
                std::vector<glm::vec3> piece;
                walk(piece, i, i + 1);
                walk(piece, i + 1, j - 1);
                walk(piece, j - 1, j);
                walk(piece, j, i);
                pieces.push_back(std::move(piece));
            }
        else
        {
            std::vector<glm::vec3> piece;
            for (uint32_t k = 0; k < count; ++k) walk(piece, k, (k + 1) % count);
            pieces.push_back(std::move(piece));
        }
        // One normal for the cut (Newell), facing up.
        glm::vec3 normal(0.f);
        for (size_t i = 0; i < cut.inner.size(); ++i)
        {
            const glm::vec3& p = cut.inner[i], & q = cut.inner[(i + 1) % cut.inner.size()];
            normal += glm::vec3((p.y - q.y) * (p.z + q.z), (p.z - q.z) * (p.x + q.x), (p.x - q.x) * (p.y + q.y));
        }
        if (normal.y < 0.f) normal = -normal;
        normal = glm::length(normal) > 1e-9f ? glm::normalize(normal) : glm::vec3(0.f, 1.f, 0.f);
        for (auto& polygon : pieces)
        {
            if (clipLow && clipHigh)
            {
                // Sutherland-Hodgman against the rectangle (x, z); heights
                // interpolated along the edges. Neighbours clip the same
                // piece in the same order, so they make the same points.
                const auto clip = [&](int axis, float bound, bool keepAbove) {
                    std::vector<glm::vec3> out;
                    for (size_t i = 0; i < polygon.size(); ++i)
                    {
                        const glm::vec3& p = polygon[i], & q = polygon[(i + 1) % polygon.size()];
                        const float pv = axis == 0 ? p.x : p.z, qv = axis == 0 ? q.x : q.z;
                        const bool pIn = keepAbove ? pv >= bound : pv <= bound;
                        const bool qIn = keepAbove ? qv >= bound : qv <= bound;
                        if (pIn) out.push_back(p);
                        if (pIn != qIn) out.push_back(p + (q - p) * ((bound - pv) / (qv - pv)));
                    }
                    polygon = std::move(out);
                };
                clip(0, clipLow->x, true);
                if (polygon.size() >= 3) clip(0, clipHigh->x, false);
                if (polygon.size() >= 3) clip(1, clipLow->y, true);
                if (polygon.size() >= 3) clip(1, clipHigh->y, false);
            }
            // Points repeated by the clip (a corner on the rectangle's edge).
            for (size_t i = 0; i < polygon.size() && polygon.size() >= 3;)
            {
                if (glm::length(polygon[i] - polygon[(i + 1) % polygon.size()]) < 1e-6f)
                    polygon.erase(polygon.begin() + std::ptrdiff_t(i));
                else ++i;
            }
            if (polygon.size() < 3) continue;
            glm::vec3 faceNormal = normal;
            const auto addVertex = [&](const glm::vec3& point) {
                Vertex vertex = vertices[nearestTo(point)];
                vertex.pos[0] = point.x; vertex.pos[1] = point.y; vertex.pos[2] = point.z;
                vertex.normal[0] = faceNormal.x; vertex.normal[1] = faceNormal.y; vertex.normal[2] = faceNormal.z;
                vertices.push_back(vertex);
                if (touched) touched->push_back(static_cast<uint32_t>(vertices.size() - 1));
                return static_cast<uint32_t>(vertices.size() - 1);
            };
            if (cut.pitDepth > 0.f)
            {
                // Dug out: a wall down from each border edge (not the clip rectangle's: a
                // neighbour's piece goes on there) facing into the pit, and the floor
                // pitDepth under the border's lowest point.
                float lowest = 1e30f;
                for (const auto& point : cut.inner) lowest = std::min(lowest, point.y);
                const float floorY = lowest - cut.pitDepth;
                const auto onClip = [&](const glm::vec3& p, const glm::vec3& q) {
                    if (!clipLow || !clipHigh) return false;
                    const auto same = [](float u, float v, float bound) {
                        return std::abs(u - bound) <= 1e-5f && std::abs(v - bound) <= 1e-5f; };
                    return same(p.x, q.x, clipLow->x) || same(p.x, q.x, clipHigh->x) ||
                        same(p.z, q.z, clipLow->y) || same(p.z, q.z, clipHigh->y);
                };
                for (size_t i = 0; i < polygon.size(); ++i)
                {
                    const glm::vec3 p = polygon[i], q = polygon[(i + 1) % polygon.size()];
                    if (onClip(p, q) || std::max(p.y, q.y) <= floorY + 1e-4f) continue;
                    const glm::vec2 d(q.x - p.x, q.z - p.z);
                    if (glm::length(d) < 1e-6f) continue;
                    const glm::vec2 in = glm::vec2(-d.y, d.x) / glm::length(d);   // counter-clockwise: inward
                    faceNormal = glm::vec3(in.x, 0.f, in.y);
                    const uint32_t a = addVertex(p), b = addVertex(q);
                    const uint32_t c = addVertex(glm::vec3(q.x, floorY, q.z)), e = addVertex(glm::vec3(p.x, floorY, p.z));
                    // (b - a) x (c - a) along the normal on the surface's front faces when upPositive.
                    const glm::vec3 face = glm::cross(q - p, glm::vec3(q.x, floorY, q.z) - p);
                    const bool along = glm::dot(face, faceNormal) > 0.f;
                    if (along == upPositive) indices.insert(indices.end(), {a, b, c, a, c, e});
                    else indices.insert(indices.end(), {a, c, b, a, e, c});
                    added += 2;
                }
                faceNormal = glm::vec3(0.f, 1.f, 0.f);
                for (auto& point : polygon) point.y = floorY;
            }
            // A concave piece (a building's L- or U-shaped pad, BuildingAssembly::
            // stampGround): ear-clipped, as a fan from its centre would cover the
            // notch. Convex pieces keep the fan (curbs: unchanged).
            if (!ConvexInPlan(polygon))
            {
                std::vector<uint32_t> ring;
                for (const auto& point : polygon) ring.push_back(addVertex(point));
                std::vector<uint32_t> triangles;
                EarClipInPlan(vertices, ring, triangles);
                for (size_t t = 0; t + 2 < triangles.size(); t += 3)
                {
                    // Counter-clockwise in (x, z), as the fan's (c, k, k + 1).
                    if (upPositive) indices.insert(indices.end(), {triangles[t], triangles[t + 2], triangles[t + 1]});
                    else indices.insert(indices.end(), {triangles[t], triangles[t + 1], triangles[t + 2]});
                    ++added;
                }
                continue;
            }
            // A fan from the piece's centre: points along its edges (strip
            // points, clip points) make no slivers.
            glm::vec3 centre(0.f);
            for (const auto& point : polygon) centre += point;
            const uint32_t middle = addVertex(centre / float(polygon.size()));
            const uint32_t first = static_cast<uint32_t>(vertices.size());
            for (const auto& point : polygon) addVertex(point);
            // Counter-clockwise in (x, z): (c, k, k + 1) has (b - a) x (c - a) pointing down.
            const auto size = static_cast<uint32_t>(polygon.size());
            for (uint32_t k = 0; k < size; ++k)
            {
                const uint32_t a = first + k, b = first + (k + 1) % size;
                if (upPositive) indices.insert(indices.end(), {middle, b, a});
                else indices.insert(indices.end(), {middle, a, b});
                ++added;
            }
        }
    }
    return added;
}

bool StitchTerrainStamps(std::vector<Mesh::Vertex>& vertices, std::vector<uint32_t>& indices,
    const std::vector<TerrainStampCut>& cuts, std::vector<uint32_t>* touched)
{
    constexpr float Eps = 1e-4f;   // metres: a point this close to a line lies on it
    // Every stamp's footprint points, one list: point g starts footprint
    // edge g, which ends at Next(g) of the same stamp. All stamps are cut in
    // one pass, so overlapping footprints act as their union: terrain inside
    // any of them goes, and strips run only along the union's outline.
    std::vector<size_t> cutOf, base;
    for (size_t c = 0; c < cuts.size(); ++c)
    {
        base.push_back(cutOf.size());
        if (cuts[c].outer.size() >= 3) cutOf.insert(cutOf.end(), cuts[c].outer.size(), c);
    }
    const size_t points = cutOf.size();
    if (!points) return false;
    const auto local = [&](size_t g) { return g - base[cutOf[g]]; };
    const auto Next = [&](size_t g) {
        const size_t c = cutOf[g];
        return base[c] + (local(g) + 1) % cuts[c].outer.size();
    };
    const auto outerAt = [&](size_t g) { return cuts[cutOf[g]].outer[local(g)]; };
    // Each footprint edge's line: start, unit direction, length.
    std::vector<glm::vec2> origin(points), direction(points);
    std::vector<float> length(points);
    for (size_t g = 0; g < points; ++g)
    {
        origin[g] = outerAt(g);
        const glm::vec2 d = outerAt(Next(g)) - origin[g];
        length[g] = glm::length(d);
        direction[g] = length[g] > 1e-9f ? d / length[g] : glm::vec2(1.f, 0.f);
    }
    const auto side = [&](size_t g, const glm::vec2& p) { return Cross2(direction[g], p - origin[g]); };
    const auto along = [&](size_t g, const glm::vec2& p) {
        return glm::dot(p - origin[g], direction[g]) / std::max(length[g], 1e-9f); };
    // Split points, shared by the pieces and triangles that meet there.
    std::map<std::tuple<uint32_t, uint32_t, size_t>, uint32_t> splits;
    // Strip points on a stamp's border, by terrain vertex and border point
    // (kind 0) or border edge (kind 1).
    std::map<std::tuple<uint32_t, int, size_t>, uint32_t> stampSide;
    // Terrain vertices made at footprint corners (the fan centres).
    std::vector<uint32_t> cornerVertex(points, UINT32_MAX);
    std::unordered_map<uint32_t, EdgeOf> edgeOf;   // split points: the original edge under them
    std::vector<uint32_t> output;
    output.reserve(indices.size() + 64);
    bool cutAny = false;
    std::vector<size_t> active, candidates;
    // Where each strip ends at a terrain vertex: its footprint edge and its
    // point on the border (stamps meeting: the gap between their strips).
    struct StripEnd { size_t g; uint32_t q; };
    std::unordered_map<uint32_t, std::vector<StripEnd>> stripEnds;
    const auto add = [&](const Vertex& v) {
        vertices.push_back(v);
        const uint32_t index = uint32_t(vertices.size() - 1);
        if (touched) touched->push_back(index);
        return index;
    };
    // The strip's point on the stamp's border across from terrain vertex v
    // on footprint edge g (s along it); at either end, the border point
    // itself, shared with the edge on the other side.
    const auto across = [&](uint32_t v, size_t g, float s) -> uint32_t {
        const TerrainStampCut& cut = cuts[cutOf[g]];
        const size_t h = Next(g), e = local(g), f = local(h);
        s = std::clamp(s, 0.f, 1.f);
        const bool start = s <= 1e-5f, end = s >= 1.f - 1e-5f;
        const auto key = start ? std::make_tuple(v, 0, g) : end ? std::make_tuple(v, 0, h) : std::make_tuple(v, 1, g);
        if (const auto found = stampSide.find(key); found != stampSide.end()) return found->second;
        // The terrain vertex moved onto the border, its normal kept: the
        // strip shades and is painted as the ground it continues (a border
        // normal at a curb's foot leans 45 degrees, which the slope paint
        // read as rock).
        Vertex q = vertices[v];
        glm::vec3 position = start ? cut.inner[e] : end ? cut.inner[f]
            : cut.inner[e] + (cut.inner[f] - cut.inner[e]) * s;
        if (cut.flat) position.y = std::max(q.pos[1], cut.flatFloor);
        q.pos[0] = position.x; q.pos[1] = position.y; q.pos[2] = position.z;
        const uint32_t index = add(q);
        stampSide.emplace(key, index);
        return index;
    };
    const auto insideAny = [&](const glm::vec2& p) {
        for (size_t c : active)
            if (InsidePolygon(cuts[c].outer, p)) return true;
        return false;
    };
    for (size_t t = 0; t + 2 < indices.size(); t += 3)
    {
        const uint32_t i0 = indices[t], i1 = indices[t + 1], i2 = indices[t + 2];
        const glm::vec2 a = Flat(vertices[i0]), b = Flat(vertices[i1]), c = Flat(vertices[i2]);
        const glm::vec2 low = glm::min(a, glm::min(b, c)), high = glm::max(a, glm::max(b, c));
        const float centreY = (vertices[i0].pos[1] + vertices[i1].pos[1] + vertices[i2].pos[1]) / 3.f;
        const auto keep = [&] { output.insert(output.end(), {i0, i1, i2}); };
        // The stamps that may cut it.
        active.clear();
        for (size_t k = 0; k < cuts.size(); ++k)
        {
            const TerrainStampCut& cut = cuts[k];
            if (cut.outer.size() < 3 || high.x < cut.low.x || high.y < cut.low.y || low.x > cut.high.x ||
                low.y > cut.high.y || centreY < cut.yLow || centreY > cut.yHigh) continue;
            active.push_back(k);
        }
        if (active.empty()) { keep(); continue; }
        const auto removeWhole = [&] {
            cutAny = true;
            if (touched) touched->insert(touched->end(), {i0, i1, i2});
        };
        // Footprint edges whose segment may cross the triangle.
        candidates.clear();
        for (size_t k : active)
            for (size_t g = base[k]; g < base[k] + cuts[k].outer.size(); ++g)
            {
                if (length[g] <= 1e-6f) continue;   // the border runs straight down here
                const glm::vec2 p = origin[g], q = outerAt(Next(g));
                if (std::max(p.x, q.x) < low.x - Eps || std::min(p.x, q.x) > high.x + Eps ||
                    std::max(p.y, q.y) < low.y - Eps || std::min(p.y, q.y) > high.y + Eps) continue;
                const float sa = side(g, a), sb = side(g, b), sc = side(g, c);
                if ((sa > Eps && sb > Eps && sc > Eps) || (sa < -Eps && sb < -Eps && sc < -Eps)) continue;
                candidates.push_back(g);
            }
        if (candidates.empty())
        {
            // Wholly inside or outside.
            if (insideAny((a + b + c) / 3.f)) removeWhole();
            else keep();
            continue;
        }
        const auto corner = [&](uint32_t v) { return v == i0 || v == i1 || v == i2; };
        // Which original edge a piece edge lies on ({-1, -1}: inside the triangle).
        const auto edgeFor = [&](uint32_t x, uint32_t y) -> std::pair<uint32_t, uint32_t> {
            const auto on = [&](uint32_t v) -> EdgeOf {
                const auto found = edgeOf.find(v);
                return found != edgeOf.end() ? found->second : EdgeOf{};
            };
            if (corner(x) && corner(y)) return {x, y};
            if (corner(x)) { const EdgeOf ey = on(y); if (ey.a == x || ey.b == x) return {ey.a, ey.b}; }
            else if (corner(y)) { const EdgeOf ex = on(x); if (ex.a == y || ex.b == y) return {ex.a, ex.b}; }
            else
            {
                const EdgeOf ex = on(x), ey = on(y);
                if (ex.a != UINT32_MAX && ex.a == ey.a && ex.b == ey.b) return {ex.a, ex.b};
            }
            return {UINT32_MAX, UINT32_MAX};
        };
        // The point where line g crosses segment x-y: on an original edge,
        // from that whole edge in a fixed order (so the triangle across, in
        // this chunk or the next, computes the same point).
        const auto split = [&](uint32_t x, uint32_t y, size_t g) -> uint32_t {
            auto [ea, eb] = edgeFor(x, y);
            const bool onEdge = ea != UINT32_MAX;
            if (!onEdge) { ea = x; eb = y; }
            if (PositionLess(vertices[eb], vertices[ea])) std::swap(ea, eb);
            const auto key = std::make_tuple(std::min(ea, eb), std::max(ea, eb), g);
            if (const auto found = splits.find(key); found != splits.end()) return found->second;
            const float sa = side(g, Flat(vertices[ea])), sb = side(g, Flat(vertices[eb]));
            const float s = std::clamp(sa / (sa - sb), 0.f, 1.f);
            const uint32_t index = add(Lerp(vertices[ea], vertices[eb], s));
            edgeOf.emplace(index, onEdge ? EdgeOf{ea, eb} : EdgeOf{});
            splits.emplace(key, index);
            return index;
        };
        std::vector<std::vector<uint32_t>> pieces{{i0, i1, i2}}, next;
        // Footprint corners inside the triangle become vertices first (a fan
        // around each), so every footprint edge then crosses each piece from
        // side to side or not at all: the triangle is only split where a
        // footprint really runs, and an edge it shares with another triangle
        // is split at the same points in both.
        const glm::vec2 ab = b - a, ac = c - a;
        const float area = Cross2(ab, ac);
        if (std::abs(area) > 1e-10f)
            for (size_t k : active)
                for (size_t g = base[k]; g < base[k] + cuts[k].outer.size(); ++g)
                {
                    const glm::vec2 p = origin[g];
                    const float wb = Cross2(p - a, ac) / area, wc = Cross2(ab, p - a) / area, wa = 1.f - wb - wc;
                    // Strictly inside (a corner on an edge is reached by the
                    // splits of its two footprint edges).
                    const float margin = Eps / std::max(glm::length(ab) + glm::length(ac), 1e-6f);
                    if (wa <= margin || wb <= margin || wc <= margin) continue;
                    for (size_t m = 0; m < pieces.size(); ++m)
                    {
                        const auto& piece = pieces[m];
                        bool inside = true;
                        for (size_t j = 0; j < piece.size() && inside; ++j)
                            inside = Cross2(Flat(vertices[piece[(j + 1) % piece.size()]]) - Flat(vertices[piece[j]]),
                                p - Flat(vertices[piece[j]])) * area > 0.f;
                        if (!inside) continue;
                        Vertex v{};
                        auto* fv = reinterpret_cast<float*>(&v);
                        const float* f0 = reinterpret_cast<const float*>(&vertices[i0]);
                        const float* f1 = reinterpret_cast<const float*>(&vertices[i1]);
                        const float* f2 = reinterpret_cast<const float*>(&vertices[i2]);
                        for (size_t f = 0; f < VertexFloats; ++f) fv[f] = wa * f0[f] + wb * f1[f] + wc * f2[f];
                        v.pos[0] = p.x; v.pos[2] = p.y;
                        const uint32_t centre = add(Lerp(v, v, 0.f));   // normal renormalized
                        cornerVertex[g] = centre;
                        const std::vector<uint32_t> old = piece;
                        pieces.erase(pieces.begin() + std::ptrdiff_t(m));
                        for (size_t j = 0; j < old.size(); ++j)
                            pieces.push_back({centre, old[j], old[(j + 1) % old.size()]});
                        break;
                    }
                }
        // Then split along each footprint edge where it crosses a piece.
        for (size_t g : candidates)
        {
            next.clear();
            for (const auto& piece : pieces)
            {
                std::vector<float> sides(piece.size());
                bool left = false, right = false;
                for (size_t k = 0; k < piece.size(); ++k)
                {
                    sides[k] = side(g, Flat(vertices[piece[k]]));
                    left = left || sides[k] > Eps;
                    right = right || sides[k] < -Eps;
                }
                if (!left || !right) { next.push_back(piece); continue; }
                // Where the line crosses the piece, along the segment: past
                // either end, the segment does not cut this piece.
                float t0 = 1e30f, t1 = -1e30f;
                for (size_t k = 0; k < piece.size(); ++k)
                {
                    const size_t m = (k + 1) % piece.size();
                    const glm::vec2 pk = Flat(vertices[piece[k]]), pm = Flat(vertices[piece[m]]);
                    if (std::abs(sides[k]) <= Eps) { t0 = std::min(t0, along(g, pk)); t1 = std::max(t1, along(g, pk)); }
                    if ((sides[k] > Eps && sides[m] < -Eps) || (sides[k] < -Eps && sides[m] > Eps))
                    {
                        const glm::vec2 x = pk + (pm - pk) * (sides[k] / (sides[k] - sides[m]));
                        t0 = std::min(t0, along(g, x)); t1 = std::max(t1, along(g, x));
                    }
                }
                const float slack = Eps / std::max(length[g], 1e-6f);
                if (std::min(t1, 1.f) - std::max(t0, 0.f) <= slack) { next.push_back(piece); continue; }
                std::vector<uint32_t> l, r;
                for (size_t k = 0; k < piece.size(); ++k)
                {
                    const size_t m = (k + 1) % piece.size();
                    if (sides[k] >= -Eps) l.push_back(piece[k]);
                    if (sides[k] <= Eps) r.push_back(piece[k]);
                    if ((sides[k] > Eps && sides[m] < -Eps) || (sides[k] < -Eps && sides[m] > Eps))
                    {
                        const uint32_t at = split(piece[k], piece[m], g);
                        l.push_back(at);
                        r.push_back(at);
                    }
                }
                if (l.size() >= 3) next.push_back(std::move(l));
                if (r.size() >= 3) next.push_back(std::move(r));
            }
            pieces.swap(next);
        }
        if (pieces.size() == 1 && pieces[0].size() == 3 && corner(pieces[0][0]) && corner(pieces[0][1]) &&
            corner(pieces[0][2]))
        {
            // Not cut after all (the lines passed by).
            if (insideAny((a + b + c) / 3.f)) removeWhole();
            else keep();
            continue;
        }
        removeWhole();
        // Keep what lies outside every footprint, and lay the strip along
        // every kept edge that lies on one.
        for (const auto& piece : pieces)
        {
            glm::vec2 centre(0.f);
            for (uint32_t v : piece) centre += Flat(vertices[v]);
            centre /= float(piece.size());
            if (insideAny(centre)) continue;
            for (size_t k = 1; k + 1 < piece.size(); ++k)
            {
                const glm::vec3 p0 = Position(vertices[piece[0]]), p1 = Position(vertices[piece[k]]),
                    p2 = Position(vertices[piece[k + 1]]);
                if (glm::length(glm::cross(p1 - p0, p2 - p0)) < 1e-10f) continue;
                output.insert(output.end(), {piece[0], piece[k], piece[k + 1]});
            }
            for (size_t k = 0; k < piece.size(); ++k)
            {
                const uint32_t x = piece[k], y = piece[(k + 1) % piece.size()];
                const glm::vec2 px = Flat(vertices[x]), py = Flat(vertices[y]);
                for (size_t g : candidates)
                {
                    if (std::abs(side(g, px)) > Eps || std::abs(side(g, py)) > Eps) continue;
                    const float tx = along(g, px), ty = along(g, py);
                    const float mid = .5f * (tx + ty);
                    if (mid <= 0.f || mid >= 1.f || std::abs(tx - ty) * length[g] < 1e-6f) continue;
                    const uint32_t qx = across(x, g, tx), qy = across(y, g, ty);
                    // The piece runs x -> y; the strip, across the edge, y -> x.
                    const glm::vec3 vx = Position(vertices[x]), vy = Position(vertices[y]);
                    const glm::vec3 wx = Position(vertices[qx]), wy = Position(vertices[qy]);
                    if (glm::length(glm::cross(vx - vy, wx - vy)) > 1e-10f) output.insert(output.end(), {y, x, qx});
                    if (glm::length(glm::cross(wx - vy, wy - vy)) > 1e-10f) output.insert(output.end(), {y, qx, qy});
                    stripEnds[x].push_back({g, qx});
                    stripEnds[y].push_back({g, qy});
                    break;
                }
            }
        }
    }
    if (!cutAny) return false;
    // Where a border runs straight down (footprint edges of no length), the
    // strips on either side end at its top and its foot over one terrain
    // vertex, the footprint corner: one triangle closes it, where that
    // corner is part of the kept ground (not inside another footprint).
    std::unordered_map<uint32_t, bool> kept;
    for (uint32_t v : cornerVertex)
        if (v != UINT32_MAX) kept[v] = false;
    for (uint32_t v : output)
        if (const auto found = kept.find(v); found != kept.end()) found->second = true;
    for (size_t g = 0; g < points; ++g)
    {
        if (length[g] > 1e-6f || cuts[cutOf[g]].flat) continue;
        uint32_t corner = UINT32_MAX;
        const size_t first = base[cutOf[g]], last = first + cuts[cutOf[g]].outer.size();
        for (size_t k = first; k < last && corner == UINT32_MAX; ++k)   // made at this point or one above it
            if (glm::length(origin[k] - origin[g]) <= 1e-6f) corner = cornerVertex[k];
        if (corner == UINT32_MAX || !kept[corner]) continue;
        const uint32_t top = across(corner, g, 0.f), foot = across(corner, Next(g), 0.f);
        const glm::vec3 p = Position(vertices[corner]), q = Position(vertices[top]), r = Position(vertices[foot]);
        if (glm::length(glm::cross(q - p, r - p)) > 1e-10f) output.insert(output.end(), {corner, top, foot});
    }
    // Overlapping stamps: where the outline turns from one footprint to the
    // other, the strips end at one terrain vertex but on two borders, with
    // the ground between them cut away. Closed from that vertex to both
    // border points and the point where the two borders cross (when they
    // cross near it), facing up. (Modular pieces meant to join belong in one
    // outline instead: todo.md City 10c step 4.)
    const auto upward = [&](uint32_t p, uint32_t q, uint32_t r) {
        const glm::vec3 a = Position(vertices[p]), b = Position(vertices[q]), c = Position(vertices[r]);
        const glm::vec3 n = glm::cross(b - a, c - a);
        if (glm::length(n) <= 1e-10f) return;
        if (n.y >= 0.f) output.insert(output.end(), {p, q, r});
        else output.insert(output.end(), {p, r, q});
    };
    for (const auto& [x, ends] : stripEnds)
    {
        const StripEnd* first = nullptr, * second = nullptr;
        for (size_t i = 0; i < ends.size() && !second; ++i)
            for (size_t j = i + 1; j < ends.size() && !second; ++j)
                if (cutOf[ends[i].g] != cutOf[ends[j].g]) { first = &ends[i]; second = &ends[j]; }
        if (!second) continue;
        const glm::vec3 px = Position(vertices[x]), qa = Position(vertices[first->q]), qb = Position(vertices[second->q]);
        // The two border edges under the strip ends, and where they cross.
        const auto borderEdge = [&](size_t g, glm::vec3& from, glm::vec3& to) {
            const TerrainStampCut& cut = cuts[cutOf[g]];
            from = cut.inner[local(g)];
            to = cut.inner[local(Next(g))];
        };
        glm::vec3 a0, a1, b0, b1;
        borderEdge(first->g, a0, a1);
        borderEdge(second->g, b0, b1);
        const glm::vec2 da(a1.x - a0.x, a1.z - a0.z), db(b1.x - b0.x, b1.z - b0.z);
        const float denominator = Cross2(da, db);
        uint32_t cross = UINT32_MAX;
        if (std::abs(denominator) > 1e-9f)
        {
            const glm::vec2 offset(b0.x - a0.x, b0.z - a0.z);
            const float ta = Cross2(offset, db) / denominator, tb = Cross2(offset, da) / denominator;
            const glm::vec3 onA = a0 + (a1 - a0) * ta, onB = b0 + (b1 - b0) * tb;
            const float reach = 3.f * std::max(glm::length(glm::vec2(qa.x - px.x, qa.z - px.z)),
                glm::length(glm::vec2(qb.x - px.x, qb.z - px.z)));
            if (glm::length(glm::vec2(onA.x - px.x, onA.z - px.z)) <= reach)
            {
                Vertex z = vertices[x];
                z.pos[0] = onA.x; z.pos[1] = .5f * (onA.y + onB.y); z.pos[2] = onA.z;
                cross = add(z);
            }
        }
        if (cross != UINT32_MAX)
        {
            upward(x, first->q, cross);
            upward(x, cross, second->q);
        }
        else upward(x, first->q, second->q);
    }
    indices.swap(output);
    return true;
}

TerrainStampFootprints::Footprint TerrainStampFootprints::FromCut(const TerrainStampCut& cut,
    const glm::vec3& offset)
{
    Footprint footprint;
    // Points above one another (a curb's face) count once.
    for (const auto& point : cut.inner)
    {
        const glm::vec2 p(point.x + offset.x, point.z + offset.z);
        if (footprint.outline.empty() || glm::length(p - footprint.outline.back()) > 1e-6f)
            footprint.outline.push_back(p);
    }
    while (footprint.outline.size() > 1 && glm::length(footprint.outline.front() - footprint.outline.back()) <= 1e-6f)
        footprint.outline.pop_back();
    footprint.low = glm::vec2(1e30f);
    footprint.high = glm::vec2(-1e30f);
    for (const auto& p : footprint.outline)
    {
        footprint.low = glm::min(footprint.low, p);
        footprint.high = glm::max(footprint.high, p);
    }
    footprint.yLow = cut.yLow + offset.y;
    footprint.yHigh = cut.yHigh + offset.y;
    return footprint;
}

std::shared_ptr<const TerrainStampFootprints> TerrainStampFootprints::Build(std::vector<Footprint> footprints)
{
    auto built = std::make_shared<TerrainStampFootprints>();
    footprints.erase(std::remove_if(footprints.begin(), footprints.end(),
        [](const Footprint& f) { return f.outline.size() < 3; }), footprints.end());
    built->m_footprints = std::move(footprints);
    if (built->m_footprints.empty()) return built;
    // FNV-1a over every number.
    uint64_t hash = 1469598103934665603ull;
    const auto mix = [&](float value) {
        uint32_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        for (int b = 0; b < 4; ++b) { hash ^= (bits >> (8 * b)) & 0xffu; hash *= 1099511628211ull; }
    };
    glm::vec2 low(1e30f), high(-1e30f);
    for (const auto& f : built->m_footprints)
    {
        for (const auto& p : f.outline) { mix(p.x); mix(p.y); }
        mix(f.yLow);
        mix(f.yHigh);
        low = glm::min(low, f.low);
        high = glm::max(high, f.high);
    }
    built->m_signature = hash ? hash : 1;
    // Bins of at least 8 m, at most 2^20 of them.
    float bin = 8.f;
    while ((double((high.x - low.x) / bin) + 1.0) * (double((high.y - low.y) / bin) + 1.0) > double(1 << 20)) bin *= 2.f;
    built->m_binSize = bin;
    built->m_origin = low;
    built->m_binsX = int((high.x - low.x) / bin) + 1;
    built->m_binsZ = int((high.y - low.y) / bin) + 1;
    std::vector<std::vector<uint32_t>> bins(size_t(built->m_binsX) * built->m_binsZ);
    for (uint32_t i = 0; i < built->m_footprints.size(); ++i)
    {
        const auto& f = built->m_footprints[i];
        const int x0 = int((f.low.x - low.x) / bin), x1 = int((f.high.x - low.x) / bin);
        const int z0 = int((f.low.y - low.y) / bin), z1 = int((f.high.y - low.y) / bin);
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x) bins[size_t(z) * built->m_binsX + x].push_back(i);
    }
    built->m_binStart.reserve(bins.size() + 1);
    for (const auto& list : bins)
    {
        built->m_binStart.push_back(uint32_t(built->m_binList.size()));
        built->m_binList.insert(built->m_binList.end(), list.begin(), list.end());
    }
    built->m_binStart.push_back(uint32_t(built->m_binList.size()));
    return built;
}

bool TerrainStampFootprints::Covers(const glm::vec3& point, float clearance) const
{
    if (m_footprints.empty()) return false;
    clearance = std::max(clearance, 0.f);
    const glm::vec2 p(point.x, point.z);
    const int x0 = std::max(0, int(std::floor((p.x - clearance - m_origin.x) / m_binSize)));
    const int x1 = std::min(m_binsX - 1, int(std::floor((p.x + clearance - m_origin.x) / m_binSize)));
    const int z0 = std::max(0, int(std::floor((p.y - clearance - m_origin.y) / m_binSize)));
    const int z1 = std::min(m_binsZ - 1, int(std::floor((p.y + clearance - m_origin.y) / m_binSize)));
    for (int z = z0; z <= z1; ++z)
        for (int x = x0; x <= x1; ++x)
        {
            const size_t bin = size_t(z) * m_binsX + x;
            for (uint32_t at = m_binStart[bin]; at < m_binStart[bin + 1]; ++at)
            {
                const Footprint& f = m_footprints[m_binList[at]];
                if (point.y < f.yLow || point.y > f.yHigh) continue;
                if (p.x < f.low.x - clearance || p.x > f.high.x + clearance ||
                    p.y < f.low.y - clearance || p.y > f.high.y + clearance) continue;
                // Inside by crossings; else near an edge.
                bool inside = false;
                float nearest = 1e30f;
                const size_t n = f.outline.size();
                for (size_t i = 0, j = n - 1; i < n; j = i++)
                {
                    const glm::vec2 a = f.outline[j], b = f.outline[i];
                    if ((b.y > p.y) != (a.y > p.y) && p.x < (a.x - b.x) * (p.y - b.y) / (a.y - b.y) + b.x)
                        inside = !inside;
                    if (clearance > 0.f)
                    {
                        const glm::vec2 d = b - a;
                        const float length2 = glm::dot(d, d);
                        const float t = length2 > 0.f ? std::clamp(glm::dot(p - a, d) / length2, 0.f, 1.f) : 0.f;
                        nearest = std::min(nearest, glm::length(p - (a + d * t)));
                    }
                }
                if (inside || nearest < clearance) return true;
            }
        }
    return false;
}
}
