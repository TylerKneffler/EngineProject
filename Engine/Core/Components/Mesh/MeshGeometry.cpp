#include <cassert>
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Rendering/Instancing/SharedMeshBuffers.h"
#include "Core/Threading/JobScheduler.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Model/MeshPackAsset.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Inspection/IInspectorUi.h"
#include <fstream>
#include <algorithm>
#include <sstream>
#include <array>
#include <filesystem>
#include <stdexcept>
#include <cstring>
#include <cstdio>
#include <cmath>
#include <chrono>
#include <limits>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <glm/gtc/quaternion.hpp>
#include <mutex>
#include <vector>
#ifdef _WIN32
#define NOMINMAX
#include <Windows.h>
#endif

namespace Engine::Components
{
namespace
{
// Dense cull group indices (1-based; 0 is "none"), reused after release.
std::mutex& CullGroupMutex() { static std::mutex mutex; return mutex; }
std::vector<uint32_t>& FreeCullGroups() { static std::vector<uint32_t> free; return free; }
uint32_t nextCullGroup = 1;
uint32_t AllocateCullGroup()
{
    std::lock_guard lock(CullGroupMutex());
    auto& free = FreeCullGroups();
    if (free.empty()) return nextCullGroup++;
    const uint32_t index = free.back();
    free.pop_back();
    return index;
}
}

Mesh::InstanceCullGroup::InstanceCullGroup(const glm::vec3& minimumIn, const glm::vec3& maximumIn)
    : minimum(minimumIn), maximum(maximumIn), index(AllocateCullGroup())
{
}

Mesh::InstanceCullGroup::~InstanceCullGroup()
{
    std::lock_guard lock(CullGroupMutex());
    FreeCullGroups().push_back(index);
}

namespace
{
thread_local int g_deferFileGeometry = 0;
}

Mesh::DeferFileGeometry::DeferFileGeometry() { ++g_deferFileGeometry; }
Mesh::DeferFileGeometry::~DeferFileGeometry() { --g_deferFileGeometry; }

bool Mesh::FileGeometryDeferredOnThread() { return g_deferFileGeometry > 0; }

bool Mesh::SetDeformedVertices(const std::vector<Vertex>& vertices)
{
    m_cpuGeometryRevision = NextCpuGeometryRevision();
    const size_t byteSize = vertices.size() * sizeof(Vertex);
    if (byteSize == 0 ||
        (vertices.size() == m_vertices.size() &&
         std::memcmp(vertices.data(), m_vertices.data(), byteSize) == 0))
        return false;
    MakeGeometryWritable();
    ClearRuntimeLods();
    ClearSurfaceOffsets();

    // The new stream may hold more vertices than the old one: recreate the
    // upload buffer when its size changes instead of rejecting the update.
    m_terrainVertices.clear();
    m_indices.clear();
    ReplaceIndexBuffer({});
    const bool canReuseBuffer = m_vertexBuffer &&
        m_vertexBuffer->GetAccessMode() == IGraphicsBuffer::AccessMode::Upload &&
        byteSize <= m_vertexBuffer->GetSize() &&
        !UsesDeferredGraphicsRetirement();
    if (!canReuseBuffer)
    {
        if (m_vertexBuffer || m_bufferFactory)
        {
            if (!m_bufferFactory)
                return false;
            auto replacement = m_bufferFactory->CreateBuffer(
                IGraphicsBuffer::Usage::VertexBuffer,
                IGraphicsBuffer::AccessMode::Upload, byteSize, vertices.data());
            if (!replacement)
                return false;
            ReplaceVertexBuffer(std::move(replacement));
        }
        m_vertices = vertices;
        UpdateBounds();
        m_ready = true;
        // Rigid bodies cache mesh-collider topology by component revision.
        // The vertex count may have changed, so physics must rebuild its
        // collision/raycast representation before the next simulation step.
        MarkConfigurationDirty();
        return true;
    }

    m_vertices = vertices;
    UpdateBounds();
    if (m_vertexBuffer)
    {
        if (void* mapped = m_vertexBuffer->Map())
        {
            std::memcpy(mapped, m_vertices.data(), byteSize);
            m_vertexBuffer->Unmap();
        }
    }
    MarkConfigurationDirty();
    return true;
}

bool Mesh::SetDeformedVertices(std::vector<Vertex>&& vertices)
{
    m_cpuGeometryRevision = NextCpuGeometryRevision();
    const size_t byteSize = vertices.size() * sizeof(Vertex);
    if (byteSize == 0 ||
        (vertices.size() == m_vertices.size() &&
         std::memcmp(vertices.data(), m_vertices.data(), byteSize) == 0))
        return false;
    MakeGeometryWritable();
    ClearRuntimeLods();
    ClearSurfaceOffsets();

    m_terrainVertices.clear();
    m_indices.clear();
    ReplaceIndexBuffer({});
    const bool canReuseBuffer = m_vertexBuffer &&
        m_vertexBuffer->GetAccessMode() == IGraphicsBuffer::AccessMode::Upload &&
        byteSize <= m_vertexBuffer->GetSize() &&
        !UsesDeferredGraphicsRetirement();
    if (!canReuseBuffer && (m_vertexBuffer || m_bufferFactory))
    {
        if (!m_bufferFactory)
            return false;
        auto replacement = m_bufferFactory->CreateBuffer(
            IGraphicsBuffer::Usage::VertexBuffer,
            IGraphicsBuffer::AccessMode::Upload, byteSize, vertices.data());
        if (!replacement)
            return false;
        ReplaceVertexBuffer(std::move(replacement));
    }

    m_vertices = std::move(vertices);
    UpdateBounds();
    m_ready = true;
    if (m_vertexBuffer && canReuseBuffer)
    {
        if (void* mapped = m_vertexBuffer->Map())
        {
            std::memcpy(mapped, m_vertices.data(), byteSize);
            m_vertexBuffer->Unmap();
        }
    }
    MarkConfigurationDirty();
    return true;
}

bool Mesh::SetAuthoredVertices(std::vector<Vertex> vertices)
{
    if (!ValidateAuthoredGeometry(vertices, {}))
        return false;
    ClearRuntimeLods();
    ClearInstancing();
    ClearSurfaceOffsets();
    m_terrainVertices.clear();
    m_indices.clear();
    ReplaceIndexBuffer({});
    m_vertices = std::move(vertices);
    ++m_authoredGeometryRevision;
    MarkConfigurationDirty();
    UpdateBounds();
    if (m_bufferFactory)
        CreateBuffer(m_bufferFactory);
    return true;
}

bool Mesh::SetPreparedTriangleGeometry(std::vector<Vertex> vertices,
    const glm::vec3& minimum, const glm::vec3& maximum)
{
    if (vertices.empty() || vertices.size() % 3 != 0 || HasMorphTargets() ||
        !glm::all(glm::lessThanEqual(minimum, maximum))) return false;
    ClearRuntimeLods();
    ClearInstancing();
    ClearSurfaceOffsets();
    m_vertices = std::move(vertices);
    m_terrainVertices.clear();
    m_indices.clear();
    ReplaceIndexBuffer({});
    ReplaceVertexBuffer({});
    m_boundsMin = minimum;
    m_boundsMax = maximum;
    m_hasBounds = true;
    m_ready = false;
    ++m_authoredGeometryRevision;
    MarkConfigurationDirty();
    if (m_bufferFactory) CreateBuffer(m_bufferFactory);
    return true;
}

void Mesh::SetInstancedGeometry(std::shared_ptr<Mesh> source,
    std::shared_ptr<InstanceData> instances, std::vector<InstanceRange> ranges,
    const glm::vec3& minimum, const glm::vec3& maximum)
{
    static_assert(sizeof(InstanceTransform) == 48, "Instance transform layout must match Object.hlsl");
    if (!source || source.get() == this || source->IsInstanced() ||
        source->HasMorphTargets() || source->HasSurfaceOffsets() ||
        source->UsesTerrainVertexFormat() || !instances)
        throw std::invalid_argument("Instances require a static triangle-list source mesh");
    const uint32_t elementCount = source->GetIndexCount()
        ? source->GetIndexCount() : source->GetVertexCount();
    for (const auto& range : ranges)
        if (range.firstVertex % 3 || range.vertexCount % 3 ||
            uint64_t(range.firstVertex) + range.vertexCount > elementCount ||
            uint64_t(range.firstInstance) + range.instanceCount > instances->transforms.size())
            throw std::invalid_argument("Instance range exceeds shared geometry or placements");
    ClearRuntimeLods();
    m_vertices.clear(); m_indices.clear(); m_terrainVertices.clear();
    ReplaceVertexBuffer({}); ReplaceIndexBuffer({});
    m_instanceSource = std::move(source);
    m_instances = std::move(instances);
    m_instanceRanges = std::move(ranges);
    m_instanceBlocks.reset(); m_usesInstanceBlocks = false;
    m_boundsMin = minimum; m_boundsMax = maximum; m_hasBounds = true;
    m_ready = m_instanceSource->IsReady();
    // Instance records are resident in the renderer's persistent pool on first
    // submission. Legacy per-range buffers are optional shader fallbacks.
    ++m_authoredGeometryRevision;
    MarkConfigurationDirty();
}

void Mesh::SetInstanceBlocks(std::shared_ptr<Mesh> source, std::vector<InstanceBlock> blocks,
    std::vector<InstanceRange> ranges, int maximumLod)
{
    // The stub holds no placements; every range covers none of them, and the
    // renderer takes each block's placements instead.
    auto stub = std::make_shared<InstanceData>();
    stub->maximumLod = maximumLod;
    for (auto& range : ranges) { range.firstInstance = 0; range.instanceCount = 0; }
    SetInstancedGeometry(std::move(source), std::move(stub), std::move(ranges),
        glm::vec3(0.f), glm::vec3(0.f));
    m_usesInstanceBlocks = true;
    SetInstanceBlocks(std::move(blocks));
}

namespace
{
// Two-level culling runs (Mesh::InstanceData::cullRuns): at most this wide (metres,
// placement origins) and this many placements, and on average at least
// kCullRunMinimumAverage placements, else the block keeps no runs.
constexpr float kCullRunSize = 128.f;
constexpr uint32_t kCullRunPlacements = 512;
constexpr size_t kCullRunMinimumAverage = 4;
// Placements are sorted along a Z-order curve of cells this size first.
constexpr float kCullRunSortCell = 16.f;

uint64_t SpreadBits(uint32_t value)
{
    uint64_t x = value;
    x = (x | (x << 16)) & 0x0000FFFF0000FFFFull;
    x = (x | (x << 8)) & 0x00FF00FF00FF00FFull;
    x = (x | (x << 4)) & 0x0F0F0F0F0F0F0F0Full;
    x = (x | (x << 2)) & 0x3333333333333333ull;
    x = (x | (x << 1)) & 0x5555555555555555ull;
    return x;
}
}

const std::vector<Mesh::InstanceBlock>& Mesh::EmptyInstanceBlocks()
{
    static const std::vector<InstanceBlock> empty;
    return empty;
}

void Mesh::SetInstanceBlocks(std::vector<InstanceBlock> blocks)
{
    if (!m_usesInstanceBlocks || !m_instances)
        throw std::logic_error("Instance blocks need SetInstanceBlocks with a source first");
    // Built here, then published whole (copy-on-write, todo.md A4): the list
    // a frame in flight took is never edited.
    // Per-block cull statistics, once per placement set (shared between the
    // part objects of a prefab, so later parts find them computed).
    for (auto& block : blocks)
    {
        if (!block.data || block.data->hasCullStats) continue;
        auto& data = *block.data;
        // Sorting below rewrites the placements: a placement set the renderer
        // has registered (PersistentInstancePool) must not change under it.
        assert(!data.poolHandle && "instance block placements edited after the renderer registered them");
        float coverageMinimum = 4.f, coverageMaximum = .25f, norm = 0.f;
        for (const auto& transform : data.transforms)
        {
            const float coverage = std::clamp(glm::length(glm::vec3(transform.rows[0])), .25f, 4.f);
            coverageMinimum = std::min(coverageMinimum, coverage);
            coverageMaximum = std::max(coverageMaximum, coverage);
            float squares = 0.f;
            for (int row = 0; row < 3; ++row) squares += glm::dot(glm::vec3(transform.rows[row]), glm::vec3(transform.rows[row]));
            norm = std::max(norm, std::sqrt(squares));
        }
        if (data.transforms.empty()) coverageMinimum = coverageMaximum = 1.f;
        data.coverageMinimum = coverageMinimum;
        data.coverageMaximum = coverageMaximum;
        data.maximumMatrixNorm = norm;
        data.hasCullStats = true;
        // Runs for two-level culling (Mesh::InstanceData::cullRuns): only for
        // blocks that span several runs. The block's placements (and their
        // ids) are first sorted along a Z-order curve, once, before any
        // renderer has seen the block: painted and merged placements come in
        // no spatial order. Runs that stay tiny cost more to test than they
        // save, so such a block keeps none.
        data.cullRuns.clear();
        const glm::vec3 blockSize = block.maximum - block.minimum;
        if (std::max(blockSize.x, blockSize.z) > 2.f * kCullRunSize && data.transforms.size() >= 2 * kCullRunMinimumAverage)
        {
            const size_t count = data.transforms.size();
            std::vector<std::pair<uint64_t, uint32_t>> order(count);
            for (uint32_t index = 0; index < count; ++index)
            {
                const auto& rows = data.transforms[index].rows;
                const auto cell = [&](float value, float low) {
                    return uint32_t(std::clamp((value - low) / kCullRunSortCell, 0.f, 4194303.f));
                };
                order[index] = {SpreadBits(cell(rows[0].w, block.minimum.x)) |
                    (SpreadBits(cell(rows[2].w, block.minimum.z)) << 1), index};
            }
            if (!std::is_sorted(order.begin(), order.end()))
            {
                std::stable_sort(order.begin(), order.end(),
                    [](const auto& a, const auto& b) { return a.first < b.first; });
                std::vector<InstanceTransform> transforms(count);
                for (size_t index = 0; index < count; ++index) transforms[index] = data.transforms[order[index].second];
                data.transforms.swap(transforms);
                if (data.placementIds.size() == count)
                {
                    std::vector<uint64_t> ids(count);
                    for (size_t index = 0; index < count; ++index) ids[index] = data.placementIds[order[index].second];
                    data.placementIds.swap(ids);
                    if (data.placementLayers.size() == count)
                    {
                        for (size_t index = 0; index < count; ++index) ids[index] = data.placementLayers[order[index].second];
                        data.placementLayers.swap(ids);
                    }
                }
            }
            Mesh::InstanceData::CullRun run;
            for (uint32_t index = 0; index < data.transforms.size(); ++index)
            {
                const auto& rows = data.transforms[index].rows;
                const glm::vec3 origin(rows[0].w, rows[1].w, rows[2].w);
                if (run.count)
                {
                    const glm::vec3 low = glm::min(run.minimum, origin), high = glm::max(run.maximum, origin);
                    if (std::max(high.x - low.x, high.z - low.z) <= kCullRunSize && run.count < kCullRunPlacements)
                    {
                        run.minimum = low;
                        run.maximum = high;
                        ++run.count;
                        continue;
                    }
                    data.cullRuns.push_back(run);
                }
                run = {index, 1, origin, origin};
            }
            if (run.count) data.cullRuns.push_back(run);
            if (data.cullRuns.size() * kCullRunMinimumAverage > data.transforms.size()) data.cullRuns.clear();
        }
        data.cullRunsRevision = data.revision;
    }
    // Bounds: every block's, for whole-object culling (which then rarely
    // rejects; blocks are culled one by one when tiles are built).
    m_hasBounds = !blocks.empty();
    if (m_hasBounds)
    {
        m_boundsMin = blocks.front().minimum;
        m_boundsMax = blocks.front().maximum;
        for (const auto& block : blocks)
        {
            m_boundsMin = glm::min(m_boundsMin, block.minimum);
            m_boundsMax = glm::max(m_boundsMax, block.maximum);
        }
    }
    else m_hasBounds = true, m_boundsMin = m_boundsMax = glm::vec3(0.f);
    m_instanceBlocks = std::make_shared<const std::vector<InstanceBlock>>(std::move(blocks));
    // Prepared render items compare the instance data's pointer and revision:
    // a new stub with the next revision, not MarkDirty on the one a frame in
    // flight may hold. Safe to replace: the stub holds no placements and is
    // never registered with the placement pool (blocks register their own
    // data); the caches keyed by its pointer or lodIdentity (static items,
    // texture footprints, placement LOD scale ranges, detail-cost snapshots)
    // also key the revision, so they rebuild as on MarkDirty, and prune
    // unused entries.
    const InstanceData& previous = *m_instances;
    auto stub = std::make_shared<InstanceData>();
    stub->revision = previous.revision + 1;
    stub->slicesRevision = previous.slicesRevision;
    stub->stableId = previous.stableId;
    stub->traceSource = previous.traceSource;
    stub->hasLodBounds = previous.hasLodBounds;
    stub->lodMinimum = previous.lodMinimum;
    stub->lodMaximum = previous.lodMaximum;
    stub->hasCullStats = previous.hasCullStats;
    stub->coverageMinimum = previous.coverageMinimum;
    stub->coverageMaximum = previous.coverageMaximum;
    stub->maximumMatrixNorm = previous.maximumMatrixNorm;
    stub->maximumLod = previous.maximumLod;
    stub->placementIds = previous.placementIds;
    stub->transforms = previous.transforms;
    assert(previous.slices.empty() && !previous.poolHandle && "an instance block stub holds no placements");
    m_instances = std::move(stub);
}

bool Mesh::GetInstanceGeometryBounds(glm::vec3& minimum, glm::vec3& maximum,
    const Mesh* deformationPolicy) const
{
    if (!m_instanceSource || !m_instanceSource->HasBounds()) return false;
    minimum = m_instanceSource->GetBoundsMin();
    maximum = m_instanceSource->GetBoundsMax();
    // Runtime foliage settings live on the batch, while geometry is shared.
    // Wind height must come from the source, not translated placement bounds.
    const auto& policy = deformationPolicy ? *deformationPolicy : *this;
    const float wind = std::clamp(std::max(foliageWindStrength, policy.foliageWindStrength), 0.f, 1.f);
    const float padding = std::max({0.f, deformationBoundsPadding, policy.deformationBoundsPadding,
        1.5f * std::max(0.f, maximum.y) * wind});
    minimum -= glm::vec3(padding);
    maximum += glm::vec3(padding);
    return true;
}

bool Mesh::ExchangeStaticGeometry(Mesh& other)
{
    if (HasMorphTargets() || other.HasMorphTargets() ||
        HasSurfaceOffsets() || other.HasSurfaceOffsets()) return false;
    using std::swap;
    swap(m_instanceSource, other.m_instanceSource);
    swap(m_instances, other.m_instances);
    swap(m_instanceRanges, other.m_instanceRanges);
    swap(m_vertices, other.m_vertices);
    swap(m_terrainVertices, other.m_terrainVertices);
    swap(m_indices, other.m_indices);
    swap(m_vertexBuffer, other.m_vertexBuffer);
    swap(m_surfaceVertexBuffer, other.m_surfaceVertexBuffer);
    swap(m_sharedVertexBuffer, other.m_sharedVertexBuffer);
    swap(m_sharedIndexBuffer, other.m_sharedIndexBuffer);
    swap(m_indexBuffer, other.m_indexBuffer);
    swap(m_bufferFactory, other.m_bufferFactory);
    swap(m_ready, other.m_ready);
    swap(m_hasBounds, other.m_hasBounds);
    swap(m_boundsMin, other.m_boundsMin);
    swap(m_boundsMax, other.m_boundsMax);
    ++m_authoredGeometryRevision;
    ++other.m_authoredGeometryRevision;
    MarkConfigurationDirty();
    other.MarkConfigurationDirty();
    return true;
}

bool Mesh::UpdateAuthoredVertices(std::vector<Vertex> vertices)
{
    if (vertices.size() != m_vertices.size() || !m_terrainVertices.empty() ||
        !ValidateAuthoredGeometry(vertices, m_indices)) return false;
    MakeGeometryWritable();
    const size_t byteSize = vertices.size() * sizeof(Vertex);
    if (m_vertexBuffer)
    {
        if (byteSize > m_vertexBuffer->GetSize()) return false;
        if (m_vertexBuffer->GetAccessMode() != IGraphicsBuffer::AccessMode::Upload ||
            UsesDeferredGraphicsRetirement())
        {
            if (!m_bufferFactory) return false;
            auto replacement = m_bufferFactory->CreateBuffer(
                IGraphicsBuffer::Usage::VertexBuffer,
                IGraphicsBuffer::AccessMode::Upload, byteSize, vertices.data());
            if (!replacement) return false;
            ReplaceVertexBuffer(std::move(replacement));
        }
        else
        {
            void* mapped = m_vertexBuffer->Map();
            if (!mapped) return false;
            std::memcpy(mapped, vertices.data(), byteSize);
            m_vertexBuffer->Unmap();
        }
    }
    ClearRuntimeLods();
    ClearSurfaceOffsets();
    m_vertices = std::move(vertices);
    ++m_authoredGeometryRevision;
    MarkConfigurationDirty();
    UpdateBounds();
    if (!m_vertexBuffer && m_bufferFactory) CreateBuffer(m_bufferFactory);
    return true;
}

bool Mesh::UpdateIndexedVertexRange(size_t first,
    const std::vector<Vertex>& vertices)
{
    if (vertices.empty() || m_indices.empty() || !m_terrainVertices.empty() ||
        first > m_vertices.size() ||
        vertices.size() > m_vertices.size() - first) return false;
    MakeGeometryWritable();
    if (m_vertexBuffer &&
        m_vertexBuffer->GetAccessMode() == IGraphicsBuffer::AccessMode::Upload &&
        !UsesDeferredGraphicsRetirement())
    {
        void* mapped = m_vertexBuffer->Map();
        if (!mapped) return false;
        const size_t offset = first * sizeof(Vertex);
        const size_t bytes = vertices.size() * sizeof(Vertex);
        std::memcpy(static_cast<char*>(mapped) + offset, vertices.data(), bytes);
        m_vertexBuffer->Unmap();
        m_vertexBuffer->FlushMappedWrites(offset, bytes);
    }
    std::copy(vertices.begin(), vertices.end(), m_vertices.begin() + first);
    if (m_vertexBuffer &&
        (m_vertexBuffer->GetAccessMode() != IGraphicsBuffer::AccessMode::Upload ||
            UsesDeferredGraphicsRetirement()))
    {
        if (!m_bufferFactory) return false;
        auto replacement = m_bufferFactory->CreateBuffer(
            IGraphicsBuffer::Usage::VertexBuffer,
            IGraphicsBuffer::AccessMode::Upload,
            m_vertices.size() * sizeof(Vertex), m_vertices.data());
        if (!replacement) return false;
        ReplaceVertexBuffer(std::move(replacement));
    }
    ClearRuntimeLods();
    ClearSurfaceOffsets();
    ++m_authoredGeometryRevision;
    MarkConfigurationDirty();
    UpdateBounds();
    return true;
}

void Mesh::SetAuthoredFilePath(std::string path)
{
    if (m_filePath == path) return;
    m_filePath = std::move(path);
    MarkConfigurationDirty();
}

std::vector<Mesh::Vertex> Mesh::TakeVertices()
{
    ClearRuntimeLods();
    ClearSurfaceOffsets();
    m_ready = false;
    m_hasBounds = false;
    MarkConfigurationDirty();
    return std::move(m_vertices);
}

} // namespace Engine::Components

