// Stitched mesh stamps (TerrainMeshStamp.h, todo.md City 10c): the terrain is
// cut exactly along a stamp's footprint and a strip joins the cut to the
// stamp's border; two chunks meeting under the stamp stitch the same points.
#include "Core/Components/Terrain/Editing/TerrainMeshStamp.h"
#include "Core/Components/Terrain/Volume/TerrainVolumeBuild.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <tuple>
#include <vector>

using namespace Engine::Components;
using Vertex = Mesh::Vertex;

namespace
{
int g_failures = 0;
void Check(bool ok, const char* what)
{
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++g_failures;
}

float Ground(float x, float z) { return .4f * std::sin(x * .35f) + .3f * std::cos(z * .27f) + .05f * x; }

// A chunk of the ground: x in [x0, x1], z in [0, 16], 1 m quads (two triangles,
// counter-clockwise seen from above, facing up).
void Sheet(float x0, float x1, std::vector<Vertex>& vertices, std::vector<uint32_t>& indices)
{
    const int nx = int(x1 - x0), nz = 16;
    for (int z = 0; z <= nz; ++z)
        for (int x = 0; x <= nx; ++x)
        {
            Vertex v{};
            v.pos[0] = x0 + float(x); v.pos[2] = float(z); v.pos[1] = Ground(v.pos[0], v.pos[2]);
            v.normal[1] = 1.f;
            vertices.push_back(v);
        }
    const auto at = [&](int x, int z) { return uint32_t(z * (nx + 1) + x); };
    for (int z = 0; z < nz; ++z)
        for (int x = 0; x < nx; ++x)
        {
            // Up-facing in a right-handed frame with y up: (x,z) -> (x,z+1) -> (x+1,z).
            indices.insert(indices.end(), {at(x, z), at(x, z + 1), at(x + 1, z)});
            indices.insert(indices.end(), {at(x + 1, z), at(x, z + 1), at(x + 1, z + 1)});
        }
}

// A road piece: a 4 x 2 m top at 0.15 m with sides down to -0.2 m, open below.
void RoadPiece(std::vector<glm::vec3>& positions)
{
    const glm::vec3 top[4] = {{-2, .15f, -1}, {2, .15f, -1}, {2, .15f, 1}, {-2, .15f, 1}};
    const auto quad = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d) {
        positions.insert(positions.end(), {a, b, c, a, c, d}); };
    quad(top[0], top[3], top[2], top[1]);
    for (int i = 0; i < 4; ++i)
    {
        const glm::vec3 a = top[i], b = top[(i + 1) % 4];
        quad(a, b, b - glm::vec3(0, .35f, 0), a - glm::vec3(0, .35f, 0));
    }
}

// A 12 m road piece along x, open at its edges: 7 m roadbed at 0, 15 cm curbs,
// 1.5 m sidewalks each side at 0.15 m. Its open border runs down the curb
// faces at both ends. With `vertices`, also the mesh (normals, UVs in metres / 4).
void CurbPiece(std::vector<glm::vec3>& positions, std::vector<Vertex>* vertices, std::vector<uint32_t>* indices)
{
    const float x0 = -6.f, x1 = 6.f;
    const auto quad = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d) {
        positions.insert(positions.end(), {a, b, c, a, c, d});
        if (!vertices) return;
        const glm::vec3 n = glm::normalize(glm::cross(b - a, c - a));
        for (const glm::vec3& p : {a, b, c, d})
        {
            Vertex v{};
            v.pos[0] = p.x; v.pos[1] = p.y; v.pos[2] = p.z;
            v.normal[0] = n.x; v.normal[1] = n.y; v.normal[2] = n.z;
            // Faces across the road (curbs) take x and y, the rest x and z.
            v.uv[0] = p.x * .25f; v.uv[1] = (std::abs(n.y) > .5f ? p.z : p.y) * .25f;
            v.tangent[0] = 1.f; v.tangent[3] = 1.f;
            v.uv1[0] = v.uv[0]; v.uv1[1] = v.uv[1];
            v.uvChannels[0][0] = v.uv[0]; v.uvChannels[0][1] = v.uv[1];
            vertices->push_back(v);
        }
        const uint32_t base = uint32_t(vertices->size() - 4);
        indices->insert(indices->end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    };
    const auto up = [&](float z0, float z1, float y) {   // facing up
        quad({x0, y, z0}, {x0, y, z1}, {x1, y, z1}, {x1, y, z0}); };
    up(-5.f, -3.5f, .15f);
    up(-3.5f, 3.5f, 0.f);
    up(3.5f, 5.f, .15f);
    // Curb faces, facing the road.
    quad({x0, .15f, -3.5f}, {x0, 0.f, -3.5f}, {x1, 0.f, -3.5f}, {x1, .15f, -3.5f});
    quad({x0, .15f, 3.5f}, {x1, .15f, 3.5f}, {x1, 0.f, 3.5f}, {x0, 0.f, 3.5f});
}

using Key = std::tuple<long, long, long>;
Key KeyOf(const glm::vec3& p)
{
    return {std::lround(p.x * 1e4), std::lround(p.y * 1e4), std::lround(p.z * 1e4)};
}

float DistanceToSegment2(const glm::vec2& p, const glm::vec2& a, const glm::vec2& b)
{
    const glm::vec2 d = b - a;
    const float t = std::clamp(glm::dot(p - a, d) / std::max(glm::dot(d, d), 1e-12f), 0.f, 1.f);
    return glm::length(p - (a + d * t));
}
}

TerrainVolumeEdit StitchCase(const char* name, const std::shared_ptr<TerrainStampShape>& shape, glm::vec3 scale,
    float yaw, float band)
{
    std::printf("-- %s\n", name);
    TerrainVolumeEdit edit;
    edit.shape = TerrainVolumeEdit::Shape::Mesh;
    edit.stitch = true;
    edit.band = band;
    edit.a = {8.3f, Ground(8.3f, 7.7f), 7.7f};
    edit.yaw = yaw;
    edit.b = scale;
    edit.stampShape = shape;
    TerrainStampCut cut;
    Check(PlaceTerrainStamp(edit, cut), "placed");
    Check(!edit.ChangesDensity(), "a merged open mesh leaves the density alone");

    // Two chunks meeting at x = 8, under the stamp.
    std::vector<Vertex> va, vb;
    std::vector<uint32_t> ia, ib;
    Sheet(0.f, 8.f, va, ia);
    Sheet(8.f, 16.f, vb, ib);
    const size_t before = ia.size() / 3 + ib.size() / 3;
    std::vector<uint32_t> touched;
    const std::vector<TerrainStampCut> cuts{cut};
    Check(StitchTerrainStamps(va, ia, cuts, &touched), "chunk A cut");
    Check(StitchTerrainStamps(vb, ib, cuts, &touched), "chunk B cut");
    std::printf("  triangles %zu -> %zu, touched %zu\n", before, ia.size() / 3 + ib.size() / 3, touched.size());

    // Every triangle of both chunks, by position.
    std::vector<std::array<glm::vec3, 3>> triangles;
    for (const auto& pair : {std::make_pair(&va, &ia), std::make_pair(&vb, &ib)})
        for (size_t t = 0; t + 2 < pair.second->size(); t += 3)
        {
            std::array<glm::vec3, 3> tri;
            for (int k = 0; k < 3; ++k)
            {
                const Vertex& v = (*pair.first)[(*pair.second)[t + k]];
                tri[k] = {v.pos[0], v.pos[1], v.pos[2]};
            }
            triangles.push_back(tri);
        }

    // Nothing is left inside the stamp's border (seen from above).
    std::vector<glm::vec2> inner;
    for (const auto& p : cut.inner) inner.emplace_back(p.x, p.z);
    const auto insideInner = [&](glm::vec2 p) {
        bool in = false;
        for (size_t i = 0, j = inner.size() - 1; i < inner.size(); j = i++)
            if ((inner[i].y > p.y) != (inner[j].y > p.y) &&
                p.x < (inner[j].x - inner[i].x) * (p.y - inner[i].y) / (inner[j].y - inner[i].y) + inner[i].x)
                in = !in;
        return in;
    };
    size_t inside = 0;
    for (const auto& tri : triangles)
    {
        const glm::vec3 c = (tri[0] + tri[1] + tri[2]) / 3.f;
        inside += insideInner({c.x, c.z});
    }
    Check(inside == 0, "no terrain or strip inside the stamp's border");

    // All one sheet facing up: every edge is shared by two triangles in
    // opposite directions, except the sheet's outer border and the strip's
    // inner edge, which runs along the stamp's border and covers all of it.
    std::map<std::pair<Key, Key>, int> directed;
    size_t facingDown = 0;
    for (const auto& tri : triangles)
    {
        const glm::vec3 n = glm::cross(tri[1] - tri[0], tri[2] - tri[0]);
        facingDown += n.y < -1e-6f;
        for (int k = 0; k < 3; ++k) ++directed[{KeyOf(tri[k]), KeyOf(tri[(k + 1) % 3])}];
    }
    Check(facingDown == 0, "the cut and the strips face up (winding kept)");
    size_t doubled = 0, crack = 0;
    float stampEdge = 0.f;
    for (const auto& [edge, count] : directed)
    {
        if (count > 1) ++doubled;
        if (directed.count({edge.second, edge.first})) continue;
        const glm::vec3 a(std::get<0>(edge.first) * 1e-4f, std::get<1>(edge.first) * 1e-4f, std::get<2>(edge.first) * 1e-4f);
        const glm::vec3 b(std::get<0>(edge.second) * 1e-4f, std::get<1>(edge.second) * 1e-4f, std::get<2>(edge.second) * 1e-4f);
        const auto onBorder = [](const glm::vec3& p) {
            return p.x < 1e-3f || p.x > 16.f - 1e-3f || p.z < 1e-3f || p.z > 16.f - 1e-3f; };
        if (onBorder(a) && onBorder(b)) continue;
        // On the stamp's placed border?
        bool onStamp = false;
        for (size_t i = 0; i < cut.inner.size() && !onStamp; ++i)
        {
            const glm::vec3 p = cut.inner[i], q = cut.inner[(i + 1) % cut.inner.size()];
            const auto near = [&](const glm::vec3& x) {
                const glm::vec3 d = q - p;
                const float t = std::clamp(glm::dot(x - p, d) / glm::dot(d, d), 0.f, 1.f);
                return glm::length(x - (p + d * t)) < 2e-3f;
            };
            onStamp = near(a) && near(b);
        }
        if (onStamp) stampEdge += glm::length(b - a);
        else
        {
            if (crack < 5) std::printf("  open edge (%.3f %.3f %.3f) - (%.3f %.3f %.3f)\n", a.x, a.y, a.z, b.x, b.y, b.z);
            ++crack;
        }
    }
    float perimeter = 0.f;
    for (size_t i = 0; i < cut.inner.size(); ++i) perimeter += glm::length(cut.inner[(i + 1) % cut.inner.size()] - cut.inner[i]);
    std::printf("  strip edge along the stamp %.4f m of %.4f m\n", stampEdge, perimeter);
    Check(doubled == 0, "no doubled edges");
    Check(crack == 0, "no cracks (between the chunks or the cut and the strips)");
    Check(std::abs(stampEdge - perimeter) < 1e-2f, "the strip meets the stamp's whole border");

    // Vertical lines away from the stamp cross the sheet once.
    size_t wrong = 0;
    for (float x = .37f; x < 16.f; x += .9f)
        for (float z = .41f; z < 16.f; z += .9f)
        {
            if (insideInner({x, z})) continue;
            int crossings = 0;
            for (const auto& tri : triangles)
            {
                const glm::vec2 a(tri[0].x, tri[0].z), b(tri[1].x, tri[1].z), c(tri[2].x, tri[2].z), p(x, z);
                const float d = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
                if (std::abs(d) < 1e-12f) continue;
                const float wa = ((b.y - c.y) * (p.x - c.x) + (c.x - b.x) * (p.y - c.y)) / d;
                const float wb = ((c.y - a.y) * (p.x - c.x) + (a.x - c.x) * (p.y - c.y)) / d;
                if (wa >= 0.f && wb >= 0.f && wa + wb <= 1.f) ++crossings;
            }
            wrong += crossings != 1;
        }
    Check(wrong == 0, "one layer outside the stamp (no holes, no overlaps)");
    return edit;
}

// A stitched curb (RoadCurbs, distant terrain's near leaves): a curved run's
// footprint, a long thin border (road side at the roadbed, then the sidewalk
// side back at the curb's top) cut from two tiles meeting under it, each
// filling its own part of the border (FillTerrainStampInteriors clipped to
// its square). The ground must stay one closed sheet: no hole under the curb
// where its mesh is not drawn, no doubled fill where the tiles meet.
void CurbStripCase()
{
    std::printf("-- stitched curb strip across two tiles\n");
    std::vector<glm::vec3> roadSide, sideSide;
    for (int k = 0; k <= 24; ++k)
    {
        const float t = float(k) / 24.f;
        const glm::vec2 p(2.f + 12.f * t, 6.f + 3.f * std::sin(3.14159265f * t));
        const glm::vec2 d = glm::normalize(glm::vec2(12.f, 3.f * 3.14159265f * std::cos(3.14159265f * t)));
        const glm::vec2 w(-d.y, d.x);   // toward the sidewalk (+z side)
        roadSide.emplace_back(p.x, Ground(p.x, p.y) - .15f, p.y);
        const glm::vec2 q = p + w * .15f;
        sideSide.emplace_back(q.x, Ground(p.x, p.y) + .02f, q.y);
    }
    std::vector<glm::vec3> border = roadSide;
    border.insert(border.end(), sideSide.rbegin(), sideSide.rend());
    TerrainStampCut cut;
    Check(MakeTerrainStampCut(border, .5f, false, cut), "curb strip cut made");
    cut.fill = cut.fillStrip = true;
    std::vector<Vertex> va, vb;
    std::vector<uint32_t> ia, ib;
    Sheet(0.f, 8.f, va, ia);
    Sheet(8.f, 16.f, vb, ib);
    const std::vector<TerrainStampCut> cuts{cut};
    std::vector<uint32_t> touched;
    Check(StitchTerrainStamps(va, ia, cuts, &touched) && StitchTerrainStamps(vb, ib, cuts, &touched),
        "both tiles cut");
    const glm::vec2 lowA(0.f, 0.f), highA(8.f, 16.f), lowB(8.f, 0.f), highB(16.f, 16.f);
    const size_t filledA = FillTerrainStampInteriors(va, ia, cuts, &touched, &lowA, &highA);
    const size_t filledB = FillTerrainStampInteriors(vb, ib, cuts, &touched, &lowB, &highB);
    std::printf("  fill triangles %zu + %zu\n", filledA, filledB);
    Check(filledA > 0 && filledB > 0, "each tile fills its part");

    std::vector<std::array<glm::vec3, 3>> triangles;
    for (const auto& pair : {std::make_pair(&va, &ia), std::make_pair(&vb, &ib)})
        for (size_t t = 0; t + 2 < pair.second->size(); t += 3)
        {
            std::array<glm::vec3, 3> tri;
            for (int k = 0; k < 3; ++k)
            {
                const Vertex& v = (*pair.first)[(*pair.second)[t + k]];
                tri[k] = {v.pos[0], v.pos[1], v.pos[2]};
            }
            triangles.push_back(tri);
        }
    std::map<std::pair<Key, Key>, int> directed;
    size_t facingDown = 0;
    for (const auto& tri : triangles)
    {
        const glm::vec3 n = glm::cross(tri[1] - tri[0], tri[2] - tri[0]);
        facingDown += n.y < -1e-7f;
        for (int k = 0; k < 3; ++k) ++directed[{KeyOf(tri[k]), KeyOf(tri[(k + 1) % 3])}];
    }
    Check(facingDown == 0, "cut, strips and fill all face up");
    size_t doubled = 0, open = 0;
    for (const auto& [edge, count] : directed)
    {
        if (count > 1) ++doubled;
        if (directed.count({edge.second, edge.first})) continue;
        const glm::vec3 a(std::get<0>(edge.first) * 1e-4f, 0.f, std::get<2>(edge.first) * 1e-4f);
        const glm::vec3 b(std::get<0>(edge.second) * 1e-4f, 0.f, std::get<2>(edge.second) * 1e-4f);
        const auto onBorder = [](const glm::vec3& p) {
            return p.x < 1e-3f || p.x > 16.f - 1e-3f || p.z < 1e-3f || p.z > 16.f - 1e-3f; };
        if (onBorder(a) && onBorder(b)) continue;
        if (open < 5) std::printf("  open edge (%.4f %.4f) - (%.4f %.4f)\n", a.x, a.z, b.x, b.z);
        ++open;
    }
    std::printf("  doubled %zu open %zu\n", doubled, open);
    for (const auto& [edge, count] : directed)
        if (count > 1)
        {
            std::printf("  doubled (%.4f %.4f) - (%.4f %.4f) x%d\n", std::get<0>(edge.first) * 1e-4f,
                std::get<2>(edge.first) * 1e-4f, std::get<0>(edge.second) * 1e-4f, std::get<2>(edge.second) * 1e-4f,
                count);
            break;
        }
    Check(doubled == 0, "no doubled edges (the tiles fill the border once)");
    Check(open == 0, "closed: the fill meets the strips and the tiles meet each other");
    // Every vertical line crosses the ground once, inside the curb too.
    size_t wrong = 0;
    // (Offsets keep the samples off the sheet's 1 m grid lines and the tiles' seam.)
    for (float x = .3713f; x < 16.f; x += .2311f)
        for (float z = .4127f; z < 16.f; z += .2297f)
        {
            int crossings = 0;
            for (const auto& tri : triangles)
            {
                const glm::vec2 a(tri[0].x, tri[0].z), b(tri[1].x, tri[1].z), c(tri[2].x, tri[2].z), p(x, z);
                const float d = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
                if (std::abs(d) < 1e-12f) continue;
                const float wa = ((b.y - c.y) * (p.x - c.x) + (c.x - b.x) * (p.y - c.y)) / d;
                const float wb = ((c.y - a.y) * (p.x - c.x) + (a.x - c.x) * (p.y - c.y)) / d;
                if (wa >= 0.f && wb >= 0.f && wa + wb <= 1.f) ++crossings;
            }
            if (crossings != 1 && wrong < 12) std::printf("  line (%.2f %.2f): %d crossings\n", x, z, crossings);
            wrong += crossings != 1;
        }
    std::printf("  vertical lines not crossing once: %zu\n", wrong);
    Check(wrong == 0, "one layer everywhere (no hole under the curb, no overlap)");
}

// A building seated in the ground (BuildingAssembly groundFollow, groundDepth): a flat cut
// whose ring keeps the terrain's height but never drops under the ground floor, and its fill
// dug out pitDepth under the floor with walls down from the ring. Two chunks share it.
void SeatedPitCase()
{
    std::printf("-- seated building: ring on the ground, pit under the floor\n");
    const float floorY = -.6f, depth = .3f;   // under the lowest ground round the outline
    TerrainStampCut cut;
    Check(MakeTerrainStampCut({{5.f, floorY, 4.f}, {11.f, floorY, 4.f}, {11.f, floorY, 12.f}, {5.f, floorY, 12.f}},
        .25f, true, cut), "seated cut made");
    cut.flatFloor = floorY;
    cut.fill = true;
    cut.fillCollisionOnly = true;
    cut.pitDepth = depth;
    cut.yHigh += 20.f;
    float ringLow = 1e30f, ringHigh = -1e30f, wallArea = 0.f, floorArea = 0.f, inside = 0.f;
    float lowestFill = 1e30f, highestFill = -1e30f;
    bool wallsInward = true;
    for (const auto& [x0, x1] : {std::make_pair(0.f, 8.f), std::make_pair(8.f, 16.f)})
    {
        std::vector<Vertex> vertices;
        std::vector<uint32_t> indices, touched;
        Sheet(x0, x1, vertices, indices);
        StitchTerrainStamps(vertices, indices, {cut}, &touched);
        const size_t before = indices.size();
        const glm::vec2 low(x0, 0.f), high(x1, 16.f);
        FillTerrainStampInteriors(vertices, indices, {cut}, &touched, &low, &high);
        for (size_t t = 0; t + 2 < before; t += 3)
            for (int k = 0; k < 3; ++k)
            {
                const auto& v = vertices[indices[t + k]];
                const bool onRing = (std::abs(v.pos[0] - 5.f) < 1e-3f || std::abs(v.pos[0] - 11.f) < 1e-3f) &&
                    v.pos[2] > 4.f - 1e-3f && v.pos[2] < 12.f + 1e-3f;
                if (onRing) { ringLow = std::min(ringLow, v.pos[1]); ringHigh = std::max(ringHigh, v.pos[1]); }
            }
        for (size_t t = 0; t + 2 < before; t += 3)
        {
            glm::vec3 c(0.f);
            for (int k = 0; k < 3; ++k) c += glm::vec3(vertices[indices[t + k]].pos[0], 0.f, vertices[indices[t + k]].pos[2]);
            c /= 3.f;
            if (c.x > 5.01f && c.x < 10.99f && c.z > 4.01f && c.z < 11.99f) inside += 1.f;
        }
        for (size_t t = before; t + 2 < indices.size(); t += 3)
        {
            const glm::vec3 a(vertices[indices[t]].pos[0], vertices[indices[t]].pos[1], vertices[indices[t]].pos[2]);
            const glm::vec3 b(vertices[indices[t + 1]].pos[0], vertices[indices[t + 1]].pos[1], vertices[indices[t + 1]].pos[2]);
            const glm::vec3 c(vertices[indices[t + 2]].pos[0], vertices[indices[t + 2]].pos[1], vertices[indices[t + 2]].pos[2]);
            const glm::vec3 n = glm::cross(b - a, c - a);
            for (const auto& p : {a, b, c}) { lowestFill = std::min(lowestFill, p.y); highestFill = std::max(highestFill, p.y); }
            if (std::abs(n.y) > .5f * glm::length(n)) floorArea += .5f * std::abs(n.y);
            else
            {
                wallArea += .5f * glm::length(n);
                // Inward: towards the outline's middle (8, 8), as the sheet's faces point up.
                const glm::vec3 middle = (a + b + c) / 3.f;
                wallsInward = wallsInward && glm::dot(n, glm::vec3(8.f - middle.x, 0.f, 8.f - middle.z)) > 0.f;
            }
        }
    }
    Check(ringLow >= floorY - 1e-4f, "ring never under the ground floor");
    Check(ringHigh > floorY + .3f, "ring keeps the terrain's height where it lies above the floor");
    Check(inside == 0.f, "no ground left inside the outline");
    Check(std::abs(lowestFill - (floorY - depth)) < 1e-4f, "pit floor pitDepth under the ground floor");
    Check(std::abs(floorArea - 48.f) < .05f, "pit floor covers the outline once over both chunks");
    Check(wallArea > 28.f * depth, "walls run from the ring down to the pit floor");
    Check(wallsInward, "walls face into the pit");
    std::printf("  ring %.3f..%.3f, fill %.3f..%.3f, floor %.2f m2, walls %.2f m2\n", ringLow, ringHigh, lowestFill,
        highestFill, floorArea, wallArea);
}

int main(int argc, char** argv)
{
    if (argc == 3 && std::string(argv[1]) == "--write-road")
    {
        // The curb piece as an engine mesh, for trying the merge in a scene.
        std::vector<glm::vec3> positions;
        std::vector<Vertex> vertices;
        std::vector<uint32_t> indices;
        CurbPiece(positions, &vertices, &indices);
        const bool ok = Mesh::SaveNativeFile(argv[2], vertices, indices);
        std::printf("%s %s (%zu triangles)\n", ok ? "wrote" : "could not write", argv[2], indices.size() / 3);
        return ok ? 0 : 1;
    }
    std::vector<glm::vec3> road;
    RoadPiece(road);
    auto shape = TerrainStampShape::FromTriangles(road);
    Check(shape && shape->open && shape->border.size() == 4, "open road piece: border is its 4-point open loop");
    if (!shape) return 1;
    Check(std::abs(shape->border[0].y + .2f) < 1e-4f, "border lies on the open (lower) edges");

    // A closed box: border is its outline seen from above, not open.
    {
        std::vector<glm::vec3> box;
        const glm::vec3 c[8] = {{-1, 0, -1}, {1, 0, -1}, {1, 0, 1}, {-1, 0, 1}, {-1, 1, -1}, {1, 1, -1}, {1, 1, 1}, {-1, 1, 1}};
        const int faces[6][4] = {{0, 1, 2, 3}, {4, 7, 6, 5}, {0, 4, 5, 1}, {1, 5, 6, 2}, {2, 6, 7, 3}, {3, 7, 4, 0}};
        for (const auto& f : faces) box.insert(box.end(), {c[f[0]], c[f[1]], c[f[2]], c[f[0]], c[f[2]], c[f[3]]});
        auto closed = TerrainStampShape::FromTriangles(box);
        Check(closed && !closed->open && closed->border.size() == 4, "closed box: hull outline, not open");
    }

    const TerrainVolumeEdit edit = StitchCase("skirted road piece", shape, {1.5f, 1.f, 1.f}, 30.f, 1.f);
    {
        std::vector<glm::vec3> curb;
        CurbPiece(curb, nullptr, nullptr);
        auto curbShape = TerrainStampShape::FromTriangles(curb);
        Check(curbShape && curbShape->open && curbShape->border.size() == 12,
            "curb piece: border runs down the curbs at its ends (12 points)");
        if (curbShape)
        {
            StitchCase("curb piece, turned", curbShape, {.5f, 1.f, .5f}, -20.f, 1.f);
            StitchCase("curb piece, band 0 (2 cm)", curbShape, {.5f, 1.f, .5f}, 63.f, 0.f);
            // Two pieces crossing: their footprints act as one (no hole
            // where both overlap, no ground left inside either).
            std::printf("-- two crossing pieces\n");
            std::vector<TerrainStampCut> both(2);
            TerrainVolumeEdit one, two;
            for (auto* e : {&one, &two})
            {
                e->shape = TerrainVolumeEdit::Shape::Mesh;
                e->stitch = true;
                e->band = 1.f;
                e->b = {.5f, 1.f, .5f};
                e->stampShape = curbShape;
            }
            one.a = {7.f, Ground(7.f, 7.f) + .2f, 7.f};
            one.yaw = 10.f;
            two.a = {9.5f, Ground(9.5f, 9.f) + .3f, 9.f};
            two.yaw = 75.f;
            Check(PlaceTerrainStamp(one, both[0]) && PlaceTerrainStamp(two, both[1]), "both placed");
            std::vector<Vertex> va, vb;
            std::vector<uint32_t> ia, ib;
            Sheet(0.f, 8.f, va, ia);
            Sheet(8.f, 16.f, vb, ib);
            StitchTerrainStamps(va, ia, both);
            StitchTerrainStamps(vb, ib, both);
            std::vector<std::array<glm::vec3, 3>> tris;
            for (const auto& pair : {std::make_pair(&va, &ia), std::make_pair(&vb, &ib)})
                for (size_t t = 0; t + 2 < pair.second->size(); t += 3)
                {
                    std::array<glm::vec3, 3> tri;
                    for (int k = 0; k < 3; ++k)
                    {
                        const Vertex& v = (*pair.first)[(*pair.second)[t + k]];
                        tri[k] = {v.pos[0], v.pos[1], v.pos[2]};
                    }
                    tris.push_back(tri);
                }
            const auto inPolygon = [](const std::vector<glm::vec2>& poly, glm::vec2 p) {
                bool in = false;
                for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
                    if ((poly[i].y > p.y) != (poly[j].y > p.y) &&
                        p.x < (poly[j].x - poly[i].x) * (p.y - poly[i].y) / (poly[j].y - poly[i].y) + poly[i].x)
                        in = !in;
                return in;
            };
            std::vector<glm::vec2> innerOne, innerTwo;
            for (const auto& p : both[0].inner) innerOne.emplace_back(p.x, p.z);
            for (const auto& p : both[1].inner) innerTwo.emplace_back(p.x, p.z);
            size_t inside = 0, wrong = 0, downward = 0;
            for (const auto& tri : tris)
            {
                const glm::vec3 c = (tri[0] + tri[1] + tri[2]) / 3.f;
                inside += inPolygon(innerOne, {c.x, c.z}) || inPolygon(innerTwo, {c.x, c.z});
                downward += glm::cross(tri[1] - tri[0], tri[2] - tri[0]).y < -1e-6f;
            }
            for (float x = .37f; x < 16.f; x += .7f)
                for (float z = .41f; z < 16.f; z += .7f)
                {
                    if (inPolygon(both[0].outer, {x, z}) || inPolygon(both[1].outer, {x, z})) continue;
                    int crossings = 0;
                    for (const auto& tri : tris)
                    {
                        const glm::vec2 a(tri[0].x, tri[0].z), b(tri[1].x, tri[1].z), c(tri[2].x, tri[2].z), p(x, z);
                        const float d = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
                        if (std::abs(d) < 1e-12f) continue;
                        const float wa = ((b.y - c.y) * (p.x - c.x) + (c.x - b.x) * (p.y - c.y)) / d;
                        const float wb = ((c.y - a.y) * (p.x - c.x) + (a.x - c.x) * (p.y - c.y)) / d;
                        if (wa >= 0.f && wb >= 0.f && wa + wb <= 1.f) ++crossings;
                    }
                    wrong += crossings != 1;
                }
            // Between the pieces (inside a footprint, outside both borders):
            // covered by the strips and the junction fill, no hole.
            size_t holes = 0, probes = 0;
            for (float x = .13f; x < 16.f; x += .11f)
                for (float z = .17f; z < 16.f; z += .11f)
                {
                    const glm::vec2 p(x, z);
                    if (!(inPolygon(both[0].outer, p) || inPolygon(both[1].outer, p)) ||
                        inPolygon(innerOne, p) || inPolygon(innerTwo, p)) continue;
                    ++probes;
                    bool hit = false;
                    for (const auto& tri : tris)
                    {
                        const glm::vec2 a(tri[0].x, tri[0].z), b(tri[1].x, tri[1].z), c(tri[2].x, tri[2].z);
                        const float d = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
                        if (std::abs(d) < 1e-12f) continue;
                        const float wa = ((b.y - c.y) * (p.x - c.x) + (c.x - b.x) * (p.y - c.y)) / d;
                        const float wb = ((c.y - a.y) * (p.x - c.x) + (a.x - c.x) * (p.y - c.y)) / d;
                        if (wa >= -1e-5f && wb >= -1e-5f && wa + wb <= 1.f + 1e-5f) { hit = true; break; }
                    }
                    if (!hit && holes < 4) std::printf("  hole at %.2f %.2f\n", x, z);
                    holes += !hit;
                }
            std::printf("  %zu of %zu probes between the pieces uncovered\n", holes, probes);
            Check(holes == 0, "no hole between the pieces");
            Check(inside == 0, "no ground or strip inside either piece");
            Check(downward == 0, "everything faces up");
            Check(wrong == 0, "one layer outside both footprints");
        }
    }


    // The file format keeps the merge settings.
    {
        const char* path = "mesh_stamp_test.volumeedit";
        TerrainVolumeEdit saved = edit;
        saved.meshPath = "Assets/Missing/road.mesh";
        saved.materialPath = "Assets/Missing/road.material";
        saved.band = .75f;
        SaveTerrainVolumeEdits(path, {saved});
        std::vector<TerrainVolumeEdit> loaded;
        const bool ok = LoadTerrainVolumeEdits(path, loaded);
        Check(ok && loaded.size() == 1 && loaded[0].stitch && std::abs(loaded[0].band - .75f) < 1e-5f &&
            loaded[0].materialPath == saved.materialPath, ".volumeedit keeps stitch, band and material");
        if (!(ok && loaded.size() == 1))
            std::printf("  load ok %d, %zu edits\n", int(ok), loaded.size());
        else
            std::printf("  stitch %d band %.3f material '%s'\n", int(loaded[0].stitch), loaded[0].band,
                loaded[0].materialPath.c_str());
        std::remove(path);
    }
    CurbStripCase();
    SeatedPitCase();
    std::printf(g_failures ? "%d FAILED\n" : "all passed\n", g_failures);
    return g_failures ? 1 : 0;
}
