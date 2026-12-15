#include "Core/Rendering/Visibility/MovingShadowCasters.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace Engine::Rendering
{
namespace
{
// Updates a caster stays listed after it stopped moving.
constexpr uint64_t kSettleUpdates = 60u;
// Movement (in texels of the cascade) that leaves the shadow as it is.
constexpr float kStillTexels = .25f;

float ClipScale(const glm::mat4& m, int row)
{
    return glm::length(glm::vec3(m[0][row], m[1][row], m[2][row]));
}
}

MovingShadowCasters::Box MovingShadowCasters::WorldBox(const Caster& caster)
{
    if (caster.worldBounds) return { caster.boundsMinimum, caster.boundsMaximum };
    const glm::vec3 centre(caster.world * glm::vec4((caster.boundsMinimum + caster.boundsMaximum) * .5f, 1.f));
    const glm::vec3 half = (caster.boundsMaximum - caster.boundsMinimum) * .5f;
    const glm::vec3 extent = glm::abs(glm::vec3(caster.world[0])) * half.x +
        glm::abs(glm::vec3(caster.world[1])) * half.y + glm::abs(glm::vec3(caster.world[2])) * half.z;
    return { centre - extent, centre + extent };
}

void MovingShadowCasters::Reset()
{
    m_slots.clear();
    m_movers.clear();
    m_everyFrame = false;
}

void MovingShadowCasters::BeginUpdate(uint32_t slotCount)
{
    ++m_update;
    if (m_slots.size() < slotCount) m_slots.resize(slotCount);
}

void MovingShadowCasters::Observe(const Caster& caster, std::vector<Caster>& changed)
{
    if (caster.slot >= m_slots.size()) return;
    Slot& slot = m_slots[caster.slot];
    slot.seen = m_update;
    if (slot.object != caster.object)
    {
        // New here (streamed in): the cascade content check draws it.
        slot.object = caster.object;
        slot.world = caster.world;
        slot.pose = caster.pose;
        slot.box = WorldBox(caster);
        if (caster.mode == ShadowUpdateMode::EveryFrame || slot.mover >= 0) changed.push_back(caster);
        return;
    }
    const bool moved = slot.pose != caster.pose ||
        std::memcmp(&slot.world, &caster.world, sizeof(glm::mat4)) != 0;
    if (moved || slot.mover >= 0 || caster.mode == ShadowUpdateMode::EveryFrame)
        changed.push_back(caster);
}

void MovingShadowCasters::Apply(const std::vector<Caster>& changed)
{
    for (const Caster& caster : changed)
    {
        Slot& slot = m_slots[caster.slot];
        const bool moved = slot.pose != caster.pose ||
            std::memcmp(&slot.world, &caster.world, sizeof(glm::mat4)) != 0;
        // A listed slot another object has taken since starts over.
        if (slot.mover >= 0 && m_movers[size_t(slot.mover)].current.object != caster.object)
        {
            m_movers[size_t(slot.mover)].current.mode = ShadowUpdateMode::Cached;
            m_movers[size_t(slot.mover)].slot = UINT32_MAX;
            slot.mover = -1;
        }
        const Box box = WorldBox(caster);
        if (caster.mode != ShadowUpdateMode::Cached)
        {
            if (slot.mover < 0)
            {
                slot.mover = int32_t(m_movers.size());
                Mover mover;
                mover.slot = caster.slot;
                mover.changed = m_update;
                // Still until now: every tile shows it where it was.
                for (Drawn& drawn : mover.drawn) drawn = { slot.world, slot.pose, slot.box, slot.box, m_update };
                m_movers.push_back(mover);
            }
            Mover& mover = m_movers[size_t(slot.mover)];
            mover.current = caster;
            mover.box = box;
            if (moved) mover.changed = m_update;
        }
        else if (slot.mover >= 0)
        {
            m_movers[size_t(slot.mover)].slot = UINT32_MAX;
            slot.mover = -1;
        }
        slot.world = caster.world;
        slot.pose = caster.pose;
        slot.box = box;
    }
}

void MovingShadowCasters::EndUpdate()
{
    m_everyFrame = false;
    size_t kept = 0;
    for (size_t index = 0; index < m_movers.size(); ++index)
    {
        Mover& mover = m_movers[index];
        if (mover.slot == UINT32_MAX) continue;
        Slot& slot = m_slots[mover.slot];
        const bool everyFrame = mover.current.mode == ShadowUpdateMode::EveryFrame;
        // Gone or hidden: the cascade content check removes its shadow.
        const bool gone = slot.seen != m_update;
        if (gone || (!everyFrame && m_update - mover.changed > kSettleUpdates))
        {
            if (gone) slot.object = nullptr;
            slot.mover = -1;
            continue;
        }
        m_everyFrame |= everyFrame;
        slot.mover = int32_t(kept);
        if (kept != index) m_movers[kept] = mover;
        ++kept;
    }
    m_movers.resize(kept);
}

void MovingShadowCasters::CascadeDrawn(uint32_t cascade)
{
    for (Mover& mover : m_movers)
        mover.drawn[cascade] = { mover.current.world, mover.current.pose, mover.box,
            mover.drawn[cascade].box, m_update };
}

bool MovingShadowCasters::TakeRegion(uint32_t cascade, const glm::mat4& viewProjection,
    uint32_t tileResolution, const glm::vec3& cameraPosition, bool automaticDue,
    glm::uvec4& rectangle, float minimumCameraDistance)
{
    const int size = int(tileResolution);
    // Texel rectangle of a world box, one texel wider; clamped to the tile.
    const auto project = [&](const Box& box)
    {
        const glm::vec3 half = (box.maximum - box.minimum) * .5f;
        const glm::vec4 p = viewProjection * glm::vec4((box.minimum + box.maximum) * .5f, 1.f);
        const auto extent = [&](int row)
        {
            return std::abs(viewProjection[0][row]) * half.x + std::abs(viewProjection[1][row]) * half.y +
                std::abs(viewProjection[2][row]) * half.z;
        };
        const auto texel = [&](float uv, int margin)
        {
            const float value = std::clamp(uv, -1.f, 2.f) * float(size);
            return std::clamp(int(margin < 0 ? std::floor(value) : std::ceil(value)) + margin, 0, size);
        };
        const float ex = extent(0), ey = extent(1);
        return glm::ivec4(texel((p.x - ex) * .5f + .5f, -1), texel(.5f - (p.y + ey) * .5f, -1),
            texel((p.x + ex) * .5f + .5f, 1), texel(.5f - (p.y - ey) * .5f, 1));
    };
    const auto empty = [](const glm::ivec4& r) { return r.x >= r.z || r.y >= r.w; };
    const auto joined = [&](const glm::ivec4& a, const glm::ivec4& b)
    {
        if (empty(a)) return b;
        if (empty(b)) return a;
        return glm::ivec4(std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.z, b.z), std::max(a.w, b.w));
    };
    const auto area = [](const glm::ivec4& r) { return int64_t(r.z - r.x) * int64_t(r.w - r.y); };
    const float texelsPerMetre = std::max(ClipScale(viewProjection, 0), ClipScale(viewProjection, 1)) *
        .5f * float(size);

    struct Candidate { float priority; uint32_t mover; glm::ivec4 need; };
    std::vector<Candidate> waiting;
    std::vector<Candidate> candidates;
    for (uint32_t index = 0; index < uint32_t(m_movers.size()); ++index)
    {
        Mover& mover = m_movers[index];
        Drawn& drawn = mover.drawn[cascade];
        const bool everyFrame = mover.current.mode == ShadowUpdateMode::EveryFrame;
        const glm::vec3 centre = (mover.box.minimum + mover.box.maximum) * .5f;
        const float radius = glm::length(mover.box.maximum - mover.box.minimum) * .5f;
        const float distance = glm::length(centre - cameraPosition);
        if (distance + radius < minimumCameraDistance) continue;
        if (!everyFrame && drawn.pose == mover.current.pose)
        {
            // The furthest any corner of its box moved.
            const glm::mat4 delta = mover.current.world - drawn.world;
            const glm::vec3 half = (mover.current.boundsMaximum - mover.current.boundsMinimum) * .5f;
            const glm::vec3 middle = (mover.current.boundsMaximum + mover.current.boundsMinimum) * .5f;
            const float moved = mover.current.worldBounds ? glm::length(glm::vec3(delta[3]))
                : glm::length(glm::vec3(delta * glm::vec4(middle, 1.f))) +
                    glm::length(glm::vec3(delta[0])) * half.x + glm::length(glm::vec3(delta[1])) * half.y +
                    glm::length(glm::vec3(delta[2])) * half.z;
            if (moved * texelsPerMetre < kStillTexels) continue;
        }
        const glm::ivec4 need = joined(project(drawn.box), project(mover.box));
        if (empty(need))
        {
            drawn = { mover.current.world, mover.current.pose, mover.box, drawn.previous, m_update };
            continue;
        }
        const Candidate candidate{ float(m_update - drawn.update + 1u) / (1.f + distance), index, need };
        waiting.push_back(candidate);
        if (everyFrame || automaticDue) candidates.push_back(candidate);
    }
    if (candidates.empty()) return false;
    std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b)
        { return a.priority != b.priority ? a.priority > b.priority : a.mover < b.mover; });
    glm::ivec4 chosen = candidates.front().need;
    const int64_t budget = int64_t(size) * size / 4;
    for (const Candidate& candidate : candidates)
    {
        const glm::ivec4 grown = joined(chosen, candidate.need);
        if (area(grown) <= budget || area(grown) == area(chosen)) chosen = grown;
    }
    for (const Candidate& candidate : waiting)
    {
        Mover& mover = m_movers[candidate.mover];
        Drawn& drawn = mover.drawn[cascade];
        const glm::ivec4& need = candidate.need;
        if (need.x >= chosen.x && need.y >= chosen.y && need.z <= chosen.z && need.w <= chosen.w)
            drawn = { mover.current.world, mover.current.pose, mover.box, drawn.previous, m_update };
        else if (need.x < chosen.z && need.z > chosen.x && need.y < chosen.w && need.w > chosen.y)
        {
            // Partly inside: the tile now also shows a piece of it where it is.
            drawn.box.minimum = glm::min(drawn.box.minimum, mover.box.minimum);
            drawn.box.maximum = glm::max(drawn.box.maximum, mover.box.maximum);
        }
    }
    rectangle = glm::uvec4(chosen);
    return true;
}

glm::vec4 MovingShadowCasters::FadeExclusion(uint32_t cascade, const glm::mat4& viewProjection,
    uint32_t tileResolution, const glm::vec3& cameraPosition) const
{
    // Covers the shadow filter around the receiver's texel.
    constexpr float kFilterTexels = 8.f;
    const float margin = kFilterTexels * 2.f / float(std::max(1u, tileResolution));
    std::vector<std::pair<float, glm::vec4>> parts;
    for (const Mover& mover : m_movers)
    {
        const Drawn& drawn = mover.drawn[cascade];
        glm::vec2 low(1.e9f), high(-1.e9f);
        for (const Box* box : { &drawn.box, &drawn.previous })
        {
            const glm::vec3 half = (box->maximum - box->minimum) * .5f;
            const glm::vec4 p = viewProjection * glm::vec4((box->minimum + box->maximum) * .5f, 1.f);
            for (int row = 0; row < 2; ++row)
            {
                const float extent = margin + std::abs(viewProjection[0][row]) * half.x +
                    std::abs(viewProjection[1][row]) * half.y + std::abs(viewProjection[2][row]) * half.z;
                low[row] = std::min(low[row], p[row] - extent);
                high[row] = std::max(high[row], p[row] + extent);
            }
        }
        low = glm::max(low, glm::vec2(-1.f));
        high = glm::min(high, glm::vec2(1.f));
        if (low.x >= high.x || low.y >= high.y) continue;
        parts.emplace_back(glm::length((mover.box.minimum + mover.box.maximum) * .5f - cameraPosition),
            glm::vec4(low, high));
    }
    if (parts.empty()) return glm::vec4(0.f);
    std::sort(parts.begin(), parts.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    glm::vec4 chosen = parts.front().second;
    for (const auto& [distance, part] : parts)
    {
        const glm::vec4 grown(glm::min(glm::vec2(chosen), glm::vec2(part)),
            glm::max(glm::vec2(chosen.z, chosen.w), glm::vec2(part.z, part.w)));
        // The tile is 2 x 2 in clip space.
        if ((grown.z - grown.x) * (grown.w - grown.y) <= 1.f) chosen = grown;
    }
    return chosen;
}

uint32_t MovingShadowCasters::PackExclusion(const glm::vec4& exclusion)
{
    if (exclusion.x >= exclusion.z || exclusion.y >= exclusion.w) return 0u;
    const auto side = [](float clip, bool up)
    {
        const float cell = (std::clamp(clip, -1.f, 1.f) * .5f + .5f) * 63.f;
        return uint32_t(up ? std::ceil(cell) : std::floor(cell));
    };
    return side(exclusion.x, false) | side(exclusion.y, false) << 6u |
        side(exclusion.z, true) << 12u | side(exclusion.w, true) << 18u;
}

bool MovingShadowCasters::MovesIn(const glm::mat4& viewProjection) const
{
    for (const Mover& mover : m_movers)
    {
        const glm::vec3 half = (mover.box.maximum - mover.box.minimum) * .5f;
        const glm::vec4 p = viewProjection * glm::vec4((mover.box.minimum + mover.box.maximum) * .5f, 1.f);
        bool inside = true;
        for (int row = 0; row < 2; ++row)
            inside = inside && std::abs(p[row]) <= 1.f + std::abs(viewProjection[0][row]) * half.x +
                std::abs(viewProjection[1][row]) * half.y + std::abs(viewProjection[2][row]) * half.z;
        if (inside) return true;
    }
    return false;
}
}
