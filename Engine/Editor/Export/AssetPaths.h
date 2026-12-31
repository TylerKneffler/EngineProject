#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

// Paths of assets as scenes, prefabs, materials and scripts write them.
namespace Engine::Editor
{
std::string LowerCaseText(std::string text);
// Files whose text can name assets; scripts too, which load some by path.
bool NamesAssets(const std::filesystem::path& file);
// Calls found(path, offset, length) for what looks like the path of a file:
// with forward slashes, single ones, and where it is in the text.
void ForEachAssetPath(std::string_view text, const std::function<void(const std::string&, size_t, size_t)>& found);

// An asset written with other upper or lower case than its file has. Windows
// opens it all the same; Linux, Android and the web do not find it.
struct AssetCaseProblem
{
    std::filesystem::path file;     // where it is written
    size_t line = 0, offset = 0;
    std::string written, actual;    // of the same length
};
// Looks through the files of these folders (Assets of the project, or the
// engine's), for assets of the project and of the engine.
std::vector<AssetCaseProblem> FindAssetCaseProblems(const std::vector<std::filesystem::path>& folders,
    const std::filesystem::path& projectAssets, const std::filesystem::path& engineAssets);
// Writes the files' own spelling in place; returns how many places. The files must not have changed since.
size_t FixAssetCaseProblems(const std::vector<AssetCaseProblem>& problems, std::string& error);
}
