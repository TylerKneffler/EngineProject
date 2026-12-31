#include "Core/Platform/Process.h"

#include "Core/Platform/WindowThread.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <system_error>

#ifdef _WIN32
#include "Core/Platform/WinApi.h"
#include <shellapi.h>
#else
#include <fstream>
#include <iterator>
#include <unistd.h>
#ifdef ENGINE_SDL3_ENABLED
#include <SDL3/SDL_messagebox.h>
#endif
#endif

namespace Engine::Core
{
#ifndef _WIN32
namespace { std::vector<std::filesystem::path> g_arguments; }
void SetProgramArguments(int count, char** arguments)
{
    g_arguments.assign(arguments + std::min(count, 1), arguments + count);
}
#endif

std::vector<std::filesystem::path> ProgramArguments()
{
    std::vector<std::filesystem::path> result;
#ifdef _WIN32
    int count = 0;
    if (LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &count))
    {
        for (int index = 1; index < count; ++index) result.emplace_back(arguments[index]);
        LocalFree(arguments);
    }
#elif defined(__linux__) && !defined(__ANDROID__)
    std::ifstream file("/proc/self/cmdline", std::ios::binary);
    const std::string all{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
    for (size_t begin = 0, index = 0; begin < all.size(); ++index)
    {
        const size_t end = std::min(all.find('\0', begin), all.size());
        if (index) result.emplace_back(all.substr(begin, end - begin));
        begin = end + 1;
    }
#else
    result = g_arguments;
#endif
    return result;
}

std::filesystem::path ExecutablePath()
{
#ifdef _WIN32
    std::wstring executable(32768, L'\0');     // the longest path Windows has
    const DWORD length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    if (length == 0 || length >= executable.size()) return {};
    executable.resize(length);
    return executable;
#elif defined(__linux__) && !defined(__ANDROID__)     // an app runs in the system's own program
    std::error_code ignored;
    return std::filesystem::read_symlink("/proc/self/exe", ignored);
#else
    return {};
#endif
}

unsigned long ProcessId()
{
#ifdef _WIN32
    return GetCurrentProcessId();
#else
    return static_cast<unsigned long>(getpid());
#endif
}

void SetEnvironment(const char* name, const std::string& value)
{
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

bool EnvironmentStartsWith(const char* name, char first)
{
    const char* value = std::getenv(name);
    return value && value[0] == first;
}

void UseDisplayPixels()
{
#ifdef _WIN32
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
#endif
}

void ShowErrorMessage(const std::string& title, const std::string& text, void* window)
{
    std::fprintf(stderr, "%s: %s\n", title.c_str(), text.c_str());
    std::fflush(stderr);
    // Started in the background by a script (Startup/LaunchActivation.h): a box would take
    // the keyboard from whoever is working, and wait for a click nobody makes.
    if (const char* background = std::getenv("ENGINE_LAUNCH_BACKGROUND"); background && background[0] == '1') return;
#ifdef _WIN32
    MessageBoxA(static_cast<HWND>(window), text.c_str(), title.c_str(), MB_OK | MB_ICONERROR);
#elif defined(ENGINE_SDL3_ENABLED)
    RunOnPageThread([&]
        { SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title.c_str(), text.c_str(), static_cast<SDL_Window*>(window)); });
#else
    (void)window;
#endif
}

std::filesystem::path LocalDataFolder()
{
#ifdef _WIN32
    std::wstring folder(32768, L'\0');
    const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", folder.data(), static_cast<DWORD>(folder.size()));
    if (length && length < folder.size())
    {
        folder.resize(length);
        return std::filesystem::path(folder) / L"Engine";
    }
#else
    if (const char* data = std::getenv("XDG_DATA_HOME"); data && data[0] == '/')
        return std::filesystem::path(data) / "Engine";
    if (const char* home = std::getenv("HOME"); home && home[0])
        return std::filesystem::path(home) / ".local/share/Engine";
#endif
    std::error_code ignored;
    return std::filesystem::temp_directory_path(ignored) / "Engine";
}
}
