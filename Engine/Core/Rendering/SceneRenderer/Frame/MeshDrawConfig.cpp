#include "Core/Rendering/SceneRenderer/Frame/MeshDrawConfig.h"

#include "Core/Components/Mesh/Mesh.h"

#include <cstring>
#include <string>

namespace Engine::Rendering
{
void FillMeshDrawConfig(MeshDrawConfig& config, const Engine::Components::Mesh* drawn,
    const Engine::Components::Mesh* owner, bool previousLod)
{
    config = MeshDrawConfig{};
    std::memset(&config.front, 0, sizeof(config.front));
    config.front.placementThinMinimum = 1.f;
    config.front.fixedShadowLodBand = -1;
    if (!drawn) return;
    {
        auto& f = config.front;
        f.posedVertexBuffer = drawn->GetPosedVertexBuffer();
        f.morphDeltaBuffer = drawn->GetMorphDeltaBuffer();
        f.morphWeightBuffer = drawn->GetMorphWeightBuffer();
        if (const auto* source = drawn->GetInstanceSource() ? drawn->GetInstanceSource() : drawn)
        {
            f.sourceHasBounds = source->HasBounds();
            if (f.sourceHasBounds)
            {
                f.sourceBoundsMinimum = source->GetBoundsMin();
                f.sourceBoundsMaximum = source->GetBoundsMax();
            }
            f.sourceElements = source->GetIndexCount() ? source->GetIndexCount() : source->GetVertexCount();
            f.sourceIdentity = source;
            f.sourceHasMorphTargets = source->HasMorphTargets();
            f.sourceHasSurfaceOffsets = source->HasSurfaceOffsets();
            // Cached on the mesh by geometry revision (computed here, on the
            // owner thread, not while recording).
            if (f.sourceHasBounds && !f.sourceHasMorphTargets && !f.sourceHasSurfaceOffsets)
            {
                f.sourceUvWorldScale[0] = source->GetTextureUvWorldScale(0);
                f.sourceUvWorldScale[1] = source->GetTextureUvWorldScale(1);
            }
            // The tree-timing scope also takes the bundled oaks by path
            // (PreparedDraw::treeGeometry).
            const auto& path = source->GetFilePath();
            f.treeTimingGeometry = drawn->treeTimingGeometry ||
                path.find("/Woodland/Oaks/") != std::string::npos ||
                path.find("\\Woodland\\Oaks\\") != std::string::npos;
        }
        f.runtimeGeometryFade = drawn->GetRuntimeGeometryFade();
        f.instanceLodDistances = drawn->instanceLodDistances;
        f.foliageWindStrength = drawn->foliageWindStrength;
        f.farShadowMinDistance = drawn->farShadowMinDistance;
        f.placementFadeStart = drawn->placementFadeStart;
        f.placementFadeEnd = drawn->placementFadeEnd;
        f.minimumDrawDistance = drawn->minimumDrawDistance;
        f.debugCategory = drawn->debugCategory;
        f.placementThinStart = drawn->placementThinStart;
        f.placementThinEnd = drawn->placementThinEnd;
        f.placementThinMinimum = drawn->placementThinMinimum;
        f.activeMorphTargetCount = drawn->GetActiveMorphTargetCount();
        f.morphDeltaStrideFloat4 = drawn->GetMorphDeltaStrideFloat4();
        f.vertexCount = drawn->GetVertexCount();
        f.indexCount = drawn->GetIndexCount();
        f.vertexStride = drawn->GetVertexStride();
        f.fixedShadowLodBand = drawn->fixedShadowLodBand;
        f.instanced = drawn->IsInstanced();
        f.hasInstanceSource = drawn->GetInstanceSource() != nullptr;
        f.surfaceFormat = drawn->UsesSurfaceVertexFormat();
        f.terrainFormat = drawn->UsesTerrainVertexFormat();
        f.foliageWindTree = drawn->foliageWindTree;
        f.useLightProbes = drawn->useLightProbes;
        f.farShadowCaster = drawn->farShadowCaster;
        f.dedicatedShadowProxy = drawn->dedicatedShadowProxy;
        f.shadowProxyOnly = drawn->shadowProxyOnly;
        f.perPlacementLod = drawn->perPlacementLod;
        f.ownLodDistances = drawn->ownLodDistances;
        f.lodDetailPinned = drawn->lodDetailPinned;
        f.gpuLodSelection = drawn->gpuLodSelection;
        f.placementThinKeepWidth = drawn->placementThinKeepWidth;
    }
    if (!owner) owner = drawn;
    config.front.shadowUpdates = owner->shadowUpdates;
    // A runtime LOD level carries no tag of its own: SceneRenderMode::Buildings colours it as
    // the object it draws for.
    if (config.front.debugCategory == 0) config.front.debugCategory = owner->debugCategory;
    // A blockout mesh placed straight in the scene (the city's special towers,
    // Blockout/Special/*.mesh): a blockout drawn near, like the layer boxes (5).
    if (config.front.debugCategory == 0 && owner->GetFilePath().find("/Blockout/") != std::string::npos)
        config.front.debugCategory = 5;
    config.hasBounds = drawn->HasBounds();
    config.deformationBoundsPadding = drawn->GetDeformationBoundsPadding();
    config.boundsMinimum = drawn->GetBoundsMin();
    config.boundsMaximum = drawn->GetBoundsMax();
    config.instanceGenerator = drawn->instanceGenerator.get();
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
    "bounds", "lodBounds", "instanceGenerator", "deformationBoundsPadding", "lodTransitionWidth",
    "finalLodCullDistance", "ownerFinalLodCullDistance", "screenLodPixels", "instanceLodBand",
    "handoverRole", "hasBounds", "hasLodBounds", "usesGrassShadowBudget", "useBoundsForShadowCulling",
    "cullAfterLastLod", "ownerCullAfterLastLod", "screenLodSelection", "distanceLodOverride",
    "hasMorphTargets", "hasSurfaceOffsets", "ownerFullElements", "front" };
}

uint32_t CompareMeshDrawConfig(const MeshDrawConfig& a, const MeshDrawConfig& b)
{
    uint32_t bits = 0, bit = 0;
    const auto test = [&](bool differs) { if (differs) bits |= 1u << bit; ++bit; };
    test(a.hasBounds && (Differs(a.boundsMinimum, b.boundsMinimum) || Differs(a.boundsMaximum, b.boundsMaximum)));
    test(a.hasLodBounds && (Differs(a.lodBoundsMinimum, b.lodBoundsMinimum) || Differs(a.lodBoundsMaximum, b.lodBoundsMaximum)));
    test(a.instanceGenerator != b.instanceGenerator);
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
    test(Differs(a.front, b.front));
    static_assert(sizeof(kFieldNames) / sizeof(kFieldNames[0]) == 22);
    return bits;
}

const char* MeshDrawConfigFieldName(uint32_t bit)
{
    return bit < sizeof(kFieldNames) / sizeof(kFieldNames[0]) ? kFieldNames[bit] : "?";
}
}
