#pragma once

#include "Core/Platform/WinApi.h"
#include <string>

namespace Engine::Editor
{
class ProjectLauncher
{
public:
    // Returns an absolute .proj path, or an empty string when the launcher is closed.
    static std::string Run(HINSTANCE instance);
};
}
