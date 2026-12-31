#include "pch.h"
#include "Core/Platform/WinApi.h"
#include "Editor/Commands/HeadlessRun.h"

#include "Editor/Commands/EditorCommandContext.h"
#include "Editor/Commands/EditorCommandHost.h"

#include <algorithm>
#include <fstream>

namespace Engine::Editor
{
using namespace Engine::Commands;

namespace
{
struct HeadlessContext final : ProjectCommandContext
{
    explicit HeadlessContext(Engine::Model::ProjectSettings projectSettings)
        : settings(std::move(projectSettings)) {}

    Engine::Model::ProjectSettings Settings() const override { return settings; }
    void Log(LogLevel level, const std::string& message) override
    {
        static constexpr const char* Names[]{ "Info", "Warning", "Error", "Build" };
        entries.push_back({ entries.size() + 1, Names[static_cast<int>(level)], message });
        // For when nobody is connected any more.
        std::ofstream("editor-startup.log", std::ios::app) << entries.back().message << '\n';
    }
    uint64_t LogCursor() const override { return entries.size(); }
    std::vector<LogEntry> LogSince(uint64_t cursor) const override
    {
        return { entries.begin() + static_cast<std::ptrdiff_t>(std::min<uint64_t>(cursor, entries.size())), entries.end() };
    }

    Engine::Model::ProjectSettings settings;
    std::vector<LogEntry> entries;
};
}

bool RunsWithoutEditor(const std::vector<std::string>& words)
{
    EnsureEditorCommandsRegistered();
    const auto invocation = CommandRegistry::Get().Parse(words);
    return !invocation.command || !invocation.error.empty() || invocation.help || invocation.command->standalone;
}

int RunHeadless(const Engine::Model::ProjectSettings& settings, const std::string& projectName,
    const std::string& projectFile)
{
    HeadlessContext context(settings);
    context.projectName = projectName;
    context.projectFile = projectFile;
    EditorCommandHost host(context, nullptr, true);
    while (!host.IsFinished())
    {
        host.Update();
        // File formats and shell functions may use COM, which needs its messages.
        MsgWaitForMultipleObjectsEx(0, nullptr, 10, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        for (MSG message{}; PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE);) DispatchMessageW(&message);
    }
    return host.LastExitCode();
}
}
