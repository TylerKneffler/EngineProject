#include "Core/Model/Animation/BoneRigMath.h"
#include "Core/Model/Animation/BoneRigPose.h"
#include <array>

// Bones that bend: a curve from head to tail that starts and ends in the direction of the bones
// beside it, cut into segments. Follows what Blender does, so the skin bends the same way.
namespace Engine::Model
{
using namespace BoneRigMath;
namespace
{
constexpr int CurveSteps = 32; // Blender measures the curve with this many straight pieces

double SameTurn(double angle) { return angle - 2. * Pi * std::floor((angle + Pi) / (2. * Pi)); }

// The Y axis along a direction, the short way, and turned about it.
dmat3 Along(const dvec3& y, double roll)
{
    const double t = 1. + y.y;
    const dmat3 m = t > 1e-6 ? dmat3(dvec3(1. - y.x * y.x / t, -y.x, -y.x * y.z / t), y, dvec3(-y.x * y.z / t, -y.z, 1. - y.z * y.z / t)) :
        dmat3(dvec3(-1, 0, 0), dvec3(0, -1, 0), dvec3(0, 0, 1));
    const double sine = std::sin(roll), cosine = std::cos(roll);
    return { m[0] * cosine - m[2] * sine, m[1], m[0] * sine + m[2] * cosine };
}

// How far axes are turned about a direction. Uneven scale skews them, and which part of a skewed matrix
// is asked then makes a difference: the same as in Blender.
double RollAbout(const dvec3& direction, const dmat3& axes)
{
    const dmat3 m = Unscaled(glm::transpose(Along(direction, 0.)) * axes);
    double y, w;
    if (m[2][2] < 0.)
    {
        if (m[0][0] > m[1][1]) { y = m[0][1] + m[1][0]; w = m[1][2] - m[2][1]; }
        else { y = 1. - m[0][0] + m[1][1] - m[2][2]; w = m[2][0] - m[0][2]; }
    }
    else if (m[0][0] < -m[1][1]) { y = m[1][2] + m[2][1]; w = m[0][1] - m[1][0]; }
    else { y = m[2][0] - m[0][2]; w = 1. + m[0][0] + m[1][1] + m[2][2]; }
    return SameTurn(2. * std::atan2(y, w));
}

// The curve's direction at an end. A handle much shorter than the rest of the curve says little about it.
dvec3 EndDirection(const dvec3& handle, const dvec3& middle)
{
    const dvec3 bend = middle - handle;
    const double part = glm::length(handle) / std::max(glm::length(bend), 1e-12);
    return part < .1 ? handle + bend * (.1 - part) : handle;
}

// How long the handles of an arc are, as a part of the line between its ends: a third for a straight one.
double HandleLength(const dvec3& start, const dvec3& end)
{
    const double turn = std::acos(std::clamp(glm::dot(start, end), -1., 1.));
    return turn < 1e-3 ? 1. / 3. : 2. / 3. * std::tan(turn / 4.) / std::sin(turn / 2.);
}
}

void BoneRigPose::Curve(int index, bool rest, std::vector<dmat4>& segments) const
{
    using Handle = BoneRig::Bend::Handle;
    const auto& bones = m_rig->bones;
    const auto& bend = bones[index].bend;
    const auto matrix = [&](int bone) -> const dmat4& { return rest ? bones[bone].rest : m_pose[bone]; };
    const auto head = [&](int bone) { return Place(matrix(bone)); };
    const auto tail = [&](int bone) { return head(bone) + dvec3(matrix(bone)[1]) * bones[bone].length; };
    // All of it is worked out in the bone's space without its scale, but with the length it has.
    const dvec3 scale = rest ? dvec3(1.) : Scale(dmat3(matrix(index)));
    const dmat4 toBone = glm::affineInverse(Compose(Unscaled(dmat3(matrix(index))), head(index)));
    const double length = bones[index].length * scale.y;

    BoneRig::Bend::Values v = m_bendRests[index];
    if (!rest)
        for (size_t i = 0; i < v.size(); ++i) v[i] = i < BoneRig::Bend::ScaleIn ? v[i] + m_bends[index][i] : v[i] * m_bends[index][i];
    double* ease = &v[BoneRig::Bend::EaseIn];
    if (const int start = bend.handles[0].bone; bend.endRollAsStart && start >= 0)
    {
        v[BoneRig::Bend::RollIn] += m_bendRests[start][BoneRig::Bend::RollOut];
        if (!rest) v[BoneRig::Bend::RollIn] += m_bends[start][BoneRig::Bend::RollOut];
    }

    dvec3 directions[2] { { 0, 1, 0 }, { 0, 1, 0 } };
    double rolls[2] {};
    for (int end = 0; end < 2; ++end)
    {
        const Handle& handle = bend.handles[end];
        double* size = &v[end ? BoneRig::Bend::ScaleOut : BoneRig::Bend::ScaleIn];
        if (bend.easeWithScale)
        {
            // The lengthwise scale takes the end's whole handle along, moved sideways or not.
            ease[end] *= size[1];
            v[end ? BoneRig::Bend::CurveOutX : BoneRig::Bend::CurveInX] *= size[1];
            v[end ? BoneRig::Bend::CurveOutZ : BoneRig::Bend::CurveInZ] *= size[1];
        }
        if (handle.bone < 0) continue;
        if (!rest && (handle.ease || handle.scale[0] || handle.scale[1] || handle.scale[2]))
        {
            const dvec3 own = Scale(dmat3(Undo(ParentOf(handle.bone), m_pose[handle.bone])));
            for (int axis = 0; axis < 3; ++axis) if (handle.scale[axis]) size[axis] *= own[axis];
            if (handle.ease) ease[end] *= own.y;
        }
        const dvec3 joint = end ? tail(index) : head(index);
        dvec3 toward(0.);                   // from the joint, along the curve's way
        if (handle.kind == Handle::Kind::Moved) toward = head(handle.bone) - Place(bones[handle.bone].rest);
        else if (handle.kind == Handle::Kind::Direction) toward = tail(handle.bone) - head(handle.bone);
        else toward = end ? tail(handle.bone) - joint : joint - head(handle.bone);
        toward = dmat3(toBone) * toward;
        // Two bending bones in a row share a direction at their joint: along the line past it.
        const bool shared = handle.kind == Handle::Kind::Place && bones[handle.bone].bend.segments > 1;
        if (shared) toward.y += length;
        // A bone that gives the direction by how it moved does so from the smallest move on.
        directions[end] = glm::length(toward) < (handle.kind == Handle::Kind::Moved ? 1e-5 : 1e-3) ? dvec3(0, 1, 0) : glm::normalize(toward);
        // The one before has already turned its end to this bone.
        if (end || !shared) rolls[end] = RollAbout(directions[end], dmat3(toBone) * dmat3(matrix(handle.bone)));
    }

    const double reach = length * HandleLength(directions[0], directions[1]);
    dvec3 points[4] { dvec3(0.), directions[0] * (ease[0] * reach), dvec3(0, length, 0) - directions[1] * (ease[1] * reach), dvec3(0, length, 0) };
    points[1] += dvec3(v[BoneRig::Bend::CurveInX] * scale.x, 0., v[BoneRig::Bend::CurveInZ] * scale.z);
    points[2] += dvec3(v[BoneRig::Bend::CurveOutX] * scale.x, 0., v[BoneRig::Bend::CurveOutZ] * scale.z);
    rolls[0] += v[BoneRig::Bend::RollIn];
    rolls[1] += v[BoneRig::Bend::RollOut];
    const auto at = [&](double t) { const double s = 1. - t; return points[0] * (s * s * s) + points[1] * (3. * t * s * s) + points[2] * (3. * t * t * s) + points[3] * (t * t * t); };
    const auto way = [&](double t) { const double s = 1. - t; return (points[1] - points[0]) * (s * s) + (points[2] - points[1]) * (2. * t * s) + (points[3] - points[2]) * (t * t); };

    std::array<double, CurveSteps + 1> passed {};
    dvec3 last = points[0];
    for (int step = 1; step <= CurveSteps; ++step)
    {
        const dvec3 here = at(static_cast<double>(step) / CurveSteps);
        passed[step] = passed[step - 1] + glm::distance(here, last);
        last = here;
    }
    // Segments are equally long, or grow evenly from the first to the last with the lengthwise scale.
    const int count = bend.segments;
    const double* in = &v[BoneRig::Bend::ScaleIn];
    const double* out = &v[BoneRig::Bend::ScaleOut];
    const double growth = count > 1 && in[1] > 1e-6 && out[1] > 1e-6 ? std::pow(out[1] / in[1], 1. / (count - 1)) : 1.;
    double whole = 0., part = 1.;
    for (int i = 0; i < count; ++i, part *= growth) whole += part;
    segments.resize(count + 1);
    double covered = 0.;
    part = 1.;
    int step = 1;
    for (int i = 0; i <= count; ++i)
    {
        const double along = static_cast<double>(i) / count, wanted = passed[CurveSteps] * std::min(covered / whole, 1.);
        while (step < CurveSteps && passed[step] < wanted) ++step;
        const double span = passed[step] - passed[step - 1];
        const double t = i == count ? 1. : (step - 1 + (span > 0. ? (wanted - passed[step - 1]) / span : 0.)) / CurveSteps;
        dvec3 direction = way(t);
        if (i == 0) direction = EndDirection(points[1] - points[0], points[2] - points[1]);
        else if (i == count) direction = EndDirection(points[3] - points[2], points[2] - points[1]);
        if (glm::length(direction) < 1e-12) direction = { 0, 1, 0 };
        const dvec3 across(glm::mix(in[0], out[0], along), 1., glm::mix(in[2], out[2], along));
        const dmat3 turn = Scaled(Along(glm::normalize(direction), glm::mix(rolls[0], rolls[1], along)), across);
        // Back into the bone's space: its own scale is put on when the bone is.
        dmat4 segment = Compose(Scaled(turn, scale), at(t));
        for (int column = 0; column < 4; ++column) for (int axis = 0; axis < 3; ++axis) segment[column][axis] /= std::max(scale[axis], 1e-12);
        segments[i] = segment;
        covered += part;
        part *= growth;
    }
}

void BoneRigPose::RestSegments(int bone)
{
    Curve(bone, true, m_segments[bone]);
    auto& back = m_fromRestSegments[bone];
    back.clear();
    for (const dmat4& segment : m_segments[bone]) back.push_back(glm::affineInverse(m_rig->bones[bone].rest * segment));
    m_restOf[bone] = m_bendRests[bone];
}

void BoneRigPose::EvaluateBend(int bone)
{
    if (m_bendRests[bone] != m_restOf[bone]) RestSegments(bone);
    Curve(bone, false, m_segments[bone]);
}

dmat4 BoneRigPose::SegmentMove(int bone, int joint) const
{ return m_pose[bone] * m_segments[bone][joint] * m_fromRestSegments[bone][joint]; }

int BoneRigPose::MovesAt(int bone, const dvec3& place, Move (&moves)[2]) const
{
    const auto& own = m_rig->bones[bone];
    if (own.bend.segments < 2)
    {
        moves[0] = { m_pose[bone] * glm::affineInverse(own.rest), own.rest, 1. };
        return 1;
    }
    const double along = std::clamp((glm::affineInverse(own.rest) * glm::dvec4(place, 1.)).y / std::max(own.length, 1e-12), 0., 1.) * own.bend.segments;
    const int joint = std::min(static_cast<int>(along), own.bend.segments - 1);
    for (int i = 0; i < 2; ++i) moves[i] = { SegmentMove(bone, joint + i), glm::affineInverse(m_fromRestSegments[bone][joint + i]), i ? along - joint : 1. - (along - joint) };
    return 2;
}

dmat4 BoneRigPose::OnCurve(int bone, double headTail) const
{
    const int count = m_rig->bones[bone].bend.segments;
    const double along = std::clamp(headTail, 0., 1.) * count;
    const int joint = std::min(static_cast<int>(along), count - 1);
    const double next = along - joint;
    return m_pose[bone] * (m_segments[bone][joint] * (1. - next) + m_segments[bone][joint + 1] * next);
}
}
