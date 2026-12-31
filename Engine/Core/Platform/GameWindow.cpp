#include "Core/Platform/GameWindow.h"
#include "Core/Platform/GameWindowSystems.h"

#include <iostream>
#include <stdexcept>

namespace Engine::Core
{
const std::vector<std::string>& GameWindowSystems()
{
    static const std::vector<std::string> systems = {
#ifdef _WIN32
        "Win32",
#endif
#ifdef ENGINE_SDL3_ENABLED
        "SDL3",
#endif
    };
    return systems;
}

std::unique_ptr<IGameWindow> CreateGameWindow(const GameWindowOptions& options)
{
    std::string failure = "this build has no window system";
#ifdef ENGINE_SDL3_ENABLED
    if (options.system == "SDL3" || GameWindowSystems().front() == "SDL3")
    {
        try
        {
            return CreateSdlGameWindow(options);
        }
        catch (const std::exception& error)
        {
            failure = error.what();
            std::cerr << "[Window] SDL3: " << failure << '\n';
        }
    }
#endif
#ifdef _WIN32
    return CreateWin32GameWindow(options);
#else
    throw std::runtime_error("No game window: " + failure);
#endif
}
}
