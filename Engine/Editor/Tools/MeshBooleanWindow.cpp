#include "pch.h"
#include "Engine/Editor/Tools/MeshBooleanWindow.h"
#include "imgui.h"

namespace Engine::Editor
{
void MeshBooleanWindow::Draw(EditorState& state)
{
    if (!m_open) return;
    ImGui::SetNextWindowSize(ImVec2(420.f, 0.f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Mesh boolean", &m_open))
    {
        ImGui::End();
        return;
    }
    const auto preview = state.PreviewMeshBoolean();
    ImGui::TextWrapped("Select the target first, then the cutters. Each object's meshes (its children "
        "included) must form a closed solid.");
    ImGui::Separator();
    if (!preview.target.empty())
        ImGui::Text("Target: %s", preview.target.c_str());
    ImGui::Text("Selection: %zu object%s, %zu mesh%s, %zu triangles", preview.objects,
        preview.objects == 1 ? "" : "s", preview.parts, preview.parts == 1 ? "" : "es", preview.triangles);
    if (preview.skipped)
        ImGui::TextDisabled("%zu mesh%s left out (instanced, skinned, morphing or empty)",
            preview.skipped, preview.skipped == 1 ? "" : "es");

    ImGui::Separator();
    const char* operations[]{ "Union", "Difference (target minus the others)", "Intersect" };
    int operation = static_cast<int>(m_settings.operation);
    if (ImGui::Combo("Operation", &operation, operations, 3))
        m_settings.operation = static_cast<MeshBooleanOperation>(operation);
    ImGui::BeginDisabled(m_settings.operation == MeshBooleanOperation::Union);
    ImGui::Checkbox("Cut faces use the target's material", &m_settings.geometry.cutFacesUseTargetMaterial);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("The faces a cutter leaves (a hole's walls) take the target's first material instead of the cutter's.");
    ImGui::InputTextWithHint("Name", "from the target", m_name, sizeof(m_name));
    const char* originals[]{ "Disable them", "Delete them" };
    int keep = static_cast<int>(m_settings.originals);
    if (ImGui::Combo("Originals", &keep, originals, 2))
        m_settings.originals = static_cast<ObjectCombineSettings::Originals>(keep);

    ImGui::Separator();
    ImGui::BeginDisabled(!preview.problem.empty());
    if (ImGui::Button("Apply"))
    {
        m_settings.name = m_name;
        m_failed = state.BooleanSelection(m_settings, m_report) == nullptr;
    }
    ImGui::EndDisabled();
    if (!preview.problem.empty())
    {
        ImGui::SameLine();
        ImGui::TextDisabled("%s", preview.problem.c_str());
    }
    if (!m_report.empty())
    {
        if (m_failed) ImGui::TextColored(ImVec4(1.f, .45f, .35f, 1.f), "%s", m_report.c_str());
        else ImGui::TextWrapped("%s", m_report.c_str());
    }
    ImGui::End();
}
}
