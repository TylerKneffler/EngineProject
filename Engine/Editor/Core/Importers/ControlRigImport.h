#pragma once
#include "Core/Model/Animation/AnimationClip.h"
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace Engine::Core { class Object; }
namespace Engine::Components { class ControlRig; }
namespace Engine::Editor
{
// The character's own rig beside a model: Hero.controlrig for Hero.glb, written by
// tools/blender/export_control_rig.py.
class ControlRigImport
{
public:
    // Ends the name of a clip whose keys are on the controls.
    static constexpr const char* Suffix = " (controls)";
    static std::optional<std::filesystem::path> Beside(const std::filesystem::path& model);
    // Copies the file beside the imported model and builds the ControlRig on its root.
    // The file's clips, whose keys are on the controls, go to its AnimationManager as
    // "Walk (controls)", beside the baked ones of the model. Where bones skew, which model files cannot
    // hold, the model's own clip gets the bones' motion from the engine's bake of those.
    // What to tell the user, or empty: the model has no such file.
    static std::string Add(Engine::Core::Object& root, const std::filesystem::path& model, const std::filesystem::path& folder);
    // The clips in a file, for a rig that was built from it.
    static std::vector<Engine::Model::AnimationClip> Clips(const Engine::Components::ControlRig& rig, const std::filesystem::path& file);
    // Into a folder of the project, over an older one of the same model. The path in it.
    static std::filesystem::path Copy(const std::filesystem::path& file, const std::filesystem::path& folder);
};
}
