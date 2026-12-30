#include "Core/Model/Animation/BoneRigMath.h"
#include "Core/Model/Animation/BoneRigPose.h"
#include <array>

// Inverse kinematics as Blender's standard solver does it: steps along the Jacobian with selective
// damping (Buss and Kim, 2005) from the pose the chain was given, until little changes. Which of
// many answers comes out depends on every step, so the joints, limits and damping follow it closely.
namespace Engine::Model
{
using namespace BoneRigMath;
namespace
{
constexpr double LargestTurn = Pi / 4., Stiffest = .01;
// Lengths are measured in whole chains, the shortest a bone may get too; a stretch then counts this much more than a turn.
constexpr double StretchCounts = 100., ShortestBone = .001;

// ---- How far Y leans, as half-angle sines about X and Z, and the twist about it. ----
double TwistOf(const dmat3& turn) { return 2. * std::atan2(turn[2][0] - turn[0][2], turn[0][0] + turn[1][1] + turn[2][2] + 1.); }
dmat3 Twisted(double angle) { return Turned({ 0., angle, 0. }); }
dmat3 Untwisted(const dmat3& turn) { return turn * glm::transpose(Twisted(TwistOf(turn))); }
glm::dvec2 LeanOf(const dmat3& turn)
{
    const double size = 2. * (1. + turn[1].y);
    return std::abs(size) < 1e-20 ? glm::dvec2(0., 1.) : glm::dvec2(-turn[1].z, turn[1].x) / std::sqrt(size);
}
dmat3 Leaning(const glm::dvec2& lean)
{
    const double sine = glm::dot(lean, lean);
    return glm::mat3_cast(dquat(sine >= 1. ? 0. : -std::sqrt(1. - sine), lean.x, 0., lean.y));
}
double AngleAbout(const dmat3& turn, int axis)
{
    if (axis == 1) return TwistOf(turn);
    return axis == 0 ? -std::atan2(turn[2][1], turn[2][2]) : -std::atan2(turn[1][0], turn[0][0]);
}

struct Range
{
    bool on = false;
    double least = 0., most = 0.;
    bool Hold(double& value) const
    {
        if (!on || (value >= least && value <= most)) return false;
        value = value > most ? most : least;
        return true;
    }
};
// Both together make a quarter of an ellipse on each side.
bool HoldInCone(glm::dvec2& lean, const Range& x, const Range& z)
{
    glm::dvec2 at = glm::abs(lean);
    const glm::dvec2 side(lean.x < 0. ? -x.least : x.most, lean.y < 0. ? -z.least : z.most);
    if (std::abs(side.x) < 1e-20 || std::abs(side.y) < 1e-20)
    {
        if (at.x <= side.x && at.y <= side.y) return false;
        at = glm::min(at, side);
    }
    else
    {
        const glm::dvec2 part = at / side;
        const double beyond = glm::dot(part, part);
        if (beyond <= 1.) return false;
        at /= std::sqrt(beyond);
    }
    lean = { lean.x < 0. ? -at.x : at.x, lean.y < 0. ? -at.y : at.y };
    return true;
}

// ---- A bone's joint: what may turn decides what kind it is. ----
struct Joint
{
    enum class Kind { Still, Hinge, Elbow, Swing, Ball } kind = Kind::Still;
    int hinge = 0;                          // Hinge and Elbow: the axis; an elbow also twists about Y
    std::array<int, 3> axes {};             // of each way it turns
    int ways = 0;
    double weight[4] {};                    // of each way, and of the stretch
    Range range[3];                         // X and Z of Swing and Ball: half-angle sines
    dmat3 rest { 1. }, first { 1. }, own { 1. }, next { 1. };
    double angle = 0., twist = 0., axisTwist = 0., nextAngle = 0., nextTwist = 0.;
    bool stopped[4] {};
    dvec3 held { 0. };                      // lean and twist where it stopped
    // The stretch
    bool stretches = false;
    double length = 0., extended = 0., nextExtended = 0.;
    dvec3 gap { 0. };                       // from the end of the bone before
    dmat3 turn { 1. };                      // where it is now
    dvec3 start { 0. }, end { 0. };

    void Set(const BoneRig::Bone& bone, const dmat3& basis)
    {
        const bool x = !bone.ikLock[0], y = !bone.ikLock[1], z = !bone.ikLock[2];
        ways = 0;
        for (int axis = 0; axis < 3; ++axis) if (!bone.ikLock[axis]) axes[ways++] = axis;
        kind = ways == 3 ? Kind::Ball : ways == 1 ? Kind::Hinge : ways == 0 ? Kind::Still : y ? Kind::Elbow : Kind::Swing;
        hinge = kind == Kind::Hinge ? axes[0] : x ? 0 : 2;
        if (kind == Kind::Elbow) axes = { hinge, 1, 0 };
        for (int way = 0; way < ways; ++way) weight[way] = 1. - std::min(bone.ikStiffness[axes[way]], 1. - Stiffest);
        const bool leans = kind == Kind::Swing || kind == Kind::Ball;
        for (int axis = 0; axis < 3; ++axis)
        {
            if (!bone.ikLimited[axis] || bone.ikMinimum[axis] > bone.ikMaximum[axis]) continue;
            const double least = std::clamp(bone.ikMinimum[axis], -Pi, Pi), most = std::clamp(bone.ikMaximum[axis], -Pi, Pi);
            range[axis] = leans && axis != 1 ? Range { true, -std::sin(most * .5), -std::sin(least * .5) } : Range { true, least, most };
        }
        (void)z;
        first = own = basis;
        switch (kind)
        {
        case Kind::Swing: own = Untwisted(own); break;
        case Kind::Hinge: angle = AngleAbout(own, hinge); own = Hinged(angle); break;
        // As Blender: the angle with the twist still in it, and `axisTwist` stays 0 until the first step.
        case Kind::Elbow: twist = TwistOf(own); angle = AngleAbout(own, hinge); own = Hinged(angle) * Twisted(twist); break;
        default: break;
        }
    }
    dmat3 Hinged(double by) const { return Turned({ hinge == 0 ? by : 0., hinge == 1 ? by : 0., hinge == 2 ? by : 0. }); }
    dvec3 Axis(int way) const
    {
        if (kind != Kind::Elbow || way == 1) return turn[axes[way]];
        return turn * (glm::transpose(Twisted(axisTwist)) * dvec3(hinge == 0, 0., hinge == 2));
    }

    // Takes the step to `next`. What is stopped by a limit, and how far it got.
    void Try(const double* change, bool* limited, dvec3& reached)
    {
        limited[0] = limited[1] = limited[2] = false;
        reached = dvec3(0.);
        next = own;
        if (kind == Kind::Still) return;
        if (kind == Kind::Hinge || kind == Kind::Elbow)
        {
            if (!stopped[0])
            {
                nextAngle = angle + change[0];
                limited[0] = range[hinge].Hold(nextAngle);
                reached[0] = nextAngle - angle;
            }
            if (kind == Kind::Elbow && !stopped[1])
            {
                nextTwist = twist + change[1];
                limited[1] = range[1].Hold(nextTwist);
                reached[1] = nextTwist - twist;
            }
            return;
        }
        if (stopped[0] && stopped[1] && (kind == Kind::Swing || stopped[2])) { next = keep; return; }
        const bool ball = kind == Kind::Ball;
        next = own * Turned(ball ? dvec3(change[0], change[1], change[2]) : dvec3(change[0], 0., change[1]));
        if (!ball) next = Untwisted(next);
        const bool x = range[0].on, y = ball && range[1].on, z = range[2].on;
        if (!x && !y && !z) return;
        const int side = ball ? 2 : 1;      // the way that Z is
        glm::dvec2 lean = LeanOf(next);
        double around = ball ? TwistOf(next) : 0.;
        if (ball)
        {
            if (stopped[0]) lean.x = held.x;
            if (stopped[1]) around = held.y;
            if (stopped[2]) lean.y = held.z;
        }
        if (y) limited[1] = range[1].Hold(around);
        if (x && z) limited[0] = limited[side] = HoldInCone(lean, range[0], range[2]);
        // Blender passes over a limit on one side only when the bone cannot twist.
        else if (ball && x) limited[0] = range[0].Hold(lean.x);
        else if (ball && z) limited[side] = range[2].Hold(lean.y);
        const bool any = limited[0] || limited[1] || limited[2];
        if (!any && !(ball && (stopped[0] || stopped[1] || stopped[2]))) return;
        next = Leaning(lean) * Twisted(around);
        keep = next;
        if (!any) return;
        reached = AxisAngle(glm::transpose(own) * next);
        if (!ball) { reached[1] = reached[2]; reached[2] = 0.; return; }
        if (!(stopped[0] || stopped[2]) && (limited[0] || limited[2])) { held.x = lean.x; held.z = lean.y; }
        if (!stopped[1] && limited[1]) held.y = around;
    }
    dmat3 keep { 1. };                      // the last place worked out, for a joint that is stopped altogether
    // The ways that stop together with one.
    std::array<bool, 3> With(int way) const
    {
        if (kind == Kind::Swing) return { true, true, false };
        if (kind == Kind::Ball && way != 1) return { true, false, true };
        return { way == 0, way == 1, way == 2 };
    }
    void Take()
    {
        if (kind == Kind::Hinge) { angle = nextAngle; own = Hinged(angle); }
        else if (kind == Kind::Elbow) { angle = nextAngle; twist = axisTwist = nextTwist; own = Hinged(angle) * Twisted(twist); }
        else own = next;
        extended = nextExtended;
        for (bool& stop : stopped) stop = false;
    }
};

using Column = std::array<double, 6>;
double Norm(const Column& column, int size)
{
    double sum = 0.;
    for (int part = 0; part < size; part += 3) sum += std::sqrt(column[part] * column[part] + column[part + 1] * column[part + 1] + column[part + 2] * column[part + 2]);
    return sum;
}

// Change = pseudoinverse of the columns times what is missing, damped for each direction by itself.
void Step(const std::vector<Column>& columns, const std::vector<double>& weights, const Column& missing, int size, std::vector<double>& change)
{
    // The rows are turned against each other until they are square: each is then a direction the end can
    // move in, as long as its singular value. A direction nothing moves in comes out as nothing, not as noise.
    static thread_local std::vector<Column> turned;
    turned = columns;
    Column directions[6] {};
    for (int i = 0; i < size; ++i) directions[i][i] = 1.;
    for (int sweep = 0; sweep < 30; ++sweep)
    {
        bool square = true;
        for (int p = 0; p < size - 1; ++p)
            for (int q = p + 1; q < size; ++q)
            {
                double pp = 0., qq = 0., pq = 0.;
                for (const auto& column : turned) { pp += column[p] * column[p]; qq += column[q] * column[q]; pq += column[p] * column[q]; }
                if (std::abs(pq) <= 1e-15 * std::sqrt(pp * qq) || std::abs(pq) < 1e-60) continue;
                square = false;
                const double theta = (qq - pp) / (2. * pq);
                const double t = (theta >= 0. ? 1. : -1.) / (std::abs(theta) + std::sqrt(theta * theta + 1.)), c = 1. / std::sqrt(t * t + 1.), s = t * c;
                const auto turn = [&](double& a, double& b) { const double was = a; a = c * was - s * b; b = s * was + c * b; };
                for (auto& column : turned) turn(column[p], column[q]);
                for (int i = 0; i < size; ++i) turn(directions[p][i], directions[q][i]);
            }
        if (square) break;
    }
    change.assign(columns.size(), 0.);
    for (int direction = 0; direction < size; ++direction)
    {
        double singular = 0., alpha = 0.;
        for (const auto& column : turned) singular += column[direction] * column[direction];
        singular = std::sqrt(singular);
        if (singular <= 1e-10) continue;
        for (int i = 0; i < size; ++i) alpha += directions[direction][i] * missing[i];
        alpha /= singular;
        double most = 0., moves = 0.;
        for (size_t j = 0; j < columns.size(); ++j)
        {
            const double v = turned[j][direction] / singular;
            moves += std::abs(v) * Norm(columns[j], size);
            most = std::max(most, std::abs(v * alpha) * std::sqrt(weights[j]));
        }
        moves /= singular;
        const double reach = Norm(directions[direction], size), allowed = reach < moves ? LargestTurn * reach / moves : LargestTurn;
        const double damping = allowed < most ? allowed / most : 1.;
        // A fifth less than all of it, so that limits do not make it swing back and forth.
        for (size_t j = 0; j < columns.size(); ++j) change[j] += .8 * std::min(damping / weights[j], 1.) * alpha * turned[j][direction] / singular;
    }
    double most = 0.;
    for (size_t j = 0; j < change.size(); ++j) { change[j] *= weights[j]; most = std::max(most, std::abs(change[j])); }
    if (most > LargestTurn) for (double& value : change) value *= LargestTurn / (LargestTurn + most);
}
}

void BoneRigPose::EvaluateChain(const BoneRig::Chain& chain)
{
    for (const int bone : chain.bones) EvaluateBone(bone);
    const BoneRig::Constraint* ik = nullptr;
    double influence = 1., poleAngle = 0.;
    const auto& tip = m_rig->bones[chain.tip];
    for (size_t i = 0; i < tip.constraints.size() && !ik; ++i)
        if (const auto& state = m_constraints[chain.tip][i]; tip.constraints[i].type == BoneRig::ConstraintType::InverseKinematics && !state.mute && state.influence > 0.)
        { ik = &tip.constraints[i]; influence = std::min(state.influence, 1.); poleAngle = state.poleAngle; }
    if (!ik || (!ik->useLocation && !ik->useRotation)) return;

    // Everything below is in the space of the first bone's parent, without its scale, from where the chain begins.
    static thread_local std::vector<Joint> joints;
    const size_t count = chain.bones.size();
    joints.assign(count, {});
    const int before = m_rig->bones[chain.bones[0]].parent;
    const dmat4 root = Compose(before >= 0 ? Unscaled(dmat3(m_pose[before])) : dmat3(1.), Place(m_pose[chain.bones[0]]));
    const dmat4 toRoot = glm::affineInverse(root);
    double total = 0.;
    size_t parts = count, ways = 0;         // a stretch counts as a part of its own
    for (size_t i = 0; i < count; ++i)
    {
        const auto& bone = m_rig->bones[chain.bones[i]];
        const dmat4& pose = m_pose[chain.bones[i]];
        Joint& joint = joints[i];
        const dmat3 fromParent = glm::inverse(bone.parent >= 0 ? Unscaled(dmat3(m_pose[bone.parent])) : dmat3(1.));
        joint.rest = bone.parent >= 0 ? glm::transpose(dmat3(m_rig->bones[bone.parent].rest)) * dmat3(bone.rest) : dmat3(bone.rest);
        joint.length = bone.length * glm::length(dvec3(pose[1]));
        if (i) joint.gap = fromParent * (Place(pose) - (Place(m_pose[bone.parent]) + dvec3(m_pose[bone.parent][1]) * m_rig->bones[bone.parent].length));
        joint.Set(bone, glm::transpose(joint.rest) * fromParent * Unscaled(dmat3(pose)));
        const double gives = m_chainStretch[chain.bones[i]];
        joint.stretches = ik->stretch && gives > 0.;
        if (joint.stretches) { joint.weight[3] = std::max(gives * gives, Stiffest); ++parts; }
        ways += joint.ways + joint.stretches;
        total += joint.length + glm::length(joint.gap);
    }
    if (total < 1e-9 || !ways) return;
    const auto place = [&](const dmat3& swung)
    {
        for (size_t i = 0; i < count; ++i)
        {
            Joint& joint = joints[i];
            const dmat3 above = i ? joints[i - 1].turn : swung;
            joint.start = i ? joints[i - 1].end + above * joint.gap : dvec3(0.);
            joint.turn = above * joint.rest * joint.own;
            joint.end = joint.start + joint.turn[1] * (joint.length + joint.extended);
        }
    };
    dmat3 swung(1.);                        // by the pole, all of the chain
    place(swung);

    // ---- The goal ----
    const dmat4 target = toRoot * (ik->target >= 0 ? m_pose[ik->target] : dmat4(1.));
    dvec3 goal = Place(target);
    dmat3 goalTurn = Unscaled(dmat3(target));
    const bool poled = ik->pole > -2 && ik->useLocation;
    if (!poled && influence < 1.)
    {
        // With less influence the goal is nearer to where the chain ends anyway.
        const int last = chain.bones.back();
        const dmat4 end = toRoot * m_pose[last];
        goal = glm::mix(Place(end) + dvec3(end[1]) * m_rig->bones[last].length, goal, influence);
        goalTurn = glm::mat3_cast(glm::slerp(Quat(dmat3(end)), Quat(goalTurn), influence));
    }
    if (poled)
    {
        const dvec3 along = Normalized(joints.back().end), wanted = Normalized(goal);
        const dvec3 up = Normalized(Place(toRoot * (ik->pole >= 0 ? m_pose[ik->pole] : dmat4(1.))));
        const dvec3 chainUp = joints[0].turn[0] * std::cos(poleAngle) + joints[0].turn[2] * std::sin(poleAngle);
        const auto frame = [](const dvec3& direction, const dvec3& upward)
        { const dvec3 side = Normalized(glm::cross(direction, upward)); return dmat3(side, glm::cross(side, direction), -direction); };
        const dmat3 to = frame(wanted, up), from = frame(along, chainUp);
        if (std::abs(glm::determinant(to)) > .5 && std::abs(glm::determinant(from)) > .5) swung = to * glm::transpose(from);
    }

    // ---- The steps ----
    const double weights = (ik->useLocation ? ik->weight : 0.) + (ik->useRotation ? ik->turnWeight : 0.);
    if (weights < 1e-9) return;
    const double pull = ik->useLocation ? std::sqrt(ik->weight / weights) : 0., turnPull = ik->useRotation ? std::sqrt(ik->turnWeight / weights) : 0.;
    const int turnPart = ik->useLocation ? 3 : 0, size = turnPart + (ik->useRotation ? 3 : 0);
    const double reach = total / static_cast<double>(parts * 2);
    static thread_local std::vector<Column> columns;
    static thread_local std::vector<double> wayWeights, change;
    for (int iteration = 0; iteration < ik->iterations; ++iteration)
    {
        place(swung);
        const dvec3 end = joints.back().end;
        Column missing {};
        const auto put = [](Column& column, int at, const dvec3& value) { for (int i = 0; i < 3; ++i) column[at + i] = value[i]; };
        if (ik->useLocation)
        {
            dvec3 step = goal - end;
            if (const double length = glm::length(step); length > reach) step *= reach / length;
            put(missing, 0, step * (pull / total)); // the whole chain is one long
        }
        if (ik->useRotation)
        {
            const dmat3 left = goalTurn * glm::transpose(joints.back().turn);
            put(missing, turnPart, dvec3(left[1][2] - left[2][1], left[2][0] - left[0][2], left[0][1] - left[1][0]) * (.5 * turnPull));
        }
        columns.clear();
        wayWeights.clear();
        for (const Joint& joint : joints)
        {
            for (int way = 0; way < joint.ways; ++way)
            {
                Column column {};
                const dvec3 axis = joint.Axis(way) * std::sqrt(joint.weight[way]);
                if (ik->useLocation) put(column, 0, glm::cross(axis, (end - joint.start) / total) * pull);
                if (ik->useRotation) put(column, turnPart, axis * turnPull);
                columns.push_back(column);
                wayWeights.push_back(joint.weight[way]);
            }
            if (!joint.stretches) continue;
            Column column {};
            if (ik->useLocation) put(column, 0, joint.turn[1] * (std::sqrt(joint.weight[3]) * pull));
            columns.push_back(column);
            wayWeights.push_back(joint.weight[3]);
        }
        double largest = 0.;
        for (bool again = true; again;)
        {
            again = false;
            Step(columns, wayWeights, missing, size, change);
            // What a limit stops stays there, the nearest one first, and the others are worked out again.
            const auto stop = [&](size_t column, double reached)
            {
                for (int i = 0; i < size; ++i) missing[i] -= columns[column][i] * reached;
                columns[column] = {};
                again = true;
            };
            struct { Joint* joint = nullptr; size_t first = 0; int way = 0; dvec3 reached { 0. }; } nearest;
            double least = 1e10;
            const auto stopJoint = [&](Joint& joint, size_t first, int way, const dvec3& reached)
            {
                const auto with = joint.With(way);
                for (int other = 0; other < joint.ways; ++other) if (with[other]) { joint.stopped[other] = true; stop(first + other, reached[other]); }
            };
            size_t first = 0;
            for (Joint& joint : joints)
            {
                bool limited[3];
                dvec3 reached;
                joint.Try(change.data() + first, limited, reached);
                for (int way = 0; way < joint.ways; ++way)
                {
                    if (!limited[way] || joint.stopped[way]) continue;
                    const double by = std::abs(reached[way]);
                    if (by < 1e-20) stopJoint(joint, first, way, reached);
                    else if (by < least) { least = by; nearest = { &joint, first, way, reached }; }
                }
                first += joint.ways;
                if (!joint.stretches) continue;
                if (!joint.stopped[3])
                {
                    joint.nextExtended = joint.extended + change[first] * total;
                    if (joint.length + joint.nextExtended < ShortestBone * total)
                    {
                        joint.nextExtended = ShortestBone * total - joint.length;
                        const double reachedBy = (joint.nextExtended - joint.extended) / total, by = std::abs(reachedBy);
                        if (by < 1e-20) { joint.stopped[3] = true; stop(first, reachedBy); }
                        else if (by < least) { least = by; nearest = { &joint, first, 3, dvec3(reachedBy) }; }
                    }
                }
                ++first;
            }
            if (!nearest.joint) continue;
            if (nearest.way == 3) { nearest.joint->stopped[3] = true; stop(nearest.first, nearest.reached.x); }
            else stopJoint(*nearest.joint, nearest.first, nearest.way, nearest.reached);
            largest = std::max(largest, least);
        }
        size_t at = 0;
        for (Joint& joint : joints)
        {
            for (int way = 0; way < joint.ways; ++way) largest = std::max(largest, std::abs(change[at++]));
            if (joint.stretches) largest = std::max(largest, std::abs(change[at++]) * StretchCounts);
            joint.Take();
        }
        if (largest < 1e-3 && iteration > 10) break;
    }

    // ---- Back to the bones: each turned and stretched where the ones before put it. ----
    static thread_local std::vector<dmat4> below;
    below.clear();
    for (size_t i = 0; i < count; ++i)
        below.push_back(i ? glm::affineInverse(m_pose[chain.bones[i - 1]]) * m_pose[chain.bones[i]] : m_pose[chain.bones[i]]);
    double stretchedBefore = 1.;
    for (size_t i = 0; i < count; ++i)
    {
        const Joint& joint = joints[i];
        dmat3 turn = joint.own;
        if (!i) turn = glm::transpose(joint.rest) * swung * joint.rest * turn;
        turn = glm::transpose(joint.first) * turn;
        const double stretched = joint.length > 1e-12 ? 1. + joint.extended / joint.length : 1.;
        turn *= stretched / stretchedBefore; // evenly
        stretchedBefore = stretched;
        // With a pole it is the result that has less influence, not the goal.
        if (poled && influence < 1.)
            turn = Scaled(glm::mat3_cast(glm::slerp(dquat(1., 0., 0., 0.), Quat(turn), influence)), glm::mix(dvec3(1.), Scale(turn), influence));
        // The bone is turned as if it were scaled evenly, by its length, and gets its X and Z scale back afterwards.
        const dmat4 now = (i ? m_pose[chain.bones[i - 1]] : dmat4(1.)) * below[i];
        const dvec3 scale = Scale(dmat3(now)), changed = Scale(turn);
        dmat3 pose = Unscaled(dmat3(now)) * scale.y * turn;
        pose[0] = Normalized(pose[0], { 1, 0, 0 }) * (scale.x * changed.x);
        pose[2] = Normalized(pose[2], { 0, 0, 1 }) * (scale.z * changed.z);
        m_pose[chain.bones[i]] = Compose(pose, Place(now));
    }
}
}
