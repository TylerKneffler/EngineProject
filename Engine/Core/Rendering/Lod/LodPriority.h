#pragma once

#include <algorithm>

// LOD priority: who decides an object's LOD switch distances.
//
//   1. Object     a prefab's own distances (Mesh::ownLodDistances with its
//                 gpuLod1Distance / gpuLod2Distance)
//   2. Layer      the terrain object layer that places it (TerrainObjectLayer
//                 distances, per-asset objectLods, keepLodDetail; the
//                 TerrainManager keeps one Settings per layer name)
//   3. Landscape  terrain-wide defaults, used only where no layer setting
//                 applies (TerrainManager far blocks: their own distances and
//                 farObjectMeshes)
//   4. Scene      scene-wide scaling of every draw's distances: the quality
//                 setting's geometry factor, the view's screen coverage and
//                 the adaptive detail budget (SceneRendering, lodScale)
//
// The most specific level that sets a value wins; a level that leaves it
// empty (the defaults: ownLodDistances and keepLodDetail off) hands the
// decision to the next, which is exactly how scenes drew before the chain.
// A level above the scene that sets distances pins them: scene scaling may
// then push them out (more detail) but never pull them in.
namespace Engine::Rendering::LodPriority
{
// The scene's LOD scale for a draw whose distances a higher level pinned.
inline float SceneScale(float scale, bool pinned)
{
    return pinned ? std::max(scale, 1.f) : scale;
}
}
