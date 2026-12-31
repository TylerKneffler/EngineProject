#include "Game/Application/GameApplication.h"
#include "Game/Startup/GameProjectStartup.h"
#include "Core/Startup/LaunchActivation.h"
#include "Core/Platform/Process.h"
#ifdef _WIN32
#include "Core/Platform/WinApi.h"
#elif defined(__EMSCRIPTEN__)
#include "Core/Platform/WindowThread.h"
#include <emscripten/emscripten.h>
#include <emscripten/wasmfs.h>
#include <sys/stat.h>
#elif defined(__ANDROID__)
#include "Core/Platform/Android/AndroidStart.h"
#endif
#if defined(ENGINE_DX12_ENABLED) || defined(ENGINE_DX11_ENABLED)
#include "Core/Renderers/D3DShaderCache.h"
#endif

#include <filesystem>
#include <system_error>

#ifdef ENGINE_PORTABLE_EXPORT
namespace
{
// An exported game's paths are relative to its own folder; a shortcut or a
// launcher can start it from any other.
void EnterOwnFolder()
{
    const std::filesystem::path executable = Engine::Core::ExecutablePath();
    std::error_code ignored;
    if (!executable.empty()) std::filesystem::current_path(executable.parent_path(), ignored);
}
}
#endif

#ifdef _WIN32
int WINAPI wWinMain(
    _In_ HINSTANCE instance,
    _In_opt_ HINSTANCE /*previousInstance*/,
    _In_ LPWSTR /*commandLine*/,
    _In_ int /*showCommand*/)
{
#else
static int RunGame();
#ifdef __ANDROID__
// Called by name from SDL's activity (Game/Android/GameActivity.java), on a thread of the game's own.
extern "C" __attribute__((visibility("default"))) int SDL_main(int count, char** arguments)
{
    try
    {
        Engine::Core::PrepareAndroidStart(count, arguments);
        return RunGame();
    }
    catch (const std::exception& error) { Engine::Core::ShowErrorMessage("The game had to stop", error.what()); }
    return 1;
}
#else
int main(int count, char** arguments)
{
    Engine::Core::SetProgramArguments(count, arguments);
#ifdef __EMSCRIPTEN__
    Engine::Core::StartBesidePage([]
    {
        // What the player saves stays in the browser: its private folder for this site.
        if (const backend_t saves = wasmfs_create_opfs_backend();
            saves && wasmfs_create_directory("/saves", 0777, saves) == 0) Engine::Core::SetEnvironment("XDG_DATA_HOME", "/saves");
        else std::fputs("[Game] This browser keeps no saved games.\n", stderr);
        int result = 1;
        try { result = RunGame(); }
        catch (const std::exception& error) { Engine::Core::ShowErrorMessage("The game had to stop", error.what()); }
        Engine::Core::LeavePage(result);
    });
    emscripten_exit_with_live_runtime();
#else
    return RunGame();
#endif
}
#endif

static int RunGame()
{
    void* const instance = nullptr;
#endif
#ifdef ENGINE_PORTABLE_EXPORT
    EnterOwnFolder();
#if defined(ENGINE_DX12_ENABLED) || defined(ENGINE_DX11_ENABLED)
    Engine::Renderers::D3DShaderCache::SetPackagedDirectory("CompiledShaders");
#endif
#endif
#ifdef ENGINE_PORTABLE_EXPORT
    if (const std::string missing = Engine::Game::DescribeMissingExportParts(); !missing.empty())
    {
        Engine::Core::ShowErrorMessage("The game is not complete", "Missing: " + missing +
            "\n\nCopy the whole exported folder again, or unpack the whole archive.");
        return 1;
    }
#endif
    // A background launch (ENGINE_LAUNCH_BACKGROUND=1, no-activate show
    // state) starts unfocused; keep it at full speed rather than letting
    // Windows move it to efficiency cores (see DisablePowerThrottling).
    if (Engine::Core::IsBackgroundLaunch())
        Engine::Core::DisablePowerThrottling();
    return Engine::Game::GameApplication::Run(instance);
}
