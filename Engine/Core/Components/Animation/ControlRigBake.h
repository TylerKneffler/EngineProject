#pragma once

#include "Core/Model/Animation/AnimationKeyReduction.h"
#include <cstddef>
#include <string>

namespace Engine::Components { class ControlRig; }
// Turns a clip's control rig keys into keys of the bones, morphs and IK switches
// they drive, for programs and characters without the rig.
namespace Engine::Components::ControlRigBake
{
struct Result
{
    bool done = false;
    size_t parameters = 0, bones = 0, morphs = 0, switches = 0, keys = 0;
    std::string message;
};
// The rig stands on a model at rest. The rig goes on adding what its parameters
// are worth at rest, and its drivers that watch bones go on working, so neither
// is baked. Keys within the reduction's errors are left out.
Result Bake(const ControlRig& rig, Engine::Model::AnimationClip& clip, float framesPerSecond,
    const Engine::Model::AnimationKeyReduction& reduction = {});
// The first part of it, for a clip that moves the controls of the character's own rig
// (AnimationClip::movesRigControls): keys on the bones that deform and those above them.
// The clip then moves the bones itself.
Result BakeOwnRig(const ControlRig& rig, Engine::Model::AnimationClip& clip, float framesPerSecond,
    const Engine::Model::AnimationKeyReduction& reduction = {});
}
