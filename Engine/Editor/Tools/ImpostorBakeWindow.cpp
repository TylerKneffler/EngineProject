#include "pch.h"
#include "Editor/Tools/ImpostorBakeWindow.h"
#include "Editor/Tools/AssetBake.h"
#include "Editor/State/EditorState.h"
#include "imgui.h"

#include <algorithm>
#include <cstdio>

namespace Engine::Editor
{
void ImpostorBakeWindow::Open()
{
    m_open = true;
    m_scanned = false;
}

void ImpostorBakeWindow::Scan(EditorState& state)
{
    m_scanned = true;
    ScanImpostors(state, m_trees, m_objects, m_scanNote);
}

void ImpostorBakeWindow::Draw(EditorState& state)
{
    if (!m_open) return;
    AssetBake& bake = state.GetAssetBake();
    // A bake just finished: impostors may exist now.
    if (std::exchange(m_finishedBakes, bake.GetFinished()) != bake.GetFinished()) m_scanned = false;
    if (!m_scanned) Scan(state);

    ImGui::SetNextWindowSize(ImVec2(460.f, 560.f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Bake impostors", &m_open))
    {
        ImGui::End();
        return;
    }
    ImGui::TextWrapped("Bakes impostors with each Impostor component's own settings. Objects: the open scene's "
        "objects with one (Bake on). Placed prefabs: what the open scene's object layers with Far impostors on "
        "place (Terrain manager > Object layer settings), baked when the prefab's root has an Impostor component; "
        "far placements draw the impostor past the layer's impostor distance.");
    ImGui::Separator();

    size_t objectCount = 0;
    for (const auto& object : m_objects)
        objectCount += object.selected && object.problem.empty() ? 1u : 0u;
    ImGui::TextUnformatted("Objects (Impostor component)");
    ImGui::SameLine();
    if (ImGui::SmallButton("All##objects")) for (auto& object : m_objects) object.selected = true;
    ImGui::SameLine();
    if (ImGui::SmallButton("None##objects")) for (auto& object : m_objects) object.selected = false;
    ImGui::SameLine();
    if (ImGui::SmallButton("Not baked##objects")) for (auto& object : m_objects) object.selected = !object.baked;
    if (ImGui::BeginChild("objects", ImVec2(0.f, ImGui::GetFrameHeightWithSpacing() * 5.5f), true))
    {
        for (auto& object : m_objects)
        {
            ImGui::PushID(object.objectName.c_str());
            ImGui::BeginDisabled(!object.problem.empty());
            ImGui::Checkbox(object.objectName.c_str(), &object.selected);
            ImGui::EndDisabled();
            ImGui::SameLine(ImGui::GetContentRegionAvail().x - 190.f);
            if (!object.problem.empty())
            {
                ImGui::TextColored(ImVec4(1.f, .4f, .4f, 1.f), "cannot bake");
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", object.problem.c_str());
            }
            else
            {
                ImGui::TextDisabled("%s %d, %d px", object.layoutLabel.c_str(), object.viewCount, object.viewSize);
                ImGui::SameLine();
                if (object.baked) ImGui::TextDisabled("baked");
                else ImGui::TextColored(ImVec4(1.f, .75f, .3f, 1.f), "none");
            }
            ImGui::PopID();
        }
        if (m_objects.empty())
            ImGui::TextWrapped("No object here has an Impostor component with Bake on (add one to an object with "
                "a Mesh and a Material).");
    }
    ImGui::EndChild();
    ImGui::Separator();
    ImGui::TextUnformatted("Placed prefabs (terrain far impostors)");

    size_t count = 0, missing = 0;
    for (const auto& tree : m_trees)
    {
        count += tree.selected ? 1u : 0u;
        missing += tree.hasComponent && !tree.hasImpostor ? 1u : 0u;
    }
    if (ImGui::SmallButton("All")) for (auto& tree : m_trees) tree.selected = tree.hasComponent;
    ImGui::SameLine();
    if (ImGui::SmallButton("None")) for (auto& tree : m_trees) tree.selected = false;
    ImGui::SameLine();
    if (ImGui::SmallButton("Without impostor"))
        for (auto& tree : m_trees) tree.selected = tree.hasComponent && !tree.hasImpostor;
    ImGui::SameLine();
    if (ImGui::SmallButton("Rescan")) Scan(state);
    ImGui::SameLine();
    ImGui::TextDisabled("%zu prefabs, %zu without impostor", m_trees.size(), missing);

    if (ImGui::BeginChild("trees", ImVec2(0.f, -ImGui::GetFrameHeightWithSpacing() * 7.5f), true))
    {
        const char* folder = nullptr;
        for (auto& tree : m_trees)
        {
            if (!folder || tree.folder != folder)
            {
                folder = tree.folder.c_str();
                ImGui::TextDisabled("%s", folder);
            }
            ImGui::PushID(tree.asset.c_str());
            ImGui::BeginDisabled(!tree.hasComponent);
            ImGui::Checkbox(tree.name.c_str(), &tree.selected);
            ImGui::EndDisabled();
            ImGui::SameLine(ImGui::GetContentRegionAvail().x - 190.f);
            if (!tree.hasComponent)
            {
                ImGui::TextDisabled("no Impostor component");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Add an Impostor component to the prefab's root object (open the prefab) to "
                        "bake it; far placements keep their last level until then.");
            }
            else
            {
                ImGui::TextDisabled("%s %d, %d px", tree.layoutLabel.c_str(), tree.viewCount, tree.viewSize);
                ImGui::SameLine();
                if (tree.hasImpostor) ImGui::TextDisabled("baked");
                else ImGui::TextColored(ImVec4(1.f, .75f, .3f, 1.f), "none");
            }
            ImGui::PopID();
        }
        if (!m_scanNote.empty()) ImGui::TextWrapped("%s", m_scanNote.c_str());
    }
    ImGui::EndChild();

    ImGui::InputTextWithHint("Other prefab", "Assets/Prefabs/.../Tree.prefab", m_otherPrefab, sizeof(m_otherPrefab));
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Any prefab whose root has an Impostor component, baked with its settings as well.");

    const bool other = m_otherPrefab[0] != '\0';
    const size_t jobs = count + (other ? 1u : 0u) + objectCount;
    ImGui::Separator();
    ImGui::BeginDisabled(bake.IsRunning() || jobs == 0);
    char label[96];
    std::snprintf(label, sizeof(label), "Bake %zu impostor%s", jobs, jobs == 1 ? "" : "s");
    if (ImGui::Button(label))
    {
        std::vector<std::string> prefabs;
        std::vector<Bake::ImpostorJob> objects;
        for (const auto& tree : m_trees) if (tree.selected) prefabs.push_back(tree.asset);
        if (other) prefabs.push_back(m_otherPrefab);
        for (const auto& object : m_objects)
            if (object.selected && object.problem.empty()) objects.push_back(object.job);
        m_message.clear();
        StartImpostorBake(state, std::move(prefabs), std::move(objects), m_message);
    }
    ImGui::EndDisabled();
    if (bake.IsRunning())
    {
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) bake.Cancel();
        ImGui::ProgressBar(bake.Fraction(), ImVec2(-1.f, 0.f), bake.Stage().c_str());
    }
    else if (bake.GetFinished() && m_message.empty())
        ImGui::TextWrapped("%s: %s", bake.GetLabel().c_str(), bake.GetMessage().c_str());
    if (!m_message.empty()) ImGui::TextColored(ImVec4(1.f, .4f, .4f, 1.f), "%s", m_message.c_str());
    ImGui::End();
}
}
