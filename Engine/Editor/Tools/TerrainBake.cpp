#include "pch.h"
#include "Editor/Tools/TerrainBake.h"

#include "Core/Renderers/IEditorRenderer.h"
#include "Core/Scene/Object.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/Core/View/Views/PropertiesView.h"
#include "Editor/State/EditorState.h"

#include <chrono>

namespace Engine::Editor
{
using Engine::Components::TerrainManager;

namespace
{
// Cells are written for about this long each frame, one at least.
constexpr std::chrono::milliseconds FrameBudget(30);
}

TerrainBake& EditorState::GetTerrainBake()
{
    if (!m_terrainBake) m_terrainBake = std::make_shared<TerrainBake>();
    return *m_terrainBake;
}

bool TerrainBake::Start(Engine::Scene::Scene& scene, TerrainManager& manager, std::string& error)
{
    if (IsRunning()) { error = "A terrain is already baking. 'engine job wait' waits for it, 'engine job cancel' stops it."; return false; }
    if (!scene.TryGetObjectPath(manager.Owner, m_path)) { error = "The terrain is not in the scene."; return false; }
    m_choseDirectory = manager.ChooseRuntimeBakeDirectory();
    m_bake = manager.BeginRuntimeBake();
    if (!m_bake)
    {
        error = manager.DescribeRuntimeBake(false);
        if (m_choseDirectory) manager.runtimeBakeDirectory.clear();
        return false;
    }
    m_scene = &scene;
    m_manager = &manager;
    m_directory = manager.runtimeBakeDirectory;
    m_cancel = m_succeeded = false;
    m_message.clear();
    return true;
}

void TerrainBake::Update(EditorState& state)
{
    if (!m_bake) return;
    TerrainManager* manager = nullptr;
    if (m_scene == state.GetScene() || m_scene == state.GetActiveDocumentScene())
        if (auto* object = m_scene->FindObjectByPath(m_path)) manager = object->GetComponent<TerrainManager>();
    if (manager != m_manager) manager = nullptr;
    if (!manager) { Finish(state, nullptr, "The terrain bake was stopped: its scene was edited or closed."); return; }
    if (m_cancel) { Finish(state, manager, "The terrain bake was stopped. Nothing was written."); return; }
    const auto until = std::chrono::steady_clock::now() + FrameBudget;
    bool more = true;
    while (more && std::chrono::steady_clock::now() < until) more = manager->StepRuntimeBake(*m_bake);
    if (auto* renderer = state.GetRenderer()) renderer->MarkDirty();    // the next frame
    if (more) return;
    m_succeeded = TerrainManager::GetRuntimeBakeStatus(*m_bake).succeeded;
    Finish(state, manager, manager->DescribeRuntimeBake(m_succeeded));
}

void TerrainBake::Finish(EditorState& state, TerrainManager* manager, std::string message)
{
    m_bake.reset();     // removes what is half written
    m_message = std::move(message);
    if (manager && !m_succeeded && m_choseDirectory) manager->runtimeBakeDirectory.clear();
    if (manager && m_succeeded)
        if (auto* properties = state.GetProperties()) properties->NotifyEdited(*manager->Owner);
    if (auto* console = state.GetConsole())
        console->AddLog(m_succeeded ? ConsoleView::Level::Info : m_cancel ? ConsoleView::Level::Warning : ConsoleView::Level::Error,
            "[Terrain] " + m_message);
}

float TerrainBake::Fraction() const
{
    if (!m_bake) return 0.f;
    const auto status = TerrainManager::GetRuntimeBakeStatus(*m_bake);
    return status.total ? static_cast<float>(status.done) / static_cast<float>(status.total) : 0.f;
}

std::string TerrainBake::Stage() const
{
    if (!m_bake) return {};
    const auto status = TerrainManager::GetRuntimeBakeStatus(*m_bake);
    return std::to_string(status.done) + " of " + std::to_string(status.total) + " cells";
}
}
