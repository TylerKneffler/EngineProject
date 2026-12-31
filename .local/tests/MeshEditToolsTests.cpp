// Modeling tools, phase 3 (Engine/Editor/Core/Mesh/MeshEditGeometry): subdivide,
// bisect (and a knife's partial cut), dissolve, mirror, smooth / relax, soft
// selection and symmetry. A closed cube (24 vertices: split at its corners
// for flat normals) must stay closed: every edge, by position, borders two faces.
#include "Engine/Editor/Core/Mesh/MeshEditGeometry.h"
#include "Engine/Editor/Core/Paint/SurfaceTextureStroke.h"
#include "Engine/Editor/Core/Paint/VertexColorStroke.h"
#include "Engine/Editor/Core/View/Templates/EditModes/Skeleton/WeightPaintStroke.h"

#include <glm/glm.hpp>

#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <vector>

using Engine::Editor::MeshEditGeometry;
using Vertex = MeshEditGeometry::Vertex;

namespace
{
int failures = 0, checks = 0;
void CheckAt(bool condition, const char* what, int line)
{
    ++checks;
    if (!condition) { ++failures; std::printf("FAILED (line %d): %s\n", line, what); }
}
#define Check(condition) CheckAt((condition), #condition, __LINE__)

glm::vec3 P(const Vertex& v) { return {v.pos[0], v.pos[1], v.pos[2]}; }
glm::vec3 N(const Vertex& v) { return {v.normal[0], v.normal[1], v.normal[2]}; }

MeshEditGeometry Cube()
{
    MeshEditGeometry g;
    const float faces[6][4][3] = {
        {{1,0,0},{1,1,0},{1,1,1},{1,0,1}}, {{0,0,1},{0,1,1},{0,1,0},{0,0,0}},
        {{0,1,0},{0,1,1},{1,1,1},{1,1,0}}, {{0,0,1},{0,0,0},{1,0,0},{1,0,1}},
        {{0,0,1},{1,0,1},{1,1,1},{0,1,1}}, {{1,0,0},{0,0,0},{0,1,0},{1,1,0}}};
    const float normals[6][3] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    for (int face = 0; face < 6; ++face)
    {
        const auto base = static_cast<uint32_t>(g.vertices.size());
        for (int corner = 0; corner < 4; ++corner)
        {
            Vertex v{};
            for (int axis = 0; axis < 3; ++axis) { v.pos[axis] = faces[face][corner][axis]; v.normal[axis] = normals[face][axis]; }
            v.tangent[0] = 1.f; v.tangent[3] = 1.f;
            g.vertices.push_back(v);
        }
        for (const uint32_t corner : {0u, 1u, 2u, 0u, 2u, 3u}) g.indices.push_back(base + corner);
    }
    // Outward winding (the face normal by the cross product matches the vertex normal).
    for (size_t t = 0; t < g.indices.size(); t += 3)
    {
        const glm::vec3 a = P(g.vertices[g.indices[t]]), b = P(g.vertices[g.indices[t + 1]]), c = P(g.vertices[g.indices[t + 2]]);
        if (glm::dot(glm::cross(b - a, c - a), N(g.vertices[g.indices[t]])) < 0.f) std::swap(g.indices[t + 1], g.indices[t + 2]);
    }
    return g;
}

// A flat grid in z = 0 of (n + 1)^2 vertices over [-1, 1]^2, facing +z.
MeshEditGeometry Grid(int n)
{
    MeshEditGeometry g;
    for (int y = 0; y <= n; ++y)
        for (int x = 0; x <= n; ++x)
        {
            Vertex v{};
            v.pos[0] = -1.f + 2.f * x / n; v.pos[1] = -1.f + 2.f * y / n;
            v.normal[2] = 1.f; v.tangent[0] = 1.f; v.tangent[3] = 1.f;
            g.vertices.push_back(v);
        }
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x)
        {
            const uint32_t a = y * (n + 1) + x, b = a + 1, c = a + n + 1, d = c + 1;
            g.indices.insert(g.indices.end(), {a, b, d, a, d, c});
        }
    return g;
}

std::array<int64_t, 3> Key(const glm::vec3& p)
{
    return {std::llround(p.x * 1.e5), std::llround(p.y * 1.e5), std::llround(p.z * 1.e5)};
}

// Every edge, by position, borders exactly two faces (and no face is flat).
bool Closed(const MeshEditGeometry& g)
{
    std::map<std::pair<std::array<int64_t, 3>, std::array<int64_t, 3>>, int> incidence;
    for (size_t t = 0; t + 2 < g.indices.size(); t += 3)
    {
        const glm::vec3 a = P(g.vertices[g.indices[t]]), b = P(g.vertices[g.indices[t + 1]]), c = P(g.vertices[g.indices[t + 2]]);
        if (glm::length(glm::cross(b - a, c - a)) < 1.e-9f) return false;
        for (int j = 0; j < 3; ++j)
        {
            // Its type written out: `auto` would keep references to the two keys, which are gone after this line.
            const std::pair<std::array<int64_t, 3>, std::array<int64_t, 3>> e = std::minmax(Key(P(g.vertices[g.indices[t + j]])), Key(P(g.vertices[g.indices[t + (j + 1) % 3]])));
            ++incidence[e];
        }
    }
    for (const auto& [edge, count] : incidence) if (count != 2) return false;
    return true;
}

float Area(const MeshEditGeometry& g)
{
    float area = 0.f;
    for (size_t t = 0; t + 2 < g.indices.size(); t += 3)
    {
        const glm::vec3 a = P(g.vertices[g.indices[t]]), b = P(g.vertices[g.indices[t + 1]]), c = P(g.vertices[g.indices[t + 2]]);
        area += .5f * glm::length(glm::cross(b - a, c - a));
    }
    return area;
}

float Volume(const MeshEditGeometry& g)
{
    float volume = 0.f;
    for (size_t t = 0; t + 2 < g.indices.size(); t += 3)
        volume += glm::dot(P(g.vertices[g.indices[t]]), glm::cross(P(g.vertices[g.indices[t + 1]]), P(g.vertices[g.indices[t + 2]]))) / 6.f;
    return volume;
}

// Each triangle's winding agrees with its first vertex's normal.
bool Outward(const MeshEditGeometry& g)
{
    for (size_t t = 0; t + 2 < g.indices.size(); t += 3)
    {
        const glm::vec3 a = P(g.vertices[g.indices[t]]), b = P(g.vertices[g.indices[t + 1]]), c = P(g.vertices[g.indices[t + 2]]);
        if (glm::dot(glm::cross(b - a, c - a), N(g.vertices[g.indices[t]])) <= 0.f) return false;
    }
    return true;
}

uint32_t Nearest(const MeshEditGeometry& g, glm::vec3 p)
{
    uint32_t best = 0;
    for (uint32_t i = 0; i < g.vertices.size(); ++i)
        if (glm::length(P(g.vertices[i]) - p) < glm::length(P(g.vertices[best]) - p)) best = i;
    return best;
}
}

int main()
{
    // The fixture.
    {
        auto cube = Cube();
        Check(Closed(cube) && Outward(cube) && std::abs(Volume(cube) - 1.f) < 1.e-5f);
    }
    // Subdivide: a face in four, its neighbours split too: still closed.
    {
        auto cube = Cube();
        Check(cube.Subdivide({0}));
        Check(cube.FaceCount() > 12 && Closed(cube) && Outward(cube));
        Check(std::abs(Volume(cube) - 1.f) < 1.e-5f);
        auto all = Cube();
        std::vector<uint32_t> faces(12);
        for (uint32_t i = 0; i < 12; ++i) faces[i] = i;
        Check(all.Subdivide(faces) && all.FaceCount() == 48 && Closed(all));
    }
    // Bisect: both sides kept, closed; a side deleted and capped: closed, half the volume.
    {
        auto cube = Cube();
        Check(cube.Bisect({0.f, .3f, 0.f}, {0.f, 1.f, 0.f}, 0, false));
        Check(Closed(cube) && Outward(cube) && std::abs(Volume(cube) - 1.f) < 1.e-4f);
        auto top = Cube();
        Check(top.Bisect({0.f, .3f, 0.f}, {0.f, 1.f, 0.f}, 1, true));
        bool above = true;
        for (const uint32_t id : top.indices) above &= P(top.vertices[id]).y > .3f - 1.e-4f;
        Check(above && Closed(top) && Outward(top) && std::abs(Volume(top) - .7f) < 1.e-4f);
        auto open = Cube();
        Check(open.Bisect({0.f, .5f, 0.f}, {0.f, 1.f, 0.f}, 2, false) && !Closed(open));
        // A slanted cut through corners and a diagonal, capped.
        auto slant = Cube();
        Check(slant.Bisect({.5f, .5f, .5f}, {1.f, 1.f, .3f}, 2, true));
        Check(Closed(slant) && Outward(slant) && std::abs(Volume(slant) - .5f) < 1.e-3f);
        // A plane missing the mesh changes nothing.
        auto miss = Cube();
        Check(!miss.Bisect({0.f, 5.f, 0.f}, {0.f, 1.f, 0.f}, 0, false));
    }
    // Knife: a cut through the top face only; its neighbours are split at the
    // same points, so the cube stays closed.
    {
        auto cube = Cube();
        std::vector<uint32_t> top;
        for (uint32_t face = 0; face < cube.FaceCount(); ++face)
        {
            bool up = true;
            for (int j = 0; j < 3; ++j) up &= P(cube.vertices[cube.indices[face * 3 + j]]).y > .99f;
            if (up) top.push_back(face);
        }
        Check(top.size() == 2);
        const auto before = cube.FaceCount();
        Check(cube.Bisect({.4f, 0.f, 0.f}, {1.f, 0.f, 0.f}, 0, false, &top));
        Check(cube.FaceCount() > before && Closed(cube) && Outward(cube));
    }
    // Dissolve a vertex: the centre of a flat grid; the area stays.
    {
        auto grid = Grid(2);
        const float area = Area(grid);
        const uint32_t centre = Nearest(grid, {0.f, 0.f, 0.f});
        Check(grid.DissolveVertices({centre}));
        bool unused = true;
        for (const uint32_t id : grid.indices) unused &= id != centre;
        Check(unused && std::abs(Area(grid) - area) < 1.e-5f && Outward(grid));
        auto corner = Grid(2);
        Check(!corner.DissolveVertices({0}));   // on the boundary
    }
    // Dissolve an edge: two quads in a row merge; the shared edge's ends,
    // now in a straight line, go: two triangles cover the same area.
    {
        MeshEditGeometry strip;
        for (int y = 0; y <= 1; ++y)
            for (int x = 0; x <= 2; ++x)
            {
                Vertex v{};
                v.pos[0] = static_cast<float>(x); v.pos[1] = static_cast<float>(y);
                v.normal[2] = 1.f;
                strip.vertices.push_back(v);
            }
        strip.indices = {0, 1, 4, 0, 4, 3, 1, 2, 5, 1, 5, 4};
        const auto edges = strip.EdgeList();
        uint32_t middle = 0;
        for (uint32_t i = 0; i < edges.size(); ++i)
            if (std::min(edges[i].first, edges[i].second) == 1 && std::max(edges[i].first, edges[i].second) == 4) middle = i;
        const float area = Area(strip);
        Check(strip.DissolveEdges({middle}));
        Check(strip.FaceCount() == 2 && std::abs(Area(strip) - area) < 1.e-5f && Outward(strip));
    }
    // Mirror: the cube across x = 0, welded on the plane where it can be.
    {
        auto cube = Cube();
        std::vector<uint32_t> faces(12);
        for (uint32_t i = 0; i < 12; ++i) faces[i] = i;
        Check(cube.MirrorFaces(faces, 0, {0.f, 0.f, 0.f}, true));
        float low = 1.f;
        for (const auto& v : cube.vertices) low = std::min(low, v.pos[0]);
        Check(cube.FaceCount() == 24 && std::abs(low + 1.f) < 1.e-6f && Outward(cube));
        Check(std::abs(Volume(cube) - 2.f) < 1.e-5f);
    }
    // Smooth pulls a raised centre down; relax moves a sideways one back
    // along the surface and keeps it flat; boundaries stay when asked.
    {
        auto grid = Grid(2);
        const uint32_t centre = Nearest(grid, {0.f, 0.f, 0.f});
        grid.vertices[centre].pos[2] = 1.f;
        Check(grid.Smooth(0, {centre}, 1.f, 1, false, true));
        Check(std::abs(grid.vertices[centre].pos[2]) < 1.e-5f);
        auto slid = Grid(2);
        slid.vertices[centre].pos[0] = .5f;
        Check(slid.Smooth(0, {centre}, 1.f, 3, true, true));
        Check(std::abs(slid.vertices[centre].pos[0]) < .05f && std::abs(slid.vertices[centre].pos[2]) < 1.e-6f);
        auto edge = Grid(2);
        const uint32_t side = Nearest(edge, {-1.f, 0.f, 0.f});
        edge.vertices[side].pos[2] = 1.f;
        Check(!edge.Smooth(0, {side}, 1.f, 1, false, true));   // a boundary vertex, kept
    }
    // Soft selection: the centre moves fully, its neighbours less, the far
    // corners not at all.
    {
        auto grid = Grid(4);
        const uint32_t centre = Nearest(grid, {0.f, 0.f, 0.f});
        const uint32_t close = Nearest(grid, {.5f, 0.f, 0.f});
        const uint32_t far = Nearest(grid, {1.f, 1.f, 0.f});
        MeshEditGeometry::SoftSelection soft;
        soft.radius = 1.f;
        Check(grid.TransformSelection(0, {centre}, {0.f, 0.f, 1.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}, 0,
            {0.f, 0.f, 0.f}, 0.f, 0.f, 0.f, &soft));
        Check(std::abs(grid.vertices[centre].pos[2] - 1.f) < 1.e-5f);
        Check(grid.vertices[close].pos[2] > .1f && grid.vertices[close].pos[2] < .9f);
        Check(grid.vertices[far].pos[2] == 0.f);
    }
    // Symmetry: moving x = +1 outward moves x = -1 outward too.
    {
        auto grid = Grid(2);
        const uint32_t right = Nearest(grid, {1.f, 0.f, 0.f}), left = Nearest(grid, {-1.f, 0.f, 0.f});
        MeshEditGeometry::SoftSelection symmetric;
        symmetric.symmetryAxis = 0;
        Check(grid.TransformSelection(0, {right}, {.5f, 0.f, .25f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}, 0,
            {0.f, 0.f, 0.f}, 0.f, 0.f, 0.f, &symmetric));
        Check(std::abs(grid.vertices[right].pos[0] - 1.5f) < 1.e-5f && std::abs(grid.vertices[left].pos[0] + 1.5f) < 1.e-5f);
        Check(std::abs(grid.vertices[left].pos[2] - .25f) < 1.e-5f);
    }
    // Vertex colours: a stroke paints by distance from its line, once however
    // many points it has; a mask limits it and Mirror X adds the other side.
    {
        namespace Paint = Engine::Editor::Paint;
        Paint::VertexColorBrush brush;
        brush.color[1] = brush.color[2] = 0.f;
        brush.radius = .6f;
        brush.hardness = 0.f;
        brush.falloff = 1;
        const auto grid = Grid(4);
        const uint32_t centre = Nearest(grid, {0.f, 0.f, 0.f}), close = Nearest(grid, {0.f, .5f, 0.f});
        const uint32_t right = Nearest(grid, {1.f, 0.f, 0.f}), left = Nearest(grid, {-1.f, 0.f, 0.f});
        auto one = grid, many = grid;
        Check(Paint::StrokeVertexColors(one.vertices, brush, {{0.f, 0.f, 0.f}, {1.f, 0.f, 0.f}}) > 0);
        Check(Paint::StrokeVertexColors(many.vertices, brush, {{0.f, 0.f, 0.f}, {.5f, 0.f, 0.f}, {1.f, 0.f, 0.f}}) > 0);
        Check(one.vertices[centre].color[1] < 1.e-5f && one.vertices[right].color[1] < 1.e-5f);
        Check(one.vertices[close].color[1] > .5f && one.vertices[close].color[1] < 1.f);
        Check(std::abs(one.vertices[close].color[1] - many.vertices[close].color[1]) < 1.e-5f);
        Check(one.vertices[left].color[1] == 1.f);
        brush.mirrorX = true;
        auto mirrored = grid;
        Paint::StrokeVertexColors(mirrored.vertices, brush, {{1.f, 0.f, 0.f}});
        Check(mirrored.vertices[left].color[1] < 1.e-5f);
        std::vector<char> mask(grid.vertices.size(), 0);
        mask[centre] = 1;
        auto filled = grid;
        Check(Paint::FillVertexColors(filled.vertices, brush, mask) == 1 && filled.vertices[right].color[1] == 1.f);
    }
    // Texture strokes in mesh space: the texels below the line by distance, once
    // however many points it has; a mask limits them; the far side stays clean.
    {
        namespace Paint = Engine::Editor::Paint;
        auto grid = Grid(4);
        for (auto& vertex : grid.vertices) { vertex.uv[0] = (vertex.pos[0] + 1.f) * .5f; vertex.uv[1] = (vertex.pos[1] + 1.f) * .5f; }
        const Paint::TextureFaces<Vertex> faces{grid.vertices, grid.indices, 0};
        const uint32_t size = 64;
        const auto texel = [&](float x, float y) { return Paint::TexelAt({(x + 1.f) * .5f, (y + 1.f) * .5f}, size, size); };
        const auto at = [](const std::unordered_map<size_t, float>& coverage, size_t id) { const auto found = coverage.find(id); return found == coverage.end() ? 0.f : found->second; };
        Paint::SurfaceTextureBrush brush;
        brush.radius = .3f;
        brush.hardness = 0.f;
        brush.falloff = 1;
        std::unordered_map<size_t, float> one, many, masked, whole, miss;
        Check(Paint::CoverTextureStroke(faces, size, size, {{-.5f, 0.f, 0.f}, {.5f, 0.f, 0.f}}, brush, {}, one));
        Check(Paint::CoverTextureStroke(faces, size, size, {{-.5f, 0.f, 0.f}, {0.f, 0.f, 0.f}, {.5f, 0.f, 0.f}}, brush, {}, many));
        Check(at(one, texel(0.f, 0.f)) > .85f && at(one, texel(.4f, 0.f)) > .85f);
        Check(std::abs(at(one, texel(0.f, .15f)) - .5f) < .1f && at(one, texel(0.f, .4f)) == 0.f && at(one, texel(.9f, 0.f)) == 0.f);
        Check(std::abs(at(one, texel(.1f, .15f)) - at(many, texel(.1f, .15f))) < .05f);
        Check(!Paint::CoverTextureStroke(faces, size, size, {{0.f, 0.f, 2.f}}, brush, {}, miss) && miss.empty());
        std::vector<char> mask(faces.Count(), 0);
        const auto surface = Paint::NearestSurface(faces, {.3f, .3f, 0.f}, .1f);
        Check(surface.has_value());
        if (surface)
        {
            Check(Paint::TexelAt(surface->uv, size, size) == texel(.3f, .3f));
            mask[surface->face] = 1;
            Check(Paint::CoverTextureStroke(faces, size, size, {{.3f, .3f, 0.f}}, brush, mask, masked) && at(masked, texel(.3f, .3f)) > .85f);
            Paint::CoverTextureFaces(faces, size, size, brush, mask, whole);
            Check(at(whole, texel(.3f, .3f)) == 1.f && at(whole, texel(-.3f, -.3f)) == 0.f && masked.size() <= whole.size());
            // A quarter cell of the 4 x 4 grid is 16 texels wide: half of it, with the edge.
            Check(whole.size() > 110 && whole.size() < 180);
        }
        std::vector<uint8_t> pixels(size * size * 4, 255);
        const uint8_t red[4]{255, 0, 0, 255};
        Check(Paint::BlendTextureCoverage(pixels, whole, red, false, false));
        Check(pixels[texel(.3f, .3f) * 4 + 1] == 0 && pixels[texel(-.3f, -.3f) * 4 + 1] == 255);
        Check(!Paint::BlendTextureCoverage(pixels, whole, red, false, false));
    }
    // Weight strokes in mesh space: by distance along the surface, normalised,
    // and a locked bone keeps its weight.
    {
        namespace Weights = Engine::Editor::WeightPaintStroke;
        namespace Influence = Engine::Editor::WeightInfluence;
        auto grid = Grid(4);
        for (auto& vertex : grid.vertices) { vertex.joints0[0] = 0; vertex.weights0[0] = 1.f; }
        std::vector<glm::vec3> positions;
        for (const auto& vertex : grid.vertices) positions.push_back(P(vertex));
        const uint32_t centre = Nearest(grid, {0.f, 0.f, 0.f}), close = Nearest(grid, {0.f, .5f, 0.f}), far_ = Nearest(grid, {1.f, 1.f, 0.f});
        const auto topology = Engine::Editor::WeightPaintSurface::BuildTopology(grid.indices, grid.vertices.size());
        Weights::Brush brush;
        brush.hardness = 0.f;
        brush.falloff = 1;
        const auto coverage = Weights::StrokeCoverage(topology, positions, {{0.f, 0.f, 0.f}}, .8f, brush);
        Check(coverage.size() == positions.size());
        Check(Weights::StrokeCoverage(topology, positions, {{0.f, 0.f, 3.f}}, .8f, brush).empty());
        if (coverage.size() == positions.size())
        {
            Check(coverage[centre] > .99f && coverage[close] > 0.f && coverage[close] < 1.f && coverage[far_] == 0.f);
            const std::vector<float> before(positions.size(), 0.f);
            std::vector<bool> locked(3, false);
            auto painted = grid.vertices;
            for (size_t i = 0; i < painted.size(); ++i) Weights::PaintVertex(painted, i, 1, coverage[i], before, brush, nullptr, locked);
            Check(Influence::Get(painted[centre], 1) > .99f && std::abs(Influence::Get(painted[close], 1) - coverage[close]) < 1.e-3f);
            Check(std::abs(Influence::Get(painted[close], 0) + Influence::Get(painted[close], 1) - 1.f) < 1.e-4f);
            Check(Influence::Get(painted[far_], 1) == 0.f && Influence::Get(painted[far_], 0) == 1.f);
            locked[0] = true;
            auto kept = grid.vertices;
            for (size_t i = 0; i < kept.size(); ++i) Weights::PaintVertex(kept, i, 1, coverage[i], before, brush, nullptr, locked);
            Check(Influence::Get(kept[centre], 0) == 1.f);
            // The same grid with a vertex of its own for every corner, welded
            // by position, is covered like the joined one.
            auto split = grid.vertices;
            split.clear();
            std::vector<glm::vec3> places;
            for (const uint32_t id : grid.indices) { split.push_back(grid.vertices[id]); places.push_back(positions[id]); }
            const auto weld = Engine::Editor::WeightPaintSurface::WeldByPosition(places);
            const auto joined = Engine::Editor::WeightPaintSurface::BuildTopology({}, places.size(), weld);
            const auto covered = Weights::StrokeCoverage(joined, places, {{0.f, 0.f, 0.f}}, .8f, brush);
            bool same = covered.size() == places.size();
            for (size_t i = 0; same && i < covered.size(); ++i)
                if (glm::length(places[i]) < .79f) same = std::abs(covered[i] - coverage[grid.indices[i]]) < 1.e-4f;
            Check(same);
            // One covered corner covers every vertex at its place, and no other.
            std::vector<float> shared(places.size(), 0.f);
            shared.back() = .5f;
            Engine::Editor::WeightPaintSurface::ShareCoverage(weld, shared);
            bool together = true;
            for (size_t i = 0; i < places.size(); ++i) together = together && shared[i] == (places[i] == places.back() ? .5f : 0.f);
            Check(together);
            Check(Weights::BuildNeighbors({}, places.size(), weld)[0].size() == Weights::BuildNeighbors(grid.indices, positions.size())[grid.indices[0]].size());
        }
    }
    std::printf("MeshEditTools: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
