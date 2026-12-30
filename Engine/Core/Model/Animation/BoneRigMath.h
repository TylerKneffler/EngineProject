#pragma once
#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

// What the parts of BoneRigPose have in common. A matrix's columns are its axes.
namespace Engine::Model::BoneRigMath
{
using glm::dmat3;
using glm::dmat4;
using glm::dquat;
using glm::dvec3;
inline constexpr double Pi = 3.14159265358979323846;

inline dvec3 Normalized(const dvec3& v, const dvec3& missing = dvec3(0.))
{
    const double length = glm::length(v);
    return length > 1e-12 ? v / length : missing;
}
inline dvec3 Scale(const dmat3& m) { return { glm::length(m[0]), glm::length(m[1]), glm::length(m[2]) }; }
inline dmat3 Unscaled(const dmat3& m) { return { Normalized(m[0], { 1, 0, 0 }), Normalized(m[1], { 0, 1, 0 }), Normalized(m[2], { 0, 0, 1 }) }; }
inline dmat3 Scaled(const dmat3& m, const dvec3& scale) { return { m[0] * scale.x, m[1] * scale.y, m[2] * scale.z }; }
inline dmat4 Compose(const dmat3& turn, const dvec3& place) { dmat4 m(turn); m[3] = glm::dvec4(place, 1.); return m; }
inline dvec3 Place(const dmat4& m) { return dvec3(m[3]); }

inline dquat Quat(const dmat3& m)
{
    dmat3 unit = Unscaled(m);
    if (glm::determinant(unit) < 0.) unit = -unit;
    return glm::normalize(glm::quat_cast(unit));
}
// The angle each part of a quaternion stands for; the one about the twist's axis is the twist, the others aim that axis.
inline glm::dvec4 PartAngles(dquat q, int twist)
{
    if (q.w < 0.) q = -q;
    double about = 0.;
    if (twist >= 0)
    {
        about = 2. * std::atan2(q[twist], q.w);
        dquat back(std::cos(about * .5), 0., 0., 0.);
        back[twist] = -std::sin(about * .5);
        q = q * back;
    }
    const auto arc = [](double sine) { return 2. * std::asin(std::clamp(sine, -1., 1.)); };
    glm::dvec4 angles(arc(q.x), arc(q.y), arc(q.z), 2. * std::acos(std::clamp(q.w, -1., 1.)));
    if (twist >= 0) angles[twist] = about;
    return angles;
}
inline dmat3 Turned(const dvec3& turn)
{
    const double angle = glm::length(turn);
    return angle > 1e-12 ? dmat3(glm::rotate(dmat4(1.), angle, turn / angle)) : dmat3(1.);
}
inline dvec3 AxisAngle(const dmat3& turn)
{
    dquat q = Quat(turn);
    if (q.w < 0.) q = -q;
    const dvec3 sine(q.x, q.y, q.z);
    const double length = glm::length(sine);
    return length < 1e-12 ? sine * 2. : sine * (2. * std::atan2(length, q.w) / length);
}
}
