#include "Core/Physics/Dynamics/Shape.h"

#include <array>
#include <cstring>
#include <numeric>

namespace Engine::Dynamics
{
namespace
{
using Node = TriangleMeshShape::Node;

// Binned surface area heuristic; nodes in depth first order. Reorders items.
struct TreeBuilder
{
    const std::vector<Aabb>& bounds;
    std::vector<uint32_t>& items;
    std::vector<Node>& nodes;
    uint32_t leafSize;

    void Build(uint32_t first, uint32_t count, int depth)
    {
        const uint32_t index = uint32_t(nodes.size());
        nodes.emplace_back();
        Aabb box, centers;
        for (uint32_t i = first; i < first + count; ++i)
        {
            box.Add(bounds[items[i]]);
            centers.Add(bounds[items[i]].Center());
        }
        nodes[index].lo = box.lo;
        nodes[index].hi = box.hi;
        if (count <= leafSize)
        {
            nodes[index].firstOrRight = first;
            nodes[index].count = count;
            return;
        }
        const uint32_t middle = depth < 28 ? Split(first, count, centers) : Halve(first, count, centers);
        nodes[index].count = 0;
        Build(first, middle - first, depth + 1);
        nodes[index].firstOrRight = uint32_t(nodes.size());
        Build(middle, first + count - middle, depth + 1);
    }

    uint32_t Halve(uint32_t first, uint32_t count, const Aabb& centers)
    {
        const Vec3 size = centers.hi - centers.lo;
        const int axis = size.x >= size.y && size.x >= size.z ? 0 : size.y >= size.z ? 1 : 2;
        const uint32_t middle = first + count / 2;
        std::nth_element(items.begin() + first, items.begin() + middle, items.begin() + first + count,
            [&](uint32_t a, uint32_t b)
            {
                const float ca = bounds[a].lo[axis] + bounds[a].hi[axis], cb = bounds[b].lo[axis] + bounds[b].hi[axis];
                return ca != cb ? ca < cb : a < b;
            });
        return middle;
    }

    uint32_t Split(uint32_t first, uint32_t count, const Aabb& centers)
    {
        constexpr int BinCount = 12;
        const Vec3 size = centers.hi - centers.lo;
        const int axis = size.x >= size.y && size.x >= size.z ? 0 : size.y >= size.z ? 1 : 2;
        if (!(size[axis] > 1e-12f)) return first + count / 2;
        const float scale = BinCount * .9999f / size[axis];
        const auto binOf = [&](uint32_t item)
        { return std::clamp(int((bounds[item].Center()[axis] - centers.lo[axis]) * scale), 0, BinCount - 1); };
        std::array<Aabb, BinCount> bins;
        std::array<uint32_t, BinCount> counts {};
        for (uint32_t i = first; i < first + count; ++i)
        {
            const int bin = binOf(items[i]);
            bins[bin].Add(bounds[items[i]]);
            ++counts[bin];
        }
        std::array<float, BinCount> rightCost {};
        Aabb box;
        uint32_t total = 0;
        for (int i = BinCount - 1; i > 0; --i)
        {
            if (counts[i]) box.Add(bins[i]);
            total += counts[i];
            rightCost[i] = total ? box.Area() * float(total) : 0.f;
        }
        box = {};
        total = 0;
        float best = FLT_MAX;
        int split = 0;
        for (int i = 0; i + 1 < BinCount; ++i)
        {
            if (counts[i]) box.Add(bins[i]);
            total += counts[i];
            if (total == 0 || total == count) continue;
            const float cost = box.Area() * float(total) + rightCost[i + 1];
            if (cost < best) { best = cost; split = i; }
        }
        if (best == FLT_MAX) return Halve(first, count, centers);
        const auto middle = std::partition(items.begin() + first, items.begin() + first + count,
            [&](uint32_t item) { return binOf(item) <= split; });
        const uint32_t result = uint32_t(middle - items.begin());
        // Very uneven splits make deep trees; the traversal stacks are bounded.
        if (std::min(result - first, first + count - result) * 32 < count) return Halve(first, count, centers);
        return result;
    }
};

MassProperties BoxMass(const Vec3& half, const Vec3& center)
{
    MassProperties mass;
    mass.volume = 8.f * half.x * half.y * half.z;
    mass.center = center;
    const Vec3 s = half * half * (mass.volume / 3.f);
    mass.inertia = Mat3(s.y + s.z, 0, 0, 0, s.x + s.z, 0, 0, 0, s.x + s.y);
    return mass;
}
MassProperties BoundsMass(const Aabb& bounds)
{
    const float least = std::max(1e-4f, .01f * glm::length(bounds.Half()));
    return BoxMass(glm::max(bounds.Half(), Vec3(least)), bounds.Center());
}

// Faces, loops and edges of a flat polygon, corners counterclockwise seen from the normal.
void FlatPolygon(HullData& out, const Vec3& normal)
{
    const int count = int(out.vertices.size());
    const float offset = glm::dot(normal, out.vertices[0]);
    out.faces = { { normal, offset, 0, uint16_t(count) }, { -normal, -offset, uint16_t(count), uint16_t(count) } };
    out.loops.clear();
    for (int i = 0; i < count; ++i) out.loops.push_back(uint16_t(i));
    for (int i = count; i-- > 0;) out.loops.push_back(uint16_t(i));
    out.edges.clear();
    Vec3 center(0.f);
    for (int i = 0; i < count; ++i)
    {
        const int next = (i + 1) % count;
        const Vec3 side = glm::normalize(glm::cross(out.vertices[next] - out.vertices[i], normal));
        out.edges.push_back({ uint16_t(i), uint16_t(next), normal, side });
        out.edges.push_back({ uint16_t(i), uint16_t(next), side, -normal });
        center += out.vertices[i];
    }
    out.center = center / float(count);
    out.flat = true;
}

struct QuickHull
{
    using DVec = glm::dvec3;
    struct Face
    {
        int v[3];
        int next[3];             // the face across the edge v[i], v[i + 1]
        DVec normal;
        double offset;
        std::vector<int> outside;
        double farthest = 0.0;
        int farthestPoint = -1;
        bool alive = true;
        int mark = 0;
    };
    std::vector<DVec> points;
    std::vector<Face> faces;
    double tolerance = 0.0;

    int AddFace(int a, int b, int c)
    {
        Face face;
        face.v[0] = a; face.v[1] = b; face.v[2] = c;
        face.next[0] = face.next[1] = face.next[2] = -1;
        const DVec n = glm::cross(points[b] - points[a], points[c] - points[a]);
        const double length = glm::length(n);
        face.normal = length > 0.0 ? n / length : DVec(0.0);
        face.offset = glm::dot(face.normal, (points[a] + points[b] + points[c]) / 3.0);
        faces.push_back(std::move(face));
        return int(faces.size()) - 1;
    }
    void Assign(int point, const std::vector<int>& candidates)
    {
        double best = tolerance;
        int face = -1;
        for (int candidate : candidates)
        {
            const double d = glm::dot(faces[candidate].normal, points[point]) - faces[candidate].offset;
            if (d > best) { best = d; face = candidate; }
        }
        if (face < 0) return;
        faces[face].outside.push_back(point);
        if (best > faces[face].farthest) { faces[face].farthest = best; faces[face].farthestPoint = point; }
    }
    void Link(int face, int a, int b, int other)
    {
        for (int i = 0; i < 3; ++i)
            if (faces[face].v[i] == a && faces[face].v[(i + 1) % 3] == b) { faces[face].next[i] = other; return; }
    }
    bool Grow(int maximumVertices)
    {
        int vertexCount = 4, stamp = 0;
        std::vector<int> stack, visible, created;
        struct Rim { int a, b, face; };
        std::vector<Rim> rim, ordered;
        while (vertexCount < maximumVertices)
        {
            int start = -1;
            double farthest = 0.0;
            for (int i = 0; i < int(faces.size()); ++i)
                if (faces[i].alive && faces[i].farthest > farthest) { farthest = faces[i].farthest; start = i; }
            if (start < 0) break;
            const int apex = faces[start].farthestPoint;
            ++stamp;
            stack.assign(1, start);
            visible.clear();
            rim.clear();
            faces[start].mark = stamp;
            while (!stack.empty())
            {
                const int current = stack.back();
                stack.pop_back();
                visible.push_back(current);
                for (int i = 0; i < 3; ++i)
                {
                    const int other = faces[current].next[i];
                    if (other < 0) return false;
                    if (faces[other].mark == stamp) continue;
                    if (glm::dot(faces[other].normal, points[apex]) - faces[other].offset > tolerance * .1)
                    {
                        faces[other].mark = stamp;
                        stack.push_back(other);
                    }
                    else rim.push_back({ faces[current].v[i], faces[current].v[(i + 1) % 3], other });
                }
            }
            // The rim as one closed loop.
            ordered.clear();
            if (rim.size() < 3) return false;
            ordered.push_back(rim[0]);
            while (ordered.size() < rim.size())
            {
                bool found = false;
                for (const Rim& edge : rim)
                    if (edge.a == ordered.back().b) { ordered.push_back(edge); found = true; break; }
                if (!found || ordered.back().b == ordered.front().a) break;
            }
            if (ordered.size() != rim.size() || ordered.back().b != ordered.front().a) return false;
            created.clear();
            for (const Rim& edge : ordered)
            {
                const int face = AddFace(edge.a, edge.b, apex);
                faces[face].next[0] = edge.face;
                Link(edge.face, edge.b, edge.a, face);
                created.push_back(face);
            }
            for (size_t i = 0; i < created.size(); ++i)
            {
                faces[created[i]].next[1] = created[(i + 1) % created.size()];
                faces[created[i]].next[2] = created[(i + created.size() - 1) % created.size()];
            }
            for (int face : visible)
            {
                faces[face].alive = false;
                const std::vector<int> orphans = std::move(faces[face].outside);
                faces[face].outside.clear();
                for (int point : orphans)
                    if (point != apex) Assign(point, created);
            }
            ++vertexCount;
        }
        return true;
    }
};
}

bool BuildHull(const std::vector<Vec3>& input, HullData& out, int maximumVertices)
{
    out = {};
    Aabb bounds;
    std::vector<Vec3> source;
    source.reserve(input.size());
    for (const Vec3& p : input)
        if (IsFinite(p)) { source.push_back(p); bounds.Add(p); }
    if (source.size() < 3) return false;
    const float extent = glm::length(bounds.hi - bounds.lo);
    if (!(extent > 1e-9f)) return false;
    const Vec3 origin = bounds.Center();

    // Points on a fine grid once: triangle streams repeat every corner.
    QuickHull hull;
    {
        const double cell = 1e5 / extent;
        size_t capacity = 16;
        while (capacity < source.size() * 2) capacity *= 2;
        std::vector<int> table(capacity, -1);
        std::vector<glm::i64vec3> keys;
        for (const Vec3& p : source)
        {
            const glm::dvec3 local(glm::dvec3(p) - glm::dvec3(origin));
            const glm::i64vec3 key(std::llround(local.x * cell), std::llround(local.y * cell), std::llround(local.z * cell));
            uint64_t hash = uint64_t(key.x) * 73856093ull ^ uint64_t(key.y) * 19349663ull ^ uint64_t(key.z) * 83492791ull;
            hash ^= hash >> 29;
            size_t slot = size_t(hash) & (capacity - 1);
            while (table[slot] >= 0 && keys[table[slot]] != key) slot = (slot + 1) & (capacity - 1);
            if (table[slot] >= 0) continue;
            table[slot] = int(keys.size());
            keys.push_back(key);
            hull.points.push_back(local);
        }
    }
    const auto& points = hull.points;
    const int count = int(points.size());
    if (count < 3) return false;
    hull.tolerance = 2e-5 * extent;

    // The first line, triangle and tetrahedron from the farthest points.
    int extreme[6] = { 0, 0, 0, 0, 0, 0 };
    for (int i = 1; i < count; ++i)
        for (int axis = 0; axis < 3; ++axis)
        {
            if (points[i][axis] < points[extreme[axis * 2]][axis]) extreme[axis * 2] = i;
            if (points[i][axis] > points[extreme[axis * 2 + 1]][axis]) extreme[axis * 2 + 1] = i;
        }
    int a = 0, b = 0, c = -1, d = -1;
    double best = 0.0;
    for (int i : extreme)
        for (int j : extreme)
            if (const double distance = glm::distance(points[i], points[j]); distance > best) { best = distance; a = i; b = j; }
    const glm::dvec3 line = glm::normalize(points[b] - points[a]);
    best = 1e-4 * extent;
    for (int i = 0; i < count; ++i)
        if (const double distance = glm::length(glm::cross(points[i] - points[a], line)); distance > best) { best = distance; c = i; }
    if (c < 0) return false;
    glm::dvec3 normal = glm::normalize(glm::cross(points[b] - points[a], points[c] - points[a]));
    best = 1e-4 * extent;
    for (int i = 0; i < count; ++i)
        if (const double distance = std::abs(glm::dot(points[i] - points[a], normal)); distance > best) { best = distance; d = i; }

    if (d < 0)
    {
        // All on one plane: the convex polygon around them (monotone chain).
        const glm::dvec3 u = line, v = glm::cross(normal, u);
        std::vector<glm::dvec2> flat(count);
        std::vector<int> order(count), loop;
        for (int i = 0; i < count; ++i) flat[i] = { glm::dot(points[i], u), glm::dot(points[i], v) };
        std::iota(order.begin(), order.end(), 0);
        std::sort(order.begin(), order.end(), [&](int i, int j)
            { return flat[i].x != flat[j].x ? flat[i].x < flat[j].x : flat[i].y < flat[j].y; });
        const auto turn = [&](int i, int j, int k)
        {
            const glm::dvec2 e = flat[j] - flat[i], f = flat[k] - flat[i];
            return e.x * f.y - e.y * f.x;
        };
        const double least = 1e-8 * double(extent) * extent;
        for (int pass = 0; pass < 2; ++pass)
        {
            const size_t start = loop.size();
            for (int step = 0; step < count; ++step)
            {
                const int i = pass == 0 ? order[step] : order[count - 1 - step];
                while (loop.size() >= start + 2 && turn(loop[loop.size() - 2], loop.back(), i) <= least) loop.pop_back();
                loop.push_back(i);
            }
            loop.pop_back();
        }
        if (loop.size() < 3) return false;
        // Too many corners: every n-th is close enough on a curve that fine.
        const size_t step = (loop.size() + maximumVertices - 1) / maximumVertices;
        for (size_t i = 0; i < loop.size(); i += step) out.vertices.push_back(Vec3(points[loop[i]]) + origin);
        FlatPolygon(out, Vec3(normal));
        return true;
    }

    if (glm::dot(points[d] - points[a], normal) > 0.0) std::swap(b, c);
    const int first[4] = { hull.AddFace(a, b, c), hull.AddFace(a, c, d), hull.AddFace(c, b, d), hull.AddFace(b, a, d) };
    hull.Link(first[0], a, b, first[3]); hull.Link(first[0], b, c, first[2]); hull.Link(first[0], c, a, first[1]);
    hull.Link(first[1], a, c, first[0]); hull.Link(first[1], c, d, first[2]); hull.Link(first[1], d, a, first[3]);
    hull.Link(first[2], c, b, first[0]); hull.Link(first[2], b, d, first[3]); hull.Link(first[2], d, c, first[1]);
    hull.Link(first[3], b, a, first[0]); hull.Link(first[3], a, d, first[1]); hull.Link(first[3], d, b, first[2]);
    const std::vector<int> start(first, first + 4);
    for (int i = 0; i < count; ++i)
        if (i != a && i != b && i != c && i != d) hull.Assign(i, start);
    hull.Grow(std::max(4, maximumVertices));   // on a numeric dead end the hull so far is closed and valid

    // Join triangles on one plane to polygons, starting from the largest.
    auto& faces = hull.faces;
    std::vector<int> alive;
    std::vector<double> area(faces.size(), 0.0);
    for (int i = 0; i < int(faces.size()); ++i)
        if (faces[i].alive)
        {
            area[i] = glm::length(glm::cross(points[faces[i].v[1]] - points[faces[i].v[0]],
                points[faces[i].v[2]] - points[faces[i].v[0]]));
            alive.push_back(i);
        }
    std::sort(alive.begin(), alive.end(), [&](int i, int j) { return area[i] != area[j] ? area[i] > area[j] : i < j; });
    std::vector<int> group(faces.size(), -1);
    std::vector<glm::dvec3> groupNormal;
    std::vector<std::vector<int>> groupLoop;
    const double planeTolerance = 1e-4 * extent;
    const auto loopOf = [&](const std::vector<int>& members, int id, std::vector<int>& loop)
    {
        struct Edge { int a, b; };
        std::vector<Edge> border;
        for (int face : members)
            for (int i = 0; i < 3; ++i)
                if (group[faces[face].next[i]] != id) border.push_back({ faces[face].v[i], faces[face].v[(i + 1) % 3] });
        loop.clear();
        if (border.size() < 3) return false;
        loop.push_back(border[0].a);
        int at = border[0].b;
        while (at != loop.front())
        {
            loop.push_back(at);
            if (loop.size() > border.size()) return false;
            int next = -1;
            for (const Edge& edge : border)
                if (edge.a == at) { if (next >= 0) return false; next = edge.b; }
            if (next < 0) return false;
            at = next;
        }
        return loop.size() == border.size();
    };
    std::vector<int> members, stack, loop;
    for (int seed : alive)
    {
        if (group[seed] >= 0) continue;
        const int id = int(groupNormal.size());
        members.assign(1, seed);
        stack.assign(1, seed);
        group[seed] = id;
        while (!stack.empty())
        {
            const int current = stack.back();
            stack.pop_back();
            for (int i = 0; i < 3; ++i)
            {
                const int other = faces[current].next[i];
                if (group[other] >= 0) continue;
                bool same = area[other] <= 1e-10 * double(extent) * extent ||
                    glm::dot(faces[other].normal, faces[seed].normal) > .9998;
                for (int corner = 0; same && corner < 3; ++corner)
                    same = std::abs(glm::dot(faces[seed].normal, points[faces[other].v[corner]]) - faces[seed].offset) <
                        planeTolerance;
                if (!same) continue;
                group[other] = id;
                members.push_back(other);
                stack.push_back(other);
            }
        }
        if (members.size() > 1 && !loopOf(members, id, loop))
        {
            for (int face : members) group[face] = -1;
            members.assign(1, seed);
            group[seed] = id;
            loop.clear();
        }
        if (members.size() == 1) loop.assign(faces[seed].v, faces[seed].v + 3);
        glm::dvec3 sum(0.0);
        for (int face : members) sum += faces[face].normal * area[face];
        groupNormal.push_back(glm::length(sum) > 0.0 ? glm::normalize(sum) : faces[seed].normal);
        groupLoop.push_back(loop);
    }

    std::vector<int> remap(count, -1);
    for (const auto& corners : groupLoop)
        for (int corner : corners)
            if (remap[corner] < 0)
            {
                remap[corner] = int(out.vertices.size());
                out.vertices.push_back(Vec3(points[corner]) + origin);
            }
    glm::dvec3 center(0.0);
    for (const Vec3& p : out.vertices) center += glm::dvec3(p);
    out.center = Vec3(center / double(out.vertices.size()));
    for (size_t i = 0; i < groupLoop.size(); ++i)
    {
        HullFace face;
        face.normal = Vec3(groupNormal[i]);
        face.offset = -FLT_MAX;
        face.first = uint16_t(out.loops.size());
        face.count = uint16_t(groupLoop[i].size());
        for (int corner : groupLoop[i])
        {
            out.loops.push_back(uint16_t(remap[corner]));
            face.offset = std::max(face.offset, glm::dot(face.normal, out.vertices[remap[corner]]));
        }
        out.faces.push_back(face);
    }
    for (int face : alive)
        for (int i = 0; i < 3; ++i)
        {
            const int other = faces[face].next[i];
            if (other < face || group[other] == group[face]) continue;
            const int from = remap[faces[face].v[i]], to = remap[faces[face].v[(i + 1) % 3]];
            if (from < 0 || to < 0) continue;
            out.edges.push_back({ uint16_t(from), uint16_t(to), Vec3(groupNormal[group[face]]), Vec3(groupNormal[group[other]]) });
        }
    return out.faces.size() >= 4;
}

Vec3 ConvexCore::Support(const Vec3& d) const
{
    switch (kind)
    {
    case Kind::Point: return Vec3(0.f);
    case Kind::Segment: return { 0.f, d.y >= 0.f ? halfHeight : -halfHeight, 0.f };
    case Kind::Cylinder:
    {
        const float side = std::sqrt(d.x * d.x + d.z * d.z);
        const float scale = side > 1e-12f ? coreRadius / side : 0.f;
        return { d.x * scale, d.y >= 0.f ? halfHeight : -halfHeight, d.z * scale };
    }
    case Kind::Polytope: break;
    }
    int best = 0;
    float distance = -FLT_MAX;
    for (int i = 0; i < hull.vertexCount; ++i)
    {
        const Vec3& v = hull.vertices[i];
        const float value = v.x * d.x + v.y * d.y + v.z * d.z;
        if (value > distance) { distance = value; best = i; }
    }
    return hull.vertices[best];
}

SphereShape::SphereShape(float r) : Shape(ShapeType::Sphere), radius(r)
{
    m_bounds = { Vec3(-r), Vec3(r) };
    m_core.radius = r;
}
MassProperties SphereShape::Mass() const
{
    MassProperties mass;
    mass.volume = 4.18879020f * radius * radius * radius;
    mass.inertia = Mat3(.4f * mass.volume * radius * radius);
    return mass;
}

CapsuleShape::CapsuleShape(float r, float h) : Shape(ShapeType::Capsule), radius(r), halfHeight(h)
{
    m_bounds = { Vec3(-r, -h - r, -r), Vec3(r, h + r, r) };
    m_core.kind = ConvexCore::Kind::Segment;
    m_core.radius = r;
    m_core.halfHeight = h;
}
Aabb CapsuleShape::Bounds(const Pose& pose) const
{
    const Vec3 extent = glm::abs(Rotate(pose.q, Vec3(0, halfHeight, 0))) + Vec3(radius);
    return { pose.p - extent, pose.p + extent };
}
MassProperties CapsuleShape::Mass() const
{
    const float r = radius, h = 2.f * halfHeight;
    const float cylinder = 3.14159265f * r * r * h, ball = 4.18879020f * r * r * r;
    MassProperties mass;
    mass.volume = cylinder + ball;
    const float along = cylinder * r * r * .5f + ball * .4f * r * r;
    const float across = cylinder * (r * r * .25f + h * h / 12.f) +
        ball * (.4f * r * r + .25f * h * h + .375f * h * r);
    mass.inertia = Mat3(across, 0, 0, 0, along, 0, 0, 0, across);
    return mass;
}

CylinderShape::CylinderShape(float r, float h) : Shape(ShapeType::Cylinder), radius(r), halfHeight(h)
{
    m_bounds = { Vec3(-r, -h, -r), Vec3(r, h, r) };
    const float margin = std::min(.05f, .2f * std::min(r, h));
    m_core.kind = ConvexCore::Kind::Cylinder;
    m_core.radius = margin;
    m_core.coreRadius = r - margin;
    m_core.halfHeight = h - margin;
    m_core.roundedError = .4143f * margin;
}
Aabb CylinderShape::Bounds(const Pose& pose) const
{
    const Vec3 axis = Rotate(pose.q, Vec3(0, 1, 0));
    const Vec3 extent = glm::abs(axis) * halfHeight + radius * glm::sqrt(glm::max(Vec3(1.f) - axis * axis, Vec3(0.f)));
    return { pose.p - extent, pose.p + extent };
}
MassProperties CylinderShape::Mass() const
{
    MassProperties mass;
    mass.volume = 6.28318531f * radius * radius * halfHeight;
    const float across = mass.volume * (.25f * radius * radius + halfHeight * halfHeight / 3.f);
    mass.inertia = Mat3(across, 0, 0, 0, .5f * mass.volume * radius * radius, 0, 0, 0, across);
    return mass;
}

BoxShape::BoxShape(const Vec3& h) : Shape(ShapeType::Box), half(h)
{
    m_bounds = { -h, h };
    for (int i = 0; i < 8; ++i)
        m_hull.vertices.push_back({ i & 1 ? h.x : -h.x, i & 2 ? h.y : -h.y, i & 4 ? h.z : -h.z });
    static constexpr uint16_t corners[6][4] = { { 1, 3, 7, 5 }, { 0, 4, 6, 2 }, { 2, 6, 7, 3 }, { 0, 1, 5, 4 },
        { 4, 5, 7, 6 }, { 0, 2, 3, 1 } };
    static const Vec3 normals[6] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
    for (int i = 0; i < 6; ++i)
    {
        m_hull.faces.push_back({ normals[i], h[i / 2], uint16_t(i * 4), 4 });
        m_hull.loops.insert(m_hull.loops.end(), corners[i], corners[i] + 4);
    }
    for (int axis = 0; axis < 3; ++axis)
        for (int side = 0; side < 4; ++side)
        {
            const int u = (axis + 1) % 3, v = (axis + 2) % 3;
            const int from = (side & 1 ? 1 << u : 0) | (side & 2 ? 1 << v : 0);
            Vec3 normalU(0.f), normalV(0.f);
            normalU[u] = side & 1 ? 1.f : -1.f;
            normalV[v] = side & 2 ? 1.f : -1.f;
            m_hull.edges.push_back({ uint16_t(from), uint16_t(from | 1 << axis), normalU, normalV });
        }
    m_core.kind = ConvexCore::Kind::Polytope;
    m_core.hull = m_hull.View();
}
MassProperties BoxShape::Mass() const { return BoxMass(half, Vec3(0.f)); }

std::shared_ptr<HullShape> HullShape::Create(const std::vector<Vec3>& points, int maximumVertices)
{
    std::shared_ptr<HullShape> shape(new HullShape);
    if (!BuildHull(points, shape->m_hull, maximumVertices)) return nullptr;
    const HullData& hull = shape->m_hull;
    for (const Vec3& p : hull.vertices) shape->m_bounds.Add(p);
    shape->m_core.kind = ConvexCore::Kind::Polytope;
    shape->m_core.hull = hull.View();

    // Mass: the tetrahedra between the middle and each face triangle.
    double volume = 0.0;
    glm::dvec3 moment(0.0);
    glm::dmat3 covariance(0.0);
    for (const HullFace& face : hull.faces)
        for (int i = 1; i + 1 < face.count; ++i)
        {
            const glm::dvec3 a = hull.vertices[hull.loops[face.first]] - hull.center;
            const glm::dvec3 b = hull.vertices[hull.loops[face.first + i]] - hull.center;
            const glm::dvec3 c = hull.vertices[hull.loops[face.first + i + 1]] - hull.center;
            const double determinant = glm::dot(a, glm::cross(b, c));
            const glm::dvec3 sum = a + b + c;
            volume += determinant / 6.0;
            moment += sum * (determinant / 24.0);
            covariance += (glm::outerProduct(a, a) + glm::outerProduct(b, b) + glm::outerProduct(c, c) +
                glm::outerProduct(sum, sum)) * (determinant / 120.0);
        }
    const double extent = glm::length(shape->m_bounds.hi - shape->m_bounds.lo);
    if (hull.flat || volume < 1e-7 * extent * extent * extent)
        shape->m_mass = BoundsMass(shape->m_bounds);
    else
    {
        const glm::dvec3 center = moment / volume;
        covariance -= glm::outerProduct(center, center) * volume;
        const double trace = covariance[0][0] + covariance[1][1] + covariance[2][2];
        shape->m_mass.volume = float(volume);
        shape->m_mass.center = hull.center + Vec3(center);
        shape->m_mass.inertia = Mat3(glm::dmat3(trace) - covariance);
    }
    return shape;
}
Aabb HullShape::Bounds(const Pose& pose) const
{
    const Mat3 r = glm::mat3_cast(pose.q);
    Aabb box;
    if (m_hull.vertices.size() > 64) return TransformBounds(pose, m_bounds);
    for (const Vec3& v : m_hull.vertices) box.Add(r * v);
    return { box.lo + pose.p, box.hi + pose.p };
}

std::shared_ptr<TriangleMeshShape> TriangleMeshShape::Create(std::vector<Vec3> vertices, std::vector<uint32_t> indices)
{
    std::shared_ptr<TriangleMeshShape> shape(new TriangleMeshShape);
    std::vector<uint32_t> kept;
    kept.reserve(indices.size());
    for (size_t i = 0; i + 2 < indices.size(); i += 3)
    {
        const uint32_t a = indices[i], b = indices[i + 1], c = indices[i + 2];
        if (a >= vertices.size() || b >= vertices.size() || c >= vertices.size()) continue;
        if (!IsFinite(vertices[a]) || !IsFinite(vertices[b]) || !IsFinite(vertices[c])) continue;
        const Vec3 u = vertices[b] - vertices[a], v = vertices[c] - vertices[a];
        const float longest = std::max(LengthSquared(u), LengthSquared(v));
        if (!(LengthSquared(glm::cross(u, v)) > 1e-12f * longest * longest)) continue;   // no area
        kept.insert(kept.end(), { a, b, c });
    }
    if (kept.empty()) return nullptr;
    shape->m_vertices = std::move(vertices);
    shape->m_indices = std::move(kept);
    shape->BuildTree();
    shape->MarkEdges();
    return shape;
}

void TriangleMeshShape::BuildTree()
{
    const uint32_t count = TriangleCount();
    std::vector<Aabb> bounds(count);
    for (uint32_t i = 0; i < count; ++i)
    {
        Vec3 corner[3];
        Triangle(i, corner);
        for (const Vec3& p : corner) bounds[i].Add(p);
    }
    std::vector<uint32_t> order(count);
    std::iota(order.begin(), order.end(), 0u);
    m_nodes.clear();
    m_nodes.reserve(count);
    TreeBuilder { bounds, order, m_nodes, 4 }.Build(0, count, 0);
    m_nodes.shrink_to_fit();
    std::vector<uint32_t> sorted(m_indices.size());
    for (uint32_t i = 0; i < count; ++i)
        for (int corner = 0; corner < 3; ++corner) sorted[i * 3 + corner] = m_indices[order[i] * 3 + corner];
    m_indices = std::move(sorted);
    m_bounds = { m_nodes[0].lo, m_nodes[0].hi };
}

void TriangleMeshShape::MarkEdges()
{
    const uint32_t count = TriangleCount();
    // Corners at the same place count as one, whatever their index.
    size_t capacity = 16;
    while (capacity < size_t(count) * 6) capacity *= 2;
    std::vector<uint32_t> table(capacity, UINT32_MAX), place(m_vertices.size(), UINT32_MAX);
    for (uint32_t index : m_indices)
    {
        if (place[index] != UINT32_MAX) continue;
        const Vec3 p = m_vertices[index] + Vec3(0.f);   // -0 to +0
        uint32_t bits[3];
        std::memcpy(bits, &p, sizeof(bits));
        uint64_t hash = (uint64_t(bits[0]) * 0x9E3779B97F4A7C15ull ^ bits[1]) * 0xC2B2AE3D27D4EB4Full ^ bits[2];
        hash = (hash ^ hash >> 31) * 0x9E3779B97F4A7C15ull;
        size_t slot = size_t(hash >> 20) & (capacity - 1);
        while (table[slot] != UINT32_MAX && m_vertices[table[slot]] != m_vertices[index]) slot = (slot + 1) & (capacity - 1);
        if (table[slot] == UINT32_MAX) table[slot] = index;
        place[index] = table[slot];
    }
    struct Edge { uint32_t a = UINT32_MAX, b = 0, first = 0, second = UINT32_MAX; bool many = false; };
    std::vector<Edge> edges(capacity);
    std::vector<uint32_t> edgeOf(m_indices.size());
    for (uint32_t i = 0; i < m_indices.size(); ++i)
    {
        uint32_t a = place[m_indices[i]], b = place[m_indices[i - i % 3 + (i + 1) % 3]];
        if (i % 3 == 2) b = place[m_indices[i - 2]];
        if (a > b) std::swap(a, b);
        uint64_t hash = (uint64_t(a) << 32 | b) * 0x9E3779B97F4A7C15ull;
        size_t slot = size_t(hash >> 24) & (capacity - 1);
        while (edges[slot].a != UINT32_MAX && (edges[slot].a != a || edges[slot].b != b)) slot = (slot + 1) & (capacity - 1);
        Edge& edge = edges[slot];
        if (edge.a == UINT32_MAX) { edge.a = a; edge.b = b; edge.first = i; }
        else if (edge.second == UINT32_MAX) edge.second = i;
        else edge.many = true;
        edgeOf[i] = uint32_t(slot);
    }
    m_activeEdges.assign(count, 0);
    m_across.assign(m_indices.size(), UINT32_MAX);
    m_surface.assign(count, UINT32_MAX);
    std::vector<uint32_t> open;
    for (uint32_t seed = 0, surfaces = 0; seed < count; ++seed)
    {
        if (m_surface[seed] != UINT32_MAX) continue;
        m_surface[seed] = surfaces++ << 1;
        open.push_back(seed);
        while (!open.empty())
        {
            const uint32_t triangle = open.back();
            open.pop_back();
            for (uint32_t i = triangle * 3; i < triangle * 3 + 3; ++i)
            {
                const Edge& edge = edges[edgeOf[i]];
                if (edge.second == UINT32_MAX || edge.many) continue;
                const uint32_t other = edge.first == i ? edge.second : edge.first;
                if (m_surface[other / 3] != UINT32_MAX) continue;
                // Neighbours wound alike run along their edge in opposite directions.
                const bool against = place[m_indices[i]] == place[m_indices[other]];
                m_surface[other / 3] = m_surface[triangle] ^ uint32_t(against);
                open.push_back(other / 3);
            }
        }
    }
    for (uint32_t i = 0; i < m_indices.size(); ++i)
    {
        const Edge& edge = edges[edgeOf[i]];
        uint8_t bits = 9;   // seen from the front, and from the back
        if (edge.second != UINT32_MAX && !edge.many)
        {
            const uint32_t other = edge.first == i ? edge.second : edge.first;
            Vec3 mine[3], theirs[3];
            Triangle(i / 3, mine);
            Triangle(other / 3, theirs);
            m_across[i] = m_indices[other / 3 * 3 + (other % 3 + 2) % 3];
            const Vec3 normal = glm::normalize(glm::cross(mine[1] - mine[0], mine[2] - mine[0]));
            const Vec3 across = glm::normalize(glm::cross(theirs[1] - theirs[0], theirs[2] - theirs[0]));
            const float side = glm::dot(normal, theirs[(other % 3 + 2) % 3] - mine[i % 3]);
            if (std::abs(glm::dot(normal, across)) > .9962f) bits = 0;   // within 5 degrees of flat
            else bits = side < 0.f ? 1 : 8;                              // a ridge from one side is a valley from the other
        }
        m_activeEdges[i / 3] |= uint8_t(bits << (i % 3));
    }
}

void TriangleMeshShape::Refit(const std::vector<Vec3>& vertices)
{
    if (vertices.size() != m_vertices.size()) return;
    m_vertices = vertices;
    for (size_t i = m_nodes.size(); i-- > 0;)
    {
        Node& node = m_nodes[i];
        Aabb box;
        if (node.count)
            for (uint32_t t = 0; t < node.count; ++t)
            {
                Vec3 corner[3];
                Triangle(node.firstOrRight + t, corner);
                for (const Vec3& p : corner) box.Add(p);
            }
        else
        {
            box.Add(Aabb { m_nodes[i + 1].lo, m_nodes[i + 1].hi });
            box.Add(Aabb { m_nodes[node.firstOrRight].lo, m_nodes[node.firstOrRight].hi });
        }
        node.lo = box.lo;
        node.hi = box.hi;
    }
    m_bounds = { m_nodes[0].lo, m_nodes[0].hi };
    std::fill(m_activeEdges.begin(), m_activeEdges.end(), uint8_t(63));
}
MassProperties TriangleMeshShape::Mass() const { return BoundsMass(m_bounds); }

std::shared_ptr<CompoundShape> CompoundShape::Create(std::vector<Child> children)
{
    if (children.empty()) return nullptr;
    std::shared_ptr<CompoundShape> shape(new CompoundShape);
    shape->m_children = std::move(children);
    shape->UpdateBounds();
    return shape;
}
void CompoundShape::UpdateBounds()
{
    m_bounds = {};
    m_childBounds.clear();
    for (const Child& child : m_children)
    {
        m_childBounds.push_back(child.shape->Bounds(child.pose));
        m_bounds.Add(m_childBounds.back());
    }
    m_nodes.clear();
    m_order.clear();
    if (m_children.size() <= 8) return;
    m_order.resize(m_children.size());
    std::iota(m_order.begin(), m_order.end(), 0u);
    TreeBuilder { m_childBounds, m_order, m_nodes, 2 }.Build(0, uint32_t(m_children.size()), 0);
}
MassProperties CompoundShape::Mass() const
{
    MassProperties total;
    std::vector<MassProperties> parts;
    for (const Child& child : m_children)
    {
        MassProperties part = child.shape->Mass();
        const Mat3 r = glm::mat3_cast(child.pose.q);
        part.center = Transform(child.pose, part.center);
        part.inertia = r * part.inertia * glm::transpose(r);
        total.volume += part.volume;
        total.center += part.center * part.volume;
        parts.push_back(part);
    }
    if (total.volume > 0.f) total.center /= total.volume;
    for (const MassProperties& part : parts)
    {
        const Vec3 d = part.center - total.center;
        total.inertia += part.inertia + (Mat3(glm::dot(d, d)) - glm::outerProduct(d, d)) * part.volume;
    }
    return total;
}
}
