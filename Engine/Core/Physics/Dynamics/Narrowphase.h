#pragma once

#include "Core/Physics/Dynamics/Shape.h"

namespace Engine::Dynamics
{
struct ContactPoint
{
    Vec3 point;          // between the two surfaces
    float separation;    // negative: penetration
    uint32_t id;
};
struct ContactPatch
{
    static constexpr int Capacity = 32;
    Vec3 normal;         // from the first shape to the second
    int count = 0;
    ContactPoint points[Capacity];
    // Keeps at most four points: the deepest one and those that span the patch.
    void Reduce();
};
// Everything two bodies touch each other with; patches with the same normal are joined.
class ContactPatches
{
public:
    void Clear() { m_count = 0; }
    int Count() const { return m_count; }
    ContactPatch& operator[](int index) { return m_patches[index]; }
    void Add(const ContactPatch& patch);
    void Finish();

private:
    static constexpr int Maximum = 12;
    std::vector<ContactPatch> m_patches;
    int m_count = 0;
};

// Contacts with a separation below margin. The poses should be relative to a
// point nearby: far from the origin floats lose the needed digits.
// before: the normals of the last step. They tell on which side of a surface
// a thin body is while its middle has sunk a little below it.
void Collide(const Shape& a, const Pose& poseA, const Shape& b, const Pose& poseB, float margin,
    ContactPatches& out, const Vec3* before = nullptr, int beforeCount = 0);

struct CastHit
{
    float fraction;
    Vec3 point;
    Vec3 normal;   // of the hit surface, against the motion
};
// Every surface the segment enters: one hit for a convex shape (none from
// inside it), one for each triangle crossed.
void RayCast(const Shape& shape, const Pose& pose, const Vec3& from, const Vec3& delta, std::vector<CastHit>& hits);
// A convex shape moved along delta without turning. Touching at the start
// counts as a hit at zero when the motion goes deeper.
void ShapeCast(const Shape& moving, const Pose& start, const Vec3& delta, const Shape& target, const Pose& pose,
    std::vector<CastHit>& hits, float allowedPenetration = 0.f);

// The closest point of a shape's surface to a point, for soft body nodes.
struct SurfacePoint
{
    float distance;    // negative inside a convex shape
    Vec3 point;
    Vec3 normal;
};
bool ClosestSurface(const Shape& shape, const Pose& pose, const Vec3& point, float within, SurfacePoint& out);

// For a soft body face: how a triangle touches a convex shape. The normal
// goes from the shape to the triangle; weights are those of the corners.
struct TriangleTouch
{
    float separation;
    Vec3 normal, point;
    Vec3 weights;
};
bool TouchTriangle(const Shape& convex, const Pose& pose, const Vec3 triangle[3], float within, TriangleTouch& out);

Vec3 ClosestOnTriangle(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c, Vec3& weights);
}
