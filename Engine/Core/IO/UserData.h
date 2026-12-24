#pragma once
#include <filesystem>
#include <string>

namespace Engine::Core
{
// What a game keeps for its player between runs: settings, saves. Text files in
// %LOCALAPPDATA%\Engine\UserData\<game>, one folder per game and Windows user. ENGINE_USER_DATA names another
// folder in place of ...\UserData, for tests. `game` and `name` are plain file names, without folders.
std::filesystem::path UserDataFolder(const std::string& game);
// False when there is no such file (yet) or it cannot be read.
bool ReadUserData(const std::string& game, const std::string& name, std::string& text);
// Written beside the old file and then put in its place, so a crash leaves the old or the new one, never half.
bool WriteUserData(const std::string& game, const std::string& name, const std::string& text, std::string& error);
}
