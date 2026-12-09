#include "Core/Rendering/SceneRenderer/Frame/OccluderGeometry.h"
#include "Core/Rendering/SceneRenderer.h"
#include "Core/Components/Mesh/Mesh.h"

#include <algorithm>
#include <cstring>

namespace Engine::Rendering
{
namespace
{
// What the camera occlusion build rasterizes for `item` (the choices it made
// from the live mesh before B2b), or false when the item does not occlude.
struct OccluderSource
{
    const void* vertices = nullptr;
    size_t stride = 0, vertexCount = 0;
    const std::vector<uint32_t>* indices = nullptr;
    bool backFacesOnly = false;
};

// Item: SceneRenderer::FrameRenderItem (private; deduced).
template<class Item>
bool SelectOccluderSource(const Item& item, OccluderSource& source)
{
    if (!item.mesh || item.blended || item.warpedVertexBuffer || item.traversalChartPortal)
        return false;
    const auto& mesh = *item.mesh;
    if (mesh.IsInstanced()) return false;
    if (!item.terrainSurface)
    {
        // A building's occlusion box (BuildingAssembly::occluder): its far side.
        if (!mesh.cameraOccluderBackFaces) return false;
        const auto& vertices = mesh.GetVertices();
        source.indices = mesh.occluderIndices.empty() ? &mesh.GetIndices() : &mesh.occluderIndices;
        if (vertices.empty() || source.indices->size() < 3 || !item.hasBounds) return false;
        source.vertices = vertices.data();
        source.stride = sizeof(vertices.front());
        source.vertexCount = vertices.size();
        source.backFacesOnly = true;
        return true;
    }
    if (mesh.GetIndices().size() < 3) return false;
    const auto& terrainVertices = mesh.GetTerrainVertices();
    const auto& vertices = mesh.GetVertices();
    if (!terrainVertices.empty())
    {
        source.vertices = terrainVertices.data();
        source.stride = sizeof(terrainVertices.front());
        source.vertexCount = terrainVertices.size();
    }
    else if (!vertices.empty())
    {
        source.vertices = vertices.data();
        source.stride = sizeof(vertices.front());
        source.vertexCount = vertices.size();
    }
    else return false;
    if (!mesh.occluderIndices.empty() && mesh.occluderVertexCount > 0)
        source.vertexCount = std::min(source.vertexCount, mesh.occluderVertexCount);
    source.indices = mesh.occluderIndices.empty() ? &mesh.GetIndices() : &mesh.occluderIndices;
    return true;
}
}

void SceneRenderer::HoldFrameOccluders()
{
    const uint64_t stamp = ++m_occluderStamp;
    for (auto& item : m_frameRenderItems)
    {
        item.occluder = nullptr;
        OccluderSource source;
        if (!SelectOccluderSource(item, source)) continue;
        const auto& mesh = *item.mesh;
        auto& slot = m_occluderCache[&mesh];
        if (slot.stamp == stamp && slot.geometry)
        {
            item.occluder = slot.geometry.get();
            continue;
        }
        const uint64_t cpuRevision = mesh.GetCpuGeometryRevision();
        const uint64_t authoredRevision = mesh.GetAuthoredGeometryRevision();
        const auto* kept = slot.geometry.get();
        if (!kept || kept->cpuRevision != cpuRevision || kept->authoredRevision != authoredRevision ||
            kept->sourceVertices != source.vertices || kept->sourceVertexCount != source.vertexCount ||
            kept->sourceIndices != source.indices->data() || kept->sourceIndexCount != source.indices->size() ||
            kept->backFacesOnly != source.backFacesOnly)
        {
            auto geometry = std::make_shared<OccluderGeometry>();
            geometry->positions.resize(source.vertexCount);
            const auto* bytes = static_cast<const unsigned char*>(source.vertices);
            // Positions are the first three floats of every vertex format.
            for (size_t vertex = 0; vertex < source.vertexCount; ++vertex)
                std::memcpy(&geometry->positions[vertex], bytes + vertex * source.stride, sizeof(glm::vec3));
            geometry->indices = *source.indices;
            geometry->backFacesOnly = source.backFacesOnly;
            geometry->revision = cpuRevision * 0x9E3779B97F4A7C15ull + authoredRevision;
            if (source.backFacesOnly) geometry->revision ^= 0xB0CCull;
            geometry->cpuRevision = cpuRevision;
            geometry->authoredRevision = authoredRevision;
            geometry->sourceVertices = source.vertices;
            geometry->sourceVertexCount = source.vertexCount;
            geometry->sourceIndices = source.indices->data();
            geometry->sourceIndexCount = source.indices->size();
            slot.geometry = std::move(geometry);
            ++m_occluderBuilds;
        }
        slot.stamp = stamp;
        m_frameOccluders.push_back(slot.geometry);
        item.occluder = slot.geometry.get();
    }
    // Meshes not drawn for a while (streamed out, LOD meshes replaced). Not
    // every frame's absentees: terrain chunks flicker in and out of the item
    // list while their LOD settles and would be copied again each time.
    constexpr uint64_t kUnusedStamps = 240;
    if ((stamp & 63u) == 0)
        for (auto it = m_occluderCache.begin(); it != m_occluderCache.end();)
            it = stamp - it->second.stamp <= kUnusedStamps ? std::next(it) : m_occluderCache.erase(it);
}
}
