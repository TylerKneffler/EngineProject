#pragma once

#include "Editor/Tools/Bake/ImpostorBaker.h"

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
    Bake::ImpostorJob job;   // without parts when it cannot be baked
};

// Replaces both lists; `selected` survives for what was listed before. note:
// why there are no prefabs.
void ScanImpostors(EditorState& state, std::vector<ImpostorTree>& trees,
    std::vector<ImpostorObject>& objects, std::string& note);

// Bakes these prefabs and objects (ImpostorObject::job) as the editor's
// AssetBake. False with the reason in error.
bool StartImpostorBake(EditorState& state, std::vector<std::string> prefabs,
    std::vector<Bake::ImpostorJob> jobs, std::string& error);
}
