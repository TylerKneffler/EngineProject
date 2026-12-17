#include "pch.h"
#include "Editor/State/TerrainSnapshots.h"

#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/Json.h"
#include "Core/Serialization/SceneSerializer.h"

#include <map>
#include <utility>

namespace Engine::Editor::TerrainSnapshots
{
namespace
{
using Engine::Components::TerrainManager;
using Engine::Serialization::JsonValue;

// Past it, comparing takes about as long as loading.
constexpr size_t LargestComparedSnapshot = 32u * 1024u * 1024u;

// By the names from the root down; null: several have the same.
template<class T> using ByPath = std::map<std::string, T*>;

template<class T> void Add(ByPath<T>& found, const std::string& path, T* value)
{
    const auto [entry, added] = found.emplace(path, value);
    if (!added) entry->second = nullptr;
}

void Collect(JsonValue& objects, const std::string& parent, ByPath<JsonValue>& found)
{
    for (size_t index = 0; index < objects.ArraySize(); ++index)
    {
        JsonValue& object = objects.ArrayAt(index);
        const std::string path = parent + "/" + std::as_const(object)["name"].AsString();
        if (object.Has("components"))
        {
            JsonValue& components = object["components"];
            for (size_t slot = 0; slot < components.ArraySize(); ++slot)
                if (std::as_const(components).ArrayAt(slot)["type"].AsString() == "TerrainManager")
                    Add(found, path, &components.ArrayAt(slot));
        }
        if (object.Has("children")) Collect(object["children"], path, found);
    }
}

ByPath<TerrainManager> Terrains(const Engine::Scene::Scene& scene)
{
    ByPath<TerrainManager> found;
    for (auto* terrain : scene.GetComponents<TerrainManager>())
    {
        std::string path;
        for (const auto* object = terrain->Owner; object; object = object->Parent) path = "/" + object->name + path;
        Add(found, path, terrain);
    }
    return found;
}
}

bool RestoreObjects(Engine::Scene::Scene& scene, const std::string& current, const std::string& target)
{
    const auto terrains = Terrains(scene);
    if (terrains.empty() || current.size() > LargestComparedSnapshot || target.size() > LargestComparedSnapshot)
        return false;
    using Engine::Serialization::SceneSerializer;
    JsonValue before = SceneSerializer::ParseSceneText(current), after = SceneSerializer::ParseSceneText(target);
    ByPath<JsonValue> left, right;
    if (before.Has("objects")) Collect(before["objects"], {}, left);
    if (after.Has("objects")) Collect(after["objects"], {}, right);
    std::vector<std::pair<TerrainManager*, JsonValue>> changes;
    for (const auto& [path, component] : right)
    {
        const auto old = left.find(path);
        const auto terrain = terrains.find(path);
        if (!component || old == left.end() || !old->second || terrain == terrains.end() || !terrain->second) return false;
        JsonValue files = std::as_const(*component)["objectFiles"];
        if (!files.IsArray()) return false;
        if (Engine::Serialization::AssetWriteBinary(files) !=
            Engine::Serialization::AssetWriteBinary(std::as_const(*old->second)["objectFiles"]))
            changes.emplace_back(terrain->second, std::move(files));
        component->Erase("objectFiles");
        old->second->Erase("objectFiles");
    }
    if (changes.empty() || Engine::Serialization::AssetWriteBinary(before) != Engine::Serialization::AssetWriteBinary(after))
        return false;
    for (const auto& [terrain, files] : changes) terrain->ApplyObjectFiles(files);
    return true;
}

void DiscardFiles(Engine::Scene::Scene& scene, const std::string& saved)
{
    const auto terrains = Terrains(scene);
    if (terrains.empty() || saved.empty()) return;
    JsonValue document = Engine::Serialization::SceneSerializer::ParseSceneText(saved);
    ByPath<JsonValue> stored;
    if (document.Has("objects")) Collect(document["objects"], {}, stored);
    for (const auto& [path, terrain] : terrains)
        if (const auto found = stored.find(path); terrain && found != stored.end() && found->second)
            terrain->Deserialize(*found->second);
}
}
