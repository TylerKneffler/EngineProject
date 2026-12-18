#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Core/Components/UI/Canvas.h"
#include "Core/Components/UI/UIButton.h"
#include "Core/Components/UI/UIImage.h"
#include "Core/Components/UI/UIObject.h"
#include "Core/Components/UI/UIScrollView.h"
#include "Core/Components/UI/UISlider.h"
#include "Core/Components/UI/UITextField.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/UI/UIInteraction.h"
#include "Core/Components/Input/PointerTarget.h"
#include "Core/Input/Pointer.h"
#include "Editor/Commands/EditorCommandText.h"

#include <cstdio>

// `gameui status|focus|pointer`: the game's UI widgets (canvases, buttons, sliders, text fields, scroll views), the
// keyboard/gamepad focus, and the pointer over the UI and the scene's PointerTargets.
namespace Engine::Editor
{
using namespace Engine::Commands;
using Engine::Core::Object;

namespace
{
std::string RectText(const Object& object)
{
    auto* layout = object.GetComponent<Engine::Components::UIObject>();
    if (!layout) return "no UIObject";
    const auto& rect = layout->GetComputedRect();
    char text[96];
    std::snprintf(text, sizeof(text), "at %.0f,%.0f size %.0fx%.0f", rect.x, rect.y, rect.width, rect.height);
    return text;
}

CommandOutcome Status(EditorCommandContext& context, const CommandArguments&)
{
    std::string error;
    Engine::Scene::Scene* scene = CommandScene(context, error);
    if (!scene) return CommandResult::Failure(error);
    std::string text = "Game UI: " + Engine::UI::UIFocus::For(*scene).Describe() +
        (scene->HasUiTextInput() ? " (gameplay keys off while typing)" : "");
    for (auto* canvas : scene->GetComponents<Engine::Components::Canvas>())
        if (canvas && canvas->Owner)
            text += "\n  canvas  " + ObjectPath(*canvas->Owner) + ": " + canvas->renderMode +
                (canvas->IsWorld() ? " (scale " + std::to_string(canvas->worldScale) + ")" : "");
    for (auto* button : scene->GetComponents<Engine::Components::UIButton>())
    {
        if (!button || !button->Owner) continue;
        Object& object = *button->Owner;
        std::string kind = "button";
        if (auto* slider = object.GetComponent<Engine::Components::UISlider>()) kind = slider->Describe();
        else if (auto* field = object.GetComponent<Engine::Components::UITextField>()) kind = field->Describe();
        text += "\n  " + ObjectPath(object) + ": " + kind + ", " + RectText(object) +
            (button->IsHovered() ? ", hovered" : "") + (button->IsPressed() ? ", pressed" : "") +
            (button->interactable ? "" : ", not interactable");
    }
    for (auto* view : scene->GetComponents<Engine::Components::UIScrollView>())
        if (view && view->Owner) text += "\n  " + ObjectPath(*view->Owner) + ": " + view->Describe();
    for (auto* slider : scene->GetComponents<Engine::Components::UISlider>())
        if (slider && slider->Owner && !slider->Owner->GetComponent<Engine::Components::UIButton>())
            text += "\n  problem: " + ObjectPath(*slider->Owner) + " has a UISlider but no UIButton (its track)";
    for (auto* field : scene->GetComponents<Engine::Components::UITextField>())
        if (field && field->Owner && !field->Owner->GetComponent<Engine::Components::UIButton>())
            text += "\n  problem: " + ObjectPath(*field->Owner) + " has a UITextField but no UIButton (its box)";
    for (auto* image : scene->GetComponents<Engine::Components::UIImage>())
        if (image && image->Owner && (image->Sliced() || image->sourceWidth > 0.f))
        {
            char line[192];
            std::snprintf(line, sizeof(line), "\n  %s: image%s%s", ObjectPath(*image->Owner).c_str(),
                image->sourceWidth > 0.f ? " (atlas part)" : "", image->Sliced() ? " (9-slice)" : "");
            text += line;
        }
    return CommandResult::Success(text);
}

CommandOutcome Focus(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::string error;
    Engine::Scene::Scene* scene = CommandScene(context, error);
    if (!scene) return CommandResult::Failure(error);
    auto& focus = Engine::UI::UIFocus::For(*scene);
    const std::string name = arguments.String("object");
    if (name.empty() || name == "none")
    {
        focus.SetFocus(nullptr, false);
        return CommandResult::Success("No widget has the focus.");
    }
    Object* object = FindObject(*scene, name, error);
    if (!object) return CommandResult::Failure(error);
    if (!object->GetComponent<Engine::Components::UIButton>())
        return CommandResult::Failure(ObjectPath(*object) + " has no UIButton: only buttons, sliders and text fields take the focus.");
    focus.SetFocus(object, true);
    return CommandResult::Success(focus.Describe());
}
}

static CommandOutcome PointerStatus(EditorCommandContext& context, const CommandArguments&)
{
    std::string error;
    Engine::Scene::Scene* scene = CommandScene(context, error);
    if (!scene) return CommandResult::Failure(error);
    const auto& pointer = Engine::Input::Pointer::For(*scene);
    std::string text = "Pointer: " + pointer.Describe();
    const auto& under = pointer.AllUnder();
    for (size_t index = 0; index < under.size(); ++index)
        text += "\n  under it " + std::to_string(index + 1) + ": " + ObjectPath(*under[index]);
    size_t targets = 0, withoutArea = 0;
    for (auto* target : scene->GetComponents<Engine::Components::PointerTarget>())
    {
        if (!target || !target->Owner) continue;
        ++targets;
        glm::vec2 center, size;
        if (!target->GetArea(center, size)) ++withoutArea;
    }
    text += "\n  " + std::to_string(targets) + " PointerTarget objects";
    if (withoutArea) text += ", " + std::to_string(withoutArea) + " without an area (no Sprite image yet and no Width and Height)";
    return CommandResult::Success(text);
}

void RegisterGameUiCommands()
{
    Command command;
    command.name = "gameui.pointer";
    command.help = "The pointer as the game saw it on its last tick (Engine::Input::Pointer): where it is in the view and "
        "in the world, the UI widget or the PointerTarget objects under it (the one in front first), and the buttons "
        "held, with what they went down on and whether that is a drag. It is read while the game plays.";
    command.examples = { "gameui pointer" };
    RegisterEditorCommand(command, PointerStatus);
    command = {};
    command.name = "gameui.status";
    command.help = "The game's UI: the focus, each canvas (Screen or World), each button, slider and text field with its "
        "value, place and state, the scroll views and what is missing (a slider or text field without its UIButton).";
    command.examples = { "gameui status" };
    RegisterEditorCommand(command, Status);

    command = {};
    command.name = "gameui.focus";
    command.help = "Gives the keyboard/gamepad focus to a button, slider or text field (as arrow keys or the d-pad do), "
        "with its outline; 'none' drops it.";
    command.arguments = { { "object", ArgumentType::String, "the widget's object, or none", true } };
    command.examples = { "gameui focus Menu/Play", "gameui focus none" };
    RegisterEditorCommand(command, Focus);
}
}
