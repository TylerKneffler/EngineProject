#pragma once

#include <string>
#include <vector>

namespace Engine::Editor
{
    class EditorCommandLine
    {
    public:
        EditorCommandLine();

        std::string ResolveProject() const;
        bool HasArgument(const wchar_t* argument) const;
        std::string RendererOverride() const;
        // "--editor-ui <name>": the UI package for this run (UI/EditorUiPackages.h); empty without it.
        std::string UiOverride() const;
        // "--editor-device <name>": the graphics device for this run, by its
        // name or a part of it ("intel"); empty without it.
        std::string DeviceOverride() const;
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
