#include "pch.h"
#include "Engine/Editor/Tools/MeshCombineWindow.h"
#include "imgui.h"

namespace Engine::Editor
{
void MeshCombineWindow::Draw(EditorState& state)
{
    if (!m_open) return;
    ImGui::SetNextWindowSize(ImVec2(440.f, 0.f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Combine into mesh", &m_open))
    {
        ImGui::End();
        return;
    }
    const auto preview = state.PreviewMeshCombine();
    ImGui::TextWrapped("Bakes the selected objects' meshes into one mesh per material: fewer objects and "
        "draws. Best for unique clusters (a hand-built building, a street's props); repeated pieces such "
        "as kit modules already draw instanced.");
    ImGui::Separator();
    ImGui::Text("Selection: %zu object%s, %zu mesh%s, %zu material%s", preview.objects,
        preview.objects == 1 ? "" : "s", preview.parts, preview.parts == 1 ? "" : "es",
        preview.materials, preview.materials == 1 ? "" : "s");
    ImGui::Text("%zu triangles, %zu vertices, %zu LOD level%s", preview.triangles, preview.vertices,
        preview.levels, preview.levels == 1 ? "" : "s");
    if (preview.parts)
        ImGui::Text("Draws: %zu -> %zu", preview.parts,
            m_settings.mergeMaterials ? preview.mergedMaterials : preview.materials);
    if (preview.skipped)
        ImGui::TextDisabled("%zu mesh%s left out (instanced, skinned, morphing or empty)",
            preview.skipped, preview.skipped == 1 ? "" : "es");

    ImGui::Separator();
    ImGui::InputTextWithHint("Name", "from the first selected object", m_name, sizeof(m_name));
    const char* pivots[]{ "Selection bounds (bottom centre)", "First selected object", "World origin" };
    int pivot = static_cast<int>(m_settings.pivot);
    if (ImGui::Combo("Origin", &pivot, pivots, 3))
        m_settings.pivot = static_cast<EditorState::MeshCombineSettings::Pivot>(pivot);
    const char* originals[]{ "Disable them", "Delete them" };
    int keep = static_cast<int>(m_settings.originals);
    if (ImGui::Combo("Originals", &keep, originals, 2))
        m_settings.originals = static_cast<EditorState::MeshCombineSettings::Originals>(keep);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Objects inside a prefab instance are always disabled (deleting them is not an override).");
    ImGui::Checkbox("Weld matching vertices", &m_settings.geometry.weldVertices);
    if (m_settings.geometry.weldVertices)
    {
        float millimetres = m_settings.geometry.weldDistance * 1000.f;
        if (ImGui::DragFloat("Weld distance (mm)", &millimetres, .05f, 0.f, 50.f, "%.2f"))
            m_settings.geometry.weldDistance = std::max(millimetres, 0.f) / 1000.f;
    }
    ImGui::Checkbox("Remove faces hidden between parts", &m_settings.geometry.removeHiddenFaces);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Coincident faces turned back to back, such as two modules' shared walls.");
    ImGui::Checkbox("Combine LOD levels", &m_settings.combineLods);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("A combined mesh for each Mesh.lodMeshes level of the parts, with their distances.");
    ImGui::Checkbox("Keep colliders", &m_settings.keepColliders);
    ImGui::Checkbox("Merge materials", &m_settings.mergeMaterials);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Materials that differ only in colours and textures (base colour, metal/roughness, normal, "
            "occlusion, emissive) become one: colours fold into vertex colours, textures into atlases next to the "
            "meshes. Custom shaders, interiors, height, sphere and toon maps, triplanar mapping and uv sets other "
            "than 0 keep their own material.");
    if (m_settings.mergeMaterials)
    {
        const int sizes[]{ 512, 1024, 2048, 4096, 8192 };
        const char* labels[]{ "512", "1024", "2048", "4096", "8192" };
        int choice = 2;
        for (int i = 0; i < 5; ++i) if (sizes[i] == m_settings.atlas.maxAtlasSize) choice = i;
        if (ImGui::Combo("Atlas size at most", &choice, labels, 5)) m_settings.atlas.maxAtlasSize = sizes[choice];
        ImGui::SliderInt("Cell size at most", &m_settings.atlas.maxCellSize, 64, 4096);
        ImGui::SliderInt("Cell padding (px)", &m_settings.atlas.padding, 0, 16);
    }

    ImGui::Separator();
    ImGui::BeginDisabled(!preview.problem.empty());
    if (ImGui::Button("Combine"))
    {
        m_settings.name = m_name;
        m_failed = state.CombineSelectionIntoMesh(m_settings, m_report) == nullptr;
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
