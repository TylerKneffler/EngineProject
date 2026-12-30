#pragma once
#include "Core/Components/Animation/ControlRigBuilder.h"
#include "Core/Model/Animation/RigType.h"
#include "Core/Serialization/Json.h"
#include <memory>
#include <string>
#include <vector>

namespace Engine::Core { class Object; }

namespace Engine::Components { class ControlRig; }
// Control sets: assets (.controlset, JSON) that say which controls a kind of rig
// gets, so the ControlRig itself knows no faces, hands or tails. A set looks for
// bones and morphs by name, or by part of the body (RigType.h), and makes parameters,
// boards, shapes and drivers for those it finds. What it can hold: README.md,
// "Control sets". They lie in a folder ControlSets of the engine's or a project's
// assets; a project's file replaces the engine's of the same name.
namespace Engine::Components::ControlSets
{
using Result = ControlRigBuilder::Result;
using Mapping = Engine::Model::HumanoidRig::Mapping;
inline constexpr const char* Extension = ".controlset";
inline constexpr const char* Folder = "ControlSets";

struct Set
{
    std::string name, help, path;
    Engine::Serialization::JsonValue data;
};
using SetPointer = std::shared_ptr<const Set>;

// Null: it cannot be read, and the error says why.
SetPointer Load(const std::string& path, std::string& error);
// Those in the folders, by name. Files that changed are read again.
const std::vector<SetPointer>& All();
// By its name, whatever its case, or by the path of a file.
SetPointer Find(const std::string& nameOrPath, std::string& error);
// Those that find something in a model: the object with its Model component.
// Remembered until the scene's structure, the model's morphs or the sets change.
std::vector<SetPointer> Fitting(Engine::Core::Object& model, const Mapping* mapping = nullptr);
// What the model is, as the sets ask it: by its rig type or its bones. The parts are
// numbers of its nodes.
Engine::Model::RigTypes::Body BodyOf(const Engine::Core::Object& model, const Mapping* mapping = nullptr);
// Adds what the rig does not have under the same names. Reads bone places from the
// current pose, so give it a model at rest. Without a mapping it looks for a human body.
Result Add(ControlRig& rig, const Set& set, const Mapping* mapping = nullptr);
// The rig's own parameters, panels, controls, drivers and expressions as a set, for
// other models with bones and morphs of these names. In the project's folder; the path
// comes back. False: the error says why.
bool Save(const ControlRig& rig, const std::string& name, std::string& path, std::string& error);
}
