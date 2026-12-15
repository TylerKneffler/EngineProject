// Moving shadow casters: which part of a cached cascade's tile is redrawn for
// casters that moved, and the Mesh "Shadow Updates" property round trip.
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Rendering/Visibility/MovingShadowCasters.h"

#include <glm/ext/matrix_transform.hpp>

#include <cstdio>
#include <cstdlib>

using Engine::Rendering::MovingShadowCasters;
using Engine::Rendering::ShadowUpdateMode;

namespace
{
void Require(bool value, const char* what)
{
    if (value) return;
    std::fprintf(stderr, "MovingShadowCastersTests failed: %s\n", what);
    std::abort();
}

constexpr uint32_t kTile = 1000u;
int objects[4];

// A light straight above: x/y of the world are x/y of the tile, 100 m wide
// (10 texels per metre).
const glm::mat4 kView = glm::scale(glm::mat4(1.f), glm::vec3(1.f / 50.f, 1.f / 50.f, 1.f / 100.f));

MovingShadowCasters::Caster At(uint32_t slot, float x, float y, ShadowUpdateMode mode = ShadowUpdateMode::Automatic)
{
    MovingShadowCasters::Caster c;
    c.slot = slot; c.object = &objects[slot]; c.mode = mode;
    c.world = glm::translate(glm::mat4(1.f), glm::vec3(x, y, 0.f));
    c.boundsMinimum = glm::vec3(-1.f); c.boundsMaximum = glm::vec3(1.f);
    return c;
}

void Update(MovingShadowCasters& casters, std::initializer_list<MovingShadowCasters::Caster> list)
{
    std::vector<MovingShadowCasters::Caster> changed;
    casters.BeginUpdate(4);
    for (const auto& c : list) casters.Observe(c, changed);
    casters.Apply(changed);
    casters.EndUpdate();
}

bool Covers(const glm::uvec4& r, float x, float y)
{
    const float px = (x / 100.f + .5f) * kTile, py = (.5f - y / 100.f) * kTile;
    return r.x <= px - 10.f && r.z >= px + 10.f && r.y <= py - 10.f && r.w >= py + 10.f;
}
}

int main()
{
    const glm::vec3 camera(0.f);
    glm::uvec4 rect{};
    {
        MovingShadowCasters casters;
        Update(casters, { At(0, 0, 0), At(1, 20, 0) });
        casters.CascadeDrawn(1);
        Update(casters, { At(0, 0, 0), At(1, 20, 0) });
        Require(casters.MovingCount() == 0 && !casters.TakeRegion(1, kView, kTile, camera, true, rect), "still casters redraw nothing");

        Update(casters, { At(0, 0, 0), At(1, 23, 0) });
        Require(!casters.TakeRegion(1, kView, kTile, camera, false, rect), "automatic waits until due");
        Require(casters.TakeRegion(1, kView, kTile, camera, true, rect), "moved caster redraws");
        Require(Covers(rect, 20, 0) && Covers(rect, 23, 0), "old and new position covered");
        Require(!Covers(rect, 0, 0) && rect.z - rect.x < 80u, "only the moved caster's part");
        Require(!casters.TakeRegion(1, kView, kTile, camera, true, rect), "up to date after the redraw");
        Require(casters.TakeRegion(2, kView, kTile, camera, true, rect), "other cascades keep their own state");
        Require(casters.MovesIn(kView), "moving in the tile");

        Update(casters, { At(0, 0, 0), At(1, 23.01f, 0) });
        Require(!casters.TakeRegion(1, kView, kTile, camera, true, rect), "less than a quarter texel stays");
        for (int i = 0; i < 70; ++i) Update(casters, { At(0, 0, 0), At(1, 23.01f, 0) });
        Require(casters.MovingCount() == 0 && !casters.MovesIn(kView), "stopped casters are dropped");
    }
    {
        // A fade from the previous image leaves out where the caster was
        // in it and where it is now, however often it moves meanwhile.
        MovingShadowCasters casters;
        Update(casters, { At(0, 0, 0), At(1, -30, 0) }); casters.CascadeDrawn(1);
        Require(casters.FadeExclusion(1, kView, kTile, camera) == glm::vec4(0.f), "nothing moving fades everywhere");
        Update(casters, { At(0, 2, 0), At(1, -30, 0) });
        casters.CascadeDrawn(1); // the fade starts; the previous image has it at 0
        for (float x : { 4.f, 6.f })
        {
            Update(casters, { At(0, x, 0), At(1, -30, 0) });
            Require(casters.TakeRegion(1, kView, kTile, camera, true, rect), "still followed while fading");
            const glm::vec4 r = casters.FadeExclusion(1, kView, kTile, camera);
            Require(r.x < -1.f / 50.f && r.z > (x + 1.f) / 50.f && r.y < -1.f / 50.f && r.w > 1.f / 50.f, "old and new shadow left out");
            Require(r.x > -20.f / 50.f && r.z < 20.f / 50.f, "the rest of the tile fades");
        }
    }
    {
        Require(MovingShadowCasters::PackExclusion(glm::vec4(0.f)) == 0u, "empty exclusion");
        const glm::vec4 r(-.41f, -.2f, .13f, .97f);
        const uint32_t packed = MovingShadowCasters::PackExclusion(r);
        Require(packed < (1u << 24) && uint32_t(float(packed)) == packed, "exact as a float");
        for (int side = 0; side < 4; ++side)
        {
            const float value = float((packed >> (6 * side)) & 63u) / 63.f * 2.f - 1.f;
            Require(side < 2 ? value <= r[side] && value > r[side] - .04f : value >= r[side] && value < r[side] + .04f,
                "rounded outwards by less than a cell");
        }
    }
    {
        // Rotation in place (the case that was missed).
        MovingShadowCasters casters;
        auto c = At(0, 5, 5);
        Update(casters, { c }); casters.CascadeDrawn(1);
        c.world = glm::rotate(c.world, .05f, glm::vec3(0, 0, 1));
        Update(casters, { c });
        Require(casters.TakeRegion(1, kView, kTile, camera, true, rect) && Covers(rect, 5, 5), "rotation redraws");
    }
    {
        // Two casters too far apart for one rectangle: both get their turn,
        // and no piece of either stays behind.
        MovingShadowCasters casters;
        Update(casters, { At(0, -40, -40), At(1, 40, 40) }); casters.CascadeDrawn(1);
        Update(casters, { At(0, -38, -40), At(1, 38, 40) });
        bool first = false, second = false;
        for (int i = 0; i < 2; ++i)
        {
            Require(casters.TakeRegion(1, kView, kTile, camera, true, rect), "a caster waits");
            first |= Covers(rect, -40, -40) && Covers(rect, -38, -40);
            second |= Covers(rect, 40, 40) && Covers(rect, 38, 40);
        }
        Require(first && second, "both redrawn in turn");
        Require(!casters.TakeRegion(1, kView, kTile, camera, true, rect), "none left");
    }
    {
        MovingShadowCasters casters;
        Update(casters, { At(0, 0, 0, ShadowUpdateMode::EveryFrame), At(1, 20, 0, ShadowUpdateMode::Cached) });
        casters.CascadeDrawn(1);
        Update(casters, { At(0, 0, 0, ShadowUpdateMode::EveryFrame), At(1, 30, 0, ShadowUpdateMode::Cached) });
        for (int i = 0; i < 3; ++i)
            Require(casters.TakeRegion(1, kView, kTile, camera, false, rect) && Covers(rect, 0, 0) && !Covers(rect, 30, 0),
                "every frame always, cached never");
        // Removed object; its slot taken by another.
        Update(casters, {});
        Require(casters.MovingCount() == 0 && !casters.HasEveryFrame(), "removed caster dropped");
        auto other = At(0, 10, 0); other.object = &objects[3];
        Update(casters, { other });
        Require(casters.MovingCount() == 0, "a new object in the slot has not moved");
    }
    {
        Engine::Components::Mesh source, copy, plain;
        source.shadowUpdates = 1;
        copy.Deserialize(source.Serialize());
        Require(copy.shadowUpdates == 1, "Mesh::shadowUpdates round trip");
        copy.Deserialize(plain.Serialize());
        Require(copy.shadowUpdates == 0, "Mesh::shadowUpdates default");
    }
    std::puts("MovingShadowCastersTests passed");
    return 0;
}
