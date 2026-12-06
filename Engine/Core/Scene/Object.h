#pragma once
#include "pch.h"
#include <list>
#include <algorithm>
#include "Core/Components/Component.h"
#include "Core/Threading/ComponentUpdateScheduler.h"         
#include "Core/Components/Transform.h"
#include "Core/Prefab/PrefabAsset.h"
#include "Core/Scene/SceneReadAudit.h"

namespace Engine::Scene { class Scene; }

namespace Engine::Core
{
class Object
{
public:
    class PrefabSnapshotString
    {
        std::string owned;
        std::shared_ptr<const std::string> shared;
    public:
        const std::string& Get() const
        {
            if (!owned.empty()) return owned;
            static const std::string empty;
            return shared ? *shared : empty;
        }
        bool empty() const { return Get().empty(); }
        std::size_t size() const { return Get().size(); }
        const char* c_str() const { return Get().c_str(); }
        operator const std::string&() const { return Get(); }
        PrefabSnapshotString& operator=(std::string value)
        {
            owned = std::move(value);
            shared.reset();
            return *this;
        }
        void clear()
        {
            owned.clear();
            shared.reset();
        }
        std::shared_ptr<const std::string> Share()
        {
            if (!shared && !owned.empty())
                shared = std::make_shared<const std::string>(std::move(owned));
            return shared;
        }
        void SetShared(std::shared_ptr<const std::string> snapshot)
        {
            owned.clear();
            shared = std::move(snapshot);
        }
    };

    using Transform = Engine::Components::Transform;
    using PrefabAsset = Engine::Prefab::PrefabAsset;

    Object();
    Object(Transform initialTransform);
    ~Object();

    std::string name;
    bool enabled = true;
    // Project layer (index into ProjectSettings::layers, 0 = Default). Used
    // for reference and by the detail budget to scale this object's LODs.
    int layer = 0;
    // Authored promise that nothing moves this object (or, through it, its
    // children) while the game runs. Static prefab instances are drawn as
    // instanced placements instead of scene objects once play starts; see
    // Core/Scene/StaticObjects.h for what qualifies and what is reported.
    bool isStatic = false;
    // Editor-only, never serialized: hides an object (and its children) from
    // rendering, picking and update without touching the authored state.
    bool editorHidden = false;
    // Editor viewport overlays live in the editor (Engine::Editor::EditorViewState).
    // Runtime-derived objects participate normally in update/render/physics
    // but are omitted from authored scene and prefab serialization.
    bool runtimeOnly = false;
    Transform transform;

    Object*             Parent = nullptr;
    std::vector<Object*> Children;
    std::list<Component*> Components;
    Engine::Scene::Scene* OwnerScene = nullptr;
    // Scene::GetObjectId's answer, kept on the object (set when the scene adds
    // it, 0 once removed) so a frame recording beside the next update reads
    // it without the scene's id map, which that update's AddObject changes
    // (pipelined frame, todo.md B1).
    uint64_t SceneObjectId = 0;
    std::shared_ptr<const PrefabAsset> Prefab; // null for scene-only objects
    // Full prefab object state at the time this linked instance was loaded.
    // Scene serialization stores only differences from this baseline.
    PrefabSnapshotString PrefabSourceSnapshot;
    const std::string& GetPrefabSourceSnapshot() const
    {
        return PrefabSourceSnapshot.Get();
    }
    std::shared_ptr<const std::string> SharePrefabSourceSnapshot()
    {
        return PrefabSourceSnapshot.Share();
    }
    void SetSharedPrefabSourceSnapshot(
        std::shared_ptr<const std::string> snapshot)
    {
        PrefabSourceSnapshot.SetShared(std::move(snapshot));
    }
    void ClearPrefabSourceSnapshot()
    {
        PrefabSourceSnapshot.clear();
    }
    mutable bool PrefabOverrideCacheValid = false;
    mutable bool PrefabHasOverrides = false;
    mutable bool PrefabHasNonTransformOverrides = false;
    // Internal lossless binary cache; scene/prefab files keep their public format.
    mutable std::string PrefabOverridePatchSnapshot;
    // Kept separately so moving a prefab root can be checked without parsing
    // and diffing the complete serialized prefab hierarchy every frame.
    glm::vec3 PrefabSourcePosition { 0.f };
    glm::vec3 PrefabSourceRotation { 0.f };
    glm::vec3 PrefabSourceScale { 1.f };
    bool PrefabSourceTransformValid = false;

    bool IsPrefabInstance() const { return static_cast<bool>(Prefab); }
    void SetPrefab(const std::string& path) { Prefab = PrefabAsset::Acquire(path); }
    Object* GetPrefabInstanceRoot()
    {
        for (Object* current = this; current; current = current->Parent)
            if (current->Prefab)
                return current;
        return nullptr;
    }
    const Object* GetPrefabInstanceRoot() const
    {
        for (const Object* current = this; current; current = current->Parent)
            if (current->Prefab)
                return current;
        return nullptr;
    }
    bool IsPartOfPrefabInstance() const
    {
        return GetPrefabInstanceRoot() != nullptr;
    }
    void InvalidatePrefabOverrideCache()
    {
        if (Object* root = GetPrefabInstanceRoot())
            root->PrefabOverrideCacheValid = false;
    }

    bool IsEnabledInHierarchy() const
    {
        for (const Object* current = this; current; current = current->Parent)
            if (!current->enabled || current->editorHidden)
                return false;
        return true;
    }

    // True when this object or any ancestor is marked static.
    bool IsStaticInHierarchy() const
    {
        for (const Object* current = this; current; current = current->Parent)
            if (current->isStatic)
                return true;
        return false;
    }

    // Lifecycle methods
    virtual void Enabled();
    virtual void Disabled();
    virtual void Start();
    virtual void Update();
    virtual void Destroy();
    void DisableLifecycleInHierarchy();

    // ---- Lifecycle dispatch to this object's own components ----------------
    // Scene and Game reach components only through these (Scene -> Object ->
    // Component). They act on this object only; callers walk the subtree.
    // Joins background work started by this object's components.
    void FenceBackgroundWork();
    // Delivers OnDestroy to each component (idempotent per component).
    void DispatchComponentDestroy();
    // For the update driver: appends this object's worker-thread component
    // updates to `nodes` and returns true, or returns false (appending nothing)
    // when any updating component needs the owner thread, in which case the
    // whole object must run Update() serially.
    bool CollectWorkerUpdates(
        std::vector<Engine::Threading::ComponentUpdateScheduler::Node>& nodes) const;

    // Get the scene this object belongs to
    Engine::Scene::Scene* GetScene() const { return OwnerScene; }
    void AssertSceneOwner() const;
    void NotifyStructureChanged();

    // Hierarchy lookup helpers
    Object* FindObjectInChildrenByName(const std::string& objectName,
        bool includeSelf = false);
    const Object* FindObjectInChildrenByName(const std::string& objectName,
        bool includeSelf = false) const;
    Object* FindObjectInSceneByName(const std::string& objectName);
    const Object* FindObjectInSceneByName(const std::string& objectName) const;

    // Component management — implementations must live in the header so the
    // compiler sees them at every instantiation site.
    template<typename T, typename... Args>
    T* AddComponent(Args&&... args)
    {
        AssertSceneOwner();
        T* component = new T(std::forward<Args>(args)...);
        component->Owner = this;
        Components.push_back(component);
        NotifyStructureChanged();
        return component;
    }

    Component* AddComponent(Component* component)
    {
        AssertSceneOwner();
        if (!component) return nullptr;
        component->Owner = this;
        Components.push_back(component);
        NotifyStructureChanged();
        return component;
    }

    template<typename T>
    T* GetComponent()
    {
        Engine::Scene::SceneReadAudit::Note("GetComponent", typeid(T).name());
        for (Component* comp : Components)
        {
            if (T* casted = dynamic_cast<T*>(comp))
                return casted;
        }
        return nullptr;
    }

    template<typename T>
    const T* GetComponent() const
    {
        Engine::Scene::SceneReadAudit::Note("GetComponent", typeid(T).name());
        for (const Component* comp : Components)
        {
            if (const T* casted = dynamic_cast<const T*>(comp))
                return casted;
        }
        return nullptr;
    }

    template<typename T>
    T* GetComponentInParent(bool includeSelf = true)
    {
        for (Object* current = includeSelf ? this : Parent;
            current; current = current->Parent)
        {
            if (T* component = current->GetComponent<T>())
                return component;
        }
        return nullptr;
    }

    template<typename T>
    const T* GetComponentInParent(bool includeSelf = true) const
    {
        for (const Object* current = includeSelf ? this : Parent;
            current; current = current->Parent)
        {
            if (const T* component = current->GetComponent<T>())
                return component;
        }
        return nullptr;
    }

    template<typename T>
    T* GetComponentInChildren(bool includeSelf = true)
    {
        if (includeSelf)
            if (T* component = GetComponent<T>())
                return component;
        for (Object* child : Children)
        {
            if (!child)
                continue;
            if (T* component = child->GetComponentInChildren<T>(true))
                return component;
        }
        return nullptr;
    }

    template<typename T>
    const T* GetComponentInChildren(bool includeSelf = true) const
    {
        if (includeSelf)
            if (const T* component = GetComponent<T>())
                return component;
        for (const Object* child : Children)
        {
            if (!child)
                continue;
            if (const T* component = child->GetComponentInChildren<T>(true))
                return component;
        }
        return nullptr;
    }

    template<typename T>
    std::vector<T*> GetComponentsInChildren(bool includeSelf = true)
    {
        std::vector<T*> result;
        if (includeSelf)
            if (T* component = GetComponent<T>())
                result.push_back(component);
        for (Object* child : Children)
        {
            if (!child)
                continue;
            std::vector<T*> childComponents = child->GetComponentsInChildren<T>(true);
            result.insert(result.end(), childComponents.begin(), childComponents.end());
        }
        return result;
    }

    template<typename T>
    std::vector<const T*> GetComponentsInChildren(bool includeSelf = true) const
    {
        std::vector<const T*> result;
        if (includeSelf)
            if (const T* component = GetComponent<T>())
                result.push_back(component);
        for (const Object* child : Children)
        {
            if (!child)
                continue;
            std::vector<const T*> childComponents = child->GetComponentsInChildren<T>(true);
            result.insert(result.end(), childComponents.begin(), childComponents.end());
        }
        return result;
    }

};
}
