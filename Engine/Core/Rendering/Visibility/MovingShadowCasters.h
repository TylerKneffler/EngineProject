#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <glm/glm.hpp>
#include <vector>

namespace Engine::Rendering
{
// When a caster's sun shadow is redrawn in the cached cascades
// (Mesh::shadowUpdates).
enum class ShadowUpdateMode : int
{
    // While it moves, as often as the project's movingRefreshFrames.
    Automatic = 0,
    // Every frame, moving or not (animation the CPU cannot see: shaders).
    EveryFrame = 1,
    // Only when its cascade is redrawn for another reason.
    Cached = 2
};

// The shadow casters that moved since each cached cascade was drawn, and the
// part of the cascade's tile their shadows cover (where they were drawn and
// where they are now). Only that rectangle is redrawn, so a moving object's
// shadow keeps up without the cost of the whole cascade. Still casters cost
// one matrix comparison each.
class MovingShadowCasters
{
public:
    static constexpr uint32_t kCascades = 4u;

    struct Caster
    {
        uint32_t slot = 0;              // stable per object and level
        const void* object = nullptr;   // identity: a slot may be reused
        ShadowUpdateMode mode = ShadowUpdateMode::Automatic;
        glm::mat4 world{ 1.f };
        glm::vec3 boundsMinimum{ 0.f }, boundsMaximum{ 0.f };
        // Skinned: a signature of the pose, with the bounds in world space.
        uint64_t pose = 0;
        bool worldBounds = false;
    };

    void Reset();

    // One walk's results: Observe may run on several threads, each with its
    // own list and no slot twice; Apply takes the lists afterwards.
    void BeginUpdate(uint32_t slotCount);
    void Observe(const Caster& caster, std::vector<Caster>& changed);
    void Apply(const std::vector<Caster>& changed);
    void EndUpdate();

    bool HasEveryFrame() const { return m_everyFrame; }

    // The whole tile was (is being) drawn with the casters as last updated.
    void CascadeDrawn(uint32_t cascade);

    // The rectangle {x0, y0, x1, y1} (texels of the tile, row 0 at the top)
    // to redraw in a tile drawn with viewProjection, false when its moving
    // shadows are up to date. The longest-waiting, nearest caster is always
    // included; others join while the rectangle stays within a quarter of
    // the tile and are otherwise picked up by a later call. The casters
    // inside the rectangle count as drawn. automaticDue: also casters in
    // Automatic mode, not only EveryFrame ones.
    bool TakeRegion(uint32_t cascade, const glm::mat4& viewProjection, uint32_t tileResolution,
        const glm::vec3& cameraPosition, bool automaticDue, glm::uvec4& rectangle,
        float minimumCameraDistance = 0.f);

    // While a cascade fades from its previous image: the part of the tile
    // (clip space: x0, y0, x1, y1, a few texels wider) where moving casters'
    // shadows are, or were in that image, so the fade leaves them out and no
    // second, still shadow shows. Nearest casters first, up to a quarter of
    // the tile; {0} when there are none.
    glm::vec4 FadeExclusion(uint32_t cascade, const glm::mat4& viewProjection, uint32_t tileResolution,
        const glm::vec3& cameraPosition) const;
    // The same rounded outwards to 1/63 of the tile, 6 bits a side (exact as
    // a float): ObjectGPUData::shadowRefreshBlend w. 0 for an empty one.
    static uint32_t PackExclusion(const glm::vec4& exclusion);

    // A caster whose shadow falls in the tile moved within the last updates.
    bool MovesIn(const glm::mat4& viewProjection) const;

    size_t MovingCount() const { return m_movers.size(); }

private:
    struct Box { glm::vec3 minimum{ 0.f }, maximum{ 0.f }; };
    struct Drawn
    {
        glm::mat4 world{ 1.f };
        uint64_t pose = 0;
        // World box of everything of it the tile may still show.
        Box box;
        // The same for the image drawn before the last whole redraw.
        Box previous;
        uint64_t update = 0;
    };
    struct Slot
    {
        const void* object = nullptr;
        glm::mat4 world{ 1.f };
        uint64_t pose = 0;
        Box box;
        uint64_t seen = 0;
        int32_t mover = -1;
    };
    struct Mover
    {
        uint32_t slot = 0;
        Caster current;
        Box box;
        uint64_t changed = 0;           // update it last moved in
        std::array<Drawn, kCascades> drawn{};
    };
    static Box WorldBox(const Caster& caster);

    std::vector<Slot> m_slots;
    std::vector<Mover> m_movers;
    uint64_t m_update = 0;
    bool m_everyFrame = false;
};
}
