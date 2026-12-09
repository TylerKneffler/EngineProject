#pragma once

#include "Core/Rendering/SceneRenderer/Frame/SceneRendererDrawPreparation.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <unordered_map>

namespace Engine::Rendering
{
// Retained camera draw records (render phase 5, SceneRendering.cpp).
//
// A camera draw's record is ~2.5 KB: material values and textures, pipeline,
// geometry, plus the view's constants (matrices, shadows, fog, wind). Most
// objects change none of their own inputs from one frame to the next, yet
// the record was rebuilt from scratch for every draw every frame (material
// cache lookups, record zeroing, geometry and pipeline resolution).
//
// A retained record keeps last frame's finished record of an ordinary mesh
// draw. While its object-side inputs (the signature below) are unchanged, the
// next frame copies it and rewrites only the per-frame and per-view fields
// (SceneRendering.cpp, applyRetainedFrameState); anything else rebuilds it.
// Nothing is approximated: a retained record equals a rebuilt one, which
// ENGINE_RETAINED_DRAWS_VERIFY=1 checks byte for byte on every hit.
// ENGINE_RETAINED_DRAWS=0 turns the cache off (A/B).
//
// Only camera passes without portal views, editor visuals, wireframe or the
// performance heat map use it; sprites, terrain, skinned, morphing, posed,
// warped, previewed, light-probed and baked-lit draws always rebuild.
struct RetainedDrawKey
{
    const void* object = nullptr;
    const void* mesh = nullptr;
    const void* material = nullptr;
    bool operator==(const RetainedDrawKey& other) const
    {
        return object == other.object && mesh == other.mesh && material == other.material;
    }
};

struct RetainedDrawKeyHash
{
    size_t operator()(const RetainedDrawKey& key) const
    {
        uint64_t h = reinterpret_cast<uintptr_t>(key.object) * 0x9E3779B97F4A7C15ull;
        h ^= reinterpret_cast<uintptr_t>(key.mesh) + 0x632BE59BD9B4E019ull + (h << 6) + (h >> 2);
        h ^= reinterpret_cast<uintptr_t>(key.material) + 0x85EBCA77C2B2AE63ull + (h << 6) + (h >> 2);
        return static_cast<size_t>(h ^ (h >> 29));
    }
};

// Everything the retained part of a record was built from. Compared as raw
// bytes: built zeroed, field by field.
struct RetainedDrawSignature
{
    uint64_t materialRevision = 0;
    const void* lightingBand = nullptr;
    const void* spatialManipulator = nullptr;
    // The material's texture fields, resolved to their current GPU textures
    // (texture streaming swaps them).
    std::array<const void*, 9> textures{};
    uint32_t flags = 0;   // lighting policy switches, blended
    uint32_t padding = 0;

    bool operator==(const RetainedDrawSignature& other) const
    {
        return std::memcmp(this, &other, sizeof(*this)) == 0;
    }
};

struct RetainedDraw
{
    PreparedDraw draw{};
    RetainedDrawSignature signature{};
    uint64_t lastPass = 0;
    uint8_t alphaMode = 0;
    bool valid = false;
};

// Scene- and view-wide inputs of the retained part (ambient colour, sky
// lighting, shadow and unlit modes, shared textures and buffers). A change
// drops every record of the view.
using RetainedViewSignature = std::array<uint64_t, 16>;

struct RetainedDrawView
{
    RetainedViewSignature signature{};
    std::unordered_map<RetainedDrawKey, RetainedDraw, RetainedDrawKeyHash> draws;
    // Camera passes of this view so far; a record is reused only by the pass
    // right after the one that last drew it.
    uint64_t pass = 0;
    size_t hits = 0, misses = 0, mismatches = 0;
};

struct RetainedDrawCache
{
    // Camera passes record one at a time; a pass that finds the cache busy
    // simply rebuilds its records.
    std::mutex mutex;
    std::unordered_map<const void*, RetainedDrawView> views;   // by camera
};
}
