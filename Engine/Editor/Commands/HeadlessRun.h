#pragma once

#include "Core/Model/Settings/ProjectSettings.h"

#include <string>
#include <vector>

// `Editor.exe [project] --headless [words]`: what `engine --headless` starts.
// A command that needs only the project (RegisterProjectCommand) runs here,
// without an editor, a window or a graphics device. The others get the whole
// editor with its window never shown (EditorApplication). Both take the command
// over the pipe like an open editor (EditorCommandHost); with words on the
// command line they end once it has run.
namespace Engine::Editor
{
// Whether the command the words name needs no editor. Also true for words that
// name none: the answer is an error or help.
bool RunsWithoutEditor(const std::vector<std::string>& words);

// Waits for the command, runs it and returns the process's exit code.
int RunHeadless(const Engine::Model::ProjectSettings& settings, const std::string& projectName,
    const std::string& projectFile);
}
