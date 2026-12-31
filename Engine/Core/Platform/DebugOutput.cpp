#include "Core/Platform/DebugOutput.h"

#ifdef _WIN32
#include <string>
#include "Core/Platform/WinApi.h"
#else
#include <cstdio>
#endif

namespace Engine::Core
{
void DebugOutput(std::string_view text)
{
#ifdef _WIN32
    OutputDebugStringA(std::string(text).c_str());
#else
    std::fwrite(text.data(), 1, text.size(), stderr);
#endif
}
}
