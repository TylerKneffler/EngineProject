#include "pch.h"
#include "Engine/Editor/UI/ImGui/EditorUI.h"
#include "Engine/Editor/State/EditorState.h"
#include "imgui.h"
#include <algorithm>

namespace Engine::Editor
{
EditorUI::EditorUI(EditorState* state)
    : m_state(state)
{
    OutputDebugStringA("[EditorUI] Constructor called\n");
}

void EditorUI::Render(PlayState playState)
{
    if (!m_state) return;
    ImGui::BeginDisabled(m_state->IsSceneRestoreInProgress());
    m_mainMenu.Draw(*m_state, playState, m_gameBuildManager);
    m_panelHost.ReserveToolbar(*m_state);
    m_dockspace.Draw();
    m_panelHost.Draw(*m_state);
    m_panelHost.DrawToolbar(*m_state, playState, m_gameBuildManager);
    m_sceneLoadWarningPopup.Draw(*m_state);
    if (const std::string hierarchy = m_state->ConsumeImportHierarchyFocusRequest();
        !hierarchy.empty())
        ImGui::SetWindowFocus(hierarchy.c_str());
    if (m_state->HasPendingImportAsset())
    {
        ImGui::SetNextWindowSize(ImVec2(500.f, 0.f), ImGuiCond_FirstUseEver);
        bool open = true;
        if (ImGui::Begin("Import Asset",
                m_state->IsImportJobRunning() ? nullptr : &open,
                ImGuiWindowFlags_NoCollapse))
        {
            ImGui::TextWrapped("Source: %s", m_state->GetPendingImportAssetPath().c_str());
            ImGui::Separator();
            ImGui::BeginDisabled(m_state->IsImportJobRunning());
            bool intoScene = m_state->IsPendingImportIntoScene();
            bool asPrefab = m_state->IsPendingImportAsPrefab();
            if (ImGui::RadioButton("Import to Assets directory", !intoScene && !asPrefab))
            {
                m_state->SetPendingImportIntoScene(false);
                m_state->SetPendingImportAsPrefab(false);
            }
            ImGui::BeginDisabled(!m_state->CanImportIntoScene());
            if (ImGui::RadioButton("Import into active scene", intoScene))
                m_state->SetPendingImportIntoScene(true);
            ImGui::EndDisabled();
            if (ImGui::RadioButton("Import as prefab", asPrefab))
                m_state->SetPendingImportAsPrefab(true);
            if (m_state->PendingImportSupportsReference() && !intoScene && !asPrefab)
                ImGui::TextWrapped("Saves the VMD source tracks as an animation pack. Import into the active scene to bind body and facial motion to a character.");
            if (m_state->PendingImportSupportsReference() && intoScene)
                ImGui::TextWrapped("Creates camera and light objects when those tracks exist. Choose an imported FBX or PMX character below to create playable body and facial clips.");
            if (m_state->IsPendingImportAsPrefab())
                ImGui::TextWrapped(m_state->PendingImportSupportsReference()
                    ? "Requires camera or light keys. Saves a reusable scene track prefab; character tracks stay in the animation pack."
                    : "Saves a reusable scene object prefab in the chosen Assets directory.");
            char directory[1024]{};
            strncpy_s(directory, sizeof(directory),
                m_state->GetPendingImportDirectory().c_str(), _TRUNCATE);
            if (ImGui::InputText("Assets directory", directory, sizeof(directory)))
                m_state->SetPendingImportDirectory(directory);
            if (m_state->IsPendingPmxImport())
            {
                ImGui::Separator();
                ImGui::TextUnformatted("PMX parameters");
                float scale = m_state->GetPendingPmxUnitScaleToMeters();
                if (ImGui::InputFloat("Meters per PMX unit", &scale,
                        0.01f, 0.1f, "%.6g"))
                    m_state->SetPendingPmxUnitScaleToMeters(scale);
                ImGui::TextWrapped("PMX does not specify a physical unit. This scales the generated prefab root; the source geometry and skeleton retain their original coordinates.");
                bool morphs = m_state->GetPendingPmxImportMorphs();
                if (ImGui::Checkbox("Morphs", &morphs))
                    m_state->SetPendingPmxImportMorphs(morphs);
                ImGui::TextDisabled("Vertex/UV targets and bone/material controls.");
                bool constraints = m_state->GetPendingPmxImportRigConstraints();
                if (ImGui::Checkbox("Append and IK constraints", &constraints))
                    m_state->SetPendingPmxImportRigConstraints(constraints);
                bool colliders = m_state->GetPendingPmxImportFollowBoneColliders();
                if (ImGui::Checkbox("Follow-bone colliders", &colliders))
                    m_state->SetPendingPmxImportFollowBoneColliders(colliders);
                bool dynamicPhysics = m_state->GetPendingPmxImportDynamicPhysics();
                if (ImGui::Checkbox("Dynamic rigid bodies (experimental)",
                        &dynamicPhysics))
                    m_state->SetPendingPmxImportDynamicPhysics(dynamicPhysics);
                ImGui::TextDisabled("Dynamic bodies and supported PMX joints drive bones.");
                if (dynamicPhysics)
                {
                    int quality = m_state->GetPendingPmxPhysicsQuality();
                    const char* qualities[] = { "High - full PMX physics",
                        "Medium - spring hair and ears", "Low - spring secondary bones" };
                    if (ImGui::Combo("Physics quality", &quality, qualities, 3))
                        m_state->SetPendingPmxPhysicsQuality(quality);
                    ImGui::TextWrapped("With colliders enabled, High keeps all PMX bodies and joints for export. Medium replaces hair and ear dynamics with springs. Low replaces eligible secondary dynamics with springs. Springs follow animation but do not collide.");
                }
                int colliderMode = m_state->GetPendingPmxColliderMode();
                const char* colliderModes[] = { "Hull", "Primitive", "None" };
                if (ImGui::Combo("PMX colliders", &colliderMode,
                        colliderModes, 3))
                {
                    m_state->SetPendingPmxColliderMode(colliderMode);
                    m_state->SetPendingPmxWeightFittedColliders(
                        colliderMode == 0);
                }
                ImGui::TextWrapped(colliderMode == 0
                    ? "Fit convex hulls to weighted mesh vertices. Bodies without enough vertices use their PMX primitive."
                    : colliderMode == 1
                    ? "Use the PMX sphere, box, or capsule shapes."
                    : "Import no PMX collision bodies, regardless of physics quality. Animated secondary bones use springs when dynamic physics is enabled; they will not collide.");
            }
            if (m_state->IsPendingImportIntoScene())
            {
                ImGui::Separator();
                const bool vmd = m_state->PendingImportSupportsReference();
                ImGui::TextUnformatted(vmd
                    ? "Character reference (optional)" : "Parent object (optional)");
                const std::string& reference = m_state->GetPendingImportReferenceLabel();
                ImGui::TextWrapped("%s", reference.empty()
                    ? (vmd ? "None - import scene camera and light only"
                        : "None - add at scene root") : reference.c_str());
                if (ImGui::Button(m_state->IsPickingImportReference()
                        ? "Select an object in Hierarchy..." : "Pick in Hierarchy"))
                    m_state->BeginImportReferencePick();
                if (!reference.empty())
                {
                    ImGui::SameLine();
                    if (ImGui::Button("Clear reference"))
                        m_state->ClearImportReference();
                }
                if (m_state->IsPickingImportReference())
                    ImGui::TextUnformatted("Waiting for a Hierarchy selection.");
            }
            if (!m_state->GetPendingImportError().empty())
                ImGui::TextWrapped("%s", m_state->GetPendingImportError().c_str());
            ImGui::EndDisabled();
            if (m_state->IsImportJobRunning())
            {
                ImGui::TextUnformatted("Importing assets...");
                ImGui::ProgressBar(m_state->GetImportJobProgress(),
                    ImVec2(-1.f, 0.f));
            }
            ImGui::Separator();
            ImGui::BeginDisabled(m_state->IsPickingImportReference() ||
                m_state->IsImportJobRunning());
            if (ImGui::Button("Confirm Import"))
                m_state->ConfirmPendingImportAsset();
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(m_state->IsImportJobCommitting());
            if (ImGui::Button("Cancel"))
                m_state->CancelPendingImportAsset();
            ImGui::EndDisabled();
        }
        ImGui::End();
        if (!open) m_state->CancelPendingImportAsset();
    }
    if (m_state->IsStageImportRunning())
    {
        ImGui::SetNextWindowSize(ImVec2(350.f, 0.f), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Model Stage Import", nullptr,
                ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize))
        {
            ImGui::ProgressBar(m_state->GetStageImportProgress(),
                ImVec2(300.f, 0.f));
            if (ImGui::Button("Cancel stage import"))
                m_state->CancelStageImport();
        }
        ImGui::End();
    }
    if (m_state->IsBakeJobRunning())
    {
        ImGui::SetNextWindowSize(ImVec2(350.f, 0.f), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Lighting Bake", nullptr,
                ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize))
        {
            ImGui::ProgressBar(m_state->GetBakeJobProgress(),
                ImVec2(300.f, 0.f));
            if (ImGui::Button("Cancel bake")) m_state->CancelBakeJob();
        }
        ImGui::End();
    }
    ImGui::EndDisabled();
    if (m_state->IsLoadingOverlayVisible())
    {
        ImGuiViewport* viewport = ImGui::GetMainViewport();
        // Wide enough for the message and, while a scene loads, Cancel at
        // the right (the message grew an object count).
        const char* overlayMessage = m_state->GetLoadingOverlayMessage().empty()
            ? "Loading..." : m_state->GetLoadingOverlayMessage().c_str();
        const bool cancellable = m_state->IsSceneLoadPending();
        const float cancelWidth = cancellable ? ImGui::CalcTextSize("Cancel").x + 2.0f * ImGui::GetStyle().FramePadding.x : 0.0f;
        const float panelWidth = std::clamp(52.0f + ImGui::CalcTextSize(overlayMessage).x + 16.0f +
            (cancellable ? cancelWidth + 16.0f : 0.0f), 470.0f, viewport->WorkSize.x - 32.0f);
        const ImVec2 panelSize(panelWidth, 58.0f);
        ImGui::SetNextWindowPos(ImVec2(
            viewport->WorkPos.x + (viewport->WorkSize.x - panelSize.x) * 0.5f,
            viewport->WorkPos.y + 16.0f), ImGuiCond_Always);
        ImGui::SetNextWindowSize(panelSize, ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.94f);
        constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration |
            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
            ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoNav |
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
            ImGuiWindowFlags_NoFocusOnAppearing;
        ImGui::Begin("##editorLoading", nullptr, flags);
        const char* message = overlayMessage;
        const ImVec2 windowPos = ImGui::GetWindowPos();
        const ImVec2 center(windowPos.x + 29.0f, windowPos.y + 29.0f);
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->AddCircle(center, 14.0f, IM_COL32(95, 95, 95, 255), 32, 3.0f);
        constexpr float fullTurn = 6.28318530718f;
        const float start = static_cast<float>(ImGui::GetTime()) * 4.0f;
        ImVec2 arc[17];
        for (int i = 0; i < 17; ++i)
        {
            const float angle = start + fullTurn * static_cast<float>(i) / 24.0f;
            arc[i] = ImVec2(center.x + std::cos(angle) * 14.0f,
                center.y + std::sin(angle) * 14.0f);
        }
        drawList->AddPolyline(arc, 17, IM_COL32(235, 235, 235, 255), 0, 3.0f);
        ImGui::SetCursorPos({
            52.0f, (panelSize.y - ImGui::GetTextLineHeight()) * 0.5f });
        ImGui::TextUnformatted(message);
        if (cancellable)
        {
            ImGui::SetCursorPos({ panelSize.x - cancelWidth - 16.0f,
                (panelSize.y - ImGui::GetFrameHeight()) * 0.5f });
            if (ImGui::Button("Cancel"))
                m_state->CancelPendingSceneLoad();
        }
        ImGui::End();
    }
}
}
