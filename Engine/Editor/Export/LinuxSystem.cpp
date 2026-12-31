#include "pch.h"
#include "Editor/Export/LinuxSystem.h"

#include "Core/Platform/Process.h"
#include "Editor/Tools/ToolProcess.h"
#include <cctype>

#ifndef ENGINE_ASSETS_PATH
#define ENGINE_ASSETS_PATH "Engine/Core/Assets/"
#endif

namespace Engine::Editor
{
namespace fs = std::filesystem;

namespace
{
// The exit code, or -1 when it did not start; what it printed goes to `lines`.
int Run(const std::wstring& command, std::vector<std::string>& lines, const std::atomic<bool>& cancelled)
{
    // wsl.exe prints UTF-16 without this.
    Engine::Core::SetEnvironment("WSL_UTF8", "1");
    int exitCode = -1;
    std::string error;
    if (!RunToolProcess(command, fs::temp_directory_path(), cancelled, [&](const std::string& line) { lines.push_back(line); }, exitCode, error))
    {
        lines.push_back(error);
        return -1;
    }
    return exitCode;
}
}

std::string LinuxPath(const fs::path& path)
{
    const std::string text = path.lexically_normal().generic_u8string();
    if (text.size() < 3 || text[1] != ':' || !std::isalpha(static_cast<unsigned char>(text[0]))) return {};
    return std::string("/mnt/") + static_cast<char>(std::tolower(static_cast<unsigned char>(text[0]))) + text.substr(2);
}

std::string LinuxBuildScriptName(const std::string& target)
{
    return target == "Linux" ? "build_linux.sh" : target == "Web" ? "build_web.sh" : target == "Android" ? "build_android.sh" : "";
}

fs::path LinuxBuildScript(const std::string& target)
{
    // Engine/Core/Assets/ -> the engine's folder.
    fs::path assets = fs::absolute(ENGINE_ASSETS_PATH).lexically_normal();
    if (!assets.has_filename()) assets = assets.parent_path();
    return assets.parent_path().parent_path().parent_path() / "tools" / LinuxBuildScriptName(target);
}

std::wstring LinuxCommand(const LinuxSystem& system, const std::vector<std::string>& arguments, const fs::path& folder, const std::string& user)
{
    std::wstring command = L"wsl.exe -d " + QuoteToolArgument(fs::u8path(system.name).wstring());
    if (!user.empty()) command += L" -u " + fs::u8path(user).wstring();
    if (!folder.empty()) command += L" --cd " + QuoteToolArgument(folder.wstring());
    command += L" --exec";
    for (const auto& argument : arguments) command += L" " + QuoteToolArgument(fs::u8path(argument).wstring());
    return command;
}

LinuxSystem FindLinuxSystem(const std::string& target)
{
    const std::atomic<bool> cancelled{ false };
    std::vector<std::string> names;
    if (const char* chosen = std::getenv("ENGINE_LINUX_DISTRO"); chosen && *chosen) names.push_back(chosen);
    else if (Run(L"wsl.exe --list --quiet", names, cancelled) != 0) return {};
    LinuxSystem first;
    for (const std::string& name : names)
    {
        if (name.empty() || name.rfind("docker-desktop", 0) == 0) continue;
        LinuxSystem system{ name, {} };
        std::vector<std::string> lines;
        if (Run(LinuxCommand(system, { "bash", LinuxPath(LinuxBuildScript(target)), "--check" }), lines, cancelled) == 0) return system;
        system.missing = lines.empty() ? "it did not answer" : lines.back();
        if (first.name.empty()) first = system;
    }
    return first;
}

std::pair<bool, std::string> SetUpLinuxSystem(const LinuxSystem& system, const std::string& target, const std::atomic<bool>& cancelled, const std::string& what)
{
    std::vector<std::string> lines;
    const int exitCode = Run(LinuxCommand(system, { "bash", LinuxPath(LinuxBuildScript(target)), what }, {}, "root"), lines, cancelled);
    return { exitCode == 0, lines.empty() ? std::string() : lines.back() };
}
}
