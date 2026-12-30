#pragma once

#include "Core/Physics/Dynamics/DynamicsMath.h"
#include <memory>
#include <vector>

namespace Engine::Dynamics
{
enum class ShapeType : uint8_t { Sphere, Capsule, Box, Cylinder, Hull, TriangleMesh, Compound };

// For a density of one.
struct MassProperties
{
    float volume = 0.f;
    Vec3 center { 0.f };
    Mat3 inertia { 0.f };   // about the center
};

struct HullFace
{
    Vec3 normal;
    float offset;           // dot(normal, x) <= offset inside
    uint16_t first, count;  // corners in HullView::loops, counterclockwise from outside
};
// An edge with the normals of the two faces it joins. A flat polygon has each
// edge twice, joined through the direction that leaves the polygon there.
struct HullEdge
{
    uint16_t a, b;
    Vec3 normalA, normalB;
};
struct HullView
{
    const Vec3* vertices = nullptr;
    const HullFace* faces = nullptr;
    const uint16_t* loops = nullptr;
    const HullEdge* edges = nullptr;
    int vertexCount = 0, faceCount = 0, edgeCount = 0;
    Vec3 center { 0.f };
};
struct HullData
{
    std::vector<Vec3> vertices;
    std::vector<HullFace> faces;
    std::vector<uint16_t> loops;
    std::vector<HullEdge> edges;
    Vec3 center { 0.f };
    bool flat = false;
    HullView View() const
    {
        return { vertices.data(), faces.data(), loops.data(), edges.data(),
            int(vertices.size()), int(faces.size()), int(edges.size()), center };
    }
};
// The convex hull of a point cloud, with coplanar triangles joined to
// polygons. Points on a plane make a flat, two-sided polygon. At most
// maximumVertices corners are kept, the farthest out first. False when the
// points span no area.
bool BuildHull(const std::vector<Vec3>& points, HullData& out, int maximumVertices = 256);

// What the collision routines see of a convex shape: a core and a radius
// around it. Cylinders have a smaller core, so that shallow contacts never
// need a penetration depth of the core itself.
struct ConvexCore
{
    enum class Kind : uint8_t { Point, Segment, Cylinder, Polytope };
    Kind kind = Kind::Point;
    float radius = 0.f;
    float halfHeight = 0.f;       // segment and cylinder, along y
    float coreRadius = 0.f;       // cylinder core
    HullView hull;                // polytope
    float roundedError = 0.f;     // how far the real shape reaches past core + radius
    Vec3 Support(const Vec3& direction) const;
};

class Shape
{
public:
    virtual ~Shape() = default;
    ShapeType Type() const { return m_type; }
    const Aabb& LocalBounds() const { return m_bounds; }
    virtual Aabb Bounds(const Pose& pose) const { return TransformBounds(pose, m_bounds); }
    virtual MassProperties Mass() const = 0;
    bool IsConvex() const { return m_type <= ShapeType::Hull; }
    // Convex shapes only.
    const ConvexCore& Core() const { return m_core; }

protected:
    explicit Shape(ShapeType type) : m_type(type) {}
    Aabb m_bounds;
    ConvexCore m_core;

private:
    ShapeType m_type;
};
using ShapePtr = std::shared_ptr<const Shape>;

class SphereShape final : public Shape
{
public:
    explicit SphereShape(float radius);
    Aabb Bounds(const Pose& pose) const override { return { pose.p - Vec3(radius), pose.p + Vec3(radius) }; }
    MassProperties Mass() const override;
    const float radius;
};
// Along y; halfHeight is that of the straight part.
class CapsuleShape final : public Shape
{
public:
    CapsuleShape(float radius, float halfHeight);
    Aabb Bounds(const Pose& pose) const override;
    MassProperties Mass() const override;
    const float radius, halfHeight;
};
class CylinderShape final : public Shape
{
public:
    CylinderShape(float radius, float halfHeight);
    Aabb Bounds(const Pose& pose) const override;
    MassProperties Mass() const override;
    const float radius, halfHeight;
};
class BoxShape final : public Shape
{
public:
    explicit BoxShape(const Vec3& half);
    MassProperties Mass() const override;
    const Vec3 half;

private:
    HullData m_hull;
};
class HullShape final : public Shape
{
public:
    // Null when the points span no area.
    static std::shared_ptr<HullShape> Create(const std::vector<Vec3>& points, int maximumVertices = 256);
    Aabb Bounds(const Pose& pose) const override;
    MassProperties Mass() const override { return m_mass; }
    const HullData& Hull() const { return m_hull; }

private:
    HullShape() : Shape(ShapeType::Hull) {}
    HullData m_hull;
    MassProperties m_mass;
};

// Triangles in a bounding volume hierarchy. Two-sided: a convex shape is
// pushed out on the side its center is on. Edges between triangles that make
// a flat or hollow surface are marked, so nothing catches on them.
class TriangleMeshShape final : public Shape
{
public:
    static std::shared_ptr<TriangleMeshShape> Create(std::vector<Vec3> vertices, std::vector<uint32_t> indices);
    MassProperties Mass() const override;

    struct Node
    {
        Vec3 lo; uint32_t firstOrRight;   // leaf: first triangle; inner: right child (left is the next node)
        Vec3 hi; uint32_t count;          // zero for an inner node
    };
    uint32_t TriangleCount() const { return uint32_t(m_indices.size() / 3); }
    void Triangle(uint32_t index, Vec3 out[3]) const
    {
        out[0] = m_vertices[m_indices[index * 3]];
        out[1] = m_vertices[m_indices[index * 3 + 1]];
        out[2] = m_vertices[m_indices[index * 3 + 2]];
    }
    // Bit i: the edge from corner i to the next one stands out seen from the
    // front (the side the triangle normal points to); bit i + 3: from the back.
    uint8_t ActiveEdges(uint32_t index) const { return m_activeEdges[index]; }
    // The far corner of the triangle across the edge from corner i to the
    // next one; null where the surface ends or branches.
    const Vec3* Across(uint32_t index, int i) const
    {
        const uint32_t corner = m_across[index * 3 + i];
        return corner == UINT32_MAX ? nullptr : &m_vertices[corner];
    }
    // Triangles joined by edges form one surface, whichever way each is wound.
    uint32_t Surface(uint32_t index) const { return m_surface[index] >> 1; }
    bool Flipped(uint32_t index) const { return m_surface[index] & 1; }   // wound against the first of its surface
    const std::vector<Vec3>& Vertices() const { return m_vertices; }
    const std::vector<uint32_t>& Indices() const { return m_indices; }

    // Moves the vertices (same count) and refits the hierarchy. All edges
    // become active: the surface may bend anywhere.
    void Refit(const std::vector<Vec3>& vertices);

    template <class F> void Query(const Aabb& box, F&& visit) const
    {
        if (m_nodes.empty()) return;
        uint32_t stack[64];
        int size = 0;
        stack[size++] = 0;
        while (size)
        {
            const uint32_t index = stack[--size];
            const Node& node = m_nodes[index];
            if (node.lo.x > box.hi.x || node.hi.x < box.lo.x || node.lo.y > box.hi.y || node.hi.y < box.lo.y ||
                node.lo.z > box.hi.z || node.hi.z < box.lo.z)
                continue;
            if (node.count)
                for (uint32_t i = 0; i < node.count; ++i) visit(node.firstOrRight + i);
            else { stack[size++] = node.firstOrRight; stack[size++] = index + 1; }
        }
    }
    template <class F> void QuerySegment(const Vec3& from, const Vec3& delta, float grow, F&& visit) const
    {
        if (m_nodes.empty()) return;
        const Vec3 inverse = SafeInverse(delta);
        uint32_t stack[64];
        int size = 0;
        stack[size++] = 0;
        while (size)
        {
            const uint32_t index = stack[--size];
            const Node& node = m_nodes[index];
            if (!SegmentHitsBox(from, inverse, 1.f, Aabb { node.lo, node.hi }.Grown(grow))) continue;
            if (node.count)
                for (uint32_t i = 0; i < node.count; ++i) visit(node.firstOrRight + i);
            else { stack[size++] = node.firstOrRight; stack[size++] = index + 1; }
        }
    }

private:
    TriangleMeshShape() : Shape(ShapeType::TriangleMesh) {}
    void BuildTree();
    void MarkEdges();
    std::vector<Vec3> m_vertices;
    std::vector<uint32_t> m_indices;
    std::vector<uint8_t> m_activeEdges;
    std::vector<uint32_t> m_across, m_surface;
    std::vector<Node> m_nodes;
};

class CompoundShape final : public Shape
{
public:
    struct Child
    {
        Pose pose;
        ShapePtr shape;
    };
    static std::shared_ptr<CompoundShape> Create(std::vector<Child> children);
    MassProperties Mass() const override;
    const std::vector<Child>& Children() const { return m_children; }
    // After a child's shape changed (a refitted mesh or hull).
    void UpdateBounds();

    template <class F> void Query(const Aabb& box, F&& visit) const
    {
        if (m_nodes.empty())
        {
            for (uint32_t i = 0; i < m_children.size(); ++i)
                if (m_childBounds[i].Overlaps(box)) visit(i);
            return;
        }
        uint32_t stack[64];
        int size = 0;
        stack[size++] = 0;
        while (size)
        {
            const uint32_t index = stack[--size];
            const TriangleMeshShape::Node& node = m_nodes[index];
            if (!Aabb { node.lo, node.hi }.Overlaps(box)) continue;
            if (node.count)
            {
                for (uint32_t i = 0; i < node.count; ++i)
                    if (const uint32_t child = m_order[node.firstOrRight + i]; m_childBounds[child].Overlaps(box))
                        visit(child);
            }
            else { stack[size++] = node.firstOrRight; stack[size++] = index + 1; }
        }
    }

private:
    CompoundShape() : Shape(ShapeType::Compound) {}
    std::vector<Child> m_children;
    std::vector<Aabb> m_childBounds;
    std::vector<TriangleMeshShape::Node> m_nodes;   // only with many children
    std::vector<uint32_t> m_order;
};
}
