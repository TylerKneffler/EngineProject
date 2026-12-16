#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Core/Component.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/SceneSerializer.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/Core/View/Views/PropertiesView.h"
#include "Editor/State/EditorState.h"

#include <algorithm>
#include <memory>

namespace Engine::Editor
{
using namespace Engine::Commands;
using Engine::Core::Component;
using Engine::Core::Object;
using Engine::Serialization::SceneSerializer;

namespace
{
struct Target
{
    Object* object = nullptr;
    Component* component = nullptr;
    PropertiesView* properties = nullptr;
    std::string error;

    Target(const EditorCommandContext& context, const std::string& name, const std::string& type = {})
    {
        Engine::Scene::Scene* scene = CommandScene(context, error);
        if (scene) object = FindObject(*scene, name, error);
        if (object && !type.empty()) component = FindComponent(*object, type, error);
        properties = context.state.GetProperties();
        if (error.empty() && !properties) error = "The Properties panel is not available.";
    }
    bool Ok() const { return error.empty(); }
    // Adding to an instance is an override; removing and reordering are not possible in one.
    std::string StructureLocked() const
    {
        const Object* root = object->GetPrefabInstanceRoot();
        return !root ? std::string() : ObjectPath(*object) + " is part of the prefab instance " + ObjectPath(*root) +
            ". Open the prefab ('engine prefab open') or unpack the instance first.";
    }
};

// Registered type names, whatever case they are typed in.
std::string FindType(const std::string& wanted, std::string& error)
{
    const auto& types = SceneSerializer::GetRegisteredComponentTypes();
    for (const auto& type : types) if (Lower(type) == Lower(wanted)) return type;
    error = "No component type '" + wanted + "'." + Similar(types, wanted) +
        "\n'engine component types' lists them; a new script needs 'engine build scripts' first.";
    return {};
}

std::string Fields(const Component& component, const std::string& filter, JsonValue& fields)
{
    std::vector<std::pair<std::string, JsonValue>> leaves;
    FlattenJson(component.Serialize(), "", leaves);
    std::string text;
    for (const auto& [path, value] : leaves)
    {
        if (path == "type" || (!filter.empty() && Lower(path).find(Lower(filter)) == std::string::npos)) continue;
        fields.Set(path, Tidy(value));
        std::string shown = ValueText(value);
        if (shown.size() > 200) shown = shown.substr(0, 197) + "...";
        text += path + " = " + (shown.empty() ? "\"\"" : shown);
        if (const char* tip = component.FindEditorFieldTooltip(path.substr(0, path.find('.'))))
            text += std::string("    ") + tip;
        text += "\n";
    }
    return text;
}

CommandOutcome GetComponent(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::string type, field;
    SplitField(arguments.String("component"), type, field);
    const Target target(context, arguments.String("object"), type);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    JsonValue data = JsonValue::MakeObject();
    std::string text;
    if (target.component)
    {
        const JsonValue values = target.component->Serialize();
        const JsonValue* value = field.empty() ? nullptr : FindJsonPath(values, field);
        if (value && !value->IsObject())
        {
            data.Set(field, Tidy(*value));
            const std::string shown = ValueText(*value);
            return CommandResult::Success(shown.empty() ? "\"\"" : shown, std::move(data));
        }
        text = Fields(*target.component, field, data);
        if (text.empty())
            return CommandResult::Failure(field.empty() ? type + " has no fields."
                : type + " has no field like '" + field + "'. 'engine component get <object> " + type + "' shows them.");
        return CommandResult::Success(text, std::move(data));
    }
    // Every component, each under its name.
    const auto add = [&](const std::string& name, const Component& component)
    {
        JsonValue fields = JsonValue::MakeObject();
        const std::string lines = Fields(component, "", fields);
        text += name + "\n";
        for (size_t begin = 0; begin < lines.size();)
        {
            const size_t end = lines.find('\n', begin) + 1;
            text += "  " + lines.substr(begin, end - begin);
            begin = end;
        }
        data.Set(name, std::move(fields));
    };
    add("Transform", target.object->transform);
    for (const Component* component : target.object->Components)
        if (component) add(ComponentName(*target.object, *component), *component);
    return CommandResult::Success(text, std::move(data));
}

CommandOutcome SetComponent(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::string type, field, error;
    if (!SplitField(arguments.String("field"), type, field))
        return CommandResult::Failure("Name the component and its field, like Light.intensity.", UsageError);
    const Target target(context, arguments.String("object"), type);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const std::string changed = SetComponentField(context, *target.component, field, arguments.String("value"), error);
    if (changed.empty()) return CommandResult::Failure(error, UsageError);
    return FinishEdit(context, ObjectPath(*target.object) + ": " + changed);
}

CommandOutcome ListTypes(EditorCommandContext&, const CommandArguments& arguments)
{
    const std::vector<std::string> scripts = SceneSerializer::GetRegisteredScriptTypes();
    const std::string filter = Lower(arguments.String("filter"));
    std::string text;
    JsonValue types = JsonValue::MakeArray();
    for (const auto& type : SceneSerializer::GetRegisteredComponentTypes())
    {
        const bool script = std::find(scripts.begin(), scripts.end(), type) != scripts.end();
        if (arguments.Flag("scripts") && !script) continue;
        if (Lower(type).find(filter) == std::string::npos) continue;
        text += type + (script ? "  (script)" : "") + "\n";
        types.Push(JsonValue(type));
    }
    JsonValue data = JsonValue::MakeObject();
    data.Set("types", std::move(types));
    return CommandResult::Success(text.empty() ? "No component type matches." : text, std::move(data));
}

CommandOutcome DescribeType(EditorCommandContext&, const CommandArguments& arguments)
{
    std::string error;
    const std::string type = FindType(arguments.String("type"), error);
    const std::unique_ptr<Component> component(type.empty() ? nullptr : SceneSerializer::CreateRegisteredComponent(type));
    if (!component) return CommandResult::Failure(error.empty() ? "Could not create a " + type + "." : error);
    JsonValue fields = JsonValue::MakeObject();
    std::string text = Fields(*component, "", fields);
    for (const auto& action : component->GetActions()) text += "[" + action.name + "]    " + action.help + "\n";
    return CommandResult::Success(text.empty() ? type + " has no fields." : text, std::move(fields));
}

CommandOutcome AddComponent(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context, arguments.String("object"));
    if (!target.Ok()) return CommandResult::Failure(target.error);
    std::string message;
    const std::string type = FindType(arguments.String("type"), message);
    if (type.empty()) return CommandResult::Failure(message);
    const Component* added = target.properties->AddComponentTo(*target.object, type, message);
    if (!added)
    {
        // The inspector's messages name their panel.
        if (const size_t end = message.find("] "); message[0] == '[' && end != std::string::npos) message.erase(0, end + 2);
        return CommandResult::Failure(message);
    }
    target.properties->NotifyEdited(*target.object);
    return FinishEdit(context, "Added " + ComponentName(*target.object, *added) + " to " + ObjectPath(*target.object));
}

CommandOutcome RemoveComponent(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context, arguments.String("object"), arguments.String("component"));
    if (!target.Ok()) return CommandResult::Failure(target.error);
    if (target.component == &target.object->transform)
        return CommandResult::Failure("Every object has a Transform; it cannot be removed.");
    if (const std::string locked = target.StructureLocked(); !locked.empty()) return CommandResult::Failure(locked);
    const std::string name = ComponentName(*target.object, *target.component);
    target.properties->RemoveComponent(*target.object, *target.component);
    return FinishEdit(context, "Removed " + name + " from " + ObjectPath(*target.object));
}

CommandOutcome MoveComponent(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context, arguments.String("object"), arguments.String("component"));
    if (!target.Ok()) return CommandResult::Failure(target.error);
    if (const std::string locked = target.StructureLocked(); !locked.empty()) return CommandResult::Failure(locked);
    std::string error;
    Component* place = FindComponent(*target.object, arguments.String("to"), error);
    if (!place) return CommandResult::Failure(error);
    if (!target.properties->MoveComponent(*target.object, *target.component, *place))
        return CommandResult::Failure("It is already there, or it is the Transform, which always comes first.");
    std::vector<std::string> order;
    for (const Component* component : target.object->Components)
        if (component) order.push_back(ComponentName(*target.object, *component));
    return FinishEdit(context, ObjectPath(*target.object) + " now has " + Joined(order));
}

CommandOutcome ListActions(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context, arguments.String("object"), arguments.String("component"));
    if (!target.Ok()) return CommandResult::Failure(target.error);
    std::string text;
    JsonValue actions = JsonValue::MakeArray();
    for (Component* component : target.object->Components)
    {
        if (!component || (target.component && component != target.component)) continue;
        const std::string name = ComponentName(*target.object, *component);
        for (const auto& action : component->GetActions())
        {
            text += name + " \"" + action.name + "\"    " + action.help +
                (action.unavailable.empty() ? "" : "  [not now: " + action.unavailable + "]") + "\n";
            JsonValue item = JsonValue::MakeObject();
            item.Set("component", JsonValue(name));
            item.Set("action", JsonValue(action.name));
            item.Set("help", JsonValue(action.help));
            item.Set("unavailable", JsonValue(action.unavailable));
            actions.Push(std::move(item));
        }
    }
    JsonValue data = JsonValue::MakeObject();
    data.Set("actions", std::move(actions));
    return CommandResult::Success(text.empty() ? "Its components have no buttons." : text, std::move(data));
}

CommandOutcome RunAction(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context, arguments.String("object"), arguments.String("component"));
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const std::string name = ObjectPath(*target.object) + ", " + ComponentName(*target.object, *target.component);
    const std::string wanted = arguments.String("action");
    std::vector<std::string> names;
    std::string found;
    for (const auto& action : target.component->GetActions())
    {
        if (Lower(action.name) == Lower(wanted)) found = action.name;
        names.push_back("\"" + action.name + "\"");
    }
    if (found.empty())
        return CommandResult::Failure(name + (names.empty() ? std::string(" has no buttons.")
            : " has no button '" + wanted + "'. It has " + Joined(names) + "."), UsageError);
    const auto result = target.component->RunAction(found);
    if (result.changed)
    {
        target.component->MarkConfigurationDirty();
        target.properties->NotifyEdited(*target.object);
    }
    if (result.failed) return CommandResult::Failure(name + ": " + result.message);
    const std::string text = name + ": " + (result.message.empty() ? found + " done" : result.message);
    if (context.state.GetConsole())
        context.state.GetConsole()->AddLog(ConsoleView::Level::Info, "[Component] " + text);
    return result.changed ? FinishEdit(context, text) : CommandOutcome(CommandResult::Success(text));
}
}

void RegisterComponentCommands()
{
    const CommandArgument object = ObjectArgument();
    const CommandArgument component{ "component", ArgumentType::String,
        "its type, e.g. Light; Light[2] is the object's second one", true, true };
    const CommandArgument type{ "type", ArgumentType::String, "a component type or script, e.g. RigidBody", true, true };

    Command command;
    command.name = "component.types";
    command.help = "The component types that can be added, scripts included.";
    command.arguments = { { "filter", ArgumentType::String, "only names containing this", false, true },
        { "scripts", ArgumentType::Boolean, "only scripts" } };
    RegisterEditorCommand(command, ListTypes);

    command = {};
    command.name = "component.describe";
    command.help = "A component type's fields with their defaults, and its inspector buttons.";
    command.arguments = { type };
    RegisterEditorCommand(command, DescribeType);

    command = {};
    command.name = "component.get";
    command.help = "The fields of an object's components, of one component, or one field.";
    command.arguments = { object, { "component", ArgumentType::String,
        "a component (Light) or a field (Light.intensity); all without one", false, true } };
    command.aliases = { "component.list" };
    command.examples = { "component get Lamp", "component get Lamp Light.intensity" };
    RegisterEditorCommand(command, GetComponent);

    command = {};
    command.name = "component.set";
    command.help = "Changes one field, as the inspector does.";
    command.arguments = { object,
        { "field", ArgumentType::String, "the component and its field, e.g. Light.intensity", true, true },
        { "value", ArgumentType::String, "a number, text, true or false, or 1,0.5,0 for a colour or vector", true, true } };
    command.examples = { "component set Lamp Light.intensity 3", "component set Lamp Light.color 1,0.8,0.6" };
    command.changesData = true;
    RegisterEditorCommand(command, SetComponent);

    command = {};
    command.name = "component.add";
    command.help = "Adds a component or script to an object.";
    command.arguments = { object, type };
    command.changesData = true;
    RegisterEditorCommand(command, AddComponent);

    command = {};
    command.name = "component.remove";
    command.help = "Removes a component from an object. 'edit undo' brings it back.";
    command.arguments = { object, component };
    command.changesData = true;
    RegisterEditorCommand(command, RemoveComponent);

    command = {};
    command.name = "component.move";
    command.help = "Puts a component in the place of another one on the same object.";
    command.aliases = { "component.reorder" };
    command.arguments = { object, component,
        { "to", ArgumentType::String, "the component whose place it takes", true, true } };
    command.changesData = true;
    RegisterEditorCommand(command, MoveComponent);

    command = {};
    command.name = "component.actions";
    command.help = "The inspector buttons of an object's components, such as \"Rebuild Decal\".";
    command.arguments = { object, component };
    command.arguments[1].required = false;
    RegisterEditorCommand(command, ListActions);

    command = {};
    command.name = "component.run";
    command.help = "Presses a component's inspector button.";
    command.arguments = { object, component, { "action", ArgumentType::String, "the button's name", true, true } };
    command.examples = { "component run Road SplinePath \"Follow Ground\"" };
    command.changesData = true;
    RegisterEditorCommand(command, RunAction);
}
}
