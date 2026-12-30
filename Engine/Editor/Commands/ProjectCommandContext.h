#pragma once

#include "Core/Commands/CommandJobs.h"
#include "Core/Commands/CommandRegistry.h"
#include "Core/Model/Settings/ProjectSettings.h"

#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <vector>

namespace Engine::Editor
{
// What a command that needs only the project acts on: its files and settings,
// the log and the jobs. The open editor is one (EditorCommandContext); so is a
// headless run without one (HeadlessRun.h).
struct ProjectCommandContext : Engine::Commands::CommandContext
{
    std::string projectName;
    std::string projectFile;        // empty: Engine Sandbox
    std::string deviceOption;       // the graphics device named for this run (--editor-device)
    std::string rendererName;       // the graphics API in use; empty without one
    std::string uiName;             // the running UI package (UI/EditorUiPackages.h); empty without one
    std::string uiOption;           // the UI package named for this run (--editor-ui)
    Engine::Commands::JobList jobs;

    uint64_t frame = 0;             // host updates since startup
    // Set by a command while it waits: what the terminal shows meanwhile.
    std::string progress;
    struct HistoryEntry
    {
        std::chrono::system_clock::time_point time;
        std::string line, error;
        int exitCode = 0;
        double milliseconds = 0.;
    };
    std::deque<HistoryEntry> history;   // the last finished commands, oldest first

    virtual Engine::Model::ProjectSettings Settings() const = 0;

    // The log commands write to: the Console where there is one.
    enum class LogLevel { Info, Warning, Error, Build };
    struct LogEntry
    {
        uint64_t sequence = 0;
        std::string level, message;
    };
    virtual void Log(LogLevel level, const std::string& message) = 0;
    virtual uint64_t LogCursor() const = 0;
    virtual std::vector<LogEntry> LogSince(uint64_t cursor) const = 0;

    // For the command host.
    virtual bool AcceptsCommands() const { return true; }
    virtual void BeforeCommands() {}        // once per update
    virtual void AfterCommands() {}         // once per update
    virtual void CommandsActive() {}        // after an update that ran some
    // What a process that ends after this command loses; empty: nothing.
    virtual std::string LostOnClose() const { return {}; }

    // A path as typed: relative to the project folder, or to the folder the
    // caller is in. Existing files win; without one, the project folder.
    std::string ResolvePath(const std::string& path, const std::string& callerDirectory) const;
};

using ProjectCommandHandler = std::function<Engine::Commands::CommandOutcome(
    ProjectCommandContext&, const Engine::Commands::CommandArguments&)>;

// As RegisterEditorCommand (EditorCommandContext.h), for commands that need no
// open scene and no graphics device: `engine --headless` runs them without
// starting an editor.
void RegisterProjectCommand(Engine::Commands::Command command, ProjectCommandHandler handler);

void RegisterJobCommands();
void RegisterLandscapeCommands();
void RegisterImportCommands();
}
