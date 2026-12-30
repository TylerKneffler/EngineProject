#pragma once

#include "Core/Components/Animation/ControlRigBuilder.h"
#include <functional>
#include <glm/glm.hpp>

namespace Engine::Components { class ControlRig; class Sprite; }
// Rigs a character made of drawn layers: Sprites below the rig's object, named
// "Face", "Eye L", "Hair Front" and so on. The parts become the bones of a Model
// and Skeleton, so the Animation Editor and clips take them as they take any
// character; each part gets a SpriteWarp whose shapes the controls blend.
namespace Engine::Components::SpriteRigBuilder
{
struct Settings
{
    float degrees = 30.f;       // of the head at the end of its pad
    float roundness = .6f;      // 0: a flat card, 1: a ball
    // A sprite's size before its transform, when images cannot be loaded (an importer without a graphics device).
    std::function<glm::vec2(const Sprite&)> sizeOf;
};
using Result = ControlRigBuilder::Result;
// Puts all parts of the head below one object named "Head" that turns at the neck, for a
// control that tilts it. Before Build. Everything stays where it is, and in the same order.
Result GroupHead(ControlRig& rig, const Settings& settings = {});
// Bones, warps, parameters and a board: a pad that turns the head, its tilt, gaze,
// lids, brows, mouth, swinging hair and breath, for the parts that are there. Pupils are
// clipped to the white of their eye. Lips drawn apart open onto what is drawn inside the
// mouth. Keeps what the rig already has. The parts must stand as they were drawn.
Result Build(ControlRig& rig, const Settings& settings = {});
// Only makes the shapes of the turning head again, after a part moved or its
// SpriteWarp's Turn Depth changed.
Result RebuildTurn(ControlRig& rig, const Settings& settings = {});
}
