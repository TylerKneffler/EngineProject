#pragma once
#include "Editor/Tools/ImpostorBakeList.h"
#include <filesystem>
#include <string>
#include <vector>

namespace Engine::Editor
{
class EditorState;

// Tools > Bake impostors: bakes the impostors Impostor components ask for
// (tools/bake_octahedral_impostors.py, run through the shared
// AssetGeneratorRunner so the Console shows its progress and the written
// textures, meshes and prefabs reload when it finishes), each with its
// component's own layout, views, size, shading and outputs:
//  * objects of the open scene with an Impostor (Bake on), passed as a job
//    file (their parts and settings);
//  * prefabs the open scene's terrain layers with Far impostors on place,
//    whose root has an Impostor (passed as --prefab; the script reads the
//    component from the prefab); far blocks draw the baked impostor prefab
//    past the layer's impostor distance. Any other prefab can be named.
class ImpostorBakeWindow
{
public:
    void Open();
    void Draw(EditorState& state, AssetGeneratorRunner& runner);

private:
    void Scan(EditorState& state);

    bool m_open = false;
    bool m_scanned = false;
    std::vector<ImpostorTree> m_trees;
    std::vector<ImpostorObject> m_objects;
    std::string m_scanNote;
    char m_otherPrefab[260] = {};
    std::string m_message;
    bool m_wasRunning = false;
};
}
