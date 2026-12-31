#pragma once

#include "Core/Platform/WinApi.h"

namespace Engine::Editor
{
    class EditorApplication
    {
    public:
        static int Run(HINSTANCE instance);
    };
}
