#include "Core/IO/UserData.h"
#include "Core/Platform/Process.h"

#include <cstdlib>
#include <fstream>
#include <sstream>
#include <system_error>

namespace Engine::Core
{
namespace
{
std::filesystem::path EnvironmentFolder()
{
#ifdef _WIN32
    wchar_t* value = nullptr;
    size_t length = 0;
    std::filesystem::path folder;
    if (_wdupenv_s(&value, &length, L"ENGINE_USER_DATA") == 0 && value) folder = value;
    std::free(value);
    return folder;
#else
    const char* value = std::getenv("ENGINE_USER_DATA");
    return value ? value : "";
#endif
}

// A plain name: nothing that leads to another folder.
bool PlainName(const std::string& name)
{
    return !name.empty() && name != "." && name != ".." && name.find_first_of("/\\:*?\"<>|") == std::string::npos;
}
}

std::filesystem::path UserDataFolder(const std::string& game)
{
    std::filesystem::path base = EnvironmentFolder();
    if (base.empty()) base = LocalDataFolder() / "UserData";
    return base / game;
}

bool ReadUserData(const std::string& game, const std::string& name, std::string& text)
{
    if (!PlainName(game) || !PlainName(name)) return false;
    std::ifstream file(UserDataFolder(game) / name, std::ios::binary);
    if (!file) return false;
    std::stringstream content;
    content << file.rdbuf();
    text = content.str();
    return true;
}

bool WriteUserData(const std::string& game, const std::string& name, const std::string& text, std::string& error)
{
    if (!PlainName(game) || !PlainName(name)) { error = "not a plain file name: " + game + ", " + name; return false; }
    const std::filesystem::path folder = UserDataFolder(game), target = folder / name;
    std::error_code failed;
    std::filesystem::create_directories(folder, failed);
    std::filesystem::path part = target;
    part += L".part";
    {
        std::ofstream file(part, std::ios::binary | std::ios::trunc);
        file << text;
        file.close();
        if (!file) { error = "cannot write " + part.string(); return false; }
    }
    std::filesystem::rename(part, target, failed); // replaces the old file
    if (failed) { error = "cannot write " + target.string() + ": " + failed.message(); return false; }
    return true;
}
}
