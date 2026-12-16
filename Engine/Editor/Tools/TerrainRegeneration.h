#pragma once

#include "Core/Components/Terrain/Editing/LandscapeGenerator.h"

#include <atomic>
#include <cstdint>
#include <future>
#include <mutex>
#include <string>

namespace Engine::Components { class TerrainManager; }
namespace Engine::Scene { class Scene; }

namespace Engine::Editor
{
class EditorState;

// What the generator has to work with in the open scene: its terrain manager's
// files and settings.
struct TerrainGeneratorSource
{
    Engine::Components::TerrainManager* manager = nullptr;
    Engine::Components::LandscapeGeneratorPaths paths;
    // The scene's own settings where it has them, the defaults with the level
    // of its lake plane otherwise; with the size of the archive as it is.
    Engine::Components::LandscapeGeneratorSettings settings;
    // As the scene stores them (settings before the archive's size went in).
    Engine::Components::LandscapeGeneratorSettings stored;
    bool fromScene = false;
    int extent = 0;             // the archive's half extent
    std::string problem;        // why there is nothing to generate; empty: there is
};
TerrainGeneratorSource ReadTerrainGenerator(EditorState& state);

// Regenerates the open scene's terrain: saves the scene, generates off the
// main thread, then reloads the scene from disk (never saved in between: it
// would write its copies of the old edits under the new cell data generation).
// A new map size is applied on the reloaded scene, saved, and reloaded once
// more. Started by Tools > Terrain generator and by `landscape regenerate`;
// EditorState owns the only one.
class TerrainRegeneration
{
public:
    ~TerrainRegeneration();

    // False with the reason in error.
    bool Start(EditorState& state, const TerrainGeneratorSource& source,
        const Engine::Components::LandscapeGeneratorSettings& settings, std::string& error);
    // Every frame.
    void Update(EditorState& state);
    // Until the files are written; the reloads after that are not stopped.
    void Cancel() { m_cancel = true; }

    bool IsRunning() const { return m_phase != Phase::Idle; }
    float Fraction() const;
    std::string Stage() const;
    // Counts up as a run ends.
    uint64_t GetFinished() const { return m_finished; }
    bool Succeeded() const { return m_succeeded; }
    const std::string& GetMessage() const { return m_message; }

private:
    enum class Phase { Idle, Saving, Generating, Reloading, SavingSize, Resizing };
    void Generate();
    void Reloaded(EditorState& state);
    void Finish(EditorState& state, bool succeeded, std::string message);

    Phase m_phase = Phase::Idle;
    Engine::Components::LandscapeGeneratorSettings m_settings;
    int m_sceneExtent = 0;
    std::string m_scenePath;
    Engine::Components::LandscapeGeneratorPaths m_paths;
    std::atomic<bool> m_cancel{ false };
    mutable std::mutex m_progressMutex;
    float m_fraction = 0.f;
    std::string m_stage;
    std::string m_jobError;
    Engine::Components::LandscapeGeneratorReport m_report;
    std::future<bool> m_job;
    int m_settleFrames = 0;
    uint64_t m_finished = 0;
    bool m_succeeded = false;
    std::string m_message;
};
}
