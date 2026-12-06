#pragma once
#include <cstdint>
#include <glm/glm.hpp>

namespace Engine::Components { class Mesh; }
namespace Engine::Rendering
{
struct GpuBladeField;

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
    // Mesh::gpuBladeField (the mesh keeps it alive).
    GpuBladeField* gpuBladeField = nullptr;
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
