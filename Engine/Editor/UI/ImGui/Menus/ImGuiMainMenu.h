#pragma once
#include <deque>
#include <memory>
#include <string>

#include "Editor/Tools/AssetGeneratorRunner.h"
#include "Editor/UI/ImGui/ImGuiEditorUi.h"
#include "Editor/Tools/TerrainGeneratorWindow.h"
#include "Editor/Tools/MeshCombineWindow.h"
#include "Editor/Tools/MeshBooleanWindow.h"
#include "Editor/Tools/ImpostorBakeWindow.h"
#include "Editor/Tools/TreeToolsWindow.h"

namespace Engine::Editor
{
class EditorState;
class GameBuildManager;
enum class PlayState;

// Owns ImGui's editor commands, view menu, and play-state controls.
class ImGuiMainMenu
{
public:
    void Draw(EditorState& state, PlayState playState,
        GameBuildManager* buildManager) const;

private:
    void DrawFileMenu(EditorState& state, PlayState playState,
        GameBuildManager* buildManager) const;
    void DrawViewsMenu(EditorState& state) const;
    // Tools > Settings: what the toolbar shows.
    void DrawToolbarSettings(EditorState& state) const;
    void DrawRenderingMenu(EditorState& state, PlayState playState) const;
    void OpenPanel(EditorState& state, const char* type) const;
    // The toolbar's controls, the tool windows and
    // Tools > Asset generators (the engine's and the project's tools/generate_*.py, cook_*.py).
    void DrawToolsMenu(EditorState& state, PlayState playState,
        GameBuildManager* buildManager) const;
    mutable ImGuiEditorUi m_ui;
    void PollAssetGenerators(EditorState& state) const;
    mutable std::unique_ptr<AssetGeneratorRunner> m_generators;
    // Tools > Terrain generator (map-scale base heights).
    mutable std::unique_ptr<TerrainGeneratorWindow> m_terrainGenerator;
    // Tools > Combine into mesh (and the Hierarchy's Combine Into Mesh).
    mutable std::unique_ptr<MeshCombineWindow> m_meshCombine;
    // Tools > Mesh boolean.
    mutable std::unique_ptr<MeshBooleanWindow> m_meshBoolean;
    // Tools > Bake impostors.
    mutable std::unique_ptr<ImpostorBakeWindow> m_impostorBake;
    // Tools > Tree tools.
    mutable std::unique_ptr<TreeToolsWindow> m_treeTools;
    mutable std::deque<AssetGeneratorRunner::Generator> m_generatorQueue;
    mutable bool m_openNewAnimationPopup = false;
    mutable char m_newAnimationName[128]{};
    mutable std::string m_newAnimationError;
};
}
