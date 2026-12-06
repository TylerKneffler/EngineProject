#include "Core/Rendering/SceneRenderer/Frame/MeshDrawConfig.h"

#include "Core/Components/Mesh/Mesh.h"

#include <cstring>

namespace Engine::Rendering
{
void FillMeshDrawConfig(MeshDrawConfig& config, const Engine::Components::Mesh* drawn,
    const Engine::Components::Mesh* owner, bool previousLod)
{
    config = MeshDrawConfig{};
    if (!drawn) return;
    if (!owner) owner = drawn;
    config.hasBounds = drawn->HasBounds();
    config.deformationBoundsPadding = drawn->GetDeformationBoundsPadding();
    config.boundsMinimum = drawn->GetBoundsMin();
    config.boundsMaximum = drawn->GetBoundsMax();
    config.gpuBladeField = drawn->gpuBladeField.get();
    config.lodTransitionWidth = drawn->lodTransitionWidth;
    config.cullAfterLastLod = drawn->cullAfterLastLod;
    config.finalLodCullDistance = drawn->finalLodCullDistance;
    config.ownerCullAfterLastLod = owner->cullAfterLastLod;
    config.ownerFinalLodCullDistance = owner->finalLodCullDistance;
    config.screenLodSelection = drawn->screenLodSelection;
    config.distanceLodOverride = drawn->distanceLodOverride;
    config.screenLod1Pixels = drawn->screenLod1Pixels;
    config.screenLod2Pixels = drawn->screenLod2Pixels;
    config.screenLodHysteresis = drawn->screenLodHysteresis;
    config.instanceLodBand = drawn->instanceLodBand;
    config.handoverRole = drawn->handoverRole;
    config.hasMorphTargets = drawn->HasMorphTargets();
    config.hasSurfaceOffsets = drawn->HasSurfaceOffsets();
    {
        const auto* full = owner->GetRuntimeLodMesh(0) ? owner->GetRuntimeLodMesh(0) : drawn;
        config.ownerFullElements = full->GetIndexCount() ? full->GetIndexCount() : full->GetVertexCount();
    }
    // An object's runtime LOD levels draw with the object's shadow policy:
    // every level takes both flags, the outgoing cross-fade level the grass
    // budget only (what frame preparation wrote onto the level meshes).
    const bool level = owner != drawn;
    config.usesGrassShadowBudget = level ? owner->usesGrassShadowBudget : drawn->usesGrassShadowBudget;
    config.useBoundsForShadowCulling = level && !previousLod
        ? owner->useBoundsForShadowCulling : drawn->useBoundsForShadowCulling;
    // Only the final-level cull and screen-size selection read these.
    if (drawn->cullAfterLastLod || drawn->screenLodSelection)
        config.hasLodBounds = drawn->GetRuntimeLodAggregateBounds(
            config.lodBoundsMinimum, config.lodBoundsMaximum);
}

namespace
{
template<class T>
bool Differs(const T& a, const T& b) { return std::memcmp(&a, &b, sizeof(T)) != 0; }

constexpr const char* kFieldNames[] = {
    "bounds", "lodBounds", "gpuBladeField", "deformationBoundsPadding", "lodTransitionWidth",
    "finalLodCullDistance", "ownerFinalLodCullDistance", "screenLodPixels", "instanceLodBand",
    "handoverRole", "hasBounds", "hasLodBounds", "usesGrassShadowBudget", "useBoundsForShadowCulling",
    "cullAfterLastLod", "ownerCullAfterLastLod", "screenLodSelection", "distanceLodOverride",
    "hasMorphTargets", "hasSurfaceOffsets", "ownerFullElements" };
}

uint32_t CompareMeshDrawConfig(const MeshDrawConfig& a, const MeshDrawConfig& b)
{
    uint32_t bits = 0, bit = 0;
    const auto test = [&](bool differs) { if (differs) bits |= 1u << bit; ++bit; };
    test(a.hasBounds && (Differs(a.boundsMinimum, b.boundsMinimum) || Differs(a.boundsMaximum, b.boundsMaximum)));
    test(a.hasLodBounds && (Differs(a.lodBoundsMinimum, b.lodBoundsMinimum) || Differs(a.lodBoundsMaximum, b.lodBoundsMaximum)));
    test(a.gpuBladeField != b.gpuBladeField);
    test(Differs(a.deformationBoundsPadding, b.deformationBoundsPadding));
    test(Differs(a.lodTransitionWidth, b.lodTransitionWidth));
    test(Differs(a.finalLodCullDistance, b.finalLodCullDistance));
    test(Differs(a.ownerFinalLodCullDistance, b.ownerFinalLodCullDistance));
    test(Differs(a.screenLod1Pixels, b.screenLod1Pixels) || Differs(a.screenLod2Pixels, b.screenLod2Pixels) ||
        Differs(a.screenLodHysteresis, b.screenLodHysteresis));
    test(a.instanceLodBand != b.instanceLodBand);
    test(a.handoverRole != b.handoverRole);
    test(a.hasBounds != b.hasBounds);
    test(a.hasLodBounds != b.hasLodBounds);
    test(a.usesGrassShadowBudget != b.usesGrassShadowBudget);
    test(a.useBoundsForShadowCulling != b.useBoundsForShadowCulling);
    test(a.cullAfterLastLod != b.cullAfterLastLod);
    test(a.ownerCullAfterLastLod != b.ownerCullAfterLastLod);
    test(a.screenLodSelection != b.screenLodSelection);
    test(a.distanceLodOverride != b.distanceLodOverride);
    test(a.hasMorphTargets != b.hasMorphTargets);
    test(a.hasSurfaceOffsets != b.hasSurfaceOffsets);
    test(a.ownerFullElements != b.ownerFullElements);
    static_assert(sizeof(kFieldNames) / sizeof(kFieldNames[0]) == 21);
    return bits;
}

const char* MeshDrawConfigFieldName(uint32_t bit)
{
    return bit < sizeof(kFieldNames) / sizeof(kFieldNames[0]) ? kFieldNames[bit] : "?";
}
}
