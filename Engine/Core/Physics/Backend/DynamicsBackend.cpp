#include "Core/Physics/Backend/PhysicsBackend.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Physics/Dynamics/Solver.h"
#include "Core/Physics/Dynamics/SoftBody.h"
#include "Core/Threading/JobScheduler.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace Engine::Physics
{
namespace
{
using namespace Engine::Dynamics;

class DynamicsShape final : public CollisionShape
{
public:
    DynamicsShape() : CollisionShape(PhysicsEngine::Dynamics) {}
    void Finish()
    {
        const bool plain = children.size() == 1 && children[0].pose.p == Vec3(0.f) && children[0].pose.q == Quat(1.f, 0.f, 0.f, 0.f);
        root = plain ? children[0].shape : CompoundShape::Create(children);
    }
    std::vector<ShapePart> Parts() const override
    {
        std::vector<ShapePart> parts;
        for (const auto& child : children)
        {
            ShapePart part;
            part.pose = child.pose;
            const Shape* shape = child.shape.get();
            if (const auto* sphere = dynamic_cast<const SphereShape*>(shape))
            {
                part.kind = ShapePart::Kind::Sphere;
                part.radius = sphere->radius;
            }
            else if (const auto* capsule = dynamic_cast<const CapsuleShape*>(shape))
            {
                part.kind = ShapePart::Kind::Capsule;
                part.radius = capsule->radius;
                part.halfHeight = capsule->halfHeight;
            }
            else if (const auto* cylinder = dynamic_cast<const CylinderShape*>(shape))
            {
                part.kind = ShapePart::Kind::Cylinder;
                part.radius = cylinder->radius;
                part.halfHeight = cylinder->halfHeight;
            }
            else if (const auto* box = dynamic_cast<const BoxShape*>(shape)) part.half = box->half;
            else if (const auto* hull = dynamic_cast<const HullShape*>(shape))
            {
                part.kind = ShapePart::Kind::Hull;
                part.points = hull->Hull().vertices;
            }
            else if (const auto* triangles = dynamic_cast<const TriangleMeshShape*>(shape))
            {
                part.kind = ShapePart::Kind::Triangles;
                part.points = triangles->Vertices();
                part.indices = triangles->Indices();
            }
            parts.push_back(std::move(part));
        }
        return parts;
    }

    std::vector<CompoundShape::Child> children;
    ShapePtr root;
    std::vector<Vec3> hullPoints;                  // of a single hull: what it was made of
    std::shared_ptr<TriangleMeshShape> mesh;       // of a single mesh, to refit it
};

ShapePtr MakeHull(const std::vector<Vec3>& points, bool simplify)
{
    if (auto hull = HullShape::Create(points, simplify ? 32 : 256)) return hull;
    return nullptr;
}
}

std::shared_ptr<CollisionShape> BuildDynamicsShape(const std::vector<ShapePart>& parts)
{
    auto result = std::make_shared<DynamicsShape>();
    for (const ShapePart& part : parts)
    {
        ShapePtr shape;
        switch (part.kind)
        {
        case ShapePart::Kind::Sphere: shape = std::make_shared<SphereShape>(part.radius); break;
        case ShapePart::Kind::Capsule: shape = std::make_shared<CapsuleShape>(part.radius, part.halfHeight); break;
        case ShapePart::Kind::Cylinder: shape = std::make_shared<CylinderShape>(part.radius, part.halfHeight); break;
        case ShapePart::Kind::Box: shape = std::make_shared<BoxShape>(part.half); break;
        case ShapePart::Kind::Hull:
            shape = MakeHull(part.points, part.simplify);
            if (shape && parts.size() == 1 && !part.simplify) result->hullPoints = part.points;
            if (!shape && !part.simplify && !part.points.empty())
            {
                // All on a line or in one place: a thin box around them.
                Aabb box;
                for (const Vec3& point : part.points) if (IsFinite(point)) box.Add(point);
                if (box.lo.x > box.hi.x) break;
                result->children.push_back({ Multiply(part.pose, { box.Center() }),
                    std::make_shared<BoxShape>(glm::max(box.Half(), Vec3(.005f))) });
            }
            break;
        case ShapePart::Kind::Triangles:
        {
            std::vector<uint32_t> indices = part.indices;
            if (indices.empty())
            {
                indices.resize(part.points.size());
                std::iota(indices.begin(), indices.end(), 0u);
            }
            auto mesh = TriangleMeshShape::Create(part.points, std::move(indices));
            if (parts.size() == 1) result->mesh = mesh;
            shape = std::move(mesh);
            break;
        }
        case ShapePart::Kind::Prepared:
        {
            if (!part.prepared) break;
            std::shared_ptr<const CollisionShape> prepared = part.prepared;
            if (prepared->engine != PhysicsEngine::Dynamics) prepared = BuildDynamicsShape(prepared->Parts());
            if (!prepared) break;
            for (const auto& child : static_cast<const DynamicsShape&>(*prepared).children)
                result->children.push_back({ Multiply(part.pose, child.pose), child.shape });
            break;
        }
        }
        if (shape) result->children.push_back({ part.pose, std::move(shape) });
    }
    if (result->children.empty()) return nullptr;
    result->Finish();
    return result;
}

namespace
{
class DynamicsBody final : public BackendBody
{
public:
    DynamicsBody(std::unique_ptr<World>& home, const BodyDescription& d)
        : BackendBody(d), m_home(home), m_shape(std::static_pointer_cast<DynamicsShape>(d.shape))
    {
        BodySettings s;
        s.motion = d.motion;
        s.shape = m_shape->root;
        if (d.massShape) s.massShape = static_cast<const DynamicsShape&>(*d.massShape).root;
        s.pose = d.pose;
        s.mass = d.mass;
        s.friction = d.friction;
        s.restitution = d.restitution;
        s.linearDamping = std::clamp(d.linearDamping, 0.f, 1.f);
        s.angularDamping = std::clamp(d.angularDamping, 0.f, 1.f);
        s.gravity = d.gravity;
        s.linearVelocity = d.linearVelocity;
        s.angularVelocity = d.angularVelocity;
        s.layer = d.layer;
        s.mask = d.mask;
        s.family = family;
        s.trigger = d.trigger;
        s.allowSleep = !d.neverSleeps;
        s.user = static_cast<BackendBody*>(this);
        body = m_home->CreateBody(s);
    }
    ~DynamicsBody() override { if (m_home) m_home->DestroyBody(body); }
    Pose GetPose() const override { return body->GetPose(); }
    void SetPose(const Pose& pose) override { body->SetPose(pose); body->Wake(); }
    void Carry(const Pose& pose) override { body->Teleport(pose); body->Wake(); }
    glm::vec3 LinearVelocity() const override { return body->LinearVelocity(); }
    glm::vec3 AngularVelocity() const override { return body->AngularVelocity(); }
    void SetLinearVelocity(const glm::vec3& value) override { body->SetLinearVelocity(value); body->Wake(); }
    void SetAngularVelocity(const glm::vec3& value) override { body->SetAngularVelocity(value); body->Wake(); }
    void AddForce(const glm::vec3& value) override { body->AddForce(value); }
    void AddTorque(const glm::vec3& value) override { body->AddTorque(value); }
    void AddImpulse(const glm::vec3& value) override { body->AddImpulse(value); }
    void AddAngularImpulse(const glm::vec3& value) override { body->AddAngularImpulse(value); }
    void Wake() override { body->Wake(); }
    void Stop() override
    {
        body->SetLinearVelocity(Vec3(0.f));
        body->SetAngularVelocity(Vec3(0.f));
        body->ClearForces();
    }
    void SetDamping(float linear, float angular) override
    { body->SetDamping(std::clamp(linear, 0.f, 1.f), std::clamp(angular, 0.f, 1.f)); }
    void SetSurface(float friction, float restitution) override { body->SetSurface(friction, restitution); }
    void SetGravity(const glm::vec3& value) override { body->SetGravity(value); }
    void SetFrozen(const glm::bvec3& position, const glm::bvec3& rotation) override { body->SetFrozen(position, rotation); }
    void SetContinuous(bool value) override { body->SetContinuous(value); }
    void Bounds(glm::vec3& minimum, glm::vec3& maximum) const override
    {
        const Aabb box = body->Bounds();
        minimum = box.lo;
        maximum = box.hi;
    }
    bool HullPoint(size_t index, glm::vec3& position) const override
    {
        if (index >= m_shape->hullPoints.size()) return false;
        position = Transform(body->GetPose(), Transform(m_shape->children[0].pose, m_shape->hullPoints[index]));
        return true;
    }
    bool Refit(const std::vector<glm::vec3>& points, float mass) override
    {
        if (m_shape->mesh && m_shape->mesh->Vertices().size() == points.size())
        {
            m_shape->mesh->Refit(points);
            m_shape->Finish();   // a compound keeps bounds of its children
        }
        else if (m_shape->hullPoints.size() == points.size() && !points.empty())
        {
            ShapePtr hull = MakeHull(points, false);
            if (!hull) return false;
            m_shape->children[0].shape = std::move(hull);
            m_shape->hullPoints = points;
            m_shape->Finish();
        }
        else return false;
        body->SetShape(m_shape->root, mass);
        return true;
    }

    Body* body = nullptr;

private:
    std::unique_ptr<World>& m_home;   // null once closed
    std::shared_ptr<DynamicsShape> m_shape;
};

class DynamicsJoint final : public BackendJoint
{
public:
    DynamicsJoint(std::unique_ptr<World>& home, const JointDescription& d) : m_home(home)
    {
        JointSettings s = d.settings;
        s.a = d.first ? static_cast<DynamicsBody*>(d.first)->body : nullptr;
        s.b = d.second ? static_cast<DynamicsBody*>(d.second)->body : nullptr;
        m_joint = m_home->CreateJoint(s);
    }
    ~DynamicsJoint() override { if (m_home) m_home->DestroyJoint(m_joint); }
    void SetTurnLimits(const glm::vec3& lower, const glm::vec3& upper) override
    {
        JointSettings& s = m_joint->settings;
        const bool same = s.type == JointType::ConeTwist
            ? s.twist == upper.x && s.swingY == upper.y && s.swingZ == upper.z
            : s.angularLower == lower && s.angularUpper == upper;
        if (same) return;
        s.angularLower = lower;
        s.angularUpper = upper;
        s.twist = upper.x;
        s.swingY = upper.y;
        s.swingZ = upper.z;
        for (Body* body : { s.a, s.b }) if (body) body->Wake();
    }

private:
    std::unique_ptr<World>& m_home;
    Joint* m_joint = nullptr;
};

class DynamicsCloth final : public BackendCloth
{
public:
    DynamicsCloth(std::unique_ptr<World>& home, const ClothDescription& d) : m_home(home)
    {
        SoftBodySettings s;
        s.nodes = d.nodes;
        if (d.rope) s.links = d.links;
        else
            for (size_t i = 0; i + 2 < d.triangles.size(); i += 3)
                if (const int a = d.triangles[i], b = d.triangles[i + 1], c = d.triangles[i + 2]; a != b && b != c && c != a)
                    s.faces.push_back({ a, b, c });
        s.mass = d.mass;
        s.stretchStiffness = d.stretchStiffness;
        s.bendStiffness = d.rope ? 0.f : d.bendStiffness;
        s.damping = d.damping;
        s.drag = d.drag;
        s.friction = d.friction;
        s.margin = d.margin;
        s.iterations = d.iterations;
        s.selfCollision = d.selfCollision;
        s.layer = uint32_t(d.layer);
        s.mask = uint32_t(d.mask);
        m_soft = m_home->CreateSoftBody(std::move(s));
        for (int node : d.fixed) m_soft->Fix(node);
    }
    ~DynamicsCloth() override { if (m_home) m_home->DestroySoftBody(m_soft); }
    void Place(int node, const glm::vec3& position) override { m_soft->Place(node, position); }
    void Push(const glm::vec3& force, const glm::vec3& acceleration) override
    {
        auto& nodes = m_soft->Nodes();
        for (size_t i = 0; i < nodes.size(); ++i)
            if (nodes[i].inverseMass > 0.f) m_soft->AddForce(int(i), force + acceleration / nodes[i].inverseMass);
    }
    void Attach(int node, BackendBody& body, bool ignoreBody) override
    { m_soft->Attach(node, static_cast<DynamicsBody&>(body).body, ignoreBody); }
    void Positions(std::vector<glm::vec3>& out) const override
    {
        const auto& nodes = m_soft->Nodes();
        out.resize(nodes.size());
        for (size_t i = 0; i < out.size(); ++i) out[i] = nodes[i].position;
    }
    int Links() const override { return int(m_soft->Links().size()); }
    int Faces() const override { return int(m_soft->FaceCount()); }
    int Attachments() const override { return int(m_soft->AttachmentCount()); }
    int Clusters() const override { return 0; }

private:
    std::unique_ptr<World>& m_home;
    SoftBody* m_soft = nullptr;
};

class DynamicsBackend final : public PhysicsBackend
{
public:
    DynamicsBackend()
    {
        m_world->parallel.run = [](void*, size_t count, size_t grain, ParallelRunner::Body body, void* context)
        {
            Engine::Threading::JobScheduler::Get().For((count + grain - 1) / grain, 1, [&](size_t piece)
                { body(context, piece * grain, std::min(count, (piece + 1) * grain)); });
        };
        m_world->surfacePair = [](const Body& a, const Body& b, float& friction, float& restitution)
        {
            const auto* first = static_cast<const BackendBody*>(a.User())->owner;
            const auto* second = static_cast<const BackendBody*>(b.User())->owner;
            friction = first && second
                ? std::clamp(first->ResolveFrictionFor(second) * second->ResolveFrictionFor(first), 0.f, 1.f)
                : a.Friction() * b.Friction();
            restitution = a.Restitution() * b.Restitution();
        };
    }
    PhysicsEngine Kind() const override { return PhysicsEngine::Dynamics; }
    std::unique_ptr<BackendBody> CreateBody(const BodyDescription& description) override
    {
        BodyDescription d = description;
        if (d.shape && d.shape->engine != PhysicsEngine::Dynamics) d.shape = BuildDynamicsShape(d.shape->Parts());
        if (!d.shape) return nullptr;
        return std::make_unique<DynamicsBody>(m_world, d);
    }
    std::unique_ptr<BackendJoint> CreateJoint(const JointDescription& d) override
    { return d.first == d.second ? nullptr : std::make_unique<DynamicsJoint>(m_world, d); }
    std::unique_ptr<BackendCloth> CreateCloth(const ClothDescription& d) override
    { return std::make_unique<DynamicsCloth>(m_world, d); }
    // Bullet's default of ten iterations stands for the usual eight short steps.
    void SetIterations(int count) override
    { m_world->settings.substeps = std::clamp(int(std::lround(.8f * float(count))), 4, 64); }
    void Step(float seconds) override { m_world->Step(seconds); }
    void RayCast(const glm::vec3& from, const glm::vec3& to, uint32_t mask, std::vector<BackendHit>& hits) const override
    {
        std::vector<RayHit> found;
        m_world->RayCast(from, to - from, mask, found);
        Convert(found, hits);
    }
    void SphereCast(const glm::vec3& from, const glm::vec3& to, float radius, uint32_t mask,
        std::vector<BackendHit>& hits) const override
    {
        std::vector<RayHit> found;
        m_world->SphereCast(from, to - from, radius, mask, found);
        Convert(found, hits);
    }
    void VisitContacts(const std::function<void(const ContactPair&)>& visit) const override
    {
        std::vector<ContactPoint> points;
        m_world->ForEachContact([&](const Contact& contact)
        {
            points.clear();
            for (int i = 0; i < contact.patchCount; ++i)
            {
                const TouchPatch& patch = contact.patches[i];
                for (int p = 0; p < patch.count; ++p)
                {
                    const TouchPoint& point = patch.points[p];
                    if (point.separation > 0.f && point.stepImpulse <= 0.f) continue;
                    const Vec3 half = patch.normal * (.5f * point.separation);
                    // Met during the step: touching, not apart.
                    points.push_back({ point.point - half, point.point + half, -patch.normal, point.localA, point.localB,
                        std::min(point.separation, 0.f), point.stepImpulse });
                }
            }
            if (!points.empty())
                visit({ static_cast<const BackendBody*>(contact.a->User()), static_cast<const BackendBody*>(contact.b->User()), points });
        });
    }
    void Close() override { m_world.reset(); }

private:
    static void Convert(const std::vector<RayHit>& found, std::vector<BackendHit>& hits)
    {
        for (const RayHit& hit : found)
            hits.push_back({ hit.body ? static_cast<const BackendBody*>(hit.body->User()) : nullptr, hit.point, hit.normal, hit.fraction });
    }
    std::unique_ptr<World> m_world = std::make_unique<World>();
};
}

std::unique_ptr<PhysicsBackend> CreateDynamicsBackend() { return std::make_unique<DynamicsBackend>(); }
}
