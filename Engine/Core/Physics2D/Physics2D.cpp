#include "Core/Physics2D/Physics2D.h"
#include "Core/Components/Physics2D/Collider2D.h"
#include "Core/Components/Physics2D/RigidBody2D.h"
#include "Core/Components/Physics2D/Joint2D.h"
#include "Core/Components/Sprite/Tilemap.h"
#include "Core/Components/Script.h"
#include <deque>
#include <tuple>
#include <map>
#include <set>
#include "Core/Diagnostics/EngineLog.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include <box2d/box2d.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <unordered_map>
#include <unordered_set>

namespace Engine::Physics2D
{
namespace
{
using Engine::Components::Collider2D;
using Engine::Components::RigidBody2D;
using Engine::Core::EngineLog;
using Engine::Core::EngineLogLevel;

uint64_t g_nextSerial = 0;

b2Vec2 ToB2(const glm::vec2& value) { return { value.x, value.y }; }
glm::vec2 ToGlm(b2Vec2 value) { return { value.x, value.y }; }

// The world's 2D pose of a transform: XY position and the angle of its x axis about z.
struct Pose
{
    glm::vec2 position { 0.f };
    float angle = 0.f;
};
Pose PoseOf(const glm::mat4& world)
{
    return { glm::vec2(world[3]), std::atan2(world[0][1], world[0][0]) };
}
// The pose's frame: translation and rotation, no scale.
glm::mat4 FrameOf(const Pose& pose)
{
    glm::mat4 frame(1.f);
    const float c = std::cos(pose.angle), s = std::sin(pose.angle);
    frame[0] = { c, s, 0.f, 0.f };
    frame[1] = { -s, c, 0.f, 0.f };
    frame[3] = { pose.position, 0.f, 1.f };
    return frame;
}
glm::vec2 Apply(const glm::mat4& matrix, const glm::vec2& point)
{
    return glm::vec2(matrix * glm::vec4(point, 0.f, 1.f));
}
// How much a matrix scales lengths in its XY plane (for radii).
float RadiusScale(const glm::mat4& matrix)
{
    return std::max(0.5f * (glm::length(glm::vec2(matrix[0])) + glm::length(glm::vec2(matrix[1]))), 1e-4f);
}

std::string ObjectName(const Engine::Core::Object* object)
{
    return object ? object->name : std::string("(none)");
}

b2BodyType BodyTypeOf(RigidBody2D::Type type)
{
    switch (type)
    {
    case RigidBody2D::Type::Kinematic: return b2_kinematicBody;
    case RigidBody2D::Type::Static: return b2_staticBody;
    default: return b2_dynamicBody;
    }
}

// What the body's settings were when last applied: a change applies them again.
std::string BodySignature(const RigidBody2D& body)
{
    char text[160];
    std::snprintf(text, sizeof(text), "%d|%g|%g|%g|%d|%d|%d", static_cast<int>(body.GetType()), body.gravityScale * body.gravityMultiplier,
        body.linearDamping, body.angularDamping, body.fixedRotation ? 1 : 0, body.continuous ? 1 : 0, body.canSleep ? 1 : 0);
    return text;
}

// The outline of a tilemap's solid cells as closed loops in its local units, counterclockwise round
// solid ground (clockwise round holes): the solid side is on the left, so Box2D chains (normal to the
// right) push outward. Straight runs are one edge. Cells touching only at a corner stay separate loops.
bool TilemapLoops(const Collider2D& collider, std::vector<std::vector<glm::vec2>>& loops, std::string* note)
{
    loops.clear();
    const auto* tilemap = collider.Owner ? collider.Owner->GetComponent<Engine::Components::Tilemap>() : nullptr;
    if (!tilemap)
    {
        if (note) *note = "is a Tilemap collider on an object without a Tilemap";
        return false;
    }
    std::vector<std::pair<int, int>> ranges;
    std::string error;
    if (!collider.ParseSolidTiles(ranges, &error))
    {
        if (note) *note = "has Solid Tiles it cannot read: " + error;
        return false;
    }
    std::set<std::pair<int, int>> solid;
    for (const auto& [cell, tile] : tilemap->GetTiles())
    {
        bool counts = ranges.empty();
        for (const auto& [first, last] : ranges) counts = counts || (tile >= first && tile <= last);
        if (counts) solid.insert({ cell.x, cell.y });
    }
    const auto filled = [&](int x, int y) { return solid.count({ x, y }) != 0; };
    // Directed boundary edges, solid on the left, from each corner (in cells).
    std::multimap<std::pair<int, int>, std::pair<int, int>> edges;
    for (const auto& [x, y] : solid)
    {
        if (!filled(x, y - 1)) edges.insert({ { x, y }, { x + 1, y } });             // bottom, going right
        if (!filled(x + 1, y)) edges.insert({ { x + 1, y }, { x + 1, y + 1 } });     // right, going up
        if (!filled(x, y + 1)) edges.insert({ { x + 1, y + 1 }, { x, y + 1 } });     // top, going left
        if (!filled(x - 1, y)) edges.insert({ { x, y + 1 }, { x, y } });             // left, going down
    }
    const glm::vec2 cell(tilemap->cellWidth, tilemap->cellHeight);
    while (!edges.empty())
    {
        auto at = edges.begin();
        const std::pair<int, int> start = at->first;
        std::vector<glm::ivec2> corners{ { start.first, start.second } };
        std::pair<int, int> from = at->first, to = at->second;
        edges.erase(at);
        while (to != start)
        {
            // At a corner two cells share diagonally there are two ways on: the left turn keeps them apart.
            const glm::ivec2 direction(to.first - from.first, to.second - from.second);
            const glm::ivec2 left(-direction.y, direction.x);
            auto range = edges.equal_range(to);
            auto chosen = range.first;
            for (auto candidate = range.first; candidate != range.second; ++candidate)
                if (glm::ivec2(candidate->second.first - to.first, candidate->second.second - to.second) == left)
                    chosen = candidate;
            if (chosen == edges.end() || chosen->first != to) break;   // an open end: cannot happen on cells
            corners.push_back({ to.first, to.second });
            from = chosen->first;
            to = chosen->second;
            edges.erase(chosen);
        }
        // Straight runs as one edge: drop corners between two edges of the same direction.
        std::vector<glm::vec2> loop;
        const size_t count = corners.size();
        for (size_t index = 0; index < count; ++index)
        {
            const glm::ivec2 previous = corners[(index + count - 1) % count], here = corners[index],
                next = corners[(index + 1) % count];
            const glm::ivec2 a = here - previous, b = next - here;
            if (a.x * b.y - a.y * b.x == 0) continue;
            loop.push_back(glm::vec2(here) * cell + glm::vec2(collider.offset));
        }
        if (loop.size() >= 4) loops.push_back(std::move(loop));
    }
    if (loops.empty() && note) *note = "has no solid cells to collide with";
    return !loops.empty();
}

std::string ColliderSignature(const Collider2D& collider, const glm::mat4& relative)
{
    std::string text = collider.shape + "|" + collider.points + "|" + collider.solidTiles;
    if (collider.GetShape() == Collider2D::Shape::Tilemap && collider.Owner)
        if (const auto* tilemap = collider.Owner->GetComponent<Engine::Components::Tilemap>())
            text += "|" + std::to_string(tilemap->GetRevision()) + "|" + std::to_string(tilemap->cellWidth) + "," +
                std::to_string(tilemap->cellHeight);
    char numbers[512];
    std::snprintf(numbers, sizeof(numbers), "|%g,%g|%g,%g|%g|%d|%d|%g|%g|%g|%d|%d|%d",
        collider.offset.x, collider.offset.y, collider.size.x, collider.size.y, collider.radius,
        collider.horizontal ? 1 : 0, collider.loop ? 1 : 0, collider.density, collider.friction, collider.restitution,
        collider.isTrigger ? 1 : 0, collider.layer, collider.collidesWith);
    text += numbers;
    text += collider.oneWay ? "|oneway" : "";
    // Where it sits on its body, to 1/10000 of a unit: float noise from the write-back (and -0 against 0)
    // must not rebuild the shapes every frame.
    for (int column : { 0, 1, 3 })
    {
        std::snprintf(numbers, sizeof(numbers), "|%ld,%ld", std::lround(relative[column][0] * 10000.f),
            std::lround(relative[column][1] * 10000.f));
        text += numbers;
    }
    return text;
}
}

struct World::Impl
{
    b2WorldId world = b2_nullWorldId;
    double accumulator = 0.0;
    Stats stats;

    struct Body
    {
        b2BodyId id = b2_nullBodyId;
        RigidBody2D* component = nullptr;   // null: a collider's own static body
        Engine::Core::Object* object = nullptr;
        std::string signature;
        uint64_t syncedRevision = 0;        // the transform's world revision last written or read
        bool seen = false;
    };
    struct Shapes
    {
        Collider2D* collider = nullptr;
        uint64_t bodySerial = 0;            // the RigidBody2D's serial, or the collider's for its own body
        bool ownBody = false;
        std::vector<b2ShapeId> shapes;
        std::vector<b2ChainId> chains;      // a Tilemap collider's loops
        std::string signature;
        std::string note;
        bool seen = false;
    };
    // By serial (RigidBody2D::physicsSerial; a collider's own body under the collider's serial).
    std::unordered_map<uint64_t, Body> bodies;
    std::unordered_map<uint64_t, Shapes> colliders;
    struct Joint
    {
        b2JointId id = b2_nullJointId;
        Engine::Components::Joint2D* component = nullptr;
        std::string signature, note;
        bool seen = false;
    };
    std::unordered_map<uint64_t, Joint> joints;
    b2BodyId ground = b2_nullBodyId;   // what a joint without a connected body holds to

    // Colliders touching, by (lower serial, higher serial, trigger): a count of the shape pairs that
    // touch (a tilemap's many segments are one pair), and the colliders for the lower and higher serial.
    struct Pair
    {
        int count = 0;
        Collider2D* low = nullptr;
        Collider2D* high = nullptr;
        bool refreshing = false;   // shapes rebuilt: an exit only if no shape touches again after a step
    };
    using PairKey = std::tuple<uint64_t, uint64_t, bool>;
    std::map<PairKey, Pair> pairs;
    // Events of this frame's steps, told to scripts after the transforms are written.
    struct Event
    {
        bool enter = true, trigger = false;
        Collider2D* a = nullptr;     // null: removed
        Collider2D* b = nullptr;
        glm::vec2 point { 0.f }, normal { 0.f };   // normal from a toward b
    };
    std::vector<Event> events;
    std::deque<std::string> recent;
    uint64_t frame = 0;

    bool Valid() const { return b2World_IsValid(world); }

    void Destroy()
    {
        if (Valid()) b2DestroyWorld(world);
        world = b2_nullWorldId;
        bodies.clear();
        colliders.clear();
        joints.clear();
        ground = b2_nullBodyId;
        pairs.clear();
        events.clear();
        accumulator = 0.0;
    }

    static PairKey KeyOf(const Collider2D* a, const Collider2D* b, bool trigger)
    {
        return { std::min(a->physicsSerial, b->physicsSerial), std::max(a->physicsSerial, b->physicsSerial), trigger };
    }

    static Collider2D* ColliderOf(b2ShapeId shape)
    {
        return b2Shape_IsValid(shape) ? static_cast<Collider2D*>(b2Shape_GetUserData(shape)) : nullptr;
    }

    void Begin(Collider2D* a, Collider2D* b, bool trigger, const glm::vec2& point, const glm::vec2& normal)
    {
        if (!a || !b || a == b) return;
        Pair& pair = pairs[KeyOf(a, b, trigger)];
        const bool low = a->physicsSerial < b->physicsSerial;
        pair.low = low ? a : b;
        pair.high = low ? b : a;
        if (pair.count++ == 0 && !pair.refreshing) events.push_back({ true, trigger, a, b, point, normal });
        pair.refreshing = false;
    }

    void End(Collider2D* a, Collider2D* b, bool trigger)
    {
        if (!a || !b) return;
        const auto found = pairs.find(KeyOf(a, b, trigger));
        if (found == pairs.end() || found->second.count <= 0) return;
        if (--found->second.count == 0 && !found->second.refreshing)
        {
            events.push_back({ false, trigger, a, b, {}, {} });
            pairs.erase(found);
        }
    }

    // After each b2World_Step: its events are gone at the next.
    void CollectEvents()
    {
        const b2ContactEvents contacts = b2World_GetContactEvents(world);
        for (int index = 0; index < contacts.beginCount; ++index)
        {
            const b2ContactBeginTouchEvent& event = contacts.beginEvents[index];
            const b2Manifold& manifold = event.manifold;
            const glm::vec2 point = manifold.pointCount > 0 ? ToGlm(manifold.points[0].point) : glm::vec2(0.f);
            Begin(ColliderOf(event.shapeIdA), ColliderOf(event.shapeIdB), false, point, ToGlm(manifold.normal));
        }
        for (int index = 0; index < contacts.endCount; ++index)
            End(ColliderOf(contacts.endEvents[index].shapeIdA), ColliderOf(contacts.endEvents[index].shapeIdB), false);
        const b2SensorEvents sensors = b2World_GetSensorEvents(world);
        for (int index = 0; index < sensors.beginCount; ++index)
            Begin(ColliderOf(sensors.beginEvents[index].sensorShapeId), ColliderOf(sensors.beginEvents[index].visitorShapeId),
                true, {}, {});
        for (int index = 0; index < sensors.endCount; ++index)
            End(ColliderOf(sensors.endEvents[index].sensorShapeId), ColliderOf(sensors.endEvents[index].visitorShapeId), true);
    }

    // A collider's shapes are going: its pairs end now (removed) or wait for the next step (rebuilt).
    void ForgetPairs(uint64_t serial, bool removed)
    {
        for (auto at = pairs.begin(); at != pairs.end();)
        {
            auto& [low, high, trigger] = at->first;
            if (low != serial && high != serial) { ++at; continue; }
            if (!removed)
            {
                at->second.count = 0;
                at->second.refreshing = true;
                ++at;
                continue;
            }
            Event event { false, trigger, at->second.low, at->second.high, {}, {} };
            (low == serial ? event.a : event.b) = nullptr;
            events.push_back(event);
            at = pairs.erase(at);
        }
    }

    // Rebuilt pairs that did not touch again in this frame's steps end.
    void SettleRefreshed()
    {
        for (auto at = pairs.begin(); at != pairs.end();)
        {
            if (!at->second.refreshing || at->second.count > 0) { at->second.refreshing = false; ++at; continue; }
            events.push_back({ false, std::get<2>(at->first), at->second.low, at->second.high, {}, {} });
            at = pairs.erase(at);
        }
    }
};

namespace
{
// One-way platforms (Collider2D::oneWay): the contact holds only while the other is on the platform's up
// side and not rising through it. Runs inside b2World_Step, on this thread (no task system is given).
bool PreSolve(b2ShapeId shapeA, b2ShapeId shapeB, b2Manifold* manifold, void*)
{
    const auto* a = static_cast<const Collider2D*>(b2Shape_GetUserData(shapeA));
    const auto* b = static_cast<const Collider2D*>(b2Shape_GetUserData(shapeB));
    const bool platformA = a && a->oneWay, platformB = b && b->oneWay;
    if (platformA == platformB) return true;
    const b2ShapeId platform = platformA ? shapeA : shapeB, other = platformA ? shapeB : shapeA;
    const Collider2D* collider = platformA ? a : b;
    const b2BodyId platformBody = b2Shape_GetBody(platform), otherBody = b2Shape_GetBody(other);
    const b2Vec2 up = b2RotateVector(b2Body_GetRotation(platformBody), { collider->oneWayUp.x, collider->oneWayUp.y });
    // The manifold's normal points from shape A to shape B: here, from the platform to the other.
    const b2Vec2 normal = platformA ? manifold->normal : b2Neg(manifold->normal);
    if (b2Dot(normal, up) < 0.5f) return false;
    const float rising = b2Dot(b2Sub(b2Body_GetLinearVelocity(otherBody), b2Body_GetLinearVelocity(platformBody)), up);
    return rising < 1.f;
}
}

World::World(Engine::Scene::Scene& scene) : m_scene(scene), m_impl(std::make_unique<Impl>()) {}

World::~World()
{
    m_impl->Destroy();
}

void World::Reset()
{
    const bool had = m_impl->Valid();
    m_impl->Destroy();
    m_impl->stats = {};
    if (had) EngineLog(EngineLogLevel::Info, "[Physics2D] World reset");
}

bool World::IsRunning() const
{
    return m_impl->Valid();
}

Stats World::GetStats() const
{
    Stats stats = m_impl->stats;
    stats.running = m_impl->Valid();
    stats.bodies = stats.dynamicBodies = stats.kinematicBodies = stats.staticBodies = stats.awakeBodies = 0;
    stats.shapes = 0;
    stats.colliders = m_impl->colliders.size();
    if (!stats.running) return stats;
    for (const auto& [serial, body] : m_impl->bodies)
    {
        if (!b2Body_IsValid(body.id)) continue;
        ++stats.bodies;
        switch (b2Body_GetType(body.id))
        {
        case b2_dynamicBody: ++stats.dynamicBodies; break;
        case b2_kinematicBody: ++stats.kinematicBodies; break;
        default: ++stats.staticBodies; break;
        }
        if (b2Body_IsAwake(body.id)) ++stats.awakeBodies;
    }
    for (const auto& [serial, shapes] : m_impl->colliders)
        for (b2ChainId chain : shapes.chains) stats.shapes += b2Chain_IsValid(chain) ? b2Chain_GetSegmentCount(chain) : 0;
    for (const auto& [serial, shapes] : m_impl->colliders) stats.shapes += shapes.shapes.size();
    stats.contacts = static_cast<size_t>(std::max(b2World_GetCounters(m_impl->world).contactCount, 0));
    return stats;
}

uint64_t World::BodyOf(const RigidBody2D& body) const
{
    const auto found = m_impl->bodies.find(body.physicsSerial);
    if (body.physicsSerial == 0 || found == m_impl->bodies.end() || found->second.component != &body ||
        !b2Body_IsValid(found->second.id))
        return 0;
    return b2StoreBodyId(found->second.id);
}

size_t World::ShapeCount(const Collider2D& collider) const
{
    const auto found = m_impl->colliders.find(collider.physicsSerial);
    if (found == m_impl->colliders.end() || found->second.collider != &collider) return 0;
    size_t count = found->second.shapes.size();
    for (b2ChainId chain : found->second.chains) count += b2Chain_IsValid(chain) ? b2Chain_GetSegmentCount(chain) : 0;
    return count;
}

std::string World::ColliderNote(const Collider2D& collider) const
{
    const auto found = m_impl->colliders.find(collider.physicsSerial);
    return found != m_impl->colliders.end() && found->second.collider == &collider ? found->second.note : std::string();
}

bool World::ColliderOutline(const Collider2D& collider, std::vector<std::vector<glm::vec2>>& loops,
    std::vector<std::vector<glm::vec2>>& lines)
{
    loops.clear();
    lines.clear();
    const glm::vec2 offset(collider.offset);
    const auto circle = [&](glm::vec2 center, float radius, float from, float span, std::vector<glm::vec2>& out)
    {
        constexpr int Segments = 24;
        for (int index = 0; index <= Segments; ++index)
        {
            const float angle = from + span * static_cast<float>(index) / Segments;
            out.push_back(center + radius * glm::vec2(std::cos(angle), std::sin(angle)));
        }
    };
    switch (collider.GetShape())
    {
    case Collider2D::Shape::Box:
    {
        const glm::vec2 half = glm::abs(glm::vec2(collider.size)) * 0.5f;
        loops.push_back({ offset + glm::vec2(-half.x, -half.y), offset + glm::vec2(half.x, -half.y),
            offset + glm::vec2(half.x, half.y), offset + glm::vec2(-half.x, half.y) });
        return true;
    }
    case Collider2D::Shape::Circle:
    {
        std::vector<glm::vec2> points;
        circle(offset, collider.radius, 0.f, 6.2831853f, points);
        points.pop_back();
        loops.push_back(std::move(points));
        return true;
    }
    case Collider2D::Shape::Capsule:
    {
        const float width = std::abs(collider.size.x), height = std::abs(collider.size.y);
        const float radius = 0.5f * (collider.horizontal ? height : width);
        const float length = std::max((collider.horizontal ? width : height) * 0.5f - radius, 0.f);
        const glm::vec2 axis = collider.horizontal ? glm::vec2(1.f, 0.f) : glm::vec2(0.f, 1.f);
        const float base = collider.horizontal ? -1.5707963f : 0.f;
        std::vector<glm::vec2> points;
        circle(offset + axis * length, radius, base, 3.1415927f, points);
        circle(offset - axis * length, radius, base + 3.1415927f, 3.1415927f, points);
        loops.push_back(std::move(points));
        return true;
    }
    case Collider2D::Shape::Tilemap:
    {
        return TilemapLoops(collider, loops, nullptr);
    }
    case Collider2D::Shape::Polygon:
    case Collider2D::Shape::Edge:
    {
        std::vector<glm::vec2> points;
        if (!collider.GetPoints(points) || points.size() < 2) return false;
        for (glm::vec2& point : points) point += offset;
        if (collider.GetShape() == Collider2D::Shape::Polygon || collider.loop) loops.push_back(std::move(points));
        else lines.push_back(std::move(points));
        return true;
    }
    }
    return false;
}

void World::Step(double seconds)
{
    if (seconds <= 0.0) return;
    const auto started = std::chrono::steady_clock::now();
    Impl& impl = *m_impl;
    const auto& settings = m_scene.settings.physics2D;
    const glm::vec2 gravity(settings.gravityX, settings.gravityY);
    const float rate = std::clamp(settings.rate, 1.f, 1000.f);
    const int subSteps = std::clamp(settings.subSteps, 1, 16);
    const int maximumSteps = std::clamp(settings.maximumStepsPerFrame, 1, 64);

    const auto& bodyComponents = m_scene.GetComponents<RigidBody2D>();
    const auto& colliderComponents = m_scene.GetComponents<Collider2D>();
    if (!impl.Valid())
    {
        // Nothing to simulate: no world yet.
        if (bodyComponents.empty() && colliderComponents.empty()) return;
        b2WorldDef definition = b2DefaultWorldDef();
        definition.gravity = ToB2(gravity);
        impl.world = b2CreateWorld(&definition);
        b2World_SetPreSolveCallback(impl.world, PreSolve, &impl);
        impl.stats = {};
        impl.stats.gravity = gravity;
        impl.stats.rate = rate;
    }
    if (impl.stats.gravity != gravity)
    {
        b2World_SetGravity(impl.world, ToB2(gravity));
        impl.stats.gravity = gravity;
    }
    impl.stats.rate = rate;
    const float fixedStep = 1.f / rate;
    // This frame's fixed steps, known before the bodies are matched: a kinematic body reaches its
    // transform over exactly these steps.
    impl.accumulator += seconds;
    const uint32_t frameSteps = static_cast<uint32_t>(std::min<double>(
        std::floor(impl.accumulator / fixedStep), static_cast<double>(maximumSteps)));
    struct KinematicTarget { b2BodyId id; Pose pose; };
    std::vector<KinematicTarget> kinematicTargets;

    // Bodies.
    size_t created = 0;
    for (auto& [serial, body] : impl.bodies) body.seen = false;
    for (RigidBody2D* component : bodyComponents)
    {
        if (!component || !component->Owner || !component->Owner->IsEnabledInHierarchy()) continue;
        auto found = component->physicsSerial ? impl.bodies.find(component->physicsSerial) : impl.bodies.end();
        if (found != impl.bodies.end() && found->second.component != component) found = impl.bodies.end();
        Engine::Core::Object* object = component->Owner;
        const glm::mat4 world = object->transform.GetWorldMatrix();
        const Pose pose = PoseOf(world);
        if (found == impl.bodies.end())
        {
            component->physicsSerial = ++g_nextSerial;
            b2BodyDef definition = b2DefaultBodyDef();
            definition.type = BodyTypeOf(component->GetType());
            definition.position = ToB2(pose.position);
            definition.rotation = b2MakeRot(pose.angle);
            definition.gravityScale = component->gravityScale * component->gravityMultiplier;
            definition.linearDamping = component->linearDamping;
            definition.angularDamping = component->angularDamping;
            definition.fixedRotation = component->fixedRotation;
            definition.isBullet = component->continuous;
            definition.enableSleep = component->canSleep;
            definition.linearVelocity = ToB2(glm::vec2(component->startVelocity));
            definition.userData = component;
            Impl::Body body;
            body.id = b2CreateBody(impl.world, &definition);
            body.component = component;
            body.object = object;
            body.signature = BodySignature(*component);
            body.syncedRevision = object->transform.GetWorldRevision();
            found = impl.bodies.emplace(component->physicsSerial, body).first;
            ++created;
        }
        Impl::Body& body = found->second;
        body.seen = true;
        body.object = object;
        if (const std::string signature = BodySignature(*component); signature != body.signature)
        {
            body.signature = signature;
            if (b2Body_GetType(body.id) != BodyTypeOf(component->GetType()))
                b2Body_SetType(body.id, BodyTypeOf(component->GetType()));
            b2Body_SetGravityScale(body.id, component->gravityScale * component->gravityMultiplier);
            b2Body_SetLinearDamping(body.id, component->linearDamping);
            b2Body_SetAngularDamping(body.id, component->angularDamping);
            b2Body_SetFixedRotation(body.id, component->fixedRotation);
            b2Body_SetBullet(body.id, component->continuous);
            b2Body_EnableSleep(body.id, component->canSleep);
        }
        // Moved by something else (a script, an animation, the editor): the body follows.
        const uint64_t revision = object->transform.GetWorldRevision();
        if (revision != body.syncedRevision)
        {
            if (component->GetType() == RigidBody2D::Type::Kinematic && frameSteps > 0)
            {
                // Moves there with a velocity, so it pushes what is in the way; stopped there after.
                b2Body_SetTargetTransform(body.id, { ToB2(pose.position), b2MakeRot(pose.angle) },
                    fixedStep * static_cast<float>(frameSteps));
                kinematicTargets.push_back({ body.id, pose });
            }
            else
                b2Body_SetTransform(body.id, ToB2(pose.position), b2MakeRot(pose.angle));
            body.syncedRevision = revision;
        }
        // Velocity and forces asked for before the body existed, or since the last step.
        RigidBody2D::Pending& pending = component->pending;
        if (pending.any())
        {
            if (pending.velocity) b2Body_SetLinearVelocity(body.id, ToB2(pending.linear));
            if (pending.angularVelocity) b2Body_SetAngularVelocity(body.id, pending.angular);
            if (pending.force != glm::vec2(0.f)) b2Body_ApplyForceToCenter(body.id, ToB2(pending.force), true);
            if (pending.impulse != glm::vec2(0.f)) b2Body_ApplyLinearImpulseToCenter(body.id, ToB2(pending.impulse), true);
            if (pending.torque != 0.f) b2Body_ApplyTorque(body.id, pending.torque, true);
            pending = {};
        }
    }

    // Colliders: the shapes of their body, rebuilt when the collider or where it sits on the body changes.
    size_t rebuilt = 0;
    for (auto& [serial, shapes] : impl.colliders) shapes.seen = false;
    for (Collider2D* collider : colliderComponents)
    {
        if (!collider || !collider->Owner || !collider->Owner->IsEnabledInHierarchy()) continue;
        auto found = collider->physicsSerial ? impl.colliders.find(collider->physicsSerial) : impl.colliders.end();
        if (found != impl.colliders.end() && found->second.collider != collider) found = impl.colliders.end();
        if (found == impl.colliders.end())
        {
            collider->physicsSerial = ++g_nextSerial;
            Impl::Shapes entry;
            entry.collider = collider;
            found = impl.colliders.emplace(collider->physicsSerial, std::move(entry)).first;
        }
        Impl::Shapes& entry = found->second;
        entry.seen = true;

        // Its body: the nearest RigidBody2D, else one of its own (static).
        Engine::Core::Object* object = collider->Owner;
        RigidBody2D* owner = object->GetComponentInParent<RigidBody2D>();
        if (owner && (!owner->Owner->IsEnabledInHierarchy() || !impl.bodies.count(owner->physicsSerial))) owner = nullptr;
        const uint64_t bodySerial = owner ? owner->physicsSerial : collider->physicsSerial;
        const glm::mat4 colliderWorld = object->transform.GetWorldMatrix();
        auto body = impl.bodies.find(bodySerial);
        if (!owner && body == impl.bodies.end())
        {
            const Pose pose = PoseOf(colliderWorld);
            b2BodyDef definition = b2DefaultBodyDef();
            definition.type = b2_staticBody;
            definition.position = ToB2(pose.position);
            definition.rotation = b2MakeRot(pose.angle);
            Impl::Body own;
            own.id = b2CreateBody(impl.world, &definition);
            own.object = object;
            own.syncedRevision = object->transform.GetWorldRevision();
            body = impl.bodies.emplace(bodySerial, own).first;
        }
        if (!owner)
        {
            // A static collider moved in the editor or by a script: its body moves along.
            body->second.seen = true;
            const uint64_t revision = object->transform.GetWorldRevision();
            if (revision != body->second.syncedRevision)
            {
                const Pose pose = PoseOf(colliderWorld);
                b2Body_SetTransform(body->second.id, ToB2(pose.position), b2MakeRot(pose.angle));
                body->second.syncedRevision = revision;
            }
        }
        const b2BodyId bodyId = body->second.id;
        const b2Transform bodyTransform = b2Body_GetTransform(bodyId);
        const glm::mat4 relative = glm::inverse(FrameOf({ ToGlm(bodyTransform.p), b2Rot_GetAngle(bodyTransform.q) })) *
            colliderWorld;
        const std::string signature = ColliderSignature(*collider, relative);
        if (signature == entry.signature && entry.bodySerial == bodySerial &&
            std::all_of(entry.shapes.begin(), entry.shapes.end(), [](b2ShapeId id) { return b2Shape_IsValid(id); }) &&
            std::all_of(entry.chains.begin(), entry.chains.end(), [](b2ChainId id) { return b2Chain_IsValid(id); }))
            continue;

        for (b2ShapeId id : entry.shapes)
            if (b2Shape_IsValid(id)) b2DestroyShape(id, true);
        for (b2ChainId id : entry.chains)
            if (b2Chain_IsValid(id)) b2DestroyChain(id);
        entry.shapes.clear();
        entry.chains.clear();
        if (!entry.signature.empty()) impl.ForgetPairs(collider->physicsSerial, false);
        entry.note.clear();
        entry.signature = signature;
        entry.bodySerial = bodySerial;
        entry.ownBody = owner == nullptr;
        ++rebuilt;

        b2ShapeDef definition = b2DefaultShapeDef();
        definition.density = std::max(collider->density, 0.f);
        definition.material.friction = std::max(collider->friction, 0.f);
        definition.material.restitution = std::max(collider->restitution, 0.f);
        definition.isSensor = collider->isTrigger;
        // Every solid shape asks: a one-way platform may be the other shape (a tilemap's chain cannot ask).
        definition.enablePreSolveEvents = !collider->isTrigger;
        const glm::vec2 localUp(relative[1]);
        collider->oneWayUp = glm::length(localUp) > 1e-6f ? glm::normalize(localUp) : glm::vec2(0.f, 1.f);
        definition.enableSensorEvents = true;
        definition.enableContactEvents = true;
        definition.filter.categoryBits = uint64_t(1) << std::clamp(collider->layer, 0, 31);
        definition.filter.maskBits = collider->collidesWith == -1 ? UINT64_MAX
            : static_cast<uint64_t>(static_cast<uint32_t>(collider->collidesWith));
        definition.userData = collider;

        const glm::vec2 offset(collider->offset);
        const float radiusScale = RadiusScale(relative);
        const auto polygon = [&](std::vector<glm::vec2> points)
        {
            for (glm::vec2& point : points) point = Apply(relative, point + offset);
            if (points.size() > B2_MAX_POLYGON_VERTICES)
                entry.note = "has " + std::to_string(points.size()) + " points; a polygon takes at most " +
                    std::to_string(B2_MAX_POLYGON_VERTICES) + " (the hull of the first ones is used)";
            std::vector<b2Vec2> converted;
            for (size_t index = 0; index < std::min<size_t>(points.size(), B2_MAX_POLYGON_VERTICES); ++index)
                converted.push_back(ToB2(points[index]));
            const b2Hull hull = b2ComputeHull(converted.data(), static_cast<int>(converted.size()));
            if (hull.count < 3)
            {
                entry.note = "has no area (points in a line, or too close together)";
                return;
            }
            if (hull.count < static_cast<int>(converted.size()) && entry.note.empty())
                entry.note = "is not convex; its convex hull is used";
            const b2Polygon shape = b2MakePolygon(&hull, 0.f);
            entry.shapes.push_back(b2CreatePolygonShape(bodyId, &definition, &shape));
        };
        switch (collider->GetShape())
        {
        case Collider2D::Shape::Box:
        {
            const glm::vec2 half = glm::max(glm::abs(glm::vec2(collider->size)) * 0.5f, glm::vec2(0.005f));
            polygon({ { -half.x, -half.y }, { half.x, -half.y }, { half.x, half.y }, { -half.x, half.y } });
            break;
        }
        case Collider2D::Shape::Circle:
        {
            b2Circle circle;
            circle.center = ToB2(Apply(relative, offset));
            circle.radius = std::max(collider->radius * radiusScale, 0.005f);
            entry.shapes.push_back(b2CreateCircleShape(bodyId, &definition, &circle));
            break;
        }
        case Collider2D::Shape::Capsule:
        {
            const float width = std::abs(collider->size.x), height = std::abs(collider->size.y);
            const float radius = std::max(0.5f * (collider->horizontal ? height : width), 0.005f);
            const float length = std::max((collider->horizontal ? width : height) * 0.5f - radius, 0.f);
            const glm::vec2 axis = collider->horizontal ? glm::vec2(1.f, 0.f) : glm::vec2(0.f, 1.f);
            if (length <= 0.001f)
            {
                b2Circle circle { ToB2(Apply(relative, offset)), radius * radiusScale };
                entry.shapes.push_back(b2CreateCircleShape(bodyId, &definition, &circle));
            }
            else
            {
                b2Capsule capsule;
                capsule.center1 = ToB2(Apply(relative, offset - axis * length));
                capsule.center2 = ToB2(Apply(relative, offset + axis * length));
                capsule.radius = radius * radiusScale;
                entry.shapes.push_back(b2CreateCapsuleShape(bodyId, &definition, &capsule));
            }
            break;
        }
        case Collider2D::Shape::Tilemap:
        {
            std::vector<std::vector<glm::vec2>> loops;
            if (!TilemapLoops(*collider, loops, &entry.note)) break;
            if (collider->isTrigger) entry.note = "is a Tilemap collider: it cannot be a trigger, so it collides";
            else if (owner && owner->GetType() == RigidBody2D::Type::Dynamic)
                entry.note = "is a Tilemap collider on a dynamic body: it has no mass; use it on a static or kinematic one";
            b2SurfaceMaterial material = b2DefaultSurfaceMaterial();
            material.friction = definition.material.friction;
            material.restitution = definition.material.restitution;
            for (const auto& loop : loops)
            {
                std::vector<b2Vec2> converted;
                for (const glm::vec2& point : loop) converted.push_back(ToB2(Apply(relative, point)));   // the offset is in the loop
                b2ChainDef chain = b2DefaultChainDef();
                chain.points = converted.data();
                chain.count = static_cast<int>(converted.size());
                chain.isLoop = true;
                chain.materials = &material;
                chain.materialCount = 1;
                chain.filter = definition.filter;
                chain.userData = collider;
                chain.enableSensorEvents = true;
                entry.chains.push_back(b2CreateChain(bodyId, &chain));
            }
            break;
        }
        case Collider2D::Shape::Polygon:
        case Collider2D::Shape::Edge:
        {
            std::vector<glm::vec2> points;
            std::string error;
            if (!collider->GetPoints(points, &error))
            {
                entry.note = "points: " + error;
                break;
            }
            if (collider->GetShape() == Collider2D::Shape::Polygon)
            {
                polygon(points);
                break;
            }
            if (points.size() < 2)
            {
                entry.note = "an edge needs at least two points";
                break;
            }
            const size_t count = points.size();
            const size_t segments = collider->loop && count > 2 ? count : count - 1;
            for (size_t index = 0; index < segments; ++index)
            {
                b2Segment segment { ToB2(Apply(relative, points[index] + offset)),
                    ToB2(Apply(relative, points[(index + 1) % count] + offset)) };
                entry.shapes.push_back(b2CreateSegmentShape(bodyId, &definition, &segment));
            }
            break;
        }
        }
        if (!entry.note.empty())
            Engine::Core::EngineLogOnce(EngineLogLevel::Warning, "physics2d-note-" + ObjectName(object) + entry.note,
                "[Physics2D] " + ObjectName(object) + ": the Collider2D " + entry.note + ".");
    }

    // Gone, disabled or moved to another body: their shapes and bodies go.
    for (auto at = impl.colliders.begin(); at != impl.colliders.end();)
    {
        if (at->second.seen) { ++at; continue; }
        impl.ForgetPairs(at->first, true);
        for (b2ShapeId id : at->second.shapes)
            if (b2Shape_IsValid(id)) b2DestroyShape(id, true);
        for (b2ChainId id : at->second.chains)
            if (b2Chain_IsValid(id)) b2DestroyChain(id);
        if (at->second.ownBody)
            if (auto own = impl.bodies.find(at->first); own != impl.bodies.end())
                own->second.seen = false;
        at = impl.colliders.erase(at);
    }
    size_t removed = 0;
    for (auto at = impl.bodies.begin(); at != impl.bodies.end();)
    {
        if (at->second.seen) { ++at; continue; }
        if (b2Body_IsValid(at->second.id)) b2DestroyBody(at->second.id);
        // A RigidBody2D that is still there but disabled starts over (from its transform) when enabled.
        if (at->second.component)
            for (RigidBody2D* component : bodyComponents)
                if (component == at->second.component) component->physicsSerial = 0;
        at = impl.bodies.erase(at);
        ++removed;
    }

    // Joints, between the bodies as they are now: remade when a setting or a body changes.
    for (auto& [serial, joint] : impl.joints) joint.seen = false;
    for (Engine::Components::Joint2D* component : m_scene.GetComponents<Engine::Components::Joint2D>())
    {
        if (!component || !component->Owner || !component->Owner->IsEnabledInHierarchy()) continue;
        auto found = component->physicsSerial ? impl.joints.find(component->physicsSerial) : impl.joints.end();
        if (found != impl.joints.end() && found->second.component != component) found = impl.joints.end();
        if (found == impl.joints.end())
        {
            component->physicsSerial = ++g_nextSerial;
            Impl::Joint entry;
            entry.component = component;
            found = impl.joints.emplace(component->physicsSerial, entry).first;
        }
        Impl::Joint& entry = found->second;
        entry.seen = true;
        Engine::Core::Object* object = component->Owner;
        RigidBody2D* own = object->GetComponentInParent<RigidBody2D>();
        RigidBody2D* other = component->connectedBody.IsAssigned()
            ? Engine::Core::ResolveComponentReference<RigidBody2D>(object, component->connectedBody) : nullptr;
        const auto live = [&](RigidBody2D* body) { return body && impl.bodies.count(body->physicsSerial) != 0; };
        std::string note;
        if (!live(own)) note = "needs a RigidBody2D on its object or a parent";
        else if (component->connectedBody.IsAssigned() && !live(other))
            note = "connects to " + component->connectedBody.objectName + ", which has no RigidBody2D in play";
        else if (own == other) note = "connects its body to itself";
        char text[256];
        std::snprintf(text, sizeof(text), "%d|%g,%g|%d|%g,%g|%g|%d|%d|%g|%g|%d|%g|%g|%g|%d|%g|%g",
            static_cast<int>(component->GetType()), component->anchor.x, component->anchor.y,
            component->autoConnectedAnchor ? 1 : 0, component->connectedAnchor.x, component->connectedAnchor.y,
            component->axisAngle, component->collideConnected ? 1 : 0, component->enableLimit ? 1 : 0,
            component->lowerLimit, component->upperLimit, component->enableMotor ? 1 : 0, component->motorSpeed,
            component->maxMotorForce, component->length, component->enableSpring ? 1 : 0, component->frequency,
            component->dampingRatio);
        const std::string signature = std::string(text) + "|" + std::to_string(own ? own->physicsSerial : 0) + "|" +
            std::to_string(other ? other->physicsSerial : 0) + "|" + note;
        if (signature == entry.signature && (b2Joint_IsValid(entry.id) || !note.empty())) continue;
        if (b2Joint_IsValid(entry.id)) b2DestroyJoint(entry.id);
        entry.id = b2_nullJointId;
        entry.signature = signature;
        if (note != entry.note && !note.empty())
            Engine::Core::EngineLogOnce(EngineLogLevel::Warning, "physics2d-joint-" + ObjectName(object) + note,
                "[Physics2D] " + ObjectName(object) + ": the Joint2D " + note + ".");
        entry.note = note;
        if (!note.empty()) continue;

        if (!other && !b2Body_IsValid(impl.ground))
        {
            b2BodyDef definition = b2DefaultBodyDef();
            impl.ground = b2CreateBody(impl.world, &definition);
        }
        // Box2D moves body B relative to body A (a slider's translation, a motor's direction, a hinge's
        // angle): A is the base, the connected body or the world, and B the joint's own body.
        const b2BodyId bodyA = other ? impl.bodies[other->physicsSerial].id : impl.ground;
        const b2BodyId bodyB = impl.bodies[own->physicsSerial].id;
        glm::vec2 anchorWorld(0.f), connectedWorld(0.f);
        JointAnchors(*component, anchorWorld, connectedWorld);
        const glm::mat4 world = object->transform.GetWorldMatrix();
        const float axisRadians = glm::radians(component->axisAngle);
        glm::vec2 axis = glm::vec2(world * glm::vec4(std::cos(axisRadians), std::sin(axisRadians), 0.f, 0.f));
        axis = glm::length(axis) > 1e-6f ? glm::normalize(axis) : glm::vec2(1.f, 0.f);
        const b2Vec2 localA = b2Body_GetLocalPoint(bodyA, ToB2(connectedWorld));
        const b2Vec2 localB = b2Body_GetLocalPoint(bodyB, ToB2(anchorWorld));
        const b2Vec2 localAxis = b2Body_GetLocalVector(bodyA, ToB2(axis));
        const float referenceAngle = b2Rot_GetAngle(b2InvMulRot(b2Body_GetRotation(bodyA), b2Body_GetRotation(bodyB)));
        const float lower = std::min(component->lowerLimit, component->upperLimit);
        const float upper = std::max(component->lowerLimit, component->upperLimit);
        const float hertz = component->enableSpring ? component->frequency : 0.f;
        switch (component->GetType())
        {
        case Engine::Components::Joint2D::Type::Hinge:
        {
            b2RevoluteJointDef definition = b2DefaultRevoluteJointDef();
            definition.bodyIdA = bodyA; definition.bodyIdB = bodyB;
            definition.localAnchorA = localA; definition.localAnchorB = localB;
            definition.referenceAngle = referenceAngle;
            definition.enableLimit = component->enableLimit;
            definition.lowerAngle = glm::radians(lower); definition.upperAngle = glm::radians(upper);
            definition.enableMotor = component->enableMotor;
            definition.motorSpeed = glm::radians(component->motorSpeed);
            definition.maxMotorTorque = component->maxMotorForce;
            definition.enableSpring = component->enableSpring;
            definition.hertz = component->frequency; definition.dampingRatio = component->dampingRatio;
            definition.collideConnected = component->collideConnected;
            definition.userData = component;
            entry.id = b2CreateRevoluteJoint(impl.world, &definition);
            break;
        }
        case Engine::Components::Joint2D::Type::Slider:
        {
            b2PrismaticJointDef definition = b2DefaultPrismaticJointDef();
            definition.bodyIdA = bodyA; definition.bodyIdB = bodyB;
            definition.localAnchorA = localA; definition.localAnchorB = localB;
            definition.localAxisA = localAxis;
            definition.referenceAngle = referenceAngle;
            definition.enableLimit = component->enableLimit;
            definition.lowerTranslation = lower; definition.upperTranslation = upper;
            definition.enableMotor = component->enableMotor;
            definition.motorSpeed = component->motorSpeed;
            definition.maxMotorForce = component->maxMotorForce;
            definition.enableSpring = component->enableSpring;
            definition.hertz = component->frequency; definition.dampingRatio = component->dampingRatio;
            definition.collideConnected = component->collideConnected;
            definition.userData = component;
            entry.id = b2CreatePrismaticJoint(impl.world, &definition);
            break;
        }
        case Engine::Components::Joint2D::Type::Distance:
        {
            b2DistanceJointDef definition = b2DefaultDistanceJointDef();
            definition.bodyIdA = bodyA; definition.bodyIdB = bodyB;
            definition.localAnchorA = localA; definition.localAnchorB = localB;
            definition.length = component->length > 0.f ? component->length
                : std::max(glm::length(connectedWorld - anchorWorld), 0.01f);
            definition.enableLimit = component->enableLimit;
            definition.minLength = std::max(lower, 0.f); definition.maxLength = std::max(upper, 0.f);
            definition.enableMotor = component->enableMotor;
            definition.motorSpeed = component->motorSpeed;
            definition.maxMotorForce = component->maxMotorForce;
            definition.enableSpring = component->enableSpring;
            definition.hertz = component->frequency; definition.dampingRatio = component->dampingRatio;
            definition.collideConnected = component->collideConnected;
            definition.userData = component;
            entry.id = b2CreateDistanceJoint(impl.world, &definition);
            break;
        }
        case Engine::Components::Joint2D::Type::Weld:
        {
            b2WeldJointDef definition = b2DefaultWeldJointDef();
            definition.bodyIdA = bodyA; definition.bodyIdB = bodyB;
            definition.localAnchorA = localA; definition.localAnchorB = localB;
            definition.referenceAngle = referenceAngle;
            definition.linearHertz = hertz; definition.angularHertz = hertz;
            definition.linearDampingRatio = component->dampingRatio;
            definition.angularDampingRatio = component->dampingRatio;
            definition.collideConnected = component->collideConnected;
            definition.userData = component;
            entry.id = b2CreateWeldJoint(impl.world, &definition);
            break;
        }
        case Engine::Components::Joint2D::Type::Wheel:
        {
            b2WheelJointDef definition = b2DefaultWheelJointDef();
            definition.bodyIdA = bodyA; definition.bodyIdB = bodyB;
            definition.localAnchorA = localA; definition.localAnchorB = localB;
            definition.localAxisA = localAxis;
            definition.enableLimit = component->enableLimit;
            definition.lowerTranslation = lower; definition.upperTranslation = upper;
            definition.enableMotor = component->enableMotor;
            definition.motorSpeed = glm::radians(component->motorSpeed);
            definition.maxMotorTorque = component->maxMotorForce;
            definition.enableSpring = component->enableSpring;
            definition.hertz = component->frequency; definition.dampingRatio = component->dampingRatio;
            definition.collideConnected = component->collideConnected;
            definition.userData = component;
            entry.id = b2CreateWheelJoint(impl.world, &definition);
            break;
        }
        }
        b2Body_SetAwake(bodyB, true);
    }
    for (auto at = impl.joints.begin(); at != impl.joints.end();)
    {
        if (at->second.seen) { ++at; continue; }
        if (b2Joint_IsValid(at->second.id)) b2DestroyJoint(at->second.id);
        at = impl.joints.erase(at);
    }

    // Fixed steps.
    uint32_t steps = 0;
    while (steps < frameSteps)
    {
        b2World_Step(impl.world, fixedStep, subSteps);
        impl.CollectEvents();
        impl.accumulator -= fixedStep;
        ++steps;
    }
    if (steps) impl.SettleRefreshed();
    ++impl.frame;
    for (const KinematicTarget& target : kinematicTargets)
    {
        if (!b2Body_IsValid(target.id)) continue;
        b2Body_SetLinearVelocity(target.id, { 0.f, 0.f });
        b2Body_SetAngularVelocity(target.id, 0.f);
        b2Body_SetTransform(target.id, ToB2(target.pose.position), b2MakeRot(target.pose.angle));
    }
    // Behind by more than the cap (a stall): drop the rest instead of catching up for frames.
    if (impl.accumulator >= fixedStep) impl.accumulator = std::fmod(impl.accumulator, fixedStep);
    impl.stats.steps += steps;
    impl.stats.lastSubsteps = steps;

    // Dynamic bodies move their objects.
    if (steps)
        for (auto& [serial, body] : impl.bodies)
        {
            if (!body.component || !body.object || b2Body_GetType(body.id) != b2_dynamicBody) continue;
            Engine::Core::Object* object = body.object;
            const b2Transform transform = b2Body_GetTransform(body.id);
            const glm::mat4 world = object->transform.GetWorldMatrix();
            const Pose pose = PoseOf(world);
            const glm::vec2 position = ToGlm(transform.p);
            const float angle = b2Rot_GetAngle(transform.q);
            if (glm::all(glm::lessThan(glm::abs(position - pose.position), glm::vec2(1e-6f))) &&
                std::abs(angle - pose.angle) < 1e-6f)
                continue;
            if (!object->Parent)
            {
                object->transform.position.x = position.x;
                object->transform.position.y = position.y;
                object->transform.rotation.z += angle - pose.angle;
            }
            else
            {
                // Through the parent: the new world frame times the old frame-relative rest (scale, z, tilt).
                const glm::mat4 newWorld = FrameOf({ position, angle }) * glm::inverse(FrameOf(pose)) * world;
                const glm::mat4 local = glm::inverse(object->Parent->transform.GetWorldMatrix()) * newWorld;
                object->transform.position.x = local[3].x;
                object->transform.position.y = local[3].y;
                object->transform.rotation.z += angle - pose.angle;
            }
            object->transform.MarkDirty();
            body.syncedRevision = object->transform.GetWorldRevision();
        }

    DispatchEvents();
    if (created || removed)
        EngineLog(EngineLogLevel::Info, "[Physics2D] " + std::to_string(impl.bodies.size()) + " bodies, " +
            std::to_string(impl.colliders.size()) + " colliders (" + std::to_string(created) + " added, " +
            std::to_string(removed) + " removed, " + std::to_string(rebuilt) + " shapes rebuilt)");
    impl.stats.lastRebuilt = rebuilt;
    impl.stats.rebuilt += rebuilt;
    impl.stats.lastStepMilliseconds =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
}

void World::DispatchEvents()
{
    Impl& impl = *m_impl;
    if (impl.events.empty()) return;
    const std::vector<Impl::Event> events = std::move(impl.events);
    impl.events.clear();
    const auto bodyOf = [&](const Collider2D* collider) -> RigidBody2D*
    {
        const auto entry = impl.colliders.find(collider->physicsSerial);
        if (entry == impl.colliders.end() || entry->second.ownBody) return nullptr;
        const auto body = impl.bodies.find(entry->second.bodySerial);
        return body != impl.bodies.end() ? body->second.component : nullptr;
    };
    // The scripts on the collider's object and, when it is another, its body's.
    const auto tell = [&](Collider2D* self, Collider2D* other, const Impl::Event& event, bool selfIsA)
    {
        if (!self || !self->Owner) return;
        Contact2D contact;
        contact.collider = self;
        contact.otherCollider = other;
        contact.other = other ? other->Owner : nullptr;
        contact.otherBody = other ? bodyOf(other) : nullptr;
        if (contact.otherBody) contact.other = contact.otherBody->Owner;
        contact.point = event.point;
        contact.normal = selfIsA ? event.normal : -event.normal;
        contact.trigger = event.trigger;
        Engine::Core::Object* objects[2] = { self->Owner, nullptr };
        if (RigidBody2D* body = bodyOf(self); body && body->Owner != self->Owner) objects[1] = body->Owner;
        for (Engine::Core::Object* object : objects)
        {
            if (!object) continue;
            const std::vector<Engine::Core::Component*> components(object->Components.begin(), object->Components.end());
            for (Engine::Core::Component* component : components)
            {
                auto* script = dynamic_cast<Engine::Core::Script*>(component);
                if (!script) continue;
                if (event.trigger) event.enter ? script->OnTriggerEnter2D(contact) : script->OnTriggerExit2D(contact);
                else event.enter ? script->OnCollisionEnter2D(contact) : script->OnCollisionExit2D(contact);
            }
        }
    };
    for (const Impl::Event& event : events)
    {
        const std::string a = event.a && event.a->Owner ? ObjectName(event.a->Owner) : "(removed)";
        const std::string b = event.b && event.b->Owner ? ObjectName(event.b->Owner) : "(removed)";
        impl.recent.push_back("frame " + std::to_string(impl.frame) + ": " + a + (event.enter ? " entered " : " left ") + b +
            (event.trigger ? " (trigger)" : " (collision)"));
        while (impl.recent.size() > 64) impl.recent.pop_front();
        tell(event.a, event.b, event, true);
        tell(event.b, event.a, event, false);
    }
}

std::vector<std::string> World::RecentEvents() const
{
    return { m_impl->recent.begin(), m_impl->recent.end() };
}

std::vector<Collider2D*> World::GetTouching(const Collider2D& collider) const
{
    std::vector<Collider2D*> touching;
    for (const auto& [key, pair] : m_impl->pairs)
    {
        if (pair.count <= 0) continue;
        if (pair.low == &collider) touching.push_back(pair.high);
        else if (pair.high == &collider) touching.push_back(pair.low);
    }
    return touching;
}

namespace
{
b2QueryFilter QueryFilter(uint32_t mask)
{
    b2QueryFilter filter = b2DefaultQueryFilter();
    filter.categoryBits = UINT64_MAX;
    filter.maskBits = mask == ~0u ? UINT64_MAX : static_cast<uint64_t>(mask);
    return filter;
}

struct RayContext
{
    std::vector<RaycastHit2D> hits;
    float length = 0.f;
};

float CollectRay(b2ShapeId shape, b2Vec2 point, b2Vec2 normal, float fraction, void* context)
{
    auto& ray = *static_cast<RayContext*>(context);
    RaycastHit2D hit;
    hit.collider = static_cast<Collider2D*>(b2Shape_GetUserData(shape));
    hit.object = hit.collider ? hit.collider->Owner : nullptr;
    hit.body = static_cast<RigidBody2D*>(b2Body_GetUserData(b2Shape_GetBody(shape)));
    hit.point = { point.x, point.y };
    hit.normal = { normal.x, normal.y };
    hit.distance = fraction * ray.length;
    ray.hits.push_back(hit);
    return 1.f;
}

bool CollectOverlap(b2ShapeId shape, void* context)
{
    auto& found = *static_cast<std::vector<Collider2D*>*>(context);
    if (auto* collider = static_cast<Collider2D*>(b2Shape_GetUserData(shape)))
        if (std::find(found.begin(), found.end(), collider) == found.end()) found.push_back(collider);
    return true;
}
}

std::vector<RaycastHit2D> World::RaycastAll(const glm::vec2& origin, const glm::vec2& direction, float distance,
    uint32_t mask) const
{
    if (!m_impl->Valid() || glm::length(direction) < 1e-6f || distance <= 0.f) return {};
    RayContext ray;
    ray.length = distance;
    const glm::vec2 translation = glm::normalize(direction) * distance;
    b2World_CastRay(m_impl->world, ToB2(origin), ToB2(translation), QueryFilter(mask), CollectRay, &ray);
    std::sort(ray.hits.begin(), ray.hits.end(),
        [](const RaycastHit2D& a, const RaycastHit2D& b) { return a.distance < b.distance; });
    return ray.hits;
}

std::optional<RaycastHit2D> World::Raycast(const glm::vec2& origin, const glm::vec2& direction, float distance,
    uint32_t mask) const
{
    const std::vector<RaycastHit2D> hits = RaycastAll(origin, direction, distance, mask);
    if (hits.empty()) return std::nullopt;
    return hits.front();
}

std::vector<Collider2D*> World::OverlapPoint(const glm::vec2& point, uint32_t mask) const
{
    std::vector<Collider2D*> found;
    if (!m_impl->Valid()) return found;
    struct Context { std::vector<Collider2D*>* found; b2Vec2 point; } context { &found, ToB2(point) };
    const b2AABB box { { point.x - 1e-4f, point.y - 1e-4f }, { point.x + 1e-4f, point.y + 1e-4f } };
    b2World_OverlapAABB(m_impl->world, box, QueryFilter(mask), [](b2ShapeId shape, void* data)
    {
        auto& context = *static_cast<Context*>(data);
        if (b2Shape_TestPoint(shape, context.point)) CollectOverlap(shape, context.found);
        return true;
    }, &context);
    return found;
}

std::vector<Collider2D*> World::OverlapCircle(const glm::vec2& center, float radius, uint32_t mask) const
{
    std::vector<Collider2D*> found;
    if (!m_impl->Valid()) return found;
    const b2Vec2 point = ToB2(center);
    const b2ShapeProxy proxy = b2MakeProxy(&point, 1, std::max(radius, 0.f));
    b2World_OverlapShape(m_impl->world, &proxy, QueryFilter(mask), CollectOverlap, &found);
    return found;
}

std::vector<Collider2D*> World::OverlapBox(const glm::vec2& center, const glm::vec2& size, float angle,
    uint32_t mask) const
{
    std::vector<Collider2D*> found;
    if (!m_impl->Valid()) return found;
    const glm::vec2 half = glm::abs(size) * 0.5f;
    const float c = std::cos(angle), s = std::sin(angle);
    b2Vec2 corners[4];
    const glm::vec2 local[4] = { { -half.x, -half.y }, { half.x, -half.y }, { half.x, half.y }, { -half.x, half.y } };
    for (int index = 0; index < 4; ++index)
        corners[index] = ToB2(center + glm::vec2(c * local[index].x - s * local[index].y, s * local[index].x + c * local[index].y));
    const b2ShapeProxy proxy = b2MakeProxy(corners, 4, 0.f);
    b2World_OverlapShape(m_impl->world, &proxy, QueryFilter(mask), CollectOverlap, &found);
    return found;
}

bool World::JointAnchors(const Engine::Components::Joint2D& joint, glm::vec2& anchor, glm::vec2& connected)
{
    if (!joint.Owner) return false;
    anchor = glm::vec2(joint.Owner->transform.GetWorldMatrix() * glm::vec4(glm::vec2(joint.anchor), 0.f, 1.f));
    connected = anchor;
    if (joint.autoConnectedAnchor) return true;
    auto* other = joint.connectedBody.IsAssigned()
        ? Engine::Core::ResolveComponentReference<RigidBody2D>(joint.Owner, joint.connectedBody) : nullptr;
    connected = other && other->Owner
        ? glm::vec2(other->Owner->transform.GetWorldMatrix() * glm::vec4(glm::vec2(joint.connectedAnchor), 0.f, 1.f))
        : glm::vec2(joint.connectedAnchor);
    return true;
}

float World::JointAngle(const Engine::Components::Joint2D& joint) const
{
    const auto found = m_impl->joints.find(joint.physicsSerial);
    if (found == m_impl->joints.end() || found->second.component != &joint || !b2Joint_IsValid(found->second.id) ||
        joint.GetType() != Engine::Components::Joint2D::Type::Hinge)
        return 0.f;
    return b2RevoluteJoint_GetAngle(found->second.id);
}

glm::vec2 World::JointForce(const Engine::Components::Joint2D& joint) const
{
    const auto found = m_impl->joints.find(joint.physicsSerial);
    if (found == m_impl->joints.end() || found->second.component != &joint || !b2Joint_IsValid(found->second.id))
        return glm::vec2(0.f);
    return ToGlm(b2Joint_GetConstraintForce(found->second.id));
}

std::string World::JointNote(const Engine::Components::Joint2D& joint) const
{
    const auto found = m_impl->joints.find(joint.physicsSerial);
    return found != m_impl->joints.end() && found->second.component == &joint ? found->second.note : std::string();
}

bool World::GetBodyBounds(const RigidBody2D& body, glm::vec2& minimum, glm::vec2& maximum) const
{
    const uint64_t stored = BodyOf(body);
    if (!stored) return false;
    const b2BodyId id = b2LoadBodyId(stored);
    b2ShapeId shapes[16];
    const int count = b2Body_GetShapes(id, shapes, 16);
    bool any = false;
    for (int index = 0; index < count; ++index)
    {
        if (b2Shape_IsSensor(shapes[index])) continue;
        const b2AABB box = b2Shape_GetAABB(shapes[index]);
        minimum = any ? glm::min(minimum, ToGlm(box.lowerBound)) : ToGlm(box.lowerBound);
        maximum = any ? glm::max(maximum, ToGlm(box.upperBound)) : ToGlm(box.upperBound);
        any = true;
    }
    return any;
}
}
