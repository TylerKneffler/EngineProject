#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Core/Components/Physics2D/Collider2D.h"
#include "Core/Components/Physics2D/Joint2D.h"
#include "Core/Components/Physics2D/CharacterController2D.h"
#include "Core/Components/Physics2D/RigidBody2D.h"
#include "Core/Physics2D/Physics2D.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/State/EditorState.h"

#include <cstdio>
#include <sstream>

namespace Engine::Editor
{
using namespace Engine::Commands;
using Engine::Components::Collider2D;
using Engine::Components::RigidBody2D;
using Engine::Core::Object;

namespace
{
void Log(EditorCommandContext& context, ConsoleView::Level level, const std::string& text)
{
    if (ConsoleView* console = context.state.GetConsole()) console->AddLog(level, "[Physics2D] " + text);
}

std::string Number(double value)
{
    char text[32];
    std::snprintf(text, sizeof(text), "%.3g", value);
    return text;
}

std::string Pair(const glm::vec2& value)
{
    char text[64];
    std::snprintf(text, sizeof(text), "%.3f,%.3f", value.x, value.y);
    return text;
}

bool ParsePair(const std::string& text, glm::vec2& value)
{
    char comma = 0;
    std::istringstream stream(text);
    return static_cast<bool>(stream >> value.x >> comma >> value.y) && comma == ',';
}

CommandOutcome Status(EditorCommandContext& context, const CommandArguments&)
{
    std::string error;
    Engine::Scene::Scene* scene = CommandScene(context, error);
    if (!scene) return CommandResult::Failure(error);
    const auto& settings = scene->settings.physics2D;
    const Engine::Physics2D::Stats stats = scene->GetPhysics2D().GetStats();
    const size_t bodyComponents = scene->GetComponents<RigidBody2D>().size();
    const size_t colliderComponents = scene->GetComponents<Collider2D>().size();
    std::string text = "2D physics: gravity " + Pair({ settings.gravityX, settings.gravityY }) + ", " +
        Number(settings.rate) + " steps a second, " + std::to_string(settings.subSteps) + " sub-steps (scene settings, "
        "'engine settings set scene.physics2D.gravityY -20')\n";
    text += "Scene: " + std::to_string(bodyComponents) + " RigidBody2D, " + std::to_string(colliderComponents) + " Collider2D\n";
    if (!stats.running)
        text += "World: not running (it starts with play, at the first step with 2D bodies or colliders)";
    else
        text += "World: " + std::to_string(stats.bodies) + " bodies (" + std::to_string(stats.dynamicBodies) + " dynamic, " +
            std::to_string(stats.kinematicBodies) + " kinematic, " + std::to_string(stats.staticBodies) + " static; " +
            std::to_string(stats.awakeBodies) + " awake), " + std::to_string(stats.shapes) + " shapes, " +
            std::to_string(stats.contacts) + " contacts; " + std::to_string(stats.steps) + " steps, last frame " +
            std::to_string(stats.lastSubsteps) + " in " + Number(stats.lastStepMilliseconds) + " ms; colliders rebuilt " +
            std::to_string(stats.rebuilt) + " times";
    JsonValue data = JsonValue::MakeObject();
    data.Set("running", JsonValue(stats.running));
    data.Set("bodies", JsonValue(static_cast<double>(stats.bodies)));
    data.Set("dynamicBodies", JsonValue(static_cast<double>(stats.dynamicBodies)));
    data.Set("awakeBodies", JsonValue(static_cast<double>(stats.awakeBodies)));
    data.Set("shapes", JsonValue(static_cast<double>(stats.shapes)));
    data.Set("contacts", JsonValue(static_cast<double>(stats.contacts)));
    data.Set("steps", JsonValue(static_cast<double>(stats.steps)));
    data.Set("rebuilt", JsonValue(static_cast<double>(stats.rebuilt)));
    data.Set("rigidBodyComponents", JsonValue(static_cast<double>(bodyComponents)));
    data.Set("colliderComponents", JsonValue(static_cast<double>(colliderComponents)));
    return CommandResult::Success(text, std::move(data));
}

CommandOutcome Get(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::string error;
    Engine::Scene::Scene* scene = CommandScene(context, error);
    Object* object = scene ? FindObject(*scene, arguments.String("object"), error) : nullptr;
    if (!object) return CommandResult::Failure(error);
    const auto& world = scene->GetPhysics2D();
    JsonValue data = JsonValue::MakeObject();
    std::string text = ObjectPath(*object) + ": position " + Pair(glm::vec2(object->transform.GetWorldMatrix()[3])) + "\n";
    data.Set("position", JsonValue(Pair(glm::vec2(object->transform.GetWorldMatrix()[3]))));
    if (const auto* body = object->GetComponent<RigidBody2D>())
    {
        const bool live = world.BodyOf(*body) != 0;
        text += "  RigidBody2D " + body->bodyType + (live ? "" : " (no body yet: play starts it)") + ", velocity " +
            Pair(body->GetVelocity()) + ", angular " + Number(body->GetAngularVelocity()) + ", mass " +
            Number(body->GetMass()) + (live ? (body->IsAwake() ? ", awake" : ", asleep") : "") + "\n";
        data.Set("bodyType", JsonValue(body->bodyType));
        data.Set("live", JsonValue(live));
        data.Set("velocity", JsonValue(Pair(body->GetVelocity())));
        data.Set("mass", JsonValue(body->GetMass()));
        data.Set("awake", JsonValue(body->IsAwake()));
    }
    else if (const auto* parentBody = object->GetComponentInParent<RigidBody2D>(false))
        text += "  part of the RigidBody2D on " + ObjectPath(*parentBody->Owner) + "\n";
    JsonValue colliders = JsonValue::MakeArray();
    for (const auto* component : object->Components)
        if (const auto* collider = dynamic_cast<const Collider2D*>(component))
        {
            text += "  Collider2D " + collider->shape + (collider->isTrigger ? " (trigger)" : "") + ", " +
                std::to_string(world.ShapeCount(*collider)) + " shapes in the world";
            if (const std::string note = world.ColliderNote(*collider); !note.empty()) text += "; it " + note;
            text += "\n";
            JsonValue entry = JsonValue::MakeObject();
            entry.Set("shape", JsonValue(collider->shape));
            entry.Set("shapes", JsonValue(static_cast<double>(world.ShapeCount(*collider))));
            entry.Set("note", JsonValue(world.ColliderNote(*collider)));
            std::string touching;
            for (const Collider2D* other : world.GetTouching(*collider))
                touching += (touching.empty() ? "" : ", ") + (other->Owner ? ObjectPath(*other->Owner) : std::string("?"));
            if (!touching.empty()) text += "    touching " + touching + "\n";
            entry.Set("touching", JsonValue(touching));
            colliders.Push(std::move(entry));
        }
    for (const auto* component : object->Components)
        if (const auto* joint = dynamic_cast<const Engine::Components::Joint2D*>(component))
        {
            const std::string target = joint->connectedBody.IsAssigned() ? joint->connectedBody.objectName : std::string("the world");
            text += "  Joint2D " + joint->jointType + " to " + target;
            if (const std::string note = world.JointNote(*joint); !note.empty()) text += "; it " + note;
            else if (world.IsRunning())
                text += ", angle " + Number(glm::degrees(joint->GetAngle())) + " degrees, force " + Pair(joint->GetForce());
            text += "\n";
        }
    if (const auto* controller = object->GetComponent<Engine::Components::CharacterController2D>())
    {
        text += "  CharacterController2D: " + controller->DescribeState() + "\n";
        data.Set("grounded", JsonValue(controller->IsGrounded()));
    }
    const size_t colliderCount = colliders.ArraySize();
    data.Set("colliders", std::move(colliders));
    if (!object->GetComponent<RigidBody2D>() && colliderCount == 0 && text.find("part of") == std::string::npos)
        text += "  no RigidBody2D or Collider2D ('engine component add " + ObjectPath(*object) + " Collider2D')\n";
    return CommandResult::Success(text, std::move(data));
}

std::string Names(const std::vector<Collider2D*>& colliders, JsonValue& list)
{
    std::string text;
    for (const Collider2D* collider : colliders)
    {
        const std::string name = collider->Owner ? ObjectPath(*collider->Owner) : std::string("?");
        text += (text.empty() ? "" : ", ") + name + " (" + collider->shape + ")";
        list.Push(JsonValue(name));
    }
    return text;
}

CommandOutcome Ray(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::string error;
    Engine::Scene::Scene* scene = CommandScene(context, error);
    if (!scene) return CommandResult::Failure(error);
    glm::vec2 origin(0.f), direction(0.f);
    if (!ParsePair(arguments.String("from"), origin) || !ParsePair(arguments.String("direction"), direction))
        return CommandResult::Failure("from and direction are x,y.", UsageError);
    const float distance = static_cast<float>(arguments.Number("distance", 100.0));
    const auto& world = scene->GetPhysics2D();
    if (!world.IsRunning()) return CommandResult::Failure("The 2D world is not running: 'engine play start' starts it.");
    const auto hits = world.RaycastAll(origin, direction, distance);
    std::string text = std::to_string(hits.size()) + " hits from " + Pair(origin) + " toward " + Pair(direction) + "\n";
    JsonValue list = JsonValue::MakeArray();
    for (const auto& hit : hits)
    {
        const std::string name = hit.object ? ObjectPath(*hit.object) : std::string("?");
        text += "  " + name + " at " + Pair(hit.point) + ", normal " + Pair(hit.normal) + ", distance " +
            Number(hit.distance) + "\n";
        JsonValue entry = JsonValue::MakeObject();
        entry.Set("object", JsonValue(name));
        entry.Set("point", JsonValue(Pair(hit.point)));
        entry.Set("normal", JsonValue(Pair(hit.normal)));
        entry.Set("distance", JsonValue(hit.distance));
        list.Push(std::move(entry));
    }
    JsonValue data = JsonValue::MakeObject();
    data.Set("hits", std::move(list));
    return CommandResult::Success(text, std::move(data));
}

CommandOutcome Overlap(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::string error;
    Engine::Scene::Scene* scene = CommandScene(context, error);
    if (!scene) return CommandResult::Failure(error);
    glm::vec2 point(0.f), size(0.f);
    if (!ParsePair(arguments.String("at"), point)) return CommandResult::Failure("at is x,y.", UsageError);
    const auto& world = scene->GetPhysics2D();
    if (!world.IsRunning()) return CommandResult::Failure("The 2D world is not running: 'engine play start' starts it.");
    std::vector<Collider2D*> found;
    std::string what;
    if (arguments.Has("box"))
    {
        if (!ParsePair(arguments.String("box"), size)) return CommandResult::Failure("--box is width,height.", UsageError);
        found = world.OverlapBox(point, size, static_cast<float>(arguments.Number("angle", 0.0)) * 0.0174533f);
        what = "the box " + Pair(size) + " at " + Pair(point);
    }
    else if (arguments.Has("radius"))
    {
        found = world.OverlapCircle(point, static_cast<float>(arguments.Number("radius", 0.5)));
        what = "the circle of radius " + Number(arguments.Number("radius", 0.5)) + " at " + Pair(point);
    }
    else
    {
        found = world.OverlapPoint(point);
        what = "the point " + Pair(point);
    }
    JsonValue list = JsonValue::MakeArray();
    const std::string names = Names(found, list);
    JsonValue data = JsonValue::MakeObject();
    data.Set("colliders", std::move(list));
    return CommandResult::Success(std::to_string(found.size()) + " colliders in " + what + (names.empty() ? "" : ": " + names),
        std::move(data));
}

CommandOutcome Events(EditorCommandContext& context, const CommandArguments&)
{
    std::string error;
    Engine::Scene::Scene* scene = CommandScene(context, error);
    if (!scene) return CommandResult::Failure(error);
    const auto events = scene->GetPhysics2D().RecentEvents();
    std::string text = events.empty() ? "No 2D collision or trigger events yet." : "The last " + std::to_string(events.size()) +
        " 2D enter and exit events:\n";
    JsonValue list = JsonValue::MakeArray();
    for (const std::string& event : events)
    {
        text += "  " + event + "\n";
        list.Push(JsonValue(event));
    }
    JsonValue data = JsonValue::MakeObject();
    data.Set("events", std::move(list));
    return CommandResult::Success(text, std::move(data));
}

CommandOutcome Push(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::string error;
    Engine::Scene::Scene* scene = CommandScene(context, error);
    Object* object = scene ? FindObject(*scene, arguments.String("object"), error) : nullptr;
    if (!object) return CommandResult::Failure(error);
    auto* body = object->GetComponent<RigidBody2D>();
    if (!body) return CommandResult::Failure(ObjectPath(*object) + " has no RigidBody2D.");
    glm::vec2 value(0.f);
    std::string what;
    if (arguments.Has("velocity"))
    {
        if (!ParsePair(arguments.String("velocity"), value)) return CommandResult::Failure("--velocity is x,y.", UsageError);
        body->SetVelocity(value);
        what = "velocity " + Pair(value);
    }
    if (arguments.Has("impulse"))
    {
        if (!ParsePair(arguments.String("impulse"), value)) return CommandResult::Failure("--impulse is x,y.", UsageError);
        body->AddImpulse(value);
        what += (what.empty() ? "" : ", ") + std::string("impulse ") + Pair(value);
    }
    if (what.empty()) return CommandResult::Failure("Give --velocity x,y or --impulse x,y.", UsageError);
    const bool live = scene->GetPhysics2D().BodyOf(*body) != 0;
    const std::string text = ObjectPath(*object) + ": " + what + (live ? "" : " (applied at the body's first step in play)");
    Log(context, ConsoleView::Level::Info, text);
    return CommandResult::Success(text);
}
}

void RegisterPhysics2DCommands()
{
    Command command;
    command.name = "physics2d.status";
    command.help = "The 2D physics world: gravity and step rate (scene settings, physics2D), bodies, shapes, contacts, steps.";
    command.examples = { "physics2d status" };
    RegisterEditorCommand(command, Status);

    command = {};
    command.name = "physics2d.get";
    command.help = "An object's RigidBody2D (type, velocity, mass, awake) and Collider2D components (shapes in the world, "
        "problems with their points).";
    command.arguments = { { "object", ArgumentType::String, "the object", true, true } };
    command.examples = { "physics2d get Crate" };
    RegisterEditorCommand(command, Get);

    command = {};
    command.name = "physics2d.push";
    command.help = "Sets a RigidBody2D's velocity or gives it an impulse (in play; before its first step it waits for it).";
    command.arguments = { { "object", ArgumentType::String, "the object", true, true },
        { "velocity", ArgumentType::String, "the new velocity, x,y" },
        { "impulse", ArgumentType::String, "a change of momentum, x,y" } };
    command.examples = { "physics2d push Ball --velocity 3,5", "physics2d push Crate --impulse 0,10" };
    RegisterEditorCommand(command, Push);

    command = {};
    command.name = "physics2d.ray";
    command.help = "Casts a ray through the 2D world (in play) and lists every collider it hits, nearest first.";
    command.arguments = { { "from", ArgumentType::String, "the start, x,y", true, true },
        { "direction", ArgumentType::String, "the direction, x,y", true, true },
        { "distance", ArgumentType::Number, "how far (100)" } };
    command.examples = { "physics2d ray 0,5 0,-1", "physics2d ray -8,0 1,0 --distance 20" };
    RegisterEditorCommand(command, Ray);

    command = {};
    command.name = "physics2d.overlap";
    command.help = "The colliders at a point, in a circle (--radius) or a box (--box, --angle) of the 2D world (in play).";
    command.arguments = { { "at", ArgumentType::String, "the point or centre, x,y", true, true },
        { "radius", ArgumentType::Number, "a circle of this radius" },
        { "box", ArgumentType::String, "a box of this width,height" },
        { "angle", ArgumentType::Number, "the box's angle in degrees" } };
    command.examples = { "physics2d overlap 0,-3.5", "physics2d overlap 2,0 --radius 1.5", "physics2d overlap 0,0 --box 4,1" };
    RegisterEditorCommand(command, Overlap);

    command = {};
    command.name = "physics2d.events";
    command.help = "The last 64 2D collision and trigger enters and exits, as scripts hear them (OnCollisionEnter2D...).";
    command.examples = { "physics2d events" };
    RegisterEditorCommand(command, Events);
}
}
