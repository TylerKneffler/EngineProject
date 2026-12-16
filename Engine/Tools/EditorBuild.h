#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

// Building the Editor target from the `engine` program, while no editor of that
// build runs ('engine editor restart --build').
namespace Engine::Tools
{
// The CMake build tree a program was built in; empty when it is in none.
std::filesystem::path FindBuildTree(const std::filesystem::path& executable);
// The program of a running process; empty when it cannot be asked.
std::filesystem::path ProcessExecutable(unsigned long processId);
// The running processes of a program. The linker cannot replace it meanwhile.
std::vector<unsigned long> ProcessesOf(const std::filesystem::path& executable);

struct EditorBuildResult
{
    bool succeeded = false, timedOut = false;
    std::string message;                // why it did not succeed
    std::vector<std::string> errors;    // the compiler's, linker's and CMake's, each once
    std::filesystem::path log;          // the whole output
};
// Builds the configuration that `executable` (an Editor.exe in `tree`) has.
// onLine gets the output as it grows. timeoutSeconds 0: no limit.
EditorBuildResult BuildEditor(const std::filesystem::path& tree, const std::filesystem::path& executable,
    double timeoutSeconds, const std::function<void(const std::string&)>& onLine);

// The errors in a build's output, without the project file MSBuild adds.
std::vector<std::string> BuildErrors(const std::string& output);
}
