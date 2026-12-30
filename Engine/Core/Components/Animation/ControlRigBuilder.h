#pragma once
#include "Core/Model/Animation/HumanoidRig.h"
#include <cstddef>
#include <string>

namespace Engine::Components { class ControlRig; }
// What makes control rigs shares these: control sets (ControlSet.h), a character's own
// rig file, and characters made of drawn layers (SpriteRigBuilder.h).
namespace Engine::Components::ControlRigBuilder
{
struct Result
{
    bool found = false;     // the model has what the controls need
    size_t added = 0;       // parameters and controls
    std::string message;
};
// Uses the character's own rig from a .controlrig file: its controls and collections
// (as panels), and its properties as parameters. The model stands at rest.
Result BuildFromFile(ControlRig& rig, const std::string& path);

enum class Side { None, Left, Right };
struct MorphName { std::string base; Side side = Side::None; };
// "eyeBlink_L", "Fcl_EYE_Close_R" and the like: letters without case and separators, and the side.
MorphName Split(const std::string& name);
}
