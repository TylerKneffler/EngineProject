#include "pch.h"
#include "Editor/Tools/TerrainGeneratorWindow.h"
#include "Editor/Tools/TerrainRegeneration.h"
#include "Editor/State/EditorState.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/Core/View/Views/Scene/SceneGeneratorGizmos.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/UI/Gui/Gui.h"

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
        return Gui::DragScalar(label, GuiDataType_Double, &value, speed, &low, &high, format);
    };
    const auto drag2 = [](const char* label, double& x, double& z) {
        double pair[2] = {x, z};
        const double low = -1e6, high = 1e6;
        if (!Gui::DragScalarN(label, GuiDataType_Double, pair, 2, 2.f, &low, &high, "%.0f")) return false;
        x = pair[0];
        z = pair[1];
        return true;
    };
    const auto tip = [](const char* text) { if (Gui::IsItemHovered()) Gui::SetTooltip("%s", text); };
    Gui::TextDisabled("Features (map metres; dragged in the Scene View while this window is open)");
    if (Gui::CollapsingHeader("Start and lowland"))
    {
        Gui::PushID("start");
        drag2("Start (x, z)", s.startX, s.startZ);
        tip("The centre of the lowland valley and its dry start pad; the ranges ring it.");
        drag("Lowland radius", s.lowlandRadius, 2.f, 10.0, 20000.0);
        tip("The valley floor blended in around the start.");
        drag("Start pad radius", s.startPadRadius, .5f, 0.0, 2000.0);
        tip("Kept at least 7 m above the water.");
        Gui::PopID();
    }
    if (Gui::CollapsingHeader("Lowland hills"))
    {
        Gui::PushID("hills");
        drag("Height", s.hillHeight, .5f, 0.0, 2000.0);
        drag("Clear inside (start)", s.hillClearInner, 2.f, 0.0, 50000.0);
        tip("No hills within this distance of the start; full height from the next.");
        drag("Clear until", s.hillClearOuter, 2.f, 0.0, 50000.0);
        drag("Reach (fade start)", s.hillReachInner, 2.f, 0.0, 50000.0);
        tip("Hills fade out between these two distances from the start.");
        drag("Reach (fade end)", s.hillReachOuter, 2.f, 0.0, 50000.0);
        Gui::PopID();
    }
    if (Gui::CollapsingHeader("Escarpment"))
    {
        Gui::PushID("escarpment");
        drag2("Centre (x, z)", s.escarpmentX, s.escarpmentZ);
        const double length = std::hypot(s.escarpmentFacingX, s.escarpmentFacingZ);
        float degrees = length > 1e-9
            ? float(std::atan2(s.escarpmentFacingZ, s.escarpmentFacingX) * 57.29577951308232) : 90.f;
        if (Gui::DragFloat("Facing", &degrees, .5f, -360.f, 360.f, "%.0f deg"))
        {
            s.escarpmentFacingX = std::cos(double(degrees) / 57.29577951308232);
            s.escarpmentFacingZ = std::sin(double(degrees) / 57.29577951308232);
        }
        tip("The way the cliff face looks, towards its low side (0: +X, 90: +Z). The plateau lies behind.");
        drag("Height", s.escarpmentHeight, .5f, 0.0, 2000.0);
        drag("Half length", s.escarpmentHalfLength, 2.f, 10.0, 20000.0);
        drag("Back", s.escarpmentBack, 2.f, 130.0, 20000.0);
        tip("How far the plateau reaches behind the face before it falls back to the ground.");
        Gui::PopID();
    }
    if (Gui::CollapsingHeader("Lakes"))
    {
        int remove = -1;
        for (size_t i = 0; i < s.lakeBasins.size(); ++i)
        {
            auto& lake = s.lakeBasins[i];
            Gui::PushID(int(i));
            Gui::Text("Lake %zu", i + 1);
            Gui::SameLine();
            if (Gui::SmallButton("Remove")) remove = int(i);
            drag2("Centre (x, z)", lake.x, lake.z);
            drag("Radius", lake.radius, 2.f, 10.0, 20000.0);
            drag("Depth", lake.depth, .2f, 0.0, 500.0);
            tip("The deepest floor below the water level.");
            drag("Shoreline noise", lake.shoreline, .005f, 0.0, 2.0, "%.2f");
            tip("How far the shore wanders, as a fraction of the radius.");
            Gui::PopID();
        }
        if (remove >= 0) s.lakeBasins.erase(s.lakeBasins.begin() + remove);
        if (Gui::Button("Add lake"))
        {
            Engine::Components::LandscapeLake lake;
            lake.x = s.startX + s.lowlandRadius + 400.0;
            lake.z = s.startZ;
            lake.radius = 300.0;
            s.lakeBasins.push_back(lake);
        }
        Gui::TextDisabled("Each lake's shoreline noise follows its place in the list.");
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
    Gui::Separator();
    Gui::TextWrapped("The water level (%.1f m) differs from the \"%s\" plane (%.1f m)%s.", level, LakeWaterName, lake,
        controllers.empty() ? "" : " and the explorer's flight floor follows the plane");
    if (Gui::Button("Move the water plane and flight floor"))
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
    if (Gui::IsItemHovered())
        Gui::SetTooltip("Moves \"%s\" to the water level and every FirstPersonController's flight minimum height by "
            "the same amount (one undo step).", LakeWaterName);
    Gui::SameLine();
    if (Gui::Button("Keep"))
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
    Gui::SetNextWindowSize(GuiVec2(460, 0), GuiCond_FirstUseEver);
    if (!Gui::Begin("Terrain generator", &m_open))
    {
        Gui::End();
        return;
    }
    if (!idle) Gui::BeginDisabled();
    auto& s = m_settings;
    Gui::TextWrapped("Regenerates the map's base heights for the open scene's terrain. Paint stays; placed "
        "objects, sculpts, volume edits and painted foliage move with the ground. The scene is saved first "
        "and reloaded after.");
    Gui::Separator();
    Gui::DragInt("Map half size (cells)", &s.halfExtentCells, .2f, 4, 400);
    if (Gui::IsItemHovered())
        Gui::SetTooltip("The map is 2n + 1 cells of 128 m a side (94: 24.2 km).");
    Gui::DragInt("Play area half size (cells)", &s.fineHalfExtentCells, .2f, 0, s.halfExtentCells);
    if (Gui::IsItemHovered()) Gui::SetTooltip("Stored at 4 m with fine detail; the rest at 16 m.");
    s.fineHalfExtentCells = std::clamp(s.fineHalfExtentCells, 0, s.halfExtentCells);
    Gui::InputInt("Seed", &s.seed);
    if (Gui::IsItemHovered()) Gui::SetTooltip("0 is the demo map; any other varies every noise.");
    Gui::SliderFloat("Relief", &s.relief, .1f, 2.f, "%.2f");
    if (Gui::IsItemHovered()) Gui::SetTooltip("Height of the ranges (1: peaks up to about 1.9 km).");
    Gui::SliderFloat("Erosion", &s.erosion, 0.f, 1.f, "%.2f droplets / texel");
    if (Gui::IsItemHovered()) Gui::SetTooltip("Droplet hydraulic erosion over the 16 m field (0.2 default; 0 none).");
    Gui::DragFloat("Water level (m)", &s.waterLevel, .5f, -500.f, 500.f, "%.1f");
    Gui::Checkbox("Lakes", &s.lakes);
    Gui::SameLine();
    Gui::Checkbox("Lowland hills", &s.hills);
    Gui::SameLine();
    Gui::Checkbox("Escarpment", &s.escarpment);
    DrawFeatures();
    Gui::Separator();
    Gui::TextDisabled("Heights: %s", m_paths.heights.empty() ? "(none)" : m_paths.heights.c_str());
    Gui::TextDisabled("Cell data: %s", m_paths.cellData.empty() ? "(none)" : m_paths.cellData.c_str());
    if (Gui::Button("Defaults"))
    {
        const auto extent = s.halfExtentCells;
        s = {};
        s.halfExtentCells = extent;
    }
    Gui::SameLine();
    if (Gui::Button("Refresh from scene")) Prefill(state);
    Gui::SameLine();
    const bool ready = !m_paths.heights.empty();
    if (!ready) Gui::BeginDisabled();
    if (Gui::Button("Generate")) Start(state);
    if (!ready) Gui::EndDisabled();
    if (!idle) Gui::EndDisabled();
    if (idle && !m_paths.heights.empty()) DrawWaterOffer(state);
    if (!idle)
    {
        Gui::ProgressBar(generation.Fraction(), GuiVec2(-1, 0), generation.Stage().c_str());
        if (Gui::Button("Cancel")) generation.Cancel();
    }
    if (!m_status.empty()) Gui::TextWrapped("%s", m_status.c_str());
    Gui::End();
}
}
