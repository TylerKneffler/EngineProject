#include "pch.h"
#include "Editor/UI/Shell/EditorShell.h"
#include "Editor/GameBuildManager.h"
#include "Editor/State/EditorState.h"
#include "Editor/Input/EditorKeyBindings.h"
#include "Core/UI/Gui/Gui.h"
#include "Editor/Core/Importers/ImportExtensions.h"
#include <algorithm>

namespace Engine::Editor
{
EditorShell::EditorShell(EditorState* state)
    : m_state(state)
{
}

void EditorShell::Draw(PlayState playState)
{
    if (!m_state) return;
    m_state->ResetSceneEditInProgress();
    HandleShortcuts(playState);
    Render(playState);
}

void EditorShell::HandleShortcuts(PlayState playState)
{
    EditorKeyBindings& keybinds = EditorKeyBindings::Get();
    const bool historyAvailable = playState == PlayState::Stopped ||
        playState == PlayState::BuildFailed;
    if (historyAvailable && keybinds.Pressed(EditorCommand::Undo)) m_state->Undo();
    if (historyAvailable && keybinds.Pressed(EditorCommand::Redo)) m_state->Redo();
    if (historyAvailable && keybinds.Pressed(EditorCommand::SaveScene)) m_state->SaveScene();
    if (historyAvailable && keybinds.Pressed(EditorCommand::SaveAll)) m_state->SaveAll();
    if (keybinds.Pressed(EditorCommand::Preferences)) m_state->SetShowPreferences(true);
    if (keybinds.Pressed(EditorCommand::ImportAsset)) m_state->ImportAsset();
    if (historyAvailable && keybinds.Pressed(EditorCommand::BakeLighting)) m_state->BakeLighting();
    if (historyAvailable && keybinds.Pressed(EditorCommand::ClearBakedLighting)) m_state->ClearBakedLighting();
    if (m_gameBuildManager)
    {
        if (historyAvailable && keybinds.Pressed(EditorCommand::Build))
            m_gameBuildManager->StartBuild(PostBuildAction::Nothing);
        if (historyAvailable && keybinds.Pressed(EditorCommand::BuildAndPlay))
            m_gameBuildManager->StartBuild(PostBuildAction::PlayInEditor);
        if (historyAvailable && keybinds.Pressed(EditorCommand::BuildStandalone))
            m_gameBuildManager->StartBuild(PostBuildAction::LaunchStandalone);
    }
    if (m_state->IsAnimationEditorFocused())
    {
        if (keybinds.Pressed(EditorCommand::Stop))
            m_state->StopAnimationPlayback();
        else if (keybinds.Pressed(EditorCommand::PlayPause))
            m_state->ToggleAnimationPlayback();
    }
    else if (m_gameBuildManager)
    {
        if (keybinds.Pressed(EditorCommand::Stop) &&
            (playState == PlayState::Playing || playState == PlayState::Paused))
            m_gameBuildManager->Stop();
        else if (keybinds.Pressed(EditorCommand::PlayPause))
        {
            if (playState == PlayState::Stopped || playState == PlayState::BuildFailed)
                m_gameBuildManager->PlayInEditor();
            else if (playState == PlayState::Playing) m_gameBuildManager->Pause();
            else if (playState == PlayState::Paused) m_gameBuildManager->Resume();
        }
    }
}

void EditorShell::Render(PlayState playState)
{
    if (!m_state) return;
    Gui::BeginDisabled(m_state->IsSceneRestoreInProgress());
    m_mainMenu.Draw(*m_state, playState, m_gameBuildManager);
    m_panelHost.ReserveToolbar(*m_state);
    Gui::DockSpace();
    m_panelHost.Draw(*m_state);
    m_panelHost.DrawToolbar(*m_state, playState, m_gameBuildManager);
    m_sceneLoadWarningPopup.Draw(*m_state);
    if (const std::string hierarchy = m_state->ConsumeImportHierarchyFocusRequest();
        !hierarchy.empty())
        Gui::SetWindowFocus(hierarchy.c_str());
    if (m_state->HasPendingImportAsset())
    {
        Gui::SetNextWindowSize(Gui::Px(GuiVec2(500.f, 0.f)), GuiCond_FirstUseEver);
        bool open = true;
        if (Gui::Begin("Import Asset",
                m_state->IsImportJobRunning() ? nullptr : &open,
                GuiWindowFlags_NoCollapse))
        {
            Gui::TextWrapped("Source: %s", m_state->GetPendingImportAssetPath().c_str());
            Gui::Separator();
            Gui::BeginDisabled(m_state->IsImportJobRunning());
            bool intoScene = m_state->IsPendingImportIntoScene();
            bool asPrefab = m_state->IsPendingImportAsPrefab();
            if (Gui::RadioButton("Import to Assets directory", !intoScene && !asPrefab))
            {
                m_state->SetPendingImportIntoScene(false);
                m_state->SetPendingImportAsPrefab(false);
            }
            Gui::BeginDisabled(!m_state->CanImportIntoScene());
            if (Gui::RadioButton("Import into active scene", intoScene))
                m_state->SetPendingImportIntoScene(true);
            Gui::EndDisabled();
            if (Gui::RadioButton("Import as prefab", asPrefab))
                m_state->SetPendingImportAsPrefab(true);
            if (m_state->PendingImportSupportsReference() && !intoScene && !asPrefab)
                Gui::TextWrapped("Saves the VMD source tracks as an animation pack. Import into the active scene to bind body and facial motion to a character.");
            if (m_state->PendingImportSupportsReference() && intoScene)
                Gui::TextWrapped("Creates camera and light objects when those tracks exist. Choose an imported FBX or PMX character below to create playable body and facial clips.");
            if (m_state->IsPendingImportAsPrefab())
                Gui::TextWrapped(m_state->PendingImportSupportsReference()
                    ? "Requires camera or light keys. Saves a reusable scene track prefab; character tracks stay in the animation pack."
                    : "Saves a reusable scene object prefab in the chosen Assets directory.");
            char directory[1024]{};
            strncpy_s(directory, sizeof(directory),
                m_state->GetPendingImportDirectory().c_str(), _TRUNCATE);
            if (Gui::InputText("Assets directory", directory, sizeof(directory)))
                m_state->SetPendingImportDirectory(directory);
            if (const auto* format = m_state->GetPendingImportFormat(); format && format->drawSettings)
                format->drawSettings(m_state->GetPendingImportSettings());
            if (m_state->IsPendingImportIntoScene())
            {
                Gui::Separator();
                const bool vmd = m_state->PendingImportSupportsReference();
                Gui::TextUnformatted(vmd
                    ? "Character reference (optional)" : "Parent object (optional)");
                const std::string& reference = m_state->GetPendingImportReferenceLabel();
                Gui::TextWrapped("%s", reference.empty()
                    ? (vmd ? "None - import scene camera and light only"
                        : "None - add at scene root") : reference.c_str());
                if (Gui::Button(m_state->IsPickingImportReference()
                        ? "Select an object in Hierarchy..." : "Pick in Hierarchy"))
                    m_state->BeginImportReferencePick();
                if (!reference.empty())
                {
                    Gui::SameLine();
                    if (Gui::Button("Clear reference"))
                        m_state->ClearImportReference();
                }
                if (m_state->IsPickingImportReference())
                    Gui::TextUnformatted("Waiting for a Hierarchy selection.");
            }
            if (!m_state->GetPendingImportError().empty())
                Gui::TextWrapped("%s", m_state->GetPendingImportError().c_str());
            Gui::EndDisabled();
            if (m_state->IsImportJobRunning())
            {
                Gui::TextUnformatted("Importing assets...");
                Gui::ProgressBar(m_state->GetImportJobProgress(),
                    GuiVec2(-1.f, 0.f));
            }
            Gui::Separator();
            Gui::BeginDisabled(m_state->IsPickingImportReference() ||
                m_state->IsImportJobRunning());
            if (Gui::Button("Confirm Import"))
                m_state->ConfirmPendingImportAsset();
            Gui::EndDisabled();
            Gui::SameLine();
            Gui::BeginDisabled(m_state->IsImportJobCommitting());
            if (Gui::Button("Cancel"))
                m_state->CancelPendingImportAsset();
            Gui::EndDisabled();
        }
        Gui::End();
        if (!open) m_state->CancelPendingImportAsset();
    }
    if (m_state->IsStageImportRunning())
    {
        Gui::SetNextWindowSize(Gui::Px(GuiVec2(350.f, 0.f)), GuiCond_FirstUseEver);
        if (Gui::Begin("Model Stage Import", nullptr,
                GuiWindowFlags_NoCollapse | GuiWindowFlags_AlwaysAutoResize))
        {
            Gui::ProgressBar(m_state->GetStageImportProgress(),
                Gui::Px(GuiVec2(300.f, 0.f)));
            if (Gui::Button("Cancel stage import"))
                m_state->CancelStageImport();
        }
        Gui::End();
    }
    if (m_state->IsBakeJobRunning())
    {
        Gui::SetNextWindowSize(Gui::Px(GuiVec2(350.f, 0.f)), GuiCond_FirstUseEver);
        if (Gui::Begin("Lighting Bake", nullptr,
                GuiWindowFlags_NoCollapse | GuiWindowFlags_AlwaysAutoResize))
        {
            Gui::ProgressBar(m_state->GetBakeJobProgress(),
                Gui::Px(GuiVec2(300.f, 0.f)));
            if (Gui::Button("Cancel bake")) m_state->CancelBakeJob();
        }
        Gui::End();
    }
    Gui::EndDisabled();
    if (m_state->IsLoadingOverlayVisible())
    {
        const GuiViewport* viewport = Gui::GetMainViewport();
        // Wide enough for the message and, while a scene loads, Cancel at
        // the right (the message grew an object count).
        const char* overlayMessage = m_state->GetLoadingOverlayMessage().empty()
            ? "Loading..." : m_state->GetLoadingOverlayMessage().c_str();
        const bool cancellable = m_state->IsSceneLoadPending();
        const float cancelWidth = cancellable ? Gui::CalcTextSize("Cancel").x + 2.0f * Gui::GetStyle().FramePadding.x : 0.0f;
        const float panelWidth = std::clamp(52.0f + Gui::CalcTextSize(overlayMessage).x + 16.0f +
            (cancellable ? cancelWidth + 16.0f : 0.0f), 470.0f, viewport->WorkSize.x - 32.0f);
        const GuiVec2 panelSize(panelWidth, 58.0f);
        Gui::SetNextWindowPos(GuiVec2(
            viewport->WorkPos.x + (viewport->WorkSize.x - panelSize.x) * 0.5f,
            viewport->WorkPos.y + 16.0f), GuiCond_Always);
        Gui::SetNextWindowSize(panelSize, GuiCond_Always);
        Gui::SetNextWindowBgAlpha(0.94f);
        constexpr GuiWindowFlags flags = GuiWindowFlags_NoDecoration |
            GuiWindowFlags_NoMove | GuiWindowFlags_NoSavedSettings |
            GuiWindowFlags_NoDocking | GuiWindowFlags_NoNav |
            GuiWindowFlags_NoScrollbar | GuiWindowFlags_NoScrollWithMouse |
            GuiWindowFlags_NoFocusOnAppearing;
        Gui::Begin("##editorLoading", nullptr, flags);
        const char* message = overlayMessage;
        const GuiVec2 windowPos = Gui::GetWindowPos();
        const GuiVec2 center(windowPos.x + 29.0f, windowPos.y + 29.0f);
        GuiDrawList* drawList = Gui::GetWindowDrawList();
        drawList->AddCircle(center, 14.0f, GUI_COL32(95, 95, 95, 255), 32, 3.0f);
        constexpr float fullTurn = 6.28318530718f;
        const float start = static_cast<float>(Gui::GetTime()) * 4.0f;
        GuiVec2 arc[17];
        for (int i = 0; i < 17; ++i)
        {
            const float angle = start + fullTurn * static_cast<float>(i) / 24.0f;
            arc[i] = GuiVec2(center.x + std::cos(angle) * 14.0f,
                center.y + std::sin(angle) * 14.0f);
        }
        drawList->AddPolyline(arc, 17, GUI_COL32(235, 235, 235, 255), 0, 3.0f);
        Gui::SetCursorPos({
            52.0f, (panelSize.y - Gui::GetTextLineHeight()) * 0.5f });
        Gui::TextUnformatted(message);
        if (cancellable)
        {
            Gui::SetCursorPos({ panelSize.x - cancelWidth - 16.0f,
                (panelSize.y - Gui::GetFrameHeight()) * 0.5f });
            if (Gui::Button("Cancel"))
                m_state->CancelPendingSceneLoad();
        }
        Gui::End();
    }
}
}
