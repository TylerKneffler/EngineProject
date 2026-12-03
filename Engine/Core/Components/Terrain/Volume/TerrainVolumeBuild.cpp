#include "Core/Components/Terrain/Volume/TerrainVolumeBuild.h"

#include "Core/Components/Terrain/Terrain.h"
#include "Core/Components/Terrain/Editing/TerrainMeshStamp.h"
#include "Core/Components/Terrain/Data/TerrainSurfaceSample.h"
#include "Core/Components/Mesh/Mesh.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <map>
#include <mutex>
#include <sstream>
#include <unordered_map>

namespace Engine::Components
{
namespace
{
float SmoothMax(float a, float b, float k)
{
    if (k <= 0.f) return std::max(a, b);
    const float h = std::clamp(.5f + .5f * (a - b) / k, 0.f, 1.f);
    return b + (a - b) * h + k * h * (1.f - h);
}
float SmoothMin(float a, float b, float k) { return -SmoothMax(-a, -b, k); }

// Closest point on triangle abc to p (Ericson, Real-Time Collision Detection 5.1.5).
glm::vec3 ClosestOnTriangle(const glm::vec3& p, const glm::vec3& a, const glm::vec3& b, const glm::vec3& c)
{
    const glm::vec3 ab = b - a, ac = c - a, ap = p - a;
    const float d1 = glm::dot(ab, ap), d2 = glm::dot(ac, ap);
    if (d1 <= 0.f && d2 <= 0.f) return a;
    const glm::vec3 bp = p - b;
    const float d3 = glm::dot(ab, bp), d4 = glm::dot(ac, bp);
    if (d3 >= 0.f && d4 <= d3) return b;
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.f && d1 >= 0.f && d3 <= 0.f) return a + ab * (d1 / (d1 - d3));
    const glm::vec3 cp = p - c;
    const float d5 = glm::dot(ab, cp), d6 = glm::dot(ac, cp);
    if (d6 >= 0.f && d5 <= d6) return c;
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.f && d2 >= 0.f && d6 <= 0.f) return a + ac * (d2 / (d2 - d6));
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0.f && (d4 - d3) >= 0.f && (d5 - d6) >= 0.f)
        return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    const float denominator = 1.f / (va + vb + vc);
    return a + ab * (vb * denominator) + ac * (vc * denominator);
}
}

float TerrainMeshDistance::Sample(const glm::vec3& p) const
{
    if (distances.empty() || size.x < 2 || size.y < 2 || size.z < 2) return 1e30f;
    const glm::vec3 g = (p - minimum) / cell;
    const glm::vec3 clamped = glm::clamp(g, glm::vec3(0.f), glm::vec3(size - 1));
    const glm::ivec3 i0 = glm::min(glm::ivec3(glm::floor(clamped)), size - 2);
    const glm::vec3 t = clamped - glm::vec3(i0);
    const auto at = [&](int x, int y, int z) {
        return distances[(size_t(z) * size.y + y) * size.x + x];
    };
    float d = 0.f;
    for (int corner = 0; corner < 8; ++corner)
    {
        const int dx = corner & 1, dy = (corner >> 1) & 1, dz = (corner >> 2) & 1;
        const float w = (dx ? t.x : 1.f - t.x) * (dy ? t.y : 1.f - t.y) * (dz ? t.z : 1.f - t.z);
        if (w > 0.f) d += w * at(i0.x + dx, i0.y + dy, i0.z + dz);
    }
    const float away = glm::length((g - clamped) * cell);
    return away > 0.f ? std::max(d, 0.f) + away : d;
}

std::shared_ptr<TerrainMeshDistance> TerrainMeshDistance::Bake(const std::vector<glm::vec3>& triangles, int samples)
{
    const size_t count = triangles.size() / 3;
    if (!count) return nullptr;
    glm::vec3 low(1e30f), high(-1e30f);
    for (const auto& p : triangles) { low = glm::min(low, p); high = glm::max(high, p); }
    samples = std::clamp(samples, 8, 128);
    const float extent = std::max({high.x - low.x, high.y - low.y, high.z - low.z});
    if (!(extent > 0.f) || !std::isfinite(extent)) return nullptr;
    auto result = std::make_shared<TerrainMeshDistance>();
    result->cell = std::max(extent / float(samples - 1), 1.e-3f);
    constexpr int Pad = 3;              // grid cells past the mesh
    result->band = 8.f * result->cell;  // exact within this of the surface
    result->minimum = low - glm::vec3(Pad * result->cell);
    result->size = glm::ivec3(glm::ceil((high - low) / result->cell)) + 1 + 2 * Pad;
    result->maximum = result->minimum + glm::vec3(result->size - 1) * result->cell;
    const glm::ivec3 size = result->size;
    auto& distances = result->distances;
    distances.assign(size_t(size.x) * size.y * size.z, result->band);
    const auto point = [&](int x, int y, int z) { return result->minimum + glm::vec3(x, y, z) * result->cell; };
    // Unsigned distance within the band: each triangle updates the samples
    // within the band of its bounds.
    for (size_t t = 0; t < count; ++t)
    {
        const glm::vec3& a = triangles[t * 3], &b = triangles[t * 3 + 1], &c = triangles[t * 3 + 2];
        const glm::vec3 tl = glm::min(a, glm::min(b, c)) - glm::vec3(result->band);
        const glm::vec3 th = glm::max(a, glm::max(b, c)) + glm::vec3(result->band);
        const glm::ivec3 i0 = glm::clamp(glm::ivec3(glm::floor((tl - result->minimum) / result->cell)),
            glm::ivec3(0), size - 1);
        const glm::ivec3 i1 = glm::clamp(glm::ivec3(glm::ceil((th - result->minimum) / result->cell)),
            glm::ivec3(0), size - 1);
        for (int z = i0.z; z <= i1.z; ++z)
            for (int y = i0.y; y <= i1.y; ++y)
                for (int x = i0.x; x <= i1.x; ++x)
                {
                    const glm::vec3 p = point(x, y, z);
                    float& d = distances[(size_t(z) * size.y + y) * size.x + x];
                    d = std::min(d, glm::length(p - ClosestOnTriangle(p, a, b, c)));
                }
    }
    // Inside or outside: crossings of a line along +x through each row of
    // samples (nudged off the sample lattice so it misses edges and vertices).
    const float nudgeY = .000137f * result->cell, nudgeZ = .000193f * result->cell;
    std::vector<float> hits;
    for (int z = 0; z < size.z; ++z)
        for (int y = 0; y < size.y; ++y)
        {
            const glm::vec3 origin = point(0, y, z) + glm::vec3(0.f, nudgeY, nudgeZ);
            hits.clear();
            for (size_t t = 0; t < count; ++t)
            {
                const glm::vec3& a = triangles[t * 3], &b = triangles[t * 3 + 1], &c = triangles[t * 3 + 2];
                if (origin.y < std::min({a.y, b.y, c.y}) || origin.y > std::max({a.y, b.y, c.y}) ||
                    origin.z < std::min({a.z, b.z, c.z}) || origin.z > std::max({a.z, b.z, c.z})) continue;
                // Barycentric in the (y, z) projection.
                const float d = (b.y - a.y) * (c.z - a.z) - (c.y - a.y) * (b.z - a.z);
                if (std::abs(d) < 1.e-12f) continue;
                const float u = ((origin.y - a.y) * (c.z - a.z) - (c.y - a.y) * (origin.z - a.z)) / d;
                const float v = ((b.y - a.y) * (origin.z - a.z) - (origin.y - a.y) * (b.z - a.z)) / d;
                if (u < 0.f || v < 0.f || u + v > 1.f) continue;
                hits.push_back(a.x + u * (b.x - a.x) + v * (c.x - a.x));
            }
            std::sort(hits.begin(), hits.end());
            size_t passed = 0;
            for (int x = 0; x < size.x; ++x)
            {
                const float px = origin.x + x * result->cell;
                while (passed < hits.size() && hits[passed] < px) ++passed;
                if (passed % 2 == 1) distances[(size_t(z) * size.y + y) * size.x + x] *= -1.f;
            }
        }
    return result;
}

std::shared_ptr<const TerrainMeshDistance> TerrainMeshDistance::Get(const std::string& meshPath)
{
    if (meshPath.empty()) return nullptr;
    static std::mutex mutex;
    static std::map<std::string, std::shared_ptr<const TerrainMeshDistance>> cache;
    const std::string key = Mesh::ResolveFilePath(meshPath);
    {
        std::lock_guard lock(mutex);
        if (const auto found = cache.find(key); found != cache.end()) return found->second;
    }
    std::shared_ptr<const TerrainMeshDistance> baked;
    try
    {
        Mesh mesh;
        mesh.LoadFromFile(meshPath);
        const auto& vertices = mesh.GetVertices();
        const auto& indices = mesh.GetIndices();
        std::vector<glm::vec3> triangles;
        const auto position = [&](size_t i) {
            return glm::vec3(vertices[i].pos[0], vertices[i].pos[1], vertices[i].pos[2]); };
        if (!indices.empty())
        {
            for (size_t i = 0; i + 2 < indices.size(); i += 3)
                for (int k = 0; k < 3; ++k)
                    if (indices[i + k] < vertices.size()) triangles.push_back(position(indices[i + k]));
        }
        else
            for (size_t i = 0; i + 2 < vertices.size(); i += 3)
                for (int k = 0; k < 3; ++k) triangles.push_back(position(i + k));
        triangles.resize(triangles.size() / 3 * 3);
        baked = Bake(triangles);
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "[TerrainVolumeEdit] mesh %s: %s\n", meshPath.c_str(), error.what());
    }
    std::lock_guard lock(mutex);
    return cache.emplace(key, baked).first->second;
}

bool TerrainVolumeEdit::ResolveMesh()
{
    if (shape != Shape::Mesh) return true;
    if (!meshDistance) meshDistance = TerrainMeshDistance::Get(meshPath);
    if (stitch && !stampShape) stampShape = TerrainStampShape::Get(meshPath);
    return meshDistance != nullptr;
}

bool TerrainVolumeEdit::ChangesDensity() const
{
    if (detailOnly) return false;
    return !(stitch && stampShape && stampShape->open);
}

namespace
{
// A mesh edit's frame: into the mesh's space (turned back by yaw, unscaled).
glm::vec3 MeshLocal(const TerrainVolumeEdit& edit, const glm::vec3& p)
{
    const float angle = glm::radians(edit.yaw), c = std::cos(angle), s = std::sin(angle);
    const glm::vec3 d = p - edit.a;
    const glm::vec3 turned(c * d.x - s * d.z, d.y, s * d.x + c * d.z);
    return turned / glm::max(glm::abs(edit.b), glm::vec3(1.e-4f));
}
// Its corners back in the cell's space (the inverse of MeshLocal).
glm::vec3 MeshWorld(const TerrainVolumeEdit& edit, const glm::vec3& local)
{
    const float angle = glm::radians(edit.yaw), c = std::cos(angle), s = std::sin(angle);
    const glm::vec3 scaled = local * glm::max(glm::abs(edit.b), glm::vec3(1.e-4f));
    return edit.a + glm::vec3(c * scaled.x + s * scaled.z, scaled.y, -s * scaled.x + c * scaled.z);
}
void MeshBounds(const TerrainVolumeEdit& edit, glm::vec3& low, glm::vec3& high)
{
    low = high = edit.a;
    if (!edit.meshDistance) return;
    low = glm::vec3(1e30f); high = glm::vec3(-1e30f);
    for (int corner = 0; corner < 8; ++corner)
    {
        const glm::vec3 local((corner & 1) ? edit.meshDistance->maximum.x : edit.meshDistance->minimum.x,
            (corner & 2) ? edit.meshDistance->maximum.y : edit.meshDistance->minimum.y,
            (corner & 4) ? edit.meshDistance->maximum.z : edit.meshDistance->minimum.z);
        const glm::vec3 world = MeshWorld(edit, local);
        low = glm::min(low, world); high = glm::max(high, world);
    }
}
}

float TerrainVolumeEdit::Distance(const glm::vec3& p) const
{
    switch (shape)
    {
    case Shape::Sphere:
        return glm::length(p - a) - radius;
    case Shape::Capsule:
    {
        const glm::vec3 ab = b - a;
        const float length = glm::dot(ab, ab);
        const float t = length > 0.f ? std::clamp(glm::dot(p - a, ab) / length, 0.f, 1.f) : 0.f;
        return glm::length(p - (a + ab * t)) - radius;
    }
    case Shape::Box:
    {
        const float angle = glm::radians(yaw), c = std::cos(angle), s = std::sin(angle);
        const glm::vec3 d = p - a;
        // Into the box's frame (turned back by yaw about y).
        const glm::vec3 local(c * d.x - s * d.z, d.y, s * d.x + c * d.z);
        const glm::vec3 inner = glm::max(b - glm::vec3(radius), glm::vec3(0.f));
        const glm::vec3 q = glm::abs(local) - inner;
        return glm::length(glm::max(q, glm::vec3(0.f))) + std::min(std::max(q.x, std::max(q.y, q.z)), 0.f) - radius;
    }
    case Shape::Mesh:
    {
        if (!meshDistance) return 1e30f;
        // Distances shrink with the smallest scale (a conservative bound when
        // the mesh is stretched unevenly).
        const glm::vec3 scale = glm::max(glm::abs(b), glm::vec3(1.e-4f));
        return meshDistance->Sample(MeshLocal(*this, p)) * std::min({scale.x, scale.y, scale.z});
    }
    }
    return 1e30f;
}

glm::vec3 TerrainVolumeEdit::Minimum() const
{
    // A merged mesh's strip reaches its band past the mesh.
    const float pad = blend + (shape == Shape::Mesh && stitch ? band : 0.f) + 1e-3f;
    switch (shape)
    {
    case Shape::Sphere: return a - glm::vec3(radius + pad);
    case Shape::Capsule: return glm::min(a, b) - glm::vec3(radius + pad);
    case Shape::Box:
    {
        const float r = glm::length(glm::vec2(b.x, b.z));   // any yaw
        return a - glm::vec3(r, b.y, r) - glm::vec3(pad);
    }
    case Shape::Mesh:
    {
        glm::vec3 low, high;
        MeshBounds(*this, low, high);
        return low - glm::vec3(pad);
    }
    }
    return a;
}

glm::vec3 TerrainVolumeEdit::Maximum() const
{
    // A merged mesh's strip reaches its band past the mesh.
    const float pad = blend + (shape == Shape::Mesh && stitch ? band : 0.f) + 1e-3f;
    switch (shape)
    {
    case Shape::Sphere: return a + glm::vec3(radius + pad);
    case Shape::Capsule: return glm::max(a, b) + glm::vec3(radius + pad);
    case Shape::Box:
    {
        const float r = glm::length(glm::vec2(b.x, b.z));
        return a + glm::vec3(r, b.y, r) + glm::vec3(pad);
    }
    case Shape::Mesh:
    {
        glm::vec3 low, high;
        MeshBounds(*this, low, high);
        return high + glm::vec3(pad);
    }
    }
    return a;
}

TerrainVolumeEdit TerrainVolumeEdit::Shifted(const glm::vec3& offset) const
{
    TerrainVolumeEdit edit = *this;
    edit.a += offset;
    if (shape == Shape::Capsule) edit.b += offset;
    return edit;
}

bool LoadTerrainVolumeEdits(const std::string& path, std::vector<TerrainVolumeEdit>& edits)
{
    edits.clear();
    std::ifstream file(path);
    if (!file) return true;
    std::string line;
    while (std::getline(file, line))
    {
        // '#' starts a comment, outside a quoted mesh path.
        bool quoted = false;
        for (size_t i = 0; i < line.size(); ++i)
        {
            if (line[i] == '"') quoted = !quoted;
            else if (line[i] == '#' && !quoted) { line.resize(i); break; }
        }
        std::istringstream in(line);
        std::string operation, shape;
        if (!(in >> operation)) continue;
        TerrainVolumeEdit edit;
        if (operation == "add") edit.subtract = false;
        else if (operation == "detail") { edit.subtract = false; edit.detailOnly = true; edit.detail = 2; }
        else if (operation != "subtract") return false;
        in >> shape;
        bool ok = false;
        if (shape == "sphere")
        {
            edit.shape = TerrainVolumeEdit::Shape::Sphere;
            ok = static_cast<bool>(in >> edit.a.x >> edit.a.y >> edit.a.z >> edit.radius >> edit.blend);
        }
        else if (shape == "capsule")
        {
            edit.shape = TerrainVolumeEdit::Shape::Capsule;
            ok = static_cast<bool>(in >> edit.a.x >> edit.a.y >> edit.a.z >> edit.b.x >> edit.b.y >> edit.b.z >>
                edit.radius >> edit.blend);
        }
        else if (shape == "box")
        {
            edit.shape = TerrainVolumeEdit::Shape::Box;
            ok = static_cast<bool>(in >> edit.a.x >> edit.a.y >> edit.a.z >> edit.b.x >> edit.b.y >> edit.b.z >>
                edit.yaw >> edit.radius >> edit.blend);
        }
        else if (shape == "mesh")
        {
            edit.shape = TerrainVolumeEdit::Shape::Mesh;
            ok = static_cast<bool>(in >> std::quoted(edit.meshPath) >> edit.a.x >> edit.a.y >> edit.a.z >>
                edit.yaw >> edit.b.x >> edit.b.y >> edit.b.z >> edit.blend) && !edit.meshPath.empty();
        }
        if (!ok) return false;
        std::string option;
        while (in >> option)
        {
            if (option == "detail") { if (!(in >> edit.detail)) return false; }
            else if (option == "stitch" && edit.shape == TerrainVolumeEdit::Shape::Mesh)
            {
                if (!(in >> edit.band)) return false;
                edit.stitch = true;
                edit.band = std::max(edit.band, 0.f);
            }
            else if (option == "material" && edit.shape == TerrainVolumeEdit::Shape::Mesh)
            {
                if (!(in >> std::quoted(edit.materialPath))) return false;
            }
            else return false;
        }
        edit.detail = edit.detail >= 4 ? 4 : edit.detail >= 2 ? 2 : 1;
        edit.radius = std::max(edit.radius, 0.f);
        edit.blend = std::max(edit.blend, 0.f);
        // A mesh that cannot be read leaves the ground alone (Distance is far).
        if (edit.shape == TerrainVolumeEdit::Shape::Mesh && !edit.ResolveMesh())
            std::fprintf(stderr, "[TerrainVolumeEdit] %s: cannot read mesh %s\n", path.c_str(), edit.meshPath.c_str());
        edits.push_back(edit);
    }
    return true;
}

bool SaveTerrainVolumeEdits(const std::string& path, const std::vector<TerrainVolumeEdit>& edits)
{
    std::ofstream file(path, std::ios::trunc);
    if (!file) return false;
    file << "# Volume terrain edits (TerrainVolumeEdit), cell space, applied in order.\n";
    for (const auto& edit : edits)
    {
        file << (edit.detailOnly ? "detail " : edit.subtract ? "subtract " : "add ");
        switch (edit.shape)
        {
        case TerrainVolumeEdit::Shape::Sphere:
            file << "sphere " << edit.a.x << ' ' << edit.a.y << ' ' << edit.a.z << ' ' << edit.radius;
            break;
        case TerrainVolumeEdit::Shape::Capsule:
            file << "capsule " << edit.a.x << ' ' << edit.a.y << ' ' << edit.a.z << ' ' << edit.b.x << ' '
                << edit.b.y << ' ' << edit.b.z << ' ' << edit.radius;
            break;
        case TerrainVolumeEdit::Shape::Box:
            file << "box " << edit.a.x << ' ' << edit.a.y << ' ' << edit.a.z << ' ' << edit.b.x << ' '
                << edit.b.y << ' ' << edit.b.z << ' ' << edit.yaw << ' ' << edit.radius;
            break;
        case TerrainVolumeEdit::Shape::Mesh:
            file << "mesh " << std::quoted(edit.meshPath) << ' ' << edit.a.x << ' ' << edit.a.y << ' ' << edit.a.z
                << ' ' << edit.yaw << ' ' << edit.b.x << ' ' << edit.b.y << ' ' << edit.b.z;
            break;
        }
        file << ' ' << edit.blend;
        // Written when it differs from the line's default (detail lines: 2).
        if (edit.detail != (edit.detailOnly ? 2 : 1)) file << " detail " << edit.detail;
        if (edit.shape == TerrainVolumeEdit::Shape::Mesh)
        {
            if (edit.stitch) file << " stitch " << edit.band;
            if (!edit.materialPath.empty()) file << " material " << std::quoted(edit.materialPath);
        }
        file << '\n';
    }
    return static_cast<bool>(file);
}

namespace
{
// A cell's heights with its neighbours' rows around them, `ring` points deep
// (enough for `reach` metres past the edges); a missing neighbour repeats the
// border. Shared by BuildTerrainVolume and TerrainDensityField, so both
// sample one ground.
void WideHeights(const TerrainVolumeInput& terrain, float reach, std::vector<float>& heights,
    int& ring, int& wideX, int& wideY)
{
    const int cellsX = terrain.cellsX, cellsY = terrain.cellsY;
    ring = static_cast<int>(std::ceil(reach / std::min(terrain.cellWidth, terrain.cellDepth))) + 1;
    wideX = cellsX + 2 * ring;
    wideY = cellsY + 2 * ring;
    heights.assign(size_t(wideX + 1) * (wideY + 1), 0.f);
    const size_t cellPoints = terrain.heights.size();
    for (int row = 0; row <= wideY; ++row)
        for (int col = 0; col <= wideX; ++col)
        {
            int x = col - ring, z = row - ring;
            const int dx = x < 0 ? -1 : x > cellsX ? 1 : 0;
            const int dz = z < 0 ? -1 : z > cellsY ? 1 : 0;
            const auto& source = terrain.neighbourHeights[size_t((dz + 1) * 3 + dx + 1)];
            const std::vector<float>* from = &terrain.heights;
            if ((dx || dz) && source.size() == cellPoints) { from = &source; x -= dx * cellsX; z -= dz * cellsY; }
            x = std::clamp(x, 0, cellsX);
            z = std::clamp(z, 0, cellsY);
            heights[size_t(row) * (wideX + 1) + col] = (*from)[size_t(z) * (cellsX + 1) + x];
        }
}
}

TerrainDensityField::TerrainDensityField(const TerrainVolumeInput& input, float reach, float editPad)
{
    if (input.cellsX < 1 || input.cellsY < 1 ||
        input.heights.size() != size_t(input.cellsX + 1) * (input.cellsY + 1)) return;
    int ring = 0;
    WideHeights(input, reach, m_heights, ring, m_wideX, m_wideY);
    m_cellWidth = input.cellWidth;
    m_cellDepth = input.cellDepth;
    m_shiftX = ring * input.cellWidth;
    m_shiftZ = ring * input.cellDepth;
    m_editLow = glm::vec3(1e30f);
    m_editHigh = glm::vec3(-1e30f);
    for (const auto& edit : input.edits)
    {
        if (!edit.ChangesDensity()) continue;
        m_edits.push_back(edit);
        m_lows.push_back(edit.Minimum() - glm::vec3(std::max(editPad, 0.f)));
        m_highs.push_back(edit.Maximum() + glm::vec3(std::max(editPad, 0.f)));
        m_editLow = glm::min(m_editLow, m_lows.back());
        m_editHigh = glm::max(m_editHigh, m_highs.back());
    }
    m_valid = true;
}

float TerrainDensityField::At(const glm::vec3& p) const
{
    if (!m_valid) return -1.f;
    float h = 0.f;
    glm::vec3 normal(0.f, 1.f, 0.f);
    SampleTerrainSurface(m_heights, m_wideX, m_wideY, m_cellWidth, m_cellDepth,
        p.x + m_shiftX, p.z + m_shiftZ, h, &normal);
    float d = (h - p.y) * std::max(normal.y, .05f);
    if (m_edits.empty() || glm::any(glm::lessThan(p, m_editLow)) || glm::any(glm::greaterThan(p, m_editHigh)))
        return d;
    for (size_t i = 0; i < m_edits.size(); ++i)
    {
        if (glm::any(glm::lessThan(p, m_lows[i])) || glm::any(glm::greaterThan(p, m_highs[i]))) continue;
        const auto& edit = m_edits[i];
        const float shape = edit.Distance(p);
        d = edit.subtract ? SmoothMin(d, shape, edit.blend) : SmoothMax(d, -shape, edit.blend);
    }
    return d;
}

bool TerrainDensityField::EditsReach(const glm::vec3& low, const glm::vec3& high) const
{
    if (m_edits.empty() || glm::any(glm::lessThan(high, m_editLow)) || glm::any(glm::greaterThan(low, m_editHigh)))
        return false;
    for (size_t i = 0; i < m_edits.size(); ++i)
        if (glm::all(glm::lessThanEqual(m_lows[i], high)) && glm::all(glm::greaterThanEqual(m_highs[i], low)))
            return true;
    return false;
}

TerrainVolumeInput TerrainVolumeInput::From(const Terrain& terrain)
{
    TerrainVolumeInput input;
    input.cellsX = terrain.cellsX; input.cellsY = terrain.cellsY;
    input.cellWidth = terrain.cellWidth; input.cellDepth = terrain.cellDepth;
    input.heights = terrain.heights;
    return input;
}

std::shared_ptr<TerrainVolume> BuildTerrainVolume(const Terrain& terrain, float spacing, float band)
{
    return BuildTerrainVolume(TerrainVolumeInput::From(terrain), spacing, band);
}

std::shared_ptr<TerrainVolume> BuildTerrainVolume(const TerrainVolumeInput& terrain, float spacing, float band)
{
    const int cellsX = terrain.cellsX, cellsY = terrain.cellsY;
    if (cellsX < 1 || cellsY < 1 || terrain.heights.size() != size_t(cellsX + 1) * (cellsY + 1) ||
        spacing <= 0.f)
        return nullptr;
    const float width = cellsX * terrain.cellWidth, depth = cellsY * terrain.cellDepth;
    // A margin past the cell on every side, as wide as the coarsest level's
    // cell (VolumeTerrain samples every 8th sample there): surface nets puts
    // vertices at cell centres and drops cells without samples on both
    // sides, so without it a coarse level stopped up to a coarse cell short
    // of the edge and neighbouring cells left gaps (the escarpment at 250 m;
    // one sample only closed the gap at full detail). The margin is read,
    // not meshed: chunks cover the interior, the cell itself. Past the edge
    // the ground is the neighbours' (their heights), so a
    // coarse level bends there as theirs does and both meet.
    constexpr int Margin = 9;
    const float reach = Margin * spacing;

    // The heights with the neighbours' rows around them, `ring` points deep;
    // a missing neighbour repeats the border.
    int ring = 0, wideX = 0, wideY = 0;
    std::vector<float> heights;
    WideHeights(terrain, reach, heights, ring, wideX, wideY);
    const float shiftX = ring * terrain.cellWidth, shiftZ = ring * terrain.cellDepth;
    const auto heightAt = [&](float x, float z, glm::vec3* normal)
    {
        // SampleTerrainSurface takes the grid's spacing, not the cell's span.
        float h = 0.f;
        SampleTerrainSurface(heights, wideX, wideY, terrain.cellWidth, terrain.cellDepth,
            x + shiftX, z + shiftZ, h, normal);
        return h;
    };

    // The height range of everything in the grid's footprint.
    float lowest = 1e30f, highest = -1e30f;
    {
        const int pad = static_cast<int>(std::ceil(reach / std::min(terrain.cellWidth, terrain.cellDepth)));
        for (int row = ring - pad; row <= ring + cellsY + pad; ++row)
            for (int col = ring - pad; col <= ring + cellsX + pad; ++col)
            {
                const float h = heights[size_t(std::clamp(row, 0, wideY)) * (wideX + 1) + std::clamp(col, 0, wideX)];
                lowest = std::min(lowest, h);
                highest = std::max(highest, h);
            }
    }
    // Edits that reach the grid's footprint.
    std::vector<TerrainVolumeEdit> edits;
    for (const auto& edit : terrain.edits)
    {
        if (!edit.ChangesDensity()) continue;
        const glm::vec3 low = edit.Minimum(), high = edit.Maximum();
        if (high.x < -reach || low.x > width + reach || high.z < -reach || low.z > depth + reach) continue;
        edits.push_back(edit);
        lowest = std::min(lowest, low.y + band);
        highest = std::max(highest, high.y - band);
    }

    auto volume = std::make_shared<TerrainVolume>();
    volume->spacing = spacing;
    const int cellsAcross = static_cast<int>(std::lround(width / spacing));
    const int cellsDeep = static_cast<int>(std::lround(depth / spacing));
    volume->sizeX = cellsAcross + 1 + 2 * Margin;
    volume->sizeZ = cellsDeep + 1 + 2 * Margin;
    // The bottom on a multiple of a storage chunk (32 samples, a multiple of
    // every level's cell and of VolumeTerrain's chunks), so every cell
    // samples one world lattice and cuts it into chunks in the same places:
    // with the bottom at each cell's own lowest point less the band,
    // neighbours' samples sat at different heights and their coarse vertices
    // missed each other along the shared edge.
    const float step = 32.f * spacing;
    const float bottom = std::floor((lowest - band) / step) * step;
    // The top on that lattice too: VolumeTerrain's chunks are 32 cells tall
    // and a coarse level's cells span up to 32 samples, so a top part-way
    // through one left its last coarse cell reading past the volume. Where
    // the ground crossed that cell it had no vertex: holes in the coarsest
    // levels (meadow cell 4,-9 from 500 m, 1,507 of 16,384 columns).
    const int cellsTall = std::max(1, static_cast<int>(std::ceil((highest + band - bottom) / step))) * 32;
    volume->sizeY = cellsTall + 1;
    volume->origin = {-Margin * spacing, bottom, -Margin * spacing};
    volume->interiorFirst = {Margin, 0, Margin};
    volume->interiorCells = {cellsAcross, volume->sizeY - 1, cellsDeep};
    // Densities are 16-bit: 256 units a metre holds +-128 m, enough for the
    // loaded cells' 8 m band. Coarse volumes (distant nodes, band twice
    // their spacing, up to 512 m) clamped there and their surfaces broke into
    // terraces and spikes: fewer units a metre for a wider band.
    volume->unitsPerMetre = std::min(256.f, 32000.f / std::max(band, 1.f));
    const int c = volume->chunkSamples = 32;
    volume->chunksX = (volume->sizeX + c - 1) / c;
    volume->chunksY = (volume->sizeY + c - 1) / c;
    volume->chunksZ = (volume->sizeZ + c - 1) / c;
    volume->chunks.resize(size_t(volume->chunksX) * volume->chunksY * volume->chunksZ);
    const float limit = band;
    const auto quantize = [&](float metres)
    { return static_cast<int16_t>(std::lround(std::clamp(metres, -limit, limit) * volume->unitsPerMetre)); };
    std::vector<const TerrainVolumeEdit*> chunkEdits;
    for (int cy = 0; cy < volume->chunksY; ++cy)
        for (int cz = 0; cz < volume->chunksZ; ++cz)
            for (int cx = 0; cx < volume->chunksX; ++cx)
            {
                auto& chunk = volume->chunks[(size_t(cy) * volume->chunksZ + cz) * volume->chunksX + cx];
                const glm::vec3 low = volume->origin + glm::vec3(cx, cy, cz) * float(c) * spacing;
                const glm::vec3 high = low + glm::vec3(float(c - 1) * spacing);
                // The ground's height range over the chunk's footprint.
                float groundLow = 1e30f, groundHigh = -1e30f;
                const int col0 = std::clamp(int(std::floor((low.x + shiftX) / terrain.cellWidth)) - 1, 0, wideX);
                const int col1 = std::clamp(int(std::ceil((high.x + shiftX) / terrain.cellWidth)) + 1, 0, wideX);
                const int row0 = std::clamp(int(std::floor((low.z + shiftZ) / terrain.cellDepth)) - 1, 0, wideY);
                const int row1 = std::clamp(int(std::ceil((high.z + shiftZ) / terrain.cellDepth)) + 1, 0, wideY);
                for (int row = row0; row <= row1; ++row)
                    for (int col = col0; col <= col1; ++col)
                    {
                        const float h = heights[size_t(row) * (wideX + 1) + col];
                        groundLow = std::min(groundLow, h);
                        groundHigh = std::max(groundHigh, h);
                    }
                chunkEdits.clear();
                for (const auto& edit : edits)
                {
                    const glm::vec3 a = edit.Minimum(), b = edit.Maximum();
                    if (glm::all(glm::lessThanEqual(a, high)) && glm::all(glm::greaterThanEqual(b, low)))
                        chunkEdits.push_back(&edit);
                }
                const bool plain = chunkEdits.empty();
                if (plain && low.y > groundHigh + band) { chunk.uniform = quantize(-limit); continue; }
                if (plain && high.y < groundLow - band) { chunk.uniform = quantize(limit); continue; }
                chunk.samples.resize(size_t(c) * c * c);
                bool uniform = true;
                for (int y = 0; y < c; ++y)
                    for (int z = 0; z < c; ++z)
                        for (int x = 0; x < c; ++x)
                        {
                            const glm::vec3 p = low + glm::vec3(x, y, z) * spacing;
                            glm::vec3 normal(0.f, 1.f, 0.f);
                            const float h = heightAt(p.x, p.z, &normal);
                            float d = (h - p.y) * std::max(normal.y, .05f);
                            for (const auto* edit : chunkEdits)
                            {
                                const float shape = edit->Distance(p);
                                d = edit->subtract ? SmoothMin(d, shape, edit->blend)
                                                   : SmoothMax(d, -shape, edit->blend);
                            }
                            const int16_t value = quantize(d);
                            chunk.samples[(size_t(y) * c + z) * c + x] = value;
                            uniform = uniform && value == chunk.samples[0];
                        }
                if (uniform) { chunk.uniform = chunk.samples[0]; chunk.samples.clear(); }
            }
    return volume;
}
}
