#include "pch.h"
#include "Editor/UI/Shell/SceneLoadWarningPopup.h"

#include "Editor/State/EditorState.h"
#include "Core/UI/Gui/Gui.h"

namespace Engine::Editor
{
void SceneLoadWarningPopup::Draw(EditorState& state)
{
    if (state.HasPendingSceneLoadWarning())
        Gui::OpenPopup("Unsaved Scene Changes");

    constexpr GuiWindowFlags flags = GuiWindowFlags_AlwaysAutoResize |
        GuiWindowFlags_NoSavedSettings | GuiWindowFlags_NoDocking;
    if (!Gui::BeginPopupModal("Unsaved Scene Changes", nullptr, flags))
        return;

    const std::string pendingScene = state.GetPendingSceneLoadPath();
    const std::string sceneName = pendingScene.empty()
        ? std::string("this scene")
        : std::filesystem::path(pendingScene).filename().string();

    Gui::TextWrapped("Loading %s will discard unsaved changes in the current scene.",
        sceneName.c_str());
    Gui::Spacing();
    Gui::TextWrapped("Save before switching, or discard the changes and continue.");

    Gui::Spacing();
    if (Gui::Button("Save"))
    {
        if (state.ConfirmSceneLoad(true))
            Gui::CloseCurrentPopup();
    }
    Gui::SameLine();
    if (Gui::Button("Discard"))
    {
        state.ConfirmSceneLoad(false);
        Gui::CloseCurrentPopup();
    }
    Gui::SameLine();
    if (Gui::Button("Cancel"))
    {
        state.CancelSceneLoad();
        Gui::CloseCurrentPopup();
    }

    Gui::EndPopup();
}
}