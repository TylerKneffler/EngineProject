#include "Core/Physics/Dynamics/World.h"

#include "Core/Physics/Dynamics/ContactSolver.h"
#include "Core/Physics/Dynamics/JointSolver.h"
#include "Core/Physics/Dynamics/SoftBody.h"
#include <chrono>
#include <numeric>

namespace Engine::Dynamics
{
namespace
{
using Clock = std::chrono::steady_clock;
double Milliseconds(Clock::time_point from, Clock::time_point to)
{ return std::chrono::duration<double, std::milli>(to - from).count(); }

uint64_t PairKey(uint32_t a, uint32_t b) { return a < b ? uint64_t(a) << 32 | b : uint64_t(b) << 32 | a; }

// Eigenvectors of a symmetric matrix as a rotation (Jacobi).
void PrincipalAxes(Mat3 m, Quat& axes, Vec3& values)
{
    Mat3 v(1.f);
    const float size = std::abs(m[0][0]) + std::abs(m[1][1]) + std::abs(m[2][2]);
    for (int sweep = 0; sweep < 24; ++sweep)
    {
        int p = 0, q = 1;
        if (std::abs(m[0][2]) > std::abs(m[p][q])) { p = 0; q = 2; }
        if (std::abs(m[1][2]) > std::abs(m[p][q])) { p = 1; q = 2; }
        if (std::abs(m[p][q]) <= 1e-6f * size) break;
        const float theta = (m[q][q] - m[p][p]) / (2.f * m[p][q]);
        const float t = (theta >= 0.f ? 1.f : -1.f) / (std::abs(theta) + std::sqrt(theta * theta + 1.f));
        const float c = 1.f / std::sqrt(t * t + 1.f), s = t * c;
        Mat3 r(1.f);
        r[p][p] = c; r[q][q] = c; r[p][q] = -s; r[q][p] = s;
        m = glm::transpose(r) * m * r;
        v = v * r;
    }
    if (glm::determinant(v) < 0.f) v[2] = -v[2];
    axes = glm::normalize(glm::quat_cast(v));
    values = { m[0][0], m[1][1], m[2][2] };
}
}

Mat3 WorldInverseInertia(const Quat& axes, const Vec3& inertia, const Vec3& inverse, bool anyFrozen, const glm::bvec3& frozen)
{
    if (inverse == Vec3(0.f)) return Mat3(0.f);
    const Mat3 r = glm::mat3_cast(axes);
    const auto tensor = [&](const Vec3& d)
    {
        const Vec3 x = r[0] * d.x, y = r[1] * d.y, z = r[2] * d.z;
        const float xx = x.x * r[0].x + y.x * r[1].x + z.x * r[2].x, yy = x.y * r[0].y + y.y * r[1].y + z.y * r[2].y;
        const float zz = x.z * r[0].z + y.z * r[1].z + z.z * r[2].z, xy = x.x * r[0].y + y.x * r[1].y + z.x * r[2].y;
        const float xz = x.x * r[0].z + y.x * r[1].z + z.x * r[2].z, yz = x.y * r[0].z + y.y * r[1].z + z.y * r[2].z;
        return Mat3(xx, xy, xz, xy, yy, yz, xz, yz, zz);
    };
    if (!anyFrozen) return tensor(inverse);
    // Turning only about the free axes: the inverse of the inertia that is left.
    Mat3 left = tensor(inertia);
    for (int i = 0; i < 3; ++i)
        if (frozen[i])
        {
            for (int j = 0; j < 3; ++j) left[i][j] = left[j][i] = 0.f;
            left[i][i] = 1.f;
        }
    left = glm::inverse(left);
    for (int i = 0; i < 3; ++i) if (frozen[i]) left[i] = Vec3(0.f);
    return left;
}

// ---------------------------------------------------------------- body

void Body::SetPose(const Pose& pose)
{
    m_pose = pose;
    UpdateCenter();
    if (m_motion == Motion::Static)
    {
        for (uint32_t index : m_contacts)
        {
            const Contact& contact = m_world->m_contacts[index];
            (contact.a == this ? contact.b : contact.a)->Wake();
        }
        m_reached = pose;
    }
    else Wake();
    m_world->QueueMoved(*this);
}
void Body::Teleport(const Pose& pose)
{
    SetPose(pose);
    m_reached = pose;
}
void Body::SetLinearVelocity(const Vec3& value) { m_velocity = value; if (value != Vec3(0.f)) Wake(); }
void Body::SetAngularVelocity(const Vec3& value) { m_spin = value; if (value != Vec3(0.f)) Wake(); }
void Body::AddForce(const Vec3& force) { m_force += force; Wake(); }
void Body::AddTorque(const Vec3& torque) { m_torque += torque; Wake(); }
void Body::AddImpulse(const Vec3& impulse)
{
    m_velocity += impulse * m_inverseMass * Vec3(!m_frozenPosition.x, !m_frozenPosition.y, !m_frozenPosition.z);
    Wake();
}
void Body::AddAngularImpulse(const Vec3& impulse) { m_spin += InverseInertia() * impulse; Wake(); }
void Body::SetGravity(const Vec3& acceleration)
{
    if (acceleration == m_gravity) return;
    m_gravity = acceleration;
    Wake();
}
void Body::SetFrozen(const glm::bvec3& position, const glm::bvec3& rotation)
{
    if (position == m_frozenPosition && rotation == m_frozenRotation) return;
    m_frozenPosition = position;
    m_frozenRotation = rotation;
    m_anyRotationFrozen = rotation.x || rotation.y || rotation.z;
    Wake();
}
Mat3 Body::InverseInertia() const
{
    return WorldInverseInertia(m_pose.q * m_localAxes, m_inertia, m_inverseInertia, m_anyRotationFrozen, m_frozenRotation);
}
void Body::Wake()
{
    if (m_motion != Motion::Dynamic) return;
    m_sleepTime = 0.f;
    m_awake = true;
}
void Body::SetShape(ShapePtr shape, float mass)
{
    const Vec3 before = m_center;
    m_shape = std::move(shape);
    m_mass = mass;
    UpdateMass();
    // The same movement about the new center.
    m_velocity += glm::cross(m_spin, m_center - before);
    m_world->ForgetContacts(*this, true);
    Wake();
    m_world->QueueMoved(*this);
}
void Body::UpdateMass()
{
    const MassProperties mass = (m_massShape ? m_massShape : m_shape)->Mass();
    m_localCenter = mass.center;
    m_localAxes = Quat(1.f, 0.f, 0.f, 0.f);
    m_inertia = m_inverseInertia = Vec3(0.f);
    m_inverseMass = 0.f;
    if (m_motion == Motion::Dynamic)
    {
        m_mass = std::max(m_mass, 1e-6f);
        m_inverseMass = 1.f / m_mass;
        const float scale = mass.volume > 0.f ? m_mass / mass.volume : 0.f;
        const Mat3 inertia = mass.inertia * scale;
        if (inertia[0][1] == 0.f && inertia[0][2] == 0.f && inertia[1][2] == 0.f)
            m_inertia = { inertia[0][0], inertia[1][1], inertia[2][2] };
        else PrincipalAxes(inertia, m_localAxes, m_inertia);
        // Needles and plates: an axis with next to no inertia only makes noise.
        const float least = std::max(1e-3f * std::max({ m_inertia.x, m_inertia.y, m_inertia.z }), 1e-12f);
        m_inertia = glm::max(m_inertia, Vec3(least));
        m_inverseInertia = 1.f / m_inertia;
    }
    UpdateCenter();
    const Aabb& bounds = m_shape->LocalBounds();
    m_reach = glm::length(glm::max(glm::abs(bounds.lo - m_localCenter), glm::abs(bounds.hi - m_localCenter)));
    const Vec3 half = bounds.Half();
    m_thickness = std::max(std::min({ half.x, half.y, half.z }), 1e-3f);
}

// ---------------------------------------------------------------- world

struct World::Solver
{
    std::vector<SolverBody> bodies;
    std::vector<SolverBodyInput> inputs;
    std::vector<Joint*> joints, sortedJoints;
    std::vector<uint32_t> jointColors;       // first joint of each color
    struct Patch { uint32_t contact, patch; int a, b, count; };
    std::vector<Patch> patches;
    std::vector<uint8_t> colors;
    std::vector<uint64_t> used;
    std::vector<WideContact> constraints;    // four patches each
    std::vector<uint32_t> groups;            // first patch of each, in the order of the colors
    Crew crew;
    std::vector<uint32_t> contactColors;
    uint32_t serialJoints = 0, serialContacts = 0;   // from here on one after another
    std::vector<std::vector<uint32_t>> found;
    std::vector<uint32_t> active, parent;
    std::vector<float> rest;
    int dynamicCount = 0, fixedIndex = 0;

    // Constraints of one color share no dynamic body: they can be solved in
    // any order, on any thread, with the same result. kind (0 to 3) sorts
    // those of a color, so that alike ones lie together.
    template <class Item, class Get, class Kind> uint32_t Color(const std::vector<Item>& items, Get&& get, Kind&& kind, std::vector<uint32_t>& starts,
        std::vector<uint32_t>& order)
    {
        // Colors for pairs, then for what kinematic bodies push, then for what
        // never moves: the last one solved wins, so nothing is pressed through the ground.
        constexpr int Pairs = 24, Pushed = 40, All = 60;
        used.assign(size_t(dynamicCount) + 1, 0);
        colors.resize(items.size());
        std::vector<uint32_t> counts((All + 1) * 4, 0);
        for (size_t i = 0; i < items.size(); ++i)
        {
            const auto [a, b] = get(items[i]);
            const bool freeA = a < dynamicCount, freeB = b < dynamicCount;
            const uint64_t taken = (freeA ? used[a] : 0) | (freeB ? used[b] : 0);
            const bool pair = freeA && freeB, still = std::max(a, b) == fixedIndex;
            int color = pair ? 0 : still ? Pushed : Pairs;
            const int end = pair ? Pairs : still ? All : Pushed;
            while (color < end && taken >> color & 1) ++color;
            if (color == end) color = All;
            else { if (freeA) used[a] |= 1ull << color; if (freeB) used[b] |= 1ull << color; }
            colors[i] = uint8_t(color);
            ++counts[color * 4 + (color < All ? kind(items[i]) : 0)];
        }
        starts.assign(1, 0);
        std::vector<uint32_t> next((All + 1) * 4, 0);
        uint32_t at = 0;
        for (int color = 0; color <= All; ++color)
        {
            const uint32_t before = at;
            for (int k = color * 4; k < color * 4 + 4; ++k) { next[k] = at; at += counts[k]; }
            if (color < All && at > before) starts.push_back(at);
        }
        order.resize(items.size());
        for (size_t i = 0; i < items.size(); ++i)
            order[next[colors[i] * 4 + (colors[i] < All ? kind(items[i]) : 0)]++] = uint32_t(i);
        return starts.back();
    }
};

World::World() : m_solver(std::make_unique<Solver>()) {}
World::~World()
{
    for (SoftBody* soft : m_softBodies) delete soft;
    for (Joint* joint : m_joints) delete joint;
    for (Body* body : m_bodies) delete body;
}

Body* World::CreateBody(const BodySettings& s)
{
    if (!s.shape) return nullptr;
    Body* body = new Body;
    if (m_freeBodies.empty()) { body->m_index = uint32_t(m_bodies.size()); m_bodies.push_back(body); }
    else { body->m_index = m_freeBodies.back(); m_freeBodies.pop_back(); m_bodies[body->m_index] = body; }
    body->m_world = this;
    body->m_motion = s.motion;
    body->m_shape = s.shape;
    body->m_massShape = s.massShape;
    body->m_pose = body->m_stepStart = body->m_reached = { s.pose.p, glm::normalize(s.pose.q) };
    body->m_mass = s.mass;
    body->m_friction = s.friction;
    body->m_restitution = s.restitution;
    body->m_linearDamping = s.linearDamping;
    body->m_angularDamping = s.angularDamping;
    body->m_gravity = s.gravity;
    body->m_velocity = s.motion == Motion::Dynamic ? s.linearVelocity : Vec3(0.f);
    body->m_spin = s.motion == Motion::Dynamic ? s.angularVelocity : Vec3(0.f);
    body->m_layer = s.layer;
    body->m_mask = s.mask;
    body->m_family = s.family;
    body->m_trigger = s.trigger;
    body->m_continuous = s.continuous;
    body->m_allowSleep = s.allowSleep;
    body->m_user = s.user;
    body->UpdateMass();
    QueueMoved(*body);
    return body;
}
void World::DestroyBody(Body* body)
{
    if (!body) return;
    ForgetContacts(*body, true);
    while (!body->m_joints.empty()) DestroyJoint(body->m_joints.back());
    for (SoftBody* soft : m_softBodies) soft->Forget(body);
    if (body->m_queued) m_moved.erase(std::find(m_moved.begin(), m_moved.end(), body));
    if (body->m_proxy != BoundsTree::None) (body->m_motion == Motion::Static ? m_still : m_moving).Remove(body->m_proxy);
    m_bodies[body->m_index] = nullptr;
    m_freeBodies.push_back(body->m_index);
    delete body;
}
Joint* World::CreateJoint(const JointSettings& s)
{
    if (s.a == s.b) return nullptr;
    Joint* joint = new Joint(s);
    m_joints.push_back(joint);
    for (Body* body : { s.a, s.b })
        if (body) { body->m_joints.push_back(joint); body->Wake(); }
    if (s.a && s.b && !s.bodiesCollide)
        if (const auto found = m_pairs.find(PairKey(s.a->m_index, s.b->m_index)); found != m_pairs.end())
            RemoveContact(found->second);
    return joint;
}
void World::DestroyJoint(Joint* joint)
{
    if (!joint) return;
    for (Body* body : { joint->settings.a, joint->settings.b })
        if (body)
        {
            body->m_joints.erase(std::find(body->m_joints.begin(), body->m_joints.end(), joint));
            body->Wake();
            QueueMoved(*body);   // the two may touch from now on
        }
    m_joints.erase(std::find(m_joints.begin(), m_joints.end(), joint));
    delete joint;
}
SoftBody* World::CreateSoftBody(SoftBodySettings s)
{
    SoftBody* soft = new SoftBody(*this, std::move(s));
    m_softBodies.push_back(soft);
    return soft;
}
void World::DestroySoftBody(SoftBody* soft)
{
    if (!soft) return;
    m_softBodies.erase(std::find(m_softBodies.begin(), m_softBodies.end(), soft));
    delete soft;
}

// ---------------------------------------------------------------- pairs

void World::QueueMoved(Body& body)
{
    if (body.m_queued) return;
    body.m_queued = true;
    m_moved.push_back(&body);
}
void World::PlaceProxy(Body& body)
{
    // Room for a step or two of movement, so that most steps change nothing.
    Aabb box = body.Bounds();
    BoundsTree& tree = body.m_motion == Motion::Static ? m_still : m_moving;
    if (body.m_motion != Motion::Static)
    {
        const float room = settings.margin + std::min(.1f, .1f * body.m_reach);
        box = box.Grown(room);
        const Vec3 ahead = body.m_velocity * .034f;
        box.lo += glm::min(ahead, Vec3(0.f));
        box.hi += glm::max(ahead, Vec3(0.f));
    }
    if (body.m_proxy == BoundsTree::None) body.m_proxy = tree.Insert(box, body.m_index);
    else tree.Move(body.m_proxy, box);
}
bool World::MayCollide(const Body& a, const Body& b) const
{
    if (&a == &b || (a.m_motion == Motion::Static && b.m_motion == Motion::Static)) return false;
    if (!(a.m_layer & b.m_mask) || !(b.m_layer & a.m_mask)) return false;
    if (a.m_family && a.m_family == b.m_family) return false;
    const Body& fewer = a.m_joints.size() <= b.m_joints.size() ? a : b;
    const Body& other = &fewer == &a ? b : a;
    for (const Joint* joint : fewer.m_joints)
        if (!joint->settings.bodiesCollide && (joint->settings.a == &other || joint->settings.b == &other)) return false;
    return true;
}
void World::ForgetContacts(Body& body, bool wakeOthers)
{
    while (!body.m_contacts.empty())
    {
        const uint32_t index = body.m_contacts.back();
        const Contact& contact = m_contacts[index];
        if (wakeOthers) (contact.a == &body ? contact.b : contact.a)->Wake();
        RemoveContact(index);
    }
}
void World::RemoveContact(uint32_t index)
{
    Contact& contact = m_contacts[index];
    for (Body* body : { contact.a, contact.b })
    {
        auto& list = body->m_contacts;
        *std::find(list.begin(), list.end(), index) = list.back();
        list.pop_back();
        if (contact.touching) body->Wake();
    }
    m_pairs.erase(PairKey(contact.a->m_index, contact.b->m_index));
    contact.used = contact.touching = false;
    contact.patchCount = 0;
    m_freeContacts.push_back(index);
}
void World::FindPairs()
{
    for (Body* body : m_moved) PlaceProxy(*body);
    auto& found = m_solver->found;
    if (found.size() < m_moved.size()) found.resize(m_moved.size());
    parallel.For(m_moved.size(), 32, [&](size_t first, size_t last)
    {
        for (size_t i = first; i < last; ++i)
        {
            const Body& body = *m_moved[i];
            found[i].clear();
            const bool still = body.m_motion == Motion::Static;
            const Aabb& box = (still ? m_still : m_moving).Box(body.m_proxy);
            const auto visit = [&](uint32_t other) { if (MayCollide(body, *m_bodies[other])) found[i].push_back(other); };
            m_moving.Query(box, visit);
            if (!still) m_still.Query(box, visit);
        }
    });
    for (size_t i = 0; i < m_moved.size(); ++i)
    {
        Body* body = m_moved[i];
        body->m_queued = false;
        for (uint32_t other : found[i])
        {
            const auto [entry, added] = m_pairs.try_emplace(PairKey(body->m_index, other), 0u);
            if (!added) continue;
            uint32_t index = uint32_t(m_contacts.size());
            if (m_freeContacts.empty()) m_contacts.emplace_back();
            else { index = m_freeContacts.back(); m_freeContacts.pop_back(); }
            entry->second = index;
            Contact& contact = m_contacts[index];
            contact.a = m_bodies[std::min(body->m_index, other)];
            contact.b = m_bodies[std::max(body->m_index, other)];
            contact.used = true;
            contact.touching = contact.separated = false;
            contact.patchCount = 0;
            contact.responds = !contact.a->m_trigger && !contact.b->m_trigger &&
                (contact.a->m_motion == Motion::Dynamic || contact.b->m_motion == Motion::Dynamic);
            contact.a->m_contacts.push_back(index);
            contact.b->m_contacts.push_back(index);
        }
    }
    m_moved.clear();
}

// ---------------------------------------------------------------- contacts

void World::UpdateContact(Contact& contact, float seconds) const
{
    const Body& a = *contact.a;
    const Body& b = *contact.b;
    const auto boxOf = [&](const Body& body) -> const Aabb&
    { return (body.m_motion == Motion::Static ? m_still : m_moving).Box(body.m_proxy); };
    contact.separated = !boxOf(a).Overlaps(boxOf(b));
    if (contact.separated) return;

    // Known ahead of time: what the two can reach within the step, but no
    // more than half their thickness, or bodies would touch around corners.
    float thickness = FLT_MAX, turning = 0.f;
    for (const Body* body : { &a, &b })
        if (body->m_motion == Motion::Dynamic)
        {
            thickness = std::min(thickness, body->m_thickness);
            turning += glm::length(body->m_spin) * body->m_reach;
        }
    const float speed = glm::length(b.m_velocity - a.m_velocity) + std::min(turning, 4.f);
    const float margin = settings.margin + (thickness == FLT_MAX ? 0.f : std::min(speed * seconds, .5f * thickness));

    static thread_local ContactPatches found;
    static thread_local std::vector<Vec3> normals;
    normals.clear();
    for (int i = 0; i < contact.patchCount; ++i) normals.push_back(contact.patches[i].normal);
    const Vec3 origin = a.m_center;
    const Pose poseA { a.m_pose.p - origin, a.m_pose.q }, poseB { b.m_pose.p - origin, b.m_pose.q };
    Collide(*a.m_shape, poseA, *b.m_shape, poseB, margin, found, normals.data(), int(normals.size()));

    static thread_local std::vector<TouchPatch> before;
    before.assign(contact.patches.begin(), contact.patches.begin() + contact.patchCount);
    contact.patchCount = found.Count();
    if (int(contact.patches.size()) < found.Count()) contact.patches.resize(found.Count());
    const float near2 = std::max(4e-4f, 1e-3f * std::min(a.m_reach * a.m_reach, b.m_reach * b.m_reach));
    contact.touching = false;
    for (int i = 0; i < found.Count(); ++i)
    {
        const ContactPatch& from = found[i];
        TouchPatch& patch = contact.patches[i];
        patch.normal = from.normal;
        patch.count = from.count;
        patch.frictionImpulse = Vec3(0.f);
        patch.twistImpulse = 0.f;
        for (int p = 0; p < from.count; ++p)
        {
            TouchPoint& point = patch.points[p];
            point.point = from.points[p].point + origin;
            point.separation = from.points[p].separation;
            point.id = from.points[p].id;
            point.localA = InverseTransform(poseA, from.points[p].point);
            point.localB = InverseTransform(poseB, from.points[p].point);
            point.normalImpulse = point.stepImpulse = 0.f;
            contact.touching |= point.separation <= 0.f;
        }
        for (TouchPatch& old : before)
        {
            const float same = glm::dot(old.normal, patch.normal);
            if (same < .8f) continue;
            for (int p = 0; p < patch.count; ++p)
            {
                TouchPoint& point = patch.points[p];
                if (point.normalImpulse > 0.f) continue;
                int best = -1;
                float distance = near2;
                for (int o = 0; o < old.count; ++o)
                {
                    if (old.points[o].normalImpulse < 0.f) continue;   // taken
                    const float d = old.points[o].id == point.id ? 0.f : std::min(
                        LengthSquared(old.points[o].localA - point.localA), LengthSquared(old.points[o].localB - point.localB));
                    if (d < distance) { distance = d; best = o; }
                }
                if (best < 0) continue;
                point.normalImpulse = old.points[best].normalImpulse;
                old.points[best].normalImpulse = -1.f;
            }
            if (same > .95f && patch.frictionImpulse == Vec3(0.f))
            {
                patch.frictionImpulse = old.frictionImpulse - patch.normal * glm::dot(old.frictionImpulse, patch.normal);
                patch.twistImpulse = old.twistImpulse;
                old.frictionImpulse = Vec3(0.f);   // for one patch only
                old.twistImpulse = 0.f;
            }
        }
    }
    if (contact.responds && contact.patchCount)
    {
        contact.friction = a.m_friction * b.m_friction;
        contact.restitution = a.m_restitution * b.m_restitution;
        if (surfacePair) surfacePair(a, b, contact.friction, contact.restitution);
    }
}
void World::UpdateContacts(float seconds)
{
    auto& active = m_solver->active;
    active.clear();
    const auto asleep = [](const Body& body)
    { return body.m_motion == Motion::Static || (body.m_motion == Motion::Dynamic && !body.m_awake) ||
        (body.m_motion == Motion::Kinematic && body.m_velocity == Vec3(0.f) && body.m_spin == Vec3(0.f)); };
    for (uint32_t i = 0; i < m_contacts.size(); ++i)
    {
        const Contact& contact = m_contacts[i];
        if (!contact.used) continue;
        // Kinematic against kinematic or static: always looked at, their shapes may change.
        if (asleep(*contact.a) && asleep(*contact.b) &&
            (contact.a->m_motion == Motion::Dynamic || contact.b->m_motion == Motion::Dynamic))
            continue;
        active.push_back(i);
    }
    parallel.For(active.size(), 8, [&](size_t first, size_t last)
    {
        for (size_t i = first; i < last; ++i) UpdateContact(m_contacts[active[i]], seconds);
    });
    for (uint32_t index : active)
        if (m_contacts[index].separated) RemoveContact(index);
}

// ---------------------------------------------------------------- islands

void World::UpdateIslands()
{
    // Bodies joined by contacts and joints rest and wake together.
    auto& parent = m_solver->parent;
    auto& rest = m_solver->rest;
    parent.resize(m_bodies.size());
    std::iota(parent.begin(), parent.end(), 0u);
    rest.assign(m_bodies.size(), FLT_MAX);
    const auto root = [&](uint32_t i)
    {
        while (parent[i] != i) { parent[i] = parent[parent[i]]; i = parent[i]; }
        return i;
    };
    const auto join = [&](const Body* a, const Body* b)
    {
        if (!a || !b || a->m_motion != Motion::Dynamic || b->m_motion != Motion::Dynamic) return;
        const uint32_t x = root(a->m_index), y = root(b->m_index);
        if (x != y) parent[std::max(x, y)] = std::min(x, y);
    };
    const auto pushedBy = [](const Body* body)
    { return body && body->m_motion == Motion::Kinematic && (body->m_velocity != Vec3(0.f) || body->m_spin != Vec3(0.f)); };
    for (const Contact& contact : m_contacts)
        if (contact.used && contact.responds && contact.patchCount)
        {
            join(contact.a, contact.b);
            if (pushedBy(contact.a)) contact.b->Wake();
            if (pushedBy(contact.b)) contact.a->Wake();
        }
    for (const Joint* joint : m_joints)
    {
        join(joint->A(), joint->B());
        if (pushedBy(joint->A()) && joint->B()) joint->B()->Wake();
        if (pushedBy(joint->B()) && joint->A()) joint->A()->Wake();
    }
    for (Body* body : m_bodies)
        if (body && body->m_motion == Motion::Dynamic)
        {
            const bool may = settings.allowSleep && body->m_allowSleep && !body->m_touchesSoft &&
                body->m_force == Vec3(0.f) && body->m_torque == Vec3(0.f);
            float& least = rest[root(body->m_index)];
            least = std::min(least, may ? body->m_sleepTime : 0.f);
        }
    for (Body* body : m_bodies)
        if (body && body->m_motion == Motion::Dynamic)
        {
            const bool awake = rest[root(body->m_index)] < settings.sleepSeconds;
            if (awake && !body->m_awake) body->m_sleepTime = 0.f;
            if (!awake && body->m_awake) body->m_velocity = body->m_spin = Vec3(0.f);
            body->m_awake = awake;
        }
}

// ---------------------------------------------------------------- solver

namespace
{
}

void World::Solve(float seconds)
{
    Solver& solver = *m_solver;
    const int substeps = std::max(1, settings.substeps);
    const float h = seconds / float(substeps), inverseH = 1.f / h;

    // The awake dynamic bodies, then the kinematic ones, then one that never moves.
    auto& inputs = solver.inputs;
    inputs.clear();
    for (Body* body : m_bodies)
        if (body && body->m_motion == Motion::Dynamic && body->m_awake)
        { body->m_solverIndex = int(inputs.size()); inputs.push_back({ body }); }
        else if (body) body->m_solverIndex = -1;
    solver.dynamicCount = int(inputs.size());
    const int dynamicCount = solver.dynamicCount;
    m_statistics.awakeBodies = dynamicCount;
    for (Body* body : m_bodies)
        if (body && body->m_motion == Motion::Kinematic && (!body->m_contacts.empty() || !body->m_joints.empty()))
        { body->m_solverIndex = int(inputs.size()); inputs.push_back({ body }); }
    const int still = solver.fixedIndex = int(inputs.size());
    inputs.emplace_back();
    solver.bodies.assign(inputs.size(), {});
    parallel.For(size_t(still), 128, [&](size_t first, size_t last)
    {
        for (size_t i = first; i < last; ++i)
        {
            SolverBodyInput& input = inputs[i];
            SolverBody& state = solver.bodies[i];
            const Body& body = *input.body;
            state.v = body.m_velocity;
            state.w = body.m_spin;
            if (int(i) >= dynamicCount) continue;
            const Vec3 free(!body.m_frozenPosition.x, !body.m_frozenPosition.y, !body.m_frozenPosition.z);
            input.axes = body.m_pose.q * body.m_localAxes;
            input.inertia = body.m_inertia;
            input.inverseInertia = body.m_inverseInertia;
            input.acceleration = (body.m_gravity + body.m_force * body.m_inverseMass) * free;
            input.torque = body.m_torque;
            input.linearKeep = std::pow(1.f - std::clamp(body.m_linearDamping, 0.f, 1.f), h);
            input.angularKeep = std::pow(1.f - std::clamp(body.m_angularDamping, 0.f, 1.f), h);
            const float most = std::max({ input.inertia.x, input.inertia.y, input.inertia.z });
            input.round = !body.m_anyRotationFrozen &&
                most - std::min({ input.inertia.x, input.inertia.y, input.inertia.z }) < 1e-3f * most;
            state.v *= free;
            if (body.m_anyRotationFrozen)
                state.w *= Vec3(!body.m_frozenRotation.x, !body.m_frozenRotation.y, !body.m_frozenRotation.z);
            state.inverseMass = free * body.m_inverseMass;
            state.inverseInertia = body.InverseInertia();
        }
    });
    SolverBody* bodies = solver.bodies.data();
    const auto place = [&](const Body* body) { return body && body->m_solverIndex >= 0 ? body->m_solverIndex : still; };

    std::vector<uint32_t> order;
    solver.joints.clear();
    for (Joint* joint : m_joints)
    {
        const int a = place(joint->A()), b = place(joint->B());
        if (a >= dynamicCount && b >= dynamicCount) continue;
        joint->solverA = a;
        joint->solverB = b;
        solver.joints.push_back(joint);
    }
    solver.serialJoints = solver.Color(solver.joints, [](const Joint* joint)
        { return std::pair<int, int>(joint->solverA, joint->solverB); }, [](const Joint*) { return 0; }, solver.jointColors, order);
    solver.sortedJoints.resize(solver.joints.size());
    for (size_t i = 0; i < order.size(); ++i) solver.sortedJoints[i] = solver.joints[order[i]];
    parallel.For(solver.sortedJoints.size(), 32, [&](size_t first, size_t last)
    {
        for (size_t i = first; i < last; ++i)
            solver.sortedJoints[i]->Prepare(solver.sortedJoints[i]->solverA, solver.sortedJoints[i]->solverB);
    });

    solver.patches.clear();
    for (uint32_t i = 0; i < m_contacts.size(); ++i)
    {
        const Contact& contact = m_contacts[i];
        if (!contact.used || !contact.responds || !contact.patchCount) continue;
        const int a = place(contact.a), b = place(contact.b);
        if (a >= dynamicCount && b >= dynamicCount) continue;
        for (int patch = 0; patch < contact.patchCount; ++patch)
            if (contact.patches[patch].count) solver.patches.push_back({ i, uint32_t(patch), a, b, contact.patches[patch].count });
    }
    solver.serialContacts = solver.Color(solver.patches, [](const Solver::Patch& patch)
        { return std::pair<int, int>(patch.a, patch.b); }, [](const Solver::Patch& patch) { return 4 - patch.count; },
        solver.contactColors, order);
    // Groups of four within each color; the leftover patches one by one.
    solver.groups.clear();
    for (size_t color = 0; color + 1 < solver.contactColors.size(); ++color)
    {
        const uint32_t begin = solver.contactColors[color], end = solver.contactColors[color + 1];
        solver.contactColors[color] = uint32_t(solver.groups.size());
        for (uint32_t i = begin; i < end; i += 4) solver.groups.push_back(i);
    }
    const uint32_t firstSerial = solver.serialContacts;
    solver.contactColors.back() = solver.serialContacts = uint32_t(solver.groups.size());
    for (uint32_t i = firstSerial; i < solver.patches.size(); ++i) solver.groups.push_back(i);
    solver.constraints.resize(solver.groups.size());
    m_statistics.patches = int(solver.patches.size());
    m_statistics.colors = int(solver.contactColors.size()) - 1;
    const Softness contactSoft = MakeSoftness(std::min(settings.contactHertz, .25f * inverseH), settings.contactDamping, h);
    const Softness stillSoft = MakeSoftness(2.f * std::min(settings.contactHertz, .25f * inverseH), settings.contactDamping, h);
    parallel.For(solver.groups.size(), 16, [&](size_t first, size_t last)
    {
        for (size_t group = first; group < last; ++group)
        {
            WideContact& c = solver.constraints[group];
            c = {};
            const uint32_t begin = solver.groups[group];
            const uint32_t end = group + 1 < solver.groups.size() ? solver.groups[group + 1] : uint32_t(solver.patches.size());
            for (int lane = 0; lane < 4; ++lane)
            {
                c.a[lane] = c.b[lane] = still;
                c.contact[lane] = WideContact::None;
                if (begin + lane >= end) continue;
                const Solver::Patch& source = solver.patches[order[begin + lane]];
                const Contact& contact = m_contacts[source.contact];
                const TouchPatch& patch = contact.patches[source.patch];
                c.a[lane] = source.a;
                c.b[lane] = source.b;
                c.contact[lane] = source.contact;
                c.patch[lane] = source.patch;
                c.count = std::max(c.count, patch.count);
                c.bounces |= contact.restitution > 0.f;
                c.rubs |= contact.friction > 0.f;
                Lane(c.friction, lane) = contact.friction;
                Lane(c.restitution, lane) = contact.restitution;
                const Vec3 normal = patch.normal, tangentA = AnyPerpendicular(normal), tangentB = glm::cross(normal, tangentA);
                c.normal.Set(lane, normal);
                c.tangentA.Set(lane, tangentA);
                c.tangentB.Set(lane, tangentB);
                // Bodies on the ground hold it harder than each other: stacks stay level.
                const Softness& soft = source.a >= dynamicCount || source.b >= dynamicCount ? stillSoft : contactSoft;
                Lane(c.softBias, lane) = soft.bias;
                Lane(c.softMass, lane) = soft.mass;
                Lane(c.softImpulse, lane) = soft.impulse;
                const SolverBody& a = bodies[source.a];
                const SolverBody& b = bodies[source.b];
                const Vec3 inverseMass = a.inverseMass + b.inverseMass;
                const auto effective = [&](const Vec3& u, const Vec3& v, const Vec3& rA, const Vec3& rB)
                {
                    return glm::dot(u * v, inverseMass) +
                        glm::dot(glm::cross(rA, u), a.inverseInertia * glm::cross(rA, v)) +
                        glm::dot(glm::cross(rB, u), b.inverseInertia * glm::cross(rB, v));
                };
                Vec3 middle(0.f);
                for (int p = 0; p < patch.count; ++p) middle += patch.points[p].point - contact.a->m_center;
                middle /= float(patch.count);
                const Vec3 middleB = middle + contact.a->m_center - contact.b->m_center;
                c.middleA.Set(lane, middle);
                c.middleB.Set(lane, middleB);
                for (int p = 0; p < patch.count; ++p)
                {
                    const TouchPoint& from = patch.points[p];
                    WideContact::Point& to = c.points[p];
                    const Vec3 rA = from.point - contact.a->m_center, rB = from.point - contact.b->m_center;
                    to.rA.Set(lane, rA);
                    to.rB.Set(lane, rB);
                    // The movement is measured with both arms turned: take their start out.
                    Lane(to.gap, lane) = from.separation - glm::dot(rB - rA, normal);
                    const float k = effective(normal, normal, rA, rB);
                    Lane(to.mass, lane) = k > 0.f ? 1.f / k : 0.f;
                    Lane(to.impulse, lane) = std::max(from.normalImpulse, 0.f);
                    Lane(to.speed, lane) = glm::dot(b.v + glm::cross(b.w, rB) - a.v - glm::cross(a.w, rA), normal);
                    Lane(c.reach[p], lane) = glm::length(rA - middle);
                }
                const float k00 = effective(tangentA, tangentA, middle, middleB);
                const float k01 = effective(tangentA, tangentB, middle, middleB);
                const float k11 = effective(tangentB, tangentB, middle, middleB);
                const float determinant = k00 * k11 - k01 * k01, scale = determinant > 1e-20f ? 1.f / determinant : 0.f;
                Lane(c.mass00, lane) = k11 * scale;
                Lane(c.mass01, lane) = -k01 * scale;
                Lane(c.mass11, lane) = k00 * scale;
                const float turn = glm::dot(normal, (a.inverseInertia + b.inverseInertia) * normal);
                Lane(c.twistMass, lane) = turn > 0.f ? 1.f / turn : 0.f;
                Lane(c.slideA, lane) = glm::dot(patch.frictionImpulse, tangentA);
                Lane(c.slideB, lane) = glm::dot(patch.frictionImpulse, tangentB);
                Lane(c.twist, lane) = patch.twistImpulse;
            }
        }
    });

    const auto overColors = [&](const std::vector<uint32_t>& starts, uint32_t serial, size_t total, size_t grain, auto&& work)
    {
        for (size_t color = 0; color + 1 < starts.size(); ++color)
        {
            const size_t begin = starts[color];
            solver.crew.For(starts[color + 1] - begin, grain, [&](size_t first, size_t last)
                { for (size_t i = begin + first; i < begin + last; ++i) work(i); });
        }
        for (size_t i = serial; i < total; ++i) work(i);
    };
    const auto overJoints = [&](auto&& work)
    { overColors(solver.jointColors, solver.serialJoints, solver.sortedJoints.size(), 8, [&](size_t i) { work(*solver.sortedJoints[i]); }); };
    const auto overContacts = [&](auto&& work)
    { overColors(solver.contactColors, solver.serialContacts, solver.constraints.size(), 8, [&](size_t i) { work(solver.constraints[i]); }); };

    const Softness jointSoft = MakeSoftness(std::min(settings.jointHertz, .5f * inverseH), settings.jointDamping, h);
    // A thread is worth it from some fifty groups of contacts on.
    const int threads = int(std::max(1u, std::thread::hardware_concurrency() / 2));
    const int helpers = std::min({ int((solver.constraints.size() + solver.sortedJoints.size()) / 48), 7, threads - 1 });
    solver.crew.Run(parallel, helpers, [&]
    {
        for (int substep = 0; substep < substeps; ++substep)
        {
            solver.crew.For(size_t(dynamicCount), 256, [&](size_t first, size_t last)
            {
                for (size_t i = first; i < last; ++i)
                {
                    SolverBody& state = bodies[i];
                    const SolverBodyInput& input = inputs[i];
                    state.v = (state.v + input.acceleration * h) * input.linearKeep;
                    state.w = (state.w + state.inverseInertia * input.torque * h) * input.angularKeep;
                }
            });
            if (!solver.sortedJoints.empty())
                solver.crew.For(solver.sortedJoints.size(), 16, [&](size_t first, size_t last)
                    { for (size_t i = first; i < last; ++i) solver.sortedJoints[i]->Build(bodies, h, jointSoft); });
            overJoints([&](Joint& joint) { joint.WarmStart(bodies, dynamicCount); });
            overContacts([&](WideContact& c) { WarmStart(c, bodies, dynamicCount); });
            overJoints([&](Joint& joint) { joint.Solve(bodies, dynamicCount, true); });
            overContacts([&](WideContact& c)
                { SolveContact(c, bodies, dynamicCount, inverseH, settings.pushSpeed, settings.slop, true); });
            solver.crew.For(size_t(still), 128, [&](size_t first, size_t last)
            {
                for (size_t i = first; i < last; ++i)
                {
                    SolverBody& state = bodies[i];
                    const SolverBodyInput& input = inputs[i];
                    state.dp += state.v * h;
                    if (int(i) >= dynamicCount || input.round) { state.dq = IntegrateRotation(state.dq, state.w * h); continue; }
                    const Body& body = *input.body;
                    if (body.m_anyRotationFrozen)
                    {
                        state.dq = IntegrateRotation(state.dq, state.w * h);
                        state.inverseInertia = WorldInverseInertia(state.dq * input.axes, input.inertia, input.inverseInertia,
                            true, body.m_frozenRotation);
                        continue;
                    }
                    if (LengthSquared(state.w) * h * h < 1e-10f) { state.dq = IntegrateRotation(state.dq, state.w * h); continue; }
                    // A turning body keeps its angular momentum, not its angular
                    // velocity: that is what makes it wobble and tumble rightly.
                    const Quat start = state.dq * input.axes;
                    const Vec3 momentum = Rotate(start, input.inertia * InverseRotate(start, state.w));
                    const Quat half = IntegrateRotation(start, state.w * (.5f * h));
                    const Vec3 between = Rotate(half, input.inverseInertia * InverseRotate(half, momentum));
                    state.dq = IntegrateRotation(state.dq, between * h);
                    const Quat end = state.dq * input.axes;
                    state.w = Rotate(end, input.inverseInertia * InverseRotate(end, momentum));
                    state.inverseInertia = WorldInverseInertia(end, input.inertia, input.inverseInertia, false, {});
                }
            });
            overJoints([&](Joint& joint) { joint.Solve(bodies, dynamicCount, false); });
            overContacts([&](WideContact& c)
                { SolveContact(c, bodies, dynamicCount, inverseH, settings.pushSpeed, settings.slop, false); });
        }
        overContacts([&](WideContact& c) { Bounce(c, bodies, dynamicCount, settings.restitutionSpeed); });
    });

    for (const WideContact& c : solver.constraints)
        for (int lane = 0; lane < 4; ++lane)
        {
            if (c.contact[lane] == WideContact::None) continue;
            Contact& contact = m_contacts[c.contact[lane]];
            TouchPatch& patch = contact.patches[c.patch[lane]];
            patch.frictionImpulse = c.tangentA.Get(lane) * Lane(c.slideA, lane) + c.tangentB.Get(lane) * Lane(c.slideB, lane);
            patch.twistImpulse = Lane(c.twist, lane);
            for (int p = 0; p < patch.count; ++p)
            {
                patch.points[p].normalImpulse = Lane(c.points[p].impulse, lane);
                patch.points[p].stepImpulse = Lane(c.points[p].total, lane);
                contact.touching |= patch.points[p].stepImpulse > 0.f;
            }
        }

    parallel.For(size_t(dynamicCount), 64, [&](size_t first, size_t last)
    {
        for (size_t i = first; i < last; ++i)
        {
            Body& body = *inputs[i].body;
            const SolverBody& state = bodies[i];
            if (!IsFinite(state.v) || !IsFinite(state.w) || !IsFinite(state.dp))
            {
                body.m_velocity = body.m_spin = Vec3(0.f);   // never let one bad body spoil the rest
                continue;
            }
            body.m_velocity = state.v;
            body.m_spin = state.w;
            body.m_center += state.dp;
            body.m_pose.q = glm::normalize(state.dq * body.m_pose.q);
            body.m_pose.p = body.m_center - Rotate(body.m_pose.q, body.m_localCenter);
            const float speed = std::max(glm::length(state.v), glm::length(state.w) * body.m_reach);
            body.m_sleepTime = speed < settings.sleepSpeed ? body.m_sleepTime + seconds : 0.f;
        }
    });
}

// ---------------------------------------------------------------- step

void World::StopAtSurfaces(Body& body, const Vec3& from, float seconds)
{
    const Vec3 delta = body.m_center - from;
    const Pose start { from - Rotate(body.m_pose.q, body.m_localCenter), body.m_pose.q };
    Aabb box = body.m_shape->Bounds(start);
    box.Add(Aabb { box.lo + delta, box.hi + delta });
    float first = 1.f;
    const float allowed = .25f * body.m_thickness;
    static thread_local std::vector<CastHit> hits;
    const auto visit = [&](uint32_t index)
    {
        const Body& other = *m_bodies[index];
        if (other.m_trigger || !MayCollide(body, other)) return;
        if (other.m_motion == Motion::Dynamic && !body.m_continuous) return;
        hits.clear();
        ShapeCast(*body.m_shape, start, delta, *other.m_shape, other.m_pose, hits, 2.f * settings.slop);
        // Only what the contacts of the next step could not undo.
        for (const CastHit& hit : hits)
            if (hit.fraction < first && -glm::dot(delta, hit.normal) * (1.f - hit.fraction) > allowed) first = hit.fraction;
    };
    m_still.Query(box, visit);
    m_moving.Query(box, visit);
    if (first >= 1.f) return;
    body.m_center = from + delta * first;
    body.m_velocity -= body.m_gravity * (seconds * (1.f - first));   // it lost that time: no speed from falling in it
    body.m_pose.p = body.m_center - Rotate(body.m_pose.q, body.m_localCenter);
}

void World::Step(float seconds)
{
    if (!(seconds > 0.f)) return;
    const auto begin = Clock::now();
    // A kinematic body starts where the last step left it and arrives at its
    // new pose with the speed that takes.
    for (Body* body : m_bodies)
    {
        if (!body) continue;
        if (body->m_motion == Motion::Kinematic)
        {
            const Pose target = body->m_pose;
            const Vec3 center = body->m_center, before = Transform(body->m_reached, body->m_localCenter);
            body->m_velocity = (center - before) / seconds;
            body->m_spin = RotationBetween(body->m_reached.q, target.q) / seconds;
            if (LengthSquared(body->m_velocity) > 1e4f) body->m_velocity = body->m_spin = Vec3(0.f);   // put, not moved
            else if (body->m_velocity != Vec3(0.f) || body->m_spin != Vec3(0.f))
            {
                body->m_stepStart = body->m_pose = body->m_reached;
                body->m_center = before;
                body->m_reached = target;
                QueueMoved(*body);
                continue;
            }
            body->m_reached = target;
        }
        body->m_stepStart = body->m_pose;
    }
    FindPairs();
    const auto broad = Clock::now();
    UpdateContacts(seconds);
    const auto narrow = Clock::now();
    UpdateIslands();
    Solve(seconds);
    const auto solved = Clock::now();

    for (int i = 0; i < m_solver->dynamicCount; ++i)
    {
        Body& body = *m_solver->inputs[i].body;
        const Vec3 from = Transform(body.m_stepStart, body.m_localCenter);
        if (const float moved = glm::distance(from, body.m_center); moved > .5f * body.m_thickness && !body.m_trigger)
            StopAtSurfaces(body, from, seconds);
        body.m_force = body.m_torque = Vec3(0.f);
        // Where it can be at the end of the next step must be inside, or a
        // fast body meets what it hits a step late.
        Aabb reach = body.Bounds().Grown(settings.margin);
        const Vec3 ahead = body.m_velocity * seconds;
        reach.lo += glm::min(ahead, Vec3(0.f));
        reach.hi += glm::max(ahead, Vec3(0.f));
        if (!m_moving.Box(body.m_proxy).Contains(reach)) QueueMoved(body);
    }
    for (Body* body : m_bodies)
        if (body && body->m_motion == Motion::Kinematic)
        {
            body->m_pose = body->m_reached;
            body->UpdateCenter();
        }
    const auto finished = Clock::now();
    if (!m_softBodies.empty()) StepSoftBodies(seconds);
    const auto end = Clock::now();

    m_statistics.bodies = int(m_bodies.size() - m_freeBodies.size());
    m_statistics.contacts = int(m_contacts.size() - m_freeContacts.size());
    m_statistics.touchingContacts = 0;
    for (const Contact& contact : m_contacts) m_statistics.touchingContacts += contact.used && contact.touching;
    m_statistics.broadMs = Milliseconds(begin, broad);
    m_statistics.narrowMs = Milliseconds(broad, narrow);
    m_statistics.solveMs = Milliseconds(narrow, solved);
    m_statistics.finishMs = Milliseconds(solved, finished);
    m_statistics.softMs = Milliseconds(finished, end);
}

void World::StepSoftBodies(float seconds)
{
    for (Body* body : m_bodies) if (body) body->m_touchesSoft = false;
    // Each works on its own copy of the bodies it touches; what it did to
    // them is added afterwards, in order.
    parallel.For(m_softBodies.size(), 1, [&](size_t first, size_t last)
        { for (size_t i = first; i < last; ++i) m_softBodies[i]->Step(seconds); });
    for (SoftBody* soft : m_softBodies) soft->PushBodies();
}

// ---------------------------------------------------------------- queries

void World::RayCast(const Vec3& from, const Vec3& delta, uint32_t mask, std::vector<RayHit>& hits) const
{
    std::vector<CastHit> found;
    const auto visit = [&](uint32_t index)
    {
        Body* body = m_bodies[index];
        if (!(body->m_layer & mask) || !(body->m_mask & 1u)) return;
        found.clear();
        // Near the body, so that a long way off costs no digits.
        Dynamics::RayCast(*body->m_shape, { Vec3(0.f), body->m_pose.q }, from - body->m_pose.p, delta, found);
        for (const CastHit& hit : found) hits.push_back({ body, hit.point + body->m_pose.p, hit.normal, hit.fraction });
    };
    m_still.QuerySegment(from, delta, 0.f, visit);
    m_moving.QuerySegment(from, delta, 0.f, visit);
    // Bodies placed since the last step have old or no boxes yet.
    for (const Body* body : m_moved)
    {
        const Vec3 inverse = SafeInverse(delta);
        const Aabb now = body->Bounds().Grown(1e-4f);
        if (!SegmentHitsBox(from, inverse, 1.f, now)) continue;
        if (body->m_proxy != BoundsTree::None &&
            SegmentHitsBox(from, inverse, 1.f, (body->m_motion == Motion::Static ? m_still : m_moving).Box(body->m_proxy)))
            continue;
        visit(body->m_index);
    }
    for (const SoftBody* soft : m_softBodies) soft->RayCast(from, delta, mask, hits);
}
void World::SphereCast(const Vec3& from, const Vec3& delta, float radius, uint32_t mask, std::vector<RayHit>& hits) const
{
    const SphereShape sphere(radius);
    std::vector<CastHit> found;
    const auto visit = [&](uint32_t index)
    {
        Body* body = m_bodies[index];
        if (!(body->m_layer & mask) || !(body->m_mask & 1u)) return;
        found.clear();
        Pose start;
        start.p = from - body->m_pose.p;
        ShapeCast(sphere, start, delta, *body->m_shape, { Vec3(0.f), body->m_pose.q }, found);
        for (const CastHit& hit : found) hits.push_back({ body, hit.point + body->m_pose.p, hit.normal, hit.fraction });
    };
    m_still.QuerySegment(from, delta, radius, visit);
    m_moving.QuerySegment(from, delta, radius, visit);
    for (const Body* body : m_moved)
    {
        const Vec3 inverse = SafeInverse(delta);
        if (!SegmentHitsBox(from, inverse, 1.f, body->Bounds().Grown(radius + 1e-4f))) continue;
        if (body->m_proxy != BoundsTree::None && SegmentHitsBox(from, inverse, 1.f,
                (body->m_motion == Motion::Static ? m_still : m_moving).Box(body->m_proxy).Grown(radius)))
            continue;
        visit(body->m_index);
    }
}
}
