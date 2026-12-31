#pragma once

#include <atomic>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

// The Linux on this PC (WSL2) that builds games for Linux and the browser, and starts
// Linux ones. It runs the engine's tools/build_linux.sh or tools/build_web.sh, which also
// work by hand on a Linux computer.
namespace Engine::Editor
{
struct LinuxSystem
{
    std::string name;       // as `wsl --list` shows it; empty when there is none
    std::string missing;    // the build tools it lacks; empty when it can build
};

// The script of tools/ that builds for a target; empty when Linux has no part in it.
std::string LinuxBuildScriptName(const std::string& target);
std::filesystem::path LinuxBuildScript(const std::string& target);
// The one that can build for the target, else the first; Docker's own are left out.
// ENGINE_LINUX_DISTRO=<name> names one for a run. Takes a second or more: it
// starts the ones it asks.
LinuxSystem FindLinuxSystem(const std::string& target);
// Installs the build tools in it, as its administrator. Success, and what it said last.
std::pair<bool, std::string> SetUpLinuxSystem(const LinuxSystem& system, const std::string& target, const std::atomic<bool>& cancelled,
    const std::string& what = "--setup");

// C:\Games\a.txt as Linux sees it: /mnt/c/Games/a.txt. Empty for a path without a drive.
std::string LinuxPath(const std::filesystem::path& path);
// The command line that runs a program there. user: empty for its usual one.
std::wstring LinuxCommand(const LinuxSystem& system, const std::vector<std::string>& arguments,
    const std::filesystem::path& folder = {}, const std::string& user = {});
}
