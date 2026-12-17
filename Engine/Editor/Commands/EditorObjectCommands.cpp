#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Core/Component.h"
#include "Core/Components/Transform.h"
#include "Core/Components/Terrain/Editing/TerrainPlacementHandle.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Scene/StaticObjects.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Core/CreateObjectPresets.h"
#include "Editor/Core/PrefabInstanceEdits.h"
#include "Editor/Core/View/Views/HierarchyView.h"
#include "Editor/Core/View/Views/PreferencesView.h"
#include "Editor/Core/View/Views/PropertiesView.h"
#include "Editor/State/EditorState.h"

#include <algorithm>

namespace Engine::Editor
{
using namespace Engine::Commands;
using Engine::Core::Object;
using Engine::Components::Transform;

namespace
{
// The command's scene and the objects it names, or the error to answer with.
struct Target
{
    Engine::Scene::Scene* scene = nullptr;
    std::vector<Object*> objects;
    std::string error;

    Target(const EditorCommandContext& context, const std::vector<std::string>& names)
    {
        scene = CommandScene(context, error);
        if (scene && !names.empty()) objects = FindObjects(*scene, names, error);
        if (error.empty() && (!context.state.GetHierarchy() || !context.state.GetProperties()))
            error = "The Hierarchy and Properties panels are not available.";
    }
    Target(const EditorCommandContext& context, const CommandArguments& arguments, const char* argument)
        : Target(context, arguments.Has(argument) ? std::vector<std::string>{ arguments.String(argument) }
            : std::vector<std::string>{}) {}
    bool Ok() const { return error.empty(); }
    Object* First() const { return objects.empty() ? nullptr : objects.front(); }
};

std::string LayerName(const EditorCommandContext& context, int layer)
{
    const auto layers = context.state.GetPreferences()->GetSettings().layers;
    return layer >= 0 && static_cast<size_t>(layer) < layers.size() ? layers[layer].name : std::to_string(layer);
}

JsonValue Describe(const EditorCommandContext& context, const Object& object)
{
    JsonValue data = JsonValue::MakeObject();
    data.Set("path", JsonValue(ObjectPath(object)));
    data.Set("id", JsonValue("#" + std::to_string(object.SceneObjectId)));
    data.Set("enabled", JsonValue(object.enabled));
    data.Set("enabledInHierarchy", JsonValue(object.IsEnabledInHierarchy()));
    data.Set("static", JsonValue(object.isStatic));
    data.Set("layer", JsonValue(LayerName(context, object.layer)));
    data.Set("position", Vector(object.transform.position));
    data.Set("rotation", Degrees(object.transform.rotation));
    data.Set("scale", Vector(object.transform.scale));
    data.Set("worldPosition", Vector(object.transform.GetWorldPositionD()));
    JsonValue components = JsonValue::MakeArray(), children = JsonValue::MakeArray();
    for (const auto* component : object.Components)
        if (component) components.Push(JsonValue(ComponentName(object, *component)));
    for (const Object* child : object.Children) children.Push(JsonValue(child->name));
    data.Set("components", std::move(components));
    data.Set("children", std::move(children));
    if (const Object* root = object.GetPrefabInstanceRoot())
    {
        data.Set("prefab", JsonValue(root->Prefab->GetPath()));
        data.Set("prefabRoot", JsonValue(ObjectPath(*root)));
    }
    return data;
}

std::string ComponentTypes(const Object& object)
{
    std::vector<std::string> names;
    for (const auto* component : object.Components) if (component) names.push_back(component->GetTypeName());
    return Joined(names);
}

std::string Described(const std::string& name, const Object& object)
{
    const std::string components = ComponentTypes(object);
    return name + (components.empty() ? "" : "  (" + components + ")") + (object.Prefab ? "  [prefab]" : "") +
        (object.enabled ? "" : "  [disabled]");
}

CommandOutcome ListObjects(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context, arguments, "object");
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const int depth = arguments.Integer("depth", 1), limit = std::max(1, arguments.Integer("limit", 200));
    std::string text;
    JsonValue objects = JsonValue::MakeArray();
    int shown = 0, hidden = 0;
    const std::function<void(const Object&, const std::string&, int)> add =
        [&](const Object& object, const std::string& parent, int level)
    {
        if (shown >= limit) { ++hidden; return; }
        ++shown;
        const std::string path = level == 0 ? ObjectPath(object) : parent + "/" + object.name;
        JsonValue item = JsonValue::MakeObject();
        item.Set("path", JsonValue(level == 0 ? path : ObjectPath(object)));
        item.Set("components", JsonValue(ComponentTypes(object)));
        item.Set("children", JsonValue(static_cast<int>(object.Children.size())));
        item.Set("enabled", JsonValue(object.enabled));
        objects.Push(std::move(item));
        text += std::string(level * 2, ' ') + Described(object.name.empty() ? "(unnamed)" : object.name, object);
        const bool open = depth <= 0 || level + 1 < depth;
        if (!open && !object.Children.empty())
            text += "  +" + std::to_string(object.Children.size()) + (object.Children.size() == 1 ? " child" : " children");
        text += "\n";
        if (open) for (const Object* child : object.Children) add(*child, path, level + 1);
    };
    if (const Object* parent = target.First())
        for (const Object* child : parent->Children) add(*child, "", 0);
    else
        for (const auto& object : target.scene->GetObjects())
            if (object && !object->Parent) add(*object, "", 0);
    if (text.empty()) text = target.First() ? "It has no children." : "The scene is empty.";
    if (hidden) text += std::to_string(hidden) + " more; raise --limit, or search with 'engine object find'.";
    JsonValue data = JsonValue::MakeObject();
    data.Set("objects", std::move(objects));
    data.Set("more", JsonValue(hidden));
    return CommandResult::Success(text, std::move(data));
}

CommandOutcome SearchObjects(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context, {});
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const std::string name = Lower(arguments.String("name")), type = Lower(arguments.String("component")),
        layer = Lower(arguments.String("layer"));
    if (name.empty() && type.empty() && layer.empty())
        return CommandResult::Failure("Give part of a name, --component or --layer.", UsageError);
    const int limit = std::max(1, arguments.Integer("limit", 100));
    std::vector<Object*> found;
    int total = 0;
    for (const auto& object : target.scene->GetObjects())
    {
        if (!object || Lower(object->name).find(name) == std::string::npos) continue;
        if (!type.empty() && std::none_of(object->Components.begin(), object->Components.end(),
            [&](const auto* component) { return component && Lower(component->GetTypeName()) == type; })) continue;
        if (!layer.empty() && Lower(LayerName(context, object->layer)) != layer) continue;
        if (++total <= limit) found.push_back(object.get());
    }
    std::string text;
    for (const Object* object : found) text += Described(ObjectPath(*object), *object) + "\n";
    if (total > limit) text += std::to_string(total - limit) + " more; raise --limit.";
    JsonValue data = ObjectPaths(found);
    data.Set("total", JsonValue(total));
    return CommandResult::Success(text.empty() ? "No object matches." : text, std::move(data));
}

CommandOutcome GetObjectDetails(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context, arguments, "object");
    if (!target.Ok()) return CommandResult::Failure(target.error);
    JsonValue data = Describe(context, *target.First());
    std::string text;
    for (size_t index = 0; index < data.ObjectSize(); ++index)
    {
        const JsonValue& value = data.ObjectValue(index);
        std::string shown = ValueText(value);
        if (value.IsArray() && value.ArraySize() > 20)
        {
            std::vector<std::string> names;
            for (size_t item = 0; item < 20; ++item) names.push_back(ValueText(value.ArrayAt(item)));
            shown = Joined(names) + ", and " + std::to_string(value.ArraySize() - 20) + " more";
        }
        text += data.ObjectKey(index) + " = " + (shown.empty() ? "(none)" : shown) + "\n";
    }
    for (const auto& note : Engine::Scene::StaticObjects::Describe(*target.First()))
        if (note.severity == Engine::Scene::StaticObjects::Severity::Warning) text += "! " + note.text + "\n";
    return CommandResult::Success(text, std::move(data));
}

CommandOutcome SetObjectProperty(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context, arguments, "object");
    if (!target.Ok()) return CommandResult::Failure(target.error);
    Object& object = *target.First();
    const std::string property = arguments.String("property"), text = arguments.String("value");
    HierarchyView& hierarchy = *context.state.GetHierarchy();
    PropertiesView& properties = *context.state.GetProperties();
    const JsonValue before = Describe(context, object);
    if (property == "name")
    {
        if (text.empty()) return CommandResult::Failure("An object needs a name.", UsageError);
        hierarchy.RenameObject(object, text);
    }
    else if (property == "enabled" || property == "static")
    {
        JsonValue value;
        std::string error;
        if (!ConvertToTypeOf(JsonValue(true), text, value, error)) return CommandResult::Failure(error, UsageError);
        if (property == "enabled") hierarchy.SetObjectsEnabled({ &object }, value.AsBool());
        else { object.isStatic = value.AsBool(); properties.NotifyEdited(object); }
    }
    else if (property == "layer")
    {
        const auto layers = context.state.GetPreferences()->GetSettings().layers;
        const auto layer = std::find_if(layers.begin(), layers.end(),
            [&](const auto& candidate) { return Lower(candidate.name) == Lower(text); });
        if (layer == layers.end())
        {
            std::vector<std::string> names;
            for (const auto& candidate : layers) names.push_back(candidate.name);
            return CommandResult::Failure("No layer '" + text + "'. The project has " + Joined(names) + ".", UsageError);
        }
        object.layer = static_cast<int>(layer - layers.begin());
        properties.NotifyEdited(object);
    }
    else
    {
        glm::dvec3 value;
        // One number scales all axes alike.
        const bool uniform = property == "scale" && text.find_first_of(",[ ") == std::string::npos;
        if (!ParseVector(uniform ? text + "," + text + "," + text : text, value))
            return CommandResult::Failure("'" + text + "' is not three numbers, like 0,1.5,-2.", UsageError);
        if (property == "rotation")
        {
            object.transform.rotation = glm::vec3(glm::radians(value));
            properties.NotifyTransformEdited(object, Transform::EditorRotation);
        }
        else if (property == "scale")
        {
            object.transform.scale = glm::vec3(value);
            properties.NotifyTransformEdited(object, Transform::EditorScale);
        }
        else
        {
            object.transform.position = property == "worldPosition" && object.Parent
                ? glm::dvec3(glm::inverse(object.Parent->transform.GetWorldMatrixD()) * glm::dvec4(value, 1.)) : value;
            properties.NotifyTransformEdited(object, Transform::EditorPosition);
        }
        // A placed object's handle stands for a record of its terrain layer. The Scene View
        // passes the edit on when it draws, which is too late for this command's undo step.
        if (auto* handle = object.GetComponent<Engine::Components::TerrainPlacementHandle>();
            handle && handle->Synchronize() == Engine::Components::TerrainPlacementHandle::SyncResult::PlacementMissing)
            return CommandResult::Failure("The placed object is gone; pick it again.");
    }
    JsonValue data = Describe(context, object);
    const std::string key = property == "name" ? "path" : property;
    const std::string message = before["path"].AsString() + ": " + property + " = " + ValueText(data[key]) +
        "  (was " + ValueText(before[key]) + ")";
    return FinishEdit(context, message, std::move(data));
}

CommandOutcome CreateObject(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context, arguments, "parent");
    if (!target.Ok()) return CommandResult::Failure(target.error);
    // Checked before anything is created.
    struct { const char* name; glm::dvec3 value; bool given; } transform[] = {
        { "position", {}, false }, { "rotation", {}, false }, { "scale", {}, false } };
    for (auto& part : transform)
    {
        part.given = arguments.Has(part.name);
        if (part.given && !ParseVector(arguments.String(part.name), part.value))
            return CommandResult::Failure(std::string("--") + part.name + " takes three numbers, like 0,1.5,-2.", UsageError);
    }
    std::string error;
    HierarchyView& hierarchy = *context.state.GetHierarchy();
    Object* created = hierarchy.CreateObject(arguments.String("preset", "Empty"), target.First(), error);
    if (!created)
    {
        if (!LinkedInstanceProblem(target.First()).empty())
            return CommandResult::Failure(error + " ('engine prefab open', 'engine prefab unpack')");
        std::vector<std::string> names;
        for (const auto& preset : CreateObjectPresets()) names.push_back(preset.name);
        return CommandResult::Failure(error + ". There is " + Joined(names) +
            ". A model or prefab file is placed with 'engine prefab place'.", UsageError);
    }
    if (arguments.Has("name")) hierarchy.RenameObject(*created, arguments.String("name"));
    if (transform[0].given) created->transform.position = transform[0].value;
    if (transform[1].given) created->transform.rotation = glm::vec3(glm::radians(transform[1].value));
    if (transform[2].given) created->transform.scale = glm::vec3(transform[2].value);
    created->transform.MarkDirty();
    return FinishEdit(context, "Created " + ObjectPath(*created), Describe(context, *created));
}

CommandOutcome DeleteObjects(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context, arguments.Strings("objects"));
    if (!target.Ok()) return CommandResult::Failure(target.error);
    // The Hierarchy deletes the whole instance then; by name that would be a surprise.
    for (const Object* object : target.objects)
        if (const Object* root = object->GetPrefabInstanceRoot(); root && root != object)
            return CommandResult::Failure(ObjectPath(*object) + " belongs to the prefab instance " + ObjectPath(*root) +
                ". Delete that, or run 'engine prefab unpack' on it first.");
    JsonValue data = ObjectPaths(target.objects);
    const std::string names = ListNames(target.objects);
    context.state.GetHierarchy()->DeleteObjects(target.objects);
    return FinishEdit(context, "Deleted " + names, std::move(data));
}

// Copy, cut and duplicate work on the selection, as their shortcuts do.
CommandOutcome CopyObjects(EditorCommandContext& context, const CommandArguments& arguments, const std::string& action)
{
    const Target target(context, arguments.Strings("objects"));
    if (!target.Ok()) return CommandResult::Failure(target.error);
    HierarchyView& hierarchy = *context.state.GetHierarchy();
    if (!target.objects.empty()) hierarchy.SetSelectedObjects(target.objects);
    const std::vector<Object*> selected = hierarchy.GetSelectedObjects();
    if (selected.empty()) return CommandResult::Failure("Name an object, or select one first.", UsageError);
    const std::string names = ListNames(selected);
    if (action == "cut")
    {
        hierarchy.CutSelection();
        return CommandResult::Success("Cut " + names + ". It moves when it is pasted.", ObjectPaths(selected));
    }
    hierarchy.CopySelection();
    if (action == "copy") return CommandResult::Success("Copied " + names, ObjectPaths(selected));
    const auto pasted = hierarchy.PasteClipboard();
    if (pasted.empty())
    {
        std::string problem;
        for (const Object* object : selected) if (problem.empty()) problem = LinkedInstanceProblem(object->Parent);
        return CommandResult::Failure("Could not duplicate " + names + "." + (problem.empty() ? "" : " " + problem));
    }
    return FinishEdit(context, "Created " + ListNames(pasted), ObjectPaths(pasted));
}

CommandOutcome PasteObjects(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context, arguments, "parent");
    if (!target.Ok()) return CommandResult::Failure(target.error);
    HierarchyView& hierarchy = *context.state.GetHierarchy();
    if (!hierarchy.HasClipboard()) return CommandResult::Failure("Nothing was copied. Use 'engine object copy <object>'.");
    const auto pasted = hierarchy.PasteClipboard(target.First(), target.First() || arguments.Flag("root"));
    if (pasted.empty()) return CommandResult::Failure("The copied objects cannot be pasted there. " + LinkedInstanceProblem(target.First()));
    return FinishEdit(context, "Pasted " + ListNames(pasted), ObjectPaths(pasted));
}

CommandOutcome MoveObjects(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context, arguments.Strings("objects"));
    if (!target.Ok()) return CommandResult::Failure(target.error);
    using Placement = HierarchyView::Placement;
    static const std::pair<const char*, Placement> Places[] = { { "into", Placement::AsChild },
        { "before", Placement::Before }, { "after", Placement::After } };
    Object* destination = nullptr;
    Placement placement = Placement::AsChild;
    int given = arguments.Flag("root") ? 1 : 0;
    std::string error;
    for (const auto& [name, place] : Places)
    {
        if (!arguments.Has(name)) continue;
        ++given;
        placement = place;
        destination = FindObject(*target.scene, arguments.String(name), error);
        if (!destination) return CommandResult::Failure(error);
    }
    if (given != 1) return CommandResult::Failure("Give one of --into, --before, --after or --root.", UsageError);
    if (!context.state.GetHierarchy()->MoveObjects(target.objects, destination, placement, error))
        return CommandResult::Failure(error + ".");
    return FinishEdit(context, "Moved to " + ListNames(target.objects), ObjectPaths(target.objects));
}

CommandOutcome SelectObjects(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context, arguments.Strings("objects"));
    if (!target.Ok()) return CommandResult::Failure(target.error);
    if (target.objects.size() > 1) context.state.GetHierarchy()->SetSelectedObjects(target.objects);
    else context.state.SelectObject(target.First());
    return CommandResult::Success(target.objects.empty() ? "Nothing is selected now."
        : "Selected " + ListNames(target.objects), ObjectPaths(target.objects));
}
}

void RegisterObjectCommands()
{
    const CommandArgument object = ObjectArgument();
    const CommandArgument objects{ "objects", ArgumentType::String, "paths, names or #ids", true, true, true };
    const CommandArgument selection{ "objects", ArgumentType::String,
        "paths, names or #ids (default: the selection)", false, true, true };
    const CommandArgument limit{ "limit", ArgumentType::Integer, "how many to show" };

    Command command;
    command.name = "object.list";
    command.help = "The scene's objects, or one object's children.";
    command.arguments = { ObjectArgument(false),
        { "depth", ArgumentType::Integer, "levels to show; 0 is all (default 1)" }, limit };
    command.examples = { "object list", "object list Player --depth 0" };
    RegisterEditorCommand(command, ListObjects);

    command = {};
    command.name = "object.find";
    command.help = "Objects by part of their name, by component or by layer, anywhere in the scene.";
    command.arguments = { { "name", ArgumentType::String, "part of the name", false, true },
        { "component", ArgumentType::String, "only objects with this component, e.g. Light" },
        { "layer", ArgumentType::String, "only objects on this layer" }, limit };
    command.examples = { "object find lamp", "object find --component Light" };
    RegisterEditorCommand(command, SearchObjects);

    command = {};
    command.name = "object.get";
    command.help = "One object: transform, layer, components, children and prefab. Angles are degrees.";
    command.arguments = { object };
    RegisterEditorCommand(command, GetObjectDetails);

    command = {};
    command.name = "object.set";
    command.help = "Changes an object's name, switches, layer or transform.";
    command.arguments = { object,
        { "property", ArgumentType::String, "what to change", true, true, false,
            { "name", "enabled", "static", "layer", "position", "worldPosition", "rotation", "scale" } },
        { "value", ArgumentType::String, "x,y,z for a transform (rotation in degrees), true or false, or a name", true, true } };
    command.examples = { "object set Lamp position 0,3,-2", "object set Lamp rotation 45,0,0", "object set Wall static true" };
    command.changesData = true;
    RegisterEditorCommand(command, SetObjectProperty);

    command = {};
    command.name = "object.create";
    command.help = "Creates an object from a Create menu entry and selects it.";
    command.arguments = { { "preset", ArgumentType::String,
            "Empty (default), Cube, \"Point Light\", Sprite...; 'object presets' lists them", false, true },
        { "name", ArgumentType::String, "the object's name" },
        { "parent", ArgumentType::String, "the object to put it under" },
        { "position", ArgumentType::String, "x,y,z, from its parent" },
        { "rotation", ArgumentType::String, "x,y,z in degrees" }, { "scale", ArgumentType::String, "x,y,z" } };
    command.examples = { "object create Cube --name Crate --position 0,1,0", "object create point-light --parent Lamp" };
    command.changesData = true;
    RegisterEditorCommand(command, CreateObject);

    command = {};
    command.name = "object.presets";
    command.help = "What 'object create' can make, the project's entries included.";
    RegisterEditorCommand(command, [](EditorCommandContext&, const CommandArguments&) -> CommandOutcome
    {
        std::string text;
        JsonValue presets = JsonValue::MakeArray();
        for (const auto& preset : CreateObjectPresets())
        {
            text += preset.name + (preset.menu.empty() ? "" : "  (" + preset.menu + ")") + "\n";
            presets.Push(JsonValue(preset.name));
        }
        JsonValue data = JsonValue::MakeObject();
        data.Set("presets", std::move(presets));
        return CommandResult::Success(text, std::move(data));
    });

    command = {};
    command.name = "object.delete";
    command.help = "Deletes objects with their children. 'edit undo' brings them back.";
    command.arguments = { objects };
    command.changesData = true;
    RegisterEditorCommand(command, DeleteObjects);

    const auto copying = [&](const std::string& action, const char* help)
    {
        Command copy;
        copy.name = "object." + action;
        copy.help = help;
        copy.arguments = { selection };
        copy.changesData = action == "duplicate";
        RegisterEditorCommand(copy, [action](EditorCommandContext& context, const CommandArguments& arguments)
            { return CopyObjects(context, arguments, action); });
    };
    copying("duplicate", "Copies objects next to themselves, children included.");
    copying("copy", "Copies objects, as Ctrl+C does.");
    copying("cut", "Cuts objects, as Ctrl+X does: pasting moves them.");

    command = {};
    command.name = "object.paste";
    command.help = "Pastes the copied objects next to the original, or under another object.";
    command.arguments = { { "parent", ArgumentType::String, "the object to paste under", false, true },
        { "root", ArgumentType::Boolean, "paste at the top level" } };
    command.changesData = true;
    RegisterEditorCommand(command, PasteObjects);

    command = {};
    command.name = "object.move";
    command.help = "Puts objects under another one, or before or after it in the Hierarchy.";
    command.aliases = { "object.reparent", "object.reorder" };
    command.arguments = { objects, { "into", ArgumentType::String, "the new parent" },
        { "before", ArgumentType::String, "the object to put them before" },
        { "after", ArgumentType::String, "the object to put them after" },
        { "root", ArgumentType::Boolean, "move to the top level" } };
    command.examples = { "object move Lamp --into Room", "object move Lamp --before Table" };
    command.changesData = true;
    RegisterEditorCommand(command, MoveObjects);

    command = {};
    command.name = "object.rename";
    command.help = "Renames an object.";
    command.arguments = { object, { "name", ArgumentType::String, "the new name", true, true } };
    command.changesData = true;
    RegisterEditorCommand(command, [](EditorCommandContext& context, const CommandArguments& arguments) -> CommandOutcome
    {
        const Target target(context, arguments, "object");
        if (!target.Ok()) return CommandResult::Failure(target.error);
        if (arguments.String("name").empty()) return CommandResult::Failure("An object needs a name.", UsageError);
        const std::string before = ObjectPath(*target.First());
        context.state.GetHierarchy()->RenameObject(*target.First(), arguments.String("name"));
        return FinishEdit(context, before + " is now " + ObjectPath(*target.First()), ObjectPaths(target.objects));
    });

    for (const bool enabled : { true, false })
    {
        command = {};
        command.name = enabled ? "object.enable" : "object.disable";
        command.help = enabled ? "Switches objects on." : "Switches objects off: not drawn, not updated.";
        command.arguments = { objects };
        command.changesData = true;
        RegisterEditorCommand(command, [enabled](EditorCommandContext& context, const CommandArguments& arguments)
            -> CommandOutcome
        {
            const Target target(context, arguments.Strings("objects"));
            if (!target.Ok()) return CommandResult::Failure(target.error);
            context.state.GetHierarchy()->SetObjectsEnabled(target.objects, enabled);
            return FinishEdit(context, (enabled ? "Enabled " : "Disabled ") + ListNames(target.objects),
                ObjectPaths(target.objects));
        });
    }

    command = {};
    command.name = "object.select";
    command.help = "Selects objects in the Hierarchy and the Scene View; without any, clears the selection.";
    command.arguments = { { "objects", ArgumentType::String, "paths, names or #ids", false, true, true } };
    RegisterEditorCommand(command, SelectObjects);

    command = {};
    command.name = "object.selection";
    command.help = "The selected objects.";
    RegisterEditorCommand(command, [](EditorCommandContext& context, const CommandArguments&) -> CommandOutcome
    {
        const Target target(context, {});
        if (!target.Ok()) return CommandResult::Failure(target.error);
        const auto& selected = context.state.GetHierarchy()->GetSelectedObjects();
        std::string text;
        for (const Object* object : selected) text += ObjectPath(*object) + "\n";
        return CommandResult::Success(text.empty() ? "Nothing is selected." : text, ObjectPaths(selected));
    });
}
}
