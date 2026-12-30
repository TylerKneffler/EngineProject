#include "Core/Physics/Dynamics/Narrowphase.h"

#include <array>

namespace Engine::Dynamics
{
namespace
{
using DVec = glm::dvec3;

// A convex shape placed in the frame the test runs in.
struct Proxy
{
    const ConvexCore* core;
    Pose pose;
    bool placed = false;   // the core is given in the frame already
    Vec3 Support(const Vec3& d) const
    { return placed ? core->Support(d) : Transform(pose, core->Support(InverseRotate(pose.q, d))); }
    Vec3 Center() const
    {
        const Vec3 local = core->kind == ConvexCore::Kind::Polytope ? core->hull.center : Vec3(0.f);
        return placed ? local : Transform(pose, local);
    }
};

struct SupportPoint { DVec w, a, b; };
SupportPoint SupportOf(const Proxy& a, const Proxy& b, const DVec& d)
{
    const Vec3 direction(d);
    SupportPoint point;
    point.a = DVec(a.Support(direction));
    point.b = DVec(b.Support(-direction));
    point.w = point.a - point.b;
    return point;
}

struct Simplex
{
    SupportPoint p[4];
    double weight[4] {};
    int count = 0;
};
// Closest point to the origin; drops the corners it does not use.
DVec ClosestOnSegment(Simplex& s)
{
    const DVec ab = s.p[1].w - s.p[0].w;
    const double t = -glm::dot(s.p[0].w, ab), length = glm::dot(ab, ab);
    if (t <= 0.0 || length <= 0.0) { s.count = 1; s.weight[0] = 1.0; return s.p[0].w; }
    if (t >= length) { s.p[0] = s.p[1]; s.count = 1; s.weight[0] = 1.0; return s.p[0].w; }
    s.weight[1] = t / length;
    s.weight[0] = 1.0 - s.weight[1];
    return s.p[0].w + ab * s.weight[1];
}
DVec ClosestOnFace(Simplex& s)
{
    const DVec a = s.p[0].w, b = s.p[1].w, c = s.p[2].w, ab = b - a, ac = c - a;
    const auto keepOne = [&](int i) { s.p[0] = s.p[i]; s.count = 1; s.weight[0] = 1.0; return s.p[0].w; };
    const auto keepTwo = [&](int i, int j, double t)
    {
        const SupportPoint first = s.p[i], second = s.p[j];
        s.p[0] = first; s.p[1] = second; s.count = 2; s.weight[0] = 1.0 - t; s.weight[1] = t;
        return first.w + (second.w - first.w) * t;
    };
    const double d1 = -glm::dot(ab, a), d2 = -glm::dot(ac, a);
    if (d1 <= 0.0 && d2 <= 0.0) return keepOne(0);
    const double d3 = -glm::dot(ab, b), d4 = -glm::dot(ac, b);
    if (d3 >= 0.0 && d4 <= d3) return keepOne(1);
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0) return keepTwo(0, 1, d1 / std::max(d1 - d3, 1e-300));
    const double d5 = -glm::dot(ab, c), d6 = -glm::dot(ac, c);
    if (d6 >= 0.0 && d5 <= d6) return keepOne(2);
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0) return keepTwo(0, 2, d2 / std::max(d2 - d6, 1e-300));
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0.0 && d4 - d3 >= 0.0 && d5 - d6 >= 0.0)
        return keepTwo(1, 2, (d4 - d3) / std::max((d4 - d3) + (d5 - d6), 1e-300));
    const double sum = va + vb + vc;
    if (!(sum > 0.0)) return keepTwo(0, 1, .5);
    s.weight[1] = vb / sum;
    s.weight[2] = vc / sum;
    s.weight[0] = 1.0 - s.weight[1] - s.weight[2];
    return a + ab * s.weight[1] + ac * s.weight[2];
}
bool ClosestOnSimplex(Simplex& s, DVec& v)
{
    if (s.count == 1) { s.weight[0] = 1.0; v = s.p[0].w; return false; }
    if (s.count == 2) { v = ClosestOnSegment(s); return false; }
    if (s.count == 3) { v = ClosestOnFace(s); return false; }
    static constexpr int faces[4][4] = { { 0, 1, 2, 3 }, { 0, 1, 3, 2 }, { 0, 2, 3, 1 }, { 1, 2, 3, 0 } };
    const Simplex whole = s;
    double best = DBL_MAX;
    bool outside = false;
    for (const auto& face : faces)
    {
        const DVec a = whole.p[face[0]].w;
        const DVec n = glm::cross(whole.p[face[1]].w - a, whole.p[face[2]].w - a);
        const double inner = glm::dot(n, whole.p[face[3]].w - a), origin = -glm::dot(n, a);
        if (inner * origin > 0.0 && std::abs(inner) > 1e-18) continue;   // the origin is on the inner side
        outside = true;
        Simplex part;
        part.count = 3;
        for (int i = 0; i < 3; ++i) part.p[i] = whole.p[face[i]];
        const DVec closest = ClosestOnFace(part);
        const double d = glm::dot(closest, closest);
        if (d < best) { best = d; s = part; v = closest; }
    }
    if (outside) return false;
    s = whole;
    v = DVec(0.0);
    return true;
}

struct Distance
{
    bool overlap = false;
    float distance = 0.f;
    Vec3 a, b;       // on the cores
    Vec3 normal;     // from a to b
    Simplex simplex;
};
Distance ClosestPoints(const Proxy& a, const Proxy& b)
{
    Distance result;
    Simplex& s = result.simplex;
    DVec v(a.Center() - b.Center());
    if (glm::dot(v, v) < 1e-12) v = DVec(1, 0, 0);
    s.p[0] = SupportOf(a, b, -v);
    s.count = 1;
    s.weight[0] = 1.0;
    v = s.p[0].w;
    double size = glm::dot(v, v);
    for (int iteration = 0; iteration < 48; ++iteration)
    {
        const double squared = glm::dot(v, v);
        size = std::max(size, squared);
        if (squared <= 1e-14 * std::max(size, 1e-6)) { result.overlap = true; break; }
        const SupportPoint next = SupportOf(a, b, -v);
        const double gain = squared - glm::dot(v, next.w);
        if (gain <= 1e-7 * squared + 1e-14) break;
        bool repeated = false;
        for (int i = 0; i < s.count; ++i) repeated |= s.p[i].w == next.w;
        if (repeated) break;
        const Simplex before = s;
        const DVec last = v;
        s.p[s.count++] = next;
        if (ClosestOnSimplex(s, v)) { result.overlap = true; break; }
        if (glm::dot(v, v) >= squared) { s = before; v = last; break; }
    }
    DVec pa(0.0), pb(0.0);
    for (int i = 0; i < s.count; ++i) { pa += s.p[i].a * s.weight[i]; pb += s.p[i].b * s.weight[i]; }
    result.a = Vec3(pa);
    result.b = Vec3(pb);
    const double length = glm::length(v);
    result.distance = result.overlap ? 0.f : float(length);
    if (length > 0.0) result.normal = Vec3(v / -length);
    return result;
}

// Expanding polytope: penetration of two overlapping cores.
bool Penetration(const Proxy& a, const Proxy& b, Distance& result)
{
    struct Face { int v[3]; DVec normal; double distance; bool alive; };
    constexpr int MaximumVertices = 96;
    std::array<SupportPoint, MaximumVertices> vertices;
    std::vector<Face> faces;
    faces.reserve(256);
    int count = 0;
    for (; count < result.simplex.count; ++count) vertices[count] = result.simplex.p[count];
    // Up to a tetrahedron with some volume.
    const auto distinct = [&](const DVec& w)
    {
        for (int i = 0; i < count; ++i) if (glm::dot(vertices[i].w - w, vertices[i].w - w) < 1e-14) return false;
        return true;
    };
    const auto tryAdd = [&](const DVec& d, auto&& accept)
    {
        for (double sign : { 1.0, -1.0 })
        {
            const SupportPoint p = SupportOf(a, b, d * sign);
            if (distinct(p.w) && accept(p.w)) { vertices[count++] = p; return true; }
        }
        return false;
    };
    static const DVec axes[3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
    if (count == 4)
    {
        const double volume = glm::dot(glm::cross(vertices[1].w - vertices[0].w, vertices[2].w - vertices[0].w),
            vertices[3].w - vertices[0].w);
        if (std::abs(volume) < 1e-16) count = 3;
    }
    if (count == 1)
        for (const DVec& axis : axes) if (tryAdd(axis, [](const DVec&) { return true; })) break;
    if (count == 2)
    {
        const DVec line = vertices[1].w - vertices[0].w;
        for (const DVec& axis : axes)
        {
            const DVec d = glm::cross(line, axis);
            if (glm::dot(d, d) < 1e-6 * glm::dot(line, line)) continue;
            if (tryAdd(d, [&](const DVec& w)
                {
                    const DVec area = glm::cross(line, w - vertices[0].w);
                    return glm::dot(area, area) > 1e-10 * glm::dot(line, line) * glm::dot(line, line);
                }))
                break;
        }
    }
    if (count == 3)
    {
        const DVec n = glm::cross(vertices[1].w - vertices[0].w, vertices[2].w - vertices[0].w);
        const double length = glm::length(n);
        if (length > 0.0)
            tryAdd(n, [&](const DVec& w) { return std::abs(glm::dot(w - vertices[0].w, n)) > 1e-7 * length; });
    }
    if (count < 4) return false;
    const DVec middle = (vertices[0].w + vertices[1].w + vertices[2].w + vertices[3].w) * .25;
    const auto addFace = [&](int i, int j, int k)
    {
        Face face { { i, j, k }, {}, 0.0, true };
        const DVec n = glm::cross(vertices[j].w - vertices[i].w, vertices[k].w - vertices[i].w);
        const double length = glm::length(n);
        if (length <= 0.0) return false;
        face.normal = n / length;
        if (glm::dot(face.normal, vertices[i].w - middle) < 0.0) { std::swap(face.v[1], face.v[2]); face.normal = -face.normal; }
        face.distance = glm::dot(face.normal, vertices[i].w);
        faces.push_back(face);
        return true;
    };
    if (!addFace(0, 1, 2) || !addFace(0, 1, 3) || !addFace(0, 2, 3) || !addFace(1, 2, 3)) return false;
    std::vector<std::pair<int, int>> rim;
    int best = -1;
    for (int iteration = 0; iteration < 80; ++iteration)
    {
        best = -1;
        for (int i = 0; i < int(faces.size()); ++i)
            if (faces[i].alive && (best < 0 || faces[i].distance < faces[best].distance)) best = i;
        if (best < 0) return false;
        if (count == MaximumVertices) break;
        const SupportPoint next = SupportOf(a, b, faces[best].normal);
        const double reach = glm::dot(next.w, faces[best].normal);
        if (reach - faces[best].distance < 1e-6 + 1e-5 * std::abs(faces[best].distance) || !distinct(next.w)) break;
        vertices[count] = next;
        rim.clear();
        for (Face& face : faces)
        {
            if (!face.alive || glm::dot(face.normal, next.w) - face.distance <= 1e-12) continue;
            face.alive = false;
            for (int i = 0; i < 3; ++i)
            {
                const std::pair<int, int> edge { face.v[i], face.v[(i + 1) % 3] };
                const auto twin = std::find(rim.begin(), rim.end(), std::pair<int, int> { edge.second, edge.first });
                if (twin != rim.end()) rim.erase(twin); else rim.push_back(edge);
            }
        }
        if (rim.empty()) break;
        bool valid = true;
        for (const auto& edge : rim) valid &= addFace(edge.first, edge.second, count);
        ++count;
        if (!valid) return false;
    }
    if (best < 0) return false;
    const Face& face = faces[best];
    Simplex closest;
    closest.count = 3;
    for (int i = 0; i < 3; ++i)
    {
        closest.p[i] = vertices[face.v[i]];
        closest.p[i].w -= face.normal * face.distance;
    }
    ClosestOnFace(closest);
    DVec pa(0.0), pb(0.0);
    for (int i = 0; i < closest.count; ++i) { pa += closest.p[i].a * closest.weight[i]; pb += closest.p[i].b * closest.weight[i]; }
    result.a = Vec3(pa);
    result.b = Vec3(pb);
    result.normal = Vec3(face.normal);
    result.distance = float(-face.distance);
    return true;
}

// ---------------------------------------------------------------- polygons

struct Polygon
{
    static constexpr int Capacity = 300;
    int count;
    Vec3 p[Capacity];
    uint32_t id[Capacity];
};

void FacePolygon(const HullView& hull, int face, Polygon& out)
{
    const HullFace& f = hull.faces[face];
    out.count = f.count;
    for (int i = 0; i < f.count; ++i)
    {
        const uint16_t corner = hull.loops[f.first + i];
        out.p[i] = hull.vertices[corner];
        out.id[i] = corner;
    }
}
int FaceAlong(const HullView& hull, const Vec3& d)
{
    int best = 0;
    float value = -FLT_MAX;
    for (int i = 0; i < hull.faceCount; ++i)
        if (const float v = glm::dot(hull.faces[i].normal, d); v > value) { value = v; best = i; }
    return best;
}

// Clips the incident polygon to the sides of the reference polygon and keeps
// what is closer than margin to its plane. The normal is that of the
// reference face. flip: the reference belongs to the second shape.
void ClipToFace(const Polygon& reference, const Vec3& normal, float offset, Polygon& incident, float margin, bool flip,
    ContactPatch& out)
{
    static thread_local Polygon buffer;
    Polygon* from = &incident;
    Polygon* to = &buffer;
    for (int side = 0; side < reference.count && from->count; ++side)
    {
        const Vec3& start = reference.p[side];
        const Vec3 edge = reference.p[side + 1 < reference.count ? side + 1 : 0] - start;
        const Vec3 plane = glm::cross(edge, normal);   // out of the polygon
        const float limit = glm::dot(plane, start);
        to->count = 0;
        const int count = from->count;
        if (count == 1)
        {
            if (glm::dot(plane, from->p[0]) > limit + 1e-4f * glm::length(plane)) return;
            continue;
        }
        const int last = count == 2 ? 1 : count;   // a segment is open
        float distance = glm::dot(plane, from->p[0]) - limit;
        if (count == 2 && distance <= 0.f) { to->p[0] = from->p[0]; to->id[0] = from->id[0]; to->count = 1; }
        for (int i = 0; i < last; ++i)
        {
            const int next = i + 1 < count ? i + 1 : 0;
            const float nextDistance = glm::dot(plane, from->p[next]) - limit;
            if (distance <= 0.f != nextDistance <= 0.f && to->count < Polygon::Capacity)
            {
                const float t = distance / (distance - nextDistance);
                to->p[to->count] = from->p[i] + (from->p[next] - from->p[i]) * t;
                to->id[to->count++] = (from->id[distance <= 0.f ? next : i] & 0xffu) | uint32_t(side + 1) << 8 |
                    (distance <= 0.f ? 1u << 17 : 0u);
            }
            if (nextDistance <= 0.f && to->count < Polygon::Capacity)
            {
                to->p[to->count] = from->p[next];
                to->id[to->count++] = from->id[next];
            }
            distance = nextDistance;
        }
        std::swap(from, to);
    }
    out.count = 0;
    out.normal = flip ? -normal : normal;
    for (int i = 0; i < from->count; ++i)
    {
        const float separation = glm::dot(normal, from->p[i]) - offset;
        if (separation > margin) continue;
        if (out.count == ContactPatch::Capacity) out.Reduce();
        out.points[out.count++] = { from->p[i] - normal * (.5f * separation), separation,
            from->id[i] | (flip ? 1u << 18 : 0u) };
    }
}

void ClosestOnSegments(const Vec3& p1, const Vec3& q1, const Vec3& p2, const Vec3& q2, float& s, float& t)
{
    const Vec3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
    const float a = glm::dot(d1, d1), e = glm::dot(d2, d2), f = glm::dot(d2, r);
    if (a <= 1e-14f && e <= 1e-14f) { s = t = 0.f; return; }
    if (a <= 1e-14f) { s = 0.f; t = std::clamp(f / e, 0.f, 1.f); return; }
    const float c = glm::dot(d1, r);
    if (e <= 1e-14f) { t = 0.f; s = std::clamp(-c / a, 0.f, 1.f); return; }
    const float b = glm::dot(d1, d2), denominator = a * e - b * b;
    s = denominator > 1e-7f * a * e ? std::clamp((b * f - c * e) / denominator, 0.f, 1.f) : .5f;
    t = (b * s + f) / e;
    if (t < 0.f) { t = 0.f; s = std::clamp(-c / a, 0.f, 1.f); }
    else if (t > 1.f) { t = 1.f; s = std::clamp((b - c) / a, 0.f, 1.f); }
}

// ---------------------------------------------------------------- polytopes

struct Axis { float separation = -FLT_MAX; int index = -1; };
// along: only directions on its side may be chosen; the others still tell the two apart.
Axis FaceSeparation(const HullView& a, const HullView& b, float margin, const Vec3* along = nullptr)
{
    Axis best;
    for (int i = 0; i < a.faceCount; ++i)
    {
        const HullFace& face = a.faces[i];
        float least = FLT_MAX;
        for (int v = 0; v < b.vertexCount; ++v)
        {
            const Vec3& p = b.vertices[v];
            least = std::min(least, face.normal.x * p.x + face.normal.y * p.y + face.normal.z * p.z);
        }
        const float separation = least - face.offset;
        if (separation > margin) return { separation, i };
        if (separation > best.separation && (!along || glm::dot(face.normal, *along) > 0.f)) best = { separation, i };
    }
    return best;
}
struct EdgeAxis { float separation = -FLT_MAX; int a = -1, b = -1; Vec3 normal { 0.f }; };
EdgeAxis EdgeSeparation(const HullView& a, const HullView& b, float margin, const Vec3* along = nullptr)
{
    EdgeAxis best;
    for (int i = 0; i < a.edgeCount; ++i)
    {
        const HullEdge& ea = a.edges[i];
        const Vec3 da = a.vertices[ea.b] - a.vertices[ea.a];
        const Vec3 arcA = glm::cross(ea.normalB, ea.normalA);
        for (int j = 0; j < b.edgeCount; ++j)
        {
            const HullEdge& eb = b.edges[j];
            // Only edges whose arcs on the sphere of directions cross can touch.
            const float cba = -glm::dot(eb.normalA, arcA), dba = -glm::dot(eb.normalB, arcA);
            if (cba * dba >= 0.f) continue;
            const Vec3 arcB = glm::cross(eb.normalB, eb.normalA);
            const float adc = glm::dot(ea.normalA, arcB), bdc = glm::dot(ea.normalB, arcB);
            if (adc * bdc >= 0.f || cba * bdc <= 0.f) continue;
            const Vec3 db = b.vertices[eb.b] - b.vertices[eb.a];
            Vec3 n = glm::cross(da, db);
            const float length = glm::dot(n, n);
            if (length < 1e-5f * glm::dot(da, da) * glm::dot(db, db)) continue;
            n *= 1.f / std::sqrt(length);
            if (glm::dot(n, ea.normalA + ea.normalB) < 0.f) n = -n;
            const float separation = glm::dot(n, b.vertices[eb.a] - a.vertices[ea.a]);
            if (separation > margin) return { separation, i, j, n };
            if (separation > best.separation && (!along || glm::dot(n, *along) > 0.f)) best = { separation, i, j, n };
        }
    }
    return best;
}

// Contact patch between two polytopes for a normal found elsewhere.
bool PatchFromFaces(const HullView& a, const HullView& b, bool referenceIsA, int face, float margin, ContactPatch& out)
{
    static thread_local Polygon reference, incident;
    const HullView& r = referenceIsA ? a : b;
    const HullView& other = referenceIsA ? b : a;
    FacePolygon(r, face, reference);
    FacePolygon(other, FaceAlong(other, -r.faces[face].normal), incident);
    ClipToFace(reference, r.faces[face].normal, r.faces[face].offset, incident, margin, !referenceIsA, out);
    return out.count > 0;
}

void EdgePatch(const HullView& a, const HullView& b, const EdgeAxis& edge, ContactPatch& out)
{
    const HullEdge& ea = a.edges[edge.a];
    const HullEdge& eb = b.edges[edge.b];
    float s, t;
    ClosestOnSegments(a.vertices[ea.a], a.vertices[ea.b], b.vertices[eb.a], b.vertices[eb.b], s, t);
    const Vec3 pa = glm::mix(a.vertices[ea.a], a.vertices[ea.b], s), pb = glm::mix(b.vertices[eb.a], b.vertices[eb.b], t);
    out.normal = edge.normal;
    out.count = 1;
    out.points[0] = { .5f * (pa + pb), edge.separation, 1u << 19 | uint32_t(edge.a) << 9 | uint32_t(edge.b) };
}

// Two boxes: the 15 axes directly, no walk over all edge pairs.
struct BoxAxis { float separation = -FLT_MAX; int index = -1; Vec3 normal { 0.f }; };
bool BoxAxes(const Vec3& ha, const Vec3& hb, const Vec3& d, const Mat3& r, float margin, BoxAxis& faceA, BoxAxis& faceB,
    BoxAxis& edge)
{
    // d: center of b, r: axes of b, both in the frame of a.
    Mat3 absolute;
    for (int i = 0; i < 3; ++i) absolute[i] = glm::abs(r[i]) + Vec3(1e-6f);
    for (int i = 0; i < 3; ++i)
    {
        const float extent = absolute[0][i] * hb.x + absolute[1][i] * hb.y + absolute[2][i] * hb.z;
        const float separation = std::abs(d[i]) - ha[i] - extent;
        if (separation > margin) return false;
        if (separation > faceA.separation)
        {
            faceA.separation = separation;
            faceA.index = i * 2 + (d[i] < 0.f ? 1 : 0);
        }
    }
    for (int i = 0; i < 3; ++i)
    {
        const float along = glm::dot(d, r[i]);
        const float separation = std::abs(along) - hb[i] - glm::dot(absolute[i], ha);
        if (separation > margin) return false;
        if (separation > faceB.separation)
        {
            faceB.separation = separation;
            faceB.index = i * 2 + (along > 0.f ? 1 : 0);   // the face of b that looks at a
        }
    }
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
        {
            const int i1 = (i + 1) % 3, i2 = (i + 2) % 3, j1 = (j + 1) % 3, j2 = (j + 2) % 3;
            // axis = unit(i) x r[j]
            Vec3 n(0.f);
            n[i1] = -r[j][i2];
            n[i2] = r[j][i1];
            const float length = std::sqrt(n[i1] * n[i1] + n[i2] * n[i2]);
            if (length < 1e-3f) continue;
            const float along = glm::dot(d, n);
            const float extent = ha[i1] * absolute[j][i2] + ha[i2] * absolute[j][i1] +
                hb[j1] * absolute[j2][i] + hb[j2] * absolute[j1][i];
            const float separation = (std::abs(along) - extent) / length;
            if (separation > margin) return false;
            if (separation > edge.separation)
            {
                edge.separation = separation;
                edge.index = i * 3 + j;
                edge.normal = n * ((along < 0.f ? -1.f : 1.f) / length);
            }
        }
    return true;
}

float AxisTolerance(float separation) { return 5e-4f + .05f * std::abs(separation); }

constexpr int MaximumPlaced = 256;
struct PlacedHull
{
    Vec3 vertices[MaximumPlaced];
    std::vector<HullFace> faces;
    std::vector<HullEdge> edges;
    HullView view;
    void Place(const HullView& hull, const Pose& pose, bool withEdges)
    {
        const Mat3 r = glm::mat3_cast(pose.q);
        const int count = std::min(hull.vertexCount, MaximumPlaced);
        for (int i = 0; i < count; ++i) vertices[i] = r * hull.vertices[i] + pose.p;
        faces.assign(hull.faces, hull.faces + hull.faceCount);
        for (HullFace& face : faces)
        {
            face.normal = r * face.normal;
            face.offset += glm::dot(face.normal, pose.p);
        }
        edges.clear();
        if (withEdges)
        {
            edges.assign(hull.edges, hull.edges + hull.edgeCount);
            for (HullEdge& edge : edges) { edge.normalA = r * edge.normalA; edge.normalB = r * edge.normalB; }
        }
        view = { vertices, faces.data(), hull.loops, edges.data(), count, hull.faceCount, int(edges.size()),
            r * hull.center + pose.p };
    }
};

// ---------------------------------------------------------------- round shapes

// The part of a shape's surface that looks along d, as corners of a polygon,
// a segment or a point; the plane when it is a polygon.
struct Feature
{
    Polygon polygon;
    Vec3 normal;
    float offset;
};
void FeatureAlong(const Proxy& proxy, const Vec3& d, Feature& out)
{
    const ConvexCore& core = *proxy.core;
    const Vec3 local = proxy.placed ? d : InverseRotate(proxy.pose.q, d);
    Polygon& polygon = out.polygon;
    switch (core.kind)
    {
    case ConvexCore::Kind::Point:
        polygon.count = 1;
        polygon.p[0] = local * core.radius;
        polygon.id[0] = 0;
        break;
    case ConvexCore::Kind::Segment:
    {
        const Vec3 offset = local * core.radius;
        if (core.halfHeight > 0.f && std::abs(local.y) < .25f)
        {
            polygon.count = 2;
            polygon.p[0] = offset - Vec3(0, core.halfHeight, 0);
            polygon.p[1] = offset + Vec3(0, core.halfHeight, 0);
            polygon.id[0] = 0;
            polygon.id[1] = 1;
        }
        else
        {
            polygon.count = 1;
            polygon.p[0] = offset + Vec3(0, local.y >= 0.f ? core.halfHeight : -core.halfHeight, 0);
            polygon.id[0] = local.y >= 0.f ? 1 : 0;
        }
        break;
    }
    case ConvexCore::Kind::Cylinder:
    {
        const float radius = core.coreRadius + core.radius, half = core.halfHeight + core.radius;
        const float side = std::sqrt(local.x * local.x + local.z * local.z);
        const float ux = side > 1e-6f ? local.x / side : 1.f, uz = side > 1e-6f ? local.z / side : 0.f;
        if (std::abs(local.y) > .7071f)
        {
            // The cap, with a corner exactly at its lowest point.
            constexpr int Corners = 16;
            const float up = local.y > 0.f ? 1.f : -1.f;
            polygon.count = Corners;
            for (int i = 0; i < Corners; ++i)
            {
                const float angle = -up * 6.28318531f * float(i) / Corners;   // counterclockwise from outside
                const float c = std::cos(angle), s = std::sin(angle);
                polygon.p[i] = { radius * (ux * c - uz * s), up * half, radius * (ux * s + uz * c) };
                polygon.id[i] = i;
            }
            out.normal = { 0.f, up, 0.f };
            out.offset = half;
        }
        else
        {
            polygon.count = 2;
            polygon.p[0] = { ux * radius, -half, uz * radius };
            polygon.p[1] = { ux * radius, half, uz * radius };
            polygon.id[0] = 0;
            polygon.id[1] = 1;
        }
        break;
    }
    case ConvexCore::Kind::Polytope:
    {
        const int face = FaceAlong(core.hull, local);
        FacePolygon(core.hull, face, polygon);
        out.normal = core.hull.faces[face].normal;
        out.offset = core.hull.faces[face].offset;
        break;
    }
    }
    if (proxy.placed) return;
    for (int i = 0; i < polygon.count; ++i) polygon.p[i] = Transform(proxy.pose, polygon.p[i]);
    if (polygon.count > 2)
    {
        out.normal = Rotate(proxy.pose.q, out.normal);
        out.offset += glm::dot(out.normal, proxy.pose.p);
    }
}

// From a normal and the witness points to a full patch.
void PatchFromNormal(const Proxy& a, const Proxy& b, const Vec3& normal, const Vec3& pointA, const Vec3& pointB,
    float margin, ContactPatch& out)
{
    static thread_local Feature fa, fb;
    FeatureAlong(a, normal, fa);
    FeatureAlong(b, -normal, fb);
    const float alignA = fa.polygon.count > 2 ? glm::dot(fa.normal, normal) : -1.f;
    const float alignB = fb.polygon.count > 2 ? -glm::dot(fb.normal, normal) : -1.f;
    out.count = 0;
    if (std::max(alignA, alignB) > .996f)
    {
        if (alignA >= alignB - 1e-3f) ClipToFace(fa.polygon, fa.normal, fa.offset, fb.polygon, margin, false, out);
        else ClipToFace(fb.polygon, fb.normal, fb.offset, fa.polygon, margin, true, out);
    }
    else if (fa.polygon.count == 2 && fb.polygon.count == 2)
    {
        // Two sides next to each other (capsules, cylinders).
        const Vec3 da = fa.polygon.p[1] - fa.polygon.p[0], db = fb.polygon.p[1] - fb.polygon.p[0];
        const float la = glm::length(da), lb = glm::length(db);
        if (std::abs(glm::dot(da, db)) > .996f * la * lb)
        {
            const Vec3 u = da / la;
            float lo = glm::dot(fb.polygon.p[0] - fa.polygon.p[0], u), hi = glm::dot(fb.polygon.p[1] - fa.polygon.p[0], u);
            const float at0 = lo, at1 = hi;
            if (lo > hi) std::swap(lo, hi);
            lo = std::max(lo, 0.f);
            hi = std::min(hi, la);
            if (hi - lo > 1e-4f * la)
            {
                out.normal = normal;
                for (float at : { lo, hi })
                {
                    const Vec3 pa = fa.polygon.p[0] + u * at;
                    const Vec3 pb = glm::mix(fb.polygon.p[0], fb.polygon.p[1], (at - at0) / (at1 - at0));
                    const float separation = glm::dot(pb - pa, normal);
                    if (separation <= margin)
                        out.points[out.count] = { .5f * (pa + pb), separation, uint32_t(at == lo ? 1 : 2) }, ++out.count;
                }
            }
        }
    }
    if (out.count) return;
    out.normal = normal;
    out.count = 1;
    out.points[0] = { .5f * (pointA + pointB), glm::dot(pointB - pointA, normal), 1u << 20 };
}

bool CollideByDistance(const Proxy& a, const Proxy& b, float margin, ContactPatch& out)
{
    const float radius = a.core->radius + b.core->radius;
    const float slack = a.core->roundedError + b.core->roundedError;
    Distance closest = ClosestPoints(a, b);
    if (closest.overlap || closest.distance < 1e-5f)
    {
        if (!Penetration(a, b, closest)) return false;
    }
    else if (closest.distance > radius + margin + slack) return false;
    const Vec3 pa = closest.a + closest.normal * a.core->radius, pb = closest.b - closest.normal * b.core->radius;
    PatchFromNormal(a, b, closest.normal, pa, pb, margin, out);
    // A cylinder's rim lies outside its rounded core: count what it reaches.
    if (slack > 0.f && out.count == 1 && out.points[0].id == 1u << 20)
    {
        static thread_local Feature feature;
        float reachA = glm::dot(pa, closest.normal), reachB = glm::dot(pb, closest.normal);
        for (const auto* proxy : { &a, &b })
        {
            if (proxy->core->kind != ConvexCore::Kind::Cylinder) continue;
            FeatureAlong(*proxy, proxy == &a ? closest.normal : -closest.normal, feature);
            for (int i = 0; i < feature.polygon.count; ++i)
            {
                const float reach = glm::dot(feature.polygon.p[i], closest.normal);
                if (proxy == &a) reachA = std::max(reachA, reach); else reachB = std::min(reachB, reach);
            }
        }
        out.points[0].separation = std::min(out.points[0].separation, reachB - reachA);
    }
    int kept = 0;
    for (int i = 0; i < out.count; ++i) if (out.points[i].separation <= margin) out.points[kept++] = out.points[i];
    out.count = kept;
    return kept > 0;
}

bool CollidePolytopes(const HullView& a, const HullView& b, float margin, ContactPatch& out, const Vec3* along = nullptr)
{
    const Vec3 against = along ? -*along : Vec3(0.f), *back = along ? &against : nullptr;
    const Axis faceA = FaceSeparation(a, b, margin, along);
    if (faceA.separation > margin) return false;
    const Axis faceB = FaceSeparation(b, a, margin, back);
    if (faceB.separation > margin) return false;
    if (a.edgeCount * b.edgeCount > 6000)
    {
        ConvexCore coreA, coreB;
        coreA.kind = coreB.kind = ConvexCore::Kind::Polytope;
        coreA.hull = a;
        coreB.hull = b;
        // The faces already tell most cases; ask for the exact normal only when they are far from flat.
        return CollideByDistance({ &coreA, {}, true }, { &coreB, {}, true }, margin, out);
    }
    const EdgeAxis edge = EdgeSeparation(a, b, margin, along);
    if (edge.separation > margin) return false;
    const float face = std::max(faceA.separation, faceB.separation);
    if (edge.a >= 0 && edge.separation > face + AxisTolerance(face)) { EdgePatch(a, b, edge, out); return true; }
    const bool useA = faceB.separation <= faceA.separation + AxisTolerance(faceA.separation);
    if (PatchFromFaces(a, b, useA, useA ? faceA.index : faceB.index, margin, out)) return true;
    if (PatchFromFaces(a, b, !useA, useA ? faceB.index : faceA.index, margin, out)) return true;
    if (edge.a >= 0) { EdgePatch(a, b, edge, out); return true; }
    return false;
}

bool CollideBoxes(const BoxShape& a, const BoxShape& b, const Pose& relative, float margin, ContactPatch& out)
{
    const Mat3 r = glm::mat3_cast(relative.q);
    BoxAxis faceA, faceB, edge;
    if (!BoxAxes(a.half, b.half, relative.p, r, margin, faceA, faceB, edge)) return false;
    static thread_local PlacedHull placed;
    placed.Place(b.Core().hull, relative, false);
    const HullView& ha = a.Core().hull;
    const HullView& hb = placed.view;
    const float face = std::max(faceA.separation, faceB.separation);
    const auto edgePatch = [&]
    {
        // The edges of the two directions farthest along the normal.
        const int i = edge.index / 3, j = edge.index % 3;
        const Vec3 n = edge.normal;
        Vec3 ca(0.f), cb = relative.p;
        for (int k = 0; k < 3; ++k)
        {
            if (k != i) ca[k] = n[k] > 0.f ? a.half[k] : -a.half[k];
            if (k != j) cb += r[k] * (glm::dot(r[k], n) > 0.f ? -b.half[k] : b.half[k]);
        }
        Vec3 da(0.f);
        da[i] = a.half[i];
        const Vec3 db = r[j] * b.half[j];
        float s, t;
        ClosestOnSegments(ca - da, ca + da, cb - db, cb + db, s, t);
        const Vec3 pa = ca + da * (2.f * s - 1.f), pb = cb + db * (2.f * t - 1.f);
        out.normal = n;
        out.count = 1;
        out.points[0] = { .5f * (pa + pb), edge.separation, 1u << 19 | uint32_t(edge.index) };
        return true;
    };
    if (edge.index >= 0 && edge.separation > face + AxisTolerance(face)) return edgePatch();
    const bool useA = faceB.separation <= faceA.separation + AxisTolerance(faceA.separation);
    if (PatchFromFaces(ha, hb, useA, useA ? faceA.index : faceB.index, margin, out)) return true;
    if (PatchFromFaces(ha, hb, !useA, useA ? faceB.index : faceA.index, margin, out)) return true;
    return edge.index >= 0 && edgePatch();
}

// ---------------------------------------------------------------- triangles

struct TriangleHull
{
    Vec3 v[3];
    HullFace faces[2];
    HullEdge edges[6];
    static constexpr uint16_t loops[6] = { 0, 1, 2, 2, 1, 0 };
    ConvexCore core;
    Vec3 normal;
    explicit TriangleHull(const Vec3 corners[3])
    {
        for (int i = 0; i < 3; ++i) v[i] = corners[i];
        normal = glm::normalize(glm::cross(v[1] - v[0], v[2] - v[0]));
        const float offset = glm::dot(normal, v[0]);
        faces[0] = { normal, offset, 0, 3 };
        faces[1] = { -normal, -offset, 3, 3 };
        for (int i = 0; i < 3; ++i)
        {
            const int next = (i + 1) % 3;
            const Vec3 side = glm::normalize(glm::cross(v[next] - v[i], normal));
            edges[i * 2] = { uint16_t(i), uint16_t(next), normal, side };
            edges[i * 2 + 1] = { uint16_t(i), uint16_t(next), side, -normal };
        }
        core.kind = ConvexCore::Kind::Polytope;
        core.hull = { v, faces, loops, edges, 3, 2, 6, (v[0] + v[1] + v[2]) / 3.f };
    }
};

// Where the triangle comes from, to ask for the ones around it.
struct Surrounding
{
    const TriangleMeshShape& mesh;
    uint32_t index;
    const Pose& pose;   // of the mesh
};

// Whether the triangle may push along a normal that is not its own: only
// from an edge or corner that stands out on that side.
bool EdgeStandsOut(const TriangleHull& triangle, const Vec3& towardShape, const Surrounding& around, bool front)
{
    const uint8_t active = around.mesh.ActiveEdges(around.index), bits = front ? active & 7 : active >> 3;
    if (bits == 0) return false;
    float reach[3], most = -FLT_MAX, size = 0.f;
    for (int i = 0; i < 3; ++i)
    {
        reach[i] = glm::dot(triangle.v[i], towardShape);
        most = std::max(most, reach[i]);
        size = std::max(size, LengthSquared(triangle.v[i] - triangle.v[(i + 1) % 3]));
    }
    const float tolerance = 1e-3f * std::sqrt(size);
    // Not where the surface goes on farther that way beyond the edge.
    const auto free = [&](int i)
    {
        if (!(bits >> i & 1)) return false;
        const Vec3* beyond = around.mesh.Across(around.index, i);
        return !beyond || glm::dot(Transform(around.pose, *beyond), towardShape) <= most + tolerance;
    };
    int touching = 0;
    for (int i = 0; i < 3; ++i) if (reach[i] > most - tolerance) touching |= 1 << i;
    for (int i = 0; i < 3; ++i)
    {
        const int ends = 1 << i | 1 << (i + 1) % 3;
        if (touching == ends) return free(i);                    // that edge
        if (touching == 1 << i) return free(i) || free((i + 2) % 3); // that corner
    }
    return (glm::dot(triangle.normal, towardShape) > 0.f) == front;
}

// The convex shape is first, in its own frame; the triangle second.
// front: the side of the triangle to push to.
bool CollideTriangle(const Shape& shape, const Vec3 corners[3], const Surrounding& around, bool front, float margin, ContactPatch& out)
{
    const ConvexCore& core = shape.Core();
    const TriangleHull triangle(corners);
    const Vec3 center = core.kind == ConvexCore::Kind::Polytope ? core.hull.center : Vec3(0.f);
    const float side = glm::dot(triangle.normal, center) - triangle.faces[0].offset;
    const Vec3 up = front ? triangle.normal : -triangle.normal;   // from the triangle to the shape
    const float planeOffset = front ? triangle.faces[0].offset : triangle.faces[1].offset;
    const Proxy placed { &triangle.core, {}, true }, own { &core, {}, true };
    const auto restOnFace = [&]
    {
        static thread_local Feature feature;
        static thread_local Polygon face;
        FeatureAlong(own, -up, feature);
        FacePolygon(triangle.core.hull, front ? 0 : 1, face);
        ClipToFace(face, up, planeOffset, feature.polygon, margin, true, out);
        // The deepest point may belong to another face than the one along the triangle.
        const Vec3 deepest = core.Support(-up) - up * (core.kind == ConvexCore::Kind::Polytope ? 0.f : core.radius);
        const float separation = glm::dot(up, deepest) - planeOffset;
        for (int i = 0; i < out.count; ++i) if (out.points[i].separation < separation + 1e-3f) return true;
        if (separation > margin || out.count == ContactPatch::Capacity) return out.count > 0;
        for (int i = 0; i < 3; ++i)
        {
            const Vec3 edge = corners[(i + 1) % 3] - corners[i];
            if (glm::dot(glm::cross(edge, triangle.normal), deepest - corners[i]) > 1e-4f * glm::length(edge)) return out.count > 0;
        }
        out.points[out.count++] = { deepest - up * (.5f * separation), separation, 1u << 20 };
        return true;
    };
    const bool sunk = front != (side >= 0.f);   // in past its middle: out the way it came
    if (sunk && core.kind != ConvexCore::Kind::Polytope) return restOnFace();

    if (core.kind == ConvexCore::Kind::Point || core.kind == ConvexCore::Kind::Segment)
    {
        const auto single = [&](const Vec3& on, uint32_t id) -> bool
        {
            Vec3 weights;
            const Vec3 closest = ClosestOnTriangle(on, corners[0], corners[1], corners[2], weights);
            const Vec3 d = on - closest;
            const float length = glm::length(d);
            if (length > core.radius + margin) return false;
            Vec3 toShape = length > 1e-6f ? d / length : up;
            const bool inFace = glm::dot(toShape, up) > .9999f;
            if (!inFace && !EdgeStandsOut(triangle, toShape, around, front)) toShape = up;
            const float separation = length - core.radius;
            out.normal = -toShape;
            out.points[out.count++] = { closest + toShape * (.5f * separation), separation, id };
            return true;
        };
        out.count = 0;
        if (core.kind == ConvexCore::Kind::Point || core.halfHeight <= 0.f) return single(Vec3(0.f), 0);
        const Vec3 p(0, -core.halfHeight, 0), q(0, core.halfHeight, 0);
        // Through the triangle: push out along its plane.
        const float dp = glm::dot(up, p) - planeOffset, dq = glm::dot(up, q) - planeOffset;
        if (dp * dq < 0.f)
        {
            const Vec3 through = glm::mix(p, q, dp / (dp - dq));
            Vec3 weights;
            const Vec3 closest = ClosestOnTriangle(through, corners[0], corners[1], corners[2], weights);
            if (LengthSquared(closest - through) < 1e-8f * (1.f + LengthSquared(through)))
            {
                const float deepest = std::min(dp, dq);
                const Vec3 end = dp < dq ? p : q;
                out.normal = -up;
                out.count = 1;
                const float separation = deepest - core.radius;
                out.points[0] = { end - up * (core.radius + .5f * separation), separation, dp < dq ? 0u : 1u };
                return true;
            }
        }
        // The closest pair: an end over the face, or the side against an edge.
        float best = FLT_MAX;
        Vec3 on(0.f);
        for (const Vec3& end : { p, q })
        {
            Vec3 weights;
            const float d = LengthSquared(end - ClosestOnTriangle(end, corners[0], corners[1], corners[2], weights));
            if (d < best) { best = d; on = end; }
        }
        for (int i = 0; i < 3; ++i)
        {
            float s, t;
            ClosestOnSegments(p, q, corners[i], corners[(i + 1) % 3], s, t);
            const Vec3 at = glm::mix(p, q, s);
            const float d = LengthSquared(at - glm::mix(corners[i], corners[(i + 1) % 3], t));
            if (d < best - 1e-9f) { best = d; on = at; }
        }
        if (!single(on, on.y < 0.f ? 0u : 1u)) return false;
        // Lying on the face: a second point keeps it from rocking.
        if (glm::dot(-out.normal, up) > .9999f && std::abs(up.y) < .25f)
        {
            static thread_local Polygon segment, face;
            segment.count = 2;
            segment.p[0] = p - up * core.radius;
            segment.p[1] = q - up * core.radius;
            segment.id[0] = 0;
            segment.id[1] = 1;
            FacePolygon(triangle.core.hull, front ? 0 : 1, face);
            ContactPatch lying;
            ClipToFace(face, up, planeOffset, segment, margin, true, lying);
            if (lying.count == 2) out = lying;
        }
        return true;
    }

    if (core.kind == ConvexCore::Kind::Polytope)
    {
        if (std::abs(side) > glm::length(shape.LocalBounds().Half()) * 2.f + margin) return false;
        const Vec3 down = -up;
        if (!CollidePolytopes(core.hull, triangle.core.hull, margin, out, &down)) return false;
    }
    else if (!CollideByDistance(own, placed, margin, out)) return false;
    const Vec3 toShape = -out.normal;
    if (glm::dot(toShape, up) > .9962f || EdgeStandsOut(triangle, toShape, around, front)) return true;
    // It caught on an edge inside a flat or hollow surface: rest on the face instead.
    const ContactPatch caught = out;
    if (restOnFace()) return true;
    out = caught;
    out.normal = -up;
    int kept = 0;
    for (int i = 0; i < out.count; ++i) if (out.points[i].separation <= 0.f) out.points[kept++] = out.points[i];
    out.count = kept;
    return kept > 0;
}

// ---------------------------------------------------------------- dispatch

bool CollideConvex(const Shape& a, const Shape& b, const Pose& relative, float margin, ContactPatch& out)
{
    const ShapeType ta = a.Type(), tb = b.Type();
    if (ta == ShapeType::Box && tb == ShapeType::Box)
        return CollideBoxes(static_cast<const BoxShape&>(a), static_cast<const BoxShape&>(b), relative, margin, out);
    const ConvexCore& ca = a.Core();
    const ConvexCore& cb = b.Core();
    if (ca.kind == ConvexCore::Kind::Polytope && cb.kind == ConvexCore::Kind::Polytope)
    {
        static thread_local PlacedHull placed;
        placed.Place(cb.hull, relative, true);
        return CollidePolytopes(ca.hull, placed.view, margin, out);
    }
    if (ca.kind <= ConvexCore::Kind::Segment && cb.kind <= ConvexCore::Kind::Segment)
    {
        const Vec3 ha(0, ca.halfHeight, 0), hb = Rotate(relative.q, Vec3(0, cb.halfHeight, 0));
        float s, t;
        ClosestOnSegments(-ha, ha, relative.p - hb, relative.p + hb, s, t);
        const Vec3 pa = ha * (2.f * s - 1.f), pb = relative.p + hb * (2.f * t - 1.f), d = pb - pa;
        const float length = glm::length(d), radius = ca.radius + cb.radius;
        if (length > radius + margin) return false;
        Vec3 n = length > 1e-6f ? d / length : Vec3(0, 1, 0);
        if (length <= 1e-6f)
        {
            const Vec3 across = glm::cross(ha, hb);
            if (LengthSquared(across) > 1e-12f) n = glm::normalize(across);
            else if (ca.halfHeight > 0.f || cb.halfHeight > 0.f) n = AnyPerpendicular(ca.halfHeight > 0.f ? Vec3(0, 1, 0) : glm::normalize(hb));
        }
        if (ca.halfHeight > 0.f && cb.halfHeight > 0.f)
        {
            PatchFromNormal({ &ca, {} }, { &cb, relative }, n, pa + n * ca.radius, pb - n * cb.radius, margin, out);
            return out.count > 0;
        }
        out.normal = n;
        out.count = 1;
        out.points[0] = { .5f * (pa + n * ca.radius + pb - n * cb.radius), length - radius, 0 };
        return true;
    }
    if (ta == ShapeType::Box && tb == ShapeType::Sphere)
    {
        const Vec3 half = static_cast<const BoxShape&>(a).half, on = glm::clamp(relative.p, -half, half), d = relative.p - on;
        const float squared = LengthSquared(d);
        if (squared > (cb.radius + margin) * (cb.radius + margin)) return false;
        float separation;
        Vec3 surface = on;
        if (squared > 1e-12f)
        {
            const float length = std::sqrt(squared);
            out.normal = d / length;
            separation = length - cb.radius;
        }
        else
        {
            const Vec3 room = half - glm::abs(relative.p);
            const int axis = room.x <= room.y && room.x <= room.z ? 0 : room.y <= room.z ? 1 : 2;
            out.normal = Vec3(0.f);
            out.normal[axis] = relative.p[axis] < 0.f ? -1.f : 1.f;
            separation = -room[axis] - cb.radius;
            surface[axis] = out.normal[axis] * half[axis];
        }
        out.count = 1;
        out.points[0] = { surface + out.normal * (.5f * separation), separation, 0 };
        return true;
    }
    return CollideByDistance({ &ca, {} }, { &cb, relative }, margin, out);
}

struct Collector
{
    ContactPatches& out;
    float margin;
    const Vec3* before;
    int beforeCount;

    // A triangle near the convex shape, in the frame of that.
    struct Near
    {
        uint32_t triangle, surface;
        Vec3 corner[3];
        Vec3 normal;     // turned as the first triangle of the surface is
        float height;    // of the middle of the shape above its plane
        bool flipped;
    };
    // One surface: where the middle of the shape is, by the point nearest to it.
    struct Beside
    {
        uint32_t surface;
        float distance2 = FLT_MAX;
        Vec3 normal { 0.f };
        float height = 0.f;
        bool border = false;           // nearest to where the surface ends: no telling
        bool front = true, sunk = false;
    };

    // Which way the shape was pushed in the last step: 1 to the side the
    // normal points to, -1 to the other, 0 neither.
    int PushedBefore(const Vec3& normal, bool swapped) const
    {
        float front = 0.f, back = 0.f;
        for (int i = 0; i < beforeCount; ++i)
        {
            const float along = swapped ? glm::dot(before[i], normal) : -glm::dot(before[i], normal);
            front = std::max(front, along);
            back = std::max(back, -along);
        }
        return std::max(front, back) < .5f || std::abs(front - back) < .25f ? 0 : front > back ? 1 : -1;
    }
    void OnMesh(const Shape& shape, const Pose& pose, const TriangleMeshShape& mesh, const Pose& poseMesh, uint32_t key, bool swapped)
    {
        static thread_local ContactPatch patch;
        static thread_local std::vector<Near> close;
        static thread_local std::vector<Beside> surfaces;
        close.clear();
        surfaces.clear();
        const Pose relative = Relative(pose, poseMesh);
        const Aabb own = shape.LocalBounds().Grown(margin);
        const ConvexCore& core = shape.Core();
        const bool polytope = core.kind == ConvexCore::Kind::Polytope;
        const Vec3 middle = polytope ? core.hull.center : Vec3(0.f);
        mesh.Query(shape.Bounds(Relative(poseMesh, pose)).Grown(margin), [&](uint32_t triangle)
        {
            Near one;
            mesh.Triangle(triangle, one.corner);
            Aabb box;
            for (Vec3& p : one.corner) { p = Transform(relative, p); box.Add(p); }
            if (!own.Overlaps(box)) return;
            one.triangle = triangle;
            one.surface = mesh.Surface(triangle);
            one.flipped = mesh.Flipped(triangle);
            one.normal = glm::normalize(glm::cross(one.corner[1] - one.corner[0], one.corner[2] - one.corner[0]));
            if (one.flipped) one.normal = -one.normal;
            one.height = glm::dot(one.normal, middle - one.corner[0]);
            close.push_back(one);

            Beside* beside = nullptr;
            for (size_t i = surfaces.size(); i-- > 0 && !beside;) if (surfaces[i].surface == one.surface) beside = &surfaces[i];
            if (!beside) { surfaces.emplace_back(); surfaces.back().surface = one.surface; beside = &surfaces.back(); }
            Vec3 weights;
            const float distance2 = LengthSquared(middle - ClosestOnTriangle(middle, one.corner[0], one.corner[1], one.corner[2], weights));
            // At an edge or corner several are as near: the one seen most from above or below tells the side.
            const float even = 1e-4f * std::min(distance2, beside->distance2) + 1e-10f;
            if (distance2 > beside->distance2 + even) return;
            if (distance2 > beside->distance2 - even && std::abs(one.height) <= std::abs(beside->height)) return;
            beside->distance2 = distance2;
            beside->normal = one.normal;
            beside->height = one.height;
            beside->border = false;
            for (int i = 0; i < 3; ++i) beside->border |= weights[(i + 2) % 3] <= 0.f && !mesh.Across(triangle, i);
        });
        // How far the shape reaches from its middle against a direction.
        const auto reach = [&](const Vec3& up) { return glm::dot(middle - core.Support(-up), up) + (polytope ? 0.f : core.radius); };
        for (Beside& beside : surfaces)
        {
            beside.front = beside.height >= 0.f;
            const int pushed = beforeCount ? PushedBefore(Rotate(pose.q, beside.normal), swapped) : 0;
            if (!pushed || pushed > 0 == beside.front) continue;
            // Its middle has sunk in; it still belongs where it was unless all of it is through.
            const float depth = reach(pushed > 0 ? beside.normal : -beside.normal);
            if (beside.distance2 < depth * depth) { beside.front = !beside.front; beside.sunk = true; beside.border = false; }
        }
        size_t last = 0;
        for (const Near& one : close)
        {
            while (surfaces[last].surface != one.surface) last = last + 1 < surfaces.size() ? last + 1 : 0;
            const Beside& beside = surfaces[last];
            bool front = one.height >= 0.f;
            if (!beside.border && front != beside.front)
            {
                // Past a ridge the middle comes behind the plane of the next
                // triangle without being below the surface. What the shape
                // touches there it reaches through nearer triangles: they push.
                if (!beside.sunk || std::abs(one.height) > reach(beside.front ? one.normal : -one.normal)) continue;
                front = beside.front;
            }
            if (CollideTriangle(shape, one.corner, { mesh, one.triangle, relative }, front != one.flipped, margin, patch))
                Emit(patch, pose, swapped, key * 31u + one.triangle * 7919u);
        }
    }

    void Emit(ContactPatch& patch, const Pose& frame, bool swapped, uint32_t key)
    {
        patch.normal = Rotate(frame.q, swapped ? -patch.normal : patch.normal);
        for (int i = 0; i < patch.count; ++i)
        {
            patch.points[i].point = Transform(frame, patch.points[i].point);
            patch.points[i].id = patch.points[i].id * 2654435761u ^ key;
        }
        out.Add(patch);
    }
    void Pair(const Shape& a, const Pose& poseA, const Shape& b, const Pose& poseB, uint32_t key, bool swapped)
    {
        if (a.Type() == ShapeType::Compound)
        {
            const auto& compound = static_cast<const CompoundShape&>(a);
            compound.Query(b.Bounds(Relative(poseA, poseB)).Grown(margin), [&](uint32_t child)
            {
                const auto& part = compound.Children()[child];
                Pair(*part.shape, Multiply(poseA, part.pose), b, poseB, key * 31u + child + 1u, swapped);
            });
            return;
        }
        if (b.Type() == ShapeType::Compound || (b.Type() != ShapeType::TriangleMesh && a.Type() == ShapeType::TriangleMesh))
            return Pair(b, poseB, a, poseA, key * 17u + 3u, !swapped);
        static thread_local ContactPatch patch;
        const Pose relative = Relative(poseA, poseB);
        if (b.Type() == ShapeType::TriangleMesh)
        {
            if (a.Type() == ShapeType::TriangleMesh) return;   // surfaces have no inside: nothing to push out
            OnMesh(a, poseA, static_cast<const TriangleMeshShape&>(b), poseB, key, swapped);
            return;
        }
        if (CollideConvex(a, b, relative, margin, patch)) Emit(patch, poseA, swapped, key);
    }
};
}

Vec3 ClosestOnTriangle(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c, Vec3& w)
{
    const Vec3 ab = b - a, ac = c - a, ap = p - a;
    const float d1 = glm::dot(ab, ap), d2 = glm::dot(ac, ap);
    if (d1 <= 0.f && d2 <= 0.f) { w = { 1, 0, 0 }; return a; }
    const Vec3 bp = p - b;
    const float d3 = glm::dot(ab, bp), d4 = glm::dot(ac, bp);
    if (d3 >= 0.f && d4 <= d3) { w = { 0, 1, 0 }; return b; }
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.f && d1 >= 0.f && d3 <= 0.f)
    {
        const float t = d1 / std::max(d1 - d3, FLT_MIN);
        w = { 1.f - t, t, 0 };
        return a + ab * t;
    }
    const Vec3 cp = p - c;
    const float d5 = glm::dot(ab, cp), d6 = glm::dot(ac, cp);
    if (d6 >= 0.f && d5 <= d6) { w = { 0, 0, 1 }; return c; }
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.f && d2 >= 0.f && d6 <= 0.f)
    {
        const float t = d2 / std::max(d2 - d6, FLT_MIN);
        w = { 1.f - t, 0, t };
        return a + ac * t;
    }
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0.f && d4 - d3 >= 0.f && d5 - d6 >= 0.f)
    {
        const float t = (d4 - d3) / std::max((d4 - d3) + (d5 - d6), FLT_MIN);
        w = { 0, 1.f - t, t };
        return b + (c - b) * t;
    }
    // Over the face: through the plane, which stays exact on large triangles.
    const float sum = va + vb + vc;
    w = { va / sum, vb / sum, vc / sum };
    const Vec3 n = glm::cross(ab, ac);
    return p - n * (glm::dot(ap, n) / glm::dot(n, n));
}

void ContactPatch::Reduce()
{
    if (count <= 4) return;
    Vec3 middle(0.f);
    float deepest = FLT_MAX;
    for (int i = 0; i < count; ++i) { middle += points[i].point; deepest = std::min(deepest, points[i].separation); }
    middle /= float(count);
    // First: among the deepest (within a hair) the one farthest out.
    int first = 0;
    float best = -1.f;
    for (int i = 0; i < count; ++i)
        if (points[i].separation <= deepest + 5e-4f)
            if (const float d = LengthSquared(points[i].point - middle); d > best) { best = d; first = i; }
    const Vec3 a = points[first].point;
    int second = -1;
    best = -1.f;
    for (int i = 0; i < count; ++i)
        if (const float d = LengthSquared(points[i].point - a); i != first && d > best) { best = d; second = i; }
    const Vec3 side = glm::cross(normal, points[second].point - a);
    int third = -1, fourth = -1;
    float most = 0.f, least = 0.f;
    const float tolerance = 1e-6f * LengthSquared(points[second].point - a);
    for (int i = 0; i < count; ++i)
    {
        if (i == first || i == second) continue;
        const float d = glm::dot(side, points[i].point - a);
        if (d > most + tolerance) { most = d; third = i; }
        if (d < least - tolerance) { least = d; fourth = i; }
    }
    ContactPoint kept[4];
    int size = 0;
    for (int index : { first, second, third, fourth }) if (index >= 0) kept[size++] = points[index];
    std::copy(kept, kept + size, points);
    count = size;
}

void ContactPatches::Add(const ContactPatch& patch)
{
    if (patch.count == 0) return;
    for (int i = 0; i < m_count; ++i)
    {
        ContactPatch& existing = m_patches[i];
        if (glm::dot(existing.normal, patch.normal) < .9995f) continue;
        for (int p = 0; p < patch.count; ++p)
        {
            if (existing.count == ContactPatch::Capacity) existing.Reduce();
            existing.points[existing.count++] = patch.points[p];
        }
        return;
    }
    if (m_count == Maximum)
    {
        // Full: replace the shallowest patch when this one is deeper.
        const auto depth = [](const ContactPatch& p)
        {
            float least = FLT_MAX;
            for (int i = 0; i < p.count; ++i) least = std::min(least, p.points[i].separation);
            return least;
        };
        int shallow = 0;
        for (int i = 1; i < m_count; ++i) if (depth(m_patches[i]) > depth(m_patches[shallow])) shallow = i;
        if (depth(patch) < depth(m_patches[shallow])) m_patches[shallow] = patch;
        return;
    }
    if (m_count == int(m_patches.size())) m_patches.emplace_back();
    ContactPatch& added = m_patches[m_count++];
    added.normal = patch.normal;
    added.count = patch.count;
    std::copy(patch.points, patch.points + patch.count, added.points);
}
void ContactPatches::Finish()
{
    for (int i = 0; i < m_count; ++i) m_patches[i].Reduce();
}

void Collide(const Shape& a, const Pose& poseA, const Shape& b, const Pose& poseB, float margin, ContactPatches& out,
    const Vec3* before, int beforeCount)
{
    out.Clear();
    Collector { out, margin, before, beforeCount }.Pair(a, poseA, b, poseB, 0u, false);
    out.Finish();
}

// ---------------------------------------------------------------- casts

namespace
{
bool RaySphere(const Vec3& from, const Vec3& delta, float radius, float& t)
{
    const float a = glm::dot(delta, delta), b = glm::dot(from, delta), c = glm::dot(from, from) - radius * radius;
    if (c <= 0.f || b >= 0.f) return false;
    // The point of closest approach keeps the digits a far start would lose.
    const Vec3 nearest = from - delta * (b / a);
    const float inside = radius * radius - glm::dot(nearest, nearest);
    if (inside < 0.f) return false;
    t = -b / a - std::sqrt(inside / a);
    return t >= 0.f && t <= 1.f;
}
void RayConvex(const Shape& shape, const Vec3& from, const Vec3& delta, const Pose& pose, std::vector<CastHit>& hits)
{
    float t = FLT_MAX;
    Vec3 normal(0.f);
    const auto emit = [&]
    {
        const Vec3 local = from + delta * t;
        hits.push_back({ t, Transform(pose, local), Rotate(pose.q, glm::normalize(normal)) });
    };
    switch (shape.Type())
    {
    case ShapeType::Sphere:
        if (!RaySphere(from, delta, shape.Core().radius, t)) return;
        normal = from + delta * t;
        return emit();
    case ShapeType::Capsule:
    case ShapeType::Cylinder:
    {
        const bool capsule = shape.Type() == ShapeType::Capsule;
        const float radius = shape.LocalBounds().hi.x;
        const float half = capsule ? shape.Core().halfHeight : shape.LocalBounds().hi.y;
        const float a = delta.x * delta.x + delta.z * delta.z, b = from.x * delta.x + from.z * delta.z;
        const float c = from.x * from.x + from.z * from.z - radius * radius;
        if (capsule)
        {
            const float end = std::clamp(from.y, -half, half);
            if (LengthSquared(from - Vec3(0, end, 0)) <= radius * radius) return;
            for (float y : { -half, half })
                if (float hit; RaySphere(from - Vec3(0, y, 0), delta, radius, hit) && hit < t)
                { t = hit; normal = from + delta * hit - Vec3(0, y, 0); }
        }
        else
        {
            if (c <= 0.f && std::abs(from.y) <= half) return;
            if (delta.y != 0.f)
            {
                const float hit = ((delta.y > 0.f ? -half : half) - from.y) / delta.y;
                const Vec3 at = from + delta * hit;
                if (hit >= 0.f && hit <= 1.f && at.x * at.x + at.z * at.z <= radius * radius)
                { t = hit; normal = { 0.f, delta.y > 0.f ? -1.f : 1.f, 0.f }; }
            }
        }
        if (a > 0.f && c > 0.f && b < 0.f)
        {
            const Vec3 nearest = from - delta * (b / a);
            const float inside = radius * radius - nearest.x * nearest.x - nearest.z * nearest.z;
            if (inside >= 0.f)
            {
                const float hit = -b / a - std::sqrt(inside / a);
                const Vec3 at = from + delta * hit;
                if (hit >= 0.f && hit <= 1.f && hit < t && std::abs(at.y) <= half) { t = hit; normal = { at.x, 0.f, at.z }; }
            }
        }
        if (t <= 1.f) emit();
        return;
    }
    default:
    {
        const HullView& hull = shape.Core().hull;
        float enter = -FLT_MAX, leave = 1.f;
        int face = -1;
        for (int i = 0; i < hull.faceCount; ++i)
        {
            const float speed = glm::dot(hull.faces[i].normal, delta);
            const float distance = hull.faces[i].offset - glm::dot(hull.faces[i].normal, from);
            if (speed == 0.f) { if (distance < 0.f) return; continue; }
            const float hit = distance / speed;
            if (speed < 0.f) { if (hit > enter) { enter = hit; face = i; } }
            else leave = std::min(leave, hit);
            if (enter > leave) return;
        }
        if (face < 0 || enter < 0.f) return;
        if (hull.faceCount == 2)
        {
            // A flat polygon has no side planes: check its outline.
            const HullFace& f = hull.faces[face];
            const Vec3 at = from + delta * enter;
            for (int i = 0; i < f.count; ++i)
            {
                const Vec3& p = hull.vertices[hull.loops[f.first + i]];
                const Vec3& q = hull.vertices[hull.loops[f.first + (i + 1) % f.count]];
                if (glm::dot(glm::cross(q - p, f.normal), at - p) > 0.f) return;
            }
        }
        t = enter;
        normal = hull.faces[face].normal;
        emit();
    }
    }
}

// Distance between a convex shape and a target for the casts, along with the way out.
bool Separation(const Proxy& moving, const Proxy& target, float& distance, Vec3& toMoving, Vec3& point)
{
    Distance closest = ClosestPoints(target, moving);
    const float radius = moving.core->radius + target.core->radius;
    if ((closest.overlap || closest.distance < 1e-6f) && !Penetration(target, moving, closest)) return false;
    distance = closest.distance - radius;
    toMoving = closest.normal;
    point = closest.a + closest.normal * target.core->radius;
    return true;
}
// The rim of a cylinder is rounded for contacts, not for casts.
ConvexCore Exact(const Shape& shape)
{
    ConvexCore core = shape.Core();
    if (core.kind != ConvexCore::Kind::Cylinder) return core;
    core.coreRadius += core.radius;
    core.halfHeight += core.radius;
    core.radius = core.roundedError = 0.f;
    return core;
}
void CastConvex(const Proxy& moving, const Vec3& delta, const Proxy& target, const Pose& frame, float allowed,
    std::vector<CastHit>& hits)
{
    const float length = glm::length(delta);
    if (!(length > 0.f)) return;
    const float tolerance = std::max(1e-4f, 1e-6f * length);
    Proxy at = moving;
    float t = 0.f, distance = 0.f;
    Vec3 normal(0.f), point(0.f);
    for (int iteration = 0; iteration < 40; ++iteration)
    {
        at.pose.p = moving.pose.p + delta * t;
        if (!Separation(at, target, distance, normal, point)) return;
        const float approach = -glm::dot(delta, normal);
        if (approach <= 1e-6f * length) return;   // moving along or away
        if (distance <= tolerance - (t == 0.f ? allowed : 0.f))
        {
            hits.push_back({ t, Transform(frame, point), Rotate(frame.q, normal) });
            return;
        }
        if (t == 0.f && distance <= tolerance) return;   // already as deep as allowed
        t += std::max(distance - .5f * tolerance, .25f * tolerance) / approach;
        if (t > 1.f) return;
    }
}
}

void RayCast(const Shape& shape, const Pose& pose, const Vec3& from, const Vec3& delta, std::vector<CastHit>& hits)
{
    const Vec3 start = InverseTransform(pose, from), along = InverseRotate(pose.q, delta);
    if (shape.IsConvex()) return RayConvex(shape, start, along, pose, hits);
    if (shape.Type() == ShapeType::Compound)
    {
        const auto& compound = static_cast<const CompoundShape&>(shape);
        Aabb box;
        box.Add(start);
        box.Add(start + along);
        const Vec3 inverse = SafeInverse(along);
        compound.Query(box, [&](uint32_t child)
        {
            const auto& part = compound.Children()[child];
            if (!SegmentHitsBox(start, inverse, 1.f, part.shape->Bounds(part.pose).Grown(1e-4f))) return;
            RayCast(*part.shape, Multiply(pose, part.pose), from, delta, hits);
        });
        return;
    }
    const auto& mesh = static_cast<const TriangleMeshShape&>(shape);
    mesh.QuerySegment(start, along, 0.f, [&](uint32_t triangle)
    {
        Vec3 c[3];
        mesh.Triangle(triangle, c);
        const Vec3 n = glm::cross(c[1] - c[0], c[2] - c[0]);
        const float speed = glm::dot(n, along), distance = glm::dot(n, c[0] - start);
        if (speed == 0.f) return;
        const float t = distance / speed;
        if (!(t >= 0.f && t <= 1.f)) return;
        const Vec3 at = start + along * t;
        const float least = -1e-5f * glm::dot(n, n);
        for (int i = 0; i < 3; ++i)
            if (glm::dot(glm::cross(c[(i + 1) % 3] - c[i], at - c[i]), n) < least) return;
        hits.push_back({ t, Transform(pose, at), Rotate(pose.q, glm::normalize(speed < 0.f ? n : -n)) });
    });
}

void ShapeCast(const Shape& moving, const Pose& start, const Vec3& delta, const Shape& target, const Pose& pose,
    std::vector<CastHit>& hits, float allowed)
{
    if (moving.Type() == ShapeType::Compound)
    {
        for (const auto& child : static_cast<const CompoundShape&>(moving).Children())
            ShapeCast(*child.shape, Multiply(start, child.pose), delta, target, pose, hits, allowed);
        return;
    }
    if (!moving.IsConvex()) return;
    const Pose relative = Relative(pose, start);
    const Vec3 along = InverseRotate(pose.q, delta);
    Aabb swept = moving.Bounds(relative);
    const Aabb begin = swept;
    swept.Add(Aabb { begin.lo + along, begin.hi + along });
    if (target.Type() == ShapeType::Compound)
    {
        const auto& compound = static_cast<const CompoundShape&>(target);
        compound.Query(swept.Grown(1e-3f), [&](uint32_t child)
        {
            const auto& part = compound.Children()[child];
            ShapeCast(moving, start, delta, *part.shape, Multiply(pose, part.pose), hits, allowed);
        });
        return;
    }
    if (target.IsConvex())
    {
        if (!swept.Overlaps(target.LocalBounds().Grown(1e-3f))) return;
        const ConvexCore own = Exact(moving), other = Exact(target);
        return CastConvex({ &own, relative }, along, { &other, {} }, pose, allowed, hits);
    }
    const auto& mesh = static_cast<const TriangleMeshShape&>(target);
    const float reach = glm::length(begin.Half());
    const ConvexCore own = Exact(moving);
    mesh.QuerySegment(begin.Center(), along, reach, [&](uint32_t triangle)
    {
        Vec3 corner[3];
        mesh.Triangle(triangle, corner);
        Aabb box;
        for (const Vec3& p : corner) box.Add(p);
        if (!swept.Grown(1e-3f).Overlaps(box)) return;
        const TriangleHull hull(corner);
        CastConvex({ &own, relative }, along, { &hull.core, {}, true }, pose, allowed, hits);
    });
}

bool ClosestSurface(const Shape& shape, const Pose& pose, const Vec3& worldPoint, float within, SurfacePoint& out)
{
    const Vec3 p = InverseTransform(pose, worldPoint);
    const auto finish = [&](float distance, const Vec3& on, const Vec3& normal)
    {
        if (distance > within) return false;
        out = { distance, Transform(pose, on), Rotate(pose.q, normal) };
        return true;
    };
    switch (shape.Type())
    {
    case ShapeType::Sphere:
    case ShapeType::Capsule:
    {
        const ConvexCore& core = shape.Core();
        const Vec3 on(0, std::clamp(p.y, -core.halfHeight, core.halfHeight), 0), d = p - on;
        const float length = glm::length(d);
        const Vec3 n = length > 1e-7f ? d / length : Vec3(1, 0, 0);
        return finish(length - core.radius, on + n * core.radius, n);
    }
    case ShapeType::Box:
    {
        const Vec3 half = static_cast<const BoxShape&>(shape).half, on = glm::clamp(p, -half, half), d = p - on;
        const float squared = LengthSquared(d);
        if (squared > 1e-14f) { const float length = std::sqrt(squared); return finish(length, on, d / length); }
        const Vec3 room = half - glm::abs(p);
        const int axis = room.x <= room.y && room.x <= room.z ? 0 : room.y <= room.z ? 1 : 2;
        Vec3 n(0.f), surface = p;
        n[axis] = p[axis] < 0.f ? -1.f : 1.f;
        surface[axis] = n[axis] * half[axis];
        return finish(-room[axis], surface, n);
    }
    case ShapeType::Cylinder:
    {
        const auto& cylinder = static_cast<const CylinderShape&>(shape);
        const float side = std::sqrt(p.x * p.x + p.z * p.z);
        const Vec3 u = side > 1e-7f ? Vec3(p.x / side, 0, p.z / side) : Vec3(1, 0, 0);
        const float dr = side - cylinder.radius, dy = std::abs(p.y) - cylinder.halfHeight, up = p.y < 0.f ? -1.f : 1.f;
        if (dr <= 0.f && dy <= 0.f)
            return dr > dy ? finish(dr, { u.x * cylinder.radius, p.y, u.z * cylinder.radius }, u)
                           : finish(dy, { p.x, up * cylinder.halfHeight, p.z }, { 0, up, 0 });
        const Vec3 on = u * std::min(side, cylinder.radius) + Vec3(0, std::clamp(p.y, -cylinder.halfHeight, cylinder.halfHeight), 0);
        const float length = glm::length(p - on);
        return finish(length, on, length > 1e-7f ? (p - on) / length : (dr > dy ? u : Vec3(0, up, 0)));
    }
    case ShapeType::Hull:
    {
        const HullView& hull = shape.Core().hull;
        float most = -FLT_MAX;
        int face = 0;
        for (int i = 0; i < hull.faceCount; ++i)
            if (const float d = glm::dot(hull.faces[i].normal, p) - hull.faces[i].offset; d > most) { most = d; face = i; }
        if (most > within) return false;
        if (most <= 0.f && hull.faceCount > 2) return finish(most, p - hull.faces[face].normal * most, hull.faces[face].normal);
        ConvexCore point;
        Pose at;
        at.p = p;
        const Distance closest = ClosestPoints({ &shape.Core(), {} }, { &point, at });
        if (closest.overlap || closest.distance < 1e-6f)
            return finish(most, p - hull.faces[face].normal * most, hull.faces[face].normal);
        return finish(closest.distance, closest.a, closest.normal);
    }
    case ShapeType::TriangleMesh:
    {
        const auto& mesh = static_cast<const TriangleMeshShape&>(shape);
        float best = within * within;
        bool found = false;
        Vec3 on(0.f), normal(0.f);
        mesh.Query({ p - Vec3(within), p + Vec3(within) }, [&](uint32_t triangle)
        {
            Vec3 c[3], weights;
            mesh.Triangle(triangle, c);
            const Vec3 closest = ClosestOnTriangle(p, c[0], c[1], c[2], weights);
            if (const float d = LengthSquared(p - closest); d < best || (!found && d <= best))
            {
                best = d;
                on = closest;
                normal = glm::normalize(glm::cross(c[1] - c[0], c[2] - c[0]));
                found = true;
            }
        });
        if (!found) return false;
        const float distance = std::sqrt(best);
        if (glm::dot(normal, p - on) < 0.f) normal = -normal;
        return finish(distance, on, distance > 1e-5f ? (p - on) / distance : normal);
    }
    case ShapeType::Compound:
    {
        const auto& compound = static_cast<const CompoundShape&>(shape);
        bool found = false;
        compound.Query({ p - Vec3(within), p + Vec3(within) }, [&](uint32_t child)
        {
            SurfacePoint candidate;
            const auto& part = compound.Children()[child];
            if (ClosestSurface(*part.shape, Multiply(pose, part.pose), worldPoint, within, candidate) &&
                (!found || candidate.distance < out.distance))
            { out = candidate; found = true; }
        });
        return found;
    }
    }
    return false;
}

bool TouchTriangle(const Shape& convex, const Pose& pose, const Vec3 triangle[3], float within, TriangleTouch& out)
{
    Vec3 corner[3];
    for (int i = 0; i < 3; ++i) corner[i] = InverseTransform(pose, triangle[i]);
    if (LengthSquared(glm::cross(corner[1] - corner[0], corner[2] - corner[0])) < 1e-16f) return false;
    const ConvexCore& core = convex.Core();
    const Vec3 middle = core.kind == ConvexCore::Kind::Polytope ? core.hull.center : Vec3(0.f);
    const Vec3 nearest = ClosestOnTriangle(middle, corner[0], corner[1], corner[2], out.weights);
    const float away = glm::distance(nearest, middle);
    if (core.kind == ConvexCore::Kind::Point && away > 1e-6f)
    {
        out.separation = away - core.radius;
        if (out.separation > within) return false;
        const Vec3 normal = nearest / away;
        out.normal = Rotate(pose.q, normal);
        out.point = Transform(pose, normal * core.radius);
        return true;
    }
    const Aabb& bounds = convex.LocalBounds();
    if (away - glm::length(glm::max(glm::abs(bounds.lo - middle), glm::abs(bounds.hi - middle))) > within) return false;
    const TriangleHull hull(corner);
    const Proxy own { &core, {}, true }, other { &hull.core, {}, true };
    Distance closest = ClosestPoints(own, other);
    if ((closest.overlap || closest.distance < 1e-6f) && !Penetration(own, other, closest)) return false;
    const float separation = closest.distance - convex.Core().radius;
    if (separation > within) return false;
    out.separation = separation;
    out.normal = Rotate(pose.q, closest.normal);
    out.point = Transform(pose, closest.a + closest.normal * convex.Core().radius);
    ClosestOnTriangle(closest.b, corner[0], corner[1], corner[2], out.weights);
    return true;
}
}
