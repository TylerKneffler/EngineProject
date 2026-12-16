#pragma once

#include <filesystem>
#include <vector>

namespace Engine::Editor
{
class EditorState;

// After a tool wrote files below assetsRoot: cached textures reload by path,
// and, when it succeeded, the open scenes (meshes, materials and prefabs
// re-resolve on refresh). The asset browser lists new files through its own
// directory watch. Returns how many textures it reloaded. Main thread.
size_t ReloadWrittenAssets(EditorState& state, const std::vector<std::filesystem::path>& files,
    const std::filesystem::path& assetsRoot, bool succeeded);
}
