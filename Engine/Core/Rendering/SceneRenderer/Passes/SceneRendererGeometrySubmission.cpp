#include "Core/Rendering/SceneRenderer.h"
#include "Core/Rendering/SceneRenderer/Passes/SceneRendererGeometrySubmission.h"

#include "Core/Components/Mesh/Mesh.h"
#include "Core/Graphics/IGraphicsBuffer.h"
#include "Core/Graphics/IGraphicsContext.h"
#include "Core/Graphics/IPipelineState.h"
#include "Core/Rendering/Instancing/PersistentInstanceBatches.h"
#include "Core/Rendering/SceneRenderer/Pipelines/SceneRendererMaterialShaders.h"

#include <algorithm>

namespace Engine::Rendering
{
SceneRendererGeometrySubmission::SceneRendererGeometrySubmission(
    SceneRenderer& renderer,
    Engine::Graphics::IGraphicsContext* context)
    : m_renderer(renderer), m_context(context)
{
}

Engine::Graphics::IPipelineState* SceneRendererGeometrySubmission::GeometryPipeline(
    const PreparedDraw& draw,
    Engine::Graphics::IPipelineState* base,
    bool shadowGeometry) const
{
    if (!draw.terrain)
        // The bound buffer's format: the lean static one or full (a base
        // already resolved for one format maps back when it differs).
        return m_renderer.VertexFormatPipeline(base,
            shadowGeometry && draw.shadowVertexBuffer ? draw.shadowSurfaceFormat : draw.surfaceFormat);
    const auto terrain = m_renderer.m_terrainPipelineByBase.find(base);
    return terrain != m_renderer.m_terrainPipelineByBase.end()
        ? terrain->second.get() : base;
}

void SceneRendererGeometrySubmission::SubmitGeometry(
    const PreparedDraw& draw,
    bool shadowGeometry,
    uint64_t selectedPlacementId)
{
    auto* geometryMesh = shadowGeometry && draw.shadowMesh
        ? draw.shadowMesh : draw.mesh;
    auto* geometryVertexBuffer = shadowGeometry && draw.shadowVertexBuffer
        ? draw.shadowVertexBuffer : draw.vertexBuffer;
    auto* geometryIndexBuffer = shadowGeometry && draw.shadowIndexBuffer
        ? draw.shadowIndexBuffer : draw.indexBuffer;
    const uint32_t vertexStride = shadowGeometry && draw.shadowVertexStride > 0
        ? draw.shadowVertexStride : draw.vertexStride;
    const uint32_t vertexCount = shadowGeometry && draw.shadowVertexCount > 0
        ? draw.shadowVertexCount : draw.vertexCount;
    const uint32_t indexCount = shadowGeometry && draw.shadowIndexCount > 0
        ? draw.shadowIndexCount : draw.indexCount;

    uint32_t selectedInstance = UINT32_MAX;
    // An instanced mesh's slices (and selection buffer) are rebuilt by
    // whichever pass draws it first after a change; with parallel recording
    // the shadow pass on a worker and the camera pass could clear, grow and
    // read the same list at once, and a pass bound another range's instance
    // buffer: bushes cast giant shadows with nothing above them (user,
    // 2026-11-28). One pass at a time, through the binds and draws below.
    std::unique_lock<std::recursive_mutex> instanceLock;
    if (geometryMesh && geometryMesh->IsInstanced())
        instanceLock = m_renderer.LockRecordingShared();
    if (geometryMesh && geometryMesh->IsInstanced())
    {
        auto& instances = *geometryMesh->GetInstanceData();
        if (selectedPlacementId != 0)
        {
            const auto found = std::find(instances.placementIds.begin(),
                instances.placementIds.end(), selectedPlacementId);
            if (found == instances.placementIds.end()) return;
            selectedInstance = static_cast<uint32_t>(
                std::distance(instances.placementIds.begin(), found));
            if (instances.editorSelectionRevision != instances.revision ||
                instances.editorSelectionPlacementId != selectedPlacementId)
            {
                if (instances.editorSelectionBuffer)
                {
                    auto retireLock=m_renderer.LockRecordingShared();
                    m_renderer.m_persistentInstances.Retire(std::move(instances.editorSelectionBuffer));
                }
                instances.editorSelectionBuffer =
                    m_renderer.m_graphicsProvider->GetBufferFactory()->
                        CreateStaticShaderResource(
                            sizeof(Engine::Components::Mesh::InstanceTransform),
                            &instances.transforms[selectedInstance],
                            sizeof(Engine::Components::Mesh::InstanceTransform));
                instances.editorSelectionPlacementId = selectedPlacementId;
                instances.editorSelectionRevision = instances.revision;
            }
        }
        if (instances.slicesRevision != instances.revision)
        {
            for (auto& slice : instances.slices)
            {
                auto retireLock=m_renderer.LockRecordingShared();
                m_renderer.m_persistentInstances.Retire(std::move(slice.buffer));
            }
            instances.slices.clear();
            instances.slicesRevision = instances.revision;
        }
        for (const auto& range : geometryMesh->GetInstanceRanges())
        {
            if (!range.instanceCount || geometryMesh->GetInstanceBuffer(range.firstInstance))
                continue;
            Engine::Components::Mesh::InstanceData::Slice slice;
            slice.firstInstance = range.firstInstance;
            slice.instanceCount = range.instanceCount;
            slice.buffer = m_renderer.m_graphicsProvider->GetBufferFactory()->
                CreateStaticShaderResource(
                    size_t(range.instanceCount) *
                        sizeof(Engine::Components::Mesh::InstanceTransform),
                    instances.transforms.data() + range.firstInstance,
                    sizeof(Engine::Components::Mesh::InstanceTransform));
            ++m_renderer.PassTimings().instances.allocations;
            m_renderer.PassTimings().instances.fallbackBytes +=
                slice.buffer->GetSize();
            instances.slices.push_back(std::move(slice));
        }
    }

    m_context->SetStructuredBuffer(10, draw.morphDeltaBuffer);
    m_context->SetStructuredBuffer(11, draw.morphWeightBuffer);
    m_context->SetStructuredBuffer(45,
        geometryMesh && geometryMesh->IsInstanced()
            ? geometryMesh->GetInstanceBuffer()
            : m_renderer.m_emptyMorphDeltaBuffer.get());
    m_context->SetStructuredBuffer(46, m_renderer.m_emptyMorphDeltaBuffer.get());
    m_context->SetVertexBuffer(0, geometryVertexBuffer, vertexStride, 0);

    if (geometryMesh && geometryMesh->IsInstanced())
    {
        const auto& instances = *geometryMesh->GetInstanceData();
        if (selectedPlacementId != 0)
        {
            for (const auto& range : geometryMesh->GetInstanceRanges())
            {
                if (selectedInstance < range.firstInstance ||
                    selectedInstance >= range.firstInstance + range.instanceCount ||
                    !range.vertexCount)
                    continue;
                m_context->SetStructuredBuffer(45,
                    instances.editorSelectionBuffer.get());
                if (geometryIndexBuffer)
                {
                    m_context->SetIndexBuffer(geometryIndexBuffer, indexCount, 0);
                    m_context->DrawIndexedInstanced(range.vertexCount, 1,
                        range.firstVertex, 0, 0);
                }
                else
                    m_context->DrawInstanced(range.vertexCount, 1,
                        range.firstVertex, 0);
                break;
            }
            return;
        }
        for (const auto& range : geometryMesh->GetInstanceRanges())
        {
            if (!range.instanceCount || !range.vertexCount)
                continue;
            // D3D starts SV_InstanceID at zero, so bind the compact species slice.
            m_context->SetStructuredBuffer(45,
                geometryMesh->GetInstanceBuffer(range.firstInstance));
            if (geometryIndexBuffer)
            {
                m_context->SetIndexBuffer(geometryIndexBuffer, indexCount, 0);
                m_context->DrawIndexedInstanced(range.vertexCount,
                    range.instanceCount, range.firstVertex, 0, 0);
            }
            else
                m_context->DrawInstanced(range.vertexCount,
                    range.instanceCount, range.firstVertex, 0);
        }
    }
    else if (geometryIndexBuffer && indexCount > 0u)
    {
        m_context->SetIndexBuffer(geometryIndexBuffer, indexCount, 0);
        m_context->DrawIndexedInstanced(indexCount, 1, 0, 0, 0);
    }
    else
        m_context->DrawInstanced(vertexCount, 1, 0, 0);
}

void SceneRendererGeometrySubmission::SubmitMaterialGeometry(
    const PreparedDraw& draw,
    Engine::Graphics::IPipelineState* base,
    const std::function<void()>& restoreState)
{
    auto* pipeline = base;
    if (draw.material && !draw.material->shader.empty() &&
        !draw.surfaceShaderResolved)
    {
        std::string error;
        if (auto* custom = m_renderer.ResolveMaterialShaderPipeline(
            m_renderer.ResolveMaterialShaderSource(*draw.material,
                draw.material->shader),
            base, draw.terrain ? 1 : draw.surfaceFormat ? 2 : 0, false, "Auto", error))
            pipeline = custom;
        if (!error.empty())
            draw.material->shaderError = error;
    }
    m_context->SetPipeline(pipeline);
    if (restoreState)
        restoreState();
    SubmitGeometry(draw);
}
}
