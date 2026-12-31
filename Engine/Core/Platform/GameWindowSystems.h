#pragma once

#include "Core/Platform/GameWindow.h"

namespace Engine::Core
{
// Each in the folder of its system; CreateGameWindow chooses.
std::unique_ptr<IGameWindow> CreateWin32GameWindow(const GameWindowOptions& options);
std::unique_ptr<IGameWindow> CreateSdlGameWindow(const GameWindowOptions& options);
}
