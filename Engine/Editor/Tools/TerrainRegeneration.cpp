#include "pch.h"
#include "Editor/Tools/TerrainRegeneration.h"

#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Terrain/Data/TerrainHeightArchive.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/State/EditorState.h"

#include <cstdio>
#include <cstring>
#include <fstream>

namespace Engine::Editor
{
namespace
{
using Engine::Components::TerrainManager;

// The scene object whose plane fills the lakes (build_landscape_demo.py):
// resized with the map.
const char* const LakeWaterName = "Lake water";

TerrainManager* FindManager(Engine::Scene::Scene* scene)
{
    if (!scene) return nullptr;
    for (const auto& object : scene->GetObjects())
        if (auto* manager = object ? object->GetComponent<TerrainManager>() : nullptr) return manager;
    return nullptr;
}

std::string Resolve(const std::string& path)
{
    return path.empty() ? path : Engine::Components::Mesh::ResolveFilePath(path);
}

void Log(EditorState& state, ConsoleView::Level level, const std::string& text)
{
    if (auto* console = state.GetConsole()) console->AddLog(level, "[Terrain generator] " + text);
}
}

TerrainGeneratorSource ReadTerrainGenerator(EditorState& state)
{
    TerrainGeneratorSource source;
    auto* manager = source.manager = FindManager(state.GetScene());
    if (!manager || manager->heightArchive.empty())
    {
        source.problem = "The open scene has no terrain manager with a height archive (e.g. the landscape demo).";
        return source;
    }
    source.paths.heights = Resolve(manager->heightArchive);
    source.paths.objectArchive = Resolve(manager->objectArchive);
    source.paths.cellData = manager->CellDataFolder();
    // Not ArchiveHalfExtent(): it may be a second old, from before the last run.
    uint64_t signature = 0;
    if (!TerrainHeightArchive::ReadHeader(source.paths.heights, manager->cellsX, manager->cellsY,
            source.extent, signature)) source.extent = 0;
    if (manager->generatorSettings)
    {
        source.settings = *manager->generatorSettings;
        source.fromScene = true;
    }
    else if (const auto* water = state.GetScene()->FindObjectByName(LakeWaterName))
        source.settings.waterLevel = static_cast<float>(water->transform.GetWorldPositionD().y);
    source.stored = source.settings;
    // The size and play area of the archive as it is (a block written before
    // a command-line run may be behind it).
    if (source.extent > 0) source.settings.halfExtentCells = source.extent;
    std::ifstream file(source.paths.heights, std::ios::binary);
    char header[44]{};
    if (file.read(header, sizeof(header)))
    {
        int32_t fine = 0;
        std::memcpy(&fine, header + 36, 4);
        if (fine >= 0 && fine <= source.settings.halfExtentCells) source.settings.fineHalfExtentCells = fine;
    }
    return source;
}

TerrainRegeneration& EditorState::GetTerrainRegeneration()
{
    if (!m_terrainRegeneration) m_terrainRegeneration = std::make_shared<TerrainRegeneration>();
    return *m_terrainRegeneration;
}

TerrainRegeneration::~TerrainRegeneration()
{
    // The future's destructor waits for the thread.
    m_cancel = true;
}

bool TerrainRegeneration::Start(EditorState& state, const TerrainGeneratorSource& source,
    const Engine::Components::LandscapeGeneratorSettings& settings, std::string& error)
{
    if (IsRunning()) { error = "The terrain is being generated already."; return false; }
    if (!source.problem.empty()) { error = source.problem; return false; }
    // The settings go with the scene, so it reopens with the map's values.
    if (auto* manager = FindManager(state.GetScene())) manager->generatorSettings = settings;
    if (!state.SaveMainSceneNow()) { error = "Could not save the scene: generation not started."; return false; }
    m_settings = settings;
    m_sceneExtent = source.extent;
    m_scenePath = state.GetCurrentScenePath();
    m_cancel = false;
    m_fraction = 0.f;
    m_stage = "Starting";
    m_jobError.clear();
    m_report = {};
    m_paths = source.paths;
    m_phase = Phase::Saving;
    return true;
}

void TerrainRegeneration::Generate()
{
    m_phase = Phase::Generating;
    m_job = std::async(std::launch::async, [this, settings = m_settings, paths = m_paths] {
        return Engine::Components::GenerateLandscape(settings, paths, m_jobError,
            [this](float fraction, const char* stage) {
                std::lock_guard lock(m_progressMutex);
                m_fraction = fraction;
                m_stage = stage;
            }, &m_cancel, &m_report);
    });
}

void TerrainRegeneration::Update(EditorState& state)
{
    if (m_phase == Phase::Idle) return;
    if (m_phase == Phase::Saving || m_phase == Phase::SavingSize)
    {
        // The save runs on a worker; until it ends the scene counts as unsaved.
        if (state.IsSceneSaveRunning()) return;
        const bool saved = state.GetLastSceneSave().succeeded;
        if (m_phase == Phase::Saving)
        {
            if (saved) Generate();
            else Finish(state, false, "Could not save the scene: generation not started.");
            return;
        }
        if (!saved) { Finish(state, false, "Could not apply the new map size to the scene."); return; }
        state.LoadScene(m_scenePath);
        m_phase = Phase::Resizing;
        m_settleFrames = 2;
    }
    else if (m_phase == Phase::Generating)
    {
        if (m_job.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        if (!m_job.get()) { Finish(state, false, "Generation failed: " + m_jobError); return; }
        char summary[256];
        std::snprintf(summary, sizeof(summary),
            "heights %.0f..%.0f m in %.1f s: %zu cells changed; re-seated %zu sculpt edits, %zu placements, "
            "%zu object files, %zu volume edit files, %zu foliage files",
            m_report.lowest, m_report.highest, m_report.seconds, m_report.changedCells,
            m_report.sculptsMoved, m_report.placementsMoved, m_report.objectFilesMoved,
            m_report.volumeEditsMoved, m_report.foliageCellsMoved);
        m_message = summary;
        // Reload from disk without saving (see the header).
        state.SetHasUnsavedChanges(false);
        state.LoadScene(m_scenePath);
        m_phase = Phase::Reloading;
        m_settleFrames = 2;
    }
    else if (!state.IsSceneLoadPending() && --m_settleFrames <= 0)
        Reloaded(state);
}

void TerrainRegeneration::Reloaded(EditorState& state)
{
    auto* manager = FindManager(state.GetScene());
    if (m_phase == Phase::Resizing) { Finish(state, true, m_message); return; }
    if (!manager) { Finish(state, false, "The scene did not load again: " + m_scenePath); return; }
    // The lake plane: over the whole map. Its height stays; the window offers
    // to move it to a new water level.
    if (auto* water = state.GetScene()->FindObjectByName(LakeWaterName); water && !water->Parent)
    {
        const double spanX = double(manager->cellsX) * manager->cellWidth;
        const double spanZ = double(manager->cellsY) * manager->cellDepth;
        const int cells = 2 * m_settings.halfExtentCells + 1;
        const glm::dvec3 position(spanX / 2.0, water->transform.position.y, spanZ / 2.0);
        const glm::vec3 scale(float(cells * spanX), 1.f, float(cells * spanZ));
        if (water->transform.position != position || water->transform.scale != scale)
        {
            water->transform.position = position;
            water->transform.scale = scale;
            state.SetHasUnsavedChanges(true);
        }
    }
    if (m_settings.halfExtentCells == m_sceneExtent) { Finish(state, true, m_message); return; }
    // The new size: the manager's procedural cells (the archive already has
    // it), saved, then loaded again.
    manager->SetProceduralSquare(m_settings.halfExtentCells);
    state.SetHasUnsavedChanges(true);
    if (!state.SaveMainSceneNow())
    {
        Finish(state, false, "Could not apply the new map size to the scene.");
        return;
    }
    m_phase = Phase::SavingSize;
    m_message += "; map resized to " + std::to_string(2 * m_settings.halfExtentCells + 1) + " cells a side";
}

void TerrainRegeneration::Finish(EditorState& state, bool succeeded, std::string message)
{
    m_phase = Phase::Idle;
    m_succeeded = succeeded;
    m_message = std::move(message);
    ++m_finished;
    Log(state, succeeded ? ConsoleView::Level::Build : m_cancel ? ConsoleView::Level::Info : ConsoleView::Level::Error, m_message);
}

float TerrainRegeneration::Fraction() const
{
    std::lock_guard lock(m_progressMutex);
    return m_fraction;
}

std::string TerrainRegeneration::Stage() const
{
    if (m_phase == Phase::Reloading || m_phase == Phase::SavingSize || m_phase == Phase::Resizing) return "Reloading the scene";
    std::lock_guard lock(m_progressMutex);
    return m_stage;
}
}
