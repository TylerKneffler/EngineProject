#include "pch.h"
#include "Engine/Editor/Tools/TerrainGeneratorWindow.h"
#include "Engine/Editor/State/EditorState.h"
#include "Engine/Editor/Core/View/Views/ConsoleView.h"
#include "Engine/Editor/Core/View/Views/Scene/SceneGeneratorGizmos.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "imgui.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
#include <filesystem>
#include <fstream>

namespace Engine::Editor
{
namespace
{
using Engine::Components::TerrainManager;
using Engine::Serialization::JsonValue;

// The scene object whose plane fills the lakes (build_landscape_demo.py):
// moved to the new water level and resized with the map.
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
}

void TerrainGeneratorWindow::Open(EditorState& state)
{
    m_open = true;
    if (m_phase == Phase::Idle) Prefill(state);
}

void TerrainGeneratorWindow::Prefill(EditorState& state)
{
    m_paths = {};
    m_status.clear();
    auto* manager = FindManager(state.GetScene());
    m_manager = manager;
    m_fromBlock = false;
    if (!manager || manager->heightArchive.empty())
    {
        m_status = "The open scene has no terrain manager with a height archive (e.g. the landscape demo).";
        return;
    }
    m_paths.heights = Resolve(manager->heightArchive);
    m_paths.objectArchive = Resolve(manager->objectArchive);
    m_paths.cellData = manager->cellDataDirectory;
    m_sceneExtent = manager->ArchiveHalfExtent();
    // The map's own settings where the scene has them; otherwise the defaults
    // with the water level of the scene's lake plane, where it has one.
    m_settings = {};
    if (manager->generatorSettings)
    {
        m_settings = *manager->generatorSettings;
        m_fromBlock = true;
    }
    else if (const auto* water = state.GetScene()->FindObjectByName(LakeWaterName))
        m_settings.waterLevel = static_cast<float>(water->transform.GetWorldPositionD().y);
    m_written = m_settings;
    // The size and play area of the archive as it is (a block written before
    // a command-line run may be behind it).
    if (m_sceneExtent > 0) m_settings.halfExtentCells = m_sceneExtent;
    std::ifstream file(m_paths.heights, std::ios::binary);
    char header[44]{};
    if (file.read(header, sizeof(header)))
    {
        int32_t fine = 0;
        std::memcpy(&fine, header + 36, 4);
        if (fine >= 0 && fine <= m_settings.halfExtentCells) m_settings.fineHalfExtentCells = fine;
    }
    // Opening the window is not an edit: a scene without a block gets one
    // on the first change (or on Generate).
    if (!m_fromBlock) m_written = m_settings;
}

void TerrainGeneratorWindow::SyncWithScene(EditorState& state)
{
    auto* manager = FindManager(state.GetScene());
    if (manager != m_manager) { Prefill(state); return; }
    if (!manager || m_paths.heights.empty()) return;
    if (manager->generatorSettings && *manager->generatorSettings != m_written)
    {
        // Changed outside the window: undo, redo or a reload.
        m_settings = m_written = *manager->generatorSettings;
        m_fromBlock = true;
    }
    else if (!manager->generatorSettings && m_fromBlock)
        Prefill(state);   // undone back to before the block existed
    else if (m_settings != m_written)
    {
        // Edited here or by a Scene View handle: into the block, as a scene
        // edit (one undo step once the drag ends).
        manager->generatorSettings = m_settings;
        m_written = m_settings;
        m_fromBlock = true;
        state.ReportSceneEditInProgress(true);
    }
}

void TerrainGeneratorWindow::DrawFeatures()
{
    auto& s = m_settings;
    const auto drag = [](const char* label, double& value, float speed, double low, double high,
                          const char* format = "%.0f m") {
        return ImGui::DragScalar(label, ImGuiDataType_Double, &value, speed, &low, &high, format);
    };
    const auto drag2 = [](const char* label, double& x, double& z) {
        double pair[2] = {x, z};
        const double low = -1e6, high = 1e6;
        if (!ImGui::DragScalarN(label, ImGuiDataType_Double, pair, 2, 2.f, &low, &high, "%.0f")) return false;
        x = pair[0];
        z = pair[1];
        return true;
    };
    const auto tip = [](const char* text) { if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text); };
    ImGui::TextDisabled("Features (map metres; dragged in the Scene View while this window is open)");
    if (ImGui::CollapsingHeader("Start and lowland"))
    {
        ImGui::PushID("start");
        drag2("Start (x, z)", s.startX, s.startZ);
        tip("The centre of the lowland valley and its dry start pad; the ranges ring it.");
        drag("Lowland radius", s.lowlandRadius, 2.f, 10.0, 20000.0);
        tip("The valley floor blended in around the start.");
        drag("Start pad radius", s.startPadRadius, .5f, 0.0, 2000.0);
        tip("Kept at least 7 m above the water.");
        ImGui::PopID();
    }
    if (ImGui::CollapsingHeader("Lowland hills"))
    {
        ImGui::PushID("hills");
        drag("Height", s.hillHeight, .5f, 0.0, 2000.0);
        drag("Clear inside (start)", s.hillClearInner, 2.f, 0.0, 50000.0);
        tip("No hills within this distance of the start; full height from the next.");
        drag("Clear until", s.hillClearOuter, 2.f, 0.0, 50000.0);
        drag("Reach (fade start)", s.hillReachInner, 2.f, 0.0, 50000.0);
        tip("Hills fade out between these two distances from the start.");
        drag("Reach (fade end)", s.hillReachOuter, 2.f, 0.0, 50000.0);
        ImGui::PopID();
    }
    if (ImGui::CollapsingHeader("Escarpment"))
    {
        ImGui::PushID("escarpment");
        drag2("Centre (x, z)", s.escarpmentX, s.escarpmentZ);
        const double length = std::hypot(s.escarpmentFacingX, s.escarpmentFacingZ);
        float degrees = length > 1e-9
            ? float(std::atan2(s.escarpmentFacingZ, s.escarpmentFacingX) * 57.29577951308232) : 90.f;
        if (ImGui::DragFloat("Facing", &degrees, .5f, -360.f, 360.f, "%.0f deg"))
        {
            s.escarpmentFacingX = std::cos(double(degrees) / 57.29577951308232);
            s.escarpmentFacingZ = std::sin(double(degrees) / 57.29577951308232);
        }
        tip("The way the cliff face looks, towards its low side (0: +X, 90: +Z). The plateau lies behind.");
        drag("Height", s.escarpmentHeight, .5f, 0.0, 2000.0);
        drag("Half length", s.escarpmentHalfLength, 2.f, 10.0, 20000.0);
        drag("Back", s.escarpmentBack, 2.f, 130.0, 20000.0);
        tip("How far the plateau reaches behind the face before it falls back to the ground.");
        ImGui::PopID();
    }
    if (ImGui::CollapsingHeader("Lakes"))
    {
        int remove = -1;
        for (size_t i = 0; i < s.lakeBasins.size(); ++i)
        {
            auto& lake = s.lakeBasins[i];
            ImGui::PushID(int(i));
            ImGui::Text("Lake %zu", i + 1);
            ImGui::SameLine();
            if (ImGui::SmallButton("Remove")) remove = int(i);
            drag2("Centre (x, z)", lake.x, lake.z);
            drag("Radius", lake.radius, 2.f, 10.0, 20000.0);
            drag("Depth", lake.depth, .2f, 0.0, 500.0);
            tip("The deepest floor below the water level.");
            drag("Shoreline noise", lake.shoreline, .005f, 0.0, 2.0, "%.2f");
            tip("How far the shore wanders, as a fraction of the radius.");
            ImGui::PopID();
        }
        if (remove >= 0) s.lakeBasins.erase(s.lakeBasins.begin() + remove);
        if (ImGui::Button("Add lake"))
        {
            Engine::Components::LandscapeLake lake;
            lake.x = s.startX + s.lowlandRadius + 400.0;
            lake.z = s.startZ;
            lake.radius = 300.0;
            s.lakeBasins.push_back(lake);
        }
        ImGui::TextDisabled("Each lake's shoreline noise follows its place in the list.");
    }
}

void TerrainGeneratorWindow::DrawWaterOffer(EditorState& state)
{
    auto* scene = state.GetScene();
    auto* water = scene ? scene->FindObjectByName(LakeWaterName) : nullptr;
    if (!water || water->Parent) return;
    const float lake = static_cast<float>(water->transform.position.y);
    const float level = m_settings.waterLevel;
    if (std::abs(lake - level) < .005f || (m_keptWater == level && m_keptLake == lake)) return;
    // The explorer's flight floor keeps its offset from the water (1.2 m on
    // the landscape demo).
    std::vector<Engine::Core::Component*> controllers;
    for (const auto& object : scene->GetObjects())
        if (object)
            for (auto* component : object->Components)
                if (component && component->GetTypeName() == "FirstPersonController") controllers.push_back(component);
    ImGui::Separator();
    ImGui::TextWrapped("The water level (%.1f m) differs from the \"%s\" plane (%.1f m)%s.", level, LakeWaterName, lake,
        controllers.empty() ? "" : " and the explorer's flight floor follows the plane");
    if (ImGui::Button("Move the water plane and flight floor"))
    {
        const double delta = double(level) - double(lake);
        water->transform.position.y = level;
        for (auto* controller : controllers)
        {
            const auto fields = controller->SerializeFields();
            if (!fields.Has("flightMinimumHeight")) continue;
            const float floor = fields["flightMinimumHeight"].AsFloat();
            if (floor < -1e8f) continue;   // no floor set
            controller->Deserialize(JsonValue::MakeObject().Set("flightMinimumHeight",
                JsonValue(float(double(floor) + delta))));
        }
        state.ReportSceneEditInProgress(true);
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Moves \"%s\" to the water level and every FirstPersonController's flight minimum height by "
            "the same amount (one undo step).", LakeWaterName);
    ImGui::SameLine();
    if (ImGui::Button("Keep"))
    {
        m_keptWater = level;
        m_keptLake = lake;
    }
}

void TerrainGeneratorWindow::Start(EditorState& state)
{
    // The settings go with the scene, so it reopens with the map's values.
    if (auto* manager = FindManager(state.GetScene()))
    {
        manager->generatorSettings = m_settings;
        m_written = m_settings;
        m_fromBlock = true;
    }
    if (!state.SaveMainSceneNow())
    {
        m_status = "Could not save the scene: generation not started.";
        return;
    }
    m_scenePath = state.GetCurrentScenePath();
    m_cancel = false;
    m_fraction = 0.f;
    m_stage = "Starting";
    m_jobError.clear();
    m_report = {};
    m_phase = Phase::Generating;
    const auto settings = m_settings;
    const auto paths = m_paths;
    m_job = std::async(std::launch::async, [this, settings, paths] {
        return Engine::Components::GenerateLandscape(settings, paths, m_jobError,
            [this](float fraction, const char* stage) {
                std::lock_guard lock(m_progressMutex);
                m_fraction = fraction;
                m_stage = stage;
            }, &m_cancel, &m_report);
    });
}

void TerrainGeneratorWindow::Draw(EditorState& state)
{
    // The steps after generating run whether or not the window is open.
    auto* console = state.GetConsole();
    const auto log = [&](ConsoleView::Level level, const std::string& text) {
        if (console) console->AddLog(level, "[Terrain generator] " + text);
    };
    if (m_phase == Phase::Generating && m_job.valid() &&
        m_job.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
    {
        if (m_job.get())
        {
            char summary[256];
            std::snprintf(summary, sizeof(summary),
                "heights %.0f..%.0f m in %.1f s: %zu cells changed; re-seated %zu sculpt edits, %zu placements, "
                "%zu object files, %zu volume edit files, %zu foliage files",
                m_report.lowest, m_report.highest, m_report.seconds, m_report.changedCells,
                m_report.sculptsMoved, m_report.placementsMoved, m_report.objectFilesMoved,
                m_report.volumeEditsMoved, m_report.foliageCellsMoved);
            m_status = summary;
            log(ConsoleView::Level::Build, summary);
            // Reload from disk without saving (see the header).
            state.SetHasUnsavedChanges(false);
            state.LoadScene(m_scenePath);
            m_phase = Phase::Reloading;
            m_settleFrames = 2;
        }
        else
        {
            m_status = "Generation failed: " + m_jobError;
            log(ConsoleView::Level::Error, m_status);
            m_phase = Phase::Idle;
        }
    }
    else if ((m_phase == Phase::Reloading || m_phase == Phase::ReloadingResized) && !state.IsSceneLoadPending() &&
        --m_settleFrames <= 0)
    {
        // The lake plane: over the whole map. Its height stays; the window
        // offers to move it to a new water level (DrawWaterOffer).
        auto* manager = FindManager(state.GetScene());
        if (auto* water = state.GetScene()->FindObjectByName(LakeWaterName); water && manager &&
            m_phase == Phase::Reloading && !water->Parent)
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
        if (m_phase == Phase::Reloading && m_settings.halfExtentCells != m_sceneExtent)
        {
            // The new size: the manager's procedural cells (the archive
            // already has it), saved, then loaded again.
            if (auto* manager = FindManager(state.GetScene()))
            {
                manager->SetProceduralSquare(m_settings.halfExtentCells);
                state.SetHasUnsavedChanges(true);
                if (state.SaveMainSceneNow())
                {
                    state.LoadScene(m_scenePath);
                    m_sceneExtent = m_settings.halfExtentCells;
                    m_phase = Phase::ReloadingResized;
                    m_settleFrames = 2;
                    log(ConsoleView::Level::Build, "map resized to " +
                        std::to_string(2 * m_settings.halfExtentCells + 1) + " cells a side");
                    return;
                }
            }
            log(ConsoleView::Level::Error, "could not apply the new map size to the scene");
        }
        m_phase = Phase::Idle;
        Prefill(state);
    }

    const bool idle = m_phase == Phase::Idle;
    if (m_open && idle) SyncWithScene(state);
    // The Scene View's feature handles, while the window is open.
    SceneGeneratorGizmos::Publish(state.GetScene(), m_open && idle && !m_paths.heights.empty() ? &m_settings : nullptr);
    if (!m_open) return;
    ImGui::SetNextWindowSize(ImVec2(460, 0), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Terrain generator", &m_open))
    {
        ImGui::End();
        return;
    }
    if (!idle) ImGui::BeginDisabled();
    auto& s = m_settings;
    ImGui::TextWrapped("Regenerates the map's base heights for the open scene's terrain. Paint stays; placed "
        "objects, sculpts, volume edits and painted foliage move with the ground. The scene is saved first "
        "and reloaded after.");
    ImGui::Separator();
    ImGui::DragInt("Map half size (cells)", &s.halfExtentCells, .2f, 4, 400);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("The map is 2n + 1 cells of 128 m a side (94: 24.2 km).");
    ImGui::DragInt("Play area half size (cells)", &s.fineHalfExtentCells, .2f, 0, s.halfExtentCells);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Stored at 4 m with fine detail; the rest at 16 m.");
    s.fineHalfExtentCells = std::clamp(s.fineHalfExtentCells, 0, s.halfExtentCells);
    ImGui::InputInt("Seed", &s.seed);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("0 is the demo map; any other varies every noise.");
    ImGui::SliderFloat("Relief", &s.relief, .1f, 2.f, "%.2f");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Height of the ranges (1: peaks up to about 1.9 km).");
    ImGui::SliderFloat("Erosion", &s.erosion, 0.f, 1.f, "%.2f droplets / texel");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Droplet hydraulic erosion over the 16 m field (0.2 default; 0 none).");
    ImGui::DragFloat("Water level (m)", &s.waterLevel, .5f, -500.f, 500.f, "%.1f");
    ImGui::Checkbox("Lakes", &s.lakes);
    ImGui::SameLine();
    ImGui::Checkbox("Lowland hills", &s.hills);
    ImGui::SameLine();
    ImGui::Checkbox("Escarpment", &s.escarpment);
    DrawFeatures();
    ImGui::Separator();
    ImGui::TextDisabled("Heights: %s", m_paths.heights.empty() ? "(none)" : m_paths.heights.c_str());
    ImGui::TextDisabled("Cell data: %s", m_paths.cellData.empty() ? "(none)" : m_paths.cellData.c_str());
    if (ImGui::Button("Defaults"))
    {
        const auto extent = s.halfExtentCells;
        s = {};
        s.halfExtentCells = extent;
    }
    ImGui::SameLine();
    if (ImGui::Button("Refresh from scene")) Prefill(state);
    ImGui::SameLine();
    const bool ready = !m_paths.heights.empty();
    if (!ready) ImGui::BeginDisabled();
    if (ImGui::Button("Generate")) Start(state);
    if (!ready) ImGui::EndDisabled();
    if (!idle) ImGui::EndDisabled();
    if (idle && !m_paths.heights.empty()) DrawWaterOffer(state);
    if (m_phase == Phase::Generating)
    {
        float fraction;
        std::string stage;
        {
            std::lock_guard lock(m_progressMutex);
            fraction = m_fraction;
            stage = m_stage;
        }
        ImGui::ProgressBar(fraction, ImVec2(-1, 0), stage.c_str());
        if (ImGui::Button("Cancel")) m_cancel = true;
    }
    else if (m_phase != Phase::Idle)
        ImGui::TextUnformatted("Reloading the scene...");
    if (!m_status.empty()) ImGui::TextWrapped("%s", m_status.c_str());
    ImGui::End();
}
}
