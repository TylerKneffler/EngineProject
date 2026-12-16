#pragma once

#include "Core/Commands/CommandRegistry.h"
#include "Editor/Commands/EditorGameInput.h"

#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <vector>

namespace Engine::Core { class Window; }
namespace Engine::Runtime { class Game; }

namespace Engine::Editor
{
class EditorState;
class GameBuildManager;
class EditorHotReload;

// What the editor's commands act on: the open editor. Commands run on the main
// thread between frames (EditorCommandHost).
struct EditorCommandContext : Engine::Commands::CommandContext
{
    EditorCommandContext(EditorState& editorState, GameBuildManager& buildManager,
        EditorHotReload& scriptReload, Engine::Core::Window& editorWindow)
        : state(editorState), build(buildManager), hotReload(scriptReload), window(editorWindow) {}

    EditorState& state;
    GameBuildManager& build;
    EditorHotReload& hotReload;
    Engine::Core::Window& window;

    std::string projectName;
    std::string projectFile;        // empty: Engine Sandbox
    std::string rendererName;       // the graphics API this editor runs on
    // The running simulation; null outside Play mode.
    std::function<Engine::Runtime::Game*()> game;

    EditorGameInput input;
    // Frames to simulate while paused (play.step).
    unsigned stepFrames = 0;
    float stepSeconds = 1.f / 60.f;

    // Counts finished builds; a cancelled one does not count.
    uint64_t finishedBuilds = 0;
    bool lastBuildSucceeded = false;

    uint64_t frame = 0;             // editor updates since startup
    struct HistoryEntry
    {
        std::chrono::system_clock::time_point time;
        std::string line, error;
        int exitCode = 0;
        double milliseconds = 0.;
    };
    std::deque<HistoryEntry> history;   // the last finished commands, oldest first

    // A path as typed: relative to the project folder, or to the folder the
    // caller is in. Existing files win; without one, the project folder.
    std::string ResolvePath(const std::string& path, const std::string& callerDirectory) const;
};

using EditorCommandHandler = std::function<Engine::Commands::CommandOutcome(
    EditorCommandContext&, const Engine::Commands::CommandArguments&)>;

// Adds a command to the editor (Engine/Core/Commands/CommandRegistry.h). A
// project registers its own in RegisterProjectEditorExtensions
// (Editor/ProjectEditorExtensions.cpp); one with an engine command's name
// replaces it.
void RegisterEditorCommand(Engine::Commands::Command command, EditorCommandHandler handler);
// The engine's commands, then the project's. Runs once.
void EnsureEditorCommandsRegistered();

// One per group, called by EnsureEditorCommandsRegistered.
void RegisterInfoCommands();
void RegisterSceneCommands();
void RegisterPlayCommands();
void RegisterBuildCommands();
void RegisterSettingsCommands();
void RegisterObjectCommands();
void RegisterComponentCommands();
void RegisterPrefabCommands();
void RegisterAssetCommands();
void RegisterMaterialCommands();
void RegisterViewCommands();
void RegisterCaptureCommands();
void RegisterPreviewCommands();
void RegisterHistoryCommands();
}
