#pragma once

#include "Editor/UI/Shell/GuiEditorUi.h"

namespace Engine::Editor
{
class EditorState;
class GameBuildManager;
enum class PlayState;

// Draws package-neutral editor panels through Gui.h and owns their close-time
// resource cleanup plus the Project Preferences window.
class PanelHost
{
public:
    static void RegisterToolbarSettings();
    static void ResetToolbarLayout();
    void Draw(EditorState& state);
    void ReserveToolbar(EditorState& state);
    void DrawToolbar(EditorState& state, PlayState playState,
        GameBuildManager* buildManager);

private:
    void DrawPanels(EditorState& state);
    void DrawPreferences(EditorState& state);

    GuiEditorUi m_ui;
};
}
