#pragma once
#include "Core/Model/Animation/HumanoidRig.h"
#include <cstddef>
#include <string>

namespace Engine::Components { class ControlRig; }
// Makes the usual controls for a character. Both functions keep what the rig
// already has under the same names, and read bone places from the current pose,
// so give them a model at rest. Without a mapping they detect the humanoid.
namespace Engine::Components::ControlRigBuilder
{
struct Result
{
    bool found = false;     // the model has what the controls need
    size_t added = 0;       // parameters and controls
    std::string message;
};
// A board beside the head with brows, lids, gaze, mouth and visemes from the
// model's morphs (ARKit, VRM/VRoid, Oculus, MMD and plain English names) or its
// eye and jaw bones, and a slider for every other morph.
Result BuildFace(ControlRig& rig, const Engine::Model::HumanoidRig::Mapping* mapping = nullptr);
// A shape on each main bone.
Result BuildBody(ControlRig& rig, const Engine::Model::HumanoidRig::Mapping* mapping = nullptr);
// A board beside each hand: a slider curls and straightens each finger, one all of
// them, and one spreads them. Finds the fingers below the hands by their names.
Result BuildHands(ControlRig& rig, const Engine::Model::HumanoidRig::Mapping* mapping = nullptr);
// Uses the character's own rig from a .controlrig file: its controls and collections
// (as panels), and its properties as parameters. The model stands at rest.
Result BuildFromFile(ControlRig& rig, const std::string& path);

enum class Side { None, Left, Right };
struct MorphName { std::string base; Side side = Side::None; };
// "eyeBlink_L", "Fcl_EYE_Close_R" and the like: letters without case and separators, and the side.
MorphName Split(const std::string& name);
}
