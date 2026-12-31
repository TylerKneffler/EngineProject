#include "Core/Serialization/SceneSerializerInternal.h"
#include "Core/Platform/DebugOutput.h"
#include "Core/Serialization/Json.h"
#include "Core/Serialization/PrefabLoadProfile.h"
#include "Core/Serialization/PreparedPrefab.h"
#include "Core/Serialization/PrefabLod.h"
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
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Components/Animation/SkinnedMesh.h"
#include "Core/Model/Animation/RigAsset.h"
#include "Core/Rendering/Lighting/BakedLightingData.h"
#include "Core/Rendering/RenderJobs.h"
#include <pugixml.hpp>
#include <array>
#include <atomic>
#include <chrono>
#include <unordered_map>
#include <fstream>
#include <future>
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

namespace Engine::Serialization
{
namespace
{
using RigSave = std::pair<std::string, Engine::Model::RigAsset>;

bool CaptureRigAssets(const Engine::Core::Object& object,
    std::vector<RigSave>& rigs)
{
    for (const auto* component : object.Components)
        if (const auto* skeleton = dynamic_cast<const
                Engine::Components::Skeleton*>(component);
            skeleton && !skeleton->rigPath.empty() &&
            std::filesystem::path(skeleton->rigPath).extension() != ".skeleton")
        {
            const auto* scene = object.GetScene();
            if (!scene) return false;
            auto rig = Engine::Model::RigAsset::Capture(*scene, *skeleton);
            // The prefab may be saved in any pose.
            if (const auto* model = skeleton->ResolveModel(); model && !rig.bindNodes.empty())
                rig.bindNodes = Engine::Model::AnimationClipAsset::CaptureBindSkeleton(*model);
            rigs.emplace_back(skeleton->rigPath, std::move(rig));
        }
    for (const auto* child : object.Children)
        if (child && !child->Prefab && !CaptureRigAssets(*child, rigs))
            return false;
    return true;
}

bool SaveRigAssets(std::vector<RigSave>& rigs, const std::string& prefabPath)
{
    for (auto& [path, rig] : rigs)
    {
        if (auto existing = Engine::Model::RigAsset::Load(path, rig.skinIndex))
        {
            rig.animationPaths = std::move(existing->animationPaths);
            rig.KeepBindPose(*existing);
            rig.controls = existing->controls;
            rig.humanoid = existing->humanoid;
            rig.poses = existing->poses;
            rig.symmetryPairs = existing->symmetryPairs;
        }
        std::filesystem::path referencedPrefab(prefabPath);
        const std::filesystem::path storedRig(path);
        if (storedRig.is_relative() && !storedRig.parent_path().empty())
        {
            const auto rigDirectory = std::filesystem::path(
                Engine::Components::Mesh::ResolveFilePath(
                    storedRig.parent_path().string()));
            const auto prefabDirectory = std::filesystem::path(
                Engine::Components::Mesh::ResolveFilePath(
                    referencedPrefab.parent_path().string()));
            std::error_code directoryError;
            if (std::filesystem::equivalent(rigDirectory,
                    prefabDirectory, directoryError) && !directoryError)
                referencedPrefab = storedRig.parent_path() /
                    referencedPrefab.filename();
        }
        rig.prefabPath = referencedPrefab.generic_string();
        if (!rig.Save(path)) return false;
    }
    return true;
}

void RemoveRigBackedInlineData(JsonValue& object)
{
    auto& components = object["components"];
    for (size_t i = 0; i < components.ArraySize(); ++i)
    {
        auto& component = components.ArrayAt(i);
        if (component["type"].AsString() == "Skeleton" &&
            !component["rigPath"].AsString().empty() &&
            std::filesystem::path(component["rigPath"].AsString()).extension() != ".skeleton")
        {
            component.Erase("joints");
            component.Erase("inverseBindMatrices");
        }
    }
    auto& children = object["children"];
    for (size_t i = 0; i < children.ArraySize(); ++i)
        if (children.ArrayAt(i)["components"].IsArray())
            RemoveRigBackedInlineData(children.ArrayAt(i));
}
}

namespace
{
// Bumped when the engine writes a prefab file, so a save is never answered from the
// prefab path/stamp memo below.
std::atomic<uint64_t> prefabStatGeneration { 1 };
}

bool SceneSerializer::SavePrefab(const Engine::Core::Object& object, const std::string& path,
    bool preserveRootTransform)
{
    auto save = PreparePrefabSave(object, path, preserveRootTransform);
    return std::async(std::launch::async, std::move(save)).get();
}

std::function<bool()> SceneSerializer::PreparePrefabSave(
    const Engine::Core::Object& object, const std::string& path,
    bool preserveRootTransform)
{
    std::vector<RigSave> rigs;
    if (!CaptureRigAssets(object, rigs)) return [] { return false; };
    JsonValue root = JsonValue::MakeObject();
    root.Set("version", JsonValue(1));
    root.Set("type", JsonValue(std::string("prefab")));
    JsonValue objectNode = Detail::SceneObjectBehavior::SerializeObject(object, false);
    RemoveRigBackedInlineData(objectNode);
    return [root = std::move(root), objectNode = std::move(objectNode),
            rigs = std::move(rigs), path, preserveRootTransform]() mutable {
    if (!SaveRigAssets(rigs, path)) return false;
    if (preserveRootTransform && std::filesystem::is_regular_file(path))
    {
        try
        {
            JsonValue existing;
            try
            {
                existing = JsonParseFile(path);
            }
            catch (...)
            {
                pugi::xml_document document;
                if (document.load_file(path.c_str()))
                    existing = Detail::SceneXmlBehavior::ReadNode(document.document_element());
            }
            if (existing["object"]["transform"].IsObject())
                objectNode.Set("transform", existing["object"]["transform"]);
        }
        catch (...)
        {
            // A malformed previous asset should not prevent a valid edit from
            // replacing it; fall back to the source instance transform.
        }
    }
    root.Set("object", std::move(objectNode));
    std::ofstream file(path);
    if (!file)
        return false;
    file << Detail::SceneXmlBehavior::WriteDocument(root, "Prefab");
    file.close();
    prefabStatGeneration.fetch_add(1, std::memory_order_acq_rel);
    return !file.fail();
    };
}

std::string SceneSerializer::SavePrefabToString(const Engine::Core::Object& object,
    bool includeRootTransform)
{
    JsonValue root = JsonValue::MakeObject();
    root.Set("version", JsonValue(1));
    root.Set("type", JsonValue(std::string("prefab")));
    // A prefab file owns the complete expanded object definition. If this
    // object is already an instance, do not write a self-referencing link.
    JsonValue objectNode = Detail::SceneObjectBehavior::SerializeObject(object, false);
    if (!includeRootTransform)
        objectNode.Set("transform", JsonValue::MakeObject());
    root.Set("object", std::move(objectNode));
    return std::async(std::launch::async, [root = std::move(root)] {
        return Detail::SceneXmlBehavior::WriteDocument(root, "Prefab");
    }).get();
}

namespace
{
// File system answers for prefab paths, reused for a second on the calling thread
// (doors and other spawned prefabs ask several times per instance; an edited file
// is picked up within a second, as PrefabLod::LevelCount does).
// ENGINE_PREFAB_STAT_MEMO=0 asks the file system every time.
bool PrefabStatMemoEnabled()
{
    static const bool enabled = [] {
        const char* value = std::getenv("ENGINE_PREFAB_STAT_MEMO");
        return !value || std::string(value) != "0";
    }();
    return enabled;
}

template<class Value>
struct PrefabStatMemoTable
{
    uint64_t generation = 0;
    std::unordered_map<std::string, std::pair<std::chrono::steady_clock::time_point, Value>> entries;
};

template<class Value, class Compute>
Value PrefabStatMemo(PrefabStatMemoTable<Value>& memo, const std::string& key, Compute&& compute)
{
    const uint64_t generation = prefabStatGeneration.load(std::memory_order_acquire);
    if (memo.generation != generation || memo.entries.size() > 4096)
    {
        memo.entries.clear();
        memo.generation = generation;
    }
    const auto now = std::chrono::steady_clock::now();
    auto& entry = memo.entries[key];
    if (entry.first == std::chrono::steady_clock::time_point{} ||
        now - entry.first >= std::chrono::seconds(1))
    {
        entry.second = compute();
        entry.first = now;
    }
    return entry.second;
}

std::filesystem::path ResolveBasePrefabPathUncached(const std::string& path);

std::filesystem::path ResolveBasePrefabPath(const std::string& path)
{
    if (!PrefabStatMemoEnabled()) return ResolveBasePrefabPathUncached(path);
    thread_local PrefabStatMemoTable<std::filesystem::path> memo;
    return PrefabStatMemo(memo, path, [&] { return ResolveBasePrefabPathUncached(path); });
}

struct PrefabFileStamp
{
    std::filesystem::file_time_type modified{};
    std::uintmax_t size = 0;
    bool valid = false;
};

PrefabFileStamp ReadPrefabFileStamp(const std::filesystem::path& file)
{
    PrefabFileStamp stamp;
    std::error_code modifiedError, sizeError;
    stamp.modified = std::filesystem::last_write_time(file, modifiedError);
    stamp.size = std::filesystem::file_size(file, sizeError);
    stamp.valid = !modifiedError && !sizeError;
    return stamp;
}

PrefabFileStamp PrefabFileStampOf(const std::filesystem::path& file)
{
    if (!PrefabStatMemoEnabled()) return ReadPrefabFileStamp(file);
    thread_local PrefabStatMemoTable<PrefabFileStamp> memo;
    return PrefabStatMemo(memo, file.generic_string(), [&] { return ReadPrefabFileStamp(file); });
}

std::string PrefabDocumentKeyUncached(const std::filesystem::path& path);

std::string PrefabDocumentKey(const std::filesystem::path& path)
{
    if (!PrefabStatMemoEnabled()) return PrefabDocumentKeyUncached(path);
    // Pure path arithmetic plus the working directory: no staleness concern.
    thread_local PrefabStatMemoTable<std::string> memo;
    return PrefabStatMemo(memo, path.generic_string(), [&] { return PrefabDocumentKeyUncached(path); });
}

std::filesystem::path ResolveBasePrefabPathUncached(const std::string& path)
{
    const std::filesystem::path requested(path);
    if (std::filesystem::exists(requested))
        return requested;

#ifdef ENGINE_ASSETS_PATH
    const std::filesystem::path relativeAsset =
        requested.lexically_relative(std::filesystem::path("Assets"));
    if (!relativeAsset.empty() && *relativeAsset.begin() != "..")
    {
        const std::filesystem::path engineAsset =
            std::filesystem::path(ENGINE_ASSETS_PATH) / relativeAsset;
        if (std::filesystem::exists(engineAsset))
            return engineAsset;
    }
#endif
    return requested;
}

// "Oak.prefab#lod2" names one level of Oak.prefab (see PrefabLod.h). The
// suffix survives resolution so each level caches as its own document.
std::filesystem::path ResolvePrefabPath(const std::string& path)
{
    const auto variant = PrefabLod::Split(path);
    const auto resolved = ResolveBasePrefabPath(variant.base);
    return variant.lod == 0 ? resolved :
        std::filesystem::path(PrefabLod::Path(resolved.generic_string(), variant.lod));
}

// The file on disk behind a (possibly level-qualified) prefab path.
std::filesystem::path PrefabSourceFile(const std::filesystem::path& path)
{
    return std::filesystem::path(PrefabLod::Split(path.generic_string()).base);
}

std::string PrefabDocumentKeyUncached(const std::filesystem::path& path)
{
    std::error_code error;
    auto absolute = std::filesystem::absolute(path, error);
    std::string key = (error ? path : absolute).lexically_normal().generic_string();
#ifdef _WIN32
    std::transform(key.begin(), key.end(), key.begin(),
        [](unsigned char value) { return static_cast<char>(std::tolower(value)); });
#endif
    return key;
}

JsonValue LoadPrefabDocument(const std::filesystem::path& path)
{
    if (const auto variant = PrefabLod::Split(path.generic_string()); variant.lod != 0)
    {
        JsonValue document = LoadPrefabDocument(std::filesystem::path(variant.base));
        PrefabLod::Apply(document, variant.lod);
        return document;
    }
    // Worker reads have their own profile; synchronous reads join the caller.
    PrefabLoadProfile profile(path.generic_string() + " [document conversion]");
    std::string source;
    {
        PrefabLoadProfile::Stage stage("document_file_read");
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        if (!file) throw std::runtime_error("Could not read prefab file: " + path.string());
        const auto length = file.tellg();
        if (length < 0) throw std::runtime_error("Could not size prefab file: " + path.string());
        source.resize(static_cast<size_t>(length), '\0');
        file.seekg(0);
        if (!file.read(source.data(), static_cast<std::streamsize>(source.size())))
            throw std::runtime_error("Could not read prefab file: " + path.string());
    }
    const auto first = source.find_first_not_of(" \t\r\n");
    if (first == std::string::npos || source[first] != '<')
    {
        try { PrefabLoadProfile::Stage stage("document_json_parse"); return JsonParse(source); }
        catch (...) {} // Preserve XML BOM/encoding support through pugixml.
    }
    {
        pugi::xml_document document;
        // source already owns a mutable file buffer and outlives document.
        // ReadNode creates owned JSON values before either buffer is released.
        // Let pugixml parse it directly instead of copying the whole file again.
        {
            PrefabLoadProfile::Stage stage("document_xml_parse");
            if (!document.load_buffer_inplace(source.data(), source.size()))
                throw std::runtime_error("Could not parse prefab file: " + path.string());
        }
        const pugi::xml_node root = document.document_element();
        if (!root)
            throw std::runtime_error("Prefab XML has no root element: " + path.string());
        PrefabLoadProfile::Stage stage("document_xml_to_json");
        return Detail::SceneXmlBehavior::ReadNode(root);
    }
}

struct CachedPrefabDocument
{
    std::string key;
    std::filesystem::file_time_type modified{};
    std::uintmax_t size = 0;
    JsonValue document;
    std::shared_ptr<const std::string> sourceSnapshot;
    Engine::Graphics::IGraphicsProvider* sourceProvider = nullptr;
    glm::vec3 sourcePosition { 0.f };
    glm::vec3 sourceRotation { 0.f };
    glm::vec3 sourceScale { 1.f };
};

thread_local std::array<std::shared_ptr<CachedPrefabDocument>, 8> prefabCache;
thread_local std::size_t nextPrefabCache = 0;
// Keep one large document resident while small tree variants churn through
// the ordinary ring. Meadow-sized placement prefabs are expensive to parse
// and are commonly instantiated again during play-stop restoration.
thread_local std::shared_ptr<CachedPrefabDocument> largePrefabCache;
constexpr std::uintmax_t LargePrefabCacheThresholdBytes = 1024 * 1024;

std::shared_ptr<CachedPrefabDocument> FindCachedPrefabDocument(
    const std::filesystem::path& path, const std::string& key)
{
    const auto stamp = PrefabFileStampOf(PrefabSourceFile(path));
    if (!stamp.valid) return {};
    const auto modified = stamp.modified;
    const auto size = stamp.size;
    if (largePrefabCache && largePrefabCache->key == key &&
        largePrefabCache->modified == modified && largePrefabCache->size == size)
        return largePrefabCache;
    for (const auto& entry : prefabCache)
        if (entry && entry->key == key &&
            entry->modified == modified && entry->size == size)
            return entry;
    return {};
}

std::shared_ptr<CachedPrefabDocument> LoadPrefabDocumentCached(
    const std::filesystem::path& path, const std::string& key,
    const JsonValue* parsed = nullptr)
{
    // Large scenes can place the same prefab hundreds of times. Keep a small
    // owner-thread cache of parsed documents, keyed by the file's current
    // version. Each instantiation still gets independent component objects.
    const auto stamp = PrefabFileStampOf(PrefabSourceFile(path));
    const auto modified = stamp.modified;
    const auto size = stamp.size;
    auto create = [&] {
        auto entry = std::make_shared<CachedPrefabDocument>();
        entry->key = key;
        entry->modified = modified;
        entry->size = size;
        entry->document = parsed ? PreparedPrefab::CopyOrConsumeDocument(*parsed) : LoadPrefabDocument(path);
        return entry;
    };
    if (!stamp.valid)
        return create();
    if (largePrefabCache && largePrefabCache->key == key &&
        largePrefabCache->modified == modified && largePrefabCache->size == size)
        return largePrefabCache;
    for (const auto& entry : prefabCache)
        if (entry && entry->key == key &&
            entry->modified == modified && entry->size == size)
            return entry;
    auto document = create();
    if (size >= LargePrefabCacheThresholdBytes)
        largePrefabCache = document;
    else
    {
        prefabCache[nextPrefabCache] = document;
        nextPrefabCache = (nextPrefabCache + 1) % prefabCache.size();
    }
    return document;
}
}

void SceneSerializer::ClearLargePrefabDocumentCache()
{
    largePrefabCache.reset();
}

Engine::Core::Object* SceneSerializer::InstantiatePrefab(
    Engine::Scene::Scene& scene,
    const std::string& path,
    Engine::Graphics::IGraphicsProvider* graphicsProvider)
{
    PrefabLoadProfile profile(path);
    try
    {
        if (const auto* prepared = PreparedPrefab::FindDocument(path))
            return InstantiatePrefabFromValue(scene, path, *prepared, graphicsProvider);
        const auto resolved = ResolvePrefabPath(path);
        const std::string key = PrefabDocumentKey(resolved);
        if (const auto cached = FindCachedPrefabDocument(resolved, key))
            return InstantiatePrefabFromValue(scene, path, cached->document,
                graphicsProvider);
        PreparedPrefab transient;
        transient.path = path;
        transient.document = [&] {
            PrefabLoadProfile::Stage stage("read_parse");
            return Engine::Rendering::RenderJobs::Get().Submit([resolved] {
                return LoadPrefabDocument(resolved);
            }).get();
        }();
        // Transfer the worker result into the owner's cache through the same
        // single-consumer publication path used by asynchronous placement.
        // No mutable cache entry or live component crosses the worker boundary.
        PreparedPrefab::Publication publication(transient);
        return InstantiatePrefabFromValue(scene, path, transient.document, graphicsProvider);
    }
    catch (const std::exception&) { return nullptr; }
}

JsonValue SceneSerializer::ReadPrefabFile(const std::string& path)
{
    const auto resolved = ResolvePrefabPath(path);
    const std::string key = PrefabDocumentKey(resolved);
    return LoadPrefabDocumentCached(resolved, key)->document;
}

Engine::Core::Object* SceneSerializer::InstantiatePrefabFromValue(
    Engine::Scene::Scene& scene,
    const std::string& path, const JsonValue& parsed,
    Engine::Graphics::IGraphicsProvider* graphicsProvider,
    bool captureSourceSnapshot)
{
    PrefabLoadProfile profile(path);
    EnsureBuiltinsRegistered();
    Engine::Core::Object* rootObject = nullptr;
    static thread_local std::vector<std::string> prefabStack;
    const std::filesystem::path resolvedPath = ResolvePrefabPath(path);
    const std::string prefabKey = PrefabDocumentKey(resolvedPath);
    if (std::find(prefabStack.begin(), prefabStack.end(), prefabKey) != prefabStack.end())
    {
        Engine::Core::DebugOutput(("[SceneSerializer] Cyclic prefab reference: " +
            path + "\n").c_str());
        return nullptr;
    }
    prefabStack.push_back(prefabKey);
    struct StackGuard
    {
        std::vector<std::string>& stack;
        ~StackGuard() { stack.pop_back(); }
    } stackGuard{ prefabStack };

    try
    {
        const auto document = LoadPrefabDocumentCached(resolvedPath, prefabKey,
            parsed.IsObject() ? &parsed : nullptr);
        const JsonValue& root = document->document;
        if (!root.IsObject() || root["version"].AsInt() != 1 ||
            root["type"].AsString() != "prefab" || !root["object"].IsObject())
            return nullptr;

        std::vector<std::pair<Engine::Core::Object*, unsigned>> legacyNodeBindings;
        Detail::SceneObjectBehavior::DeserializeOptions options;
        options.assignDefaultNameIfMissing = true;
        options.allowLegacyModelBindings = true;
        options.legacyModelBindings = &legacyNodeBindings;
        {
            PrefabLoadProfile::Stage stage("deserialize_tree");
            rootObject = Detail::SceneObjectBehavior::DeserializeObjectTree(
                scene,
                root["object"],
                graphicsProvider,
                GetRegistry(),
                options);
        }
        if (!rootObject)
            return nullptr;
        if (!legacyNodeBindings.empty())
        {
            Engine::Components::Model* model = rootObject->GetComponent<Engine::Components::Model>();
            if (!model) model = rootObject->AddComponent<Engine::Components::Model>();
            for (const auto& [object, index] : legacyNodeBindings)
                model->BindNode(index, object);
        }
        // Read-only rendering prototypes are not prefab instances and never
        // participate in override editing or scene serialization.
        if (!captureSourceSnapshot) return rootObject;
        if (!document->sourceSnapshot ||
            document->sourceProvider != graphicsProvider)
        {
            PrefabLoadProfile::Stage stage("source_snapshot");
            JsonValue source;
            {
                PrefabLoadProfile::Stage capture("source_snapshot_capture");
                source = Detail::SceneObjectBehavior::SerializeObject(*rootObject, false);
            }
            {
                PrefabLoadProfile::Stage encode("source_snapshot_encode");
                Detail::SceneObjectBehavior::SetPrefabSourceSnapshot(*rootObject, source);
            }
            if (document->size < LargePrefabCacheThresholdBytes)
            {
                document->sourceSnapshot =
                    std::make_shared<const std::string>(
                        rootObject->PrefabSourceSnapshot);
                document->sourceProvider = graphicsProvider;
                document->sourcePosition = rootObject->PrefabSourcePosition;
                document->sourceRotation = rootObject->PrefabSourceRotation;
                document->sourceScale = rootObject->PrefabSourceScale;
            }
            else
            {
                // Share the root's immutable override baseline with the large
                // document cache. This avoids recapturing a placement-heavy
                // prefab during Play->Stop without retaining a second copy.
                document->sourceSnapshot = rootObject->SharePrefabSourceSnapshot();
                document->sourceProvider = graphicsProvider;
                document->sourcePosition = rootObject->PrefabSourcePosition;
                document->sourceRotation = rootObject->PrefabSourceRotation;
                document->sourceScale = rootObject->PrefabSourceScale;
            }
        }
        else
        {
            if (document->size < LargePrefabCacheThresholdBytes)
                rootObject->PrefabSourceSnapshot = *document->sourceSnapshot;
            else
                rootObject->SetSharedPrefabSourceSnapshot(document->sourceSnapshot);
            rootObject->PrefabSourcePosition = document->sourcePosition;
            rootObject->PrefabSourceRotation = document->sourceRotation;
            rootObject->PrefabSourceScale = document->sourceScale;
            rootObject->PrefabSourceTransformValid = true;
        }
        // The baseline was captured from this exact instance. Its first
        // inspector/undo query does not need to parse and diff it again.
        rootObject->PrefabOverridePatchSnapshot.clear();
        rootObject->PrefabHasNonTransformOverrides = false;
        rootObject->PrefabHasOverrides = false;
        rootObject->PrefabOverrideCacheValid = true;
        rootObject->SetPrefab(path);
        return rootObject;
    }
    catch (const std::exception& error)
    {
        if (rootObject)
            scene.RemoveObject(rootObject);
        Engine::Core::DebugOutput((std::string("[SceneSerializer] Failed to instantiate prefab '") +
            path + "': " + error.what() + "\n").c_str());
        return nullptr;
    }
}

bool SceneSerializer::RefreshPrefabInstances(
    Engine::Scene::Scene& scene,
    const std::string& path,
    Engine::Graphics::IGraphicsProvider* graphicsProvider,
    Engine::Core::Object* preservedInstance)
{
    EnsureBuiltinsRegistered();
    try
    {
        const std::filesystem::path resolvedPath = ResolvePrefabPath(path);
        const JsonValue root = Engine::Rendering::RenderJobs::Get().Submit(
            [resolvedPath] { return LoadPrefabDocument(resolvedPath); }).get();
        if (!root.IsObject() || root["version"].AsInt() != 1 ||
            root["type"].AsString() != "prefab" || !root["object"].IsObject())
            return false;

        auto identity = [](const std::string& value)
        {
            std::error_code error;
            std::filesystem::path result =
                std::filesystem::absolute(value, error);
            if (error)
                result = std::filesystem::path(value);
            std::string key = result.lexically_normal().generic_string();
#ifdef _WIN32
            std::transform(key.begin(), key.end(), key.begin(),
                [](unsigned char character)
                {
                    return static_cast<char>(std::tolower(character));
                });
#endif
            return key;
        };

        const std::string targetKey = identity(resolvedPath.string());
        std::vector<Engine::Core::Object*> instances;
        for (const auto& candidate : scene.GetObjects())
            if (candidate.get() != preservedInstance && candidate->Prefab &&
                identity(ResolvePrefabPath(
                    candidate->Prefab->GetPath()).string()) == targetKey)
                instances.push_back(candidate.get());

        for (Engine::Core::Object* instance : instances)
        {
            instance->AssertSceneOwner();
            const JsonValue localOverrides = Detail::SceneObjectBehavior::BuildPrefabPatches(*instance, false);
            const Engine::Components::Transform placement = instance->transform;
            const auto prefab = instance->Prefab;
            const std::vector<Engine::Core::Object*> oldChildren = instance->Children;
            for (Engine::Core::Object* child : oldChildren)
                scene.RemoveObject(child);
            instance->Children.clear();
            scene.WaitForGpuResourceDestruction();
            for (Engine::Core::Component* component : instance->Components)
                delete component;
            instance->Components.clear();

            std::vector<std::pair<Engine::Core::Object*, unsigned>> bindings;
            Detail::SceneObjectBehavior::DeserializeOptions options;
            options.assignDefaultNameIfMissing = true;
            options.allowLegacyModelBindings = true;
            options.legacyModelBindings = &bindings;
            if (!Detail::SceneObjectBehavior::DeserializeObjectTreeInto(
                *instance,
                scene,
                root["object"],
                graphicsProvider,
                GetRegistry(),
                options))
                return false;
            if (!bindings.empty())
            {
                Engine::Components::Model* model = instance->GetComponent<Engine::Components::Model>();
                if (!model) model = instance->AddComponent<Engine::Components::Model>();
                for (const auto& [object, index] : bindings)
                    model->BindNode(index, object);
            }
            // Keep the baseline in the current schema. Legacy ModelNode and
            // MorphTargets entries have already been migrated while populating.
            Detail::SceneObjectBehavior::SetPrefabSourceSnapshot(*instance, Detail::SceneObjectBehavior::SerializeObject(*instance, false));
            Detail::SceneObjectBehavior::ApplyPrefabPatches(*instance, localOverrides, graphicsProvider);
            instance->transform = placement;
            instance->Prefab = prefab;
            instance->PrefabOverrideCacheValid = false;
        }
        return true;
    }
    catch (const std::exception& error)
    {
        Engine::Core::DebugOutput((
            std::string("[SceneSerializer] Failed to refresh prefab '") +
            path + "': " + error.what() + "\n").c_str());
        return false;
    }
}

bool SceneSerializer::HasPrefabOverrides(const Engine::Core::Object& instance,
    bool includeRootTransform)
{
    const Engine::Core::Object* root = instance.GetPrefabInstanceRoot();
    if (!root || !root->Prefab) return false;
    Detail::SceneObjectBehavior::EnsurePrefabPatchCache(*root);
    if (!includeRootTransform)
        return root->PrefabHasNonTransformOverrides;
    root->PrefabHasOverrides = root->PrefabHasNonTransformOverrides ||
        Detail::SceneObjectBehavior::PrefabRootTransformDiffers(*root);
    return root->PrefabHasOverrides;
}

bool SceneSerializer::RevertPrefabOverrides(Engine::Core::Object& instance,
    Engine::Graphics::IGraphicsProvider* graphicsProvider)
{
    Engine::Core::Object* root = instance.GetPrefabInstanceRoot();
    if (!root || !root->Prefab || root->GetPrefabSourceSnapshot().empty()) return false;
    try
    {
        const bool result = Detail::SceneObjectBehavior::ApplyObjectState(*root,
            JsonParse(root->GetPrefabSourceSnapshot()), graphicsProvider);
        root->PrefabOverrideCacheValid = false;
        return result;
    }
    catch (...) { return false; }
}

bool SceneSerializer::ApplyPrefabOverridesToAsset(Engine::Core::Object& instance,
    bool includeRootTransform, Engine::Graphics::IGraphicsProvider* graphicsProvider)
{
    Engine::Core::Object* root = instance.GetPrefabInstanceRoot();
    if (!root || !root->Prefab) return false;
    const std::string path = root->Prefab->GetPath();
    if (!SavePrefab(*root, path, !includeRootTransform)) return false;
    try
    {
        Detail::SceneObjectBehavior::SetPrefabSourceSnapshot(*root,
            LoadPrefabDocument(ResolvePrefabPath(path))["object"]);
    }
    catch (...) { return false; }
    root->PrefabOverrideCacheValid = false;
    Engine::Scene::Scene* scene = root->GetScene();
    return !scene || RefreshPrefabInstances(*scene, path, graphicsProvider, root);
}
}
