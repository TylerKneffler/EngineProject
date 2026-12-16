#pragma once
#include "Core/Serialization/Json.h"
#include "Core/Components/PropertyMacros.h"
#include "Core/Components/ComponentReference.h"
#include <glm/glm.hpp>
#include <functional>
#include <cstdint>
#include <utility>
#include <vector>
#include <string>
#include <optional>
#include <typeindex>

#define COMPONENT_TYPE_NAME(ClassName) #ClassName

namespace Engine::Graphics { class IGraphicsProvider; }
namespace Engine::Core { class IInspectorUi; }

namespace Engine::Core
{
class Object;

class Component
{
public:
    enum class UpdateThreadAffinity { SimulationOwner, Worker };
    enum class UpdateParallelSafety { Serial, DeclaredAccess };
    struct CallbackPolicy
    {
        // Start, Enabled, Disabled and OnDestroy always run on the scene owner.
        UpdateThreadAffinity updateThread = UpdateThreadAffinity::SimulationOwner;
        UpdateParallelSafety updateSafety = UpdateParallelSafety::Serial;
    };
    struct UpdateAccess
    {
        // Names identify shared data, including scene services and object fields.
        // A read may overlap another read; writes exclude readers and writers.
        std::vector<std::string> reads;
        std::vector<std::string> writes;
        // Every matching component in the current parallel segment completes
        // before this component. Use the concrete component type.
        std::vector<std::type_index> after;
    };
    using JsonValue = Engine::Serialization::JsonValue;
    using ComponentReference = Engine::Core::ComponentReference;
    using Object = Engine::Core::Object;
    using IGraphicsProvider = Engine::Graphics::IGraphicsProvider;

    Component() = default;
    virtual ~Component();

    Object* Owner = nullptr;     // The Object this component is attached to
    bool singlecomponent = false; // If true, only one component of this type can be added
    bool editorAddable = true;   // Internal/import components stay out of Add Component.

    // ---- Serialization interface -------------------------------------------
    // The base component handles the shared JSON envelope:
    //   { "type": "ComponentType", ...fields... }
    // Derived components register fields in their constructor and usually do
    // not override Serialize()/Deserialize().
    virtual std::string GetTypeName() const { return m_typeName; }
    virtual Engine::Serialization::JsonValue Serialize() const;
    Engine::Serialization::JsonValue SerializeFields() const;
    virtual void Deserialize(const Engine::Serialization::JsonValue& v);
    // Lets components rebuild runtime resources without serializer type checks.
    virtual void        OnAfterDeserialize(Engine::Graphics::IGraphicsProvider*) {}
    // Called from the render preparation boundary after CPU deserialization.
    // Resource creation belongs here, while OnAfterDeserialize is CPU only.
    virtual void PrepareGraphicsResources(Engine::Graphics::IGraphicsProvider*) {}
    // Returns true when a scene will run the graphics stage at its next render.
    bool DeferGraphicsPreparation(Engine::Graphics::IGraphicsProvider*);
    // Engine components and game scripts share lifecycle dispatch. Script is
    // a semantic marker for user-authored/hot-reloadable behavior, not the
    // mechanism that makes a component update.
    virtual void Start() {}
    virtual void Update() {}
    virtual CallbackPolicy GetCallbackPolicy() const { return {}; }
    // Worker policy also requires this declaration. Update may touch only its
    // own state and named resources; live scene, window, and graphics work
    // stays on its owner. The default remains the serial owner path.
    virtual std::optional<UpdateAccess> GetUpdateAccess() const { return std::nullopt; }
    // Runs on the simulation owner after a successful Update. Worker updates
    // finish as a group before this hook publishes shared or resource state.
    virtual void PublishUpdateOnOwner() {}
    // Components with only authored/render data opt out of frame callbacks.
    virtual bool RequiresUpdate() const { return true; }
    // Project detail-budget layer this component wants its owner placed in
    // (e.g. "Grass" for ground cover), or null for no preference. Generated
    // owners such as terrain object layers honour it.
    virtual const char* PreferredDetailLayer() const { return nullptr; }
    // Whether the world this component streams is ready for play (cells,
    // meshes, far objects loaded). Scripts wait for every component to say
    // so (SceneSettings::waitForWorldBeforePlay). Most have nothing to wait for.
    virtual bool IsReadyForPlay() const { return true; }
    // A word on what IsReadyForPlay waits for, for logs (empty: nothing).
    virtual const char* NotReadyReason() const { return ""; }
    // Whether this component's Update waits for the world on Play (the player
    // and cameras: FirstPersonController, PathCamera). Opt-in: components that
    // build the world (trails, terrain generators) must run while it loads,
    // or grass grew over trails that registered late (2026-11-27).
    virtual bool WaitsForWorld() const { return false; }
    virtual void Enabled() {}
    virtual void Disabled() {}
    virtual void OnDestroy() {}
    // Lifecycle state belongs to the component so repeated scene starts and
    // object removal cannot deliver the same callback twice.
    void DispatchStart()
    {
        if (m_lifecycleDestroyed || m_lifecycleStarted) return;
        m_lifecycleStarted = true;
        Start();
    }
    void DispatchEnabled()
    {
        if (m_lifecycleDestroyed || m_lifecycleEnabled) return;
        m_lifecycleEnabled = true;
        Enabled();
    }
    void DispatchDisabled()
    {
        if (m_lifecycleDestroyed || !m_lifecycleEnabled) return;
        m_lifecycleEnabled = false;
        Disabled();
    }
    void DispatchDestroy()
    {
        if (m_lifecycleDestroyed) return;
        DispatchDisabled();
        m_lifecycleDestroyed = true;
        OnDestroy();
    }
    // Called on the scene owner before lifecycle transitions or module unload.
    // Implementations must cancel queued work and join work executing component code.
    virtual void FenceBackgroundWork() {}
private:
    bool m_lifecycleStarted = false;
    bool m_lifecycleEnabled = false;
    bool m_lifecycleDestroyed = false;
public:
    // ---- Inspector ------------------------------------------------------------
    // Drawing lives in ComponentInspector (Core/Inspection). The default
    // implementation draws the generic serialized-field inspector; override
    // only for specialized controls.
    // Returns true when an editor control changed serialized component data.
    virtual bool DrawProperties(Engine::Core::IInspectorUi& ui);
    // ---- Actions ---------------------------------------------------------------
    // What the inspector's buttons do ("Rebuild Decal", "Follow Ground"), declared
    // once so that a button and `engine component run` call the same function.
    struct ActionResult
    {
        bool changed = false; // Serialized data changed: the scene is now edited.
        bool failed = false;
        std::string message;  // What it did, or why it could not.
    };
    struct Action
    {
        std::string name; // The button's label.
        std::string help;
        std::function<ActionResult()> run;
        std::string unavailable; // Why it cannot run now; empty when it can.
        // False when a custom inspector shows the button elsewhere, under its own label.
        bool listed = true;
    };
    // The default inspector draws these as buttons under the fields. A component
    // that draws its own inspector places each one with DrawAction.
    virtual std::vector<Action> GetActions() { return {}; }
    // Runs an action by name; fails for an unknown or unavailable one.
    ActionResult RunAction(const std::string& name);
    // Draws one action's button. Returns true when running it changed serialized data.
    bool DrawAction(Engine::Core::IInspectorUi& ui, const char* name,
        const char* label = nullptr, float width = 0.f);
    bool DrawActions(Engine::Core::IInspectorUi& ui);
    // Shared scene target control for custom inspectors.
    bool DrawReferenceProperty(Engine::Core::IInspectorUi& ui,
        const char* fieldKey, const char* label,
        ComponentReference& reference,
        const Component* defaultTarget = nullptr,
        const char* defaultDescription = nullptr);
    // Draws the generic serialized inspector for matching components in a
    // multi-selection and applies each edited field to every target.
    bool DrawPropertiesMulti(Engine::Core::IInspectorUi& ui,
        const std::vector<Component*>& targets);
    // Shared asset path control for custom inspectors.
    static bool DrawAssetPathPicker(Engine::Core::IInspectorUi& ui,
        const void* context, const char* fieldKey, const char* label,
        const char* assetKind, std::string& path);

    // Inspector grouping for one serialized field, or null when ungrouped.
    struct EditorFieldMetadata
    {
        std::string name;
        std::string group;
        bool groupDefaultOpen = true;
    };
    const EditorFieldMetadata* FindEditorFieldMetadata(const std::string& key) const
    {
        for (const EditorFieldMetadata& field : m_editorFieldMetadata)
            if (field.name == key) return &field;
        return nullptr;
    }
    // Hover text the generic inspector shows for a serialized field, or null.
    const char* FindEditorFieldTooltip(const std::string& key) const
    {
        for (const auto& [name, text] : m_editorFieldTooltips)
            if (name == key) return text.c_str();
        return nullptr;
    }
    static JsonValue ComponentReferenceToJson(const ComponentReference& value) { return ToJson(value); }
    static void ComponentReferenceFromJson(const JsonValue& value, ComponentReference& out) { FromJson(value, out); }

    // Runtime systems use this monotonically increasing value to rebuild
    // derived state only after configuration changes. Scripts that mutate
    // public component fields directly should call MarkConfigurationDirty().
    uint64_t GetConfigurationRevision() const { return m_configurationRevision; }
    void MarkConfigurationDirty();

    // Hierarchy lookup helpers available to any component.
    Object* FindObjectInChildrenByName(const std::string& objectName,
        bool includeSelf = false) const;
    Object* FindObjectInSceneByName(const std::string& objectName) const;
    Component* GetComponentOnObjectNamedInScene(const std::string& objectName,
        const std::string& componentTypeName) const;

protected:
    void SetTypeName(const char* typeName) { m_typeName = typeName ? typeName : "Component"; }

    // editorGroup places this field under a named label in the inspector.
    // Leave it null/empty for the original flat layout.
    template<typename T>
    void RegisterField(const char* name, T& member,
        const char* editorGroup = nullptr, bool groupDefaultOpen = true)
    {
        m_serializedFields.push_back({
            name,
            [&member]() -> JsonValue { return ToJson(member); },
            [&member](const JsonValue& value) { FromJson(value, member); }
        });
        RegisterEditorFieldGroup(name, editorGroup, groupDefaultOpen);
    }

    // Hover text for a registered field in the generic inspector.
    void RegisterFieldTooltip(const char* name, const char* tooltip)
    {
        if (name && tooltip && tooltip[0])
            m_editorFieldTooltips.emplace_back(name, tooltip);
    }

    // Supplies inspector grouping for fields emitted by an overridden
    // Serialize(), such as Material texture paths.
    void RegisterEditorFieldGroup(const char* name, const char* editorGroup,
        bool groupDefaultOpen = true)
    {
        if (!name || !editorGroup || !editorGroup[0])
            return;
        m_editorFieldMetadata.push_back({ name, editorGroup, groupDefaultOpen });
    }

private:
    struct SerializedField
    {
        std::string name;
        std::function<JsonValue()> write;
        std::function<void(const JsonValue&)> read;
    };

    static JsonValue ToJson(const std::string& value) { return JsonValue(value); }
    static JsonValue ToJson(const char* value) { return JsonValue(std::string(value ? value : "")); }
    static JsonValue ToJson(bool value) { return JsonValue(value); }
    static JsonValue ToJson(float value) { return JsonValue(value); }
    static JsonValue ToJson(double value) { return JsonValue(value); }
    static JsonValue ToJson(int value) { return JsonValue(value); }
    static JsonValue ToJson(unsigned value) { return JsonValue(static_cast<int>(value)); }
    static JsonValue ToJson(const ComponentReference& value)
    {
        return JsonValue::MakeObject()
            .Set("expectedType", JsonValue(value.expectedType))
            .Set("objectPath", JsonValue(value.objectPath))
            .Set("objectName", JsonValue(value.objectName))
            .Set("componentType", JsonValue(value.componentType))
            .Set("componentIndex", JsonValue(value.componentIndex));
    }
    static JsonValue ToJson(const glm::vec3& value)
    {
        return JsonValue::MakeArray()
            .Push(JsonValue(value.x))
            .Push(JsonValue(value.y))
            .Push(JsonValue(value.z));
    }
    static JsonValue ToJson(const glm::dvec3& value)
    {
        return JsonValue::MakeArray()
            .Push(JsonValue(value.x)).Push(JsonValue(value.y))
            .Push(JsonValue(value.z));
    }

    static void FromJson(const JsonValue& value, std::string& out) { out = value.AsString(); }
    static void FromJson(const JsonValue& value, bool& out) { out = value.AsBool(); }
    static void FromJson(const JsonValue& value, float& out) { out = value.AsFloat(); }
    static void FromJson(const JsonValue& value, double& out) { out = value.AsDouble(); }
    static void FromJson(const JsonValue& value, int& out) { out = value.AsInt(); }
    static void FromJson(const JsonValue& value, unsigned& out) { out = static_cast<unsigned>(value.AsInt()); }
    static void FromJson(const JsonValue& value, ComponentReference& out)
    {
        if (!value.IsObject()) return;
        if (value.Has("expectedType")) out.expectedType = value["expectedType"].AsString();
        out.objectPath = value["objectPath"].AsString();
        out.objectName = value["objectName"].AsString();
        out.componentType = value["componentType"].AsString();
        out.componentIndex = value["componentIndex"].AsInt();
    }
    static void FromJson(const JsonValue& value, glm::vec3& out)
    {
        if (!value.IsArray() || value.ArraySize() < 3)
            return;
        out = { value.ArrayAt(0).AsFloat(), value.ArrayAt(1).AsFloat(), value.ArrayAt(2).AsFloat() };
    }
    static void FromJson(const JsonValue& value, glm::dvec3& out)
    {
        if (!value.IsArray() || value.ArraySize() < 3) return;
        out = {value.ArrayAt(0).AsDouble(), value.ArrayAt(1).AsDouble(),
            value.ArrayAt(2).AsDouble()};
    }

    std::vector<SerializedField> m_serializedFields;
    std::vector<EditorFieldMetadata> m_editorFieldMetadata;
    std::vector<std::pair<std::string, std::string>> m_editorFieldTooltips;
    std::string m_typeName = "Component";
    // Starts at a value no other component instance has used (instance serial
    // in the high 32 bits), so a cache keyed by a component's address and
    // revision never mistakes a new component at a reused address for the
    // old one (retained draw records, RetainedDraws.h).
    static uint64_t FirstConfigurationRevision();
    uint64_t m_configurationRevision = FirstConfigurationRevision();
};
}
