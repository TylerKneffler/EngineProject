#pragma once

#include "Core/Graphics/GraphicsCommandPacket.h"
#include "Core/Rendering/Instancing/AutomaticInstancing.h"
#include "Core/Rendering/Instancing/DrawBatchPreparation.h"
#include "Core/Rendering/Instancing/InstanceTilePreparation.h"
#include "Core/Rendering/Instancing/PersistentInstanceBatches.h"
#include "Core/Rendering/SceneRenderer.h"
#include "Core/Rendering/Textures/TextureFootprintCache.h"
#include "Core/Rendering/Visibility/MovingShadowCasters.h"
#include "Core/Rendering/Visibility/OcclusionBuffer.h"
#include "Core/Rendering/Visibility/RenderBoundsCache.h"
#include "Core/Rendering/Visibility/RenderSpatialIndex.h"

#include <array>
#include <vector>

namespace Engine::Rendering
{
// SceneRenderer members whose types only the renderer's own sources use.
struct SceneRenderer::Caches
{
    // Each cascade's packets (SceneRendererDirectionalShadowSubmission).
    std::array<Engine::Graphics::GraphicsCommandPacketPool, 4> shadowCascadePackets;
    TextureFootprintCache textureFootprint;
    // Casters that moved since the cached cascades were drawn.
    MovingShadowCasters movingShadowCasters;
    // Last camera occlusion buffer, reused while camera and terrain are still.
    OcclusionBufferCache occlusionBuffer;
    // One per frame serial parity: preparation updates frame N+1's while the
    // recording of frame N queries its own (todo.md "frame as a pipeline",
    // B2a). Each diffs the slot bounds against its own last update.
    RenderSpatialIndex renderSpatialIndexSlots[2];
    RenderBoundsCache worldBounds;
    // Spatial index positions follow persistent draw slots, not the compact
    // frame draw order, which changes during LOD fades and visibility changes.
    std::vector<RenderBounds> spatialSlotBounds;
    AutomaticInstanceCache automaticInstances;
    std::array<DrawBatchPreparation, 2> drawBatchPreparation;
    PersistentInstancePool persistentInstances;
    // Instance batches of camera views (recorded on the simulation thread; its
    // parallel gather looks batches up on workers) and of shadow views (the
    // shadow pass records beside it): separate, so the lookups never meet the
    // shadow pass's inserts.
    PersistentInstanceBatches persistentBatches;
    PersistentInstanceBatches shadowPersistentBatches;
    InstanceTilePreparation instanceTilePreparation;
};
}
