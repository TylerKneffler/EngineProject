#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace Engine::Core
{
// This process, as the system sees it.

// What the program was started with, without its own name.
std::vector<std::filesystem::path> ProgramArguments();
#ifndef _WIN32
// main() says them where the system itself does not (all but Windows and Linux).
void SetProgramArguments(int count, char** arguments);
#endif
// The program file; empty when the system does not say.
std::filesystem::path ExecutablePath();
unsigned long ProcessId();
// An environment variable of this process and of those it starts.
void SetEnvironment(const char* name, const std::string& value);
// True when the variable is set and starts with this character ('0' for off).
bool EnvironmentStartsWith(const char* name, char first);

// Draw at the screen's own resolution, also when the desktop is scaled.
void UseDisplayPixels();
// Tells the user something in a message box and on the error stream. window:
// what it belongs to (IGameWindow::GetNativeHandle), or null.
void ShowErrorMessage(const std::string& title, const std::string& text, void* window = nullptr);

// Per-user folder for settings and logs of games and the engine: %LOCALAPPDATA%\Engine
// on Windows, $XDG_DATA_HOME/Engine (~/.local/share/Engine) elsewhere.
std::filesystem::path LocalDataFolder();
}
