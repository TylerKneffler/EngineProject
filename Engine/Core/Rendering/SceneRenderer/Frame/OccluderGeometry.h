#pragma once
#include <cstddef>
#include <cstdint>
#include <glm/glm.hpp>
#include <vector>

namespace Engine::Rendering
{
// A camera occluder's CPU geometry for prepared frames (todo.md "frame as a
// pipeline", B2b): the positions and triangle indices the camera occlusion
// build rasterizes, copied from the mesh on the owner thread, so the build
// (started at the end of preparation, run beside recording) never reads the
// mesh's CPU vectors while the next update streams or rebuilds them.
// Immutable once built; rebuilt only when the mesh's geometry changed
// (SceneRenderer::HoldFrameOccluders), held by the native packet.
// Terrain surfaces (their simplified occluder triangles when the mesh has
// them) and building occlusion boxes (Mesh::cameraOccluderBackFaces).
struct OccluderGeometry
{
    std::vector<glm::vec3> positions;
    std::vector<uint32_t> indices;
    // The occlusion buffer cache's revision for it (as the build computed it
    // from the mesh's CPU and authored geometry revisions).
    uint64_t revision = 0;
    // A building's occlusion box: only its far side occludes.
    bool backFacesOnly = false;

    // What it was copied from: kept while all of these are unchanged.
    uint64_t cpuRevision = 0, authoredRevision = 0;
    const void* sourceVertices = nullptr;
    size_t sourceVertexCount = 0;
    const void* sourceIndices = nullptr;
    size_t sourceIndexCount = 0;
};
}
