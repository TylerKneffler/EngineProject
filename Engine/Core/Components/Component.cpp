#include "pch.h"
#include "Core/Components/Component.h"
#include "Core/Inspection/ComponentInspector.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Serialization/Json.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"

#include <atomic>

bool Engine::Core::Component::DeferGraphicsPreparation(
    Engine::Graphics::IGraphicsProvider* provider)
{
    if (!provider || !Owner || !Owner->GetScene()) return false;
    Owner->GetScene()->QueueObjectGraphicsPreparation(Owner);
    return true;
}

uint64_t Engine::Core::Component::FirstConfigurationRevision()
{
    static std::atomic<uint64_t> serial{ 0 };
    return ((serial.fetch_add(1, std::memory_order_relaxed) + 1) << 32) | 1u;
}

void Engine::Core::Component::MarkConfigurationDirty()
{
    if (Owner) Owner->AssertSceneOwner();
    if (++m_configurationRevision == 0)
        ++m_configurationRevision;
}

Engine::Core::Component::~Component()
{
    if(Owner && Owner->GetScene()) Owner->GetScene()->NotifyComponentRemoved(this);
}

namespace Engine::Core
{

bool Component::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    const bool changed = ComponentInspector::DrawGeneric(*this, ui);
    return DrawActions(ui) || changed;
}

Component::ActionResult Component::RunAction(const std::string& name)
{
    for (const Action& action : GetActions())
    {
        if (action.name != name) continue;
        if (!action.unavailable.empty()) return { false, true, action.unavailable };
        return action.run();
    }
    return { false, true, GetTypeName() + " has no action named '" + name + "'" };
}

bool Component::DrawAction(Engine::Core::IInspectorUi& ui, const char* name,
    const char* label, float width)
{
    for (const Action& action : GetActions())
    {
        if (action.name != name) continue;
        const bool unavailable = !action.unavailable.empty();
        ui.BeginDisabled(unavailable);
        const bool pressed = ui.Button(label ? label : name, width);
        ui.EndDisabled();
        const std::string& tip = unavailable ? action.unavailable : action.help;
        if (!tip.empty()) ui.Tooltip(tip.c_str());
        return pressed && !unavailable && action.run().changed;
    }
    return false;
}

bool Component::DrawActions(Engine::Core::IInspectorUi& ui)
{
    bool changed = false;
    std::size_t rowLength = 0;
    for (const Action& action : GetActions())
    {
        if (!action.listed) continue;
        if (rowLength == 0) ui.Separator();
        // Short labels share a row; long ones start a new one.
        else if (rowLength + action.name.size() <= 30) ui.SameLine();
        else rowLength = 0;
        rowLength += action.name.size() + 2;
        changed = DrawAction(ui, action.name.c_str()) || changed;
    }
    return changed;
}

bool Component::DrawPropertiesMulti(Engine::Core::IInspectorUi& ui,
    const std::vector<Component*>& targets)
{
    return ComponentInspector::DrawGeneric(*this, ui, &targets);
}

bool Component::DrawReferenceProperty(Engine::Core::IInspectorUi& ui,
    const char* fieldKey, const char* label, ComponentReference& reference,
    const Component* defaultTarget, const char* defaultDescription)
{
    return ComponentInspector::DrawReferenceProperty(*this, ui, fieldKey,
        label, reference, defaultTarget, defaultDescription);
}

bool Component::DrawAssetPathPicker(Engine::Core::IInspectorUi& ui,
    const void* context, const char* fieldKey, const char* label,
    const char* assetKind, std::string& path)
{
    return ComponentInspector::DrawAssetPathPicker(ui, context, fieldKey,
        label, assetKind, path);
}

Component::JsonValue Component::Serialize() const
{
    JsonValue data = JsonValue::MakeObject();
    data.Set("type", JsonValue(GetTypeName()));
    const JsonValue fields = SerializeFields();
    for (std::size_t i = 0; i < fields.ObjectSize(); ++i)
        data.Set(fields.ObjectKey(i), fields.ObjectValue(i));
    return data;
}

Component::JsonValue Component::SerializeFields() const
{
    JsonValue data = JsonValue::MakeObject();
    for (const auto& field : m_serializedFields)
        data.Set(field.name, field.write());
    return data;
}

void Component::Deserialize(const JsonValue& v)
{
    for (const auto& field : m_serializedFields)
        if (v.Has(field.name))
            field.read(v[field.name]);
    MarkConfigurationDirty();
}

Object* Component::FindObjectInChildrenByName(const std::string& objectName,
    bool includeSelf) const
{
    return Owner
        ? Owner->FindObjectInChildrenByName(objectName, includeSelf)
        : nullptr;
}

Object* Component::FindObjectInSceneByName(const std::string& objectName) const
{
    return Owner ? Owner->FindObjectInSceneByName(objectName) : nullptr;
}

Component* Component::GetComponentOnObjectNamedInScene(
    const std::string& objectName,
    const std::string& componentTypeName) const
{
    Object* object = FindObjectInSceneByName(objectName);
    if (!object)
        return nullptr;
    for (Component* component : object->Components)
    {
        if (component && component->GetTypeName() == componentTypeName)
            return component;
    }
    return nullptr;
}

}
