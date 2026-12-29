#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Core/Components/Camera/Camera.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Core/View/EditorViewportSettings.h"
#include "Editor/Core/View/Views/PropertiesView.h"
#include "Editor/Core/View/Views/Scene/SceneCameraController.h"
#include "Editor/Core/View/Views/Scene/ScenePlacementAndPicking.h"
#include "Editor/Core/View/Views/SceneView.h"
#include "Editor/State/EditorState.h"
#include "Editor/State/EditorViewState.h"

#include <algorithm>

namespace Engine::Editor
{
using namespace Engine::Commands;
using Engine::Components::Camera;
using Engine::Core::Object;

namespace
{
struct Tool { const char* name; EditorTransformTool tool; };
constexpr Tool Tools[]{ { "hand", EditorTransformTool::Hand }, { "move", EditorTransformTool::Translate },
    { "rotate", EditorTransformTool::Rotate }, { "scale", EditorTransformTool::Scale } };

// The toolbar's "Scene View visuals".
struct Visual { const char* name; const char* help; bool (*visible)(); void (*setVisible)(bool); };
constexpr Visual Visuals[]{
    { "bones", "bones of every rig", EditorViewportSettings::AreBonesVisible, EditorViewportSettings::SetBonesVisible },
    { "control-rigs", "controls of the selected character", EditorViewportSettings::AreControlRigsVisible, EditorViewportSettings::SetControlRigsVisible },
    { "colliders", "colliders", EditorViewportSettings::AreCollidersVisible, EditorViewportSettings::SetCollidersVisible },
    { "normals", "mesh normals", EditorViewportSettings::AreMeshNormalsVisible, EditorViewportSettings::SetMeshNormalsVisible },
    { "bounds", "bounds of every object", EditorViewportSettings::AreBoundsVisible, EditorViewportSettings::SetBoundsVisible },
    { "lights", "ranges and cones of every light", EditorViewportSettings::AreLightVolumesVisible,
        EditorViewportSettings::SetLightVolumesVisible },
    { "cameras", "frustums of every camera", EditorViewportSettings::AreCameraFrustumsVisible,
        EditorViewportSettings::SetCameraFrustumsVisible },
    { "impostors", "a blue outline round every impostor", EditorViewportSettings::AreImpostorBordersVisible,
        EditorViewportSettings::SetImpostorBordersVisible },
    { "game-performance", "draw as the game camera does: far trees and impostors, hidden things skipped",
        EditorViewportSettings::IsGamePerformanceOn, EditorViewportSettings::SetGamePerformance } };

// "lod-levels" for "LOD levels", as it is typed.
std::string TypedName(const char* name)
{
    std::string typed = Lower(name);
    std::replace(typed.begin(), typed.end(), ' ', '-');
    return typed;
}

JsonValue Rounded(const glm::dvec3& value) { return Vector(glm::round(value * 1e4) / 1e4); }

struct Target
{
    Engine::Scene::Scene* scene = nullptr;
    SceneView* view = nullptr;
    Camera* camera = nullptr;       // the Scene View's
    std::string error;

    explicit Target(const EditorCommandContext& context)
    {
        view = CommandSceneView(context, error);
        if (!view) return;
        scene = view->GetScene();
        camera = scene->editorCamera.GetComponent<Camera>();
        if (!camera) error = "The Scene View has no camera.";
    }
    bool Ok() const { return error.empty(); }
};

CommandResult Describe(const Target& target, const std::string& title = {})
{
    JsonValue data = JsonValue::MakeObject();
    const Camera::Pose pose = target.camera->GetWorldPose();
    data.Set("eye", Rounded(pose.eye));
    data.Set("target", Rounded(pose.target));
    data.Set("up", Rounded(glm::dvec3(pose.up)));
    if (target.scene->IsMode2D())
    {
        data.Set("orthographicSize", JsonValue(target.camera->orthographicSize));
        data.Set("pixelPerfect", JsonValue(target.camera->pixelPerfect));
        if (target.camera->pixelPerfect) data.Set("pixelsPerUnit", JsonValue(target.camera->pixelsPerUnit));
    }
    else data.Set("fov", JsonValue(target.camera->fov));
    data.Set("width", JsonValue(static_cast<int>(target.view->GetWidth())));
    data.Set("height", JsonValue(static_cast<int>(target.view->GetHeight())));
    for (const Tool& tool : Tools)
        if (tool.tool == target.view->GetTransformTool()) data.Set("tool", JsonValue(tool.name));
    if (target.view->IsDecalToolEnabled()) data.Set("tool", JsonValue("decal"));
    data.Set("mode", JsonValue(TypedName(SceneView::RenderModeNames[target.view->GetSceneRenderMode()])));
    data.Set("flyStep", JsonValue(EditorViewportSettings::GetFlyStep()));
    data.Set("grid", JsonValue(target.scene->settings.showGrid));
    for (const Visual& visual : Visuals) data.Set(visual.name, JsonValue(visual.visible()));
    const Object* selected = EditorViewState::For(*target.scene).selectedObject;
    data.Set("selected", JsonValue(selected ? ObjectPath(*selected) : std::string()));
    data = Tidy(data);
    std::string text = title;
    for (size_t index = 0; index < data.ObjectSize(); ++index)
    {
        const std::string value = ValueText(data.ObjectValue(index));
        text += (text.empty() ? "" : "\n") + data.ObjectKey(index) + " = " + (value.empty() ? "(none)" : value);
    }
    return CommandResult::Success(text, std::move(data));
}

CommandOutcome SetCamera(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    Camera::Pose pose = target.camera->GetWorldPose();
    const auto read = [&](const char* name, glm::dvec3& value)
    { return !arguments.Has(name) || ParseVector(arguments.String(name), value); };
    const glm::dvec3 offset = pose.target - pose.eye;
    glm::dvec3 up = pose.up, move(0.);
    if (!read("eye", pose.eye) || !read("target", pose.target) || !read("up", up) || !read("move", move))
        return CommandResult::Failure("--eye, --target, --up and --move need three numbers: 0,2,-5.", UsageError);
    // Only the eye: look the same way from there.
    if (arguments.Has("eye") && !arguments.Has("target")) pose.target = pose.eye + offset;
    if (glm::length(pose.target - pose.eye) < 1e-4)
        return CommandResult::Failure("The eye and the target are at the same place.", UsageError);
    if (glm::length(up) < 1e-4) return CommandResult::Failure("--up must not be zero.", UsageError);
    const double fov = arguments.Number("fov", target.camera->fov), size = arguments.Number("size", 1.);
    if (fov < 1. || fov > 179.) return CommandResult::Failure("--fov must be 1 to 179 degrees.", UsageError);
    if (size <= 0.) return CommandResult::Failure("--size must be above 0.", UsageError);
    if (arguments.Has("size") && !target.scene->IsMode2D())
        return CommandResult::Failure("--size is for 2D scenes; a 3D view has --fov.", UsageError);
    if ((arguments.Has("pixel-perfect") || arguments.Has("pixels-per-unit")) && !target.scene->IsMode2D())
        return CommandResult::Failure("--pixel-perfect is for 2D scenes.", UsageError);
    if (arguments.Has("pixels-per-unit") && arguments.Number("pixels-per-unit") < .01)
        return CommandResult::Failure("--pixels-per-unit must be 0.01 or more.", UsageError);
    // x to the right, y up, z forward, as the view is now.
    const glm::dvec3 forward = glm::normalize(pose.target - pose.eye);
    glm::dvec3 right = glm::cross(glm::normalize(up), forward);
    if (glm::length(right) < 1e-4) right = { 1., 0., 0. };
    right = glm::normalize(right);
    const glm::dvec3 moved = right * move.x + glm::cross(forward, right) * move.y + forward * move.z;
    pose.eye += moved;
    pose.target += moved;
    pose.up = glm::vec3(glm::normalize(up));
    EditorViewState::For(*target.scene).StopCameraFollow();
    target.camera->SetWorldPose(pose);
    target.camera->fov = static_cast<float>(fov);
    if (arguments.Has("size")) target.camera->orthographicSize = static_cast<float>(size);
    if (arguments.Has("pixel-perfect") || arguments.Has("pixels-per-unit"))
        SceneCameraController::SetPixelPerfect(*target.scene,
            arguments.Has("pixel-perfect") ? arguments.Flag("pixel-perfect") : target.camera->pixelPerfect,
            static_cast<float>(arguments.Number("pixels-per-unit", 0.)));
    if (arguments.Has("direction"))
    {
        // Where the camera stands, around the target.
        const std::string side = arguments.String("direction");
        SceneCameraController::SnapToDirection(*target.scene, side == "front" ? glm::vec3(0.f, 0.f, -1.f)
            : side == "back" ? glm::vec3(0.f, 0.f, 1.f) : side == "left" ? glm::vec3(-1.f, 0.f, 0.f)
            : side == "right" ? glm::vec3(1.f, 0.f, 0.f) : side == "top" ? glm::vec3(0.f, 1.f, 0.f)
            : side == "bottom" ? glm::vec3(0.f, -1.f, 0.f) : glm::vec3(1.f, .8f, -1.f));
    }
    return Describe(target, "Moved the Scene View.");
}

CommandOutcome Fly(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const double step = arguments.Number("step", EditorViewportSettings::GetFlyStep());
    if (step < .001 || step > 1000.) return CommandResult::Failure("--step must be 0.001 to 1000 metres.", UsageError);
    EditorViewportSettings::SetFlyStep(static_cast<float>(step));
    const std::string each = NumberText(EditorViewportSettings::GetFlyStep()) + " m for each step of the wheel with Alt held.";
    const double steps = arguments.Number("steps", 0.);
    if (steps == 0.) return Describe(target, "The camera flies " + each);
    SceneCameraController::Fly(*target.scene, static_cast<float>(steps));
    return Describe(target, target.scene->IsMode2D() ? "Zoomed the 2D view by " + NumberText(steps) + " steps."
        : "Flew " + NumberText(steps) + " steps, " + each);
}

CommandOutcome ListViewpoints(EditorCommandContext& context, const CommandArguments&)
{
    const Target target(context);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const Camera* game = target.scene->FindGameCamera();
    std::string text;
    JsonValue cameras = JsonValue::MakeArray();
    for (const auto& object : target.scene->GetObjects())
    {
        const auto* camera = object ? object->GetComponent<Camera>() : nullptr;
        if (!camera) continue;
        const Camera::Pose pose = camera->GetWorldPose();
        const char* role = camera == game ? "game camera" : camera->active ? "active" : "viewpoint";
        JsonValue item = JsonValue::MakeObject();
        item.Set("object", JsonValue(ObjectPath(*object)));
        item.Set("role", JsonValue(role));
        item.Set("eye", Rounded(pose.eye));
        item.Set("target", Rounded(pose.target));
        text += ObjectPath(*object) + "  (" + role + ")  eye " + ValueText(item["eye"]) + "\n";
        cameras.Push(std::move(item));
    }
    JsonValue data = JsonValue::MakeObject();
    data.Set("viewpoints", std::move(cameras));
    return CommandResult::Success(text.empty() ? "The scene has no cameras; an object with a Camera component is one." : text,
        std::move(data));
}

// The camera of the object the command names; error is set when there is none.
Camera* NamedCamera(const Target& target, const CommandArguments& arguments, std::string& error)
{
    Object* object = FindObject(*target.scene, arguments.String("object"), error);
    if (!object) return nullptr;
    auto* camera = object->GetComponent<Camera>();
    if (!camera) error = ObjectPath(*object) + " has no Camera. 'engine view viewpoints' lists the scene's.";
    return camera;
}

CommandOutcome GoToViewpoint(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    std::string error;
    const Camera* camera = NamedCamera(target, arguments, error);
    if (!camera) return CommandResult::Failure(error);
    SceneCameraController::MoveToViewpoint(*target.scene, *camera);
    return Describe(target, "The Scene View is at " + ObjectPath(*camera->Owner) + ".");
}

CommandOutcome StoreViewpoint(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    std::string error;
    Camera* camera = NamedCamera(target, arguments, error);
    if (!camera) return CommandResult::Failure(error);
    camera->SetWorldPose(target.camera->GetWorldPose());
    camera->MarkConfigurationDirty();
    using Engine::Components::Transform;
    if (auto* properties = context.state.GetProperties())
        properties->NotifyTransformEdited(*camera->Owner,
            static_cast<uint8_t>(Transform::EditorPosition | Transform::EditorRotation));
    return FinishEdit(context, ObjectPath(*camera->Owner) + " now has the Scene View's eye and direction.");
}

CommandOutcome Focus(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    EditorViewState& state = EditorViewState::For(*target.scene);
    Object* object = state.selectedObject;
    std::string error;
    if (arguments.Has("object")) object = FindObject(*target.scene, arguments.String("object"), error);
    if (!error.empty()) return CommandResult::Failure(error);
    if (!object) return CommandResult::Failure("Nothing is selected. Name an object.", UsageError);
    state.FocusCamera(object);
    if (!arguments.Flag("follow")) state.StopCameraFollow();
    return Describe(target, "The Scene View frames " + ObjectPath(*object) + ".");
}

CommandOutcome Pick(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const double width = arguments.Integer("width", static_cast<int>(target.view->GetWidth())),
        height = arguments.Integer("height", static_cast<int>(target.view->GetHeight()));
    const double x = arguments.Number("x"), y = arguments.Number("y");
    if (x < 0. || y < 0. || x >= width || y >= height)
        return CommandResult::Failure("The pixel is outside the image, " + NumberText(width) + "x" + NumberText(height) +
            ". Give the size of the image you read it from with --width and --height.", UsageError);
    ShowPointer(context, *target.view, static_cast<float>((x + .5) / width), static_cast<float>((y + .5) / height), false, true);
    uint64_t placement = 0;
    Object* object = ScenePlacementAndPicking::PickObjectInViewport(*target.scene,
        { static_cast<float>(x) + .5f, static_cast<float>(y) + .5f },
        { static_cast<float>(width), static_cast<float>(height) }, arguments.Flag("mesh"), &placement);
    JsonValue data = JsonValue::MakeObject();
    data.Set("object", JsonValue(object ? ObjectPath(*object) : std::string()));
    if (!object) return CommandResult::Success("Nothing there.", std::move(data));
    if (placement) data.Set("placement", JsonValue(std::to_string(placement)));
    const bool select = arguments.Flag("select");
    std::string note = placement ? ", placed object " + std::to_string(placement) : "";
    if (select)
    {
        // As a click: one placement's own handle, not the layer that draws it.
        bool loadedCell = false;
        object = ScenePlacementAndPicking::SelectableObject(*target.scene, object, placement, &loadedCell);
        if (!object) return CommandResult::Failure("The picked object's record is gone; its terrain cell may be loading. Try again.");
        context.state.SelectObject(object);
        data.Set("object", JsonValue(ObjectPath(*object)));
        data.Set("loadedCell", JsonValue(loadedCell));
        note += std::string("  (selected") + (loadedCell ? "; loaded its terrain cell)" : ")");
    }
    return CommandResult::Success(ObjectPath(*object) + note, std::move(data));
}

CommandOutcome SetTool(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    for (const Tool& tool : Tools)
        if (arguments.String("tool") == tool.name) target.view->SetTransformTool(tool.tool);
    if (arguments.String("tool") == "decal")
    {
        if (target.view->GetEditMode() != SceneEditMode::Object)
            return CommandResult::Failure("The decal tool needs the Object edit mode.");
        target.view->SetDecalToolEnabled(true);
    }
    return CommandResult::Success("The " + arguments.String("tool") + " tool is active.");
}

CommandOutcome SetDisplay(EditorCommandContext& context, const CommandArguments& arguments)
{
    const Target target(context);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    if (arguments.Has("mode"))
        for (size_t mode = 0; mode < SceneView::RenderModeNames.size(); ++mode)
            if (arguments.String("mode") == TypedName(SceneView::RenderModeNames[mode]))
                target.view->SetSceneRenderMode(static_cast<int>(mode));
    if (arguments.Has("grid")) target.scene->settings.showGrid = arguments.Flag("grid");
    for (const Visual& visual : Visuals)
        if (arguments.Has(visual.name)) visual.setVisible(arguments.Flag(visual.name));
    EditorViewportSettings::Apply(*target.scene);
    return Describe(target);
}

CommandOutcome SetSnap(EditorCommandContext&, const CommandArguments& arguments)
{
    auto snap = EditorViewportSettings::GetSnap();
    for (const char* name : { "move", "rotate", "scale" })
        if (arguments.Has(name) && arguments.Number(name) <= 0.)
            return CommandResult::Failure(std::string("--") + name + " must be above 0.", UsageError);
    snap.move = static_cast<float>(arguments.Number("move", snap.move));
    snap.rotate = static_cast<float>(arguments.Number("rotate", snap.rotate));
    snap.scale = static_cast<float>(arguments.Number("scale", snap.scale));
    if (arguments.Has("state")) snap.enabled = arguments.String("state") == "on";
    EditorViewportSettings::SetSnap(snap);
    const auto& now = EditorViewportSettings::GetSnap();
    JsonValue data = JsonValue::MakeObject();
    data.Set("enabled", JsonValue(now.enabled));
    data.Set("move", JsonValue(now.move));
    data.Set("rotate", JsonValue(now.rotate));
    data.Set("scale", JsonValue(now.scale));
    return CommandResult::Success(std::string("Snapping is ") + (now.enabled ? "on" : "off") + ": " + NumberText(now.move) + " m, " +
        NumberText(now.rotate) + " degrees, scale " + NumberText(now.scale), Tidy(data));
}
}

void RegisterViewCommands()
{
    Command command;
    command.name = "view.get";
    command.help = "Shows the Scene View's camera, size, tool and display options.";
    command.aliases = { "view" };
    command.needsWindow = true;
    RegisterEditorCommand(command, [](EditorCommandContext& context, const CommandArguments&) -> CommandOutcome
    {
        const Target target(context);
        return target.Ok() ? Describe(target) : CommandResult::Failure(target.error);
    });

    command = {};
    command.name = "view.camera";
    command.help = "Moves the Scene View's camera; what is not given stays.";
    command.arguments = {
        { "eye", ArgumentType::String, "where it stands: 0,2,-5" },
        { "target", ArgumentType::String, "what it looks at" },
        { "up", ArgumentType::String, "the up direction (0,1,0)" },
        { "move", ArgumentType::String, "a step right, up and forward, as the view is turned" },
        { "direction", ArgumentType::String, "look at the target from this side", false, false, false,
            { "front", "back", "left", "right", "top", "bottom", "corner" } },
        { "fov", ArgumentType::Number, "the vertical field of view in degrees" },
        { "size", ArgumentType::Number, "half the visible height of a 2D view" },
        { "pixel-perfect", ArgumentType::Boolean, "2D: whole screen pixels for each image pixel, as the game camera draws" },
        { "pixels-per-unit", ArgumentType::Number, "2D Pixel Perfect: image pixels in a world unit (default: the game camera's)" } };
    command.examples = { "view camera --eye 0,2,-5 --target 0,1,0", "view camera --direction top", "view camera --move 0,0,2" };
    command.changesData = command.needsWindow = true;
    RegisterEditorCommand(command, SetCamera);

    command = {};
    command.name = "view.fly";
    command.help = "Flies the Scene View's camera straight ahead as Alt and the mouse wheel do, the same distance for every step. "
        "Without steps, shows or sets that distance.";
    command.arguments = { { "steps", ArgumentType::Number, "steps of the wheel; negative flies back", false, true },
        { "step", ArgumentType::Number, "metres for each step, kept for the mouse too" } };
    command.examples = { "view fly 10", "view fly --steps -5", "view fly --step 0.5" };
    command.changesData = command.needsWindow = true;
    RegisterEditorCommand(command, Fly);

    command = {};
    command.name = "view.viewpoints";
    command.help = "Lists the scene's cameras, which are its saved viewpoints.";
    command.needsWindow = true;
    RegisterEditorCommand(command, ListViewpoints);

    command = {};
    command.name = "view.viewpoint";
    command.help = "Moves the Scene View to a scene camera.";
    command.arguments = { ObjectArgument() };
    command.examples = { "view viewpoint Vista" };
    command.changesData = command.needsWindow = true;
    RegisterEditorCommand(command, GoToViewpoint);

    command = {};
    command.name = "view.viewpoint-set";
    command.help = "Gives a scene camera the Scene View's eye and direction.";
    command.arguments = { ObjectArgument() };
    command.examples = { "view viewpoint-set Vista" };
    command.changesData = command.needsWindow = true;
    RegisterEditorCommand(command, StoreViewpoint);

    command = {};
    command.name = "view.focus";
    command.help = "Frames an object, or the selected one, in the Scene View.";
    command.arguments = { ObjectArgument(false),
        { "follow", ArgumentType::Boolean, "keep following it when it moves, as the editor's button does" } };
    command.examples = { "view focus Player" };
    command.changesData = command.needsWindow = true;
    RegisterEditorCommand(command, Focus);

    command = {};
    command.name = "view.pick";
    command.help = "Names the object at a pixel of the Scene View.";
    command.arguments = {
        { "x", ArgumentType::Number, "pixels from the left", true, true },
        { "y", ArgumentType::Number, "pixels from the top", true, true },
        { "width", ArgumentType::Integer, "the width of the image the pixel is from (the view's)" },
        { "height", ArgumentType::Integer, "its height" },
        { "mesh", ArgumentType::Boolean, "name the mesh's own object, not the model it is a part of" },
        { "select", ArgumentType::Boolean, "also select it" } };
    command.examples = { "view pick 640 360", "view pick 900 200 --width 1920 --height 1080 --select" };
    command.needsWindow = true;
    RegisterEditorCommand(command, Pick);

    command = {};
    command.name = "view.tool";
    command.help = "Chooses the Scene View's tool: a transform handle, or painting decals ('decal place' adds one by position).";
    command.arguments = { { "tool", ArgumentType::String, "which one", true, true, false, { "hand", "move", "rotate", "scale", "decal" } } };
    command.changesData = command.needsWindow = true;
    RegisterEditorCommand(command, SetTool);

    command = {};
    command.name = "view.snap";
    command.help = "Shows or sets the steps the object handles move in. 'object set' is exact without them.";
    command.arguments = { { "state", ArgumentType::String, "on or off", false, true, false, { "on", "off" } },
        { "move", ArgumentType::Number, "metres" }, { "rotate", ArgumentType::Number, "degrees" },
        { "scale", ArgumentType::Number, "change of the scale" } };
    command.examples = { "view snap on --move 0.5 --rotate 45" };
    command.changesData = true;
    RegisterEditorCommand(command, SetSnap);

    command = {};
    command.name = "view.display";
    command.help = "Sets what the Scene View draws; what is not given stays. Captures show it too.";
    CommandArgument mode{ "mode", ArgumentType::String, "the render mode" };
    for (const char* name : SceneView::RenderModeNames) mode.choices.push_back(TypedName(name));
    command.arguments = { mode, { "grid", ArgumentType::Boolean, "the grid; saved with the scene" } };
    for (const Visual& visual : Visuals) command.arguments.push_back({ visual.name, ArgumentType::Boolean, visual.help });
    command.examples = { "view display --mode wireframe", "view display --no-grid --colliders" };
    command.changesData = command.needsWindow = true;
    RegisterEditorCommand(command, SetDisplay);
}
}
