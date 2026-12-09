#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace Engine::Editor
{
class EditorState;
class AssetGeneratorRunner;

// Tools > Bake tree impostors: bakes hemi-octahedral impostors for tree
// prefabs (tools/bake_octahedral_impostors.py, run through the shared
// AssetGeneratorRunner so the Console shows its progress and the written
// textures, meshes and prefabs reload when it finishes). An impostor is its
// own prefab, <prefab folder>/Impostors/<Tree>.prefab, which far blocks draw
// past their layer's impostor distance (object layer settings: Far
// impostors). Lists the prefabs placed by the open scene's layers with far
// impostors on, with whether each has an impostor; any other prefab can be
// named by path. Rebake after a tree's LOD0 meshes, leaf textures or colour
// change, and for new species (which otherwise keep their last level).
class ImpostorBakeWindow
{
public:
    void Open();
    void Draw(EditorState& state, AssetGeneratorRunner& runner);

private:
    struct Tree
    {
        std::string asset;                // "Assets/Prefabs/.../Tree.prefab"
        std::string folder, name;
        bool hasImpostor = false;
        bool selected = false;
    };
    void Scan(EditorState& state, const std::filesystem::path& assetsRoot);

    bool m_open = false;
    bool m_scanned = false;
    std::vector<Tree> m_trees;
    std::string m_scanNote;
    char m_otherPrefab[260] = {};
    int m_grid = 8;
    int m_frame = 128;
    std::string m_message;
    bool m_wasRunning = false;
};
}
