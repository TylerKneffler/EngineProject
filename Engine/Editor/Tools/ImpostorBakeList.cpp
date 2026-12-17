#include "pch.h"
#include "Editor/Tools/ImpostorBakeList.h"
#include "Editor/State/EditorState.h"
#include "Editor/Tools/AssetBake.h"
#include "Editor/Tools/Bake/BakeContext.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Impostor.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"

#include <algorithm>
#include <filesystem>

namespace Engine::Editor
{
namespace fs = std::filesystem;

namespace
{
Bake::ImpostorJob ObjectJob(const Engine::Components::Impostor& impostor)
{
    Bake::ImpostorJob job = Bake::MakeImpostorJob(impostor);
    for (const auto& part : impostor.Parts())
    {
        // The material's file when it has one, else its own values.
        const std::string& file = part.material->GetFilePath();
        job.parts.push_back({ part.mesh->GetFilePath(), file,
            file.empty() ? part.material->Serialize() : Engine::Serialization::JsonValue(), glm::dmat4(part.toObject) });
    }
    return job;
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

bool StartImpostorBake(EditorState& state, std::vector<std::string> prefabs,
    std::vector<Bake::ImpostorJob> jobs, std::string& error)
{
    const size_t count = prefabs.size() + jobs.size();
    return state.GetAssetBake().Start(state, "Bake " + std::to_string(count) + (count == 1 ? " impostor" : " impostors"),
        [prefabs = std::move(prefabs), jobs = std::move(jobs), count](Bake::Context& context) mutable
        {
            // Read first: one that cannot be baked stops the bake before it writes.
            for (const auto& prefab : prefabs) jobs.push_back(Bake::ReadImpostorPrefab(prefab));
            for (size_t index = 0; index < count; ++index)
                Bake::BakeImpostor(context, jobs[index], float(index) / float(count), float(index + 1) / float(count));
            return std::to_string(count) + (count == 1 ? " impostor baked." : " impostors baked.");
        }, error);
}
}
