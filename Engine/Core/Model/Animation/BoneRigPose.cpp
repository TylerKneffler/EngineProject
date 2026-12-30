#include "Core/Model/Animation/BoneRigMath.h"
#include "Core/Model/Animation/BoneRigPose.h"
#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace Engine::Model
{
using namespace BoneRigMath;
namespace
{
using Mode = BoneRig::RotationMode;
double VolumeScale(const dmat3& m) { return std::cbrt(std::abs(glm::determinant(m))); }

// Square axes, with Y where it is and X and Z turned as little as possible. Lengths keep the volume.
dmat3 Orthogonal(const dmat3& m, bool unit)
{
    const dvec3 y = Normalized(m[1], { 0, 1, 0 });
    dvec3 x = m[0] - y * glm::dot(y, m[0]), z = m[2] - y * glm::dot(y, m[2]);
    double lengthX = glm::length(x), lengthZ = glm::length(z);
    if (lengthX < 1e-12 || lengthZ < 1e-12)
    {
        if (lengthX < 1e-12 && lengthZ < 1e-12) x = glm::cross(y, std::abs(y.z) < .9 ? dvec3(0, 0, 1) : dvec3(1, 0, 0));
        else if (lengthX < 1e-12) x = glm::cross(y, z);
        x = glm::normalize(x);
        z = glm::cross(x, y);
        return unit ? dmat3(x, y, z) : Scaled(dmat3(x, y, z), Scale(m));
    }
    x /= lengthX; z /= lengthZ;
    const double cosine = glm::dot(x, z);
    if (std::abs(cosine) > 1e-12 && std::abs(cosine) < 1. - 1e-12)
    {
        const dvec3 sum = glm::normalize(x + z), difference = glm::normalize(x - z);
        x = (sum + difference) * std::sqrt(.5);
        z = (sum - difference) * std::sqrt(.5);
        const double kept = std::pow(1. - cosine * cosine, .25); // half of the sine for each
        lengthX *= kept; lengthZ *= kept;
    }
    return unit ? dmat3(x, y, z) : dmat3(x * lengthX, m[1], z * lengthZ);
}

// Part of the way from one matrix to another: rotation, stretch and place each by themselves.
dmat4 Blend(const dmat4& from, const dmat4& to, double amount)
{
    const auto split = [](const dmat3& m, dquat& turn, dmat3& stretch)
    {
        dmat3 rotation = m;
        if (std::abs(glm::determinant(m)) < 1e-18) rotation = dmat3(1.);
        else
            for (int i = 0; i < 20; ++i)
            {
                const dmat3 next = (rotation + glm::transpose(glm::inverse(rotation))) * .5;
                double change = 0.;
                for (int c = 0; c < 3; ++c) change += glm::dot(next[c] - rotation[c], next[c] - rotation[c]);
                rotation = next;
                if (change < 1e-24) break;
            }
        if (glm::determinant(rotation) < 0.) rotation = -rotation;
        turn = glm::normalize(glm::quat_cast(rotation));
        stretch = glm::transpose(rotation) * m;
    };
    dquat a, b;
    dmat3 stretchA, stretchB;
    split(dmat3(from), a, stretchA);
    split(dmat3(to), b, stretchB);
    return Compose(glm::mat3_cast(glm::slerp(a, b, amount)) * (stretchA * (1. - amount) + stretchB * amount), glm::mix(Place(from), Place(to), amount));
}

// Several movements at once, where turns are blended along the arc (dual quaternions) and only stretch straight.
struct VolumeBlend
{
    explicit VolumeBlend(const dvec3& at) : pivot(at) {}
    dvec3 pivot;                            // stretch is taken as one about this place
    dquat turn { 0., 0., 0., 0. }, shift { 0., 0., 0., 0. };
    dmat4 stretch { 0. };
    double total = 0.;

    void Add(const dmat4& move, const dmat4& rest, double weight)
    {
        if (weight <= 0.) return;
        // move = rigid * scaled, with the stretch along the bone's own axes at rest.
        const dmat4 posed = move * rest;
        // Y as it is, X as near as it can be, and never mirrored: another choice blends skewed bones differently.
        const dvec3 y = Normalized(dvec3(posed[1]), { 0, 1, 0 });
        const dvec3 z = Normalized(glm::cross(dvec3(posed[0]), y), glm::cross(y, dvec3(0, 0, 1)));
        const dmat3 square(glm::cross(y, z), y, z);
        const dmat4 rigid = Compose(square, Place(posed)) * glm::affineInverse(rest);
        dmat4 scaled = glm::affineInverse(rigid) * move;
        const dvec3 moved = dvec3(scaled * glm::dvec4(pivot, 1.)) - pivot;
        scaled[3] -= glm::dvec4(moved, 0.);
        const dquat rotation = glm::normalize(glm::quat_cast(dmat3(rigid)));
        const dvec3 place = Place(rigid) + dmat3(rigid) * moved;
        const double side = glm::dot(rotation, turn) < 0. ? -weight : weight;
        turn = turn + rotation * side;
        shift = shift + dquat(0., place.x, place.y, place.z) * rotation * (.5 * side);
        stretch += scaled * weight;
        total += weight;
    }
    dmat4 Result() const
    {
        const double length = glm::length(turn);
        if (total <= 0. || length < 1e-12) return dmat4(1.);
        const dquat unit = turn * (1. / length);
        const dquat place = shift * glm::conjugate(unit) * (2. / length);
        return Compose(glm::mat3_cast(unit), { place.x, place.y, place.z }) * (stretch * (1. / total));
    }
};

struct Axes { int i, j, k; bool odd; };
Axes AxesOf(Mode order)
{
    switch (order)
    {
    case Mode::XZY: return { 0, 2, 1, true };
    case Mode::YXZ: return { 1, 0, 2, true };
    case Mode::YZX: return { 1, 2, 0, false };
    case Mode::ZXY: return { 2, 0, 1, false };
    case Mode::ZYX: return { 2, 1, 0, true };
    default: return { 0, 1, 2, false };
    }
}

// The turn that points one of a matrix's axes along a direction, the short way.
dmat3 Point(const dmat3& m, int axis, const dvec3& direction)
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

double Bulged(const std::array<double, BoneRig::Constraint::StretchCount>& values, double bulge)
{
    using C = BoneRig::Constraint;
    const double smooth = values[C::BulgeSmooth];
    const auto limited = [&](double limit, bool upper)
    {
        const double hard = upper ? std::min(bulge, limit) : std::max(bulge, limit), range = upper ? limit - 1. : 1. - limit;
        const double past = upper ? bulge - 1. : 1. - bulge;
        const double soft = range > 0. ? range * std::atan(past / range) / (Pi / 2.) : 0.;
        return glm::mix(upper ? 1. + soft : 1. - soft, hard, 1. - smooth);
    };
    if (bulge > 1. && values[C::UseBulgeMaximum] != 0.) return limited(std::max(values[C::BulgeMaximum], 1.), true);
    if (bulge < 1. && values[C::UseBulgeMinimum] != 0.) return limited(std::clamp(values[C::BulgeMinimum], 0., 1.), false);
    return bulge;
}
}

dmat3 AnglesToMatrix(const dvec3& angles, Mode order)
{
    const Axes axes = AxesOf(order);
    const double sign = axes.odd ? -1. : 1.;
    const double ti = angles[axes.i] * sign, tj = angles[axes.j] * sign, th = angles[axes.k] * sign;
    const double ci = std::cos(ti), cj = std::cos(tj), ch = std::cos(th), si = std::sin(ti), sj = std::sin(tj), sh = std::sin(th);
    dmat3 m;
    m[axes.i][axes.i] = cj * ch; m[axes.j][axes.i] = sj * si * ch - ci * sh; m[axes.k][axes.i] = sj * ci * ch + si * sh;
    m[axes.i][axes.j] = cj * sh; m[axes.j][axes.j] = sj * si * sh + ci * ch; m[axes.k][axes.j] = sj * ci * sh - si * ch;
    m[axes.i][axes.k] = -sj; m[axes.j][axes.k] = cj * si; m[axes.k][axes.k] = cj * ci;
    return m;
}

dvec3 MatrixToAngles(const dmat3& m, Mode order, const dvec3* closeTo)
{
    const auto [i, j, k, odd] = AxesOf(order);
    const double cy = std::hypot(m[i][i], m[i][j]);
    dvec3 first, second;
    if (cy > 1e-9)
    {
        first[i] = std::atan2(m[j][k], m[k][k]); first[j] = std::atan2(-m[i][k], cy); first[k] = std::atan2(m[i][j], m[i][i]);
        second[i] = std::atan2(-m[j][k], -m[k][k]); second[j] = std::atan2(-m[i][k], -cy); second[k] = std::atan2(-m[i][j], -m[i][i]);
    }
    else
    {
        first[i] = std::atan2(-m[k][j], m[j][j]); first[j] = std::atan2(-m[i][k], cy); first[k] = 0.;
        second = first;
    }
    if (odd) { first = -first; second = -second; }
    const auto away = [&](dvec3& angles)
    {
        double sum = 0.;
        for (int axis = 0; axis < 3; ++axis)
        {
            if (closeTo) angles[axis] -= std::round((angles[axis] - (*closeTo)[axis]) / (2. * Pi)) * 2. * Pi;
            sum += std::abs(angles[axis] - (closeTo ? (*closeTo)[axis] : 0.));
        }
        return sum;
    };
    const double a = away(first), b = away(second);
    return a > b ? second : first;
}

BoneRigPose::BoneRigPose(std::shared_ptr<const BoneRig> rig) : m_rig(std::move(rig))
{
    moved.resize(m_rig->bones.size());
    for (const auto& property : m_rig->properties) properties.push_back(property.value);
    m_pose.reserve(m_rig->bones.size());
    for (const auto& bone : m_rig->bones) m_pose.push_back(bone.rest);
    m_constraints.resize(m_rig->bones.size());
    m_hidden.assign(m_rig->bones.size(), 0);
    m_chainStretch.assign(m_rig->bones.size(), 0.);
    m_moved = moved;
    m_properties = properties;
    m_bends.resize(m_rig->bones.size());
    m_restOf.resize(m_rig->bones.size());
    m_segments.resize(m_rig->bones.size());
    m_fromRestSegments.resize(m_rig->bones.size());
    for (size_t bone = 0; bone < m_rig->bones.size(); ++bone)
    {
        m_shapeSizes.push_back(m_rig->bones[bone].control.size);
        m_bendRests.push_back(m_rig->bones[bone].bend.rest);
        m_bends[bone] = m_rig->bones[bone].bend.moved;
    }
    for (size_t bone = 0; bone < m_rig->bones.size(); ++bone) if (m_rig->bones[bone].bend.segments > 1) RestSegments(static_cast<int>(bone));
}

// ---- A bone below its parent ------------------------------------------------------------
BoneRigPose::Parent BoneRigPose::ParentOf(int index) const
{
    const auto& bone = m_rig->bones[index];
    Parent out;
    if (bone.parent < 0)
    {
        out.turn = dmat3(bone.rest);
        out.shift = bone.localLocation ? out.turn : dmat3(1.);
        out.place = Place(bone.rest);
        return out;
    }
    const dmat4& parentRest = m_rig->bones[bone.parent].rest;
    const dmat4& parentPose = m_pose[bone.parent];
    const dmat4 between = glm::affineInverse(parentRest) * bone.rest;
    const dmat3 pose(parentPose), offset(between);
    dmat3 carried = pose;
    if (!bone.inheritRotation) carried = Scaled(dmat3(parentRest), bone.inheritScale == BoneRig::InheritScale::Full || bone.inheritScale == BoneRig::InheritScale::FixShear ? Scale(pose) : dvec3(1.));
    switch (bone.inheritScale)
    {
    case BoneRig::InheritScale::Full: out.turn = carried * offset; break;
    case BoneRig::InheritScale::FixShear: out.turn = Orthogonal(carried * offset, false); break;
    case BoneRig::InheritScale::Aligned:
    {
        const dmat3 square = Orthogonal(pose, false);
        out.after = Scale(square);
        out.turn = (bone.inheritRotation ? Unscaled(square) : dmat3(parentRest)) * offset;
        break;
    }
    case BoneRig::InheritScale::Average: out.turn = (bone.inheritRotation ? Orthogonal(pose, true) : dmat3(parentRest)) * offset * VolumeScale(pose); break;
    case BoneRig::InheritScale::None: out.turn = (bone.inheritRotation ? Orthogonal(pose, true) : dmat3(parentRest)) * offset; break;
    case BoneRig::InheritScale::NoneLegacy: out.turn = (bone.inheritRotation ? Unscaled(pose) : dmat3(parentRest)) * offset; break;
    }
    // The place follows the parent whatever is inherited.
    out.shift = bone.localLocation ? pose * offset : pose;
    out.place = dvec3(parentPose * between[3]);
    return out;
}

dmat4 BoneRigPose::Apply(const Parent& parent, const dmat4& own)
{ return Compose(Scaled(parent.turn * dmat3(own), parent.after), parent.shift * Place(own) + parent.place); }

dmat4 BoneRigPose::Undo(const Parent& parent, const dmat4& pose)
{ return Compose(glm::inverse(parent.turn) * Scaled(dmat3(pose), 1. / parent.after), glm::inverse(parent.shift) * (Place(pose) - parent.place)); }

glm::dmat4 BoneRigPose::Unconstrained(int bone) const
{
    const Moved& own = m_moved[bone];
    return Apply(ParentOf(bone), Compose(Scaled(glm::mat3_cast(own.rotation), own.scale), m_rig->bones[bone].connected ? dvec3(0.) : own.location));
}

BoneRigPose::Moved BoneRigPose::MoveTo(int bone, const dmat4& matrix) const
{
    const dmat4 own = Undo(ParentOf(bone), matrix);
    return { Place(own), Quat(dmat3(own)), Scale(dmat3(own)) };
}

bool BoneRigPose::IsDriven(int bone, BoneRig::Channel channel) const
{
    for (const auto& driver : m_rig->drivers)
        if (driver.bone == bone && driver.target == BoneRig::Driver::Target::Channel && driver.channel == channel) return true;
    return false;
}

// ---- Spaces --------------------------------------------------------------------------------
dmat4 BoneRigPose::ToSpace(const dmat4& matrix, int bone, BoneRig::Space space, const BoneRig::Constraint& constraint, int owner) const
{
    if (space == BoneRig::Space::World) return matrix;
    if (space == BoneRig::Space::Custom) return constraint.spaceBone < 0 ? matrix : glm::affineInverse(m_pose[constraint.spaceBone]) * matrix;
    if (bone < 0) return matrix;
    if (space == BoneRig::Space::LocalWithParent) return glm::affineInverse(m_rig->bones[bone].rest) * matrix;
    const dmat4 local = Undo(ParentOf(bone), matrix);
    if (space != BoneRig::Space::LocalOwner || owner < 0) return local;
    // The same movement, seen from the owner's axes at rest.
    const dmat3 turn = glm::transpose(dmat3(m_rig->bones[owner].rest)) * dmat3(m_rig->bones[bone].rest);
    return Compose(turn * dmat3(local) * glm::transpose(turn), turn * Place(local));
}

dmat4 BoneRigPose::FromSpace(const dmat4& matrix, int bone, BoneRig::Space space, const BoneRig::Constraint& constraint) const
{
    if (space == BoneRig::Space::World) return matrix;
    if (space == BoneRig::Space::Custom) return constraint.spaceBone < 0 ? matrix : m_pose[constraint.spaceBone] * matrix;
    if (space == BoneRig::Space::LocalWithParent) return m_rig->bones[bone].rest * matrix;
    return Apply(ParentOf(bone), matrix);
}

dmat4 BoneRigPose::Target(const BoneRig::Constraint& constraint, int owner) const
{
    if (constraint.target < 0) return dmat4(1.);
    dmat4 matrix = m_pose[constraint.target];
    if (constraint.onCurve && m_rig->bones[constraint.target].bend.segments > 1) matrix = OnCurve(constraint.target, constraint.headTail);
    else if (constraint.headTail != 0.) matrix[3] += matrix[1] * (m_rig->bones[constraint.target].length * constraint.headTail);
    return ToSpace(matrix, constraint.target, constraint.targetSpace, constraint, owner);
}

// How an Action constraint's action moves the bone, part of the way through.
dmat4 BoneRigPose::Played(int bone, const BoneRig::Constraint& constraint, double part) const
{
    const auto& bones = m_rig->actions[constraint.action].bones;
    const auto found = std::find_if(bones.begin(), bones.end(), [&](const auto& item) { return item.first == bone; });
    if (found == bones.end() || found->second.empty()) return dmat4(1.);
    const auto& keys = found->second;
    const double frame = glm::mix(constraint.firstFrame, constraint.lastFrame, part);
    size_t next = 0;
    while (next < keys.size() && keys[next].frame < frame) ++next;
    const auto& to = keys[std::min(next, keys.size() - 1)];
    const auto& from = keys[next ? next - 1 : 0];
    const double span = to.frame - from.frame, amount = span > 1e-12 ? std::clamp((frame - from.frame) / span, 0., 1.) : 1.;
    const dquat turn = glm::normalize(from.rotation * (1. - amount) + to.rotation * amount);
    return Compose(Scaled(glm::mat3_cast(turn), glm::mix(from.scale, to.scale, amount)), glm::mix(from.location, to.location, amount));
}

// ---- Constraints ------------------------------------------------------------------------------
void BoneRigPose::Constrain(int bone, size_t index)
{
    using Type = BoneRig::ConstraintType;
    const auto& c = m_rig->bones[bone].constraints[index];
    const auto& state = m_constraints[bone][index];
    if (state.mute || state.influence <= 0. || c.type == Type::InverseKinematics) return;
    const dmat4 before = m_pose[bone];
    dmat4 own = ToSpace(before, bone, c.ownerSpace, c, bone);
    const bool targeted = c.type != Type::LimitLocation && c.type != Type::LimitRotation && c.type != Type::LimitScale && c.type != Type::Armature && c.type != Type::MaintainVolume;
    const dmat4 target = targeted ? Target(c, bone) : dmat4(1.);
    const Mode order = c.eulerOrder >= 0 ? static_cast<Mode>(c.eulerOrder) :
        m_rig->bones[bone].rotationMode == Mode::Quaternion || m_rig->bones[bone].rotationMode == Mode::AxisAngle ? Mode::XYZ : m_rig->bones[bone].rotationMode;
    const auto setTurn = [&](const dmat3& turn) { own = Compose(turn, Place(own)); };
    switch (c.type)
    {
    case Type::CopyLocation:
        for (int axis = 0; axis < 3; ++axis)
            if (c.use[axis]) own[3][axis] = target[3][axis] * (c.invert[axis] ? -1. : 1.) + (c.offset ? own[3][axis] : 0.);
        break;
    case Type::CopyRotation:
    {
        const dmat3 ownTurn = Unscaled(dmat3(own));
        const dvec3 mine = MatrixToAngles(ownTurn, order);
        dvec3 angles = MatrixToAngles(Orthogonal(dmat3(target), true), order, &mine);
        for (int axis = 0; axis < 3; ++axis)
        {
            if (!c.use[axis]) angles[axis] = c.mix == BoneRig::Mix::Replace || c.mix == BoneRig::Mix::Offset ? mine[axis] : 0.;
            else
            {
                if (c.mix == BoneRig::Mix::Offset)
                {
                    dvec3 single(0.);
                    single[axis] = mine[axis];
                    angles = MatrixToAngles(AnglesToMatrix(angles, order) * AnglesToMatrix(single, order), order);
                }
                if (c.invert[axis]) angles[axis] = -angles[axis];
            }
        }
        if (c.mix == BoneRig::Mix::Add) angles += mine;
        dmat3 turn = AnglesToMatrix(angles, order);
        if (c.mix == BoneRig::Mix::Before) turn = turn * ownTurn;
        if (c.mix == BoneRig::Mix::After) turn = ownTurn * turn;
        setTurn(Scaled(turn, Scale(dmat3(own))));
        break;
    }
    case Type::CopyScale:
    {
        const dvec3 mine = Scale(dmat3(own));
        dvec3 size = c.uniform ? dvec3(VolumeScale(dmat3(target))) : Scale(dmat3(target));
        for (int axis = 0; axis < 3; ++axis)
        {
            size[axis] = std::pow(size[axis], c.power);
            if (c.offset) size[axis] = c.additive ? size[axis] + mine[axis] - 1. : size[axis] * mine[axis];
            if (c.use[axis] && mine[axis] > 1e-12) own[axis] *= size[axis] / mine[axis];
        }
        break;
    }
    case Type::Action:
    case Type::CopyTransforms:
    {
        using Mix = BoneRig::Mix;
        const dmat4& goal = target;
        dmat4 other = target;
        if (c.type == Type::Action)
        {
            using Part = BoneRig::Constraint::Part;
            const double range = c.fromMaximum.x - c.fromMinimum.x;
            const double is = c.mapFrom == Part::Location ? goal[3][c.trackAxis] : c.mapFrom == Part::Scale ? Scale(dmat3(goal))[c.trackAxis] :
                glm::degrees(MatrixToAngles(Unscaled(dmat3(goal)), Mode::XYZ)[c.trackAxis]);
            other = Played(bone, c, c.usesSlider ? state.slider : std::abs(range) > 1e-12 ? std::clamp((is - c.fromMinimum.x) / range, 0., 1.) : 0.);
        }
        const dmat3 a(other), b(own);
        const auto aligned = [&](const dmat3& first, const dmat3& second) // turns and sizes each by themselves
        { return Scaled(Unscaled(first) * Unscaled(second), Scale(first) * Scale(second)); };
        if (c.mix == Mix::BeforeFull) own = other * own;
        else if (c.mix == Mix::AfterFull) own = own * other;
        else if (c.mix == Mix::Before) own = Compose(aligned(a, b), Place(other * own));
        else if (c.mix == Mix::After) own = Compose(aligned(b, a), Place(own * other));
        else if (c.mix == Mix::BeforeSplit) own = Compose(aligned(a, b), Place(other) + Place(own));
        else if (c.mix == Mix::AfterSplit) own = Compose(aligned(b, a), Place(other) + Place(own));
        else own = other;
        break;
    }
    case Type::LimitLocation:
        for (int axis = 0; axis < 3; ++axis)
        {
            if (c.use[axis]) own[3][axis] = std::max(own[3][axis], c.minimum[axis]);
            if (c.useMaximum[axis]) own[3][axis] = std::min(own[3][axis], c.maximum[axis]);
        }
        break;
    case Type::LimitRotation:
    {
        const dmat3 square = Orthogonal(dmat3(own), false);
        dvec3 angles = MatrixToAngles(Unscaled(square), order);
        for (int axis = 0; axis < 3; ++axis) if (c.use[axis]) angles[axis] = std::clamp(angles[axis], c.minimum[axis], std::max(c.minimum[axis], c.maximum[axis]));
        setTurn(Scaled(AnglesToMatrix(angles, order), Scale(square)));
        break;
    }
    case Type::LimitScale:
    {
        const dvec3 mine = Scale(dmat3(own));
        for (int axis = 0; axis < 3; ++axis)
        {
            double size = mine[axis];
            if (c.use[axis]) size = std::max(size, c.minimum[axis]);
            if (c.useMaximum[axis]) size = std::min(size, c.maximum[axis]);
            if (mine[axis] > 1e-12) own[axis] *= size / mine[axis];
        }
        break;
    }
    case Type::LimitDistance:
    {
        const dvec3 away = Place(own) - Place(target);
        const double distance = glm::length(away);
        const bool limited = c.limit == BoneRig::DistanceLimit::OnSurface || (c.limit == BoneRig::DistanceLimit::Inside ? distance > state.distance : distance < state.distance);
        if (limited && distance > 1e-12 && state.distance > 0.) own[3] = glm::dvec4(Place(target) + away * (state.distance / distance), 1.);
        break;
    }
    case Type::Floor:
    {
        const int axis = c.trackAxis % 3;
        const double side = c.trackAxis < 3 ? 1. : -1.;
        // Turned with the target, the distance also grows with it.
        const dmat3 frame = c.turnsWithTarget ? dmat3(target) : dmat3(1.);
        const double above = (glm::inverse(frame) * (Place(own) - Place(target)))[axis] - c.distance;
        if (above * side < 0.) own[3] -= glm::dvec4(frame[axis] * above, 0.);
        break;
    }
    case Type::DampedTrack: setTurn(Point(dmat3(own), c.trackAxis, Place(target) - Place(own))); break;
    case Type::LockedTrack:
    {
        const int along = c.trackAxis % 3, about = c.upAxis % 3;
        if (along == about) break;
        const int side = 3 - along - about;
        dmat3 turn = Unscaled(dmat3(own));
        const dvec3 toward = Place(target) - Place(own), flat = toward - turn[about] * glm::dot(toward, turn[about]);
        if (glm::length(flat) < 1e-9) break;
        turn[along] = glm::normalize(flat) * (c.trackAxis < 3 ? 1. : -1.);
        turn[side] = (side + 1) % 3 == along ? glm::cross(turn[along], turn[about]) : glm::cross(turn[about], turn[along]);
        setTurn(Scaled(turn, Scale(dmat3(own))));
        break;
    }
    case Type::Transformation:
    {
        using Part = BoneRig::Constraint::Part;
        const auto orderOf = [](int wanted, Mode bone) { return wanted >= 0 ? static_cast<Mode>(wanted) : bone == Mode::Quaternion || bone == Mode::AxisAngle ? Mode::XYZ : bone; };
        const Mode mode = m_rig->bones[bone].rotationMode;
        const dvec3 is = c.mapFrom == Part::Location ? Place(target) :
            c.mapFrom == Part::Scale ? Scale(dmat3(target)) : c.fromRead != BoneRig::RotationRead::Angles ?
            dvec3(PartAngles(Quat(dmat3(target)), static_cast<int>(c.fromRead) - static_cast<int>(BoneRig::RotationRead::TwistX))) :
            MatrixToAngles(Unscaled(dmat3(target)), orderOf(c.fromOrder, mode));
        dvec3 values;
        for (int axis = 0; axis < 3; ++axis)
        {
            const int from = c.mapAxis[axis];
            const double range = state.ranges[1][from] - state.ranges[0][from];
            // The value is held, not the part: a range that runs backwards then ends where Blender ends it.
            const double low = state.ranges[0][from], high = state.ranges[1][from];
            const double value = c.extrapolate ? is[from] : is[from] < low ? low : is[from] > high ? high : is[from];
            const double part = std::abs(range) > 1e-12 ? (value - low) / range : 0.;
            values[axis] = glm::mix(state.ranges[2][axis], state.ranges[3][axis], part);
        }
        const bool replace = c.mix == BoneRig::Mix::Replace, add = c.mix == BoneRig::Mix::Add;
        if (c.mapTo == Part::Location) own[3] = glm::dvec4(replace ? values : Place(own) + values, 1.);
        else if (c.mapTo == Part::Scale) own = Compose(Scaled(replace ? Unscaled(dmat3(own)) : dmat3(own), values), Place(own));
        else
        {
            const Mode angles = orderOf(c.eulerOrder, mode);
            const dmat3 was = Unscaled(dmat3(own));
            const dmat3 turn = AnglesToMatrix(add ? MatrixToAngles(was, angles) + values : values, angles);
            setTurn(Scaled(c.mix == BoneRig::Mix::Before ? turn * was : c.mix == BoneRig::Mix::After ? was * turn : turn, Scale(dmat3(own))));
        }
        break;
    }
    case Type::TrackTo:
    {
        const dvec3 forward = Normalized(Place(target) - Place(own), { 0, 1, 0 });
        const int along = c.trackAxis % 3, up = c.upAxis % 3;
        if (along == up) break;
        const int side = 3 - along - up;
        const dvec3 above = c.targetUp ? Normalized(dvec3(target[2]), { 0, 0, 1 }) : dvec3(0, 0, 1);
        dvec3 upward = above - forward * glm::dot(forward, above);
        upward = Normalized(upward, { 0, 1, 0 });
        dmat3 turn(1.);
        turn[along] = forward * (c.trackAxis < 3 ? 1. : -1.);
        turn[up] = upward;
        turn[side] = (side + 1) % 3 == along ? glm::cross(turn[along], turn[up]) : glm::cross(turn[up], turn[along]);
        setTurn(Scaled(turn, Scale(dmat3(own))));
        break;
    }
    case Type::StretchTo:
    {
        const dvec3 toward = Place(target) - Place(own);
        const dmat3 square = c.keepAxis == BoneRig::StretchAxis::SwingY ? Orthogonal(dmat3(own), false) : dmat3(own);
        const dvec3 size = Scale(square);
        if (glm::length(toward) < 1e-12 || size.y < 1e-12) break;
        const dvec3 direction = glm::normalize(toward);
        // The bone's own length counts, so that it still ends at the target when it is scaled.
        const double distance = glm::length(toward) / size.y, length = state.stretching[BoneRig::Constraint::RestLength], rest = length > 0. ? length : distance;
        const double bulge = Bulged(state.stretching, std::pow(rest / distance, state.stretching[BoneRig::Constraint::Bulge]));
        dvec3 scale(1., distance / rest, 1.);
        if (c.volume == BoneRig::Volume::XZ) scale.x = scale.z = std::sqrt(bulge);
        else if (c.volume == BoneRig::Volume::X) scale.x = bulge;
        else if (c.volume == BoneRig::Volume::Z) scale.z = bulge;
        dmat3 turn = Unscaled(square);
        if (c.keepAxis == BoneRig::StretchAxis::SwingY) turn = Point(turn, 1, direction);
        else if (c.keepAxis == BoneRig::StretchAxis::X)
        {
            const dvec3 z = Normalized(glm::cross(turn[0], direction), turn[2]);
            turn = dmat3(glm::cross(direction, z), direction, z);
        }
        else
        {
            const dvec3 x = Normalized(glm::cross(direction, turn[2]), turn[0]);
            turn = dmat3(x, direction, glm::cross(x, direction));
        }
        setTurn(Scaled(turn, size * scale));
        break;
    }
    case Type::Armature:
    {
        VolumeBlend turned(c.currentLocation ? Place(own) : Place(m_rig->bones[bone].rest));
        dmat4 sum(0.);
        double total = 0.;
        for (size_t i = 0; i < c.targets.size(); ++i)
        {
            const double weight = state.weights[i];
            if (c.targets[i].first < 0 || weight <= 0.) continue;
            Move moves[2];
            const int count = MovesAt(c.targets[i].first, turned.pivot, moves);
            for (int part = 0; part < count; ++part)
                if (c.keepVolume) turned.Add(moves[part].matrix, moves[part].rest, weight * moves[part].weight);
                else sum += moves[part].matrix * (weight * moves[part].weight);
            total += weight;
        }
        if (total > 0.) own = (c.keepVolume ? turned.Result() : sum * (1. / total)) * own;
        break;
    }
    case Type::ChildOf:
    {
        // Both the parent and the correction for it lose what is not wanted; an axis without location stays where it was.
        const Mode turnOrder = c.target < 0 || m_rig->bones[c.target].rotationMode == Mode::Quaternion || m_rig->bones[c.target].rotationMode == Mode::AxisAngle ?
            Mode::XYZ : m_rig->bones[c.target].rotationMode;
        const auto kept = [&](const dmat4& from)
        {
            dvec3 angles = MatrixToAngles(Unscaled(dmat3(from)), turnOrder), size = Scale(dmat3(from)), place = Place(from);
            bool all = true;
            for (int axis = 0; axis < 3; ++axis)
            {
                all = all && c.childRotation[axis] && c.childScale[axis] && c.childLocation[axis];
                if (!c.childRotation[axis]) angles[axis] = 0.;
                if (!c.childScale[axis]) size[axis] = 1.;
                if (!c.childLocation[axis]) place[axis] = 0.;
            }
            return all ? from : Compose(Scaled(AnglesToMatrix(angles, turnOrder), size), place);
        };
        const dvec3 was = Place(own);
        own = kept(target) * kept(c.inverse) * own;
        for (int axis = 0; axis < 3; ++axis) if (!c.childLocation[axis]) own[3][axis] = was[axis];
        break;
    }
    case Type::MaintainVolume:
    {
        const dvec3 size = Scale(dmat3(own));
        const int free = c.trackAxis % 3;
        const double whole = c.keep == BoneRig::VolumeMode::Strict ? size.x * size.y * size.z :
            c.keep == BoneRig::VolumeMode::Uniform ? size[free] * size[free] * size[free] : size[free];
        if (whole < 1e-12) break;
        for (int axis = 0; axis < 3; ++axis) if (axis != free) own[axis] *= std::sqrt(std::abs(c.power / whole));
        break;
    }
    default: break;
    }
    own = FromSpace(own, bone, c.ownerSpace, c);
    m_pose[bone] = state.influence < 1. ? Blend(before, own, state.influence) : own;
}

void BoneRigPose::EvaluateBone(int bone)
{
    if (const auto& own = m_rig->bones[bone]; own.segment >= 0) { m_pose[bone] = SegmentMove(own.parent, own.segment) * own.rest; return; }
    m_pose[bone] = Unconstrained(bone);
    const glm::dvec4 place = m_pose[bone][3];
    for (size_t i = 0; i < m_constraints[bone].size(); ++i) Constrain(bone, i);
    // A bone that hangs on the end of its parent stays there.
    if (m_rig->bones[bone].connected) m_pose[bone][3] = place;
}

// ---- Drivers --------------------------------------------------------------------------------------
double BoneRigPose::Value(const BoneRig::Variable& variable) const
{
    using Kind = BoneRig::Variable::Kind;
    if (variable.kind == Kind::Property) return m_properties[variable.property];
    const Mode own = m_rig->bones[variable.bone].rotationMode;
    const auto order = [&](int wanted) { return wanted >= 0 ? static_cast<Mode>(wanted) : own == Mode::Quaternion || own == Mode::AxisAngle ? Mode::XYZ : own; };
    if (variable.kind == Kind::Channel)
    {
        const Moved& moves = m_moved[variable.bone];
        if (variable.channel == BoneRig::Channel::Location) return moves.location[variable.axis % 3];
        if (variable.channel == BoneRig::Channel::Scale) return moves.scale[variable.axis % 3];
        if (own != Mode::Quaternion) return MatrixToAngles(glm::mat3_cast(moves.rotation), order(-1))[variable.axis % 3];
        return variable.axis == 0 ? moves.rotation.w : moves.rotation[variable.axis - 1];
    }
    const auto matrix = [&](int bone, BoneRig::Space space, bool raw)
    {
        if (raw) return Compose(Scaled(glm::mat3_cast(m_moved[bone].rotation), m_moved[bone].scale), m_moved[bone].location);
        return space == BoneRig::Space::Local ? Undo(ParentOf(bone), m_pose[bone]) : m_pose[bone];
    };
    const dmat4 first = matrix(variable.bone, variable.space, variable.raw);
    if (variable.kind == Kind::Length) return glm::length(dvec3(m_pose[variable.bone][1])) * m_rig->bones[variable.bone].length;
    if (variable.kind == Kind::Distance) return glm::distance(Place(first), Place(matrix(variable.other, variable.otherSpace, false)));
    if (variable.kind == Kind::RotationDifference)
    {
        dquat turn = glm::inverse(Quat(dmat3(first))) * Quat(dmat3(matrix(variable.other, variable.otherSpace, false)));
        return 2. * std::acos(std::clamp(std::abs(turn.w), 0., 1.));
    }
    if (variable.channel == BoneRig::Channel::Location) return first[3][variable.axis % 3];
    if (variable.channel == BoneRig::Channel::Scale) return variable.axis == 3 ? VolumeScale(dmat3(first)) : Scale(dmat3(first))[variable.axis];
    if (variable.read == BoneRig::RotationRead::Quaternion)
    {
        const dquat turn = Quat(dmat3(first));
        return (turn.w < 0. ? -1. : 1.) * (variable.axis == 3 ? turn.w : turn[variable.axis]);
    }
    if (variable.read != BoneRig::RotationRead::Angles)
        return PartAngles(Quat(dmat3(first)), static_cast<int>(variable.read) - static_cast<int>(BoneRig::RotationRead::TwistX))[variable.axis];
    return variable.axis == 3 ? 0. : MatrixToAngles(Unscaled(dmat3(first)), order(variable.order))[variable.axis];
}

void BoneRigPose::EvaluateDriver(size_t index)
{
    using Driver = BoneRig::Driver;
    const Driver& driver = m_rig->drivers[index];
    m_variables.clear();
    for (const auto& variable : driver.variables) m_variables.push_back(Value(variable));
    double value = 0.;
    if (driver.kind == Driver::Kind::Scripted) value = driver.expression.Evaluate(m_variables);
    else if (!m_variables.empty())
    {
        if (driver.kind == Driver::Kind::Minimum) value = *std::min_element(m_variables.begin(), m_variables.end());
        else if (driver.kind == Driver::Kind::Maximum) value = *std::max_element(m_variables.begin(), m_variables.end());
        else
        {
            for (const double part : m_variables) value += part;
            if (driver.kind == Driver::Kind::Average) value /= static_cast<double>(m_variables.size());
        }
    }
    if (!driver.polynomial.empty())
    {
        double sum = 0.;
        for (size_t i = driver.polynomial.size(); i-- > 0;) sum = sum * value + driver.polynomial[i];
        value = sum;
    }
    else if (!driver.keys.empty())
    {
        const auto& keys = driver.keys;
        const auto line = [&](size_t a, size_t b) { const double span = keys[b].x - keys[a].x; return span < 1e-12 ? keys[b].y : glm::mix(keys[a].y, keys[b].y, (value - keys[a].x) / span); };
        if (const double span = keys.back().x - keys.front().x; driver.cycle && span > 1e-12)
            value = value >= keys.front().x && value <= keys.back().x ? value : value - span * std::floor((value - keys.front().x) / span);
        size_t next = 0;
        while (next < keys.size() && keys[next].x < value) ++next;
        if (keys.size() == 1) value = keys[0].y;
        else if (next == 0) value = driver.extend ? line(0, 1) : keys.front().y;
        else if (next == keys.size()) value = driver.extend ? line(next - 2, next - 1) : keys.back().y;
        else value = line(next - 1, next);
    }
    value = std::clamp(value, driver.minimum, driver.maximum);
    switch (driver.target)
    {
    case Driver::Target::Influence: m_constraints[driver.bone][driver.constraint].influence = std::clamp(value, 0., 1.); break;
    case Driver::Target::Mute: m_constraints[driver.bone][driver.constraint].mute = value != 0.; break;
    case Driver::Target::Enabled: m_constraints[driver.bone][driver.constraint].mute = value == 0.; break;
    case Driver::Target::Weight: m_constraints[driver.bone][driver.constraint].weights[driver.index] = std::clamp(value, 0., 1.); break;
    case Driver::Target::Property:
    {
        const auto& property = m_rig->properties[driver.property];
        value = std::clamp(value, property.lowest, property.highest);
        m_properties[driver.property] = property.kind == BoneRig::PropertyKind::Float ? value : std::trunc(value);
        break;
    }
    case Driver::Target::Hidden: m_hidden[driver.bone] = value != 0.; break;
    case Driver::Target::Collection: break; // only what is shown
    case Driver::Target::PoleAngle: m_constraints[driver.bone][driver.constraint].poleAngle = value; break;
    case Driver::Target::LimitDistance: m_constraints[driver.bone][driver.constraint].distance = std::max(value, 0.); break;
    case Driver::Target::ChainStretch: m_chainStretch[driver.bone] = std::clamp(value, 0., .99); break;
    case Driver::Target::Slider: m_constraints[driver.bone][driver.constraint].slider = std::clamp(value, 0., 1.); break;
    case Driver::Target::Range: m_constraints[driver.bone][driver.constraint].ranges[driver.index / 3][driver.index % 3] = value; break;
    case Driver::Target::Stretch: m_constraints[driver.bone][driver.constraint].stretching[driver.index] = value; break;
    case Driver::Target::ShapeSize: m_shapeSizes[driver.bone][driver.index] = value * m_rig->bones[driver.bone].control.unit; break;
    case Driver::Target::Bend: m_bends[driver.bone][driver.index] = value; break;
    case Driver::Target::BendRest: m_bendRests[driver.bone][driver.index] = value; break;
    case Driver::Target::Channel:
    {
        Moved& moves = m_moved[driver.bone];
        if (driver.channel == BoneRig::Channel::Location) moves.location[driver.index % 3] = value;
        else if (driver.channel == BoneRig::Channel::Scale) moves.scale[driver.index % 3] = value;
        else if (const Mode mode = m_rig->bones[driver.bone].rotationMode; mode != Mode::Quaternion && mode != Mode::AxisAngle)
        {
            dvec3 angles = MatrixToAngles(glm::mat3_cast(moves.rotation), mode);
            angles[driver.index % 3] = value;
            moves.rotation = glm::quat_cast(AnglesToMatrix(angles, mode));
        }
        else if (mode == Mode::Quaternion)
        {
            (driver.index == 0 ? moves.rotation.w : moves.rotation[driver.index - 1]) = value;
            moves.rotation = glm::length(moves.rotation) > 1e-9 ? glm::normalize(moves.rotation) : dquat(1., 0., 0., 0.);
        }
        break;
    }
    }
}

void BoneRigPose::Evaluate()
{
    m_moved = moved;
    m_properties = properties;
    for (size_t bone = 0; bone < m_rig->bones.size(); ++bone)
    {
        m_pose[bone] = m_rig->bones[bone].rest;
        const auto& constraints = m_rig->bones[bone].constraints;
        m_hidden[bone] = m_rig->bones[bone].control.hidden;
        m_chainStretch[bone] = m_rig->bones[bone].ikStretch;
        m_shapeSizes[bone] = m_rig->bones[bone].control.size;
        m_bends[bone] = m_rig->bones[bone].bend.moved;
        m_bendRests[bone] = m_rig->bones[bone].bend.rest;
        m_constraints[bone].resize(constraints.size());
        for (size_t i = 0; i < constraints.size(); ++i)
        {
            auto& state = m_constraints[bone][i];
            state.influence = constraints[i].influence;
            state.mute = constraints[i].mute;
            state.poleAngle = constraints[i].poleAngle;
            state.slider = constraints[i].slider;
            state.distance = constraints[i].distance;
            state.stretching = constraints[i].stretching;
            // Never set in Blender, which then takes the length it has when the constraint is first used: as at rest.
            if (double& length = state.stretching[BoneRig::Constraint::RestLength]; length <= 0. && constraints[i].type == BoneRig::ConstraintType::StretchTo && constraints[i].target >= 0)
            {
                const auto& target = m_rig->bones[constraints[i].target];
                length = glm::distance(Place(target.rest) + dvec3(target.rest[1]) * (target.length * constraints[i].headTail), Place(m_rig->bones[bone].rest));
            }
            state.ranges[0] = constraints[i].fromMinimum;
            state.ranges[1] = constraints[i].fromMaximum;
            state.ranges[2] = constraints[i].toMinimum;
            state.ranges[3] = constraints[i].toMaximum;
            state.weights.resize(constraints[i].targets.size());
            for (size_t target = 0; target < state.weights.size(); ++target) state.weights[target] = constraints[i].targets[target].second;
        }
    }
    for (const auto& step : m_rig->order)
        if (step.kind == BoneRig::Step::Kind::Bone) EvaluateBone(step.index);
        else if (step.kind == BoneRig::Step::Kind::Driver) EvaluateDriver(step.index);
        else if (step.kind == BoneRig::Step::Kind::Bend) EvaluateBend(step.index);
        else EvaluateChain(m_rig->chains[step.index]);
}
}
