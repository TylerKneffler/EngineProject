#pragma once

#include <optional>
#include <string>
#include <vector>

namespace Engine::Editor
{
    class EditorCommandLine
    {
    public:
        EditorCommandLine();

        // Returns an exit code only when an import command was requested.
        std::optional<int> RunImportCommand() const;
        std::string ResolveProject() const;
        bool HasArgument(const wchar_t* argument) const;
        std::string RendererOverride() const;
        // "--scene <path>": opened instead of the last one; empty without it.
        std::string SceneOverride() const;
        // "--headless [command words]" (Editor/Commands/HeadlessRun.h): last on
        // the line, what follows it belongs to the command.
        bool IsHeadless() const { return headless_; }
        const std::vector<std::string>& HeadlessWords() const { return words_; }

    private:
        std::vector<std::wstring> arguments_;
        bool headless_ = false;
        std::vector<std::string> words_;
    };
}
