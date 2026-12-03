#include "pch.h"
#include "Engine/Editor/Tools/ImpostorBakeWindow.h"
#include "Engine/Editor/Tools/AssetGeneratorRunner.h"
#include "Engine/Editor/State/EditorState.h"
#include "Engine/Editor/Core/View/Views/ConsoleView.h"
#include "imgui.h"

#include <algorithm>
#include <cstdio>

namespace Engine::Editor
{
namespace fs = std::filesystem;

namespace
{
// Keep in step with tools/bake_octahedral_impostors.py FAMILIES.
constexpr const char* Families[] = { "Oaks", "Conifers", "Broadleaf" };
// Measured: a small oak at the default 8 x 8 views of 128 px (2026-12-03).
constexpr double SecondsPerDefaultTree = 40.0;
}

void ImpostorBakeWindow::Open()
{
    m_open = true;
    m_scanned = false;
}

void ImpostorBakeWindow::Scan(const fs::path& assetsRoot)
{
    // Keep selections across rescans (a finished bake rescans).
    std::vector<fs::path> selected;
    for (const auto& tree : m_trees)
        if (tree.selected) selected.push_back(tree.prefab);
    m_trees.clear();
    std::error_code error;
    for (const char* family : Families)
    {
        const fs::path folder = assetsRoot / "Prefabs" / "Woodland" / family;
        for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
        {
            if (!it->is_regular_file(error) || it->path().extension() != ".prefab") continue;
            Tree tree;
            tree.prefab = it->path();
            tree.family = family;
            tree.name = it->path().stem().string();
            tree.hasImpostor = fs::exists(folder / "Impostors" / it->path().filename(), error);
            tree.selected = std::find(selected.begin(), selected.end(), tree.prefab) != selected.end();
            m_trees.push_back(std::move(tree));
        }
    }
    std::sort(m_trees.begin(), m_trees.end(), [](const Tree& a, const Tree& b) {
        return a.family != b.family ? a.family < b.family : a.name < b.name; });
    m_scanned = true;
}

void ImpostorBakeWindow::Draw(EditorState& state, AssetGeneratorRunner& runner)
{
    if (!m_open) return;
    const bool running = runner.IsRunning();
    // A run just finished (ours or another generator): impostors may exist now.
    if (m_wasRunning && !running) m_scanned = false;
    m_wasRunning = running;
    if (!m_scanned) Scan(runner.AssetsRoot());

    ImGui::SetNextWindowSize(ImVec2(460.f, 560.f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Bake tree impostors", &m_open))
    {
        ImGui::End();
        return;
    }
    ImGui::TextWrapped("Bakes each tree's LOD0 into a hemi-octahedral impostor (Impostors/<Tree>.prefab beside "
        "the tree's prefab). Far trees draw it past the terrain's impostor distance when Far tree impostors "
        "is on (Terrain manager > Far object distance). Rebake after a tree's meshes, leaf textures or colour "
        "change, and for new trees.");
    ImGui::Separator();

    size_t count = 0, missing = 0;
    for (const auto& tree : m_trees)
    {
        count += tree.selected ? 1u : 0u;
        missing += tree.hasImpostor ? 0u : 1u;
    }
    if (ImGui::SmallButton("All")) for (auto& tree : m_trees) tree.selected = true;
    ImGui::SameLine();
    if (ImGui::SmallButton("None")) for (auto& tree : m_trees) tree.selected = false;
    ImGui::SameLine();
    if (ImGui::SmallButton("Without impostor")) for (auto& tree : m_trees) tree.selected = !tree.hasImpostor;
    ImGui::SameLine();
    if (ImGui::SmallButton("Rescan")) Scan(runner.AssetsRoot());
    ImGui::SameLine();
    ImGui::TextDisabled("%zu trees, %zu without impostor", m_trees.size(), missing);

    if (ImGui::BeginChild("trees", ImVec2(0.f, -ImGui::GetFrameHeightWithSpacing() * 6.5f), true))
    {
        const char* family = nullptr;
        for (auto& tree : m_trees)
        {
            if (!family || tree.family != family)
            {
                family = tree.family.c_str();
                ImGui::TextDisabled("%s", family);
            }
            ImGui::PushID(tree.prefab.string().c_str());
            ImGui::Checkbox(tree.name.c_str(), &tree.selected);
            ImGui::SameLine(ImGui::GetContentRegionAvail().x - 70.f);
            if (tree.hasImpostor) ImGui::TextDisabled("impostor");
            else ImGui::TextColored(ImVec4(1.f, .75f, .3f, 1.f), "none");
            ImGui::PopID();
        }
        if (m_trees.empty())
            ImGui::TextDisabled("No prefabs in Assets/Prefabs/Woodland/{Oaks,Conifers,Broadleaf}");
    }
    ImGui::EndChild();

    ImGui::InputTextWithHint("Other prefab", "Assets/Prefabs/.../Tree.prefab", m_otherPrefab, sizeof(m_otherPrefab));
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Any prefab, baked as well (its impostor goes to Impostors/ beside it, its textures "
            "under Models/Impostors).");
    const int grids[]{ 4, 6, 8, 12, 16 };
    const char* gridLabels[]{ "4 x 4", "6 x 6", "8 x 8", "12 x 12", "16 x 16" };
    int gridChoice = 2;
    for (int i = 0; i < 5; ++i) if (grids[i] == m_grid) gridChoice = i;
    if (ImGui::Combo("Views", &gridChoice, gridLabels, 5)) m_grid = grids[gridChoice];
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Views over the upper hemisphere. More views: smaller jumps as the camera moves "
            "round a tree, a larger atlas and a longer bake.");
    const int frames[]{ 64, 128, 256 };
    const char* frameLabels[]{ "64 px", "128 px", "256 px" };
    int frameChoice = 1;
    for (int i = 0; i < 3; ++i) if (frames[i] == m_frame) frameChoice = i;
    if (ImGui::Combo("View size", &frameChoice, frameLabels, 3)) m_frame = frames[frameChoice];
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Pixels per view. 128 is plenty at 3 km and beyond (a tree covers a few pixels).");
    const int atlas = m_grid * m_frame;
    ImGui::TextDisabled("Atlas %d x %d", atlas, atlas);

    const bool other = m_otherPrefab[0] != '\0';
    const size_t jobs = count + (other ? 1u : 0u);
    const double estimate = SecondsPerDefaultTree * double(jobs) *
        (double(m_grid * m_grid) / 64.0) * (double(m_frame * m_frame) / (128.0 * 128.0));
    ImGui::Separator();
    ImGui::BeginDisabled(running || jobs == 0);
    char label[96];
    std::snprintf(label, sizeof(label), "Bake %zu impostor%s", jobs, jobs == 1 ? "" : "s");
    if (ImGui::Button(label))
    {
        AssetGeneratorRunner::Generator bake;
        bake.script = runner.EngineRoot() / "tools" / "bake_octahedral_impostors.py";
        bake.label = "Bake tree impostors";
        for (const auto& tree : m_trees)
            if (tree.selected) { bake.arguments.push_back("--only"); bake.arguments.push_back(tree.name); }
        if (other) { bake.arguments.push_back("--prefab"); bake.arguments.push_back(m_otherPrefab); }
        bake.arguments.push_back("--grid");
        bake.arguments.push_back(std::to_string(m_grid));
        bake.arguments.push_back("--frame");
        bake.arguments.push_back(std::to_string(m_frame));
        std::string error;
        auto* console = state.GetConsole();
        if (runner.Start(bake, &error))
        {
            m_message.clear();
            if (console) console->AddLog(ConsoleView::Level::Build, "[Generators] Bake tree impostors started (" +
                std::to_string(jobs) + " prefab" + (jobs == 1 ? "" : "s") + ")");
        }
        else
        {
            m_message = error;
            if (console) console->AddLog(ConsoleView::Level::Error, "[Generators] " + error);
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (running)
        ImGui::TextDisabled("Running: %s (%.0f s); progress in the Console", runner.RunningLabel().c_str(),
            runner.RunningSeconds());
    else if (jobs)
        ImGui::TextDisabled("about %.0f min", std::max(1.0, estimate / 60.0));
    if (!m_message.empty()) ImGui::TextColored(ImVec4(1.f, .4f, .4f, 1.f), "%s", m_message.c_str());
    ImGui::End();
}
}
