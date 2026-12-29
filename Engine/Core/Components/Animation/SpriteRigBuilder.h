#pragma once

#include "Core/Components/Animation/ControlRigBuilder.h"

namespace Engine::Components { class ControlRig; }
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
};
using Result = ControlRigBuilder::Result;
// Bones, warps, parameters and a board: a pad that turns the head, its tilt, gaze,
// lids, brows, mouth, swinging hair and breath, for the parts that are there. Keeps
// what the rig already has. The parts must stand as they were drawn.
Result Build(ControlRig& rig, const Settings& settings = {});
// Only makes the shapes of the turning head again, after a part moved or its
// SpriteWarp's Turn Depth changed.
Result RebuildTurn(ControlRig& rig, const Settings& settings = {});
}
