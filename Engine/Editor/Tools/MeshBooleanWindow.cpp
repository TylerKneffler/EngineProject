#include "pch.h"
#include "Editor/Tools/MeshBooleanWindow.h"
#include "Core/UI/Gui/Gui.h"

namespace Engine::Editor
{
void MeshBooleanWindow::Draw(EditorState& state)
{
    if (!m_open) return;
    Gui::SetNextWindowSize(GuiVec2(420.f, 0.f), GuiCond_FirstUseEver);
    if (!Gui::Begin("Mesh boolean", &m_open))
    {
        Gui::End();
        return;
    }
    const auto preview = state.PreviewMeshBoolean();
    Gui::TextWrapped("Select the target first, then the cutters. Each object's meshes (its children "
        "included) must form a closed solid.");
    Gui::Separator();
    if (!preview.target.empty())
        Gui::Text("Target: %s", preview.target.c_str());
    Gui::Text("Selection: %zu object%s, %zu mesh%s, %zu triangles", preview.objects,
        preview.objects == 1 ? "" : "s", preview.parts, preview.parts == 1 ? "" : "es", preview.triangles);
    if (preview.skipped)
        Gui::TextDisabled("%zu mesh%s left out (instanced, skinned, morphing or empty)",
            preview.skipped, preview.skipped == 1 ? "" : "es");

    Gui::Separator();
    const char* operations[]{ "Union", "Difference (target minus the others)", "Intersect" };
    int operation = static_cast<int>(m_settings.operation);
    if (Gui::Combo("Operation", &operation, operations, 3))
        m_settings.operation = static_cast<MeshBooleanOperation>(operation);
    Gui::BeginDisabled(m_settings.operation == MeshBooleanOperation::Union);
    Gui::Checkbox("Cut faces use the target's material", &m_settings.geometry.cutFacesUseTargetMaterial);
    Gui::EndDisabled();
    if (Gui::IsItemHovered(GuiHoveredFlags_AllowWhenDisabled))
        Gui::SetTooltip("The faces a cutter leaves (a hole's walls) take the target's first material instead of the cutter's.");
    Gui::InputTextWithHint("Name", "from the target", m_name, sizeof(m_name));
    const char* originals[]{ "Disable them", "Delete them" };
    int keep = static_cast<int>(m_settings.originals);
    if (Gui::Combo("Originals", &keep, originals, 2))
        m_settings.originals = static_cast<ObjectCombineSettings::Originals>(keep);

    Gui::Separator();
    Gui::BeginDisabled(!preview.problem.empty());
    if (Gui::Button("Apply"))
    {
        m_settings.name = m_name;
        m_failed = state.BooleanSelection(m_settings, m_report) == nullptr;
    }
    Gui::EndDisabled();
    if (!preview.problem.empty())
    {
        Gui::SameLine();
        Gui::TextDisabled("%s", preview.problem.c_str());
    }
    if (!m_report.empty())
    {
        if (m_failed) Gui::TextColored(GuiVec4(1.f, .45f, .35f, 1.f), "%s", m_report.c_str());
        else Gui::TextWrapped("%s", m_report.c_str());
    }
    Gui::End();
}
}
