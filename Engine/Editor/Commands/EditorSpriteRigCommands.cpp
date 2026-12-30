#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Core/Components/Animation/ControlRig.h"
#include "Core/Components/Animation/LayeredCharacter.h"
#include "Core/Components/Animation/SpriteRigBuilder.h"
#include "Core/Components/Sprite/Sprite.h"
#include "Core/Components/Sprite/SpriteClip.h"
#include "Core/Components/Sprite/SpriteWarp.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/Core/View/Views/PropertiesView.h"
#include "Editor/Core/View/Views/Scene/SceneControlRigTool.h"
#include "Editor/State/EditorState.h"
#include "Editor/State/EditorViewState.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>

// Control rigs where they stand in the scene, and characters made of drawn layers:
// what the Scene View's control and warp tools do with the mouse.
namespace Engine::Editor
{
using namespace Engine::Commands;
using Engine::Components::ControlRig;
using Engine::Components::SpriteWarp;
using Engine::Core::Object;

namespace
{
Object* FindTarget(const EditorCommandContext& context, const CommandArguments& arguments, std::string& error)
{
    auto* scene = CommandScene(context, error);
    if (!scene) return nullptr;
    const std::string name = arguments.String("object");
    auto* object = name.empty() ? EditorViewState::For(*scene).selectedObject : FindObject(*scene, name, error);
    if (!object && error.empty()) error = "Name an object, or select one.";
    return object;
}

CommandOutcome Finish(EditorCommandContext& context, Object& object, std::string text, JsonValue data = JsonValue::MakeObject())
{
    if (auto* properties = context.state.GetProperties()) properties->NotifyEdited(object);
    if (auto* console = context.state.GetConsole()) console->AddLog(ConsoleView::Level::Info, "[Rig] " + ObjectPath(object) + ": " + text);
    return FinishEdit(context, ObjectPath(object) + ": " + text, std::move(data));
}

CommandOutcome SceneControls(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::string error;
    auto* object = FindTarget(context, arguments, error);
    if (!object) return CommandResult::Failure(error);
    auto* rig = SceneControlRigTool::RigOf(object);
    if (!rig) return CommandResult::Failure(ObjectPath(*object) + " and what it is part of have no ControlRig.");
    ControlRigShapes::Values values;
    if (arguments.Flag("rest")) for (const auto& parameter : rig->parameters) values.emplace_back(parameter.name, 0.f);
    for (const auto& text : arguments.Strings("set"))
    {
        const size_t equals = text.rfind('=');
        const std::string name = text.substr(0, equals), number = equals == std::string::npos ? std::string() : text.substr(equals + 1);
        char* end = nullptr;
        const float value = std::strtof(number.c_str(), &end);
        if (number.empty() || *end || !std::isfinite(value)) return CommandResult::Failure("'" + text + "' is not a parameter and a number, like \"Smile=0.5\".", UsageError);
        const auto found = std::find_if(rig->parameters.begin(), rig->parameters.end(), [&](const auto& parameter) { return Lower(parameter.name) == Lower(name); });
        if (found == rig->parameters.end())
        {
            std::vector<std::string> names;
            for (const auto& parameter : rig->parameters) names.push_back(parameter.name);
            return CommandResult::Failure("No parameter '" + name + "'." + Similar(names, name));
        }
        values.emplace_back(found->name, value);
    }
    if (arguments.Flag("mirror")) ControlRigShapes::WithMirrors(*rig, values);
    const bool changed = SceneControlRigTool::SetValues(*rig, values);
    JsonValue data = JsonValue::MakeObject(), list = JsonValue::MakeObject();
    std::string text;
    for (const auto& parameter : rig->parameters)
    {
        list.Set(parameter.name, Tidy(JsonValue(parameter.value)));
        if (values.empty() || std::any_of(values.begin(), values.end(), [&](const auto& item) { return item.first == parameter.name; }))
            text += "\n" + parameter.name + " = " + ValueText(Tidy(JsonValue(parameter.value))) + "  (" + ValueText(Tidy(JsonValue(parameter.minimum))) + " to " + ValueText(Tidy(JsonValue(parameter.maximum))) + ")";
    }
    data.Set("object", JsonValue(ObjectPath(*rig->Owner))).Set("parameters", std::move(list));
    if (!changed)
        return CommandResult::Success(ObjectPath(*rig->Owner) + (values.empty() ? ": " + Counted(rig->parameters.size(), "parameter") : ": nothing changed") + text, std::move(data));
    return Finish(context, *rig->Owner, "set " + Counted(values.size(), "parameter") + text, std::move(data));
}

CommandOutcome RigLayers(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::string error;
    auto* object = FindTarget(context, arguments, error);
    if (!object) return CommandResult::Failure(error);
    auto* rig = object->GetComponent<ControlRig>();
    if (!rig && arguments.Flag("turn-only")) return CommandResult::Failure(ObjectPath(*object) + " has no ControlRig. Leave out --turn-only to make one.");
    const bool made = !rig;
    if (made) rig = object->AddComponent<ControlRig>();
    auto* look = object->GetComponent<Engine::Components::LayeredCharacter>();
    const bool dressed = !look;
    if (dressed) look = object->AddComponent<Engine::Components::LayeredCharacter>();
    if (arguments.Has("degrees")) look->turnDegrees = std::clamp(static_cast<float>(arguments.Number("degrees")), 1.f, 80.f);
    if (arguments.Has("roundness")) look->turnRoundness = std::clamp(static_cast<float>(arguments.Number("roundness")), 0.f, 1.f);
    const auto takeBack = [&]
    {
        auto* properties = context.state.GetProperties();
        if (dressed && properties) properties->RemoveComponent(*object, *look);
        if (made && properties) properties->RemoveComponent(*object, *rig);
    };
    std::string grouped;
    if (arguments.Flag("head"))
    {
        const auto head = Engine::Components::SpriteRigBuilder::GroupHead(*rig);
        if (!head.found)
        {
            takeBack();
            return CommandResult::Failure(ObjectPath(*object) + ": " + head.message);
        }
        grouped = head.message + " ";
    }
    const auto result = arguments.Flag("turn-only") ? Engine::Components::SpriteRigBuilder::RebuildTurn(*rig) : Engine::Components::SpriteRigBuilder::Build(*rig);
    if (!result.found)
    {
        takeBack();
        return CommandResult::Failure(ObjectPath(*object) + ": " + result.message);
    }
    return Finish(context, *object, grouped + result.message);
}

// "inside Eye White L", or how many masks one in another.
std::string ClipText(const Engine::Components::Sprite& sprite)
{
    if (!sprite.clipTo.IsAssigned()) return "not clipped";
    const auto clip = Engine::Components::SpriteClip::Of(sprite);
    if (!clip) return "clipped to " + sprite.clipTo.objectName + ", which is not there: shown whole";
    size_t shapes = 0;
    for (const auto* mask : clip->masks.back()) shapes += mask->Owner && mask->Owner->IsEnabledInHierarchy();
    std::string text = (clip->inverted ? "outside " : "inside ") + ObjectPath(*const_cast<Object*>(clip->target));
    if (clip->masks.size() > 1) text += ", itself inside " + Counted(clip->masks.size() - 1, "more mask");
    return shapes ? text : text + ", which has no sprite that is switched on, so " + (clip->inverted ? "it is shown whole" : "nothing is shown");
}

CommandOutcome Clip(EditorCommandContext& context, const CommandArguments& arguments)
{
    using Engine::Components::Sprite;
    std::string error;
    auto* object = FindTarget(context, arguments, error);
    if (!object) return CommandResult::Failure(error);
    if (arguments.Has("to") && arguments.Flag("none")) return CommandResult::Failure("Choose --to or --none.", UsageError);
    const bool edits = arguments.Has("to") || arguments.Flag("none") || arguments.Has("inverted");
    std::vector<Sprite*> sprites;
    if (edits && !arguments.Flag("below")) { if (auto* sprite = object->GetComponent<Sprite>()) sprites.push_back(sprite); }
    else sprites = object->GetComponentsInChildren<Sprite>();
    if (sprites.empty())
        return CommandResult::Failure(ObjectPath(*object) + (edits && !arguments.Flag("below") ? " has no Sprite. --below clips the ones below it." : " and what is below it have no Sprite."));
    Object* mask = nullptr;
    if (arguments.Has("to"))
    {
        mask = FindObject(*object->GetScene(), arguments.String("to"), error);
        if (!mask) return CommandResult::Failure(error);
        if (mask->GetComponentsInChildren<Sprite>().empty()) return CommandResult::Failure(ObjectPath(*mask) + " and what is below it have no Sprite to clip to.");
        if (mask == object && !arguments.Flag("below")) return CommandResult::Failure("A sprite cannot be clipped to itself.");
    }
    size_t changed = 0;
    if (edits)
        for (auto* sprite : sprites)
        {
            if (mask && sprite->Owner == mask) continue;
            if (mask || arguments.Flag("none")) sprite->SetClip(mask, arguments.Has("inverted") ? arguments.Flag("inverted") : sprite->clipInverted);
            else if (!sprite->clipTo.IsAssigned()) return CommandResult::Failure(ObjectPath(*sprite->Owner) + " is not clipped. --to names its mask.");
            else { sprite->clipInverted = arguments.Flag("inverted"); sprite->MarkConfigurationDirty(); }
            ++changed;
        }
    std::string text;
    JsonValue data = JsonValue::MakeObject(), list = JsonValue::MakeArray();
    for (const auto* sprite : sprites)
    {
        if (!edits && sprites.size() > 1 && !sprite->clipTo.IsAssigned()) continue;
        text += "\n" + ObjectPath(*sprite->Owner) + ": " + ClipText(*sprite);
        JsonValue item = JsonValue::MakeObject();
        item.Set("object", JsonValue(ObjectPath(*sprite->Owner))).Set("to", JsonValue(sprite->clipTo.objectName)).Set("inverted", JsonValue(sprite->clipInverted));
        list.Push(std::move(item));
    }
    data.Set("sprites", std::move(list));
    if (!edits) return CommandResult::Success(text.empty() ? "None of the " + Counted(sprites.size(), "sprite") + " is clipped." : text.substr(1), std::move(data));
    return Finish(context, *object, (mask ? "clipped " : arguments.Flag("none") ? "unclipped " : "changed ") + Counted(changed, "sprite") + text, std::move(data));
}

CommandOutcome Warp(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::string error;
    auto* object = FindTarget(context, arguments, error);
    if (!object) return CommandResult::Failure(error);
    if (!object->GetComponent<Engine::Components::Sprite>()) return CommandResult::Failure(ObjectPath(*object) + " has no Sprite to bend.");
    const std::string shapeName = arguments.String("shape");
    const auto pair = [&](const char* argument, glm::vec2& value)
    {
        const std::string text = arguments.String(argument);
        char* end = nullptr;
        value.x = std::strtof(text.c_str(), &end);
        if (end == text.c_str() || *end != ',') { error = "--" + std::string(argument) + " takes two numbers, like 2,3."; return false; }
        const char* second = end + 1;
        value.y = std::strtof(second, &end);
        if (end == second || *end || !std::isfinite(value.x) || !std::isfinite(value.y)) { error = "--" + std::string(argument) + " takes two numbers, like 2,3."; return false; }
        return true;
    };
    glm::vec2 grid {}, point {}, offset {};
    if ((arguments.Has("grid") && !pair("grid", grid)) || (arguments.Has("point") && !pair("point", point)) || (arguments.Has("offset") && !pair("offset", offset)))
        return CommandResult::Failure(error, UsageError);
    if (arguments.Has("point") != arguments.Has("offset") || (shapeName.empty() && (arguments.Has("point") || arguments.Has("weight") || arguments.Flag("remove"))))
        return CommandResult::Failure("Name a shape, and give --point and --offset together.", UsageError);
    auto* warp = object->GetComponent<SpriteWarp>();
    const bool edits = arguments.Has("grid") || !shapeName.empty();
    if (!warp && !edits) return CommandResult::Failure(ObjectPath(*object) + " has no SpriteWarp. --grid 4,4 or a shape's name makes one.");
    if (warp && arguments.Flag("remove") && !warp->FindShape(shapeName)) return CommandResult::Failure(ObjectPath(*object) + " has no shape '" + shapeName + "'.");
    const glm::ivec2 cells = arguments.Has("grid") ? glm::ivec2(glm::clamp(grid, 1.f, static_cast<float>(SpriteWarp::MaximumCells)))
        : warp ? glm::ivec2(warp->columns, warp->rows) : glm::ivec2(4);
    if (arguments.Has("point") && (point.x < 0.f || point.y < 0.f || point.x > static_cast<float>(cells.x) || point.y > static_cast<float>(cells.y)))
        return CommandResult::Failure("The grid has points 0,0 (bottom left) to " + std::to_string(cells.x) + "," + std::to_string(cells.y) + ".", UsageError);
    std::string done;
    if (!warp) { warp = object->AddComponent<SpriteWarp>(); done = "added a warp"; }
    warp->SetGrid(cells.x, cells.y);
    if (arguments.Flag("remove"))
    {
        warp->shapes.erase(std::remove_if(warp->shapes.begin(), warp->shapes.end(), [&](const auto& shape) { return shape.name == shapeName; }), warp->shapes.end());
        warp->MarkConfigurationDirty();
        done = "removed the shape " + shapeName;
    }
    else if (!shapeName.empty())
    {
        auto* shape = warp->FindShape(shapeName);
        if (!shape) { shape = &warp->SetShape(shapeName, {}); done = "added the shape " + shapeName; }
        if (arguments.Has("point"))
        {
            shape->offsets[static_cast<size_t>(static_cast<int>(point.y) * (warp->columns + 1) + static_cast<int>(point.x))] = offset;
            done = "moved a point of " + shapeName;
        }
        if (arguments.Has("weight")) { shape->weight = static_cast<float>(arguments.Number("weight")); done = "set the weight of " + shapeName; }
        warp->MarkConfigurationDirty();
    }
    else if (done.empty()) done = "set the grid";
    std::string text = std::to_string(warp->columns) + " x " + std::to_string(warp->rows) + " cells";
    JsonValue data = JsonValue::MakeObject(), shapes = JsonValue::MakeArray();
    for (const auto& shape : warp->shapes)
    {
        float furthest = 0.f;
        for (const auto& moved : shape.offsets) furthest = std::max(furthest, glm::length(moved));
        text += "\n" + shape.name + "  weight " + ValueText(Tidy(JsonValue(shape.weight))) + ", moves up to " + std::to_string(static_cast<int>(std::round(furthest * 100.f))) + "% of the sprite";
        JsonValue item = JsonValue::MakeObject(), offsets = JsonValue::MakeArray();
        for (const auto& moved : shape.offsets) offsets.Push(JsonValue::MakeArray().Push(Tidy(JsonValue(moved.x))).Push(Tidy(JsonValue(moved.y))));
        item.Set("name", JsonValue(shape.name)).Set("weight", Tidy(JsonValue(shape.weight))).Set("offsets", std::move(offsets));
        shapes.Push(std::move(item));
    }
    data.Set("columns", JsonValue(warp->columns)).Set("rows", JsonValue(warp->rows)).Set("shapes", std::move(shapes));
    if (!edits) return CommandResult::Success(ObjectPath(*object) + ": " + text, std::move(data));
    return Finish(context, *object, done + "; " + text, std::move(data));
}
}

void RegisterSpriteRigCommands()
{
    const CommandArgument object{ "object", ArgumentType::String, "the object (the selected one)", false, true };
    Command command;
    command.name = "animation.scene-controls";
    command.help = "A control rig where it stands in the scene: lists its parameters' own values, or sets them. The scene saves them; clips play over them.";
    command.arguments = { object, { "set", ArgumentType::String, "\"<parameter>=<value>\", once for each", false, true, true },
        { "mirror", ArgumentType::Boolean, "the other side too" }, { "rest", ArgumentType::Boolean, "every parameter back to 0 first" } };
    command.examples = { "animation scene-controls Hero", "animation scene-controls Hero \"Smile L=0.6\" --mirror", "animation scene-controls Hero --rest" };
    command.changesData = true;
    RegisterEditorCommand(command, SceneControls);

    command = {};
    command.name = "sprite.rig";
    command.help = "Rigs a character made of Sprites below an object, named by what they show (Face, Eye L, Pupil L, Brow L, Mouth, Hair Front, Hair Back, Body): "
        "bones, Sprite Warps and a board that turns the head. Keeps what is there.";
    command.arguments = { object, { "degrees", ArgumentType::Number, "the head turns this far to each side (30)" },
        { "roundness", ArgumentType::Number, "0: like a card, 1: like a ball (0.6)" },
        { "head", ArgumentType::Boolean, "first put the parts of the head below an object named Head, for a control that tilts it" },
        { "turn-only", ArgumentType::Boolean, "only make the turning head's shapes again, after a part moved or its depth changed" } };
    command.examples = { "sprite rig Hero --head", "sprite rig Hero --degrees 25 --turn-only" };
    command.changesData = true;
    RegisterEditorCommand(command, RigLayers);

    command = {};
    command.name = "sprite.clip";
    command.help = "Clipping masks: shows a sprite only inside another object's sprites, like a pupil inside the white of an eye. Without options it lists what is clipped, "
        "with all below the object.";
    command.arguments = { object, { "to", ArgumentType::String, "the mask: an object with a Sprite, or with several below it" },
        { "inverted", ArgumentType::Boolean, "show it only outside of the mask (--no-inverted: inside)" }, { "none", ArgumentType::Boolean, "show it whole again" },
        { "below", ArgumentType::Boolean, "all sprites below the object too" } };
    command.examples = { "sprite clip \"Pupil L\" --to \"Eye White L\"", "sprite clip \"Inside Mouth\" --below --to \"Mouth Opening\"", "sprite clip Hero", "sprite clip \"Pupil L\" --none" };
    command.changesData = true;
    RegisterEditorCommand(command, Clip);

    command = {};
    command.name = "sprite.warp";
    command.help = "The Sprite Warp of a sprite: its grid and shapes. A shape's name adds or changes that shape.";
    command.arguments = { object, { "shape", ArgumentType::String, "a shape", false, true },
        { "grid", ArgumentType::String, "columns,rows; shapes keep their form" }, { "point", ArgumentType::String, "column,row of a point, from 0,0 at the bottom left" },
        { "offset", ArgumentType::String, "x,y: how far the shape moves that point, in fractions of the sprite's size" },
        { "weight", ArgumentType::Number, "the shape's own weight" }, { "remove", ArgumentType::Boolean, "remove the shape" } };
    command.examples = { "sprite warp Cape", "sprite warp Cape Sway --point 4,0 --offset 0.2,0", "sprite warp Cape Sway --weight 1" };
    command.changesData = true;
    RegisterEditorCommand(command, Warp);
}
}
