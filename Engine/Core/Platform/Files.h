#pragma once
#include <filesystem>

namespace Engine::Core
{
// Puts a finished file in the place of another, or where none is yet. Who
// opens the target meanwhile gets the old or the new file, never a part of
// one. False when that failed; the source is then still there.
bool PutFileInPlace(const std::filesystem::path& source, const std::filesystem::path& target);
}
