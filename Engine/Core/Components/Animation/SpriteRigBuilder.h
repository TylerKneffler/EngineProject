#pragma once

#include "Core/Components/Animation/ControlRigBuilder.h"
#include <functional>
#include <glm/glm.hpp>

namespace Engine::Components { class ControlRig; class Sprite; }
// Rigs a character made of drawn layers: Sprites below the rig's object, named
// "Face", "Eye L", "Hair Front" and so on. The parts become the bones of a Model
// and Skeleton, so the Animation Editor and clips take them as they take any
// character; each part gets a SpriteWarp whose shapes the controls blend.
// How far the head turns and how the parts stand off it is in the LayeredCharacter
// component beside the rig, which Build adds.
namespace Engine::Components::SpriteRigBuilder
{
// A sprite's size before its transform, for when images cannot be loaded (an importer without a graphics device).
using SizeOf = std::function<glm::vec2(const Sprite&)>;
using Result = ControlRigBuilder::Result;
// Puts all parts of the head below one object named "Head" that turns at the neck, for a
// control that tilts it. Before Build. Everything stays where it is, and in the same order.
Result GroupHead(ControlRig& rig, const SizeOf& sizeOf = {});
// Bones, warps, parameters and a board: a pad that turns the head, its tilt, gaze,
// lids, brows, mouth, swinging hair and breath, for the parts that are there. Pupils are
// clipped to the white of their eye. Lips drawn apart open onto what is drawn inside the
// mouth. Keeps what the rig already has. The parts must stand as they were drawn.
Result Build(ControlRig& rig, const SizeOf& sizeOf = {});
// Only makes the shapes of the turning head again, after a part moved or its
// depth in the LayeredCharacter changed.
Result RebuildTurn(ControlRig& rig, const SizeOf& sizeOf = {});
}
