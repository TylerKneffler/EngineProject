#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <glm/glm.hpp>

namespace Engine::Rendering
{
// Cross-fade between a streamed cell's own objects (near) and the far
// far tree blocks that drew it before (TerrainManager::UpdateFarObjects,
// .md/todo.md F5). A cell's handover progress p runs 0 -> 1 over
// SceneSettings::lodTransitionSeconds once its trees are ready: near
// placements in that cell dissolve in over the far trees, which then
// dissolve out (Object.hlsl HandoverProgress, ApplyGeometryFade). Published
// once per update by the terrain manager for its scene; draws whose mesh has
// a handoverRole carry it in ObjectGPUData (viewTextureParams.yzw,
// handoverCells).
//
// A grid, not a list: Radius cells either side of the camera's cell, every
// cell that can be mid-handover (they are all within the loaded radius plus
// the unload margin). A list of 12, then 24, overflowed when flying (61
// cells wanted at 250 m/s): a dropped cell's near objects jumped to fully
// shown and back, so trees and bushes disappeared and reappeared.
struct CellHandover
{
    static constexpr int Radius = 5;
    static constexpr int Side = 2 * Radius + 1;              // 11 x 11 cells: 121 x 3 bits = 363 of 384
    static constexpr uint32_t Unlisted = 7u;                 // 3 bits per cell
    const void* scene = nullptr;
    // World x, z of the camera cell's corner, and 1 / cell span (square cells).
    glm::vec3 grid{0.f};
    // 3 bits per cell, row-major from (-Radius, -Radius), packed bit after
    // bit across the 12 uints (a cell may straddle two; Object.hlsl
    // HandoverProgress reads it the same way): 7 not listed (near placements
    // fully shown, p = 1; far ones too, p = 0), else p * 6 (the screen dither
    // and TAA smooth the seven steps). Ten cells per uint held only 120 of
    // the 121: the +x +z corner cell was written past the array and read
    // from the next field of the object record, so whatever stood there hid
    // that cell's far trees and bushes on some frames (2026-11-29).
    std::array<glm::uvec4, 3> cells{};
    static_assert(Side * Side * 3 <= 3 * 4 * 32, "the grid fits the record's 384 bits");

    static CellHandover& Get()
    {
        static CellHandover handover;
        return handover;
    }
    void Clear() { for (auto& v : cells) v = glm::uvec4(0xffffffffu); }
    uint32_t& Word(uint32_t word) { return cells[word / 4][word % 4]; }
    uint32_t Word(uint32_t word) const { return cells[word / 4][word % 4]; }
    // The value at grid index (dz + Radius) * Side + dx + Radius.
    uint32_t Value(uint32_t index) const
    {
        const uint32_t bit = index * 3u, word = bit / 32u, shift = bit % 32u;
        uint32_t value = Word(word) >> shift;
        if (shift > 29u) value |= Word(word + 1u) << (32u - shift);
        return value & 7u;
    }
    // False when the cell lies outside the grid.
    bool Set(int dx, int dz, float progress)
    {
        if (std::abs(dx) > Radius || std::abs(dz) > Radius) return false;
        const uint32_t index = static_cast<uint32_t>((dz + Radius) * Side + dx + Radius);
        const uint32_t value = static_cast<uint32_t>(std::lround(std::clamp(progress, 0.f, 1.f) * 6.f));
        const uint32_t bit = index * 3u, word = bit / 32u, shift = bit % 32u;
        Word(word) = (Word(word) & ~(7u << shift)) | (value << shift);
        if (shift > 29u)
        {
            const uint32_t high = 32u - shift;   // bits already written in the low word
            Word(word + 1u) = (Word(word + 1u) & ~(7u >> high)) | (value >> high);
        }
        return true;
    }
};
}
