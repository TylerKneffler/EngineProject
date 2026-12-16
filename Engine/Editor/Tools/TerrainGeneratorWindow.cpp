#include "pch.h"
#include "Editor/Tools/TerrainGeneratorWindow.h"
#include "Editor/Tools/TerrainRegeneration.h"
#include "Editor/State/EditorState.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/Core/View/Views/Scene/SceneGeneratorGizmos.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "imgui.h"

#include <cmath>
#include <cstdio>
#include <vector>

namespace Engine::Editor
{
namespace
{
using Engine::Components::TerrainManager;
using Engine::Serialization::JsonValue;

// The scene object whose plane fills the lakes (build_landscape_demo.py):
// moved to the new water level.
const char* const LakeWaterName = "Lake water";

TerrainManager* FindManager(Engine::Scene::Scene* scene)
{
    if (!scene) return nullptr;
    for (const auto& object : scene->GetObjects())
        if (auto* manager = object ? object->GetComponent<TerrainManager>() : nullptr) return manager;
    return nullptr;
}

}

void TerrainGeneratorWindow::Open(EditorState& state)
{
    m_open = true;
    if (!state.GetTerrainRegeneration().IsRunning()) Prefill(state);
}

void TerrainGeneratorWindow::Prefill(EditorState& state)
{
    const auto source = ReadTerrainGenerator(state);
    m_manager = source.manager;
    m_fromBlock = source.fromScene;
    m_paths = source.paths;
    m_status = source.problem;
    if (!source.problem.empty()) return;
    m_settings = source.settings;
    // Opening the window is not an edit: a scene without a block gets one
    // on the first change (or on Generate).
    m_written = m_fromBlock ? source.stored : m_settings;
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
    std::string error;
    if (!state.GetTerrainRegeneration().Start(state, ReadTerrainGenerator(state), m_settings, error)) m_status = error;
    // The settings went into the scene's block with it.
    m_written = m_settings;
    m_fromBlock = true;
}

void TerrainGeneratorWindow::Draw(EditorState& state)
{
    auto& generation = state.GetTerrainRegeneration();
    const bool idle = !generation.IsRunning();
    if (m_shownRun != generation.GetFinished())
    {
        m_shownRun = generation.GetFinished();
        Prefill(state);
        m_status = generation.GetMessage();
    }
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
    if (!idle)
    {
        ImGui::ProgressBar(generation.Fraction(), ImVec2(-1, 0), generation.Stage().c_str());
        if (ImGui::Button("Cancel")) generation.Cancel();
    }
    if (!m_status.empty()) ImGui::TextWrapped("%s", m_status.c_str());
    ImGui::End();
}
}
