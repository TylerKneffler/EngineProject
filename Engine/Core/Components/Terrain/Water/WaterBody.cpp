#include "Core/Components/Terrain/Water/WaterBody.h"

#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Terrain/Data/TerrainHeightArchive.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Terrain/Volume/TerrainField.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/Json.h"
#include "Core/Serialization/SceneSerializer.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>

namespace Engine::Components
{
namespace
{
struct WaterBodyRegistration
{
    WaterBodyRegistration() { Engine::Serialization::RegisterComponentType<WaterBody>("WaterBody"); }
} registration;

void Mix(uint64_t& hash, const void* data, size_t size)
{
    for (size_t i = 0; i < size; ++i)
        hash = (hash ^ static_cast<const uint8_t*>(data)[i]) * 1099511628211ull;
}

void AddQuad(std::vector<glm::vec2>& out, glm::vec2 low, glm::vec2 high)
{
    out.insert(out.end(), {low, {high.x, low.y}, high, low, high, {low.x, high.y}});
}

// The part of triangle (p, h) where h < threshold, as a fan.
void ClipTriangle(const glm::vec2 p[3], const float h[3], float threshold, std::vector<glm::vec2>& out)
{
    glm::vec2 kept[4];
    int count = 0;
    for (int i = 0; i < 3; ++i)
    {
        const int j = (i + 1) % 3;
        const bool inI = h[i] < threshold, inJ = h[j] < threshold;
        if (inI) kept[count++] = p[i];
        if (inI != inJ && count < 4)
        {
            const float t = (threshold - h[i]) / (h[j] - h[i]);
            kept[count++] = glm::mix(p[i], p[j], t);
        }
    }
    for (int i = 1; i + 1 < count; ++i) out.insert(out.end(), {kept[0], kept[i], kept[i + 1]});
}
}

WaterBody::WaterBody()
{
    SetTypeName(COMPONENT_TYPE_NAME(WaterBody));
    singlecomponent = true;
    RegisterField("terrainObjectName", terrainObjectName, "Water");
    RegisterField("shoreOverlap", shoreOverlap, "Water");
    RegisterField("sampleStride", sampleStride, "Water");
    RegisterField("chunkCells", chunkCells, "Water");
    RegisterField("outerReach", outerReach, "Water");
    RegisterField("cellExtent", cellExtent, "Water");
    RegisterFieldTooltip("terrainObjectName", "Object with the Terrain Manager whose shores cut the water. Empty: the "
        "scene's first.");
    RegisterFieldTooltip("shoreOverlap", "Metres above the water level where the water is cut: its edge runs a little "
        "under the bank. Water lies only where the ground is under this and joined to the open water past the map's "
        "edge: underground spaces and inland hollows below the waterline (a tunnel's open cut) stay dry.");
    RegisterFieldTooltip("sampleStride", "Terrain height samples per step of the water's grid (1: every sample).");
    RegisterFieldTooltip("chunkCells", "Terrain cells per side of each water piece.");
    RegisterFieldTooltip("outerReach", "Metres of open water past the terrain's edge (0: none).");
    RegisterFieldTooltip("cellExtent", "Half extent in terrain cells when the terrain has no height archive.");
}

TerrainManager* WaterBody::ResolveManager() const
{
    if (!Owner) return nullptr;
    if (!terrainObjectName.empty())
    {
        auto* object = Owner->FindObjectInSceneByName(terrainObjectName);
        return object ? object->GetComponent<TerrainManager>() : nullptr;
    }
    if (auto* scene = Owner->GetScene())
        for (const auto& object : scene->GetObjects())
            if (object)
                if (auto* manager = object->GetComponentInChildren<TerrainManager>(true)) return manager;
    return nullptr;
}

void WaterBody::Clear()
{
    if (Owner && Owner->GetScene())
        for (const uint64_t id : m_chunks) Owner->GetScene()->QueueRemoveObject(id);
    m_chunks.clear();
    m_triangles = 0;
}

void WaterBody::OnDestroy()
{
    if (m_pending.valid()) m_pending.wait();
    Clear();
}

void WaterBody::CellWater(const std::vector<float>& heights, int countX, int countZ, glm::vec2 spacing,
    glm::vec2 origin, float threshold, int stride, std::vector<glm::vec2>& out)
{
    if (countX < 1 || countZ < 1 || heights.size() < size_t(countX + 1) * size_t(countZ + 1)) return;
    stride = std::max(stride, 1);
    std::vector<int> xs, zs;
    for (int i = 0; i < countX; i += stride) xs.push_back(i);
    xs.push_back(countX);
    for (int i = 0; i < countZ; i += stride) zs.push_back(i);
    zs.push_back(countZ);
    const auto height = [&](int x, int z) { return heights[size_t(z) * size_t(countX + 1) + size_t(x)]; };
    const auto at = [&](int x, int z) { return origin + glm::vec2(float(x) * spacing.x, float(z) * spacing.y); };
    // A cell wholly under the water: one quad.
    if (std::all_of(heights.begin(), heights.begin() + std::ptrdiff_t(size_t(countX + 1) * size_t(countZ + 1)),
            [threshold](float h) { return h < threshold; }))
    {
        AddQuad(out, at(0, 0), at(countX, countZ));
        return;
    }
    for (size_t j = 0; j + 1 < zs.size(); ++j)
    {
        int runStart = -1;
        const auto flush = [&](size_t end)
        {
            if (runStart < 0) return;
            AddQuad(out, at(xs[size_t(runStart)], zs[j]), at(xs[end], zs[j + 1]));
            runStart = -1;
        };
        for (size_t i = 0; i + 1 < xs.size(); ++i)
        {
            const int x0 = xs[i], x1 = xs[i + 1], z0 = zs[j], z1 = zs[j + 1];
            const float h[4] = {height(x0, z0), height(x1, z0), height(x1, z1), height(x0, z1)};
            const bool all = h[0] < threshold && h[1] < threshold && h[2] < threshold && h[3] < threshold;
            if (all)
            {
                if (runStart < 0) runStart = int(i);
                continue;
            }
            flush(i);
            const bool none = h[0] >= threshold && h[1] >= threshold && h[2] >= threshold && h[3] >= threshold;
            if (none) continue;
            const glm::vec2 p[4] = {at(x0, z0), at(x1, z0), at(x1, z1), at(x0, z1)};
            const glm::vec2 a[3] = {p[0], p[1], p[2]}, b[3] = {p[0], p[2], p[3]};
            const float ha[3] = {h[0], h[1], h[2]}, hb[3] = {h[0], h[2], h[3]};
            ClipTriangle(a, ha, threshold, out);
            ClipTriangle(b, hb, threshold, out);
        }
        flush(xs.size() - 1);
    }
}

void WaterBody::PrepareGeometry(IGraphicsProvider* provider)
{
    if (!Owner || !Owner->GetScene() || !provider) return;
    auto* scene = Owner->GetScene();
    if (scene->IsIncrementalRestoreActive()) return;
    auto* manager = ResolveManager();
    if (!manager) { m_firstBuild = false; return; }
    const glm::dmat4 managerWorld = manager->Owner ? manager->Owner->transform.GetWorldMatrixD() : glm::dmat4(1.0);
    const glm::dmat4 toManager = glm::inverse(managerWorld);
    const float level = float((toManager * glm::dvec4(Owner->transform.GetWorldPositionD(), 1.0)).y);

    // Built on a worker: take it when ready.
    if (m_pending.valid())
    {
        if (m_pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        Built built = m_pending.get();
        Clear();
        m_signature = m_pendingSignature;
        const auto* source = Owner->GetComponent<Material>();
        const auto materialSettings = source ? source->Serialize() : Engine::Serialization::JsonValue::MakeObject();
        for (auto& [key, triangles] : built.chunks)
        {
            if (triangles.size() < 3) continue;
            std::vector<Mesh::Vertex> vertices;
            vertices.reserve(triangles.size());
            for (size_t t = 0; t + 2 < triangles.size(); t += 3)
            {
                glm::vec2 corner[3] = {triangles[t], triangles[t + 1], triangles[t + 2]};
                // Facing up.
                const glm::vec2 u = corner[1] - corner[0], v = corner[2] - corner[0];
                if (u.y * v.x - u.x * v.y < 0.f) std::swap(corner[1], corner[2]);
                for (const glm::vec2& p : corner)
                {
                    Mesh::Vertex vertex{};
                    vertex.pos[0] = p.x; vertex.pos[1] = level; vertex.pos[2] = p.y;
                    vertex.normal[1] = 1.f;
                    vertex.tangent[0] = 1.f; vertex.tangent[3] = 1.f;
                    // The old 40 km plane's UVs.
                    vertex.uv[0] = p.x / 40000.f + .5f;
                    vertex.uv[1] = p.y / 40000.f + .5f;
                    for (int k = 0; k < 4; ++k) vertex.color[k] = 1.f;
                    vertices.push_back(vertex);
                }
            }
            m_triangles += vertices.size() / 3;
            auto* object = scene->AddObject(Owner->name + " " + std::to_string(key.x) + "," + std::to_string(key.y));
            object->runtimeOnly = true;
            object->layer = Owner->layer;
            if (manager->Owner) scene->SetParentLocal(object, manager->Owner);
            auto* mesh = object->AddComponent<Mesh>();
            if (!mesh->SetAuthoredVertices(std::move(vertices)))
            {
                scene->QueueRemoveObject(scene->GetObjectId(object));
                continue;
            }
            mesh->CreateBuffer(provider->GetBufferFactory());
            auto* surface = object->AddComponent<Material>();
            surface->Deserialize(materialSettings);
            surface->OnAfterDeserialize(provider);
            m_chunks.push_back(scene->GetObjectId(object));
        }
        m_firstBuild = false;
        std::printf("[Water] %s: %zu pieces, %zu triangles in %.1f s\n", Owner->name.c_str(), m_chunks.size(),
            m_triangles, std::chrono::duration<float>(std::chrono::steady_clock::now() - m_buildStart).count());
        return;
    }

    auto field = manager->GetTerrainField();
    uint64_t signature = 1469598103934665603ull;
    const uint64_t revision = manager->GetTerrainFieldRevision();
    Mix(signature, &revision, sizeof(revision));
    const void* fieldAddress = field.get();
    Mix(signature, &fieldAddress, sizeof(fieldAddress));
    const float fields[] = {level, shoreOverlap, float(sampleStride), float(chunkCells), outerReach, float(cellExtent)};
    Mix(signature, fields, sizeof(fields));
    Mix(signature, &managerWorld, sizeof(managerWorld));
    if (!field || !Owner->IsEnabledInHierarchy()) m_firstBuild = false;
    if (signature == m_signature || !field || !Owner->IsEnabledInHierarchy()) return;

    const int extent = manager->ArchiveHalfExtent() > 0 ? manager->ArchiveHalfExtent() : std::max(cellExtent, 0);
    const TerrainFieldLayout layout = field->Layout();
    const float threshold = level + std::max(shoreOverlap, 0.f);
    const int stride = std::max(sampleStride, 1), chunk = std::max(chunkCells, 1);
    const float reach = std::max(outerReach, 0.f);
    m_pendingSignature = signature;
    m_buildStart = std::chrono::steady_clock::now();
    // The heights straight from the archive in one pass when there is one: the
    // field's seed builds a whole terrain cell each (about 1 ms, 40 s for a
    // 197-cell map). Cells the field holds (loaded, sculpted) use its heights.
    const std::string archive = manager->heightArchive.empty() ? std::string{}
        : Mesh::ResolveFilePath(manager->heightArchive);
    const uint64_t archiveSignature = archive.empty() ? 0ull : manager->ArchiveSignature();
    m_pending = std::async(std::launch::async, [field, layout, extent, threshold, stride, chunk, reach, archive,
        archiveSignature]
    {
        Built built;
        std::map<std::pair<int, int>, std::vector<glm::vec2>> chunks;
        const glm::vec2 spacing(layout.cellWidth, layout.cellDepth);
        const auto floorDiv = [](int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); };
        // The heights at the sample positions, the whole map in one grid (cells
        // share their edge samples), so the water can be kept to what joins the
        // open water past the map's edge: a hollow inland below the waterline
        // (a tunnel's open cut, a basement) stays dry.
        const int step = (layout.cellsX % stride == 0 && layout.cellsY % stride == 0) ? stride : 1;
        const int perX = layout.cellsX / step, perZ = layout.cellsY / step;
        const int cellsAcross = 2 * extent + 1;
        const size_t columns = size_t(cellsAcross) * size_t(perX) + 1, rows = size_t(cellsAcross) * size_t(perZ) + 1;
        std::vector<float> grid(columns * rows, std::numeric_limits<float>::infinity());
        // The lowest height round each sample (the heights a step either side,
        // halfway): what the flood runs on, so a channel narrower than a step
        // still joins.
        std::vector<float> lowest(columns * rows, std::numeric_limits<float>::infinity());
        const auto index = [&](int cellX, int cellZ, int i, int j)
        {
            return (size_t(cellZ + extent) * size_t(perZ) + size_t(j)) * columns +
                size_t(cellX + extent) * size_t(perX) + size_t(i);
        };
        std::vector<float> cached;
        const auto gather = [&](int x, int z, const std::vector<float>* heights)
        {
            if (field->CachedSeedHeights({x, z}, cached)) heights = &cached;
            const size_t need = size_t(layout.cellsX + 1) * size_t(layout.cellsY + 1);
            const bool has = heights && heights->size() >= need;
            const auto at = [&](int i, int j) { return (*heights)[size_t(j) * size_t(layout.cellsX + 1) + size_t(i)]; };
            const int reach = step / 2;
            for (int j = 0; j <= perZ; ++j)
                for (int i = 0; i <= perX; ++i)
                {
                    const size_t k = index(x, z, i, j);
                    if (!has)
                    {
                        grid[k] = lowest[k] = -std::numeric_limits<float>::infinity();   // no ground: open water
                        continue;
                    }
                    grid[k] = at(i * step, j * step);
                    float low = lowest[k];
                    for (int b = std::max(j * step - reach, 0); b <= std::min(j * step + reach, layout.cellsY); ++b)
                        for (int a = std::max(i * step - reach, 0); a <= std::min(i * step + reach, layout.cellsX); ++a)
                            low = std::min(low, at(a, b));
                    lowest[k] = low;
                }
        };
        const bool scanned = !archive.empty() && TerrainHeightArchive::ForEachCell(archive, archiveSignature, extent,
            layout.cellsX, layout.cellsY, [&](int x, int z, const std::vector<float>& heights, const std::vector<uint8_t>&)
            {
                gather(x, z, &heights);
                return true;
            });
        if (!scanned)
        {
            std::vector<float> heights;
            for (int z = -extent; z <= extent; ++z)
                for (int x = -extent; x <= extent; ++x)
                    gather(x, z, field->ReadSeedHeights({x, z}, heights) ? &heights : nullptr);
        }
        // Wet: below the cut and joined (four ways) to the map's edge.
        std::vector<uint8_t> wet(grid.size(), 0);
        std::vector<size_t> open;
        const auto seed = [&](size_t k) { if (!wet[k] && lowest[k] < threshold) { wet[k] = 1; open.push_back(k); } };
        for (size_t c = 0; c < columns; ++c) { seed(c); seed((rows - 1) * columns + c); }
        for (size_t r = 0; r < rows; ++r) { seed(r * columns); seed(r * columns + columns - 1); }
        while (!open.empty())
        {
            const size_t k = open.back();
            open.pop_back();
            const size_t c = k % columns, r = k / columns;
            if (c > 0) seed(k - 1);
            if (c + 1 < columns) seed(k + 1);
            if (r > 0) seed(k - columns);
            if (r + 1 < rows) seed(k + columns);
        }
        // Each cell's water from its samples, dry hollows lifted over the cut.
        const glm::vec2 sampleSpacing = spacing * float(step);
        std::vector<float> local(size_t(perX + 1) * size_t(perZ + 1));
        for (int z = -extent; z <= extent; ++z)
            for (int x = -extent; x <= extent; ++x)
            {
                bool any = false;
                for (int j = 0; j <= perZ; ++j)
                    for (int i = 0; i <= perX; ++i)
                    {
                        const size_t k = index(x, z, i, j);
                        float h = grid[k];
                        if (h < threshold && !wet[k]) h = threshold + .01f;
                        any = any || h < threshold;
                        local[size_t(j) * size_t(perX + 1) + size_t(i)] = std::isfinite(h) ? h : -1.e6f;
                    }
                if (!any) continue;
                const glm::vec2 origin(float(x) * layout.SpanX(), float(z) * layout.SpanZ());
                auto& out = chunks[{floorDiv(x, chunk), floorDiv(z, chunk)}];
                CellWater(local, perX, perZ, sampleSpacing, origin, threshold, 1, out);
            }
        // Open water past the terrain's edge.
        if (reach > 0.f)
        {
            const glm::vec2 low(float(-extent) * layout.SpanX(), float(-extent) * layout.SpanZ());
            const glm::vec2 high(float(extent + 1) * layout.SpanX(), float(extent + 1) * layout.SpanZ());
            auto& out = chunks[{INT_MIN, INT_MIN}];
            AddQuad(out, {low.x - reach, low.y - reach}, {high.x + reach, low.y});
            AddQuad(out, {low.x - reach, high.y}, {high.x + reach, high.y + reach});
            AddQuad(out, {low.x - reach, low.y}, {low.x, high.y});
            AddQuad(out, {high.x, low.y}, {high.x + reach, high.y});
        }
        for (auto& [key, triangles] : chunks)
            if (!triangles.empty()) built.chunks.push_back({glm::ivec2(key.first, key.second), std::move(triangles)});
        return built;
    });
}
}
