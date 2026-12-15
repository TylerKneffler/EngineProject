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
#include <cstdlib>
#include <cstdio>
#include <cmath>
#include <chrono>
#include <limits>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <glm/gtc/quaternion.hpp>
#ifdef _WIN32
#define NOMINMAX
#include <Windows.h>
#endif

namespace Engine::Components
{

bool Mesh::SetIndexedGeometry(std::vector<Vertex> vertices,
    std::vector<uint32_t> indices)
{
    const auto started = std::chrono::steady_clock::now();
    m_lastIndexedGeometryTiming = {};
    if (indices.empty() || !ValidateAuthoredGeometry(vertices, indices))
        return false;
    const auto validated = std::chrono::steady_clock::now();
    ClearRuntimeLods();
    ClearInstancing();
    ClearSurfaceOffsets();
    m_vertices = std::move(vertices);
    m_indices = std::move(indices);
    m_terrainVertices.clear();
    ++m_authoredGeometryRevision;
    MarkConfigurationDirty();
    UpdateBounds();
    const auto bounded = std::chrono::steady_clock::now();
    if (m_bufferFactory) CreateBuffer(m_bufferFactory);
    const auto buffered = std::chrono::steady_clock::now();
    m_lastIndexedGeometryTiming.validationMs =
        std::chrono::duration<double, std::milli>(validated - started).count();
    m_lastIndexedGeometryTiming.boundsMs =
        std::chrono::duration<double, std::milli>(bounded - validated).count();
    m_lastIndexedGeometryTiming.bufferMs =
        std::chrono::duration<double, std::milli>(buffered - bounded).count();
    return true;
}

std::optional<Mesh::IndexedGeometryBounds> Mesh::PrepareIndexedGeometry(
    const std::vector<Vertex>& vertices,
    const std::vector<uint32_t>& indices)
{
    if (indices.empty() || !ValidateAuthoredGeometry(vertices, indices))
        return std::nullopt;
    const float* first = vertices[indices.front()].pos;
    IndexedGeometryBounds bounds{
        {first[0], first[1], first[2]},
        {first[0], first[1], first[2]}};
    for (uint32_t index : indices)
    {
        const auto& vertex = vertices[index];
        const glm::vec3 position(vertex.pos[0], vertex.pos[1], vertex.pos[2]);
        bounds.minimum = glm::min(bounds.minimum, position);
        bounds.maximum = glm::max(bounds.maximum, position);
    }
    return bounds;
}

bool Mesh::SetPreparedIndexedGeometry(std::vector<Vertex> vertices,
    std::vector<uint32_t> indices, IndexedGeometryBounds bounds)
{
    if (vertices.empty() || indices.empty() || !m_morphTargets.empty())
        return false;
    const auto started = std::chrono::steady_clock::now();
    m_lastIndexedGeometryTiming = {};
    ClearRuntimeLods();
    ClearInstancing();
    ClearSurfaceOffsets();
    m_vertices = std::move(vertices);
    m_indices = std::move(indices);
    m_terrainVertices.clear();
    ++m_authoredGeometryRevision;
    MarkConfigurationDirty();
    m_boundsMin = bounds.minimum;
    m_boundsMax = bounds.maximum;
    m_hasBounds = true;
    if (m_bufferFactory) CreateBuffer(m_bufferFactory);
    m_lastIndexedGeometryTiming.bufferMs =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - started).count();
    return true;
}

#pragma region DX12 buffer creation and rendering

bool Mesh::SurfaceFormatEligible(const std::vector<Vertex>& vertices)
{
    static const bool disabled = [] {
        const char* value = std::getenv("ENGINE_FULL_VERTICES");
        return value && value[0] == '1';
    }();
    if (disabled || vertices.empty()) return false;
    // What VSSurfaceMain passes for the fields past SurfaceVertex is zero, so
    // each must be zero or unread. VSMain reads uvChannels[0] and [1] only
    // as .zw (xy come from uv and uv1, which importers repeat there), except
    // uvChannels[0].xy with uvChannels[3].w set (the geomorph), which is not
    // zero then anyway. Skin and SDEF fields: all zero.
    const auto zero = [](const float* values, int count)
    {
        for (int i = 0; i < count; ++i)
            if (values[i] != 0.f) return false;
        return true;
    };
    for (const auto& vertex : vertices)
    {
        if (!zero(vertex.joints0, 4) || !zero(vertex.weights0, 4) ||
            !zero(vertex.joints1, 4) || !zero(vertex.weights1, 4) ||
            !zero(vertex.uvChannels[0] + 2, 2) || !zero(vertex.uvChannels[1] + 2, 2) ||
            !zero(vertex.uvChannels[2], 4) || !zero(vertex.uvChannels[3], 4) ||
            !zero(vertex.uvChannels[4], 4) || !zero(vertex.sdefCenterAndMode, 4) ||
            !zero(vertex.sdefRadius0, 4) || !zero(vertex.sdefRadius1, 4))
            return false;
    }
    return true;
}

Engine::Rendering::PreparedMeshBuffer Mesh::PrepareGpuVertices(
    const std::vector<Vertex>& vertices, bool allowSurface, bool& surfaceFormat)
{
    surfaceFormat = allowSurface && SurfaceFormatEligible(vertices);
    if (!surfaceFormat)
        return Engine::Rendering::PrepareMeshBuffer(vertices.data(), vertices.size() * sizeof(Vertex));
    Engine::Rendering::PreparedMeshBuffer result;
    result.surfaceFormat = true;
    result.bytes.resize(vertices.size() * sizeof(Engine::Model::SurfaceVertex));
    auto* out = result.bytes.data();
    for (const auto& vertex : vertices)
    {
        std::memcpy(out, &vertex, sizeof(Engine::Model::SurfaceVertex));
        out += sizeof(Engine::Model::SurfaceVertex);
    }
    result.hash = Engine::Rendering::HashMeshBuffer(result.bytes.data(), result.bytes.size());
    return result;
}

void Mesh::MakeGeometryWritable()
{
    if (!m_bufferFactory) return;
    // Writers put full vertices in the buffer: a surface-format one goes
    // back to the full format first (shared or not).
    if (m_surfaceVertexBuffer && m_vertexBuffer && !m_vertices.empty())
    {
        ReplaceVertexBuffer(m_bufferFactory->CreateBuffer(IGraphicsBuffer::Usage::VertexBuffer,
            IGraphicsBuffer::AccessMode::Upload, m_vertices.size() * uint64_t(sizeof(Vertex)),
            m_vertices.data()));
        m_sharedVertexBuffer = false;
    }
    if (m_sharedVertexBuffer && m_vertexBuffer)
    {
        const void* data = UsesTerrainVertexFormat() ? static_cast<const void*>(m_terrainVertices.data()) : m_vertices.data();
        ReplaceVertexBuffer(m_bufferFactory->CreateBuffer(IGraphicsBuffer::Usage::VertexBuffer,
            IGraphicsBuffer::AccessMode::Upload, GetVertexCount() * uint64_t(GetVertexStride()), data));
    }
    if (m_sharedIndexBuffer && m_indexBuffer)
        ReplaceIndexBuffer(m_bufferFactory->CreateBuffer(IGraphicsBuffer::Usage::IndexBuffer,
            IGraphicsBuffer::AccessMode::Upload, m_indices.size() * sizeof(uint32_t), m_indices.data()));
    m_sharedVertexBuffer = m_sharedIndexBuffer = false;
}

void Mesh::CreateBuffer(IGraphicsBufferFactory* bufferFactory,
    Engine::Rendering::PreparedMeshBuffer* prepared,
    Engine::Rendering::PreparedMeshBuffer* preparedIndices)
{
    if (!bufferFactory || (m_vertices.empty() && m_terrainVertices.empty()))
        return;

    m_bufferFactory = bufferFactory;
    if (InstallFileBuffers(bufferFactory)) return;
    if (!m_terrainVertices.empty())
    {
        const uint64_t vertexBytes = static_cast<uint64_t>(
            m_terrainVertices.size()) * sizeof(TerrainVertex);
        const uint64_t indexBytes = static_cast<uint64_t>(m_indices.size()) *
            sizeof(uint32_t);
        ReplaceVertexBuffer(Engine::Rendering::AcquireMeshBuffer(bufferFactory,
            IGraphicsBuffer::Usage::VertexBuffer, m_terrainVertices.data(), vertexBytes, sizeof(TerrainVertex)));
        m_sharedVertexBuffer = true;
        ReplaceIndexBuffer(Engine::Rendering::AcquireMeshBuffer(bufferFactory,
            IGraphicsBuffer::Usage::IndexBuffer, m_indices.data(), indexBytes, sizeof(uint32_t), preparedIndices));
        m_sharedIndexBuffer = true;
        if (!m_vertexBuffer || !m_indexBuffer)
            throw std::runtime_error("Failed to create indexed terrain buffers");
        m_ready = true;
        return;
    }
    // Prepared bytes (worker thread) carry their format; else decide here.
    bool surface = false;
    Engine::Rendering::PreparedMeshBuffer surfaceBytes;
    // Stale surface bytes (vertex count changed) are rebuilt from m_vertices.
    if (prepared && prepared->surfaceFormat &&
        prepared->bytes.size() != m_vertices.size() * sizeof(Engine::Model::SurfaceVertex))
        prepared = nullptr;
    if (prepared && prepared->surfaceFormat)
        surface = true;
    else
    {
        if (!HasMorphTargets() && SurfaceFormatEligible(m_vertices))
        {
            surfaceBytes = PrepareGpuVertices(m_vertices, true, surface);
            prepared = &surfaceBytes;
        }
    }
    const uint32_t stride = surface ? uint32_t(sizeof(Engine::Model::SurfaceVertex)) : uint32_t(sizeof(Vertex));
    const uint64_t byteSize = m_vertices.size() * uint64_t(stride);

    ReplaceVertexBuffer(Engine::Rendering::AcquireMeshBuffer(bufferFactory,
        IGraphicsBuffer::Usage::VertexBuffer, surface ? static_cast<const void*>(prepared->bytes.data())
            : static_cast<const void*>(m_vertices.data()), byteSize, stride, prepared));
    m_sharedVertexBuffer = true;
    m_surfaceVertexBuffer = surface;

    if (!m_vertexBuffer)
        throw std::runtime_error("Failed to create vertex buffer");

    CreateMorphBuffers();
    if (!m_indices.empty())
    {
        const uint64_t indexBytes = static_cast<uint64_t>(m_indices.size()) *
            sizeof(uint32_t);
        ReplaceIndexBuffer(Engine::Rendering::AcquireMeshBuffer(bufferFactory,
            IGraphicsBuffer::Usage::IndexBuffer, m_indices.data(), indexBytes, sizeof(uint32_t), preparedIndices));
        m_sharedIndexBuffer = true;
        if (!m_indexBuffer)
            throw std::runtime_error("Failed to create mesh index buffer");
    }
    else ReplaceIndexBuffer({});
    m_ready = true;
    KeepFileBuffers(bufferFactory);
}

void Mesh::InstallOwnBuffers(std::shared_ptr<IGraphicsBuffer> vertexBuffer,
    std::shared_ptr<IGraphicsBuffer> indexBuffer, IGraphicsBufferFactory* bufferFactory)
{
    if (!vertexBuffer || !bufferFactory || m_vertices.empty() ||
        (!m_indices.empty() && !indexBuffer)) return;
    m_bufferFactory = bufferFactory;
    ReplaceVertexBuffer(std::move(vertexBuffer));
    ReplaceIndexBuffer(std::move(indexBuffer));
    m_sharedVertexBuffer = false;
    m_sharedIndexBuffer = false;
    m_ready = true;
}

void Mesh::InstallOwnTerrainBuffers(std::shared_ptr<IGraphicsBuffer> vertexBuffer,
    std::shared_ptr<IGraphicsBuffer> indexBuffer, IGraphicsBufferFactory* bufferFactory)
{
    if (!vertexBuffer || !bufferFactory || m_terrainVertices.empty() ||
        (!m_indices.empty() && !indexBuffer)) return;
    m_bufferFactory = bufferFactory;
    ReplaceVertexBuffer(std::move(vertexBuffer));
    ReplaceIndexBuffer(std::move(indexBuffer));
    m_sharedVertexBuffer = false;
    m_sharedIndexBuffer = false;
    m_ready = true;
}

void Mesh::InstallPreparedStaticVertexBuffer(
    std::shared_ptr<IGraphicsBuffer> buffer, IGraphicsBufferFactory* bufferFactory,
    Engine::Rendering::PreparedMeshBuffer* preparedIndices,
    bool surfaceFormat)
{
    if (!buffer || !bufferFactory || m_vertices.empty()) return;
    // Only vertex uploads are guaranteed worker-safe by the factory. Publish
    // the matching index buffer on the owner before making the mesh ready.
    std::shared_ptr<IGraphicsBuffer> indices;
    if (!m_indices.empty())
    {
        indices = Engine::Rendering::AcquireMeshBuffer(bufferFactory,
            IGraphicsBuffer::Usage::IndexBuffer, m_indices.data(),
            m_indices.size() * sizeof(uint32_t), sizeof(uint32_t), preparedIndices);
        if (!indices) throw std::runtime_error("Failed to create prepared mesh index buffer");
    }
    m_bufferFactory = bufferFactory;
    ReplaceVertexBuffer(std::move(buffer));
    ReplaceIndexBuffer(std::move(indices));
    m_sharedVertexBuffer = true;
    m_surfaceVertexBuffer = surfaceFormat;
    m_sharedIndexBuffer = !m_indices.empty();
    m_ready = true;
}
#pragma endregion

} // namespace Engine::Components

