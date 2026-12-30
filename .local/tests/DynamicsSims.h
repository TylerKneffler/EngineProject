#pragma once

// One small interface over Bullet and Engine::Dynamics, so that a scenario is
// written once and runs in both. Bullet is set up as the engine's backend
// uses it: one compound per body, the sequential impulse solver with ten
// iterations, one step of a sixtieth of a second, no substeps.
#include "Core/Physics/Dynamics/SoftBody.h"
#include "Core/Physics/Dynamics/World.h"
#include "Core/Threading/JobScheduler.h"
#include <BulletCollision/CollisionShapes/btShapeHull.h>
#include <BulletSoftBody/btSoftBodyHelpers.h>
#include <BulletSoftBody/btSoftBodyRigidBodyCollisionConfiguration.h>
#include <BulletSoftBody/btSoftRigidDynamicsWorld.h>
#include <btBulletDynamicsCommon.h>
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

struct Sim
{
    virtual ~Sim() = default;
    virtual const char* Name() const = 0;
    virtual int Add(const BodySpec& spec) = 0;
    virtual void Join(const JointSettings& settings, int a, int b) = 0;   // -1: the world
    virtual void Step(float seconds = 1.f / 60.f) = 0;
    virtual Pose GetPose(int body) const = 0;
    virtual void SetPose(int body, const Pose& pose) = 0;
    virtual Vec3 Velocity(int body) const = 0;
    virtual Vec3 Spin(int body) const = 0;
    virtual void Force(int body, const Vec3& force) = 0;
    virtual bool Awake(int body) const = 0;
    virtual bool Touching(int a, int b) const = 0;
    virtual void Remove(int body) = 0;
    struct Hit { int body; float fraction; Vec3 normal; };
    virtual std::vector<Hit> Ray(const Vec3& from, const Vec3& to) const = 0;
    virtual std::vector<Hit> Sweep(const Vec3& from, const Vec3& to, float radius) const = 0;
    // A square cloth of n by n nodes with the given spacing, in the plane y = height, all corners fixed when asked.
    virtual void Cloth(int n, float spacing, float height, float mass, int fixed, int iterations, float margin) = 0;
    virtual std::vector<Vec3> ClothNodes() const = 0;
    void Run(float seconds) { for (int i = 0, n = int(std::lround(seconds * 60.f)); i < n; ++i) Step(); }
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

class OwnSim final : public Sim
{
public:
    explicit OwnSim(bool threads = false)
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
    const char* Name() const override { return "Ours"; }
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
    int Add(const BodySpec& s) override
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
    void Join(const JointSettings& settings, int a, int b) override
    {
        JointSettings s = settings;
        s.a = a < 0 ? nullptr : bodies[a];
        s.b = b < 0 ? nullptr : bodies[b];
        world.CreateJoint(s);
    }
    void Step(float seconds) override { world.Step(seconds); }
    Pose GetPose(int i) const override { return bodies[i]->GetPose(); }
    void SetPose(int i, const Pose& pose) override { bodies[i]->SetPose(pose); }
    Vec3 Velocity(int i) const override { return bodies[i]->LinearVelocity(); }
    Vec3 Spin(int i) const override { return bodies[i]->AngularVelocity(); }
    void Force(int i, const Vec3& force) override { bodies[i]->AddForce(force); }
    bool Awake(int i) const override { return bodies[i]->Awake(); }
    bool Touching(int a, int b) const override
    {
        for (uint32_t index : bodies[a]->Contacts())
        {
            const Contact& c = world.GetContact(index);
            if (c.touching && (c.a == bodies[b] || c.b == bodies[b])) return true;
        }
        return false;
    }
    void Remove(int i) override { world.DestroyBody(bodies[i]); bodies[i] = nullptr; }
    static std::vector<Hit> Convert(const std::vector<RayHit>& hits)
    {
        std::vector<Hit> result;
        for (const RayHit& hit : hits)
            result.push_back({ hit.body ? int(reinterpret_cast<size_t>(hit.body->User())) - 1 : -1, hit.fraction, hit.normal });
        std::sort(result.begin(), result.end(), [](const Hit& a, const Hit& b) { return a.fraction < b.fraction; });
        return result;
    }
    std::vector<Hit> Ray(const Vec3& from, const Vec3& to) const override
    { std::vector<RayHit> hits; world.RayCast(from, to - from, ~0u, hits); return Convert(hits); }
    std::vector<Hit> Sweep(const Vec3& from, const Vec3& to, float radius) const override
    { std::vector<RayHit> hits; world.SphereCast(from, to - from, radius, ~0u, hits); return Convert(hits); }
    void Cloth(int n, float spacing, float height, float mass, int fixed, int iterations, float margin) override
    {
        SoftBodySettings s;
        for (int i = 0; i < n * n; ++i) s.nodes.push_back({ (i % n - .5f * (n - 1)) * spacing, height, (i / n - .5f * (n - 1)) * spacing });
        s.faces = GridFaces(n);
        s.mass = mass; s.iterations = iterations; s.margin = margin; s.damping = .01f; s.bendStiffness = .1f;
        cloth = world.CreateSoftBody(std::move(s));
        for (int node : FixedNodes(n, fixed)) cloth->Fix(node);
    }
    std::vector<Vec3> ClothNodes() const override
    { std::vector<Vec3> p; for (const auto& node : cloth->Nodes()) p.push_back(node.position); return p; }

    World world;
    std::vector<Body*> bodies;
    SoftBody* cloth = nullptr;
};

inline btVector3 B(const Vec3& v) { return { v.x, v.y, v.z }; }
inline Vec3 G(const btVector3& v) { return { v.x(), v.y(), v.z() }; }
inline btTransform B(const Pose& p) { return btTransform(btQuaternion(p.q.x, p.q.y, p.q.z, p.q.w), B(p.p)); }

class BulletSim final : public Sim
{
public:
    BulletSim() : dispatcher(&configuration), world(&dispatcher, &broadphase, &solver, &configuration)
    {
        world.setGravity({ 0, -9.81f, 0 });
        info.m_broadphase = &broadphase;
        info.m_dispatcher = &dispatcher;
        info.m_gravity = world.getGravity();
        info.m_sparsesdf.Initialize();
    }
    ~BulletSim() override
    {
        if (cloth) world.removeSoftBody(cloth.get());
        for (auto& joint : joints) if (joint) world.removeConstraint(joint.get());
        for (auto& body : bodies) if (body) world.removeRigidBody(body.get());
    }
    const char* Name() const override { return "Bullet"; }
    btCollisionShape* MakeShape(const Part& part)
    {
        btCollisionShape* shape = nullptr;
        switch (part.type)
        {
        case ShapeType::Sphere: shape = new btSphereShape(part.half.x); break;
        case ShapeType::Capsule: shape = new btCapsuleShape(part.half.x, 2.f * part.half.y); break;
        case ShapeType::Cylinder: shape = new btCylinderShape(B(part.half)); break;
        case ShapeType::Hull:
        {
            auto* hull = new btConvexHullShape;
            for (const Vec3& p : part.points) hull->addPoint(B(p), false);
            hull->recalcLocalAabb();
            shape = hull;
            break;
        }
        case ShapeType::TriangleMesh:
        {
            meshes.push_back(std::make_unique<btTriangleMesh>());
            for (size_t i = 0; i + 2 < part.indices.size(); i += 3)
                meshes.back()->addTriangle(B(part.points[part.indices[i]]), B(part.points[part.indices[i + 1]]), B(part.points[part.indices[i + 2]]));
            shape = new btBvhTriangleMeshShape(meshes.back().get(), true);
            break;
        }
        default: shape = new btBoxShape(B(part.half));
        }
        shapes.emplace_back(shape);
        return shape;
    }
    int Add(const BodySpec& s) override
    {
        auto* compound = new btCompoundShape;
        shapes.emplace_back(compound);
        for (const Part& part : s.parts) compound->addChildShape(B(part.pose), MakeShape(part));
        const float mass = s.motion == Motion::Dynamic ? s.mass : 0.f;
        btVector3 inertia(0, 0, 0);
        if (mass > 0.f) compound->calculateLocalInertia(mass, inertia);
        states.push_back(std::make_unique<btDefaultMotionState>(B(s.pose)));
        auto body = std::make_unique<btRigidBody>(btRigidBody::btRigidBodyConstructionInfo(mass, states.back().get(), compound, inertia));
        if (s.motion == Motion::Kinematic)
        {
            body->setCollisionFlags(body->getCollisionFlags() | btCollisionObject::CF_KINEMATIC_OBJECT);
            body->setActivationState(DISABLE_DEACTIVATION);
        }
        if (!s.allowSleep) body->setActivationState(DISABLE_DEACTIVATION);
        if (s.trigger) body->setCollisionFlags(body->getCollisionFlags() | btCollisionObject::CF_NO_CONTACT_RESPONSE);
        body->setDamping(s.linearDamping, s.angularDamping);
        body->setFriction(s.friction);
        body->setRestitution(s.restitution);
        body->setLinearFactor({ float(!s.frozenPosition.x), float(!s.frozenPosition.y), float(!s.frozenPosition.z) });
        body->setAngularFactor({ float(!s.frozenRotation.x), float(!s.frozenRotation.y), float(!s.frozenRotation.z) });
        if (s.continuous)
        {
            btVector3 lo, hi;
            compound->getAabb(btTransform::getIdentity(), lo, hi);
            const btVector3 half = (hi - lo) * .5f;
            body->setCcdMotionThreshold(.001f);
            body->setCcdSweptSphereRadius(std::max(.1f, .8f * std::min({ half.x(), half.y(), half.z() })));
        }
        body->setLinearVelocity(B(s.velocity));
        body->setAngularVelocity(B(s.spin));
        body->setUserIndex(int(bodies.size()));
        world.addRigidBody(body.get(), s.layer, s.mask);
        if (mass > 0.f) body->setGravity(B(s.gravity));
        bodies.push_back(std::move(body));
        return int(bodies.size()) - 1;
    }
    void Join(const JointSettings& s, int ia, int ib) override
    {
        btRigidBody& a = ia < 0 ? btTypedConstraint::getFixedBody() : *bodies[ia];
        btRigidBody& b = ib < 0 ? btTypedConstraint::getFixedBody() : *bodies[ib];
        const btTransform fa = B(s.frameA), fb = B(s.frameB);
        btTypedConstraint* joint = nullptr;
        switch (s.type)
        {
        case JointType::Fixed: joint = new btFixedConstraint(a, b, fa, fb); break;
        case JointType::Point: joint = new btPoint2PointConstraint(a, b, fa.getOrigin(), fb.getOrigin()); break;
        case JointType::Hinge:
        {
            auto* hinge = new btHingeConstraint(a, b, fa, fb, true);
            hinge->setLimit(s.angularLower.z, s.angularUpper.z);
            if (s.angularMotor) hinge->enableAngularMotor(true, s.angularSpeed, s.angularTorque / 60.f);
            joint = hinge;
            break;
        }
        case JointType::Slider:
        {
            auto* slider = new btSliderConstraint(a, b, fa, fb, true);
            slider->setLowerLinLimit(s.linearLower.x); slider->setUpperLinLimit(s.linearUpper.x);
            slider->setLowerAngLimit(s.angularLower.x); slider->setUpperAngLimit(s.angularUpper.x);
            if (s.linearMotor)
            { slider->setPoweredLinMotor(true); slider->setTargetLinMotorVelocity(s.linearSpeed); slider->setMaxLinMotorForce(s.linearForce); }
            if (s.angularMotor)
            { slider->setPoweredAngMotor(true); slider->setTargetAngMotorVelocity(s.angularSpeed); slider->setMaxAngMotorForce(s.angularTorque); }
            joint = slider;
            break;
        }
        case JointType::ConeTwist:
        {
            auto* cone = new btConeTwistConstraint(a, b, fa, fb);
            cone->setLimit(s.swingZ, s.swingY, s.twist);
            joint = cone;
            break;
        }
        case JointType::SixDof:
        {
            auto* dof = new btGeneric6DofSpringConstraint(a, b, fa, fb, true);
            dof->setLinearLowerLimit(B(s.linearLower)); dof->setLinearUpperLimit(B(s.linearUpper));
            dof->setAngularLowerLimit(B(s.angularLower)); dof->setAngularUpperLimit(B(s.angularUpper));
            for (int i = 0; i < 6; ++i)
                if (const float k = i < 3 ? s.linearStiffness[i] : s.angularStiffness[i - 3]; k > 0.f)
                { dof->enableSpring(i, true); dof->setStiffness(i, k); dof->setEquilibriumPoint(i, 0.f); }
            joint = dof;
            break;
        }
        }
        world.addConstraint(joint, !s.bodiesCollide);
        joints.emplace_back(joint);
    }
    void Step(float seconds) override { world.stepSimulation(seconds, 0, seconds); }
    Pose GetPose(int i) const override
    {
        const btTransform& t = bodies[i]->getWorldTransform();
        const btQuaternion q = t.getRotation();
        return { G(t.getOrigin()), Quat(q.w(), q.x(), q.y(), q.z()) };
    }
    void SetPose(int i, const Pose& pose) override
    { bodies[i]->setWorldTransform(B(pose)); bodies[i]->getMotionState()->setWorldTransform(B(pose)); bodies[i]->activate(true); }
    Vec3 Velocity(int i) const override { return G(bodies[i]->getLinearVelocity()); }
    Vec3 Spin(int i) const override { return G(bodies[i]->getAngularVelocity()); }
    void Force(int i, const Vec3& force) override { bodies[i]->activate(true); bodies[i]->applyCentralForce(B(force)); }
    bool Awake(int i) const override { return bodies[i]->isActive(); }
    bool Touching(int a, int b) const override
    {
        for (int i = 0; i < dispatcher.getNumManifolds(); ++i)
        {
            const auto* m = const_cast<btCollisionDispatcher&>(dispatcher).getManifoldByIndexInternal(i);
            if (!((m->getBody0() == bodies[a].get() && m->getBody1() == bodies[b].get()) ||
                (m->getBody1() == bodies[a].get() && m->getBody0() == bodies[b].get()))) continue;
            for (int p = 0; p < m->getNumContacts(); ++p) if (m->getContactPoint(p).getDistance() <= 0.f) return true;
        }
        return false;
    }
    void Remove(int i) override
    {
        for (auto& joint : joints)
            if (joint && (&joint->getRigidBodyA() == bodies[i].get() || &joint->getRigidBodyB() == bodies[i].get()))
            { world.removeConstraint(joint.get()); joint.reset(); }
        world.removeRigidBody(bodies[i].get());
        bodies[i].reset();
    }
    std::vector<Hit> Ray(const Vec3& from, const Vec3& to) const override
    {
        btCollisionWorld::AllHitsRayResultCallback all(B(from), B(to));
        world.rayTest(B(from), B(to), all);
        std::vector<Hit> hits;
        for (int i = 0; i < all.m_collisionObjects.size(); ++i)
            hits.push_back({ all.m_collisionObjects[i]->getUserIndex(), all.m_hitFractions[i], glm::normalize(G(all.m_hitNormalWorld[i])) });
        std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.fraction < b.fraction; });
        return hits;
    }
    std::vector<Hit> Sweep(const Vec3& from, const Vec3& to, float radius) const override
    {
        struct All final : btCollisionWorld::ConvexResultCallback
        {
            std::vector<Hit> hits;
            btScalar addSingleResult(btCollisionWorld::LocalConvexResult& r, bool world) override
            {
                const btVector3 n = world ? r.m_hitNormalLocal : r.m_hitCollisionObject->getWorldTransform().getBasis() * r.m_hitNormalLocal;
                hits.push_back({ r.m_hitCollisionObject->getUserIndex(), r.m_hitFraction, G(n) });
                return 1.f;
            }
        } all;
        btSphereShape sphere(radius);
        btTransform start = btTransform::getIdentity(), end = start;
        start.setOrigin(B(from)); end.setOrigin(B(to));
        world.convexSweepTest(&sphere, start, end, all);
        std::sort(all.hits.begin(), all.hits.end(), [](const Hit& a, const Hit& b) { return a.fraction < b.fraction; });
        return all.hits;
    }
    void Cloth(int n, float spacing, float height, float mass, int fixed, int iterations, float margin) override
    {
        std::vector<btScalar> vertices;
        for (int i = 0; i < n * n; ++i)
            for (float v : { (i % n - .5f * (n - 1)) * spacing, height, (i / n - .5f * (n - 1)) * spacing }) vertices.push_back(v);
        std::vector<int> triangles;
        for (const auto& face : GridFaces(n)) triangles.insert(triangles.end(), face.begin(), face.end());
        cloth.reset(btSoftBodyHelpers::CreateFromTriMesh(info, vertices.data(), triangles.data(), int(triangles.size() / 3), false));
        auto* material = cloth->appendMaterial();
        material->m_kLST = 1.f;
        material->m_kAST = .1f;
        cloth->generateBendingConstraints(2, material);
        cloth->m_cfg.kDP = .01f;
        cloth->m_cfg.kDF = .5f;
        cloth->m_cfg.piterations = iterations;
        cloth->m_cfg.viterations = std::max(1, iterations / 2);
        cloth->m_cfg.collisions = btSoftBody::fCollision::SDF_RS;
        cloth->getCollisionShape()->setMargin(margin);
        cloth->setTotalMass(mass, true);
        for (int node : FixedNodes(n, fixed)) cloth->setMass(node, 0.f);
        world.addSoftBody(cloth.get(), 1, -1);
    }
    std::vector<Vec3> ClothNodes() const override
    { std::vector<Vec3> p; for (int i = 0; i < cloth->m_nodes.size(); ++i) p.push_back(G(cloth->m_nodes[i].m_x)); return p; }

    btSoftBodyRigidBodyCollisionConfiguration configuration;
    btCollisionDispatcher dispatcher;
    btDbvtBroadphase broadphase;
    btSequentialImpulseConstraintSolver solver;
    btSoftRigidDynamicsWorld world;
    btSoftBodyWorldInfo info;
    std::vector<std::unique_ptr<btTriangleMesh>> meshes;
    std::vector<std::unique_ptr<btCollisionShape>> shapes;
    std::vector<std::unique_ptr<btDefaultMotionState>> states;
    std::vector<std::unique_ptr<btRigidBody>> bodies;
    std::vector<std::unique_ptr<btTypedConstraint>> joints;
    std::unique_ptr<btSoftBody> cloth;
};
}
