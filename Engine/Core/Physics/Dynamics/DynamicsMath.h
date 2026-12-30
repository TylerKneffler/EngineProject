#pragma once

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

// Engine::Dynamics is the engine's own rigid and soft body simulation. It
// knows nothing about scenes, components or Bullet: the physics backend
// (Core/Physics/Backend) connects it to them.
namespace Engine::Dynamics
{
using Vec3 = glm::vec3;
using Quat = glm::quat;
using Mat3 = glm::mat3;

inline Vec3 Rotate(const Quat& q, const Vec3& v)
{
    const Vec3 u(q.x, q.y, q.z);
    const Vec3 t = 2.f * glm::cross(u, v);
    return v + q.w * t + glm::cross(u, t);
}
inline Vec3 InverseRotate(const Quat& q, const Vec3& v)
{
    const Vec3 u(-q.x, -q.y, -q.z);
    const Vec3 t = 2.f * glm::cross(u, v);
    return v + q.w * t + glm::cross(u, t);
}

struct Pose
{
    Vec3 p { 0.f };
    Quat q { 1.f, 0.f, 0.f, 0.f };
};
inline Vec3 Transform(const Pose& pose, const Vec3& point) { return pose.p + Rotate(pose.q, point); }
inline Vec3 InverseTransform(const Pose& pose, const Vec3& point) { return InverseRotate(pose.q, point - pose.p); }
inline Pose Multiply(const Pose& a, const Pose& b) { return { Transform(a, b.p), glm::normalize(a.q * b.q) }; }
// The pose of b seen from a.
inline Pose Relative(const Pose& a, const Pose& b)
{
    const Quat inverse = glm::conjugate(a.q);
    return { Rotate(inverse, b.p - a.p), glm::normalize(inverse * b.q) };
}
inline Pose Inverse(const Pose& a)
{
    const Quat inverse = glm::conjugate(a.q);
    return { Rotate(inverse, -a.p), inverse };
}

inline Quat IntegrateRotation(const Quat& q, const Vec3& angle)
{
    // Exponential map: exact for a constant angular velocity.
    const float length = glm::length(angle);
    const float half = .5f * length;
    const float s = length > 1e-4f ? std::sin(half) / length : .5f - length * length / 48.f;
    return glm::normalize(Quat(std::cos(half), angle.x * s, angle.y * s, angle.z * s) * q);
}
// The rotation vector that turns "from" into "to".
inline Vec3 RotationBetween(const Quat& from, const Quat& to)
{
    Quat d = to * glm::conjugate(from);
    if (d.w < 0.f) d = -d;
    const Vec3 v(d.x, d.y, d.z);
    const float s = glm::length(v);
    return s < 1e-6f ? 2.f * v : v * (2.f * std::atan2(s, d.w) / s);
}

inline Vec3 AnyPerpendicular(const Vec3& n)
{
    const Vec3 other = std::abs(n.x) < .57735f ? Vec3(1, 0, 0) : Vec3(0, 1, 0);
    return glm::normalize(glm::cross(n, other));
}
inline float LengthSquared(const Vec3& v) { return glm::dot(v, v); }
inline bool IsFinite(const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
inline Mat3 Skew(const Vec3& v) { return Mat3(0, v.z, -v.y, -v.z, 0, v.x, v.y, -v.x, 0); }

struct Aabb
{
    Vec3 lo { FLT_MAX };
    Vec3 hi { -FLT_MAX };
    void Add(const Vec3& p) { lo = glm::min(lo, p); hi = glm::max(hi, p); }
    void Add(const Aabb& b) { lo = glm::min(lo, b.lo); hi = glm::max(hi, b.hi); }
    Aabb Grown(float by) const { return { lo - Vec3(by), hi + Vec3(by) }; }
    Vec3 Center() const { return .5f * (lo + hi); }
    Vec3 Half() const { return .5f * (hi - lo); }
    float Area() const { const Vec3 d = hi - lo; return 2.f * (d.x * d.y + d.y * d.z + d.z * d.x); }
    bool Contains(const Aabb& b) const
    {
        return lo.x <= b.lo.x && lo.y <= b.lo.y && lo.z <= b.lo.z &&
            hi.x >= b.hi.x && hi.y >= b.hi.y && hi.z >= b.hi.z;
    }
    bool Overlaps(const Aabb& b) const
    {
        return lo.x <= b.hi.x && hi.x >= b.lo.x && lo.y <= b.hi.y && hi.y >= b.lo.y &&
            lo.z <= b.hi.z && hi.z >= b.lo.z;
    }
};
inline Aabb TransformBounds(const Pose& pose, const Aabb& box)
{
    const Mat3 r = glm::mat3_cast(pose.q);
    const Vec3 half = box.Half();
    const Vec3 center = Transform(pose, box.Center());
    const Vec3 extent = glm::abs(r[0]) * half.x + glm::abs(r[1]) * half.y + glm::abs(r[2]) * half.z;
    return { center - extent, center + extent };
}
// A segment from + t * delta, t in [0, limit], against a box.
inline bool SegmentHitsBox(const Vec3& from, const Vec3& inverseDelta, float limit, const Aabb& box)
{
    const Vec3 a = (box.lo - from) * inverseDelta, b = (box.hi - from) * inverseDelta;
    const Vec3 lo = glm::min(a, b), hi = glm::max(a, b);
    const float enter = std::max({ lo.x, lo.y, lo.z, 0.f }), leave = std::min({ hi.x, hi.y, hi.z, limit });
    return enter <= leave;
}
inline Vec3 SafeInverse(const Vec3& d)
{
    const auto inverse = [](float v) { return std::abs(v) > 1e-20f ? 1.f / v : (v < 0.f ? -1e20f : 1e20f); };
    return { inverse(d.x), inverse(d.y), inverse(d.z) };
}

// Runs body(context, first, last) over [0, count) in pieces, on any threads,
// and returns when all are done. Null: serial. The result of a simulation
// step does not depend on it.
struct ParallelRunner
{
    using Body = void (*)(void* context, size_t first, size_t last);
    void (*run)(void* user, size_t count, size_t grain, Body body, void* context) = nullptr;
    void* user = nullptr;

    template <class F> void For(size_t count, size_t grain, F&& function) const
    {
        if (!run || count <= grain)
        {
            if (count) function(size_t(0), count);
            return;
        }
        run(user, count, grain, [](void* context, size_t first, size_t last)
            { (*static_cast<std::remove_reference_t<F>*>(context))(first, last); },
            const_cast<void*>(static_cast<const void*>(&function)));
    }
};
}
