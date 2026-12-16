#pragma once
#include <cstdint>
#include <glm/glm.hpp>

namespace Engine::Components { class Mesh; }
namespace Engine::Graphics { class IGraphicsBuffer; }
namespace Engine::Rendering
{
class GpuInstanceGenerator;

// A drawn mesh's scalar render configuration for one prepared frame (todo.md
// "frame as a pipeline", A4 step 3): what the back half of recording (screen
// LOD, batching, shadows, colour submission) reads from the Mesh, copied onto
// every frame item and prepared draw so recording does not read the live
// component. Filled every frame for every item, not cached by revision: grass,
// LOD profiles and part draws write these fields without MarkConfigurationDirty.
// Geometry, buffers and instance data are not here: they are the item's
// MeshRenderState (Components/Mesh/MeshRenderState.h), rebuilt by revision. ENGINE_MESH_STATE_VERIFY=1 compares it with the live meshes while
// recording (VerifyMeshDrawConfigs).
struct MeshDrawConfig
{
    // Mesh::GetBoundsMin/Max (deformation padding included), when hasBounds.
    glm::vec3 boundsMinimum{0.f}, boundsMaximum{0.f};
    // Mesh::GetRuntimeLodAggregateBounds, when hasLodBounds; computed only for
    // meshes that cull after their last level or choose levels by screen size.
    glm::vec3 lodBoundsMinimum{0.f}, lodBoundsMaximum{0.f};
    // Mesh::instanceGenerator (the mesh keeps it alive).
    GpuInstanceGenerator* instanceGenerator = nullptr;
    float deformationBoundsPadding = 0.f;
    float lodTransitionWidth = .25f;
    float finalLodCullDistance = 0.f;
    // The object's own Mesh component's (owner): differs from the drawn mesh's
    // on an object's runtime LOD levels.
    float ownerFinalLodCullDistance = 0.f;
    float screenLod1Pixels = 0.f, screenLod2Pixels = 0.f, screenLodHysteresis = 0.f;
    // Elements (indices, else vertices) of the owner's LOD 0 geometry
    // (GetRuntimeLodMesh(0), else the drawn mesh): the visibility funnel counts
    // a query-hidden draw at its object's full detail.
    uint32_t ownerFullElements = 0;
    int instanceLodBand = -1;
    int handoverRole = 0;
    bool hasBounds = false;
    bool hasLodBounds = false;
    // From the owner on an object's runtime LOD levels (frame preparation
    // copied them onto the level meshes before).
    bool usesGrassShadowBudget = false;
    bool useBoundsForShadowCulling = false;
    bool cullAfterLastLod = false;
    bool ownerCullAfterLastLod = false;
    bool screenLodSelection = false;
    bool distanceLodOverride = false;
    bool hasMorphTargets = false;
    bool hasSurfaceOffsets = false;
    // What recording phases 1-5 read (plan B2, the rest of A4): placement,
    // wind, shadow-proxy, LOD-band and format settings. Zeroed before filling
    // (compared bytewise).
    struct Front
    {
        // Deformation buffers the mesh owns (unique_ptr there, so raw here:
        // removing a drawn mesh fences recording, todo.md A8).
        Engine::Graphics::IGraphicsBuffer* posedVertexBuffer = nullptr;   // GetPosedVertexBuffer
        Engine::Graphics::IGraphicsBuffer* morphDeltaBuffer = nullptr;    // GetMorphDeltaBuffer
        Engine::Graphics::IGraphicsBuffer* morphWeightBuffer = nullptr;   // GetMorphWeightBuffer
        // The instance source's bounds (GetInstanceSource(), else the mesh
        // itself) and element count (indices, else vertices).
        glm::vec3 sourceBoundsMinimum{0.f}, sourceBoundsMaximum{0.f};
        uint32_t sourceElements = 0;
        // The source mesh's address, identity only (cache keys); never dereferenced.
        const void* sourceIdentity = nullptr;
        // The source's GetTextureUvWorldScale(0/1) (texture footprints), filled
        // when it has bounds and no morph targets or surface offsets.
        float sourceUvWorldScale[2] = {0.f, 0.f};
        bool sourceHasBounds = false;
        bool sourceHasMorphTargets = false, sourceHasSurfaceOffsets = false;
        glm::vec4 runtimeGeometryFade{0.f};          // Mesh::GetRuntimeGeometryFade()
        glm::vec2 instanceLodDistances{0.f};
        float foliageWindStrength = 0.f;
        float farShadowMinDistance = 0.f;
        float placementFadeStart = 0.f, placementFadeEnd = 0.f;
        float minimumDrawDistance = 0.f;             // Mesh::minimumDrawDistance
        uint32_t debugCategory = 0;                  // Mesh::debugCategory
        float placementThinStart = 0.f, placementThinEnd = 0.f, placementThinMinimum = 1.f;
        uint32_t activeMorphTargetCount = 0, morphDeltaStrideFloat4 = 0;
        uint32_t vertexCount = 0, indexCount = 0, vertexStride = 0;
        int fixedShadowLodBand = -1;
        int shadowUpdates = 0;                       // Mesh::shadowUpdates, the owner's
        bool instanced = false;                      // Mesh::IsInstanced
        bool hasInstanceSource = false;              // Mesh::GetInstanceSource() != null
        bool surfaceFormat = false, terrainFormat = false;
        bool foliageWindTree = false, useLightProbes = false, treeTimingGeometry = false;
        bool farShadowCaster = false, dedicatedShadowProxy = false, shadowProxyOnly = false;
        bool perPlacementLod = false, ownLodDistances = false, lodDetailPinned = false;
        bool gpuLodSelection = false, placementThinKeepWidth = false;
    } front;
};

// drawn: the frame item's mesh (null: a sprite, the config is cleared);
// owner: the object's Mesh component (the item's mesh before runtime LOD levels
// replaced it; null = drawn); previousLod: the item draws the owner's outgoing
// cross-fade level.
void FillMeshDrawConfig(MeshDrawConfig& config, const Engine::Components::Mesh* drawn,
    const Engine::Components::Mesh* owner, bool previousLod);

// Bit per field that differs (bitwise for floats); 0 = equal.
uint32_t CompareMeshDrawConfig(const MeshDrawConfig& a, const MeshDrawConfig& b);
// The field name of bit `bit` of CompareMeshDrawConfig.
const char* MeshDrawConfigFieldName(uint32_t bit);
}
