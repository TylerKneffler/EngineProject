#pragma once
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>
#include <glm/vec3.hpp>

namespace Engine::Rendering
{
// Per-view memory of instanced texture-footprint results. Projecting every
// placement into the camera and each shadow cascade is the expensive part of
// texture demand; streaming reacts over many frames, so each instance chunk
// is re-projected every few frames (staggered) and its last result is
// re-submitted in between. Owned by the scene; used on the scene-owner thread.
struct TextureFootprintCache
{
    // Frames between re-projections of one chunk. 8 (was 4): texture
    // streaming reacts within ~130 ms at 60 fps, and the re-projection is a
    // measurable share of camera recording on the landscape.
    static constexpr uint64_t RefreshFrames = 8;

    // One placement source (an instance data block) under one draw state.
    // Its 512-placement chunks are slots of one entry: a lookup per source,
    // not per chunk (15k chunk lookups were ~3.6 ms a camera view in the
    // city, 2026-12-06).
    struct SourceKey
    {
        const void* instanceData = nullptr;
        uint64_t revision = 0;
        uint64_t draw = 0; // hash of the draw state the projection depends on
        bool operator==(const SourceKey& other) const
        {
            return instanceData == other.instanceData && revision == other.revision && draw == other.draw;
        }
    };
    struct SourceKeyHash
    {
        size_t operator()(const SourceKey& key) const
        {
            uint64_t hash = uint64_t(reinterpret_cast<uintptr_t>(key.instanceData)) * 0x9e3779b97f4a7c15ull;
            hash ^= (key.revision + 0x632be59bd9b4e019ull + (hash << 6) + (hash >> 2));
            hash ^= (key.draw + 0x9e3779b97f4a7c15ull + (hash << 6) + (hash >> 2));
            return size_t(hash ^ (hash >> 29));
        }
    };
    struct ChunkResult
    {
        float pixels = 0.f, coverage = 0.f;
        uint64_t due = 0, used = 0;
        // World bounds of the chunk's instances and their largest scale,
        // fixed for a key (instance revision and draw state are in it).
        bool boundsValid = false;
        glm::vec3 boundsMin{0.f}, boundsMax{0.f};
        float maxScale = 0.f;
        // The same per group of GroupInstances consecutive placements (a
        // near chunk projects distant groups as boxes, see Request).
        struct Group { glm::vec3 boundsMin{0.f}, boundsMax{0.f}; float maxScale = 0.f; };
        std::vector<Group> groups;
    };
    static constexpr size_t GroupInstances = 32;
    struct SourceEntry
    {
        uint64_t used = 0;
        // Per chunk (begin / 512); a result with used == 0 is new.
        std::vector<ChunkResult> chunks;
        // The source projected as one box (far blocks), and a draw's whole
        // demand combined (kept on the draw's stub instance data).
        ChunkResult whole, drawAggregate;
    };
    struct View
    {
        uint64_t frame = 0, lastRequest = 0;
        std::unordered_map<SourceKey, SourceEntry, SourceKeyHash> sources;
    };
    uint64_t requests = 0;
    std::unordered_map<uintptr_t, View> views;

    void Clear() { views.clear(); }
};
}
