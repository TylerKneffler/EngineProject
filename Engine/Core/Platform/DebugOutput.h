#pragma once
#include <string_view>

namespace Engine::Core
{
// Text for whoever debugs the program: the debugger's output on Windows, the
// error stream elsewhere. End lines with a line break.
void DebugOutput(std::string_view text);
}
