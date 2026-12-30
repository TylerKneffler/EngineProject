#include "Core/Physics/Dynamics/SoftBody.h"

namespace Engine::Dynamics
{
SoftBody::SoftBody(World& world, SoftBodySettings settings) : m_world(world), m_settings(std::move(settings))
{
    auto& s = m_settings;
    const int count = int(s.nodes.size());
    m_nodes.resize(count);
    m_neighbors.resize(count);
    for (int i = 0; i < count; ++i) m_nodes[i].position = m_nodes[i].previous = s.nodes[i];
    const auto valid = [&](int i) { return i >= 0 && i < count; };
    s.faces.erase(std::remove_if(s.faces.begin(), s.faces.end(), [&](const auto& f)
        { return !valid(f[0]) || !valid(f[1]) || !valid(f[2]) || f[0] == f[1] || f[1] == f[2] || f[2] == f[0]; }), s.faces.end());

    float total = 0.f;
    int edges = 0;
    const auto link = [&](int a, int b)
    {
        if (!valid(a) || !valid(b) || a == b || std::find(m_neighbors[a].begin(), m_neighbors[a].end(), b) != m_neighbors[a].end())
            return;
        m_neighbors[a].push_back(b);
        m_neighbors[b].push_back(a);
        const float rest = glm::distance(s.nodes[a], s.nodes[b]);
        m_links.push_back({ a, b, rest, std::clamp(s.stretchStiffness, 0.f, 1.f) });
        total += rest;
        ++edges;
    };
    for (const auto& edge : s.links) link(edge[0], edge[1]);
    for (const auto& face : s.faces) for (int i = 0; i < 3; ++i) link(face[i], face[(i + 1) % 3]);
    m_edge = edges ? total / float(edges) : 0.f;
    if (s.bendStiffness > 0.f)
        for (int a = 0; a < count; ++a)
        {
            std::vector<int> second;
            for (int middle : m_neighbors[a])
                for (int b : m_neighbors[middle])
                    if (b > a && std::find(m_neighbors[a].begin(), m_neighbors[a].end(), b) == m_neighbors[a].end())
                        second.push_back(b);
            std::sort(second.begin(), second.end());
            second.erase(std::unique(second.begin(), second.end()), second.end());
            for (int b : second)
                m_links.push_back({ a, b, glm::distance(s.nodes[a], s.nodes[b]), std::clamp(s.bendStiffness, 0.f, 1.f) });
        }

    GroupLinks();

    std::vector<float> share(count, 0.f);
    float sum = 0.f;
    for (const auto& face : s.faces)
    {
        const float area = .5f * glm::length(glm::cross(s.nodes[face[1]] - s.nodes[face[0]], s.nodes[face[2]] - s.nodes[face[0]]));
        for (int node : face) share[node] += area / 3.f;
        sum += area;
    }
    if (!(sum > 0.f)) { std::fill(share.begin(), share.end(), 1.f); sum = float(count); }
    const float least = 1e-3f * sum / float(std::max(count, 1));   // nodes of no face still weigh something
    for (int i = 0; i < count; ++i) m_nodes[i].inverseMass = sum / (s.mass * std::max(share[i], least));
    s.nodes.clear();
}

void SoftBody::GroupLinks()
{
    // Each link goes into the first of the last few groups that has room and
    // none of its nodes, so the order stays close to the one they came in.
    constexpr size_t Open = 12;
    std::vector<size_t> open;
    for (const Link& link : m_links)
    {
        LinkGroup* place = nullptr;
        for (size_t i = 0; i < open.size() && !place; ++i)
        {
            LinkGroup& group = m_groups[open[i]];
            bool free = true;
            for (int lane = 0; lane < group.count; ++lane)
                free &= group.a[lane] != link.a && group.a[lane] != link.b && group.b[lane] != link.a && group.b[lane] != link.b;
            if (!free) continue;
            place = &group;
            if (group.count == 3) open.erase(open.begin() + i);
        }
        if (!place)
        {
            if (open.size() == Open) open.erase(open.begin());
            open.push_back(m_groups.size());
            m_groups.emplace_back();
            place = &m_groups.back();
        }
        const int lane = place->count++;
        place->a[lane] = link.a;
        place->b[lane] = link.b;
        Lane(place->rest, lane) = link.rest;
        Lane(place->stiffness, lane) = link.stiffness;
    }
}
void SoftBody::SolveLinks()
{
    static_assert(offsetof(Node, inverseMass) == 3 * sizeof(float));
    alignas(16) float nothing[4] {};
    for (const LinkGroup& group : m_groups)
    {
        float* a[4];
        float* b[4];
        for (int i = 0; i < 4; ++i)
        {
            a[i] = i < group.count ? &m_nodes[group.a[i]].position.x : nothing;
            b[i] = i < group.count ? &m_nodes[group.b[i]].position.x : nothing;
        }
        __m128 ax = _mm_loadu_ps(a[0]), ay = _mm_loadu_ps(a[1]), az = _mm_loadu_ps(a[2]), aw = _mm_loadu_ps(a[3]);
        __m128 bx = _mm_loadu_ps(b[0]), by = _mm_loadu_ps(b[1]), bz = _mm_loadu_ps(b[2]), bw = _mm_loadu_ps(b[3]);
        _MM_TRANSPOSE4_PS(ax, ay, az, aw);
        _MM_TRANSPOSE4_PS(bx, by, bz, bw);
        const Wide3 pa { ax, ay, az }, pb { bx, by, bz }, d = pb - pa;
        const F4 weight = F4(aw) + F4(bw), length = Sqrt(Dot(d, d)), works = (weight > F4()) & (length > 1e-9f);
        const F4 share = works & ((length - group.rest) * group.stiffness / Max(length * weight, 1e-30f));
        const Wide3 push = d * share, na = pa + push * F4(aw), nb = pb - push * F4(bw);
        ax = na.x.v; ay = na.y.v; az = na.z.v;
        bx = nb.x.v; by = nb.y.v; bz = nb.z.v;
        _MM_TRANSPOSE4_PS(ax, ay, az, aw);
        _MM_TRANSPOSE4_PS(bx, by, bz, bw);
        const __m128 newA[4] = { ax, ay, az, aw }, newB[4] = { bx, by, bz, bw };
        for (int i = 0; i < group.count; ++i) { _mm_storeu_ps(a[i], newA[i]); _mm_storeu_ps(b[i], newB[i]); }
    }
}

void SoftBody::Place(int node, const Vec3& position)
{
    m_nodes[node].position = position;
    m_nodes[node].velocity = Vec3(0.f);
}
void SoftBody::Attach(int node, Body* body, bool ignoreBody)
{
    m_anchors.push_back({ node, body, InverseRotate(body->m_pose.q, m_nodes[node].position - body->m_center), ignoreBody });
    body->Wake();
}
void SoftBody::Forget(const Body* body)
{
    m_anchors.erase(std::remove_if(m_anchors.begin(), m_anchors.end(), [&](const Anchor& a) { return a.body == body; }), m_anchors.end());
}

void SoftBody::FindPartners(float seconds)
{
    m_partners.clear();
    const auto add = [&](Body* body)
    {
        for (size_t i = 0; i < m_partners.size(); ++i) if (m_partners[i].body == body) return;
        Partner partner {};
        partner.body = body;
        partner.center0 = Transform(body->m_stepStart, body->m_localCenter);
        partner.center1 = body->m_center;
        partner.turn0 = body->m_stepStart.q;
        partner.turn1 = body->m_pose.q;
        if (body->m_motion == Motion::Dynamic)
        {
            partner.inverseMass = Vec3(!body->m_frozenPosition.x, !body->m_frozenPosition.y, !body->m_frozenPosition.z) * body->m_inverseMass;
            partner.inverseInertia = body->InverseInertia();
        }
        else { partner.inverseMass = Vec3(0.f); partner.inverseInertia = Mat3(0.f); }
        partner.turn = { 1.f, 0.f, 0.f, 0.f };
        m_partners.push_back(partner);
    };
    for (const Anchor& anchor : m_anchors) add(anchor.body);
    Aabb box;
    float fastest = 0.f;
    for (const Node& node : m_nodes) { box.Add(node.position); fastest = std::max(fastest, LengthSquared(node.velocity)); }
    box = box.Grown(m_settings.margin + std::sqrt(fastest) * seconds + .05f);
    const auto visit = [&](uint32_t index)
    {
        Body* body = m_world.m_bodies[index];
        if (body->m_trigger || !(body->m_layer & m_settings.mask) || !(m_settings.layer & body->m_mask)) return;
        add(body);
    };
    m_world.m_still.Query(box, visit);
    m_world.m_moving.Query(box, visit);
}

namespace
{
// The convex parts of a shape near a box; surfaces only matter to the nodes.
template <class F> void ForEachConvex(const Shape& shape, const Pose& pose, const Aabb& box, F&& visit)
{
    if (shape.IsConvex()) { if (shape.Bounds(pose).Overlaps(box)) visit(shape, pose); return; }
    if (shape.Type() != ShapeType::Compound) return;
    const auto& compound = static_cast<const CompoundShape&>(shape);
    compound.Query(TransformBounds(Inverse(pose), box), [&](uint32_t child)
        { ForEachConvex(*compound.Children()[child].shape, Multiply(pose, compound.Children()[child].pose), box, visit); });
}
}

void SoftBody::FindTouches(float remaining)
{
    m_touches.clear();
    m_nodeTouches.assign(m_nodes.size(), -1);
    for (int index = 0; index < int(m_partners.size()); ++index)
    {
        const Partner& partner = m_partners[index];
        bool ignored = false;
        for (const Anchor& anchor : m_anchors) ignored |= anchor.ignoreBody && anchor.body == partner.body;
        const Body& body = *partner.body;
        if (ignored || body.m_trigger || !(body.m_layer & m_settings.mask) || !(m_settings.layer & body.m_mask)) continue;
        // The body where it is now, and how far it still goes.
        const Vec3 center = partner.center;
        const Pose pose { center - Rotate(partner.turn, body.m_localCenter), partner.turn };
        const Vec3 ahead = partner.center1 + partner.shift - center;
        const Aabb bounds = body.m_shape->Bounds(pose);
        const auto toLocal = [&](const Vec3& p) { return InverseRotate(partner.turn, p - center); };
        for (int i = 0; i < int(m_nodes.size()); ++i)
        {
            const Node& node = m_nodes[i];
            if (node.inverseMass == 0.f) continue;
            const Vec3 path = node.velocity * remaining - ahead;   // seen from the body
            const float moved = glm::length(path), within = m_settings.margin + moved + .25f * m_settings.margin;
            if (!bounds.Overlaps(Aabb { node.position, node.position }.Grown(within))) continue;
            SurfacePoint surface;
            if (moved > m_settings.margin)
            {
                // Fast: the surface it is going to meet, not the closest one.
                static thread_local std::vector<CastHit> hits;
                hits.clear();
                Dynamics::RayCast(*body.m_shape, pose, node.position, path, hits);
                const CastHit* first = nullptr;
                for (const CastHit& hit : hits) if (!first || hit.fraction < first->fraction) first = &hit;
                if (first)
                {
                    m_touches.push_back({ index, { i, 0, 0 }, 1, { 1, 0, 0 }, toLocal(first->point), InverseRotate(partner.turn, first->normal) });
                    m_nodeTouches[i] = index;
                    continue;
                }
            }
            if (!ClosestSurface(*body.m_shape, pose, node.position, within, surface)) continue;
            m_touches.push_back({ index, { i, 0, 0 }, 1, { 1, 0, 0 }, toLocal(surface.point), InverseRotate(partner.turn, surface.normal) });
            if (surface.distance < 1.5f * m_settings.margin) m_nodeTouches[i] = index;
        }
        // Corners and small bodies between the nodes.
        for (const auto& face : m_settings.faces)
        {
            if (m_nodeTouches[face[0]] == index && m_nodeTouches[face[1]] == index && m_nodeTouches[face[2]] == index) continue;
            const Vec3 corner[3] = { m_nodes[face[0]].position, m_nodes[face[1]].position, m_nodes[face[2]].position };
            Aabb box;
            for (const Vec3& p : corner) box.Add(p);
            const Vec3 speed = (m_nodes[face[0]].velocity + m_nodes[face[1]].velocity + m_nodes[face[2]].velocity) / 3.f;
            const float within = 1.25f * m_settings.margin + glm::length(speed * remaining - ahead);
            box = box.Grown(within);
            if (!bounds.Overlaps(box)) continue;
            ForEachConvex(*body.m_shape, pose, box, [&](const Shape& part, const Pose& place)
            {
                TriangleTouch touch;
                if (!TouchTriangle(part, place, corner, within, touch)) return;
                for (int i = 0; i < 3; ++i) if (touch.weights[i] > .999f && m_nodeTouches[face[i]] == index) return;
                m_touches.push_back({ index, { face[0], face[1], face[2] }, 3, touch.weights, toLocal(touch.point),
                    InverseRotate(partner.turn, touch.normal) });
            });
        }
    }
}

void SoftBody::MovePartner(Partner& partner, const Vec3& arm, const Vec3& push, float h)
{
    // push: mass times distance.
    const Vec3 shift = partner.inverseMass * push, twist = partner.inverseInertia * glm::cross(arm, push);
    partner.shift += shift;
    partner.twist += twist;
    partner.center += shift;
    partner.turn = IntegrateRotation(partner.turn, twist);
    partner.speed += shift / h;
    partner.spin += twist / h;
    partner.touched = true;
}

void SoftBody::SolveTouch(const Touch& touch, float h)
{
    Partner& partner = m_partners[touch.partner];
    const Vec3 normal = Rotate(partner.turn, touch.normal), arm = Rotate(partner.turn, touch.point);
    Vec3 at(0.f), before(0.f);
    float weight = 0.f;
    for (int i = 0; i < touch.count; ++i)
    {
        const Node& node = m_nodes[touch.nodes[i]];
        at += node.position * touch.weights[i];
        before += node.previous * touch.weights[i];
        weight += node.inverseMass * touch.weights[i] * touch.weights[i];
    }
    const float depth = m_settings.margin - glm::dot(at - partner.center - arm, normal);
    if (depth <= 0.f) return;
    const auto reach = [&](const Vec3& u)
    {
        const Vec3 turn = glm::cross(arm, u);
        return weight + glm::dot(u * u, partner.inverseMass) + glm::dot(turn, partner.inverseInertia * turn);
    };
    const float k = reach(normal);
    if (k <= 0.f) return;
    const auto apply = [&](const Vec3& push)
    {
        for (int i = 0; i < touch.count; ++i)
        {
            Node& node = m_nodes[touch.nodes[i]];
            node.position += push * (node.inverseMass * touch.weights[i]);
        }
        if (partner.inverseMass != Vec3(0.f)) MovePartner(partner, arm, -push, h);
        else partner.touched = true;
    };
    const float normalPush = depth / k;
    apply(normal * normalPush);
    // Friction takes back the slide of this substep, as far as the push allows.
    const float friction = m_settings.friction * partner.body->m_friction;
    if (friction <= 0.f) return;
    const float share = h / m_stepSeconds;
    const Vec3 surface = (partner.center1 - partner.center0) * share + partner.speed * h +
        glm::cross(RotationBetween(partner.turn0, partner.turn1) * share + partner.spin * h, arm);
    Vec3 slide = at + normal * (normalPush * weight) - before - surface;
    slide -= normal * glm::dot(slide, normal);
    const float length = glm::length(slide);
    if (length < 1e-9f) return;
    const Vec3 along = slide / length;
    apply(along * -std::min(length / reach(along), friction * normalPush));
}

void SoftBody::SolveAnchor(const Anchor& anchor, float h)
{
    for (Partner& partner : m_partners)
    {
        if (partner.body != anchor.body) continue;
        Node& node = m_nodes[anchor.node];
        const Vec3 arm = Rotate(partner.turn, anchor.local), error = partner.center + arm - node.position;
        const Mat3 s = Skew(arm);
        Mat3 k = Mat3(node.inverseMass + partner.inverseMass.x, 0, 0, 0, node.inverseMass + partner.inverseMass.y, 0, 0, 0,
            node.inverseMass + partner.inverseMass.z);
        k -= s * partner.inverseInertia * s;
        if (!(glm::determinant(k) > 0.f)) return;
        const Vec3 push = glm::inverse(k) * error;
        node.position += push * node.inverseMass;
        if (partner.inverseMass != Vec3(0.f)) MovePartner(partner, arm, -push, h);
        else partner.touched = true;
        return;
    }
}

void SoftBody::FindSelfTouches()
{
    m_selfTouches.clear();
    const float cell = std::max(m_edge, 4.f * m_settings.margin);
    if (!(cell > 0.f)) return;
    // Nodes in a hashed grid, then the cells each face covers.
    const size_t count = m_nodes.size();
    size_t size = 16;
    while (size < count * 2) size *= 2;
    static thread_local std::vector<int> heads, next;
    heads.assign(size, -1);
    next.assign(count, -1);
    const auto slot = [&](const glm::ivec3& c)
    { return size_t(uint32_t(c.x) * 73856093u ^ uint32_t(c.y) * 19349663u ^ uint32_t(c.z) * 83492791u) & (size - 1); };
    const auto cellOf = [&](const Vec3& p) { return glm::ivec3(glm::floor(p / cell)); };
    for (int i = 0; i < int(count); ++i)
    {
        const size_t at = slot(cellOf(m_nodes[i].position));
        next[i] = heads[at];
        heads[at] = i;
    }
    const float within = 2.f * m_settings.margin;
    for (int f = 0; f < int(m_settings.faces.size()); ++f)
    {
        const auto& face = m_settings.faces[f];
        const Vec3 a = m_nodes[face[0]].position, b = m_nodes[face[1]].position, c = m_nodes[face[2]].position;
        Aabb box;
        box.Add(a); box.Add(b); box.Add(c);
        box = box.Grown(within);
        const glm::ivec3 lo = cellOf(box.lo), hi = cellOf(box.hi);
        for (int z = lo.z; z <= hi.z; ++z) for (int y = lo.y; y <= hi.y; ++y) for (int x = lo.x; x <= hi.x; ++x)
            for (int i = heads[slot({ x, y, z })]; i >= 0; i = next[i])
            {
                const Vec3& p = m_nodes[i].position;
                if (cellOf(p) != glm::ivec3(x, y, z) || !box.Overlaps({ p, p })) continue;
                if (i == face[0] || i == face[1] || i == face[2]) continue;
                // Close by in the cloth itself: held apart by the links.
                bool attached = false;
                for (int neighbor : m_neighbors[i]) attached |= neighbor == face[0] || neighbor == face[1] || neighbor == face[2];
                if (attached) continue;
                Vec3 weights;
                const Vec3 on = ClosestOnTriangle(p, a, b, c, weights);
                if (LengthSquared(p - on) > within * within) continue;
                const Vec3 normal = glm::cross(b - a, c - a);
                m_selfTouches.push_back({ i, f, glm::dot(p - a, normal) < 0.f ? -1.f : 1.f });
            }
    }
}
void SoftBody::SolveSelfTouch(const SelfTouch& touch)
{
    const auto& face = m_settings.faces[touch.face];
    Node& node = m_nodes[touch.node];
    Node* corner[3] = { &m_nodes[face[0]], &m_nodes[face[1]], &m_nodes[face[2]] };
    Vec3 normal = glm::cross(corner[1]->position - corner[0]->position, corner[2]->position - corner[0]->position);
    const float length = glm::length(normal);
    if (length < 1e-12f) return;
    normal *= touch.side / length;
    Vec3 weights;
    ClosestOnTriangle(node.position, corner[0]->position, corner[1]->position, corner[2]->position, weights);
    if (std::min({ weights.x, weights.y, weights.z }) <= 0.f) return;   // beside the face
    const float thickness = std::min(m_settings.margin, .5f * m_edge);
    const float depth = thickness - glm::dot(node.position - corner[0]->position, normal);
    if (depth <= 0.f) return;
    float k = node.inverseMass;
    for (int i = 0; i < 3; ++i) k += corner[i]->inverseMass * weights[i] * weights[i];
    if (k <= 0.f) return;
    const Vec3 push = normal * (depth / k);
    node.position += push * node.inverseMass;
    for (int i = 0; i < 3; ++i) corner[i]->position -= push * (corner[i]->inverseMass * weights[i]);
}

void SoftBody::Step(float seconds)
{
    const int substeps = std::clamp(m_settings.iterations, 4, 64);
    const float h = seconds / float(substeps);
    m_stepSeconds = seconds;
    FindPartners(seconds);
    for (Partner& partner : m_partners) { partner.center = partner.center0; partner.turn = partner.turn0; }
    const float keep = std::pow(1.f - std::clamp(m_settings.damping, 0.f, 1.f), h * 60.f);
    if (m_settings.selfCollision) FindSelfTouches(); else m_selfTouches.clear();
    const Vec3 gravity = m_world.softGravity;
    for (int substep = 0; substep < substeps; ++substep)
    {
        if (substep == 0 || (substeps >= 4 && substep == substeps / 2)) FindTouches(h * float(substeps - substep));
        if (m_settings.drag > 0.f)
            for (const auto& face : m_settings.faces)
            {
                Node* n[3] = { &m_nodes[face[0]], &m_nodes[face[1]], &m_nodes[face[2]] };
                const Vec3 area = .5f * glm::cross(n[1]->position - n[0]->position, n[2]->position - n[0]->position);
                const float size = glm::length(area);
                if (size < 1e-12f) continue;
                const Vec3 normal = area / size, speed = (n[0]->velocity + n[1]->velocity + n[2]->velocity) / 3.f;
                const float across = glm::dot(speed, normal);
                // Half the density of air; never more than would stop the face.
                const float push = .6f * m_settings.drag * size * std::abs(across) * h / 3.f;
                for (Node* node : n) node->velocity -= normal * (across * std::min(push * node->inverseMass, .5f));
            }
        for (Node& node : m_nodes)
        {
            node.previous = node.position;
            if (node.inverseMass == 0.f) continue;
            node.velocity = (node.velocity + (gravity + node.force * node.inverseMass) * h) * keep;
            node.position += node.velocity * h;
        }
        const float t = float(substep + 1) / float(substeps);
        for (Partner& partner : m_partners)
        {
            // Its own way through the step, plus what the cloth gave it.
            partner.shift += partner.speed * h;
            partner.twist += partner.spin * h;
            partner.center = glm::mix(partner.center0, partner.center1, t) + partner.shift;
            partner.turn = IntegrateRotation(IntegrateRotation(partner.turn0, RotationBetween(partner.turn0, partner.turn1) * t), partner.twist);
        }
        // Always in the same order: a changing one adds energy.
        SolveLinks();
        for (const Anchor& anchor : m_anchors) SolveAnchor(anchor, h);
        for (const SelfTouch& touch : m_selfTouches) SolveSelfTouch(touch);
        for (const Touch& touch : m_touches) SolveTouch(touch, h);
        for (Node& node : m_nodes)
        {
            if (node.inverseMass == 0.f) continue;
            node.velocity = (node.position - node.previous) / h;
            if (!IsFinite(node.position)) { node.position = node.previous; node.velocity = Vec3(0.f); }
        }
    }
    for (Node& node : m_nodes) node.force = Vec3(0.f);
}

void SoftBody::PushBodies()
{
    for (const Partner& partner : m_partners)
    {
        if (!partner.touched) continue;
        Body& body = *partner.body;
        if (body.m_motion != Motion::Dynamic) continue;
        // A body at rest on cloth must notice when the cloth moves away.
        body.Wake();
        body.m_touchesSoft = true;
        body.m_velocity += partner.speed;
        body.m_spin += partner.spin;
        body.m_center += partner.shift;
        body.m_pose.q = IntegrateRotation(body.m_pose.q, partner.twist);
        body.m_pose.p = body.m_center - Rotate(body.m_pose.q, body.m_localCenter);
        m_world.QueueMoved(body);
    }
}

void SoftBody::RayCast(const Vec3& from, const Vec3& delta, uint32_t mask, std::vector<RayHit>& hits) const
{
    if (!(m_settings.layer & mask) || !(m_settings.mask & 1u)) return;
    Aabb box;
    for (const Node& node : m_nodes) box.Add(node.position);
    if (!SegmentHitsBox(from, SafeInverse(delta), 1.f, box.Grown(1e-3f))) return;
    const RayHit* nearest = nullptr;
    RayHit best;
    for (const auto& face : m_settings.faces)
    {
        const Vec3 a = m_nodes[face[0]].position, b = m_nodes[face[1]].position, c = m_nodes[face[2]].position;
        const Vec3 n = glm::cross(b - a, c - a);
        const float speed = glm::dot(n, delta);
        if (speed == 0.f) continue;
        const float t = glm::dot(n, a - from) / speed;
        if (!(t >= 0.f && t <= 1.f) || (nearest && t >= best.fraction)) continue;
        const Vec3 at = from + delta * t;
        if (glm::dot(glm::cross(b - a, at - a), n) < 0.f || glm::dot(glm::cross(c - b, at - b), n) < 0.f ||
            glm::dot(glm::cross(a - c, at - c), n) < 0.f)
            continue;
        best = { nullptr, at, glm::normalize(speed < 0.f ? n : -n), t };
        nearest = &best;
    }
    if (nearest) hits.push_back(best);
}
}
