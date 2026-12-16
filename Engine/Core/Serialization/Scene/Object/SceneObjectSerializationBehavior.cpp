#include "Core/Serialization/SceneSerializerInternal.h"
#include "Core/Serialization/Json.h"
#include "Core/Serialization/PrefabLoadProfile.h"
#include "Core/Serialization/PreparedPrefab.h"
#include "Core/Scene/Scene.h"
#include "Core/Scene/Settings/SceneSettingsSerialization.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Scene/Object.h"
#include "Core/Components/Component.h"
#include "Core/Components/Script.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Lighting/Light.h"
#include "Core/Components/Sprite/Sprite.h"
#include "Core/Components/Audio/AudioSource.h"
#include "Core/Components/Physics/PrimitiveObjectCollider.h"
#include "Core/Components/Physics/MeshObjectCollider.h"
#include "Core/Components/Physics/Cloth.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Components/UI/Canvas.h"
#include "Core/Components/UI/UIObject.h"
#include "Core/Components/UI/UIText.h"
#include "Core/Components/Sprite/SpriteAnimationManager.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Components/Animation/AnimationManager.h"
#include "Core/Components/Animation/RigController.h"
#include "Core/Components/Animation/RigConstraints.h"
#include "Core/Components/Animation/RigMorphControls.h"
#include "Core/Components/Physics/RigPhysicsBinding.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Components/Animation/SkinnedMesh.h"
#include "Core/Rendering/Lighting/BakedLightingData.h"
#include <pugixml.hpp>
#include <fstream>
#include <algorithm>
#include <cerrno>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <functional>
#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <sstream>
#include <vector>

namespace Engine::Serialization::Detail
{
namespace
{
std::string CurrentComponentType(const std::string& type)
{
    if (type == "PmxRigController") return "RigController";
    if (type == "PmxMaterialMorph") return "MaterialPropertyMorph";
    if (type == "VmdSceneTrack") return "SceneCameraLightTrack";
    return type;
}

JsonValue CurrentComponentData(const JsonValue& source)
{
    if (source["type"].AsString() != "VmdSceneTrack") return source;
    JsonValue migrated = source;
    migrated.Set("type", JsonValue("SceneCameraLightTrack"));
    if (source["interpolationEncoding"].AsString() == "normalized")
        return migrated;
    JsonValue cameras = JsonValue::MakeArray();
    for (size_t i = 0; i < source["cameras"].ArraySize(); ++i)
    {
        JsonValue key = source["cameras"].ArrayAt(i);
        JsonValue controls = JsonValue::MakeArray();
        for (size_t j = 0; j < key["interpolation"].ArraySize(); ++j)
            controls.Push(JsonValue(key["interpolation"].ArrayAt(j).AsFloat() / 127.f));
        key.Set("interpolation", std::move(controls));
        cameras.Push(std::move(key));
    }
    migrated.Set("cameras", std::move(cameras));
    return migrated;
}

bool DeserializeExpandedObject(
    Engine::Core::Object& object,
    Engine::Scene::Scene& scene,
    const JsonValue& node,
    Engine::Graphics::IGraphicsProvider* graphicsProvider,
    const std::unordered_map<std::string, SceneSerializer::Factory>& registry,
    const SceneObjectBehavior::DeserializeOptions& options);
bool DeserializeExpandedObjectShallow(
    Engine::Core::Object& object,
    Engine::Scene::Scene& scene,
    const JsonValue& node,
    Engine::Graphics::IGraphicsProvider* graphicsProvider,
    const std::unordered_map<std::string, SceneSerializer::Factory>& registry,
    const SceneObjectBehavior::DeserializeOptions& options);

Engine::Core::Object* DeserializeObjectNodeInternal(
    Engine::Scene::Scene& scene,
    const JsonValue& node,
    Engine::Graphics::IGraphicsProvider* graphicsProvider,
    const std::unordered_map<std::string, SceneSerializer::Factory>& registry,
    const SceneObjectBehavior::DeserializeOptions& options)
{
    if (!node.IsObject()) return nullptr;
    if (node.Has("prefab"))
    {
        Engine::Core::Object* object = SceneSerializer::InstantiatePrefab(
            scene, node["prefab"].AsString(), graphicsProvider);
        if (!object)
            throw std::runtime_error("Could not instantiate prefab '" +
                node["prefab"].AsString() + "'");
        SceneObjectBehavior::DeserializeTransform(object->transform, node["transform"]);
        if (node.Has("enabled")) object->enabled = node["enabled"].AsBool();
        if (node.Has("layer")) object->layer = std::max(0, node["layer"].AsInt());
        object->isStatic = node.Has("static") && node["static"].AsBool();
        if (node.Has("prefabOverrides"))
            SceneObjectBehavior::ApplyPrefabPatches(
                *object, node["prefabOverrides"], graphicsProvider);
        SceneObjectBehavior::ApplyBakedMaterialOverrides(
            *object, node, graphicsProvider);
        return object;
    }

    Engine::Core::Object* object = scene.AddObject();
    if (!DeserializeExpandedObjectShallow(
            *object, scene, node, graphicsProvider, registry, options))
    {
        scene.RemoveObject(object);
        return nullptr;
    }
    return object;
}

Engine::Core::Object* DeserializeObjectTreeInternal(
    Engine::Scene::Scene& scene,
    const JsonValue& node,
    Engine::Graphics::IGraphicsProvider* graphicsProvider,
    const std::unordered_map<std::string, SceneSerializer::Factory>& registry,
    const SceneObjectBehavior::DeserializeOptions& options)
{
    if (!node.IsObject())
        return nullptr;

    if (node.Has("prefab"))
    {
        Engine::Core::Object* object = SceneSerializer::InstantiatePrefab(
            scene, node["prefab"].AsString(), graphicsProvider);
        if (!object)
            throw std::runtime_error(
                "Could not instantiate prefab '" +
                node["prefab"].AsString() + "'");
        SceneObjectBehavior::DeserializeTransform(object->transform, node["transform"]);
        if (node.Has("enabled"))
            object->enabled = node["enabled"].AsBool();
        if (node.Has("layer"))
            object->layer = std::max(0, node["layer"].AsInt());
        object->isStatic = node.Has("static") && node["static"].AsBool();
        if (node.Has("prefabOverrides"))
            SceneObjectBehavior::ApplyPrefabPatches(
                *object, node["prefabOverrides"], graphicsProvider);
        SceneObjectBehavior::ApplyBakedMaterialOverrides(
            *object, node, graphicsProvider);
        return object;
    }

    Engine::Core::Object* object = scene.AddObject();
    if (!DeserializeExpandedObject(
        *object, scene, node, graphicsProvider, registry, options))
    {
        scene.RemoveObject(object);
        return nullptr;
    }
    return object;
}

bool DeserializeExpandedObjectShallow(
    Engine::Core::Object& object,
    Engine::Scene::Scene& scene,
    const JsonValue& node,
    Engine::Graphics::IGraphicsProvider* graphicsProvider,
    const std::unordered_map<std::string, SceneSerializer::Factory>& registry,
    const SceneObjectBehavior::DeserializeOptions& options)
{
    if (!node.IsObject() || node.Has("prefab"))
        return false;

    if (node.Has("name"))
        object.name = node["name"].AsString();
    else if (options.assignDefaultNameIfMissing)
        object.name = "Object";
    object.enabled = !node.Has("enabled") || node["enabled"].AsBool();
    object.layer = node.Has("layer") ? std::max(0, node["layer"].AsInt()) : 0;
    object.isStatic = node.Has("static") && node["static"].AsBool();

    SceneObjectBehavior::DeserializeTransform(object.transform, node["transform"]);

    const JsonValue& components = node["components"];
    for (std::size_t i = 0; i < components.ArraySize(); ++i)
    {
        const JsonValue& componentNode = components.ArrayAt(i);
        const std::string type = CurrentComponentType(
            componentNode["type"].AsString());
        const SceneSerializer::Factory* factory =
            ComponentRegistryBehavior::FindFactory(registry, type);
        if (!factory)
        {
            if (options.allowLegacyModelBindings)
            {
                if (type == "ModelNode" && options.legacyModelBindings)
                {
                    options.legacyModelBindings->emplace_back(
                        &object,
                        static_cast<unsigned>(componentNode["nodeIndex"].AsInt()));
                    continue;
                }
                if (type == "MorphTargets")
                {
                    if (Engine::Components::Mesh* mesh =
                        object.GetComponent<Engine::Components::Mesh>())
                        mesh->DeserializeLegacyMorphTargets(componentNode);
                    continue;
                }
            }

            std::string message =
                "[SceneSerializer] Unknown component type '" +
                type + "' on object '" + object.name + "' (skipped)\n";
            OutputDebugStringA(message.c_str());
            continue;
        }

        Engine::Core::Component* component = PreparedPrefab::TakeComponent(componentNode);
        const bool prepared = component != nullptr;
        if (!component) component = (*factory)();
        component->Owner = &object;
        {
            PrefabLoadProfile::Stage stage(PrefabLoadProfile::Enabled()
                ? "component_" + type : "");
            if (!prepared)
            {
                if (componentNode["type"].AsString() == "VmdSceneTrack")
                {
                    const JsonValue migrated = CurrentComponentData(componentNode);
                    component->Deserialize(migrated);
                }
                else component->Deserialize(componentNode);
            }
            component->OnAfterDeserialize(nullptr);
        }
        if (graphicsProvider) scene.QueueObjectGraphicsPreparation(&object);
        object.AssertSceneOwner();
        object.Components.push_back(component);
    }

    // Deserialization attaches components directly rather than using
    // Object::AddComponent. Publish the completed owner to existing typed,
    // render and update caches, including caches warmed by a previous scene.
    object.NotifyStructureChanged();

    // Convert old serialized rig payloads after the component loop so the
    // new components can participate in normal runtime evaluation.
    if (auto* legacy = object.GetComponent<Engine::Components::RigController>())
        legacy->EnsureComponents();

    return true;
}

bool DeserializeExpandedObject(
    Engine::Core::Object& object,
    Engine::Scene::Scene& scene,
    const JsonValue& node,
    Engine::Graphics::IGraphicsProvider* graphicsProvider,
    const std::unordered_map<std::string, SceneSerializer::Factory>& registry,
    const SceneObjectBehavior::DeserializeOptions& options)
{
    if (!DeserializeExpandedObjectShallow(
            object, scene, node, graphicsProvider, registry, options))
        return false;
    const JsonValue& children = node["children"];
    for (std::size_t i = 0; i < children.ArraySize(); ++i)
    {
        Engine::Core::Object* child = DeserializeObjectTreeInternal(
            scene, children.ArrayAt(i), graphicsProvider, registry, options);
        if (!child)
            throw std::runtime_error("Could not instantiate child object");
        scene.SetParentLocal(child, &object);
    }
    return true;
}
}

// ---- Serialise a single Engine::Core::Object (recursive) ----------------------------------
JsonValue SceneObjectBehavior::SerializeTransform(const Engine::Components::Transform& transform)
{
    return transform.Serialize();
}

void SceneObjectBehavior::DeserializeTransform(Engine::Components::Transform& transform, const JsonValue& node)
{
    if (!node.IsObject())
        return;
    transform.Deserialize(node);
}

Engine::Core::Object* SceneObjectBehavior::DeserializeObjectTree(
    Engine::Scene::Scene& scene,
    const JsonValue& node,
    Engine::Graphics::IGraphicsProvider* graphicsProvider,
    const std::unordered_map<std::string, SceneSerializer::Factory>& registry,
    const DeserializeOptions& options)
{
    return DeserializeObjectTreeInternal(
        scene, node, graphicsProvider, registry, options);
}

Engine::Core::Object* SceneObjectBehavior::DeserializeObjectNode(
    Engine::Scene::Scene& scene,
    const JsonValue& node,
    Engine::Graphics::IGraphicsProvider* graphicsProvider,
    const std::unordered_map<std::string, SceneSerializer::Factory>& registry,
    const DeserializeOptions& options)
{
    return DeserializeObjectNodeInternal(
        scene, node, graphicsProvider, registry, options);
}

bool SceneObjectBehavior::DeserializeObjectTreeInto(
    Engine::Core::Object& object,
    Engine::Scene::Scene& scene,
    const JsonValue& node,
    Engine::Graphics::IGraphicsProvider* graphicsProvider,
    const std::unordered_map<std::string, SceneSerializer::Factory>& registry,
    const DeserializeOptions& options)
{
    return DeserializeExpandedObject(
        object, scene, node, graphicsProvider, registry, options);
}

void SceneObjectBehavior::SetPrefabSourceSnapshot(Engine::Core::Object& object, const JsonValue& source)
{
    object.PrefabSourceSnapshot = JsonWriteCompact(source);
    Engine::Components::Transform sourceTransform;
    DeserializeTransform(sourceTransform, source["transform"]);
    object.PrefabSourcePosition = sourceTransform.position;
    object.PrefabSourceRotation = sourceTransform.rotation;
    object.PrefabSourceScale = sourceTransform.scale;
    object.PrefabSourceTransformValid = true;
    object.PrefabOverrideCacheValid = false;
}

bool SceneObjectBehavior::PrefabRootTransformDiffers(const Engine::Core::Object& instance)
{
    if (!instance.PrefabSourceTransformValid)
        return false;
    constexpr float epsilon = 0.000001f;
    const auto differs = [epsilon](const glm::vec3& left, const glm::vec3& right)
    {
        return std::abs(left.x - right.x) > epsilon ||
            std::abs(left.y - right.y) > epsilon ||
            std::abs(left.z - right.z) > epsilon;
    };
    return differs(instance.transform.position, instance.PrefabSourcePosition) ||
        differs(instance.transform.rotation, instance.PrefabSourceRotation) ||
        differs(instance.transform.scale, instance.PrefabSourceScale);
}

JsonValue SceneObjectBehavior::SerializeBakedMaterialOverrides(const Engine::Core::Object& root)
{
    JsonValue overrides = JsonValue::MakeArray();
    std::function<void(const Engine::Core::Object&, std::vector<size_t>)> visit =
        [&](const Engine::Core::Object& object, std::vector<size_t> path)
    {
        const auto* baked = object.GetComponent<Engine::Rendering::BakedLightingData>();
        const auto* material = object.GetComponent<Engine::Components::Material>();
        if (baked && material)
        {
            JsonValue entry = JsonValue::MakeObject();
            JsonValue serializedPath = JsonValue::MakeArray();
            for (const size_t index : path)
                serializedPath.Push(JsonValue(static_cast<int>(index)));
            entry.Set("path", std::move(serializedPath));
            entry.Set("material", material->Serialize());
            entry.Set("bakedLighting", baked->Serialize());
            overrides.Push(std::move(entry));
        }
        for (size_t index = 0; index < object.Children.size(); ++index)
        {
            auto childPath = path;
            childPath.push_back(index);
            visit(*object.Children[index], std::move(childPath));
        }
    };
    visit(root, {});
    return overrides;
}

void SceneObjectBehavior::ApplyBakedMaterialOverrides(Engine::Core::Object& root, const JsonValue& node,
    Engine::Graphics::IGraphicsProvider* graphicsProvider)
{
    const JsonValue& overrides = node["bakedMaterialOverrides"];
    for (size_t overrideIndex = 0;
        overrideIndex < overrides.ArraySize(); ++overrideIndex)
    {
        const JsonValue& entry = overrides.ArrayAt(overrideIndex);
        Engine::Core::Object* object = &root;
        const JsonValue& path = entry["path"];
        bool validPath = true;
        for (size_t depth = 0; depth < path.ArraySize(); ++depth)
        {
            const int index = path.ArrayAt(depth).AsInt();
            if (index < 0 || static_cast<size_t>(index) >= object->Children.size())
            {
                validPath = false;
                break;
            }
            object = object->Children[static_cast<size_t>(index)];
        }
        if (!validPath || !entry["material"].IsObject() ||
            !entry["bakedLighting"].IsObject())
            continue;

        Engine::Components::Material* material = object->GetComponent<Engine::Components::Material>();
        if (!material)
            material = object->AddComponent<Engine::Components::Material>();
        material->Deserialize(entry["material"]);
        material->OnAfterDeserialize(nullptr);
        if (graphicsProvider && object->GetScene())
            object->GetScene()->QueueObjectGraphicsPreparation(object);

        Engine::Rendering::BakedLightingData* baked = object->GetComponent<Engine::Rendering::BakedLightingData>();
        if (!baked)
            baked = object->AddComponent<Engine::Rendering::BakedLightingData>();
        baked->Deserialize(entry["bakedLighting"]);
    }
}

JsonValue SceneObjectBehavior::SerializeObject(
    const Engine::Core::Object& obj,
    bool serialisePrefabAsReference)
{
    JsonValue node = JsonValue::MakeObject();
    if (serialisePrefabAsReference && obj.Prefab)
    {
        node.Set("prefab", JsonValue(obj.Prefab->GetPath()));
        node.Set("transform", SerializeTransform(obj.transform));
        if (obj.layer != 0) node.Set("layer", JsonValue(obj.layer));
        if (obj.isStatic) node.Set("static", JsonValue(true));
        EnsurePrefabPatchCache(obj);
        JsonValue prefabOverrides = JsonValue::MakeArray();
        try
        {
            if (!obj.PrefabOverridePatchSnapshot.empty())
                prefabOverrides = AssetParse(obj.PrefabOverridePatchSnapshot);
        }
        catch (...) {}
        if (prefabOverrides.ArraySize() > 0)
            node.Set("prefabOverrides", std::move(prefabOverrides));
        const JsonValue overrides = SerializeBakedMaterialOverrides(obj);
        if (overrides.ArraySize() > 0)
            node.Set("bakedMaterialOverrides", overrides);
        return node;
    }

    node.Set("name", JsonValue(obj.name));
    node.Set("enabled", JsonValue(obj.enabled));
    // Written only off the Default layer so existing files stay unchanged.
    if (obj.layer != 0) node.Set("layer", JsonValue(obj.layer));
    // Written only when set, so existing files stay unchanged.
    if (obj.isStatic) node.Set("static", JsonValue(true));

    // Engine::Components::Transform
    node.Set("transform", SerializeTransform(obj.transform));

    // Components
    JsonValue comps = JsonValue::MakeArray();
    for (const Engine::Core::Component* comp : obj.Components)
        comps.Push(comp->Serialize());
    node.Set("components", std::move(comps));

    // Children (recursive)
    JsonValue children = JsonValue::MakeArray();
    for (const Engine::Core::Object* child : obj.Children)
        if (child && !child->runtimeOnly)
            children.Push(SerializeObject(*child, true));
    node.Set("children", std::move(children));

    return node;
}

bool SceneObjectBehavior::JsonEquals(const JsonValue& left, const JsonValue& right)
{
    if (left.GetType() != right.GetType()) return false;
    switch (left.GetType())
    {
    case JsonValue::Type::Null: return true;
    case JsonValue::Type::Bool: return left.AsBool() == right.AsBool();
    case JsonValue::Type::Number:
    {
        const double a = left.AsDouble();
        const double b = right.AsDouble();
        return std::abs(a - b) <= 0.000001 * std::max({ 1.0, std::abs(a), std::abs(b) });
    }
    case JsonValue::Type::String: return left.AsString() == right.AsString();
    case JsonValue::Type::Array:
        if (left.ArraySize() != right.ArraySize()) return false;
        for (size_t i = 0; i < left.ArraySize(); ++i)
            if (!JsonEquals(left.ArrayAt(i), right.ArrayAt(i))) return false;
        return true;
    case JsonValue::Type::Object:
        if (left.ObjectSize() != right.ObjectSize()) return false;
        for (size_t i = 0; i < left.ObjectSize(); ++i)
        {
            const std::string& key = left.ObjectKey(i);
            if (!right.Has(key) || !JsonEquals(left.ObjectValue(i), right[key]))
                return false;
        }
        return true;
    }
    return false;
}

JsonValue SceneObjectBehavior::PathWith(const JsonValue& path, const std::string& key)
{
    JsonValue result = path;
    JsonValue segment = JsonValue::MakeObject();
    segment.Set("key", JsonValue(key));
    result.Push(std::move(segment));
    return result;
}

JsonValue SceneObjectBehavior::PathWith(const JsonValue& path, size_t index)
{
    JsonValue result = path;
    JsonValue segment = JsonValue::MakeObject();
    segment.Set("index", JsonValue(static_cast<int>(index)));
    result.Push(std::move(segment));
    return result;
}

void SceneObjectBehavior::AddPatch(JsonValue& patches, const JsonValue& path,
    const JsonValue* value)
{
    JsonValue patch = JsonValue::MakeObject();
    patch.Set("path", path);
    if (value) patch.Set("value", *value);
    else patch.Set("remove", JsonValue(true));
    patches.Push(std::move(patch));
}

void SceneObjectBehavior::DiffJson(const JsonValue& baseline, const JsonValue& current,
    const JsonValue& path, JsonValue& patches, bool skipRootTransform)
{
    // Unchanged tracks can contain millions of samples. Compare their values
    // before allocating and deep-copying a patch path for each sample.
    if (JsonEquals(baseline, current)) return;
    if (baseline.GetType() != current.GetType())
    {
        AddPatch(patches, path, &current);
        return;
    }
    if (baseline.IsObject())
    {
        for (size_t i = 0; i < current.ObjectSize(); ++i)
        {
            const std::string& key = current.ObjectKey(i);
            if (skipRootTransform && path.ArraySize() == 0 && key == "transform")
                continue;
            // The root's static flag is stored on the instance's scene node,
            // not as a prefab override.
            if (path.ArraySize() == 0 && key == "static") continue;
            const JsonValue nextPath = PathWith(path, key);
            if (!baseline.Has(key)) AddPatch(patches, nextPath, &current.ObjectValue(i));
            else DiffJson(baseline[key], current.ObjectValue(i), nextPath,
                patches, skipRootTransform);
        }
        for (size_t i = 0; i < baseline.ObjectSize(); ++i)
        {
            const std::string& key = baseline.ObjectKey(i);
            if ((skipRootTransform && path.ArraySize() == 0 && key == "transform") ||
                (path.ArraySize() == 0 && key == "static") ||
                current.Has(key)) continue;
            const JsonValue nextPath = PathWith(path, key);
            AddPatch(patches, nextPath, nullptr);
        }
        return;
    }
    if (baseline.IsArray())
    {
        if (baseline.ArraySize() != current.ArraySize())
        {
            AddPatch(patches, path, &current);
            return;
        }
        for (size_t i = 0; i < current.ArraySize(); ++i)
            DiffJson(baseline.ArrayAt(i), current.ArrayAt(i), PathWith(path, i),
                patches, skipRootTransform);
        return;
    }
    if (!JsonEquals(baseline, current)) AddPatch(patches, path, &current);
}

JsonValue SceneObjectBehavior::BuildPrefabPatches(const Engine::Core::Object& instance,
    bool includeRootTransform)
{
    PrefabLoadProfile::Stage stage("prefab_patch_build");
    JsonValue patches = JsonValue::MakeArray();
    if (instance.GetPrefabSourceSnapshot().empty()) return patches;
    try
    {
        const JsonValue baseline = JsonParse(instance.GetPrefabSourceSnapshot());
        const JsonValue current = SerializeObject(instance, false);
        DiffJson(baseline, current, JsonValue::MakeArray(), patches,
            !includeRootTransform);
    }
    catch (...) {}
    return patches;
}

void SceneObjectBehavior::EnsurePrefabPatchCache(const Engine::Core::Object& instance)
{
    if (instance.PrefabOverrideCacheValid) return;
    const JsonValue nonTransform = BuildPrefabPatches(instance, false);
    instance.PrefabOverridePatchSnapshot = AssetWriteBinary(nonTransform);
    instance.PrefabHasNonTransformOverrides = nonTransform.ArraySize() > 0;
    instance.PrefabHasOverrides = instance.PrefabHasNonTransformOverrides ||
        PrefabRootTransformDiffers(instance);
    instance.PrefabOverrideCacheValid = true;
}

bool SceneObjectBehavior::ApplyPatch(JsonValue& target, const JsonValue& patch)
{
    const JsonValue& path = patch["path"];
    if (!path.IsArray() || path.ArraySize() == 0) return false;
    JsonValue* node = &target;
    for (size_t i = 0; i + 1 < path.ArraySize(); ++i)
    {
        const JsonValue& segment = path.ArrayAt(i);
        if (segment.Has("key")) node = &(*node)[segment["key"].AsString()];
        else if (segment.Has("index") && node->IsArray() &&
            segment["index"].AsInt() >= 0 &&
            static_cast<size_t>(segment["index"].AsInt()) < node->ArraySize())
            node = &node->ArrayAt(static_cast<size_t>(segment["index"].AsInt()));
        else return false;
    }
    const JsonValue& last = path.ArrayAt(path.ArraySize() - 1);
    if (last.Has("key"))
    {
        const std::string key = last["key"].AsString();
        if (patch.Has("remove")) node->Erase(key);
        else (*node)[key] = patch["value"];
        return true;
    }
    if (last.Has("index") && node->IsArray())
    {
        const int index = last["index"].AsInt();
        if (index < 0 || static_cast<size_t>(index) >= node->ArraySize()) return false;
        node->ArrayAt(static_cast<size_t>(index)) = patch["value"];
        return true;
    }
    return false;
}

bool SceneObjectBehavior::ApplyObjectState(Engine::Core::Object& object, const JsonValue& node,
    Engine::Graphics::IGraphicsProvider* graphicsProvider)
{
    if (!node.IsObject()) return false;
    if (node.Has("prefab"))
    {
        if (node.Has("name")) object.name = node["name"].AsString();
        object.enabled = !node.Has("enabled") || node["enabled"].AsBool();
    object.layer = node.Has("layer") ? std::max(0, node["layer"].AsInt()) : 0;
    object.isStatic = node.Has("static") && node["static"].AsBool();
        DeserializeTransform(object.transform, node["transform"]);
        return true;
    }
    const JsonValue& components = node["components"];
    bool componentLayoutChanged = components.ArraySize() != object.Components.size();
    if (!componentLayoutChanged)
    {
        auto existing = object.Components.begin();
        for (size_t i = 0; i < components.ArraySize(); ++i, ++existing)
            if (!*existing || (*existing)->GetTypeName() !=
                CurrentComponentType(components.ArrayAt(i)["type"].AsString()))
            {
                componentLayoutChanged = true;
                break;
            }
    }
    if (componentLayoutChanged)
    {
        std::vector<std::unique_ptr<Engine::Core::Component>> replacements;
        replacements.reserve(components.ArraySize());
        for (size_t i = 0; i < components.ArraySize(); ++i)
        {
            auto replacement = std::unique_ptr<Engine::Core::Component>(
                SceneSerializer::CreateRegisteredComponent(CurrentComponentType(
                    components.ArrayAt(i)["type"].AsString())));
            if (!replacement) return false;
            replacement->Owner = &object;
            replacements.push_back(std::move(replacement));
        }
        if (object.GetScene())
            object.GetScene()->WaitForSceneJobs();
        if (object.GetScene())
            object.GetScene()->WaitForGpuResourceDestruction();
        for (Engine::Core::Component* component : object.Components)
        {
            if (component) { component->FenceBackgroundWork(); component->DispatchDestroy(); }
            delete component;
        }
        object.AssertSceneOwner();
        object.Components.clear();
        for (auto& replacement : replacements)
            object.Components.push_back(replacement.release());
        object.NotifyStructureChanged();
    }
    if (node.Has("name")) object.name = node["name"].AsString();
    object.enabled = !node.Has("enabled") || node["enabled"].AsBool();
    object.layer = node.Has("layer") ? std::max(0, node["layer"].AsInt()) : 0;
    object.isStatic = node.Has("static") && node["static"].AsBool();
    DeserializeTransform(object.transform, node["transform"]);
    auto component = object.Components.begin();
    for (size_t i = 0; i < components.ArraySize(); ++i, ++component)
    {
        const JsonValue& source = components.ArrayAt(i);
        if (!*component || (*component)->GetTypeName() !=
            CurrentComponentType(source["type"].AsString())) return false;
        // A transform/enabled override must not reload every mesh, material,
        // rig and animation asset in the prefab.
        if (!componentLayoutChanged && JsonEquals((*component)->Serialize(), source))
            continue;
        if (source["type"].AsString() == "VmdSceneTrack")
        {
            const JsonValue migrated = CurrentComponentData(source);
            (*component)->Deserialize(migrated);
        }
        else (*component)->Deserialize(source);
        (*component)->OnAfterDeserialize(nullptr);
        if (graphicsProvider && object.GetScene())
            object.GetScene()->QueueObjectGraphicsPreparation(&object);
    }
    const JsonValue& children = node["children"];
    if (children.ArraySize() != object.Children.size()) return false;
    for (size_t i = 0; i < children.ArraySize(); ++i)
        if (!ApplyObjectState(*object.Children[i], children.ArrayAt(i), graphicsProvider))
            return false;
    return true;
}

bool SceneObjectBehavior::ApplyPrefabPatches(Engine::Core::Object& instance, const JsonValue& patches,
    Engine::Graphics::IGraphicsProvider* graphicsProvider)
{
    if (instance.GetPrefabSourceSnapshot().empty()) return false;
    JsonValue merged;
    try { merged = JsonParse(instance.GetPrefabSourceSnapshot()); }
    catch (...) { return false; }
    for (size_t i = 0; i < patches.ArraySize(); ++i)
        if (!ApplyPatch(merged, patches.ArrayAt(i))) return false;
    const Engine::Components::Transform placement = instance.transform;
    const bool applied = ApplyObjectState(instance, merged, graphicsProvider);
    instance.transform = placement;
    // Instantiating marked the cache as "no overrides"; saving would drop these.
    instance.PrefabOverrideCacheValid = false;
    return applied;
}

JsonValue SceneObjectBehavior::SerializeScene(const Engine::Scene::Scene& scene)
{
    JsonValue root = JsonValue::MakeObject();
    root.Set("version", JsonValue(1));

    // Settings
    root.Set("settings", Engine::Scene::SerializeSceneSettings(scene.settings));

    // Objects â€” only root-level (no parent)
    JsonValue objects = JsonValue::MakeArray();
    for (const auto& obj : scene.GetObjects())
        if (obj->Parent == nullptr && !obj->runtimeOnly)
            objects.Push(SerializeObject(*obj));
    root.Set("objects", std::move(objects));

    return root;
}

}
