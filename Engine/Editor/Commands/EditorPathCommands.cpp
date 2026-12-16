#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Path/SplineGround.h"
#include "Core/Components/Path/SplinePath.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Core/DecalPlacement.h"
#include "Editor/Core/EditorExtensions.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/Core/View/Views/HierarchyView.h"
#include "Editor/Core/View/Views/PropertiesView.h"
#include "Editor/Core/View/Views/Scene/ScenePlacementAndPicking.h"
#include "Editor/Core/View/Views/Scene/SceneSplineTool.h"
#include "Editor/Core/View/Views/SceneView.h"
#include "Editor/State/EditorState.h"
#include "Editor/State/EditorViewState.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

// Paths (SplinePath and its points) and decals: what the Scene View's path and
// decal tools do with the mouse, from points.
namespace Engine::Editor
{
using namespace Engine::Commands;
using Engine::Core::Object;

namespace
{
JsonValue Rounded(const glm::dvec3& value) { return Vector(glm::round(value * 1e3) / 1e3); }

struct Target
{
    Engine::Scene::Scene* scene = nullptr;
    SplinePath* path = nullptr;
    std::vector<Object*> points;
    std::string error;

    Target(const EditorCommandContext& context, const std::string& name)
    {
        scene = CommandScene(context, error);
        if (!scene) return;
        Object* object = name.empty() ? EditorViewState::For(*scene).selectedObject : FindObject(*scene, name, error);
        if (!error.empty()) return;
        path = SceneSplineTool::TargetPath(object);
        if (!path) error = object ? ObjectPath(*object) + " has no SplinePath." : "Name an object with a SplinePath.";
        else points = path->GetControlPointObjects();
    }
    bool Ok() const { return error.empty(); }
    Object& Owner() const { return *path->Owner; }
    // A point by its number in 'path get'. Null with the reason in error.
    Object* Point(int number)
    {
        if (number >= 1 && number <= static_cast<int>(points.size())) return points[static_cast<size_t>(number - 1)];
        error = ObjectPath(Owner()) + " has " + Counted(points.size(), "point") + ", numbered from 1; there is no " +
            std::to_string(number) + ".";
        return nullptr;
    }
    // "x,z" on the path's ground and groundOffset above it, or "x,y,z".
    bool Position(const std::string& text, glm::dvec3& position)
    {
        if (ParseVector(text, position)) return true;
        const char* start = text.c_str();
        char* end = nullptr;
        const double x = std::strtod(start, &end);
        const char* second = end + 1;
        const bool comma = end != start && *end == ',';
        const double z = comma ? std::strtod(second, &end) : 0.;
        if (!comma || end == second || *end || !std::isfinite(x) || !std::isfinite(z))
        {
            error = "'" + text + "' is not a point. Write x,z for the ground there, or x,y,z.";
            return false;
        }
        const auto ground = Engine::Path::SceneGround(*scene, path->groundObjectName);
        const auto height = ground ? ground(x, z) : std::nullopt;
        if (!height)
        {
            error = "There is no ground at " + text + ". Give the height too: x,y,z.";
            return false;
        }
        position = { x, *height + path->groundOffset, z };
        return true;
    }
};

JsonValue Describe(const Target& target)
{
    JsonValue points = JsonValue::MakeArray();
    for (const Object* point : target.points) points.Push(Rounded(point->transform.GetWorldPositionD()));
    JsonValue data = JsonValue::MakeObject();
    data.Set("object", JsonValue(ObjectPath(target.Owner())));
    data.Set("points", std::move(points));
    data.Set("length", Tidy(JsonValue(std::round(target.path->GetLength() * 100.) / 100.)));
    data.Set("closed", JsonValue(target.path->closed));
    return data;
}

CommandOutcome Finish(EditorCommandContext& context, Target& target, std::string text)
{
    target.points = target.path->GetControlPointObjects();
    if (auto* properties = context.state.GetProperties()) properties->NotifyEdited(target.Owner());
    if (auto* console = context.state.GetConsole()) console->AddLog(ConsoleView::Level::Info, "[Path] " + text);
    return FinishEdit(context, std::move(text), Describe(target));
}

CommandOutcome Get(EditorCommandContext& context, const CommandArguments& arguments)
{
    if (!arguments.Has("path"))
    {
        std::string error, text;
        auto* scene = CommandScene(context, error);
        if (!scene) return CommandResult::Failure(error);
        JsonValue paths = JsonValue::MakeArray();
        for (const auto* path : scene->GetComponents<SplinePath>())
        {
            if (!path || !path->Owner) continue;
            JsonValue item = JsonValue::MakeObject();
            item.Set("object", JsonValue(ObjectPath(*path->Owner)));
            item.Set("points", JsonValue(static_cast<int>(path->GetControlPointCount())));
            item.Set("length", Tidy(JsonValue(std::round(path->GetLength() * 100.) / 100.)));
            text += ObjectPath(*path->Owner) + "    " + Counted(path->GetControlPointCount(), "point") + ", " +
                ValueText(item["length"]) + " m\n";
            paths.Push(std::move(item));
        }
        JsonValue data = JsonValue::MakeObject();
        data.Set("paths", std::move(paths));
        return CommandResult::Success(text.empty() ? "The scene has no paths." : text, std::move(data));
    }
    const Target target(context, arguments.String("path"));
    if (!target.Ok()) return CommandResult::Failure(target.error);
    JsonValue data = Describe(target);
    std::string text = ObjectPath(target.Owner()) + "  " + ValueText(data["length"]) + " m" + (target.path->closed ? ", closed" : "");
    for (size_t index = 0; index < target.points.size(); ++index)
        text += "\n" + std::to_string(index + 1) + "  " + target.points[index]->name + "  " +
            ValueText(Rounded(target.points[index]->transform.GetWorldPositionD()));
    return CommandResult::Success(text, std::move(data));
}

CommandOutcome Add(EditorCommandContext& context, const CommandArguments& arguments)
{
    Target target(context, arguments.String("path"));
    if (!target.Ok()) return CommandResult::Failure(target.error);
    if (arguments.Has("before") && arguments.Flag("nearest"))
        return CommandResult::Failure("Give --before or --nearest, not both.", UsageError);
    size_t index = target.points.size();
    if (arguments.Has("before"))
    {
        if (!target.Point(arguments.Integer("before"))) return CommandResult::Failure(target.error, UsageError);
        index = static_cast<size_t>(arguments.Integer("before") - 1);
    }
    std::vector<glm::dvec3> positions;
    for (const auto& text : arguments.Strings("points"))
    {
        glm::dvec3 position;
        if (!target.Position(text, position)) return CommandResult::Failure(target.error, UsageError);
        positions.push_back(position);
    }
    const bool append = !arguments.Has("before") && !arguments.Flag("nearest");
    const IPathJoints* joints = append && arguments.Flag("join") ? EditorExtensions::FindPathJoints(*target.path) : nullptr;
    if (append && arguments.Flag("join") && !joints)
        return CommandResult::Failure("--join is for paths a project joins (roads, say); this is a plain path.", UsageError);
    for (size_t at = 0; at < positions.size(); ++at)
    {
        glm::dvec3 position = positions[at];
        // The last one may land on another path's end, as a click does.
        if (joints && at + 1 == positions.size())
        {
            glm::dvec3 ground = position - glm::dvec3(0., target.path->groundOffset, 0.);
            if (joints->SnapEnd(*target.scene, *target.path, ground))
                position = ground + glm::dvec3(0., target.path->groundOffset, 0.);
        }
        if (!target.path->InsertControlPoint(arguments.Flag("nearest") ? target.path->NearestInsertIndex(position) : index + at, position))
            return CommandResult::Failure("The path is not in a scene.");
    }
    return Finish(context, target, "Added " + Counted(positions.size(), "point") + " to " + ObjectPath(target.Owner()));
}

CommandOutcome Move(EditorCommandContext& context, const CommandArguments& arguments)
{
    Target target(context, arguments.String("path"));
    if (!target.Ok()) return CommandResult::Failure(target.error);
    Object* point = target.Point(arguments.Integer("point"));
    glm::dvec3 position;
    if (!point || !target.Position(arguments.String("position"), position)) return CommandResult::Failure(target.error, UsageError);
    // Ends of other paths joined to it come along, as when it is dragged.
    const IPathJoints* joints = EditorExtensions::FindPathJoints(*target.path);
    const auto attachments = joints ? joints->FindAttachments(*target.scene, *target.path, *point)
        : std::vector<IPathJoints::Attachment>{};
    SplinePath::SetPointWorldPosition(*point, position);
    if (!attachments.empty()) joints->MoveAttachments(*target.scene, *target.path, attachments, position);
    return Finish(context, target, "Moved point " + std::to_string(arguments.Integer("point")) + " of " +
        ObjectPath(target.Owner()) + " to " + ValueText(Rounded(position)) +
        (attachments.empty() ? "" : ", with " + Counted(attachments.size(), "joined end")));
}

CommandOutcome Remove(EditorCommandContext& context, const CommandArguments& arguments)
{
    Target target(context, arguments.String("path"));
    if (!target.Ok()) return CommandResult::Failure(target.error);
    std::vector<Object*> points;
    for (const auto& text : arguments.Strings("points"))
    {
        char* end = nullptr;
        const long number = std::strtol(text.c_str(), &end, 10);
        Object* point = end != text.c_str() && !*end ? target.Point(static_cast<int>(number)) : nullptr;
        if (!point) return CommandResult::Failure(target.error.empty() ? "'" + text + "' is not a point's number." : target.error, UsageError);
        if (const Object* root = point->GetPrefabInstanceRoot(); root && root != point)
            return CommandResult::Failure("The path belongs to the prefab instance " + ObjectPath(*root) +
                ". Run 'engine prefab unpack' on it first, or edit the prefab.");
        if (std::find(points.begin(), points.end(), point) == points.end()) points.push_back(point);
    }
    context.state.GetHierarchy()->DeleteObjects(points);
    return Finish(context, target, "Removed " + Counted(points.size(), "point") + " from " + ObjectPath(target.Owner()));
}

CommandOutcome Resample(EditorCommandContext& context, const CommandArguments& arguments)
{
    Target target(context, arguments.String("path"));
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const double spacing = arguments.Number("spacing", target.path->resampleSpacing),
        tolerance = arguments.Number("tolerance", target.path->resampleTolerance);
    if (spacing < .25 || tolerance < 0.) return CommandResult::Failure("--spacing is 0.25 or more, --tolerance 0 or more.", UsageError);
    if (target.points.size() < 2) return CommandResult::Failure("The path needs two points or more.");
    target.path->resampleSpacing = static_cast<float>(spacing);
    target.path->resampleTolerance = static_cast<float>(tolerance);
    const auto result = target.path->RunAction("Resample Points");
    if (result.failed) return CommandResult::Failure(result.message);
    return Finish(context, target, ObjectPath(target.Owner()) + ": " + result.message);
}

CommandOutcome FollowGround(EditorCommandContext& context, const CommandArguments& arguments)
{
    Target target(context, arguments.String("path"));
    if (!target.Ok()) return CommandResult::Failure(target.error);
    auto& path = *target.path;
    const float offset = path.groundOffset, window = path.followGroundWindow;
    const bool highest = path.followGroundHighest;
    path.groundOffset = static_cast<float>(arguments.Number("offset", offset));
    path.followGroundWindow = static_cast<float>(std::max(0., arguments.Number("window", window)));
    if (arguments.Has("highest")) path.followGroundHighest = arguments.Flag("highest");
    const size_t moved = path.FollowGround();
    if (!moved && offset == path.groundOffset && window == path.followGroundWindow && highest == path.followGroundHighest)
        return CommandResult::Success("No point moved: they are on the ground already, or there is none below them.", Describe(target));
    return Finish(context, target, "Moved " + Counted(moved, "point") + " of " + ObjectPath(target.Owner()) + " onto the ground");
}

CommandOutcome Join(EditorCommandContext& context, const CommandArguments& arguments)
{
    Target target(context, arguments.String("path"));
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const IPathJoints* joints = EditorExtensions::FindPathJoints(*target.path);
    if (!joints) return CommandResult::Failure("Only paths a project joins (roads, say) can become one; this is a plain path.");
    if (target.points.size() < 2) return CommandResult::Failure("The path needs two points.");
    std::string reason;
    const Object* end = arguments.String("end", "last") == "first" ? target.points.front() : target.points.back();
    const auto join = joints->FindEndJoin(*target.scene, *target.path, *end, &reason);
    if (!join.other) return CommandResult::Failure(reason.empty() ? "No other path ends at that point. 'engine path move' it there." : reason);
    const std::string other = ObjectPath(*join.other);
    if (!joints->Join(*target.scene, *target.path, join)) return CommandResult::Failure("Could not join it with " + other + ".");
    return Finish(context, target, "Joined " + other + " into " + ObjectPath(target.Owner()));
}

// ---- Decals -----------------------------------------------------------------
CommandOutcome Place(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::string error;
    SceneView* view = nullptr;
    auto* scene = CommandScene(context, error);
    if (!scene) return CommandResult::Failure(error);
    if (arguments.Has("position") == arguments.Has("pixel"))
        return CommandResult::Failure("Where? Give --position (with --normal), or a --pixel of the Scene View.", UsageError);
    DecalBrush brush;
    brush.image = ResolveAsset(context, arguments.String("image"), arguments.callerDirectory, error);
    if (brush.image.empty()) return CommandResult::Failure(error);
    brush.image = AssetReference(context, brush.image);
    const auto number = [&](const char* name, float& value) { value = static_cast<float>(arguments.Number(name, value)); };
    const float aspect = std::max(DecalImageAspect(brush.image), 1e-3f);
    number("width", brush.width);
    brush.height = brush.width * aspect;
    if (arguments.Has("height"))
    {
        number("height", brush.height);
        if (!arguments.Has("width")) brush.width = brush.height / aspect;
    }
    number("opacity", brush.opacity);
    number("depth", brush.depth);
    number("offset", brush.surfaceOffset);
    if (brush.width <= 0.f || brush.height <= 0.f || brush.depth <= 0.f)
        return CommandResult::Failure("--width, --height and --depth must be above 0.", UsageError);
    if (arguments.Has("tint"))
    {
        glm::dvec3 tint;
        if (!ParseVector(arguments.String("tint"), tint)) return CommandResult::Failure("--tint is r,g,b from 0 to 1.", UsageError);
        brush.tint = glm::vec3(tint);
    }
    if (arguments.Has("objects")) brush.onObjects = arguments.Flag("objects");
    if (arguments.Has("terrain")) brush.onTerrain = arguments.Flag("terrain");

    glm::dvec3 position, up(0., 1., 0.);
    glm::vec3 normal(0.f, 1.f, 0.f), forward(0.f, 0.f, 1.f);
    if (arguments.Has("position"))
    {
        if (!ParseVector(arguments.String("position"), position)) return CommandResult::Failure("--position is x,y,z.", UsageError);
        if (arguments.Has("normal") && (!ParseVector(arguments.String("normal"), up) || glm::length(up) < 1e-6))
            return CommandResult::Failure("--normal is the way the surface faces: 0,0,-1.", UsageError);
        normal = glm::vec3(glm::normalize(up));
    }
    else
    {
        view = CommandSceneView(context, error);
        if (!view) return CommandResult::Failure(error);
        const auto pair = [&](const char* name, glm::dvec2& value)
        {
            glm::dvec3 parsed;      // the third number is not used
            if (!ParseVector(arguments.String(name) + ",0", parsed)) return false;
            value = { parsed.x, parsed.y };
            return true;
        };
        glm::dvec2 pixel, size(view->GetWidth(), view->GetHeight());
        if (!pair("pixel", pixel) || (arguments.Has("image-size") && !pair("image-size", size)))
            return CommandResult::Failure("--pixel and --image-size are two numbers: 640,360.", UsageError);
        if (pixel.x < 0. || pixel.y < 0. || pixel.x >= size.x || pixel.y >= size.y)
            return CommandResult::Failure("The pixel is outside the image, " + NumberText(size.x) + "x" + NumberText(size.y) +
                ". --image-size gives the size of the one you read it from.", UsageError);
        ShowPointer(context, *view, static_cast<float>((pixel.x + .5) / size.x), static_cast<float>((pixel.y + .5) / size.y), false, true);
        auto* camera = scene->editorCamera.GetComponent<Engine::Components::Camera>();
        if (!camera || !ScenePlacementAndPicking::FindSurfaceHit(*scene,
                { static_cast<float>(pixel.x) + .5f, static_cast<float>(pixel.y) + .5f },
                { static_cast<float>(size.x), static_cast<float>(size.y) }, position, normal))
            return CommandResult::Failure("There is no surface at that pixel.");
        forward = glm::vec3(glm::inverse(camera->GetViewMatrixD())[2]);
    }
    Object* created = PlaceDecal(*scene, brush, position, normal, forward, static_cast<float>(arguments.Number("turn")));
    context.state.SelectObject(created);
    if (auto* properties = context.state.GetProperties()) properties->NotifyEdited(*created);
    const std::string text = "Placed the decal " + ObjectPath(*created) + " at " + ValueText(Rounded(position));
    if (auto* console = context.state.GetConsole()) console->AddLog(ConsoleView::Level::Info, "[Decal] " + text);
    JsonValue data = JsonValue::MakeObject();
    data.Set("object", JsonValue(ObjectPath(*created)));
    data.Set("position", Rounded(position));
    data.Set("normal", Rounded(glm::dvec3(normal)));
    data.Set("width", Tidy(JsonValue(brush.width)));
    data.Set("height", Tidy(JsonValue(brush.height)));
    return FinishEdit(context, text, std::move(data));
}
}

void RegisterPathCommands()
{
    const CommandArgument path{ "path", ArgumentType::String, "the object with the SplinePath", true, true };
    const std::string pointHelp = "x,z on the ground (the path's groundOffset above it), or x,y,z";

    Command command;
    command.name = "path.get";
    command.help = "Shows a path's points, numbered, or lists the scene's paths.";
    command.arguments = { { "path", ArgumentType::String, "the object with the SplinePath; none lists them all", false, true } };
    RegisterEditorCommand(command, Get);

    command = {};
    command.name = "path.add";
    command.help = "Adds points to a path, at its end unless told otherwise. A path is an object with a SplinePath component (project menus may add more kinds).";
    command.arguments = { path, { "points", ArgumentType::String, pointHelp, true, true, true },
        { "before", ArgumentType::Integer, "put them before this point" },
        { "nearest", ArgumentType::Boolean, "put each into the segment it is nearest to" },
        { "join", ArgumentType::Boolean, "move the last one onto another path's end or line near it (a project's roads)" } };
    command.examples = { "path add Trail 10,20 18,26 30,25", "path add Trail 14,22 --nearest" };
    command.changesData = true;
    RegisterEditorCommand(command, Add);

    command = {};
    command.name = "path.move";
    command.help = "Moves one point of a path; ends of other paths joined to it come along.";
    command.arguments = { path, { "point", ArgumentType::Integer, "its number in 'path get'", true, true },
        { "position", ArgumentType::String, pointHelp, true, true } };
    command.examples = { "path move Trail 3 18,24" };
    command.changesData = true;
    RegisterEditorCommand(command, Move);

    command = {};
    command.name = "path.remove";
    command.help = "Removes points from a path.";
    command.arguments = { path, { "points", ArgumentType::String, "their numbers in 'path get'", true, true, true } };
    command.examples = { "path remove Trail 3 4" };
    command.changesData = true;
    RegisterEditorCommand(command, Remove);

    command = {};
    command.name = "path.resample";
    command.help = "Replaces a path's points with evenly spaced ones along its curve.";
    command.arguments = { path, { "spacing", ArgumentType::Number, "metres between them (the path's setting)" },
        { "tolerance", ArgumentType::Number, "drop points while the shape stays this close, in metres (the path's setting)" } };
    command.changesData = true;
    RegisterEditorCommand(command, Resample);

    command = {};
    command.name = "path.follow-ground";
    command.help = "Puts a path's points on the ground. What is given is kept in the path's settings.";
    command.arguments = { path, { "offset", ArgumentType::Number, "metres above the ground" },
        { "window", ArgumentType::Number, "metres along the path each height looks at; 0 the ground under the point" },
        { "highest", ArgumentType::Boolean, "the highest ground in the window, not the mean" } };
    command.examples = { "path follow-ground Flight --offset 40 --window 200 --highest" };
    command.changesData = true;
    RegisterEditorCommand(command, FollowGround);

    command = {};
    command.name = "path.join";
    command.help = "Makes one path of two whose ends meet, for paths a project joins.";
    command.arguments = { path, { "end", ArgumentType::String, "which end of it (last)", false, false, false, { "first", "last" } } };
    command.changesData = true;
    RegisterEditorCommand(command, Join);

    command = {};
    command.name = "decal.place";
    command.help = "Puts an image on a surface: a wall, a prop or the ground.";
    command.arguments = {
        { "image", ArgumentType::String, "the texture; its alpha cuts the shape", true, true },
        { "position", ArgumentType::String, "a point of the surface: x,y,z" },
        { "normal", ArgumentType::String, "the way the surface faces there (0,1,0)" },
        { "pixel", ArgumentType::String, "or what the Scene View shows at x,y" },
        { "image-size", ArgumentType::String, "the size of the image the pixel is from (the view's): 1920,1080" },
        { "width", ArgumentType::Number, "metres (1.5)" },
        { "height", ArgumentType::Number, "metres (the image's proportions)" },
        { "turn", ArgumentType::Number, "degrees about the normal (0)" },
        { "tint", ArgumentType::String, "r,g,b (1,1,1)" },
        { "opacity", ArgumentType::Number, "0 to 1 (1)" },
        { "depth", ArgumentType::Number, "how deep it reaches, in metres (0.5)" },
        { "offset", ArgumentType::Number, "metres it stands off the surface (0.01)" },
        { "objects", ArgumentType::Boolean, "paint on objects (yes)" },
        { "terrain", ArgumentType::Boolean, "paint on terrain (yes)" } };
    command.examples = { "decal place Textures/poster.png --position 4,1.6,-2 --normal 0,0,-1 --width 0.8",
        "decal place Textures/stain.png --pixel 640,360 --turn 30" };
    command.changesData = true;
    RegisterEditorCommand(command, Place);
}
}
