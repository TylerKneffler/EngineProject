#include "pch.h"
#include "Editor/State/EditorState.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Core/Scene/Scene.h"
#include "Editor/Core/Mesh/ObjectCombine.h"

#include <filesystem>

// Combine into mesh and mesh booleans in the open scene: the Hierarchy
// selection, the meshes written next to the scene in Combined/
// (Core/Mesh/ObjectCombine.h).
namespace Engine::Editor
{
EditorState::MeshCombinePreview EditorState::PreviewMeshCombine() const
{
    MeshCombinePreview preview;
    if (m_activeSceneAssetDocument || m_activeAnimationDocument || m_prefabDocumentFocused || !m_scene)
    { preview.problem = "Combine works in the open scene (not in a prefab or asset document)."; return preview; }
    if (m_scene->HasStarted()) { preview.problem = "Stop play mode first."; return preview; }
    const auto* selection = GetHierarchySelection();
    preview = PreviewObjectCombine(selection ? *selection : std::vector<Engine::Core::Object*>{});
    if (preview.problem.empty() && m_currentScenePath.empty())
        preview.problem = "Save the scene first (the meshes are written next to it).";
    return preview;
}

Engine::Core::Object* EditorState::CombineSelectionIntoMesh(const MeshCombineSettings& settings, std::string& report)
{
    const MeshCombinePreview preview = PreviewMeshCombine();
    if (!preview.problem.empty()) { report = preview.problem; return nullptr; }
    const std::filesystem::path assets = m_projectSettings.assetsDirectory.empty()
        ? std::filesystem::path("Assets") : std::filesystem::path(m_projectSettings.assetsDirectory);
    const std::filesystem::path folder = std::filesystem::path(m_currentScenePath).parent_path() / "Combined";
    Engine::Core::Object* root = CombineObjects(*m_scene, *GetHierarchySelection(), settings, folder, assets, report);
    if (m_primaryConsole)
        m_primaryConsole->AddLog(root ? ConsoleView::Level::Info : ConsoleView::Level::Warning, "[Combine] " + report);
    if (!root) return nullptr;
    SelectObject(root);
    MarkSceneEdited();
    return root;
}

EditorState::MeshBooleanPreview EditorState::PreviewMeshBoolean() const
{
    MeshBooleanPreview preview;
    if (m_activeSceneAssetDocument || m_activeAnimationDocument || m_prefabDocumentFocused || !m_scene)
    { preview.problem = "Booleans work in the open scene (not in a prefab or asset document)."; return preview; }
    if (m_scene->HasStarted()) { preview.problem = "Stop play mode first."; return preview; }
    const auto* selection = GetHierarchySelection();
    preview = PreviewObjectBoolean(selection ? *selection : std::vector<Engine::Core::Object*>{});
    if (preview.problem.empty() && m_currentScenePath.empty())
        preview.problem = "Save the scene first (the meshes are written next to it).";
    return preview;
}

Engine::Core::Object* EditorState::BooleanSelection(const MeshBooleanSettings& settings, std::string& report)
{
    const MeshBooleanPreview preview = PreviewMeshBoolean();
    if (!preview.problem.empty()) { report = preview.problem; return nullptr; }
    const std::filesystem::path assets = m_projectSettings.assetsDirectory.empty()
        ? std::filesystem::path("Assets") : std::filesystem::path(m_projectSettings.assetsDirectory);
    const std::filesystem::path folder = std::filesystem::path(m_currentScenePath).parent_path() / "Combined";
    Engine::Core::Object* root = BooleanObjects(*m_scene, *GetHierarchySelection(), settings, folder, assets, report);
    if (m_primaryConsole)
        m_primaryConsole->AddLog(root ? ConsoleView::Level::Info : ConsoleView::Level::Warning, "[Boolean] " + report);
    if (!root) return nullptr;
    SelectObject(root);
    MarkSceneEdited();
    return root;
}
}
