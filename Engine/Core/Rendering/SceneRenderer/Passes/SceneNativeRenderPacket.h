#pragma once

#include "Core/Rendering/SceneRenderer.h"

namespace Engine::Rendering
{
struct NativeRenderPacket
{
    std::shared_ptr<const void> vertexBend;   // VertexBendSource::capture
    std::vector<SceneRenderer::FrameRenderItem> items;
    std::vector<uint32_t> renderSlotItemOffsets;
    std::vector<uint32_t> renderSlotItems;
    // The items' MeshRenderStates, each once (SceneRenderer::m_frameMeshStates):
    // they keep the meshes' buffers, instance data and blocks, and runtime LOD
    // levels' geometry alive while recording and the GPU read them, whatever
    // the next update does to the meshes (todo.md A4).
    std::vector<std::shared_ptr<const Engine::Components::MeshRenderState>> meshStates;
    // The items' MaterialRenderRecords, each once (m_frameMaterialRecords), and
    // the sprites' GPU textures: through them the GPU textures recording binds
    // stay alive whatever the next preparation's texture streaming swaps in
    // (todo.md A5).
    std::vector<std::shared_ptr<const MaterialRenderRecord>> materialRecords;
    std::vector<std::shared_ptr<Engine::Graphics::IGraphicsTexture>> textureOwners;
    std::vector<std::shared_ptr<const Engine::Components::SpriteClip>> spriteClips;    // the items' clips
    // The terrain items' TerrainDrawRecords, each once (m_frameTerrainRecords),
    // with their layer arrays and paint maps (todo.md A6).
    std::vector<std::shared_ptr<const TerrainDrawRecord>> terrainRecords;
    // The camera occluders' CPU geometry, each once (m_frameOccluders): the
    // occlusion build reads these, not the meshes (todo.md B2b).
    std::vector<std::shared_ptr<const OccluderGeometry>> occluders;
    // Persistent object slots in use when the frame was prepared: recording
    // sizes the upload buffers by it (preparation no longer grows them).
    uint32_t renderObjectSlotCount = 0;
    // Scene values recording reads (A1), as they were when the frame was prepared.
    SceneRenderer::FrameConstants constants;
};

// Packets released by the render thread come back here so the next frame
// reuses their storage. The item list alone is ~3 MB on the landscape; taken
// fresh every frame it cost newly committed pages on each fill. Shared with
// the packet deleters, which may outlive the renderer.
struct SceneRenderer::NativePacketRecycler
{
    std::mutex mutex;
    std::vector<std::unique_ptr<NativeRenderPacket>> free;
};

}
