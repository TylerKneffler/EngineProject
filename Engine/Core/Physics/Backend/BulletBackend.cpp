#include "Core/Physics/Backend/PhysicsBackend.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Components/Terrain/Terrain.h"
#include "Core/Scene/Object.h"
#include <BulletCollision/CollisionShapes/btShapeHull.h>
#include <BulletCollision/CollisionShapes/btTriangleShape.h>
#include <BulletSoftBody/btSoftBodyHelpers.h>
#include <BulletSoftBody/btSoftBodyRigidBodyCollisionConfiguration.h>
#include <BulletSoftBody/btSoftRigidDynamicsWorld.h>
#include <btBulletDynamicsCommon.h>
#include <algorithm>
#include <cmath>

namespace Engine::Physics
{
namespace
{
btVector3 ToBullet(const glm::vec3& value) { return { value.x, value.y, value.z }; }
glm::vec3 ToGlm(const btVector3& value) { return { value.x(), value.y(), value.z() }; }
btTransform ToBullet(const Pose& pose)
{
    btTransform result;
    result.setIdentity();
    result.setOrigin(ToBullet(pose.p));
    result.setRotation(btQuaternion(pose.q.x, pose.q.y, pose.q.z, pose.q.w));
    return result;
}
Pose ToPose(const btTransform& transform)
{
    const btQuaternion q = transform.getRotation();
    return { ToGlm(transform.getOrigin()), glm::quat(q.w(), q.x(), q.y(), q.z()) };
}

class BulletShape final : public CollisionShape
{
public:
    BulletShape() : CollisionShape(PhysicsEngine::Bullet) {}
    btCollisionShape* Root() const
    { return compound ? static_cast<btCollisionShape*>(compound.get()) : shapes.empty() ? nullptr : shapes.front().get(); }

    std::vector<ShapePart> Parts() const override
    {
        std::vector<ShapePart> parts;
        if (compound)
            for (int i = 0; i < compound->getNumChildShapes(); ++i)
                AddPart(compound->getChildShape(i), ToPose(compound->getChildTransform(i)), parts);
        else if (Root()) AddPart(Root(), {}, parts);
        return parts;
    }

    // The compound refers to the rest: declared last, it goes first.
    std::vector<std::shared_ptr<const CollisionShape>> prepared;
    std::vector<std::unique_ptr<btTriangleMesh>> meshes;
    std::vector<std::unique_ptr<btCollisionShape>> shapes;
    std::unique_ptr<btCompoundShape> compound;

private:
    static void AddPart(const btCollisionShape* shape, const Pose& pose, std::vector<ShapePart>& parts)
    {
        ShapePart part;
        part.pose = pose;
        if (const auto* box = dynamic_cast<const btBoxShape*>(shape))
        {
            part.kind = ShapePart::Kind::Box;
            part.half = ToGlm(box->getHalfExtentsWithMargin());
        }
        else if (const auto* sphere = dynamic_cast<const btSphereShape*>(shape))
        {
            part.kind = ShapePart::Kind::Sphere;
            part.radius = sphere->getRadius();
        }
        else if (const auto* capsule = dynamic_cast<const btCapsuleShape*>(shape))
        {
            part.kind = ShapePart::Kind::Capsule;
            part.radius = capsule->getRadius();
            part.halfHeight = capsule->getHalfHeight();
        }
        else if (const auto* cylinder = dynamic_cast<const btCylinderShape*>(shape))
        {
            part.kind = ShapePart::Kind::Cylinder;
            part.radius = cylinder->getRadius();
            part.halfHeight = cylinder->getHalfExtentsWithMargin().y();
        }
        else if (const auto* hull = dynamic_cast<const btConvexHullShape*>(shape))
        {
            part.kind = ShapePart::Kind::Hull;
            for (int i = 0; i < hull->getNumPoints(); ++i) part.points.push_back(ToGlm(hull->getScaledPoint(i)));
        }
        else if (const auto* triangles = dynamic_cast<const btBvhTriangleMeshShape*>(shape))
        {
            part.kind = ShapePart::Kind::Triangles;
            struct Collect final : btInternalTriangleIndexCallback
            {
                std::vector<glm::vec3>& points;
                explicit Collect(std::vector<glm::vec3>& out) : points(out) {}
                void internalProcessTriangleIndex(btVector3* corners, int, int) override
                { for (int i = 0; i < 3; ++i) points.push_back(ToGlm(corners[i])); }
            } collect(part.points);
            triangles->getMeshInterface()->InternalProcessAllTriangles(&collect,
                btVector3(-BT_LARGE_FLOAT, -BT_LARGE_FLOAT, -BT_LARGE_FLOAT), btVector3(BT_LARGE_FLOAT, BT_LARGE_FLOAT, BT_LARGE_FLOAT));
        }
        else if (const auto* nested = dynamic_cast<const btCompoundShape*>(shape))
        {
            for (int i = 0; i < nested->getNumChildShapes(); ++i)
                AddPart(nested->getChildShape(i), Dynamics::Multiply(pose, ToPose(nested->getChildTransform(i))), parts);
            return;
        }
        else return;
        parts.push_back(std::move(part));
    }
};

std::unique_ptr<btCollisionShape> MakeShape(const ShapePart& part, BulletShape& into)
{
    switch (part.kind)
    {
    case ShapePart::Kind::Sphere: return std::make_unique<btSphereShape>(part.radius);
    case ShapePart::Kind::Capsule: return std::make_unique<btCapsuleShape>(part.radius, part.halfHeight * 2.f);
    case ShapePart::Kind::Cylinder:
        return std::make_unique<btCylinderShape>(btVector3(part.radius, part.halfHeight, part.radius));
    case ShapePart::Kind::Hull:
    {
        auto hull = std::make_unique<btConvexHullShape>();
        for (const glm::vec3& point : part.points) hull->addPoint(ToBullet(point), false);
        hull->recalcLocalAabb();
        if (part.simplify)
        {
            btShapeHull reduced(hull.get());
            if (!reduced.buildHull(hull->getMargin()) || reduced.numVertices() < 4) return nullptr;
            hull = std::make_unique<btConvexHullShape>();
            for (int i = 0; i < reduced.numVertices(); ++i) hull->addPoint(reduced.getVertexPointer()[i], false);
        }
        if (part.margin >= 0.f) hull->setMargin(part.margin);
        hull->recalcLocalAabb();
        return hull;
    }
    case ShapePart::Kind::Triangles:
    {
        auto triangles = std::make_unique<btTriangleMesh>();
        const size_t count = part.points.size(), corners = part.indices.empty() ? count : part.indices.size();
        for (size_t i = 0; i + 2 < corners; i += 3)
        {
            size_t c[3] { i, i + 1, i + 2 };
            if (!part.indices.empty()) for (size_t& corner : c) corner = part.indices[corner];
            if (c[0] >= count || c[1] >= count || c[2] >= count) continue;
            triangles->addTriangle(ToBullet(part.points[c[0]]), ToBullet(part.points[c[1]]), ToBullet(part.points[c[2]]));
        }
        auto shape = std::make_unique<btBvhTriangleMeshShape>(triangles.get(), true);
        into.meshes.push_back(std::move(triangles));
        return shape;
    }
    default:
    {
        auto box = std::make_unique<btBoxShape>(ToBullet(part.half));
        if (part.margin >= 0.f) box->setMargin(part.margin);
        return box;
    }
    }
}
}

std::shared_ptr<CollisionShape> BuildBulletShape(const std::vector<ShapePart>& parts, bool compound)
{
    auto result = std::make_shared<BulletShape>();
    if (compound) result->compound = std::make_unique<btCompoundShape>(true, int(parts.size()));
    for (const ShapePart& part : parts)
    {
        if (part.kind == ShapePart::Kind::Prepared)
        {
            if (!part.prepared) continue;
            std::shared_ptr<const CollisionShape> prepared = part.prepared;
            if (prepared->engine != PhysicsEngine::Bullet) prepared = BuildBulletShape(prepared->Parts(), true);
            if (!prepared || !result->compound) continue;
            result->compound->addChildShape(ToBullet(part.pose), static_cast<const BulletShape&>(*prepared).Root());
            result->prepared.push_back(std::move(prepared));
            continue;
        }
        auto shape = MakeShape(part, *result);
        if (!shape) continue;
        if (result->compound) result->compound->addChildShape(ToBullet(part.pose), shape.get());
        result->shapes.push_back(std::move(shape));
    }
    if (compound ? result->compound->getNumChildShapes() == 0 : result->shapes.empty()) return nullptr;
    return result;
}

namespace
{
class BulletBackend;

// Two RigidBodies rub as they say about each other.
bool ContactAdded(btManifoldPoint& point, const btCollisionObjectWrapper* firstObject, int, int,
    const btCollisionObjectWrapper* secondObject, int, int)
{
    if (!firstObject || !secondObject) return false;
    const auto owner = [](const btCollisionObjectWrapper* object) -> Engine::Components::RigidBody*
    {
        const auto* body = static_cast<const BackendBody*>(object->getCollisionObject()->getUserPointer());
        return body ? body->owner : nullptr;
    };
    auto* first = owner(firstObject);
    auto* second = owner(secondObject);
    if (!first || !second) return false;
    // Flat terrain is one continuous support surface. Triangle-edge normals
    // can otherwise kick a moving capsule upward even inside a single cell.
    // Keep non-planar terrain and ordinary mesh collisions unchanged.
    if (second->Owner && second->Owner->GetComponent<Engine::Components::Terrain>() &&
        secondObject->getCollisionShape()->getShapeType() == TRIANGLE_SHAPE_PROXYTYPE)
        if (const auto* mesh = second->Owner->GetComponent<Engine::Components::Mesh>();
            mesh && mesh->HasBounds() &&
            std::abs(mesh->GetBoundsMax().y - mesh->GetBoundsMin().y) < 1.e-5f)
        {
            const auto* triangle = static_cast<const btTriangleShape*>(secondObject->getCollisionShape());
            btVector3 faceNormal;
            triangle->calcNormal(faceNormal);
            faceNormal = secondObject->getWorldTransform().getBasis() * faceNormal;
            faceNormal.normalize();
            btScalar alignment = faceNormal.dot(point.m_normalWorldOnB);
            if (alignment < 0) { faceNormal = -faceNormal; alignment = -alignment; }
            if (alignment > .5f)
            {
                point.m_normalWorldOnB = faceNormal;
                point.m_positionWorldOnB = point.m_positionWorldOnA - faceNormal * point.getDistance();
                point.m_localPointB = secondObject->getCollisionObject()->getWorldTransform().invXform(point.m_positionWorldOnB);
            }
        }
    point.m_combinedFriction = std::clamp(first->ResolveFrictionFor(second) * second->ResolveFrictionFor(first), 0.f, 1.f);
    return true;
}

// Bullet's own test of layers and masks, and the families.
struct FamilyFilter final : btOverlapFilterCallback
{
    bool needBroadphaseCollision(btBroadphaseProxy* a, btBroadphaseProxy* b) const override
    {
        if (!(a->m_collisionFilterGroup & b->m_collisionFilterMask) || !(b->m_collisionFilterGroup & a->m_collisionFilterMask))
            return false;
        const void* family = Family(a);
        return !family || family != Family(b);
    }
    static const void* Family(const btBroadphaseProxy* proxy)
    {
        const auto* object = btRigidBody::upcast(static_cast<const btCollisionObject*>(proxy->m_clientObject));
        const auto* body = object ? static_cast<const BackendBody*>(object->getUserPointer()) : nullptr;
        return body ? body->family : nullptr;
    }
};

struct BulletWorld
{
    FamilyFilter families;
    std::unique_ptr<btSoftBodyRigidBodyCollisionConfiguration> configuration = std::make_unique<btSoftBodyRigidBodyCollisionConfiguration>();
    std::unique_ptr<btCollisionDispatcher> dispatcher = std::make_unique<btCollisionDispatcher>(configuration.get());
    std::unique_ptr<btDbvtBroadphase> broadphase = std::make_unique<btDbvtBroadphase>();
    std::unique_ptr<btSequentialImpulseConstraintSolver> solver = std::make_unique<btSequentialImpulseConstraintSolver>();
    std::unique_ptr<btSoftRigidDynamicsWorld> world = std::make_unique<btSoftRigidDynamicsWorld>(
        dispatcher.get(), broadphase.get(), solver.get(), configuration.get());
    btSoftBodyWorldInfo soft {};

    BulletWorld()
    {
        gContactAddedCallback = ContactAdded;
        world->setGravity(btVector3(0.f, -9.81f, 0.f));
        world->getPairCache()->setOverlapFilterCallback(&families);
        soft.m_broadphase = broadphase.get();
        soft.m_dispatcher = dispatcher.get();
        soft.m_gravity = world->getGravity();
        soft.m_sparsesdf.Initialize();
    }
};

class BulletBody final : public BackendBody
{
public:
    BulletBody(std::unique_ptr<BulletWorld>& home, const BodyDescription& d)
        : BackendBody(d), m_home(home), m_shape(d.shape)
    {
        btCollisionShape* shape = static_cast<const BulletShape&>(*m_shape).Root();
        const btScalar mass = d.motion == Motion::Dynamic ? d.mass : 0.f;
        btVector3 inertia(0.f, 0.f, 0.f);
        if (mass > 0.f) shape->calculateLocalInertia(mass, inertia);
        m_state = std::make_unique<btDefaultMotionState>(ToBullet(d.pose));
        btRigidBody::btRigidBodyConstructionInfo info(mass, m_state.get(), shape, inertia);
        body = std::make_unique<btRigidBody>(info);
        body->setUserPointer(static_cast<BackendBody*>(this));
        int flags = body->getCollisionFlags();
        if (owner) flags |= btCollisionObject::CF_CUSTOM_MATERIAL_CALLBACK;
        if (d.motion == Motion::Kinematic) flags |= btCollisionObject::CF_KINEMATIC_OBJECT;
        if (d.trigger) flags |= btCollisionObject::CF_NO_CONTACT_RESPONSE;
        body->setCollisionFlags(flags);
        if (d.motion == Motion::Kinematic || d.neverSleeps) body->setActivationState(DISABLE_DEACTIVATION);
        body->setDamping(d.linearDamping, d.angularDamping);
        body->setFriction(d.friction);
        body->setRestitution(d.restitution);
        body->setLinearVelocity(ToBullet(d.linearVelocity));
        body->setAngularVelocity(ToBullet(d.angularVelocity));
        // Bullet's filters are shorts here since the engine's first scenes.
        m_home->world->addRigidBody(body.get(), static_cast<short>(d.layer), static_cast<short>(d.mask));
        body->setGravity(ToBullet(d.gravity));
    }
    ~BulletBody() override
    {
        if (!m_home) return;
        // Bullet's removal of a body can leave contacts behind that refer to its shapes.
        ClearContacts();
        m_home->world->removeRigidBody(body.get());
    }
    Pose GetPose() const override { return ToPose(body->getWorldTransform()); }
    void SetPose(const Pose& pose) override
    {
        const btTransform transform = ToBullet(pose);
        body->setWorldTransform(transform);
        m_state->setWorldTransform(transform);
        body->activate(true);
    }
    void Carry(const Pose& pose) override
    {
        const btTransform transform = ToBullet(pose);
        body->setWorldTransform(transform);
        body->setInterpolationWorldTransform(transform);
        m_state->setWorldTransform(transform);
        body->activate(true);
        m_home->world->updateSingleAabb(body.get());
    }
    glm::vec3 LinearVelocity() const override { return ToGlm(body->getLinearVelocity()); }
    glm::vec3 AngularVelocity() const override { return ToGlm(body->getAngularVelocity()); }
    void SetLinearVelocity(const glm::vec3& value) override { body->activate(true); body->setLinearVelocity(ToBullet(value)); }
    void SetAngularVelocity(const glm::vec3& value) override { body->activate(true); body->setAngularVelocity(ToBullet(value)); }
    void AddForce(const glm::vec3& value) override { body->activate(true); body->applyCentralForce(ToBullet(value)); }
    void AddTorque(const glm::vec3& value) override { body->activate(true); body->applyTorque(ToBullet(value)); }
    void AddImpulse(const glm::vec3& value) override { body->activate(true); body->applyCentralImpulse(ToBullet(value)); }
    void AddAngularImpulse(const glm::vec3& value) override { body->activate(true); body->applyTorqueImpulse(ToBullet(value)); }
    void Wake() override { body->activate(true); }
    void Stop() override
    {
        const btVector3 zero(0.f, 0.f, 0.f);
        body->setLinearVelocity(zero);
        body->setAngularVelocity(zero);
        body->setInterpolationLinearVelocity(zero);
        body->setInterpolationAngularVelocity(zero);
        body->clearForces();
    }
    void SetDamping(float linear, float angular) override { body->setDamping(linear, angular); }
    void SetSurface(float friction, float restitution) override { body->setFriction(friction); body->setRestitution(restitution); }
    void SetGravity(const glm::vec3& value) override { body->setGravity(ToBullet(value)); }
    void SetFrozen(const glm::bvec3& position, const glm::bvec3& rotation) override
    {
        body->setLinearFactor(btVector3(!position.x, !position.y, !position.z));
        body->setAngularFactor(btVector3(!rotation.x, !rotation.y, !rotation.z));
    }
    void SetContinuous(bool value) override
    {
        if (!value) { body->setCcdMotionThreshold(0.f); return; }
        btVector3 minimum(0.f, 0.f, 0.f), maximum(0.f, 0.f, 0.f);
        body->getCollisionShape()->getAabb(body->getWorldTransform(), minimum, maximum);
        const btVector3 half = (maximum - minimum) * .5f;
        body->setCcdMotionThreshold(.001f);
        body->setCcdSweptSphereRadius(std::max(.1f, std::min({ half.x(), half.y(), half.z() }) * .8f));
    }
    void Bounds(glm::vec3& minimum, glm::vec3& maximum) const override
    {
        btVector3 lo, hi;
        body->getCollisionShape()->getAabb(body->getWorldTransform(), lo, hi);
        minimum = ToGlm(lo);
        maximum = ToGlm(hi);
    }
    bool HullPoint(size_t index, glm::vec3& position) const override
    {
        const auto* compound = static_cast<const BulletShape&>(*m_shape).compound.get();
        if (!compound || compound->getNumChildShapes() != 1) return false;
        const auto* hull = dynamic_cast<const btConvexHullShape*>(compound->getChildShape(0));
        if (!hull || index >= size_t(hull->getNumPoints())) return false;
        position = ToGlm(body->getWorldTransform() * compound->getChildTransform(0) * hull->getUnscaledPoints()[index]);
        return true;
    }
    bool Refit(const std::vector<glm::vec3>& points, float mass) override
    {
        auto& shape = static_cast<BulletShape&>(*m_shape);
        if (!shape.compound || shape.compound->getNumChildShapes() != 1 || shape.shapes.size() != 1) return false;
        if (auto* bvh = dynamic_cast<btBvhTriangleMeshShape*>(shape.shapes.front().get()))
        {
            // Moving the vertices and refitting the tree keeps the body.
            auto& indexed = shape.meshes.front()->getIndexedMeshArray();
            if (!shape.meshes.front()->getUse4componentVertices() || indexed.size() != 1 ||
                indexed[0].m_numVertices != int(points.size()) || indexed[0].m_vertexStride != sizeof(btVector3)) return false;
            auto* vertices = reinterpret_cast<btVector3*>(const_cast<unsigned char*>(indexed[0].m_vertexBase));
            btVector3 minimum(BT_LARGE_FLOAT, BT_LARGE_FLOAT, BT_LARGE_FLOAT);
            btVector3 maximum(-BT_LARGE_FLOAT, -BT_LARGE_FLOAT, -BT_LARGE_FLOAT);
            for (size_t i = 0; i < points.size(); ++i)
            {
                vertices[i] = ToBullet(points[i]);
                minimum.setMin(vertices[i]);
                maximum.setMax(vertices[i]);
            }
            bvh->refitTree(minimum, maximum);
            shape.compound->recalculateLocalAabb();
        }
        else if (auto* hull = dynamic_cast<btConvexHullShape*>(shape.shapes.front().get());
            hull && hull->getNumPoints() == int(points.size()))
        {
            for (size_t i = 0; i < points.size(); ++i) hull->getUnscaledPoints()[i] = ToBullet(points[i]);
            hull->recalcLocalAabb();
            shape.compound->recalculateLocalAabb();
            btVector3 inertia(0.f, 0.f, 0.f);
            shape.compound->calculateLocalInertia(mass, inertia);
            body->setMassProps(mass, inertia);
            body->updateInertiaTensor();
        }
        else return false;
        m_home->world->updateSingleAabb(body.get());
        // Bullet keeps contact points across steps. A refitted skin can move
        // its support vertices while those old points still appear valid,
        // allowing new low vertices through a floor.
        ClearContacts();
        return true;
    }

    std::unique_ptr<btRigidBody> body;

private:
    void ClearContacts()
    {
        btDispatcher* dispatcher = m_home->world->getDispatcher();
        for (int i = dispatcher->getNumManifolds() - 1; i >= 0; --i)
            if (btPersistentManifold* manifold = dispatcher->getManifoldByIndexInternal(i);
                manifold && (manifold->getBody0() == body.get() || manifold->getBody1() == body.get()))
                dispatcher->clearManifold(manifold);
    }
    std::unique_ptr<BulletWorld>& m_home;   // null once closed
    std::shared_ptr<CollisionShape> m_shape;
    std::unique_ptr<btDefaultMotionState> m_state;
};

class BulletJoint final : public BackendJoint
{
public:
    BulletJoint(std::unique_ptr<BulletWorld>& home, const JointDescription& d) : m_home(home)
    {
        const Dynamics::JointSettings& s = d.settings;
        btRigidBody& a = d.first ? *static_cast<BulletBody*>(d.first)->body : btTypedConstraint::getFixedBody();
        btRigidBody& b = d.second ? *static_cast<BulletBody*>(d.second)->body : btTypedConstraint::getFixedBody();
        const btTransform frameA = ToBullet(s.frameA), frameB = ToBullet(s.frameB);
        const bool own = d.softness < 0.f;
        switch (s.type)
        {
        case Dynamics::JointType::Fixed: m_joint = std::make_unique<btFixedConstraint>(a, b, frameA, frameB); break;
        case Dynamics::JointType::Point:
            m_joint = std::make_unique<btPoint2PointConstraint>(a, b, frameA.getOrigin(), frameB.getOrigin());
            break;
        case Dynamics::JointType::Hinge:
        {
            auto hinge = std::make_unique<btHingeConstraint>(a, b, frameA, frameB, d.imported);
            if (own) hinge->setLimit(s.angularLower.z, s.angularUpper.z);
            else hinge->setLimit(s.angularLower.z, s.angularUpper.z, d.softness, d.bias, d.relaxation);
            if (s.angularMotor) hinge->enableAngularMotor(true, s.angularSpeed, s.angularTorque * StepSeconds);
            m_joint = std::move(hinge);
            break;
        }
        case Dynamics::JointType::Slider:
        {
            auto slider = std::make_unique<btSliderConstraint>(a, b, frameA, frameB, true);
            slider->setLowerLinLimit(s.linearLower.x);
            slider->setUpperLinLimit(s.linearUpper.x);
            slider->setLowerAngLimit(s.angularLower.x);
            slider->setUpperAngLimit(s.angularUpper.x);
            if (s.linearMotor)
            {
                slider->setPoweredLinMotor(true);
                slider->setTargetLinMotorVelocity(s.linearSpeed);
                slider->setMaxLinMotorForce(s.linearForce);
            }
            if (s.angularMotor)
            {
                slider->setPoweredAngMotor(true);
                slider->setTargetAngMotorVelocity(s.angularSpeed);
                slider->setMaxAngMotorForce(s.angularTorque);
            }
            m_joint = std::move(slider);
            break;
        }
        case Dynamics::JointType::ConeTwist:
        {
            auto cone = std::make_unique<btConeTwistConstraint>(a, b, frameA, frameB);
            if (own) cone->setLimit(s.swingZ, s.swingY, s.twist);
            else cone->setLimit(s.swingZ, s.swingY, s.twist, d.softness, d.bias, d.relaxation);
            if (d.damping >= 0.f) cone->setDamping(d.damping);
            if (d.fixThreshold >= 0.f) cone->setFixThresh(d.fixThreshold);
            if (s.poseMotor)
            {
                cone->enableMotor(true);
                cone->setMaxMotorImpulse(s.poseTorque * StepSeconds);
                cone->setMotorTargetInConstraintSpace(btQuaternion(s.poseTarget.x, s.poseTarget.y, s.poseTarget.z, s.poseTarget.w));
            }
            m_joint = std::move(cone);
            break;
        }
        case Dynamics::JointType::SixDof:
        {
            const auto limits = [&](auto& joint)
            {
                joint.setLinearLowerLimit(ToBullet(s.linearLower));
                joint.setLinearUpperLimit(ToBullet(s.linearUpper));
                joint.setAngularLowerLimit(ToBullet(s.angularLower));
                joint.setAngularUpperLimit(ToBullet(s.angularUpper));
            };
            if (!d.imported)
            {
                auto spring = std::make_unique<btGeneric6DofSpring2Constraint>(a, b, frameA, frameB);
                limits(*spring);
                for (int axis = 3; axis < 6; ++axis)
                {
                    spring->enableSpring(axis, true);
                    spring->setStiffness(axis, s.angularStiffness[axis - 3]);
                    spring->setDamping(axis, s.angularDamping[axis - 3]);
                }
                spring->setEquilibriumPoint();
                m_joint = std::move(spring);
                break;
            }
            auto spring = std::make_unique<btGeneric6DofSpringConstraint>(a, b, frameA, frameB, true);
            limits(*spring);
            for (int axis = 0; axis < 6; ++axis)
                if (const float stiffness = axis < 3 ? s.linearStiffness[axis] : s.angularStiffness[axis - 3]; stiffness > 0.f)
                {
                    spring->enableSpring(axis, true);
                    spring->setStiffness(axis, stiffness);
                    spring->setEquilibriumPoint(axis, 0.f);
                }
            m_joint = std::move(spring);
            break;
        }
        }
        m_home->world->addConstraint(m_joint.get(), !s.bodiesCollide);
    }
    ~BulletJoint() override { if (m_home) m_home->world->removeConstraint(m_joint.get()); }
    void SetTurnLimits(const glm::vec3& lower, const glm::vec3& upper) override
    {
        if (auto* cone = dynamic_cast<btConeTwistConstraint*>(m_joint.get())) cone->setLimit(upper.z, upper.y, upper.x);
        else if (auto* hinge = dynamic_cast<btHingeConstraint*>(m_joint.get())) hinge->setLimit(lower.z, upper.z);
        else if (auto* spring = dynamic_cast<btGeneric6DofSpring2Constraint*>(m_joint.get()))
        {
            spring->setAngularLowerLimit(ToBullet(lower));
            spring->setAngularUpperLimit(ToBullet(upper));
        }
    }

private:
    // Two of Bullet's motors are given the impulse of a step in place of a torque.
    static constexpr float StepSeconds = 1.f / 60.f;
    std::unique_ptr<BulletWorld>& m_home;
    std::unique_ptr<btTypedConstraint> m_joint;
};

class BulletCloth final : public BackendCloth
{
public:
    BulletCloth(std::unique_ptr<BulletWorld>& home, const ClothDescription& d) : m_home(home)
    {
        if (d.rope)
        {
            std::vector<btVector3> positions;
            positions.reserve(d.nodes.size());
            for (const glm::vec3& node : d.nodes) positions.push_back(ToBullet(node));
            std::vector<btScalar> masses(positions.size(), btScalar(1));
            m_soft = std::make_unique<btSoftBody>(&m_home->soft, int(positions.size()), positions.data(), masses.data());
            for (const auto& link : d.links) m_soft->appendLink(link[0], link[1]);
        }
        else
        {
            std::vector<btScalar> vertices;
            vertices.reserve(d.nodes.size() * 3);
            for (const glm::vec3& node : d.nodes) vertices.insert(vertices.end(), { node.x, node.y, node.z });
            m_soft.reset(btSoftBodyHelpers::CreateFromTriMesh(m_home->soft, vertices.data(), d.triangles.data(),
                int(d.triangles.size() / 3), false));
        }
        if (!m_soft) return;
        m_soft->setUserPointer(nullptr);   // no body: contacts are not reported
        btSoftBody::Material* material = m_soft->appendMaterial();
        material->m_kLST = d.stretchStiffness;
        material->m_kAST = d.bendStiffness;
        if (d.bendStiffness > 0.f && !d.rope) m_soft->generateBendingConstraints(2, material);
        auto& c = m_soft->m_cfg;
        c.kDP = d.damping;
        c.kDG = d.drag;
        c.kDF = d.friction;
        c.piterations = d.iterations;
        c.viterations = std::max(1, d.iterations / 2);
        c.citerations = d.clusterIterations;
        c.kSRHR_CL = d.clusterHardness.x;
        c.kSKHR_CL = d.clusterHardness.y;
        c.kSSHR_CL = d.clusterHardness.z;
        c.kSR_SPLT_CL = d.clusterImpulseSplit.x;
        c.kSK_SPLT_CL = d.clusterImpulseSplit.y;
        c.kSS_SPLT_CL = d.clusterImpulseSplit.z;
        c.collisions = btSoftBody::fCollision::SDF_RS;
        if (d.clusterCount > 0 && !d.rope)
        {
            m_soft->generateClusters(d.clusterCount);
            c.collisions |= btSoftBody::fCollision::CL_RS;
        }
        if (d.selfCollision) c.collisions |= btSoftBody::fCollision::VF_SS;
        m_soft->getCollisionShape()->setMargin(d.margin);
        // Ropes have links but no faces; face-area mass distribution divides by
        // zero and poisons Bullet's constraint matrices with NaNs.
        m_soft->setTotalMass(d.mass, !d.rope);
        for (int node : d.fixed) m_soft->setMass(node, 0.f);
        m_home->world->addSoftBody(m_soft.get(), d.layer, d.mask);
    }
    ~BulletCloth() override { if (m_home && m_soft) m_home->world->removeSoftBody(m_soft.get()); }
    bool Valid() const { return m_soft != nullptr; }
    void Place(int index, const glm::vec3& position) override
    {
        auto& node = m_soft->m_nodes[index];
        node.m_x = node.m_q = ToBullet(position);
        node.m_v.setZero();
    }
    void Push(const glm::vec3& force, const glm::vec3& acceleration) override
    {
        if (force != glm::vec3(0.f)) m_soft->addForce(ToBullet(force));
        if (acceleration != glm::vec3(0.f))
            for (int i = 0; i < m_soft->m_nodes.size(); ++i)
                if (const btScalar inverseMass = m_soft->m_nodes[i].m_im; inverseMass > 0.f)
                    m_soft->addForce(ToBullet(acceleration / inverseMass), i);
    }
    void Attach(int node, BackendBody& body, bool ignoreBody) override
    { m_soft->appendAnchor(node, static_cast<BulletBody&>(body).body.get(), ignoreBody); }
    void Positions(std::vector<glm::vec3>& out) const override
    {
        out.resize(size_t(m_soft->m_nodes.size()));
        for (size_t i = 0; i < out.size(); ++i) out[i] = ToGlm(m_soft->m_nodes[int(i)].m_x);
    }
    int Links() const override { return m_soft->m_links.size(); }
    int Faces() const override { return m_soft->m_faces.size(); }
    int Attachments() const override { return m_soft->m_anchors.size(); }
    int Clusters() const override { return m_soft->m_clusters.size(); }

private:
    std::unique_ptr<BulletWorld>& m_home;
    std::unique_ptr<btSoftBody> m_soft;
};

class BulletBackend final : public PhysicsBackend
{
public:
    PhysicsEngine Kind() const override { return PhysicsEngine::Bullet; }
    std::unique_ptr<BackendBody> CreateBody(const BodyDescription& description) override
    {
        BodyDescription d = description;
        if (d.shape && d.shape->engine != PhysicsEngine::Bullet) d.shape = BuildBulletShape(d.shape->Parts(), true);
        if (!d.shape) return nullptr;
        return std::make_unique<BulletBody>(m_world, d);
    }
    std::unique_ptr<BackendJoint> CreateJoint(const JointDescription& d) override
    { return d.first == d.second ? nullptr : std::make_unique<BulletJoint>(m_world, d); }
    std::unique_ptr<BackendCloth> CreateCloth(const ClothDescription& d) override
    {
        auto cloth = std::make_unique<BulletCloth>(m_world, d);
        if (!cloth->Valid()) return nullptr;
        return cloth;
    }
    void SetIterations(int count) override { m_world->world->getSolverInfo().m_numIterations = count; }
    // maxSubSteps = 0 disables Bullet's float accumulator. The adapter's
    // double accumulator makes chunking independent of the output frame rate.
    void Step(float seconds) override { m_world->world->stepSimulation(seconds, 0, seconds); }
    void RayCast(const glm::vec3& from, const glm::vec3& to, uint32_t mask, std::vector<BackendHit>& hits) const override
    {
        btCollisionWorld::AllHitsRayResultCallback all(ToBullet(from), ToBullet(to));
        all.m_collisionFilterMask = static_cast<short>(mask);
        m_world->world->rayTest(all.m_rayFromWorld, all.m_rayToWorld, all);
        for (int i = 0; i < all.m_collisionObjects.size(); ++i)
            if (const btCollisionObject* object = all.m_collisionObjects[i])
                hits.push_back({ static_cast<const BackendBody*>(object->getUserPointer()), ToGlm(all.m_hitPointWorld[i]),
                    glm::normalize(ToGlm(all.m_hitNormalWorld[i])), all.m_hitFractions[i] });
    }
    void SphereCast(const glm::vec3& from, const glm::vec3& to, float radius, uint32_t mask,
        std::vector<BackendHit>& hits) const override
    {
        struct All final : btCollisionWorld::ConvexResultCallback
        {
            std::vector<BackendHit>& hits;
            explicit All(std::vector<BackendHit>& out) : hits(out) {}
            btScalar addSingleResult(btCollisionWorld::LocalConvexResult& r, bool inWorld) override
            {
                const btVector3 normal = inWorld ? r.m_hitNormalLocal
                    : r.m_hitCollisionObject->getWorldTransform().getBasis() * r.m_hitNormalLocal;
                hits.push_back({ static_cast<const BackendBody*>(r.m_hitCollisionObject->getUserPointer()),
                    ToGlm(r.m_hitPointLocal), glm::normalize(ToGlm(normal)), r.m_hitFraction });
                return btScalar(1.0);   // keep collecting beyond the first hit
            }
        } all(hits);
        all.m_collisionFilterMask = static_cast<short>(mask);
        btSphereShape sphere(radius);
        m_world->world->convexSweepTest(&sphere, ToBullet(Pose { from }), ToBullet(Pose { to }), all);
    }
    void VisitContacts(const std::function<void(const ContactPair&)>& visit) const override
    {
        std::vector<ContactPoint> points;
        for (int i = 0; i < m_world->dispatcher->getNumManifolds(); ++i)
        {
            const btPersistentManifold* manifold = m_world->dispatcher->getManifoldByIndexInternal(i);
            points.clear();
            for (int p = 0; p < manifold->getNumContacts(); ++p)
                if (const btManifoldPoint& point = manifold->getContactPoint(p); point.getDistance() <= 0.f)
                    points.push_back({ ToGlm(point.getPositionWorldOnA()), ToGlm(point.getPositionWorldOnB()),
                        ToGlm(point.m_normalWorldOnB), ToGlm(point.m_localPointA), ToGlm(point.m_localPointB),
                        point.getDistance(), point.getAppliedImpulse() });
            if (!points.empty())
                visit({ static_cast<const BackendBody*>(manifold->getBody0()->getUserPointer()),
                    static_cast<const BackendBody*>(manifold->getBody1()->getUserPointer()), points });
        }
    }
    void Close() override { m_world.reset(); }

private:
    std::unique_ptr<BulletWorld> m_world = std::make_unique<BulletWorld>();
};
}

std::unique_ptr<PhysicsBackend> CreateBulletBackend() { return std::make_unique<BulletBackend>(); }
}
