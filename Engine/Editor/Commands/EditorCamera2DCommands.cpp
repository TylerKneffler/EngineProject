#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Camera/CameraFollow2D.h"
#include "Core/Components/Camera/ParallaxLayer2D.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/State/EditorState.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

// `camera2d status|shake|snap`: the game camera of a 2D scene, its CameraFollow2D and the ParallaxLayer2D objects.
namespace Engine::Editor
{
using namespace Engine::Commands;
using Engine::Components::CameraFollow2D;
using Engine::Components::ParallaxLayer2D;
using Engine::Core::Object;

namespace
{
CameraFollow2D* Follow(EditorCommandContext& context, Object*& camera, std::string& error)
{
    Engine::Scene::Scene* scene = CommandScene(context, error);
    if (!scene) return nullptr;
    Engine::Components::Camera* game = scene->FindGameCamera();
    camera = game ? game->Owner : nullptr;
    if (!camera) { error = "The scene has no active camera."; return nullptr; }
    auto* follow = camera->GetComponent<CameraFollow2D>();
    if (!follow) error = ObjectPath(*camera) + " (the game camera) has no CameraFollow2D.";
    return follow;
}

std::string Pair(double x, double y)
{
    char text[64];
    std::snprintf(text, sizeof(text), "%.3f,%.3f", x, y);
    return text;
}

void CollectLayers(Object& object, std::vector<Object*>& layers)
{
    if (std::find(layers.begin(), layers.end(), &object) != layers.end()) return;
    if (object.GetComponent<ParallaxLayer2D>()) layers.push_back(&object);
    for (Object* child : object.Children) if (child) CollectLayers(*child, layers);
}

CommandOutcome Status(EditorCommandContext& context, const CommandArguments&)
{
    std::string error;
    Engine::Scene::Scene* scene = CommandScene(context, error);
    if (!scene) return CommandResult::Failure(error);
    Engine::Components::Camera* game = scene->FindGameCamera();
    if (!game || !game->Owner) return CommandResult::Failure("The scene has no active camera.");
    Object& camera = *game->Owner;
    const auto& transform = camera.transform;
    char angle[32];
    std::snprintf(angle, sizeof(angle), "%g", std::round(glm::degrees(transform.rotation.z) * 1000.f) / 1000.f);
    std::string text = ObjectPath(camera) + ": position " + Pair(transform.position.x, transform.position.y) + ", angle " +
        angle + " deg, " + (scene->IsMode2D() ? "2D scene" : "3D scene (the 2D components still move it)") + "\n";
    JsonValue data = JsonValue::MakeObject();
    data.Set("position", JsonValue(Pair(transform.position.x, transform.position.y)));
    data.Set("angle", JsonValue(glm::degrees(transform.rotation.z)));
    if (const auto* follow = camera.GetComponent<CameraFollow2D>())
    {
        text += "  CameraFollow2D: " + (follow->target.IsAssigned() ? "follows " + follow->target.objectName : std::string("no target")) +
            ", " + follow->Describe() + "\n";
        data.Set("shakeLeft", JsonValue(follow->GetShakeLeft()));
    }
    std::vector<Object*> layers;
    for (const auto& object : scene->GetObjects()) if (object) CollectLayers(*object, layers);
    JsonValue list = JsonValue::MakeArray();
    for (Object* layer : layers)
    {
        text += "  layer " + ObjectPath(*layer) + ": at " + Pair(layer->transform.position.x, layer->transform.position.y) + ", " +
            layer->GetComponent<ParallaxLayer2D>()->Describe() + "\n";
        list.Push(JsonValue(Pair(layer->transform.position.x, layer->transform.position.y)));
    }
    data.Set("layers", std::move(list));
    return CommandResult::Success(text, std::move(data));
}

CommandOutcome ShakeCamera(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::string error;
    Object* camera = nullptr;
    CameraFollow2D* follow = Follow(context, camera, error);
    if (!follow) return CommandResult::Failure(error);
    const float strength = float(arguments.Number("strength", 0.3));
    const float seconds = float(arguments.Number("seconds", 0.5));
    if (strength <= 0.f || seconds <= 0.f) return CommandResult::Failure("Strength and seconds are above 0.", UsageError);
    follow->Shake(strength, seconds);
    char text[160];
    std::snprintf(text, sizeof(text), "%s shakes %g units for %g s", ObjectPath(*camera).c_str(), strength, seconds);
    if (ConsoleView* console = context.state.GetConsole()) console->AddLog(ConsoleView::Level::Info, std::string("[Camera2D] ") + text);
    return CommandResult::Success(text);
}

CommandOutcome Snap(EditorCommandContext& context, const CommandArguments&)
{
    std::string error;
    Object* camera = nullptr;
    CameraFollow2D* follow = Follow(context, camera, error);
    if (!follow) return CommandResult::Failure(error);
    follow->SnapToTarget();
    return CommandResult::Success(ObjectPath(*camera) + " moves to its target at the next frame");
}
}

void RegisterCamera2DCommands()
{
    Command command;
    command.name = "camera2d.status";
    command.help = "The game camera of the scene: position and angle, its CameraFollow2D (target, focus, shake left) and "
        "every ParallaxLayer2D with where it is and started.";
    command.examples = { "camera2d status" };
    RegisterEditorCommand(command, Status);

    command = {};
    command.name = "camera2d.shake";
    command.help = "Shakes the game camera's CameraFollow2D (in play), as CameraFollow2D::Shake.";
    command.arguments = { { "strength", ArgumentType::Number, "world units at the start (default 0.3)", false, true },
        { "seconds", ArgumentType::Number, "how long it fades over (default 0.5)", false, true } };
    command.examples = { "camera2d shake 0.5 1" };
    RegisterEditorCommand(command, ShakeCamera);

    command = {};
    command.name = "camera2d.snap";
    command.help = "Moves the game camera's CameraFollow2D straight to its target at the next frame (no smoothing).";
    command.examples = { "camera2d snap" };
    RegisterEditorCommand(command, Snap);
}
}
