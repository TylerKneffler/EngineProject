#pragma once

#include <filesystem>
#include <string>
#include <vector>

// How files of a project name each other.
namespace Engine::Editor::AssetReferences
{
// Whether files of this type can name assets.
bool CanReference(const std::filesystem::path& file);
// The ways a file may be written down: its whole path and the path from the
// folder that holds the assets folder ("Assets/..."), each with both slashes.
// `path` is normalized; `assetsDirectory` too.
std::vector<std::string> Spellings(const std::string& path, const std::filesystem::path& assetsDirectory);
// Where `path` occurs in text as a whole path, from `position` on; npos without one.
size_t FindPath(const std::string& text, const std::string& path, size_t position = 0);
// The files under the assets directory that name `path` (a file, or a folder for
// anything in it), sorted. Also finds paths written from the file's own folder.
std::vector<std::string> Find(const std::string& path, const std::filesystem::path& assetsDirectory);
}
