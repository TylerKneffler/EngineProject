#pragma once

#include "Editor/Commands/EditorGameInput.h"
#include "Editor/Commands/ProjectCommandContext.h"

#include <cstdint>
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
class IUiAutomation;

// What the editor's commands act on: the open editor. Commands run on the main
// thread between frames (EditorCommandHost).
struct EditorCommandContext final : ProjectCommandContext
{
    EditorCommandContext(EditorState& editorState, GameBuildManager& buildManager,
        EditorHotReload& scriptReload, Engine::Core::Window& editorWindow)
        : state(editorState), build(buildManager), hotReload(scriptReload), window(editorWindow) {}

    EditorState& state;
    GameBuildManager& build;
    EditorHotReload& hotReload;
    Engine::Core::Window& window;
    IUiAutomation* ui = nullptr;   // null without a UI that commands can drive

    // The running simulation; null outside Play mode.
    std::function<Engine::Runtime::Game*()> game;

    EditorGameInput input;
    // Frames to simulate while paused (play.step).
    unsigned stepFrames = 0;
    float stepSeconds = 1.f / 60.f;
    // play.step --realtime: stepped frames keep to the clock (one per stepSeconds), so a person can watch.
    bool stepRealtime = false;
    double stepClockOwed = 0.0;
    // After each stepped frame (play.step --until / --trace): true ends the step there.
    std::function<bool()> afterStepFrame;

    // Counts finished builds; a cancelled one does not count.
    uint64_t finishedBuilds = 0;
    bool lastBuildSucceeded = false;

    Engine::Model::ProjectSettings Settings() const override;
    void Log(LogLevel level, const std::string& message) override;
    uint64_t LogCursor() const override;
    std::vector<LogEntry> LogSince(uint64_t cursor) const override;
    bool AcceptsCommands() const override;
    void BeforeCommands() override;
    void AfterCommands() override;
    void CommandsActive() override;
    std::string LostOnClose() const override;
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
void RegisterTilemapCommands();
void RegisterPhysics2DCommands();
void RegisterSpriteAnimationCommands();
void RegisterCamera2DCommands();
void RegisterLight2DCommands();
void RegisterGameUiCommands();
void RegisterInputCommands();
void RegisterSpriteSheetCommands();
void RegisterPrefabCommands();
void RegisterAssetCommands();
void RegisterMaterialCommands();
void RegisterViewCommands();
void RegisterCaptureCommands();
void RegisterPreviewCommands();
void RegisterHistoryCommands();
void RegisterTerrainCommands();
void RegisterTerrainStrokeCommands();
void RegisterPathCommands();
void RegisterAnimationCommands();
void RegisterAnimationKeyCommands();
void RegisterAnimationControlCommands();
void RegisterSpriteRigCommands();
void RegisterMeshEditCommands();
void RegisterSkeletonCommands();
void RegisterUiCommands();
void RegisterLayoutCommands();
void RegisterLightingCommands();
void RegisterMeshCommands();
void RegisterToolCommands();
void RegisterBakeCommands();
void RegisterExportCommands();
void RegisterTargetCommands();
// The names in Core/Model/Settings/BuildTargets.h, for an argument's choices.
std::vector<std::string> BuildTargetNames();
void RegisterPerformanceCommands();

// Give the work the editor's own buttons start a job as well
// (Core/Commands/CommandJobs.h). Called once, before the first command.
void WatchLightingJobs(EditorCommandContext& context);
void WatchImportJobs(EditorCommandContext& context);
void WatchLandscapeJobs(EditorCommandContext& context);
void WatchTerrainJobs(EditorCommandContext& context);
void WatchExportJobs(EditorCommandContext& context);
void WatchBakeJobs(EditorCommandContext& context);
}
