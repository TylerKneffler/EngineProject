#pragma once
#include "Core/Components/Mesh/Mesh.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Engine::Components
{
// What the back half of recording (instance batching, LOD selection, the
// colour, depth and shadow submissions) reads of a drawn Mesh's geometry and
// instancing (todo.md "frame as a pipeline", A4 step 5), so recording does not
// read the live component while the next frame's update streams meshes:
// StoreRuntimeLod destroys the level it replaces, SetInstancedGeometry /
// SetInstanceBlocks / ExchangeStaticGeometry swap buffers, ranges and
// instance data.
//
// Immutable once built and shared (std::shared_ptr<const MeshRenderState>):
// Mesh::RenderState() returns the mesh's current one, rebuilt on the owner
// thread only when its key changed (Mesh::RenderStateKey, a 64-bit hash kept on
// the mesh: configuration, authored and CPU geometry revisions, buffers,
// instance data and its revision, instance blocks, instance source, wind and
// padding fields, the resident runtime LOD levels 0..2 and the same of each
// level mesh). Frame items and prepared
// draws carry a raw pointer; the native render packet holds the states, and
// with them the buffers, instance data and blocks they name. No pointer back
// to a Mesh (runtime LOD meshes are destroyed when replaced).
//
// Scalar configuration that is written without a revision (LOD band, grass
// budget, policy fields) is MeshDrawConfig, refilled every frame.
// ENGINE_MESH_STATE_VERIFY=1 compares both with the live mesh while recording.
struct MeshRenderState : std::enable_shared_from_this<MeshRenderState>
{
    using IGraphicsBuffer = Engine::Graphics::IGraphicsBuffer;

    // One mesh's drawable geometry: the mesh itself, or one of its resident
    // runtime LOD levels (Mesh::GetRuntimeLodMesh).
    struct Geometry
    {
        // Mesh::GetVertexBufferOwner / GetIndexBufferOwner (an instanced
        // mesh's come from its source).
        std::shared_ptr<IGraphicsBuffer> vertexBuffer, indexBuffer;
        // Mesh::GetInstanceData (set when instanced). Recording still reaches its
        // own scratch through it (pool handle and pass, fallback slices,
        // editor selection buffer); placements are read as before.
        std::shared_ptr<Mesh::InstanceData> instanceData;
        // instanceData->revision when the state was built.
        uint64_t instanceRevision = 0;
        std::vector<Mesh::InstanceRange> instanceRanges;
        // Mesh::GetInstanceGeometryBounds with the state's mesh as the
        // deformation policy (what the back half passed), when instanced.
        glm::vec3 instanceBoundsMinimum{0.f}, instanceBoundsMaximum{0.f};
        uint64_t authoredGeometryRevision = 0;
        // Diagnostics only (draw dumps, visibility monitor labels).
        std::string filePath;
        uint32_t vertexStride = 0, vertexCount = 0, indexCount = 0;
        Engine::Model::GpuVertexFormat vertexFormat = Engine::Model::GpuVertexFormat::Animation;
        // A level (lods[i]) is resident; the state's own geometry always is.
        bool resident = false;
        bool instanced = false;
        bool hasInstanceBounds = false;
        // Mesh::UsesSurfaceVertexFormat.
        bool surfaceFormat = false;

        IGraphicsBuffer* VertexBuffer() const { return vertexBuffer.get(); }
        IGraphicsBuffer* IndexBuffer() const { return indexBuffer.get(); }
        // Mesh::GetInstanceBuffer: the fallback slice starting at firstInstance.
        IGraphicsBuffer* InstanceBuffer(uint32_t firstInstance = 0) const
        { return instanceData ? instanceData->SliceBuffer(firstInstance) : nullptr; }
    };

    // The mesh as drawn (GetGraphicsBuffer, GetInstanceRanges, ...).
    Geometry geometry;
    // Mesh::GetRuntimeLodMesh(0..2) (the back half draws at most three
    // levels); lods[i].resident false = null. The active level is the mesh
    // itself, a copy of `geometry`.
    std::array<Geometry, 3> lods;
    // Mesh::GetInstanceBlocksShared (copy-on-write list; null = none).
    std::shared_ptr<const std::vector<Mesh::InstanceBlock>> instanceBlocks;
    bool usesInstanceBlocks = false;

    const Geometry* Lod(int lod) const
    { return lod >= 0 && lod < int(lods.size()) && lods[size_t(lod)].resident ? &lods[size_t(lod)] : nullptr; }
    const std::vector<Mesh::InstanceBlock>& InstanceBlocks() const
    { return instanceBlocks ? *instanceBlocks : EmptyBlocks(); }

    static const std::vector<Mesh::InstanceBlock>& EmptyBlocks();
};

// Bit per differing field (0 = equal), for ENGINE_MESH_STATE_VERIFY; buffers,
// instance data and blocks compare by identity.
uint32_t CompareMeshRenderState(const MeshRenderState& a, const MeshRenderState& b);
const char* MeshRenderStateFieldName(uint32_t bit);
}
