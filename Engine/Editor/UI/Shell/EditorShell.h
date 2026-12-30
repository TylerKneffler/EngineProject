#pragma once

#include "Editor/UI/Shell/MainMenu.h"
#include "Editor/UI/Shell/PanelHost.h"
#include "Editor/UI/Shell/SceneLoadWarningPopup.h"

namespace Engine::Editor
{
class EditorState;
class GameBuildManager;
enum class PlayState;

// The editor's windows, drawn through Gui.h: the same with every UI package. Feature-specific drawing
// and state live in the menu and panel-host components.
class EditorShell
{
public:
    explicit EditorShell(EditorState* state);

    // Keyboard commands, then the whole editor.
    void Draw(PlayState playState);
    void SetGameBuildManager(GameBuildManager* manager)
    {
        m_gameBuildManager = manager;
    }

private:
    void HandleShortcuts(PlayState playState);
    void Render(PlayState playState);
    EditorState* m_state = nullptr;
    GameBuildManager* m_gameBuildManager = nullptr;
    MainMenu m_mainMenu;
    PanelHost m_panelHost;
    SceneLoadWarningPopup m_sceneLoadWarningPopup;
};
}
