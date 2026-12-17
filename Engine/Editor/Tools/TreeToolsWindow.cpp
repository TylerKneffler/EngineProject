#include "pch.h"
#include "Editor/Tools/TreeToolsWindow.h"

#include "Editor/State/EditorState.h"
#include "Editor/Tools/AssetBake.h"
#include "Editor/Tools/Bake/BakeContext.h"
#include "imgui.h"

namespace Engine::Editor
{
bool StartTreeTool(EditorState& state, TreeTool tool, const TreeToolSettings& settings, std::string& error)
{
    const auto share = [](float value) { return value >= 0.f && value <= 1.f; };
    const int atlas = settings.cards.atlasSize;
    if (settings.prefabs.empty()) error = "There are no prefabs to work on.";
    else if (!share(settings.lighting.crownBend) || !share(settings.lighting.minimumOcclusion)) error = "The bend and the occlusion go from 0 to 1.";
    else if (settings.lighting.lobeSize <= 0.f || settings.lighting.maximumLobes < 1 || settings.lighting.maximumLobes > 64) error = "A lobe needs a size above 0, and a crown 1 to 64 lobes.";
    else if (settings.coverage.tolerance < .0005f || settings.coverage.tolerance > 1.f) error = "The tolerance goes from 0.05 to 100 percent.";
    else if (atlas && (atlas < 64 || atlas > 8192 || (atlas & (atlas - 1)))) error = "The atlas is a power of two from 64 to 8192.";
    else if (settings.cards.farPatches < 1 || settings.cards.farPatches > 64) error = "The far crown has 1 to 64 patches.";
    if (!error.empty()) return false;
    const std::string trees = std::to_string(settings.prefabs.size()) + (settings.prefabs.size() == 1 ? " prefab" : " prefabs");
    switch (tool)
    {
    case TreeTool::Lighting:
        return state.GetAssetBake().Start(state, "Bake the foliage lighting of " + trees,
            [settings](Bake::Context& context) { return Bake::BakeFoliageLighting(context, settings.prefabs, settings.lighting); }, error);
    case TreeTool::Crowns:
        return state.GetAssetBake().Start(state, "Measure the crowns of " + trees,
            [settings](Bake::Context& context) { return Bake::MeasureTreeCrowns(context, settings.prefabs, settings.crownTable); }, error);
    case TreeTool::Coverage:
        return state.GetAssetBake().Start(state, "Match the coverage of " + trees,
            [settings](Bake::Context& context) { return Bake::MatchLevelCoverage(context, settings.prefabs, settings.coverage); }, error);
    case TreeTool::Cards:
        return state.GetAssetBake().Start(state, "Bake the card crowns of " + trees,
            [settings](Bake::Context& context) { return Bake::BakeCardCrowns(context, settings.prefabs, settings.cards); }, error);
    }
    return false;
}

void TreeToolsWindow::Draw(EditorState& state)
{
    if (!m_open) return;
    ImGui::SetNextWindowSize(ImVec2(480.f, 560.f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Tree tools", &m_open)) { ImGui::End(); return; }
    ImGui::TextWrapped("For trees and bushes whose models changed. Each tool writes the meshes, materials and prefabs themselves.");
    ImGui::InputText("Prefab or folder", m_source, sizeof(m_source));
    ImGui::Checkbox("Only report", &m_dryRun);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("The Console says what would change; nothing is written. Measuring crowns always writes its table.");
    AssetBake& bake = state.GetAssetBake();
    const auto run = [&](const char* label, TreeTool tool)
    {
        ImGui::BeginDisabled(bake.IsRunning());
        if (ImGui::Button(label))
        {
            m_message.clear();
            m_settings.lighting.dryRun = m_settings.coverage.dryRun = m_settings.cards.dryRun = m_dryRun;
            m_settings.crownTable = m_table;
            try
            {
                m_settings.prefabs = Bake::FindPrefabs({ m_source });
                StartTreeTool(state, tool, m_settings, m_message);
            }
            catch (const std::exception& error) { m_message = error.what(); }
        }
        ImGui::EndDisabled();
    };

    ImGui::SeparatorText("Foliage lighting");
    ImGui::TextWrapped("Crown normals and canopy occlusion in the leaf meshes. A mesh that has them is left alone.");
    ImGui::SliderFloat("Crown bend", &m_settings.lighting.crownBend, 0.f, 1.f);
    ImGui::SliderFloat("Occlusion inside", &m_settings.lighting.minimumOcclusion, 0.f, 1.f);
    ImGui::SliderFloat("Lobe size (m)", &m_settings.lighting.lobeSize, .5f, 20.f);
    ImGui::SliderInt("Most lobes", &m_settings.lighting.maximumLobes, 1, 64);
    run("Bake foliage lighting", TreeTool::Lighting);

    ImGui::SeparatorText("Level coverage");
    ImGui::TextWrapped("Scales the leaf cards of LOD1 and LOD2 until they cover what LOD0 does.");
    float percent = m_settings.coverage.tolerance * 100.f;
    if (ImGui::SliderFloat("Tolerance (%)", &percent, .05f, 10.f)) m_settings.coverage.tolerance = percent / 100.f;
    run("Match level coverage", TreeTool::Coverage);

    ImGui::SeparatorText("Card crowns");
    ImGui::TextWrapped("The far mesh level: crossed cards with renders of the leaves.");
    ImGui::Checkbox("Far crown (what far blocks draw)", &m_settings.cards.farLevel);
    if (m_settings.cards.farLevel)
    {
        ImGui::SliderInt("Leaf patches", &m_settings.cards.farPatches, 1, 64);
        ImGui::Checkbox("Also trees without near cards", &m_settings.cards.farWithoutNear);
    }
    else ImGui::InputInt("Vertices of a last mesh that needs none", &m_settings.cards.minimumVertices, 100, 1000);
    run("Bake card crowns", TreeTool::Cards);

    ImGui::SeparatorText("Crown table");
    ImGui::TextWrapped("Crown sizes for the far terrain's canopy (Terrain manager > Canopy crowns).");
    ImGui::InputText("Table", m_table, sizeof(m_table));
    run("Measure crowns", TreeTool::Crowns);

    ImGui::Separator();
    if (bake.IsRunning())
    {
        if (ImGui::Button("Cancel")) bake.Cancel();
        ImGui::ProgressBar(bake.Fraction(), ImVec2(-1.f, 0.f), bake.Stage().c_str());
    }
    else if (!m_message.empty()) ImGui::TextColored(ImVec4(1.f, .4f, .4f, 1.f), "%s", m_message.c_str());
    else if (bake.GetFinished()) ImGui::TextWrapped("%s: %s", bake.GetLabel().c_str(), bake.GetMessage().c_str());
    ImGui::End();
}
}
