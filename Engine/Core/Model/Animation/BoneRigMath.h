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

// The turn that points one of a matrix's axes along a direction, the short way.
inline dmat3 Point(const dmat3& m, int axis, const dvec3& direction)
{
    const dvec3 from = Normalized(m[axis % 3] * (axis < 3 ? 1. : -1.)), to = Normalized(direction);
    if (from == dvec3(0.) || to == dvec3(0.)) return m;
    dvec3 about = glm::cross(from, to);
    const double sine = glm::length(about), cosine = glm::dot(from, to);
    if (sine < 1e-12)
    {
        if (cosine > 0.) return m;
        about = glm::cross(from, dvec3(1, 0, 0));
        if (glm::length(about) < 1e-6) about = glm::cross(from, dvec3(0, 1, 0));
    }
    return dmat3(glm::rotate(dmat4(1.), std::atan2(sine, cosine), glm::normalize(about))) * m;
}

inline dquat Quat(const dmat3& m)
{
    dmat3 unit = Unscaled(m);
    if (glm::determinant(unit) < 0.) unit = -unit;
    // Of a skewed matrix each part gives another answer: these are the parts Blender takes.
    dquat q;
    if (unit[2][2] < 0.)
    {
        if (unit[0][0] > unit[1][1]) q = { unit[1][2] - unit[2][1], 1. + unit[0][0] - unit[1][1] - unit[2][2], unit[0][1] + unit[1][0], unit[2][0] + unit[0][2] };
        else q = { unit[2][0] - unit[0][2], unit[0][1] + unit[1][0], 1. - unit[0][0] + unit[1][1] - unit[2][2], unit[1][2] + unit[2][1] };
    }
    else if (unit[0][0] < -unit[1][1]) q = { unit[0][1] - unit[1][0], unit[2][0] + unit[0][2], unit[1][2] + unit[2][1], 1. - unit[0][0] - unit[1][1] + unit[2][2] };
    else q = { 1. + unit[0][0] + unit[1][1] + unit[2][2], unit[1][2] - unit[2][1], unit[2][0] - unit[0][2], unit[0][1] - unit[1][0] };
    return glm::normalize(q);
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
    // How far from the trace, about which axis from the rest: a skewed matrix has no single answer, and this is Blender's.
    const dvec3 about(turn[1][2] - turn[2][1], turn[2][0] - turn[0][2], turn[0][1] - turn[1][0]);
    const double length = glm::length(about);
    return length < 1e-20 ? about : about * (std::acos(std::clamp((turn[0][0] + turn[1][1] + turn[2][2] - 1.) * .5, -1., 1.)) / length);
}
}
