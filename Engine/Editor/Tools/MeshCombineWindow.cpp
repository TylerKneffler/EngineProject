#include "pch.h"
#include "Editor/Tools/MeshCombineWindow.h"
#include "Core/UI/Gui/Gui.h"

namespace Engine::Editor
{
void MeshCombineWindow::Draw(EditorState& state)
{
    if (!m_open) return;
    Gui::SetNextWindowSize(GuiVec2(440.f, 0.f), GuiCond_FirstUseEver);
    if (!Gui::Begin("Combine into mesh", &m_open))
    {
        Gui::End();
        return;
    }
    const auto preview = state.PreviewMeshCombine();
    Gui::TextWrapped("Bakes the selected objects' meshes into one mesh per material: fewer objects and "
        "draws. Best for unique clusters (a hand-built building, a street's props); repeated pieces such "
        "as kit modules already draw instanced.");
    Gui::Separator();
    Gui::Text("Selection: %zu object%s, %zu mesh%s, %zu material%s", preview.objects,
        preview.objects == 1 ? "" : "s", preview.parts, preview.parts == 1 ? "" : "es",
        preview.materials, preview.materials == 1 ? "" : "s");
    Gui::Text("%zu triangles, %zu vertices, %zu LOD level%s", preview.triangles, preview.vertices,
        preview.levels, preview.levels == 1 ? "" : "s");
    if (preview.parts)
        Gui::Text("Draws: %zu -> %zu", preview.parts,
            m_settings.mergeMaterials ? preview.mergedMaterials : preview.materials);
    if (preview.skipped)
        Gui::TextDisabled("%zu mesh%s left out (instanced, skinned, morphing or empty)",
            preview.skipped, preview.skipped == 1 ? "" : "es");

    Gui::Separator();
    Gui::InputTextWithHint("Name", "from the first selected object", m_name, sizeof(m_name));
    const char* pivots[]{ "Selection bounds (bottom centre)", "First selected object", "World origin" };
    int pivot = static_cast<int>(m_settings.pivot);
    if (Gui::Combo("Origin", &pivot, pivots, 3))
        m_settings.pivot = static_cast<EditorState::MeshCombineSettings::Pivot>(pivot);
    const char* originals[]{ "Disable them", "Delete them" };
    int keep = static_cast<int>(m_settings.originals);
    if (Gui::Combo("Originals", &keep, originals, 2))
        m_settings.originals = static_cast<EditorState::MeshCombineSettings::Originals>(keep);
    if (Gui::IsItemHovered())
        Gui::SetTooltip("Objects inside a prefab instance are always disabled (deleting them is not an override).");
    Gui::Checkbox("Weld matching vertices", &m_settings.geometry.weldVertices);
    if (m_settings.geometry.weldVertices)
    {
        float millimetres = m_settings.geometry.weldDistance * 1000.f;
        if (Gui::DragFloat("Weld distance (mm)", &millimetres, .05f, 0.f, 50.f, "%.2f"))
            m_settings.geometry.weldDistance = std::max(millimetres, 0.f) / 1000.f;
    }
    Gui::Checkbox("Remove faces hidden between parts", &m_settings.geometry.removeHiddenFaces);
    if (Gui::IsItemHovered())
        Gui::SetTooltip("Coincident faces turned back to back, such as two modules' shared walls.");
    Gui::Checkbox("Combine LOD levels", &m_settings.combineLods);
    if (Gui::IsItemHovered())
        Gui::SetTooltip("A combined mesh for each Mesh.lodMeshes level of the parts, with their distances.");
    Gui::Checkbox("Keep colliders", &m_settings.keepColliders);
    Gui::Checkbox("Merge materials", &m_settings.mergeMaterials);
    if (Gui::IsItemHovered())
        Gui::SetTooltip("Materials that differ only in colours and textures (base colour, metal/roughness, normal, "
            "occlusion, emissive) become one: colours fold into vertex colours, textures into atlases next to the "
            "meshes. Custom shaders, interiors, height, sphere and toon maps, triplanar mapping and uv sets other "
            "than 0 keep their own material.");
    if (m_settings.mergeMaterials)
    {
        const int sizes[]{ 512, 1024, 2048, 4096, 8192 };
        const char* labels[]{ "512", "1024", "2048", "4096", "8192" };
        int choice = 2;
        for (int i = 0; i < 5; ++i) if (sizes[i] == m_settings.atlas.maxAtlasSize) choice = i;
        if (Gui::Combo("Atlas size at most", &choice, labels, 5)) m_settings.atlas.maxAtlasSize = sizes[choice];
        Gui::SliderInt("Cell size at most", &m_settings.atlas.maxCellSize, 64, 4096);
        Gui::SliderInt("Cell padding (px)", &m_settings.atlas.padding, 0, 16);
    }

    Gui::Separator();
    Gui::BeginDisabled(!preview.problem.empty());
    if (Gui::Button("Combine"))
    {
        m_settings.name = m_name;
        m_failed = state.CombineSelectionIntoMesh(m_settings, m_report) == nullptr;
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
