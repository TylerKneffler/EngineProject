#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Core/Input/InputActions.h"
#include "Core/Input/NativeInputSnapshot.h"
#include "Core/Scene/Scene.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/State/EditorState.h"

#include <cstdio>

// `input actions|devices`: the scene's input actions (setting input.actions) and the controllers.
namespace Engine::Editor
{
using namespace Engine::Commands;

namespace
{
std::string Number(float value)
{
    char text[32];
    std::snprintf(text, sizeof(text), "%.3g", value);
    return text;
}

CommandOutcome Actions(EditorCommandContext& context, const CommandArguments&)
{
    std::string error;
    Engine::Scene::Scene* scene = CommandScene(context, error);
    if (!scene) return CommandResult::Failure(error);
    auto& actions = scene->GetInputActions();
    const bool defaults = scene->settings.input.actions.empty();
    // Outside play nothing has read them yet: parse here so the list and problems show.
    actions.Configure(defaults ? std::string(Engine::Input::InputActions::DefaultActions()) : scene->settings.input.actions);
    std::string text = std::string("Input actions") + (defaults ? " (the defaults: scene setting input.actions is empty)" : "") +
        (scene->HasStarted() ? "" : ", values in play only") + ":\n";
    JsonValue list = JsonValue::MakeArray();
    for (const std::string& name : actions.GetActionNames())
    {
        text += "  " + name + " = " + actions.DescribeBindings(name) + "  [" + Number(actions.Value(name)) +
            (actions.IsDown(name) ? ", down" : "") + "]\n";
        JsonValue entry = JsonValue::MakeObject();
        entry.Set("name", JsonValue(name));
        entry.Set("bindings", JsonValue(actions.DescribeBindings(name)));
        entry.Set("value", JsonValue(actions.Value(name)));
        entry.Set("down", JsonValue(actions.IsDown(name)));
        list.Push(std::move(entry));
    }
    float x = 0.f, y = 0.f;
    if (actions.GetTouch(x, y)) text += "  touch at " + Number(x) + "," + Number(y) + "\n";
    for (const std::string& problem : actions.GetProblems()) text += "  problem: " + problem + "\n";
    JsonValue data = JsonValue::MakeObject();
    data.Set("actions", std::move(list));
    data.Set("problems", JsonValue(static_cast<int>(actions.GetProblems().size())));
    return CommandResult::Success(text, std::move(data));
}

CommandOutcome Devices(EditorCommandContext&, const CommandArguments&)
{
    std::string text;
    JsonValue pads = JsonValue::MakeArray();
    for (int index = 0; index < 4; ++index)
    {
        const Engine::Core::NativeGamepad pad = Engine::Core::ReadNativeGamepad(index);
        if (!pad.connected) continue;
        char line[200];
        std::snprintf(line, sizeof(line), "  Pad%d: buttons 0x%04x, left %.2f,%.2f, right %.2f,%.2f, triggers %.2f %.2f\n", index + 1,
            pad.buttons, pad.leftX, pad.leftY, pad.rightX, pad.rightY, pad.leftTrigger, pad.rightTrigger);
        text += line;
        pads.Push(JsonValue(index + 1));
    }
    text = (text.empty() ? std::string("No controllers connected (XInput; a disconnected slot is asked again after a second).\n")
        : "Controllers:\n" + text);
    JsonValue data = JsonValue::MakeObject();
    data.Set("pads", std::move(pads));
    return CommandResult::Success(text, std::move(data));
}
}

void RegisterInputCommands()
{
    Command command;
    command.name = "input.actions";
    command.help = "The scene's input actions (scene setting input.actions; empty uses the defaults): bindings, value and "
        "whether each is down this tick in play, the first touch, and bindings that could not be read. Set them with "
        "'engine settings set scene.input.actions \"Jump = Space | Pad.A; ...\"' or the scene's Input Actions section.";
    command.examples = { "input actions" };
    RegisterEditorCommand(command, Actions);

    command = {};
    command.name = "input.devices";
    command.help = "The connected game controllers (XInput) with their buttons, sticks and triggers now.";
    command.examples = { "input devices" };
    RegisterEditorCommand(command, Devices);
}
}
