#pragma once

// Short ways to build a scenario on Engine::Dynamics, for its tests and times.
#include "Core/Physics/Dynamics/SoftBody.h"
#include "Core/Physics/Dynamics/World.h"
#include "Core/Threading/JobScheduler.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

namespace Sims
{
using namespace Engine::Dynamics;

struct Part
{
    ShapeType type = ShapeType::Box;
    Vec3 half { .5f };                 // box; sphere, capsule and cylinder: x radius, y half height
    Pose pose;
    std::vector<Vec3> points;          // hull and mesh
    std::vector<uint32_t> indices;
};
inline Part Box(const Vec3& half, const Pose& pose = {}) { return { ShapeType::Box, half, pose, {}, {} }; }
inline Part Ball(float r, const Pose& pose = {}) { return { ShapeType::Sphere, Vec3(r), pose, {}, {} }; }
inline Part Capsule(float r, float half, const Pose& pose = {}) { return { ShapeType::Capsule, { r, half, r }, pose, {}, {} }; }
inline Part Cylinder(float r, float half, const Pose& pose = {}) { return { ShapeType::Cylinder, { r, half, r }, pose, {}, {} }; }
inline Part Hull(std::vector<Vec3> points) { return { ShapeType::Hull, Vec3(1), {}, std::move(points), {} }; }
inline Part Mesh(std::vector<Vec3> points, std::vector<uint32_t> indices)
{ return { ShapeType::TriangleMesh, Vec3(1), {}, std::move(points), std::move(indices) }; }

struct BodySpec
{
    std::vector<Part> parts;
    Motion motion = Motion::Dynamic;
    Pose pose;
    float mass = 1.f, friction = .5f, restitution = 0.f, linearDamping = 0.f, angularDamping = 0.f;
    Vec3 velocity { 0.f }, spin { 0.f }, gravity { 0.f, -9.81f, 0.f };
    bool trigger = false, continuous = false, allowSleep = true;
    int layer = 1, mask = -1;
    glm::bvec3 frozenPosition { false }, frozenRotation { false };
};

inline std::vector<std::array<int, 3>> GridFaces(int n)
{
    std::vector<std::array<int, 3>> faces;
    for (int z = 0; z + 1 < n; ++z)
        for (int x = 0; x + 1 < n; ++x)
        {
            const int a = z * n + x;
            faces.push_back({ a, a + n, a + 1 });
            faces.push_back({ a + 1, a + n, a + n + 1 });
        }
    return faces;
}
inline std::vector<int> FixedNodes(int n, int fixed)   // 0 none, 1 one side, 2 all four corners, 3 the border
{
    std::vector<int> nodes;
    for (int i = 0; i < n * n; ++i)
    {
        const int x = i % n, z = i / n;
        const bool sideX = x == 0 || x == n - 1, sideZ = z == 0 || z == n - 1;
        if ((fixed == 1 && z == 0) || (fixed == 2 && sideX && sideZ) || (fixed == 3 && (sideX || sideZ))) nodes.push_back(i);
    }
    return nodes;
}

class Sim
{
public:
    struct Hit { int body; float fraction; Vec3 normal; };
    explicit Sim(bool threads = false)
    {
        // For trying other settings on every scenario at once.
        const auto tune = [](const char* name, auto& value) { if (const char* text = std::getenv(name)) value = std::decay_t<decltype(value)>(std::atof(text)); };
        tune("DYNAMICS_SUBSTEPS", world.settings.substeps);
        tune("DYNAMICS_CONTACT_HERTZ", world.settings.contactHertz);
        tune("DYNAMICS_CONTACT_DAMPING", world.settings.contactDamping);
        tune("DYNAMICS_JOINT_HERTZ", world.settings.jointHertz);
        tune("DYNAMICS_JOINT_DAMPING", world.settings.jointDamping);
        tune("DYNAMICS_SLOP", world.settings.slop);
        if (threads)
            world.parallel.run = [](void*, size_t count, size_t grain, ParallelRunner::Body body, void* context)
            {
                const size_t pieces = (count + grain - 1) / grain;
                Engine::Threading::JobScheduler::Get().For(pieces, 1, [&](size_t piece)
                    { body(context, piece * grain, std::min(count, (piece + 1) * grain)); });
            };
    }
    static ShapePtr MakeShape(const Part& part)
    {
        switch (part.type)
        {
        case ShapeType::Sphere: return std::make_shared<SphereShape>(part.half.x);
        case ShapeType::Capsule: return std::make_shared<CapsuleShape>(part.half.x, part.half.y);
        case ShapeType::Cylinder: return std::make_shared<CylinderShape>(part.half.x, part.half.y);
        case ShapeType::Hull: return HullShape::Create(part.points);
        case ShapeType::TriangleMesh: return TriangleMeshShape::Create(part.points, part.indices);
        default: return std::make_shared<BoxShape>(part.half);
        }
    }
    int Add(const BodySpec& s)
    {
        BodySettings b;
        std::vector<CompoundShape::Child> children;
        for (const Part& part : s.parts) children.push_back({ part.pose, MakeShape(part) });
        b.shape = children.size() == 1 && children[0].pose.p == Vec3(0.f) && children[0].pose.q == Quat(1, 0, 0, 0)
            ? children[0].shape : CompoundShape::Create(std::move(children));
        b.motion = s.motion; b.pose = s.pose; b.mass = s.mass; b.friction = s.friction; b.restitution = s.restitution;
        b.linearDamping = s.linearDamping; b.angularDamping = s.angularDamping; b.gravity = s.gravity;
        b.linearVelocity = s.velocity; b.angularVelocity = s.spin; b.trigger = s.trigger; b.continuous = s.continuous;
        b.allowSleep = s.allowSleep; b.layer = uint32_t(s.layer); b.mask = uint32_t(s.mask);
        b.user = reinterpret_cast<void*>(bodies.size() + 1);
        bodies.push_back(world.CreateBody(b));
        bodies.back()->SetFrozen(s.frozenPosition, s.frozenRotation);
        return int(bodies.size()) - 1;
    }
    // -1: the world.
    void Join(const JointSettings& settings, int a, int b)
    {
        JointSettings s = settings;
        s.a = a < 0 ? nullptr : bodies[a];
        s.b = b < 0 ? nullptr : bodies[b];
        world.CreateJoint(s);
    }
    void Step(float seconds = 1.f / 60.f) { world.Step(seconds); }
    void Run(float seconds) { for (int i = 0, n = int(std::lround(seconds * 60.f)); i < n; ++i) Step(); }
    Pose GetPose(int i) const { return bodies[i]->GetPose(); }
    void SetPose(int i, const Pose& pose) { bodies[i]->SetPose(pose); }
    Vec3 Velocity(int i) const { return bodies[i]->LinearVelocity(); }
    Vec3 Spin(int i) const { return bodies[i]->AngularVelocity(); }
    void Force(int i, const Vec3& force) { bodies[i]->AddForce(force); }
    bool Awake(int i) const { return bodies[i]->Awake(); }
    bool Touching(int a, int b) const
    {
        for (uint32_t index : bodies[a]->Contacts())
        {
            const Contact& c = world.GetContact(index);
            if (c.touching && (c.a == bodies[b] || c.b == bodies[b])) return true;
        }
        return false;
    }
    void Remove(int i) { world.DestroyBody(bodies[i]); bodies[i] = nullptr; }
    static std::vector<Hit> Convert(const std::vector<RayHit>& hits)
    {
        std::vector<Hit> result;
        for (const RayHit& hit : hits)
            result.push_back({ hit.body ? int(reinterpret_cast<size_t>(hit.body->User())) - 1 : -1, hit.fraction, hit.normal });
        std::sort(result.begin(), result.end(), [](const Hit& a, const Hit& b) { return a.fraction < b.fraction; });
        return result;
    }
    std::vector<Hit> Ray(const Vec3& from, const Vec3& to) const
    { std::vector<RayHit> hits; world.RayCast(from, to - from, ~0u, hits); return Convert(hits); }
    std::vector<Hit> Sweep(const Vec3& from, const Vec3& to, float radius) const
    { std::vector<RayHit> hits; world.SphereCast(from, to - from, radius, ~0u, hits); return Convert(hits); }
    // A square cloth of n by n nodes in the plane y = height; fixed as FixedNodes says.
    void Cloth(int n, float spacing, float height, float mass, int fixed, int iterations, float margin)
    {
        SoftBodySettings s;
        for (int i = 0; i < n * n; ++i) s.nodes.push_back({ (i % n - .5f * (n - 1)) * spacing, height, (i / n - .5f * (n - 1)) * spacing });
        s.faces = GridFaces(n);
        s.mass = mass; s.iterations = iterations; s.margin = margin; s.damping = .01f; s.bendStiffness = .1f;
        cloth = world.CreateSoftBody(std::move(s));
        for (int node : FixedNodes(n, fixed)) cloth->Fix(node);
    }
    std::vector<Vec3> ClothNodes() const
    { std::vector<Vec3> p; for (const auto& node : cloth->Nodes()) p.push_back(node.position); return p; }

    World world;
    std::vector<Body*> bodies;
    SoftBody* cloth = nullptr;
};
}
