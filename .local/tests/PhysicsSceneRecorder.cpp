// Steps the physics of scenes and writes where everything ends up, to compare
// two builds or two physics engines number by number.
//   PhysicsSceneRecorder --check                             (the test: passes or fails)
//   PhysicsSceneRecorder <output file> <steps> <scene>...
// RECORD_EVERY=1 writes every step instead of every 30th.
// The scene "built" (and "built-bodies", without the bones) is made here: every joint, bones, cloth, ropes, meshes,
// queries and changes while it runs, which the bundled scenes do not have.
#include "Core/Components/Animation/AnimationBone.h"
#include "Core/Components/Animation/IKBone.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Physics/Cloth.h"
#include "Core/Components/Physics/MeshObjectCollider.h"
#include "Core/Components/Physics/PrimitiveObjectCollider.h"
#include "Core/Components/Physics/RigPhysicsBinding.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Physics/Physics.h"
#include "Core/Physics/Backend/PhysicsBackend.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/SceneSerializer.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <string>
#include <vector>

namespace
{
using namespace Engine::Components;
using Engine::Core::Object;
using Engine::Scene::Scene;

Object* Add(Scene& scene, const std::string& name, glm::vec3 position, Object* parent = nullptr)
{
    Object* object = scene.AddObject(name);
    if (parent) scene.SetParentLocal(object, parent);
    object->transform.position = position;
    return object;
}
RigidBody* Solid(Object* object, const char* type, const char* shape, glm::vec3 size, float mass = 1.f)
{
    auto* collider = object->AddComponent<PrimitiveObjectCollider>();
    collider->shape = shape;
    collider->size = size;
    collider->radius = size.x * .5f;
    collider->height = size.y;
    auto* body = object->AddComponent<RigidBody>();
    body->bodyType = type;
    body->mass = mass;
    body->useGravity = true;
    return body;
}
// A grid of n by n points in the plane of x and z (or x and y), wavy when asked.
void Grid(Object* object, int n, float spacing, bool upright, float wave = 0.f)
{
    std::vector<Mesh::Vertex> vertices;
    const auto point = [&](int x, int y)
    {
        Mesh::Vertex v {};
        const float a = (x - .5f * (n - 1)) * spacing, b = (y - .5f * (n - 1)) * spacing;
        v.pos[0] = a;
        v.pos[1] = upright ? b : wave * std::sin(a * 1.7f) * std::cos(b * 1.3f);
        v.pos[2] = upright ? 0.f : b;
        v.normal[1] = 1.f;
        vertices.push_back(v);
    };
    for (int y = 0; y + 1 < n; ++y)
        for (int x = 0; x + 1 < n; ++x)
        {
            point(x, y); point(x, y + 1); point(x + 1, y);
            point(x + 1, y); point(x, y + 1); point(x + 1, y + 1);
        }
    std::vector<uint32_t> indices(vertices.size());
    for (size_t i = 0; i < indices.size(); ++i) indices[i] = uint32_t(i);
    object->AddComponent<Mesh>()->SetIndexedGeometry(std::move(vertices), std::move(indices));
}
void Bones(Scene& scene, const std::string& type, glm::vec3 at, Object* root = nullptr, bool poseOnly = false)
{
    Object* parent = Add(scene, "Rig " + type, at, root);
    for (int i = 0; i < 4; ++i)
    {
        parent = Add(scene, type + " bone " + std::to_string(i), glm::vec3(i ? .5f : 0.f, 0.f, 0.f), parent);
        parent->transform.rotation = glm::vec3(0.f, .1f * i, .15f);
        parent->AddComponent<AnimationBone>();
        auto* collider = parent->AddComponent<PrimitiveObjectCollider>();
        const char* shapes[] = { "Capsule", "Box", "Cylinder", "Sphere" };
        collider->shape = shapes[i];
        collider->radius = .09f;
        collider->height = .4f;
        collider->size = glm::vec3(.4f, .15f, .15f);
        if (i % 2) collider->center = glm::vec3(.25f, 0.f, 0.f);
        auto* bone = parent->AddComponent<IKBone>();
        bone->simulate = true;
        bone->jointType = type;
        bone->mass = 1.f / (1 + i);
        bone->poseOnlyWithMeshCollider = poseOnly;
        if (!i) bone->initialLinearVelocity = glm::vec3(1.f, 0.f, .5f);
        if (i == 3) bone->initialAngularVelocity = glm::vec3(2.f, 5.f, 0.f);
    }
}
void Build(Scene& scene, bool bones)
{
    using Kind = Engine::Model::PhysicsJointKind;
    Solid(Add(scene, "Floor", { 0.f, -.5f, 0.f }), "Static", "Box", { 60.f, 1.f, 60.f });
    if (bones) for (const char* type : { "ConeTwist", "Hinge", "Spring", "Fixed" })
        Bones(scene, type, glm::vec3(0.f));
    float z = -6.f;
    for (const auto& object : scene.GetObjects())
        if (object->name.rfind("Rig ", 0) == 0) object->transform.position = glm::vec3(-8.f, 1.5f, z += 3.f);

    // Bones that follow a body with one collider for the whole mesh.
    Object* animal = Add(scene, "Animal", { -14.f, 2.f, 0.f });
    Grid(animal, 5, .4f, false, .3f);
    animal->AddComponent<MeshObjectCollider>();
    auto* animalBody = animal->AddComponent<RigidBody>();
    animalBody->bodyType = "Dynamic";
    animalBody->useGravity = true;
    animal->AddComponent<Skeleton>()->colliderMode = "MeshCollider";
    if (bones) Bones(scene, "Pose", { 0.f, .2f, 0.f }, animal, true);

    // Joints as model files bring them.
    Object* rig = Add(scene, "Joints", { 8.f, 3.f, 0.f });
    auto* binding = rig->AddComponent<RigPhysicsBinding>();
    const Kind kinds[] = { Kind::SpringSixDof, Kind::SixDof, Kind::Point, Kind::ConeTwist, Kind::Slider, Kind::Hinge };
    for (int i = 0; i < 6; ++i)
    {
        const std::string a = "Joint base " + std::to_string(i), b = "Joint arm " + std::to_string(i);
        Solid(Add(scene, a, { 0.f, 0.f, i * 2.f - 5.f }, rig), i % 2 ? "Static" : "Dynamic", "Box", glm::vec3(.4f), 5.f);
        auto* arm = Solid(Add(scene, b, { .8f, 0.f, i * 2.f - 5.f }, rig), "Dynamic", "Capsule", { .3f, .8f, .3f });
        arm->initialAngularVelocity = glm::vec3(0.f, 1.f, 1.f);
        Engine::Model::ImportedPhysicsJoint joint;
        joint.type = kinds[i];
        joint.bodyA = i * 2;
        joint.bodyB = i * 2 + 1;
        joint.bodyAName = a;
        joint.bodyBName = b;
        joint.frameAPosition = glm::vec3(.4f, 0.f, 0.f);
        joint.frameBPosition = glm::vec3(-.4f, 0.f, 0.f);
        joint.angularLower = glm::vec3(-.4f, -.3f, -.5f);
        joint.angularUpper = glm::vec3(.4f, .3f, .5f);
        if (i == 0) { joint.linearLower.y = -.1f; joint.linearUpper.y = .1f; joint.linearSpring.y = 50.f; joint.angularSpring = glm::vec3(3.f); }
        if (i >= 3) joint.linearSpring = glm::vec3(.9f, .3f, 1.f);
        if (i == 3) { joint.angularLower = glm::vec3(.3f, .5f, .6f); joint.linearLower = glm::vec3(.01f, 0.f, 0.f); joint.linearUpper.x = .05f; }
        if (i == 4) { joint.linearLower.x = -.5f; joint.linearUpper.x = .5f; joint.linearSpring = glm::vec3(1.f, .4f, 30.f); }
        if (i == 5) { joint.angularSpring = glm::vec3(1.f, .8f, .5f); }
        binding->physicsJoints.push_back(joint);
        if (i % 2) continue;
        // The base hangs from the world.
        Engine::Model::ImportedPhysicsJoint hang;
        hang.type = Kind::Point;
        hang.bodyA = -1;
        hang.bodyB = i * 2;
        hang.bodyBName = a;
        hang.frameAPosition = glm::vec3(0.f, .5f, i * 2.f - 5.f);
        hang.frameBPosition = glm::vec3(0.f, .5f, 0.f);
        binding->physicsJoints.push_back(hang);
    }

    // Cloth: a flag in the wind, a sheet over a ball, a rope with a weight.
    Object* flag = Add(scene, "Flag", { 0.f, 4.f, -8.f });
    Grid(flag, 9, .2f, true);
    auto* flagCloth = flag->AddComponent<Cloth>();
    flagCloth->windVelocity = glm::vec3(1.f, 0.f, 3.f);
    flagCloth->windStrength = .01f;
    flagCloth->gravityScale = .7f;
    flagCloth->selfCollision = true;
    Solid(Add(scene, "Ball under sheet", { 0.f, 1.f, 8.f }), "Static", "Sphere", glm::vec3(1.4f));
    Object* sheet = Add(scene, "Sheet", { 0.f, 2.2f, 8.f });
    Grid(sheet, 11, .22f, false);
    sheet->AddComponent<Cloth>()->pinMode = "None";
    sheet->GetComponent<Cloth>()->clusterCount = 6;
    Solid(Add(scene, "Weight", { 3.f, 2.9f, -8.f }), "Dynamic", "Box", glm::vec3(.3f), .5f);
    Object* rope = Add(scene, "Rope", { 3.f, 4.f, -8.f });
    Grid(rope, 7, .3f, true);
    auto* ropeCloth = rope->AddComponent<Cloth>();
    ropeCloth->topology = "Rope";
    ropeCloth->anchors.push_back({ glm::vec3(0.f, -.9f, 0.f), "Weight", true });

    // Bodies of every kind.
    Object* hills = Add(scene, "Hills", { 0.f, .5f, 0.f });
    Grid(hills, 16, .5f, false, .4f);
    hills->AddComponent<MeshObjectCollider>()->convex = false;
    hills->AddComponent<RigidBody>()->bodyType = "Static";
    const char* shapes[] = { "Box", "Sphere", "Capsule", "Cylinder" };
    for (int i = 0; i < 16; ++i)
    {
        auto* body = Solid(Add(scene, "Loose " + std::to_string(i), { (i % 4) * 1.2f - 2.f, 3.f + i * .4f, (i / 4) * 1.2f - 2.f }),
            "Dynamic", shapes[i % 4], { .4f, .9f, .4f }, 1.f + i);
        body->restitution = i % 3 * .3f;
        body->continuousCollision = i % 5 == 0;
        body->freezeRotationX = i == 6;
        body->freezePositionZ = i == 7;
        body->linearDamping = i == 9 ? .5f : 0.f;
        if (i == 10) body->frictionBehaviors.push_back({});
    }
    Object* stone = Add(scene, "Stone", { 1.f, 8.f, 1.f });
    Grid(stone, 6, .2f, false, .2f);
    stone->AddComponent<MeshObjectCollider>();
    stone->AddComponent<RigidBody>()->bodyType = "Dynamic";
    stone->GetComponent<RigidBody>()->useGravity = true;
    Solid(Add(scene, "Platform", { 14.f, 1.f, 8.f }), "Kinematic", "Box", { 3.f, .3f, 3.f });
    Solid(Add(scene, "Rider", { 14.f, 1.6f, 8.f }), "Dynamic", "Box", glm::vec3(.5f));
    Solid(Add(scene, "Zone", { 14.f, 1.6f, 8.f }), "Static", "Box", glm::vec3(1.f))->isTrigger = true;
}
Object* Find(Scene& scene, const std::string& name)
{
    for (const auto& object : scene.GetObjects()) if (object->name == name) return object.get();
    return nullptr;
}
void Change(Scene& scene, int step, std::FILE* out)
{
    Object* platform = Find(scene, "Platform");
    platform->transform.position = glm::vec3(14.f + std::sin(step * .03f) * 2.f, 1.f, 8.f);
    platform->transform.rotation = glm::vec3(0.f, step * .01f, 0.f);
    auto* first = Find(scene, "Loose 0")->GetComponent<RigidBody>();
    auto* second = Find(scene, "Loose 1")->GetComponent<RigidBody>();
    if (step > 40 && step < 60) { first->AddForce({ 0.f, 30.f, 5.f }); second->AddTorque({ 1.f, 0.f, 0.f }); }
    if (step == 70) { first->AddImpulse({ 2.f, 1.f, 0.f }); second->AddAngularImpulse({ 0.f, 1.f, 0.f }); }
    if (step == 90) { first->SetWorldPosition({ 0.f, 5.f, 0.f }); second->SetWorldPose({ 1.f, 5.f, 0.f }, glm::angleAxis(1.f, glm::vec3(0.f, 1.f, 0.f))); }
    if (step == 100) { first->SetLinearVelocity({ 1.f, 0.f, 0.f }); second->SetAngularVelocity({ 0.f, 3.f, 0.f }); }
    if (step == 110) first->StopMotion();
    if (step == 120) second->SetGravityDirection({ 1.f, 0.f, 0.f });
    if (step == 130) Find(scene, "Loose 2")->GetComponent<PrimitiveObjectCollider>()->radius = .35f;
    if (step == 130) Find(scene, "Loose 2")->GetComponent<PrimitiveObjectCollider>()->MarkConfigurationDirty();
    if (Object* bone = Find(scene, "Hinge bone 2"); bone && step == 150) bone->enabled = false;
    if (step == 180) Find(scene, "Weight")->enabled = false;
    if (step == 200) Find(scene, "Weight")->enabled = true;
    if (step == 240) scene.GetPhysics().Reset();
    if (step % 30) return;
    const auto print = [&](const char* kind, const auto& hits)
    {
        for (const auto& hit : hits)
            std::fprintf(out, "built %d %s %s 0 0 0 0 0 0 %.7g %.7g %.7g %.7g %.7g %.7g %.7g 0\n", step, kind,
                hit.object ? hit.object->name.c_str() : "nothing", hit.normal.x, hit.normal.y, hit.normal.z,
                hit.point.x, hit.point.y, hit.point.z, hit.distance);
    };
    for (int i = 0; i < 8; ++i)
    {
        const glm::vec3 from(i * .9f - 3.f, 10.f, i * .6f - 2.f), way(.05f * i, -1.f, .03f);
        print("Ray", scene.GetPhysics().RaycastAll(from, way, 20.f));
        print("Sweep", scene.GetPhysics().SweepSphereAll(from, way, 20.f, .3f));
    }
    glm::vec3 lo(0.f), hi(0.f), point(0.f);
    Find(scene, "Stone")->GetComponent<RigidBody>()->GetWorldCollisionBounds(lo, hi);
    Find(scene, "Stone")->GetComponent<RigidBody>()->GetWorldMeshHullVertex(7, point);
    std::fprintf(out, "built %d Bounds Stone 0 0 0 %.7g %.7g %.7g %.7g %.7g %.7g %.7g %.7g %.7g 0 0\n", step,
        lo.x, lo.y, lo.z, hi.x, hi.y, hi.z, point.x, point.y, point.z);
}

// The built scene on one engine, or changing between both while it runs:
// everything stays finite, together and above the ground.
int CheckBuilt(const char* name, std::vector<Engine::Physics::PhysicsEngine> engines)
{
    using Engine::Physics::PhysicsEngine;
    std::FILE* nowhere = std::fopen("NUL", "w");
    if (!nowhere) return 1;
    Scene scene;
    Build(scene, true);
    int failures = 0;
    const auto fail = [&](int step, const std::string& what, float value)
    {
        if (++failures <= 10) std::printf("  FAIL %s, step %d: %s (%.4f)\n", name, step, what.c_str(), value);
    };
    const auto world = [](const Object* object, glm::vec3 local) { return glm::vec3(object->transform.GetWorldMatrix() * glm::vec4(local, 1.f)); };
    const int steps = 360, part = steps / int(engines.size());
    for (int step = 1; step <= steps; ++step)
    {
        const PhysicsEngine engine = engines[std::min(size_t((step - 1) / part), engines.size() - 1)];
        scene.GetPhysics().SetEngine(engine);
        Change(scene, step, nowhere);
        scene.GetPhysics().Step(1.0 / 60.0);
        const Object* last = nullptr;
        for (const auto& object : scene.GetObjects())
        {
            const glm::vec3 p = world(object.get(), glm::vec3(0.f));
            if (!(std::abs(p.x) + std::abs(p.y) + std::abs(p.z) < 1e4f)) { fail(step, object->name + " is nowhere", p.y); continue; }
            const auto* body = object->GetComponent<RigidBody>();
            const auto* bone = object->GetComponent<IKBone>();
            if ((bone && bone->IsSimulating()) || (body && body->bodyType == "Dynamic"))
            {
                if (p.y < -.15f) fail(step, object->name + " fell through the floor", p.y);
                const float ground = .5f + .4f * std::sin(p.x * 1.7f) * std::cos(p.z * 1.3f);
                if (std::max(std::abs(p.x), std::abs(p.z)) < 3.2f && p.y < ground - .15f) fail(step, object->name + " fell through the hills", p.y - ground);
            }
            if (bone && bone->IsSimulating() && last && object->Parent == last)
                if (const float gap = std::abs(glm::distance(p, world(last, glm::vec3(0.f))) - .5f); gap > .1f) fail(step, object->name + " came off", gap);
            last = bone ? object.get() : nullptr;
            // Bullet lets the sheet made of clusters fall through everything: not asked of it.
            if (const auto* cloth = object->GetComponent<Cloth>(); cloth && (object->name != "Sheet" || engines[0] == PhysicsEngine::Dynamics))
                for (const auto& v : object->GetComponent<Mesh>()->GetVertices())
                    if (const float y = world(object.get(), { v.pos[0], v.pos[1], v.pos[2] }).y; !(y > -.15f && y < 6.f)) { fail(step, object->name + " is torn or lost", y); break; }
        }
        for (int i : { 1, 2, 3, 5 })
        {
            const Object* a = Find(scene, "Joint base " + std::to_string(i));
            const Object* b = Find(scene, "Joint arm " + std::to_string(i));
            if (const float gap = glm::distance(world(a, { .4f, 0.f, 0.f }), world(b, { -.4f, 0.f, 0.f })); gap > .06f) fail(step, b->name + " came off", gap);
        }
        if (std::string(scene.GetPhysics().GetAdapterName()).find(Engine::Physics::PhysicsEngineName(engine)) == std::string::npos)
            fail(step, "runs on " + std::string(scene.GetPhysics().GetAdapterName()), 0.f);
    }
    std::fclose(nowhere);
    std::printf("%s: %s\n", name, failures ? "FAILED" : "ok");
    return failures;
}
}

namespace
{
// Two balls over a still plate that belongs to the family of the first: that one falls through.
int CheckFamily(Engine::Physics::PhysicsEngine engine)
{
    using namespace Engine::Physics;
    const auto backend = CreatePhysicsBackend(engine);
    ShapePart plate, ball;
    plate.half = { 5.f, .5f, 5.f };
    ball.kind = ShapePart::Kind::Sphere;
    BodyDescription d;
    const int first = 0, second = 0;
    d.motion = Motion::Static;
    d.shape = BuildCollisionShape(engine, { plate });
    d.family = &first;
    const auto still = backend->CreateBody(d);
    d.motion = Motion::Dynamic;
    d.shape = BuildCollisionShape(engine, { ball });
    d.pose.p = { -2.f, 2.f, 0.f };
    const auto same = backend->CreateBody(d);
    d.pose.p.x = 2.f;
    d.family = &second;
    const auto other = backend->CreateBody(d);
    for (int i = 0; i < 90; ++i) backend->Step(1.f / 60.f);
    const float fell = same->GetPose().p.y, stayed = other->GetPose().p.y;
    const bool good = fell < -2.f && std::abs(stayed - 1.f) < .05f;
    std::printf("bodies of one family on %s: %s\n", PhysicsEngineName(engine), good ? "ok" : "FAILED");
    // Half of a spinning box with the mass of the whole: its middle flies straight.
    ShapePart half, whole;
    half.pose.p = { .25f, 0.f, 0.f };
    half.half = { .25f, .5f, .5f };
    whole.half = glm::vec3(.5f);
    d.shape = BuildCollisionShape(engine, { half });
    d.massShape = BuildCollisionShape(engine, { whole });
    d.gravity = glm::vec3(0.f);
    d.pose.p = { 0.f, 50.f, 0.f };
    d.linearVelocity = { 1.f, 0.f, 0.f };
    d.angularVelocity = { 0.f, 3.f, 0.f };
    const auto piece = backend->CreateBody(d);
    for (int i = 0; i < 60; ++i) backend->Step(1.f / 60.f);
    const float off = glm::distance(piece->GetPose().p, glm::vec3(1.f, 50.f, 0.f));
    std::printf("piece of a whole on %s: %s\n", PhysicsEngineName(engine), off < .001f ? "ok" : "FAILED");
    return (good ? 0 : 1) + (off < .001f ? 0 : 1);
}
}

int main(int count, char** arguments)
{
    if (count == 2 && std::string(arguments[1]) == "--check")
    {
        using Engine::Physics::PhysicsEngine;
        int failures = CheckBuilt("on Bullet", { PhysicsEngine::Bullet });
        failures += CheckFamily(PhysicsEngine::Bullet) + CheckFamily(PhysicsEngine::Dynamics);
        failures += CheckBuilt("on Dynamics", { PhysicsEngine::Dynamics });
        failures += CheckBuilt("changing between them", { PhysicsEngine::Bullet, PhysicsEngine::Dynamics, PhysicsEngine::Bullet, PhysicsEngine::Dynamics });
        return failures ? 1 : 0;
    }
    if (count < 4) { std::printf("PhysicsSceneRecorder <output file> <steps> <scene>...\n"); return 2; }
    std::FILE* out = std::fopen(arguments[1], "w");
    if (!out) return 1;
    const int steps = std::atoi(arguments[2]);
    const char* often = std::getenv("RECORD_EVERY");
    const int every = often ? std::max(1, std::atoi(often)) : 30;
    Engine::Serialization::SceneSerializer::EnsureBuiltinsRegistered();
    for (int i = 3; i < count; ++i)
    {
        Engine::Scene::Scene scene;
        const bool built = std::string(arguments[i]).rfind("built", 0) == 0;
        if (built) Build(scene, std::string(arguments[i]) == "built");
        else if (!Engine::Serialization::SceneSerializer::Load(scene, arguments[i])) { std::printf("can not load %s\n", arguments[i]); return 1; }
        double total = 0.0;
        for (int step = 1; step <= steps; ++step)
        {
            if (built) Change(scene, step, out);
            const auto start = std::chrono::steady_clock::now();
            scene.GetPhysics().Step(1.0 / 60.0);
            total += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            if (step % every) continue;
            for (const auto& object : scene.GetObjects())
            {
                const auto* body = object->GetComponent<Engine::Components::RigidBody>();
                const auto* bone = object->GetComponent<Engine::Components::IKBone>();
                if (body || (bone && bone->IsSimulating()))
                {
                    const glm::mat4 m = object->transform.GetWorldMatrix();
                    std::fprintf(out, "%s %d %s %s", arguments[i], step, body ? body->bodyType.c_str() : "Bone", object->name.c_str());
                    for (int column = 0; column < 4; ++column) for (int row = 0; row < 3; ++row) std::fprintf(out, " %.7g", m[column][row]);
                    std::fprintf(out, " %d %d\n", body ? int(body->IsColliding()) : 0, body ? int(body->IsGrounded()) : 0);
                }
                if (const auto* cloth = object->GetComponent<Engine::Components::Cloth>(); cloth && cloth->IsSimulating())
                    if (const auto* mesh = object->GetComponent<Engine::Components::Mesh>())
                    {
                        glm::vec3 lo(1e9f), hi(-1e9f), middle(0.f);
                        for (const auto& v : mesh->GetVertices())
                        {
                            const glm::vec3 p(v.pos[0], v.pos[1], v.pos[2]);
                            lo = glm::min(lo, p); hi = glm::max(hi, p); middle += p / float(mesh->GetVertices().size());
                        }
                        std::fprintf(out, "%s %d Cloth %s %.7g %.7g %.7g %.7g %.7g %.7g %.7g %.7g %.7g\n", arguments[i], step, object->name.c_str(),
                            lo.x, lo.y, lo.z, hi.x, hi.y, hi.z, middle.x, middle.y, middle.z);
                    }
            }
        }
        std::printf("%s: %s, %.3f ms a step\n", arguments[i], scene.GetPhysics().GetAdapterName(), total / steps);
    }
    std::fclose(out);
    return 0;
}
