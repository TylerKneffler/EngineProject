#include "pch.h"
#include "Editor/Tools/ImpostorBakeWindow.h"
#include "Editor/Tools/AssetGeneratorRunner.h"
#include "Editor/State/EditorState.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Impostor.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Serialization/Json.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "imgui.h"

#include <algorithm>
#include <cstdio>
#include <fstream>

namespace Engine::Editor
{
namespace fs = std::filesystem;

namespace
{
// Measured: a small oak at the default 8 x 8 views of 128 px (2026-12-03).
constexpr double SecondsPerDefaultTree = 40.0;

// One --jobs entry (bake_octahedral_impostors.py bake_job): the object's
// parts in its frame and its Impostor's settings.
std::string ObjectJob(const Engine::Components::Impostor& impostor)
{
    using Engine::Serialization::JsonValue;
    JsonValue parts = JsonValue::MakeArray();
    for (const auto& part : impostor.Parts())
    {
        JsonValue matrix = JsonValue::MakeArray();
        for (int column = 0; column < 4; ++column)
            for (int row = 0; row < 4; ++row)
                matrix.Push(JsonValue(part.toObject[column][row]));
        JsonValue entry = JsonValue::MakeObject();
        entry.Set("mesh", JsonValue(part.mesh->GetFilePath()));
        // The material's file when it has one, else its own values.
        entry.Set("material", part.material->GetFilePath().empty() ? part.material->Serialize()
            : JsonValue(part.material->GetFilePath()));
        entry.Set("matrix", std::move(matrix));
        parts.Push(std::move(entry));
    }
    JsonValue job = JsonValue::MakeObject();
    job.Set("name", JsonValue(impostor.BaseName()));
    job.Set("parts", std::move(parts));
    job.Set("layout", JsonValue(std::string(Engine::Components::ImpostorLayoutKey(impostor.Layout()))));
    job.Set("grid", JsonValue(impostor.Views()));
    job.Set("frame", JsonValue(impostor.ViewSize()));
    job.Set("foliage", JsonValue(impostor.foliageShading));
    job.Set("occlusion_floor", JsonValue(impostor.occlusionFloor));
    job.Set("tint", JsonValue(impostor.tint));
    job.Set("out_folder", JsonValue(impostor.outputFolder));
    job.Set("prefab_out", JsonValue(impostor.PrefabAsset()));
    return Engine::Serialization::JsonWriteCompact(job);
}

Engine::Components::TerrainManager* FindManager(Engine::Scene::Scene* scene)
{
    if (!scene) return nullptr;
    for (const auto& object : scene->GetObjects())
        if (auto* manager = object ? object->GetComponent<Engine::Components::TerrainManager>() : nullptr)
            return manager;
    return nullptr;
}
}

void ImpostorBakeWindow::Open()
{
    m_open = true;
    m_scanned = false;
}

void ImpostorBakeWindow::Scan(EditorState& state, const fs::path& assetsRoot)
{
    // Keep selections across rescans (a finished bake rescans).
    std::vector<std::string> selected, unselectedObjects;
    for (const auto& tree : m_trees)
        if (tree.selected) selected.push_back(tree.asset);
    for (const auto& object : m_objects)
        if (!object.selected) unselectedObjects.push_back(object.objectName);
    m_trees.clear();
    m_objects.clear();
    m_scanned = true;
    // Scene objects marked with an Impostor component (Bake on).
    if (auto* scene = state.GetScene())
        for (const auto& owner : scene->GetObjects())
        {
            auto* impostor = owner ? owner->GetComponent<Engine::Components::Impostor>() : nullptr;
            if (!impostor || !impostor->bake) continue;
            Marked marked;
            marked.objectName = owner->name;
            marked.baseName = impostor->BaseName();
            marked.views = impostor->Views();
            marked.viewSize = impostor->ViewSize();
            marked.viewCount = impostor->ViewCount();
            marked.layoutLabel = Engine::Components::ImpostorLayoutKey(impostor->Layout());
            marked.baked = impostor->IsBaked();
            marked.problem = impostor->MissingRequirement();
            marked.selected = std::find(unselectedObjects.begin(), unselectedObjects.end(), owner->name) ==
                unselectedObjects.end();
            if (marked.problem.empty()) marked.job = ObjectJob(*impostor);
            m_objects.push_back(std::move(marked));
        }
    std::sort(m_objects.begin(), m_objects.end(), [](const Marked& a, const Marked& b) {
        return a.objectName < b.objectName; });
    auto* manager = FindManager(state.GetScene());
    if (!manager)
    {
        m_scanNote = "The open scene has no terrain manager.";
        return;
    }
    for (const auto& asset : manager->GetFarImpostorPrefabs())
    {
        const fs::path relative = fs::path(asset.rfind("Assets/", 0) == 0 ? asset.substr(7) : asset);
        Tree tree;
        tree.asset = asset;
        tree.folder = relative.parent_path().generic_string();
        tree.name = relative.stem().string();
        // Its Impostor component (on the prefab root) says how and where.
        Engine::Components::Impostor settings;
        tree.hasComponent = Engine::Components::Impostor::ReadPrefabImpostor(asset, settings) && settings.bake;
        if (tree.hasComponent)
        {
            std::error_code error;
            tree.hasImpostor = fs::exists(Engine::Components::Mesh::ResolveFilePath(settings.PrefabAsset()), error);
            tree.viewCount = settings.ViewCount();
            tree.viewSize = settings.ViewSize();
            tree.layoutLabel = Engine::Components::ImpostorLayoutKey(settings.Layout());
        }
        tree.selected = tree.hasComponent &&
            std::find(selected.begin(), selected.end(), asset) != selected.end();
        m_trees.push_back(std::move(tree));
    }
    std::sort(m_trees.begin(), m_trees.end(), [](const Tree& a, const Tree& b) {
        return a.folder != b.folder ? a.folder < b.folder : a.name < b.name; });
    m_scanNote = m_trees.empty()
        ? "No object layer with Far impostors on places prefabs here (Terrain manager > Object layer settings; "
          "far cells count once they have streamed in while playing)."
        : std::string{};
}

void ImpostorBakeWindow::Draw(EditorState& state, AssetGeneratorRunner& runner)
{
    if (!m_open) return;
    const bool running = runner.IsRunning();
    // A run just finished (ours or another generator): impostors may exist now.
    if (m_wasRunning && !running) m_scanned = false;
    m_wasRunning = running;
    if (!m_scanned) Scan(state, runner.AssetsRoot());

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
    if (ImGui::SmallButton("Rescan")) Scan(state, runner.AssetsRoot());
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
    double estimate = other ? SecondsPerDefaultTree : 0.0;
    for (const auto& tree : m_trees)
        if (tree.selected)
            estimate += SecondsPerDefaultTree * (double(tree.viewCount) / 64.0) *
                (double(tree.viewSize * tree.viewSize) / (128.0 * 128.0));
    for (const auto& object : m_objects)
        if (object.selected && object.problem.empty())
            estimate += SecondsPerDefaultTree * (double(object.viewCount) / 64.0) *
                (double(object.viewSize * object.viewSize) / (128.0 * 128.0));
    ImGui::Separator();
    ImGui::BeginDisabled(running || jobs == 0);
    char label[96];
    std::snprintf(label, sizeof(label), "Bake %zu impostor%s", jobs, jobs == 1 ? "" : "s");
    if (ImGui::Button(label))
    {
        AssetGeneratorRunner::Generator bake;
        bake.script = runner.EngineRoot() / "tools" / "bake_octahedral_impostors.py";
        bake.label = "Bake impostors";
        bake.assets = runner.ProjectAssetsRoot();
        bake.arguments = { "--assets", bake.assets.string() };
        for (const auto& tree : m_trees)
            if (tree.selected) { bake.arguments.push_back("--prefab"); bake.arguments.push_back(tree.asset); }
        if (other) { bake.arguments.push_back("--prefab"); bake.arguments.push_back(m_otherPrefab); }
        std::string error;
        if (objectCount)
        {
            // The objects' settings go in a job file (one entry per object).
            std::string list = "{\"jobs\": [";
            bool first = true;
            for (const auto& object : m_objects)
                if (object.selected && object.problem.empty())
                {
                    list += (first ? "" : ", ") + object.job;
                    first = false;
                }
            list += "]}\n";
            std::error_code tempError;
            const fs::path jobFile = fs::temp_directory_path(tempError) / "engine_impostor_jobs.json";
            std::ofstream out(jobFile, std::ios::binary | std::ios::trunc);
            out << list;
            if (!out) error = "Could not write " + jobFile.string();
            bake.arguments.push_back("--jobs");
            bake.arguments.push_back(jobFile.string());
        }
        auto* console = state.GetConsole();
        if (error.empty() && runner.Start(bake, &error))
        {
            m_message.clear();
            if (console) console->AddLog(ConsoleView::Level::Build, "[Generators] Bake impostors started (" +
                std::to_string(jobs) + (jobs == 1 ? " impostor)" : " impostors)"));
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
