#include "pch.h"
#include "Editor/Tools/ImpostorBakeList.h"
#include "Editor/State/EditorState.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Impostor.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Serialization/Json.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"

#include <algorithm>
#include <fstream>

namespace Engine::Editor
{
namespace fs = std::filesystem;

namespace
{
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

void ScanImpostors(EditorState& state, std::vector<ImpostorTree>& trees,
    std::vector<ImpostorObject>& objects, std::string& note)
{
    // Keep selections across rescans (a finished bake rescans).
    std::vector<std::string> selected, unselectedObjects;
    for (const auto& tree : trees)
        if (tree.selected) selected.push_back(tree.asset);
    for (const auto& object : objects)
        if (!object.selected) unselectedObjects.push_back(object.objectName);
    trees.clear();
    objects.clear();
    // Scene objects marked with an Impostor component (Bake on).
    if (auto* scene = state.GetScene())
        for (const auto& owner : scene->GetObjects())
        {
            auto* impostor = owner ? owner->GetComponent<Engine::Components::Impostor>() : nullptr;
            if (!impostor || !impostor->bake) continue;
            ImpostorObject marked;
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
            objects.push_back(std::move(marked));
        }
    std::sort(objects.begin(), objects.end(), [](const ImpostorObject& a, const ImpostorObject& b) {
        return a.objectName < b.objectName; });
    auto* manager = FindManager(state.GetScene());
    if (!manager)
    {
        note = "The open scene has no terrain manager.";
        return;
    }
    for (const auto& asset : manager->GetFarImpostorPrefabs())
    {
        const fs::path relative = fs::path(asset.rfind("Assets/", 0) == 0 ? asset.substr(7) : asset);
        ImpostorTree tree;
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
        trees.push_back(std::move(tree));
    }
    std::sort(trees.begin(), trees.end(), [](const ImpostorTree& a, const ImpostorTree& b) {
        return a.folder != b.folder ? a.folder < b.folder : a.name < b.name; });
    note = trees.empty()
        ? "No object layer with Far impostors on places prefabs here (Terrain manager > Object layer settings; "
          "far cells count once they have streamed in while playing)."
        : std::string{};
}

bool PrepareImpostorBake(const AssetGeneratorRunner& runner, const std::vector<std::string>& prefabs,
    const std::vector<std::string>& jobs, AssetGeneratorRunner::Generator& bake, std::string& error)
{
    bake.script = runner.EngineRoot() / "tools" / "bake_octahedral_impostors.py";
    bake.label = "Bake impostors";
    bake.assets = runner.ProjectAssetsRoot();
    bake.arguments = { "--assets", bake.assets.string() };
    for (const auto& prefab : prefabs) { bake.arguments.push_back("--prefab"); bake.arguments.push_back(prefab); }
    if (jobs.empty()) return true;
    // The objects' settings go in a job file (one entry per object).
    std::string list = "{\"jobs\": [";
    for (size_t index = 0; index < jobs.size(); ++index) list += (index ? ", " : "") + jobs[index];
    list += "]}\n";
    std::error_code tempError;
    const fs::path jobFile = fs::temp_directory_path(tempError) / "engine_impostor_jobs.json";
    std::ofstream out(jobFile, std::ios::binary | std::ios::trunc);
    out << list;
    if (!out) { error = "Could not write " + jobFile.string(); return false; }
    bake.arguments.push_back("--jobs");
    bake.arguments.push_back(jobFile.string());
    return true;
}
}
