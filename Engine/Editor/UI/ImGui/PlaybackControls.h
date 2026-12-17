#pragma once

#include "Editor/GameBuildManager.h"
#include "Editor/State/EditorState.h"

namespace Engine::Editor
{
// Play, pause and stop, of the toolbar and the Tools menu: the open animation
// while its editor has the focus, else the game.
struct PlaybackControls
{
    PlaybackControls(EditorState& editor, PlayState play, GameBuildManager* builds)
        : state(editor), playState(play), buildManager(builds), animation(editor.IsAnimationEditorFocused()) {}

    bool ShowsPause() const
    { return animation ? state.IsAnimationPlaying() : playState == PlayState::Playing; }
    bool CanToggle() const
    {
        return animation ? state.CanToggleAnimationPlayback()
            : buildManager && playState != PlayState::Building;
    }
    bool CanStop() const
    {
        return animation ? state.CanStopAnimationPlayback()
            : buildManager && (playState == PlayState::Playing || playState == PlayState::Paused);
    }
    const char* ToggleLabel() const
    {
        if (animation) return state.IsAnimationPlaying() ? "Pause animation" : "Play animation";
        switch (playState)
        {
        case PlayState::Playing: return "Pause";
        case PlayState::Paused: return "Resume";
        case PlayState::Building: return "Building project";
        case PlayState::BuildFailed: return "Last build failed; play to retry";
        default: return "Play in editor";
        }
    }
    const char* StopLabel() const { return animation ? "Stop animation" : "Stop"; }
    void Toggle() const
    {
        if (animation) state.ToggleAnimationPlayback();
        else if (playState == PlayState::Paused) buildManager->Resume();
        else if (playState == PlayState::Playing) buildManager->Pause();
        else buildManager->PlayInEditor();
    }
    void Stop() const
    {
        if (animation) state.StopAnimationPlayback();
        else buildManager->Stop();
    }

    EditorState& state;
    PlayState playState;
    GameBuildManager* buildManager;
    bool animation;
};
}
