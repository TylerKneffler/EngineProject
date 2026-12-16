#pragma once

#include "Editor/Tools/AssetGeneratorRunner.h"

#include <string>
#include <vector>

// What can be baked in the open scene and how to start the bake, for
// Tools > Bake impostors (ImpostorBakeWindow) and `impostor bake`.
namespace Engine::Editor
{
class EditorState;

// A prefab the terrain's layers with Far impostors on place.
struct ImpostorTree
{
    std::string asset;                // "Assets/Prefabs/.../Tree.prefab"
    std::string folder, name;
    bool hasComponent = false;   // its root has an Impostor (Bake on)
    bool hasImpostor = false;    // that Impostor's prefab is baked
    bool selected = false;
    int viewCount = 0, viewSize = 0;
    std::string layoutLabel;
};

// An object of the scene with an Impostor component (Bake on).
struct ImpostorObject
{
    std::string objectName, baseName, problem;
    int views = 8, viewSize = 128, viewCount = 64;
    std::string layoutLabel;
    bool baked = false;
    bool selected = true;
    std::string job;   // its --jobs entry (JSON), empty when it cannot be baked
};

// Replaces both lists; `selected` survives for what was listed before. note:
// why there are no prefabs.
void ScanImpostors(EditorState& state, std::vector<ImpostorTree>& trees,
    std::vector<ImpostorObject>& objects, std::string& note);

// The run of tools/bake_octahedral_impostors.py for these prefabs and objects
// (ImpostorObject::job). False with the reason in error.
bool PrepareImpostorBake(const AssetGeneratorRunner& runner, const std::vector<std::string>& prefabs,
    const std::vector<std::string>& jobs, AssetGeneratorRunner::Generator& bake, std::string& error);
}
