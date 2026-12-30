#include "Core/Model/Animation/BoneRigSurface.h"
#include "Core/Serialization/Json.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>

// Finds places on a mesh as Blender's Shrinkwrap does: the nearest one, the one whose smooth normal
// points at a place, or the first along a line.
namespace Engine::Model
{
using glm::dmat3;
using glm::dmat4;
using glm::dvec2;
using glm::dvec3;
using Engine::Serialization::JsonValue;
namespace
{
constexpr double Far = 1e300, Pi = 3.14159265358979323846;
constexpr int LeafSize = 4;

dvec3 Unit(const dvec3& v)
{
    const double length = glm::length(v);
    return length > 1e-30 ? v / length : dvec3(0.);
}
dvec3 Shares(const dvec3 (&corner)[3], const dvec3& at)
{
    const dvec3 a = corner[1] - corner[0], b = corner[2] - corner[0], p = at - corner[0];
    const double aa = glm::dot(a, a), ab = glm::dot(a, b), bb = glm::dot(b, b), pa = glm::dot(p, a), pb = glm::dot(p, b);
    const double size = aa * bb - ab * ab;
    if (std::abs(size) < 1e-60) return dvec3(1. / 3.);
    const double second = (bb * pa - ab * pb) / size, third = (aa * pb - ab * pa) / size;
    return { 1. - second - third, second, third };
}
dvec3 NearestOn(const dvec3 (&corner)[3], const dvec3& point)
{
    const dvec3 ab = corner[1] - corner[0], ac = corner[2] - corner[0], ap = point - corner[0];
    const double d1 = glm::dot(ab, ap), d2 = glm::dot(ac, ap);
    if (d1 <= 0. && d2 <= 0.) return corner[0];
    const dvec3 bp = point - corner[1];
    const double d3 = glm::dot(ab, bp), d4 = glm::dot(ac, bp);
    if (d3 >= 0. && d4 <= d3) return corner[1];
    const double c = d1 * d4 - d3 * d2;
    if (c <= 0. && d1 >= 0. && d3 <= 0.) return corner[0] + ab * (d1 / (d1 - d3));
    const dvec3 cp = point - corner[2];
    const double d5 = glm::dot(ab, cp), d6 = glm::dot(ac, cp);
    if (d6 >= 0. && d5 <= d6) return corner[2];
    const double b = d5 * d2 - d1 * d6;
    if (b <= 0. && d2 >= 0. && d6 <= 0.) return corner[0] + ac * (d2 / (d2 - d6));
    const double a = d3 * d6 - d5 * d4;
    if (a <= 0. && d4 - d3 >= 0. && d5 - d6 >= 0.) return corner[1] + (corner[2] - corner[1]) * ((d4 - d3) / (d4 - d3 + d5 - d6));
    const double whole = a + b + c;
    return whole == 0. ? corner[0] : corner[0] + ab * (b / whole) + ac * (c / whole);
}
double DistanceTo(const BoneRigSurface::Box& box, const dvec3& point)
{
    const dvec3 off = glm::max(glm::max(box.low - point, point - box.high), dvec3(0.));
    return glm::dot(off, off);
}

// The place on a triangle whose normal, blended from the corners, goes through a point:
//   corners * shares + reach * normals * shares = point
// solved by Newton's steps for two of the shares and the reach. None when it lies outside of the triangle.
bool PointsAt(const dvec3 (&corner)[3], const dvec3 (&normal)[3], const dvec3& point, const dvec3& nearest, dvec3& place, dvec3& toward)
{
    constexpr double Border = 1e-5, Outward = .5;
    double size = glm::distance(point, nearest);
    for (const dvec3& c : corner) size += std::abs(c.x) + std::abs(c.y) + std::abs(c.z);
    const double enough = size * 1e-6;
    const auto hold = [](dvec3& x)
    {
        x.x = std::max(x.x, 0.);
        x.y = std::max(x.y, 0.);
        if (const double sum = x.x + x.y; sum > 1.) { x.x /= sum; x.y = 1. - x.x; }
    };
    const auto missing = [&](const dvec3& x)
    {
        const double third = 1. - x.x - x.y;
        place = corner[0] * x.x + corner[1] * x.y + corner[2] * third;
        toward = normal[0] * x.x + normal[1] * x.y + normal[2] * third;
        return place + toward * x.z - point;
    };
    dvec3 x = Shares(corner, nearest);
    const dvec3 facing = normal[0] * x.x + normal[1] * x.y + normal[2] * x.z;
    x.z = glm::distance(point, nearest) * (glm::dot(point - nearest, facing) < 0. ? -1. : 1.);
    hold(x);
    dvec3 left = missing(x);
    double error = glm::length(left);
    for (int again = 0; again == 0 || (again < 20 && error > enough); ++again)
    {
        const dmat3 slopes(corner[0] - corner[2] + (normal[0] - normal[2]) * x.z, corner[1] - corner[2] + (normal[1] - normal[2]) * x.z, toward);
        if (std::abs(glm::determinant(slopes)) < 1e-60) return false;
        dvec3 step = -(glm::inverse(slopes) * left);
        // It stops at the triangle's border. From there it goes on along it, or gives up when it is drawn away from it.
        bool changed = false, slides = false;
        if (const double sum = x.x + x.y, grows = step.x + step.y; sum + grows > 1.)
        {
            changed = true;
            if (1. - sum < Border * std::sqrt(2.))
            {
                const double length = glm::length(dvec2(step));
                if (length > Border && grows > length * Outward * std::sqrt(2.)) return false;
                const double over = (sum + grows - 1.) * .5;
                step.x -= over; step.y -= over;
                slides = true;
            }
            else step *= (1. - sum) / grows;
        }
        for (int axis = 0; axis < 2; ++axis)
        {
            if (-step[axis] <= x[axis]) continue;
            changed = true;
            if (x[axis] < Border)
            {
                const double length = glm::length(dvec2(step));
                if (length > Border && (slides || -step[axis] > length * Outward)) return false;
                step[axis] = -x[axis];
            }
            else step *= x[axis] / -step[axis];
        }
        dvec3 next = x + step;
        if (changed) hold(next);
        left = missing(next);
        double now = glm::length(left);
        // Too far: back along the step, to where a curve through both errors is lowest.
        while (now > error && now > enough)
        {
            const double slope = -error / std::max(glm::length(step), 1e-300), bend = 2. * (now - error - slope);
            step *= std::max(bend == 0. ? .1 : -slope / bend, .1);
            if (glm::length(step) < 1e-300) return false;
            next = x + step;
            left = missing(next);
            now = glm::length(left);
        }
        x = next;
        error = now;
    }
    return error <= enough;
}
}

std::shared_ptr<const BoneRigSurface> BoneRigSurface::Read(const JsonValue& file, int bones, std::string& error)
{
    auto surface = std::make_shared<BoneRigSurface>();
    auto& out = *surface;
    out.name = file["name"].AsString();
    out.bone = file["bone"].IsNumber() ? file["bone"].AsInt() : -1;
    if (out.bone >= bones) { error = "it follows a bone that is not there"; return nullptr; }
    if (const auto& numbers = file["place"]; numbers.ArraySize() == 12)
        for (int i = 0; i < 12; ++i) out.place[i / 3][i % 3] = numbers.ArrayAt(i).AsDouble();
    if (std::abs(glm::determinant(dmat3(out.place))) < 1e-30) { error = "it has no size"; return nullptr; }
    const auto triple = [](const JsonValue& list, size_t at) { return dvec3(list.ArrayAt(at).AsDouble(), list.ArrayAt(at + 1).AsDouble(), list.ArrayAt(at + 2).AsDouble()); };
    const auto& vertices = file["vertices"];
    for (size_t at = 0; at + 2 < vertices.ArraySize(); at += 3) out.rest.vertices.push_back(triple(vertices, at));
    const int count = static_cast<int>(out.rest.vertices.size());
    const auto inside = [&](int vertex) { return vertex >= 0 && vertex < count; };
    if (!count) { error = "it has no vertices"; return nullptr; }
    std::map<std::array<int, 2>, int> beside; // how many faces an edge has
    const auto edge = [](int a, int b) { return std::array<int, 2> { std::min(a, b), std::max(a, b) }; };
    for (size_t i = 0; i < file["faces"].ArraySize(); ++i)
    {
        const auto& from = file["faces"].ArrayAt(i);
        auto& face = out.m_faces.emplace_back();
        for (size_t at = 0; at < from.ArraySize(); ++at) face.push_back(from.ArrayAt(at).AsInt());
        if (face.size() < 3 || !std::all_of(face.begin(), face.end(), inside)) { error = "a face has vertices that are not there"; return nullptr; }
        for (size_t at = 0; at < face.size(); ++at) ++beside[edge(face[at], face[(at + 1) % face.size()])];
        out.m_firstCorner.push_back(static_cast<int>(out.m_faceOf.size()));
        out.m_faceOf.insert(out.m_faceOf.end(), face.size(), static_cast<int>(i));
    }
    for (const auto& [ends, faces] : beside) if (faces == 1) out.m_openEdges.push_back(ends);
    for (const auto& face : out.m_faces)
        for (size_t at = 0; at < face.size(); ++at) out.m_openAfter.push_back(beside[edge(face[at], face[(at + 1) % face.size()])] == 1);
    out.m_flat.assign(out.m_faces.size(), 0);
    for (size_t i = 0; i < file["flat"].ArraySize(); ++i)
        if (const int face = file["flat"].ArrayAt(i).AsInt(); face >= 0 && face < static_cast<int>(out.m_flat.size())) out.m_flat[face] = 1;
    const auto& triangles = file["triangles"];
    for (size_t at = 0; at + 3 < triangles.ArraySize(); at += 4)
    {
        auto& triangle = out.rest.triangles.emplace_back();
        for (int i = 0; i < 3; ++i) triangle.corners[i] = triangles.ArrayAt(at + i).AsInt();
        triangle.face = triangles.ArrayAt(at + 3).AsInt();
        if (!std::all_of(triangle.corners.begin(), triangle.corners.end(), inside) || triangle.face < 0 || triangle.face >= static_cast<int>(out.m_faces.size()))
        { error = "a triangle has vertices that are not there"; return nullptr; }
        for (int i = 0; i < 3; ++i)
            if (const auto found = beside.find(edge(triangle.corners[i], triangle.corners[(i + 1) % 3])); found != beside.end()) triangle.open[i] = found->second == 1;
    }
    out.m_customNormals = file["customNormals"].IsBool() && file["customNormals"].AsBool();
    out.m_fanOf.assign(out.m_faceOf.size(), 0);
    for (size_t i = 0; i < file["fans"].ArraySize(); ++i)
    {
        const auto& from = file["fans"].ArrayAt(i);
        Fan fan { 0, from.ArrayAt(0).AsInt() != 0, from.ArrayAt(1).AsDouble(), from.ArrayAt(2).AsDouble(), {} };
        for (size_t at = 3; at < from.ArraySize(); ++at)
        {
            const int corner = from.ArrayAt(at).AsInt();
            if (corner < 0 || corner >= static_cast<int>(out.m_faceOf.size())) { error = "a normal belongs to corners that are not there"; return nullptr; }
            const auto& face = out.m_faces[out.m_faceOf[corner]];
            const size_t place = corner - out.m_firstCorner[out.m_faceOf[corner]];
            fan.vertex = face[place];
            fan.corners.push_back({ corner, face[(place + 1) % face.size()], face[(place + face.size() - 1) % face.size()] });
            out.m_fanOf[corner] = static_cast<int>(i);
        }
        if (fan.corners.empty()) { error = "a normal belongs to no corner"; return nullptr; }
        out.m_fans.push_back(std::move(fan));
    }
    const auto& parts = file["parts"];
    const auto& movers = file["movers"];
    for (size_t i = 0; i < movers.ArraySize(); ++i)
    {
        const Mover& mover = out.m_movers.emplace_back(Mover { movers.ArrayAt(i).ArrayAt(0).AsInt(), movers.ArrayAt(i).ArrayAt(1).AsInt() });
        if (mover.bone < -1 || mover.bone >= bones) { error = "it is moved by a bone that is not there"; return nullptr; }
    }
    for (size_t at = 0; at + 5 < parts.ArraySize(); at += 6)
    {
        const Part part { parts.ArrayAt(at).AsInt(), parts.ArrayAt(at + 1).AsInt(), triple(parts, at + 2), parts.ArrayAt(at + 5).AsDouble() };
        if (!inside(part.vertex) || part.mover < 0 || part.mover >= static_cast<int>(out.m_movers.size())) { error = "a part of it belongs to nothing"; return nullptr; }
        out.parts.push_back(part);
    }

    std::vector<int> firstOf(out.m_faces.size(), -1);
    for (size_t i = 0; i < out.rest.triangles.size(); ++i)
    {
        const int face = out.rest.triangles[i].face;
        if (out.m_faces[face].size() != 4) continue;
        if (firstOf[face] < 0) firstOf[face] = static_cast<int>(i);
        else out.m_quads.push_back({ face, { firstOf[face], static_cast<int>(i) } });
    }
    std::vector<dvec3> middles;
    for (const auto& triangle : out.rest.triangles)
        middles.push_back((out.rest.vertices[triangle.corners[0]] + out.rest.vertices[triangle.corners[1]] + out.rest.vertices[triangle.corners[2]]) / 3.);
    out.m_order.resize(out.rest.triangles.size());
    std::iota(out.m_order.begin(), out.m_order.end(), 0);
    if (!out.m_order.empty()) out.Divide(0, static_cast<int>(out.m_order.size()), middles);
    out.Finish(out.rest);
    return surface;
}

void BoneRigSurface::Divide(int first, int count, const std::vector<dvec3>& middles)
{
    const size_t own = m_tree.size();
    m_tree.push_back({ first, count, 0 });
    if (count <= LeafSize) return;
    dvec3 low(Far), high(-Far);
    for (int i = first; i < first + count; ++i) { low = glm::min(low, middles[m_order[i]]); high = glm::max(high, middles[m_order[i]]); }
    const dvec3 size = high - low;
    const int axis = size.x >= size.y && size.x >= size.z ? 0 : size.y >= size.z ? 1 : 2, half = count / 2;
    std::nth_element(m_order.begin() + first, m_order.begin() + first + half, m_order.begin() + first + count,
        [&](int a, int b) { return middles[a][axis] < middles[b][axis]; });
    m_tree[own].count = 0;
    Divide(first, half, middles);
    m_tree[own].right = static_cast<int>(m_tree.size());
    Divide(first + half, count - half, middles);
}

void BoneRigSurface::Finish(Shape& shape) const
{
    const auto& vertices = shape.vertices;
    shape.faceNormals.resize(m_faces.size());
    shape.vertexNormals.assign(vertices.size(), dvec3(0.));
    std::vector<double> angles(m_fans.empty() ? 0 : m_faceOf.size());
    for (size_t i = 0; i < m_faces.size(); ++i)
    {
        const auto& face = m_faces[i];
        dvec3 normal(0.);
        for (size_t at = 1; at + 1 < face.size(); ++at) normal += glm::cross(vertices[face[at]] - vertices[face[0]], vertices[face[at + 1]] - vertices[face[0]]);
        normal = Unit(normal);
        shape.faceNormals[i] = normal;
        // A vertex takes each face by the angle it has there.
        dvec3 before = Unit(vertices[face.back()] - vertices[face[0]]);
        for (size_t at = 0; at < face.size(); ++at)
        {
            const dvec3 after = Unit(vertices[face[(at + 1) % face.size()]] - vertices[face[at]]);
            const double angle = std::acos(std::clamp(glm::dot(before, after), -1., 1.));
            shape.vertexNormals[face[at]] += normal * angle;
            if (!angles.empty()) angles[m_firstCorner[i] + at] = angle;
            before = -after;
        }
    }
    if (!m_fans.empty())
    {
        shape.fanNormals.resize(m_fans.size());
        if (m_customNormals) std::fill(shape.vertexNormals.begin(), shape.vertexNormals.end(), dvec3(0.));
        for (size_t i = 0; i < m_fans.size(); ++i)
        {
            shape.fanNormals[i] = FanNormal(m_fans[i], shape, angles);
            if (!m_customNormals) continue;
            for (const auto& corner : m_fans[i].corners) shape.vertexNormals[m_fans[i].vertex] += shape.fanNormals[i] * angles[corner[0]];
        }
    }
    for (size_t i = 0; i < vertices.size(); ++i) shape.vertexNormals[i] = Unit(glm::length(shape.vertexNormals[i]) > 1e-30 ? shape.vertexNormals[i] : vertices[i]);

    shape.rims.clear();
    if (!m_openEdges.empty())
    {
        shape.rims.assign(vertices.size(), dvec3(0.));
        std::vector<char> edges(vertices.size(), 0);
        for (const auto& [a, b] : m_openEdges)
        {
            const dvec3 along = Unit(vertices[b] - vertices[a]);
            for (const int end : { a, b })
            {
                const dvec3 away = end == a ? along : -along;
                dvec3& rim = shape.rims[end];
                // Of two edges one goes on from the other, however sharp the corner is; more of them go with the sum.
                rim += edges[end] == 0 ? away : edges[end] == 1 ? -away : glm::dot(rim, away) < 0. ? -away : away;
                edges[end] = static_cast<char>(std::min(edges[end] + 1, 2));
            }
        }
        for (size_t i = 0; i < vertices.size(); ++i)
            if (shape.rims[i] != dvec3(0.)) shape.rims[i] = Unit(shape.rims[i] - shape.vertexNormals[i] * glm::dot(shape.rims[i], shape.vertexNormals[i]));
    }

    for (const Quad& quad : m_quads)
    {
        const auto& face = m_faces[quad.face];
        const char* open = &m_openAfter[m_firstCorner[quad.face]];
        const dvec3 &from = vertices[face[0]], across = vertices[face[2]] - from;
        const bool folds = glm::dot(glm::cross(vertices[face[1]] - from, across), glm::cross(vertices[face[3]] - from, across)) > 0.;
        auto &a = shape.triangles[quad.triangles[0]], &b = shape.triangles[quad.triangles[1]];
        a.corners = { face[0], face[1], face[folds ? 3 : 2] };
        b.corners = { face[folds ? 1 : 0], face[2], face[3] };
        a.open = { open[0] != 0, !folds && open[1], folds && open[3] };
        b.open = { folds && open[1], open[2] != 0, !folds && open[3] };
    }
    shape.boxes.resize(m_tree.size());
    for (size_t i = m_tree.size(); i-- > 0;)
    {
        const Branch& branch = m_tree[i];
        Box& box = shape.boxes[i];
        if (!branch.count)
        {
            const Box &left = shape.boxes[i + 1], &right = shape.boxes[branch.right];
            box = { glm::min(left.low, right.low), glm::max(left.high, right.high) };
            continue;
        }
        box = { dvec3(Far), dvec3(-Far) };
        for (int at = branch.first; at < branch.first + branch.count; ++at)
            for (const int corner : shape.triangles[m_order[at]].corners) { box.low = glm::min(box.low, vertices[corner]); box.high = glm::max(box.high, vertices[corner]); }
    }
}

dvec3 BoneRigSurface::FanNormal(const Fan& fan, const Shape& shape, const std::vector<double>& angles) const
{
    const auto edge = [&](int other) { return Unit(shape.vertices[other] - shape.vertices[fan.vertex]); };
    const auto arc = [](double cosine) { return std::acos(std::clamp(cosine, -1., 1.)); };
    dvec3 normal(0.);
    for (const auto& corner : fan.corners) normal += shape.faceNormals[m_faceOf[corner[0]]] * angles[corner[0]];
    normal = Unit(normal);
    if (fan.lean == 0. && fan.around == 0.) return normal;
    // How far the edges stand from the normal is the unit it leans by; the first edge is where the direction counts from.
    const dvec3 first = edge(fan.corners.front()[1]), last = edge(fan.corners.back()[2]);
    double sum = fan.ring ? 0. : arc(glm::dot(first, normal));
    for (const auto& corner : fan.corners) sum += arc(glm::dot(edge(corner[2]), normal));
    const double stand = sum / static_cast<double>(fan.corners.size() + (fan.ring ? 0 : 1));
    if (std::abs(glm::dot(first, normal)) >= 1. - 1e-4 || std::abs(glm::dot(last, normal)) >= 1. - 1e-4) return normal;
    const dvec3 x = Unit(first - normal * glm::dot(first, normal)), y = Unit(glm::cross(normal, x));
    const double between = glm::dot(x, Unit(last - normal * glm::dot(last, normal)));
    const double turn = between >= 1. - 1e-4 ? 2. * Pi : glm::dot(y, last) < 0. ? 2. * Pi - arc(between) : arc(between);
    const double lean = fan.lean * (fan.lean > 0. ? stand : 2. * Pi - stand), around = fan.around * (fan.around > 0. ? turn : 2. * Pi - turn);
    return normal * std::cos(lean) + (x * std::cos(around) + y * std::sin(around)) * std::sin(lean);
}

void BoneRigSurface::Move(const std::vector<dmat4>& moves, Shape& shape) const
{
    shape.vertices.assign(rest.vertices.size(), dvec3(0.));
    if (shape.triangles.empty()) shape.triangles = rest.triangles;
    for (const Part& part : parts)
    {
        const dmat4& move = moves[part.mover];
        shape.vertices[part.vertex] += dvec3(move[0]) * part.place.x + dvec3(move[1]) * part.place.y + dvec3(move[2]) * part.place.z + dvec3(move[3]) * part.weight;
    }
    Finish(shape);
}

// Looks at the triangles that may be nearer than `most`, which `look` makes smaller; the near ones first.
template<typename Look>
void BoneRigSurface::Search(const Shape& shape, const dvec3& point, const double& most, const Look& look) const
{
    if (m_tree.empty()) return;
    int stack[64], top = 0;
    stack[top++] = 0;
    while (top)
    {
        const int at = stack[--top];
        if (DistanceTo(shape.boxes[at], point) >= most) continue;
        const Branch& branch = m_tree[at];
        if (branch.count) { for (int i = branch.first; i < branch.first + branch.count; ++i) look(m_order[i]); continue; }
        const bool leftFirst = DistanceTo(shape.boxes[at + 1], point) <= DistanceTo(shape.boxes[branch.right], point);
        stack[top++] = leftFirst ? branch.right : at + 1;
        stack[top++] = leftFirst ? at + 1 : branch.right;
    }
}

BoneRigSurface::Hit BoneRigSurface::Nearest(const Shape& shape, const dvec3& point) const
{
    Hit best;
    double most = Far;
    Search(shape, point, most, [&](int index)
    {
        const auto& t = shape.triangles[index].corners;
        const dvec3 corner[3] { shape.vertices[t[0]], shape.vertices[t[1]], shape.vertices[t[2]] };
        const dvec3 at = NearestOn(corner, point), away = at - point;
        if (const double distance = glm::dot(away, away); distance < most)
        { most = distance; best = { index, 0., at, Unit(glm::cross(corner[1] - corner[0], corner[2] - corner[0])) }; }
    });
    best.distance = std::sqrt(most);
    return best;
}

BoneRigSurface::Hit BoneRigSurface::NearestVertex(const Shape& shape, const dvec3& point) const
{
    Hit best;
    double most = Far;
    for (size_t i = 0; i < shape.vertices.size(); ++i)
    {
        const dvec3 away = shape.vertices[i] - point;
        if (const double distance = glm::dot(away, away); distance < most) { most = distance; best = { static_cast<int>(i), 0., shape.vertices[i], shape.vertexNormals[i] }; }
    }
    best.distance = std::sqrt(most);
    return best;
}

// An open edge is as a thin tube: any direction away from it will do.
void BoneRigSurface::FacingEdge(const Shape& shape, const dvec3& point, int index, int a, int b, Hit& best) const
{
    const dvec3 &from = shape.vertices[a], &to = shape.vertices[b], along = to - from;
    dvec3 first = shape.rims[a], second = shape.rims[b];
    if (glm::dot(first, along) < 0.) first = -first;
    if (glm::dot(second, along) < 0.) second = -second;
    // (first + t (second - first)) * (point - from - t along) = 0
    const dvec3 off = point - from, change = second - first;
    const double A = -glm::dot(change, along), B = glm::dot(change, off) - glm::dot(first, along), C = glm::dot(first, off);
    const auto take = [&](double t)
    {
        if (t < -1e-6 || t > 1. + 1e-6) return;
        t = std::clamp(t, 0., 1.);
        const dvec3 at = from + along * t;
        if (const double distance = glm::distance(at, point); distance < best.distance)
            best = { index, distance, at, Unit(glm::mix(shape.vertexNormals[a], shape.vertexNormals[b], t)) };
    };
    if (std::abs(A) < 1e-12 * std::abs(B)) { take(-C / B); return; }
    if (A == 0.) return;
    if (const double under = B * B - 4. * A * C; under >= 0.)
        for (const double sign : { 1., -1. }) take((-B + sign * std::sqrt(under)) / (2. * A));
}

BoneRigSurface::Hit BoneRigSurface::Facing(const Shape& shape, const dvec3& point) const
{
    Hit best;
    best.distance = Far;
    double most = Far;
    Search(shape, point, most, [&](int index)
    {
        const Triangle& triangle = shape.triangles[index];
        const auto& t = triangle.corners;
        const dvec3 corner[3] { shape.vertices[t[0]], shape.vertices[t[1]], shape.vertices[t[2]] };
        const dvec3 nearest = NearestOn(corner, point);
        if (glm::distance(nearest, point) >= best.distance) return;
        const dvec3 normal[3] { shape.vertexNormals[t[0]], shape.vertexNormals[t[1]], shape.vertexNormals[t[2]] };
        dvec3 place, toward;
        if (PointsAt(corner, normal, point, nearest, place, toward))
        {
            if (const double distance = glm::distance(place, point); distance < best.distance) best = { index, distance, place, Unit(toward) };
        }
        else
            for (int i = 0; i < 3; ++i) if (triangle.open[i]) FacingEdge(shape, point, index, t[i], t[(i + 1) % 3], best);
        if (best) most = best.distance * best.distance;
    });
    return best ? best : Nearest(shape, point);
}

BoneRigSurface::Hit BoneRigSurface::Along(const Shape& shape, const dvec3& from, const dvec3& direction, double limit) const
{
    Hit best;
    best.distance = limit;
    if (m_tree.empty()) return best;
    int stack[64], top = 0;
    stack[top++] = 0;
    while (top)
    {
        const int at = stack[--top];
        const Box& box = shape.boxes[at];
        double enter = 0., leave = best.distance;
        for (int axis = 0; axis < 3 && enter <= leave; ++axis)
        {
            if (std::abs(direction[axis]) < 1e-300) { if (from[axis] < box.low[axis] || from[axis] > box.high[axis]) leave = -1.; continue; }
            const double a = (box.low[axis] - from[axis]) / direction[axis], b = (box.high[axis] - from[axis]) / direction[axis];
            enter = std::max(enter, std::min(a, b) - 1e-9);
            leave = std::min(leave, std::max(a, b) + 1e-9);
        }
        if (enter > leave) continue;
        const Branch& branch = m_tree[at];
        if (!branch.count) { stack[top++] = branch.right; stack[top++] = at + 1; continue; }
        for (int i = branch.first; i < branch.first + branch.count; ++i)
        {
            const auto& t = shape.triangles[m_order[i]].corners;
            const dvec3 a = shape.vertices[t[1]] - shape.vertices[t[0]], b = shape.vertices[t[2]] - shape.vertices[t[0]];
            const dvec3 p = glm::cross(direction, b), s = from - shape.vertices[t[0]], q = glm::cross(s, a);
            const double size = glm::dot(a, p);
            if (std::abs(size) < 1e-60) continue;
            const double u = glm::dot(s, p) / size, v = glm::dot(direction, q) / size, distance = glm::dot(b, q) / size;
            if (u < -1e-9 || v < -1e-9 || u + v > 1. + 1e-9 || distance < 0. || distance >= best.distance) continue;
            best = { m_order[i], distance, from + direction * distance, Unit(glm::cross(a, b)) };
        }
    }
    return best;
}

dvec3 BoneRigSurface::Normal(const Shape& shape, const Hit& hit) const
{
    const Triangle& triangle = shape.triangles[hit.triangle];
    if (m_flat[triangle.face])
    {
        if (!m_customNormals) return shape.faceNormals[triangle.face];
        dvec3 sum(0.); // a face takes the mean of what was made by hand
        for (size_t at = 0; at < m_faces[triangle.face].size(); ++at) sum += shape.fanNormals[m_fanOf[m_firstCorner[triangle.face] + at]];
        return Unit(sum);
    }
    const auto& t = triangle.corners;
    const dvec3 corner[3] { shape.vertices[t[0]], shape.vertices[t[1]], shape.vertices[t[2]] };
    const dvec3 share = Shares(corner, hit.place);
    if (!m_fans.empty())
    {
        const auto& face = m_faces[triangle.face];
        const auto of = [&](int vertex) { return shape.fanNormals[m_fanOf[m_firstCorner[triangle.face] + (std::find(face.begin(), face.end(), vertex) - face.begin())]]; };
        return Unit(of(t[0]) * share.x + of(t[1]) * share.y + of(t[2]) * share.z);
    }
    return Unit(shape.vertexNormals[t[0]] * share.x + shape.vertexNormals[t[1]] * share.y + shape.vertexNormals[t[2]] * share.z);
}
}
