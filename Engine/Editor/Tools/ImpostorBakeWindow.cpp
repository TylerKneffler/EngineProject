#include "pch.h"
#include "Editor/Tools/ImpostorBakeWindow.h"
#include "Editor/Tools/AssetBake.h"
#include "Editor/State/EditorState.h"
#include "Core/UI/Gui/Gui.h"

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

    Gui::SetNextWindowSize(GuiVec2(460.f, 560.f), GuiCond_FirstUseEver);
    if (!Gui::Begin("Bake impostors", &m_open))
    {
        Gui::End();
        return;
    }
    Gui::TextWrapped("Bakes impostors with each Impostor component's own settings. Objects: the open scene's "
        "objects with one (Bake on). Placed prefabs: what the open scene's object layers with Far impostors on "
        "place (Terrain manager > Object layer settings), baked when the prefab's root has an Impostor component; "
        "far placements draw the impostor past the layer's impostor distance.");
    Gui::Separator();

    size_t objectCount = 0;
    for (const auto& object : m_objects)
        objectCount += object.selected && object.problem.empty() ? 1u : 0u;
    Gui::TextUnformatted("Objects (Impostor component)");
    Gui::SameLine();
    if (Gui::SmallButton("All##objects")) for (auto& object : m_objects) object.selected = true;
    Gui::SameLine();
    if (Gui::SmallButton("None##objects")) for (auto& object : m_objects) object.selected = false;
    Gui::SameLine();
    if (Gui::SmallButton("Not baked##objects")) for (auto& object : m_objects) object.selected = !object.baked;
    if (Gui::BeginChild("objects", GuiVec2(0.f, Gui::GetFrameHeightWithSpacing() * 5.5f), true))
    {
        for (auto& object : m_objects)
        {
            Gui::PushID(object.objectName.c_str());
            Gui::BeginDisabled(!object.problem.empty());
            Gui::Checkbox(object.objectName.c_str(), &object.selected);
            Gui::EndDisabled();
            Gui::SameLine(Gui::GetContentRegionAvail().x - 190.f);
            if (!object.problem.empty())
            {
                Gui::TextColored(GuiVec4(1.f, .4f, .4f, 1.f), "cannot bake");
                if (Gui::IsItemHovered()) Gui::SetTooltip("%s", object.problem.c_str());
            }
            else
            {
                Gui::TextDisabled("%s %d, %d px", object.layoutLabel.c_str(), object.viewCount, object.viewSize);
                Gui::SameLine();
                if (object.baked) Gui::TextDisabled("baked");
                else Gui::TextColored(GuiVec4(1.f, .75f, .3f, 1.f), "none");
            }
            Gui::PopID();
        }
        if (m_objects.empty())
            Gui::TextWrapped("No object here has an Impostor component with Bake on (add one to an object with "
                "a Mesh and a Material).");
    }
    Gui::EndChild();
    Gui::Separator();
    Gui::TextUnformatted("Placed prefabs (terrain far impostors)");

    size_t count = 0, missing = 0;
    for (const auto& tree : m_trees)
    {
        count += tree.selected ? 1u : 0u;
        missing += tree.hasComponent && !tree.hasImpostor ? 1u : 0u;
    }
    if (Gui::SmallButton("All")) for (auto& tree : m_trees) tree.selected = tree.hasComponent;
    Gui::SameLine();
    if (Gui::SmallButton("None")) for (auto& tree : m_trees) tree.selected = false;
    Gui::SameLine();
    if (Gui::SmallButton("Without impostor"))
        for (auto& tree : m_trees) tree.selected = tree.hasComponent && !tree.hasImpostor;
    Gui::SameLine();
    if (Gui::SmallButton("Rescan")) Scan(state);
    Gui::SameLine();
    Gui::TextDisabled("%zu prefabs, %zu without impostor", m_trees.size(), missing);

    if (Gui::BeginChild("trees", GuiVec2(0.f, -Gui::GetFrameHeightWithSpacing() * 7.5f), true))
    {
        const char* folder = nullptr;
        for (auto& tree : m_trees)
        {
            if (!folder || tree.folder != folder)
            {
                folder = tree.folder.c_str();
                Gui::TextDisabled("%s", folder);
            }
            Gui::PushID(tree.asset.c_str());
            Gui::BeginDisabled(!tree.hasComponent);
            Gui::Checkbox(tree.name.c_str(), &tree.selected);
            Gui::EndDisabled();
            Gui::SameLine(Gui::GetContentRegionAvail().x - 190.f);
            if (!tree.hasComponent)
            {
                Gui::TextDisabled("no Impostor component");
                if (Gui::IsItemHovered())
                    Gui::SetTooltip("Add an Impostor component to the prefab's root object (open the prefab) to "
                        "bake it; far placements keep their last level until then.");
            }
            else
            {
                Gui::TextDisabled("%s %d, %d px", tree.layoutLabel.c_str(), tree.viewCount, tree.viewSize);
                Gui::SameLine();
                if (tree.hasImpostor) Gui::TextDisabled("baked");
                else Gui::TextColored(GuiVec4(1.f, .75f, .3f, 1.f), "none");
            }
            Gui::PopID();
        }
        if (!m_scanNote.empty()) Gui::TextWrapped("%s", m_scanNote.c_str());
    }
    Gui::EndChild();

    Gui::InputTextWithHint("Other prefab", "Assets/Prefabs/.../Tree.prefab", m_otherPrefab, sizeof(m_otherPrefab));
    if (Gui::IsItemHovered())
        Gui::SetTooltip("Any prefab whose root has an Impostor component, baked with its settings as well.");

    const bool other = m_otherPrefab[0] != '\0';
    const size_t jobs = count + (other ? 1u : 0u) + objectCount;
    Gui::Separator();
    Gui::BeginDisabled(bake.IsRunning() || jobs == 0);
    char label[96];
    std::snprintf(label, sizeof(label), "Bake %zu impostor%s", jobs, jobs == 1 ? "" : "s");
    if (Gui::Button(label))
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
    Gui::EndDisabled();
    if (bake.IsRunning())
    {
        Gui::SameLine();
        if (Gui::Button("Cancel")) bake.Cancel();
        Gui::ProgressBar(bake.Fraction(), GuiVec2(-1.f, 0.f), bake.Stage().c_str());
    }
    else if (bake.GetFinished() && m_message.empty())
        Gui::TextWrapped("%s: %s", bake.GetLabel().c_str(), bake.GetMessage().c_str());
    if (!m_message.empty()) Gui::TextColored(GuiVec4(1.f, .4f, .4f, 1.f), "%s", m_message.c_str());
    Gui::End();
}
}
