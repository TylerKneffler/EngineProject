#pragma once
#include "Editor/Tools/ImpostorBakeList.h"
#include <cstdint>
#include <string>
#include <vector>

namespace Engine::Editor
{
class EditorState;

// Tools > Bake impostors: bakes the impostors Impostor components ask for
// (Tools/Bake/ImpostorBaker.h, run by the editor's AssetBake), each with its
// component's own layout, views, size, shading and outputs:
//  * objects of the open scene with an Impostor (Bake on);
//  * prefabs the open scene's terrain layers with Far impostors on place,
//    whose root has an Impostor; far blocks draw the baked impostor prefab
//    past the layer's impostor distance. Any other prefab can be named.
class ImpostorBakeWindow
{
public:
    void Open();
    void Draw(EditorState& state);

private:
    void Scan(EditorState& state);

    bool m_open = false;
    bool m_scanned = false;
    std::vector<ImpostorTree> m_trees;
    std::vector<ImpostorObject> m_objects;
    std::string m_scanNote;
    char m_otherPrefab[260] = {};
    std::string m_message;
    uint64_t m_finishedBakes = 0;
};
}
