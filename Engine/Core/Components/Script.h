#pragma once
#include "Core/Components/Component.h"
#include "Core/Scene/Object.h"
#include "Core/Physics2D/Contact2D.h"
#include "Core/Threading/ScriptModuleJobs.h"
#include <future>
#include <type_traits>
#include <utility>

// ---------------------------------------------------------------------------
// Script — base class for all user scripts.
//
// Inherits from Component so it can be attached to any Object via
// AddComponent<T>(). Script identifies game-authored, hot-reloadable custom
// behavior; lifecycle dispatch itself is provided by Component.
//
// Usage:
//   class MyScript : public Script {
//   public:
//       PROPERTY(Inspector, EditAnywhere, Category = "Stats")
//       float health = 100.f;
//       
//       PROPERTY(Inspector, EditAnywhere, Category = "Movement")
//       float speed = 5.f;
//       
//       void Start()  override { /* init */ }
//       void Update() override { /* per frame */ }
//       std::string GetTypeName() const override { return "MyScript"; }
//       
//       // IMPORTANT: Include all PROPERTY(Inspector) fields in Serialize/Deserialize
//       JsonValue Serialize() const override {
//           JsonValue data = JsonValue::MakeObject();
//           data.Set("type", JsonValue(std::string("MyScript")));
//           data.Set("health", JsonValue(health));  // <- Makes it appear in inspector
//           data.Set("speed", JsonValue(speed));    // <- Makes it appear in inspector
//           return data;
//       }
//       void Deserialize(const JsonValue& v) override {
//           if (v.Has("health")) health = v["health"].AsFloat();
//           if (v.Has("speed")) speed = v["speed"].AsFloat();
//       }
//   };
//   obj->AddComponent<MyScript>();
// ---------------------------------------------------------------------------
namespace Engine::Core
{
class Script : public Component
{
public:
    Script() { SetTypeName("Script"); }
    virtual ~Script() = default;

    void Start() override {}
    void Update() override {}
    // Existing and reloadable scripts stay on the simulation owner unless a
    // derived script explicitly declares worker safety and access.
    CallbackPolicy GetCallbackPolicy() const override { return {}; }
    void Enabled() override {}
    void Disabled() override {}
    void OnDestroy() override {}

    // 2D physics (Physics2D::World), after the frame's steps: a collider of this object, or of the
    // RigidBody2D on it, began or stopped touching another (Collision) or overlapping a trigger (Trigger).
    virtual void OnCollisionEnter2D(const Engine::Physics2D::Contact2D&) {}
    virtual void OnCollisionExit2D(const Engine::Physics2D::Contact2D&) {}
    virtual void OnTriggerEnter2D(const Engine::Physics2D::Contact2D&) {}
    virtual void OnTriggerExit2D(const Engine::Physics2D::Contact2D&) {}
    // From a SpriteAnimationManager on this object: a frame with an event name was shown (the sheet's frame "event"),
    // and a clip that plays once reached its end.
    virtual void OnSpriteEvent(const std::string& /*event*/, const std::string& /*clip*/, int /*frame*/) {}
    virtual void OnSpriteAnimationFinished(const std::string& /*clip*/) {}

    // Work that may execute script-module code must use the host's queue so
    // hot reload can cancel pending callbacks and join running callbacks.
    template<class Function>
    static auto SubmitJob(Function&& function)
    {
        using Result = std::invoke_result_t<Function>;
        auto task = std::make_shared<std::packaged_task<Result()>>(
            std::forward<Function>(function));
        auto result = task->get_future();
        auto callback = [task] { (*task)(); };
        if (auto* host = Engine::Threading::ScriptModuleJobsSlot())
        {
            if (!host->Submit(std::move(callback)))
                throw std::runtime_error("Script module jobs are closing");
        }
        else
        {
#if defined(ENGINE_RELOADABLE_SCRIPT_MODULE)
            throw std::runtime_error("Reloadable script module has no host job scheduler");
#else
            Engine::Threading::JobScheduler::Get().Schedule(
                std::move(callback), {}, false);
#endif
        }
        return result;
    }

    // Derived scripts set their serialized type name in their constructor.
    // Returning Component's stored name preserves that identity in scene and
    // play-mode snapshot serialization.
    std::string GetTypeName() const override
    {
        return Component::GetTypeName();
    }

    // Hierarchy helpers for gameplay scripts.
    Object* FindObjectInChildrenByName(const std::string& objectName,
        bool includeSelf = false) const
    {
        return Owner
            ? Owner->FindObjectInChildrenByName(objectName, includeSelf)
            : nullptr;
    }

    Object* FindObjectInSceneByName(const std::string& objectName) const
    {
        return Owner ? Owner->FindObjectInSceneByName(objectName) : nullptr;
    }

    template<typename T>
    T* GetComponentInParent(bool includeSelf = true) const
    {
        return Owner ? Owner->GetComponentInParent<T>(includeSelf) : nullptr;
    }

    template<typename T>
    T* GetComponentInChildren(bool includeSelf = true) const
    {
        return Owner ? Owner->GetComponentInChildren<T>(includeSelf) : nullptr;
    }

    template<typename T>
    std::vector<T*> GetComponentsInChildren(bool includeSelf = true) const
    {
        return Owner ? Owner->GetComponentsInChildren<T>(includeSelf)
            : std::vector<T*>{};
    }

    template<typename T>
    T* GetComponentOnObjectNamedInScene(const std::string& objectName) const
    {
        if (!Owner)
            return nullptr;
        Object* object = Owner->FindObjectInSceneByName(objectName);
        return object ? object->GetComponent<T>() : nullptr;
    }
    
    // Override in derived classes to draw custom properties in the inspector
    // bool DrawProperties(Engine::Core::IInspectorUi& ui) override { /* custom UI */ return false; }
};
}
