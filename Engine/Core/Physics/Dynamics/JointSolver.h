#pragma once

// The joint solver as templates over the solver's body, for World.cpp only.
#include "Core/Physics/Dynamics/Solver.h"

namespace Engine::Dynamics
{
inline void Joint::Prepare(int indexA, int indexB)
{
    solverA = indexA;
    solverB = indexB;
    const auto side = [](const Body* body, const Pose& frame, Side& out)
    {
        out.anchor = body ? frame.p - body->m_localCenter : Vec3(0.f);
        out.body = body ? body->m_stepStart.q : Quat(1.f, 0.f, 0.f, 0.f);
        out.frame = frame.q;
        return body ? body->m_center : frame.p;   // the world: its anchor is the center
    };
    const Vec3 a = side(settings.a, settings.frameA, m_a);
    m_apart = side(settings.b, settings.frameB, m_b) - a;
}

template <class SolverBody> void Joint::Build(const SolverBody* bodies, float h, const Softness& soft)
{
    const SolverBody& a = bodies[solverA];
    const SolverBody& b = bodies[solverB];
    const Quat bodyA = a.dq * m_a.body, bodyB = b.dq * m_b.body;
    const Quat frameA = bodyA * m_a.frame, frameB = bodyB * m_b.frame;
    m_rA = Rotate(bodyA, m_a.anchor);
    m_rB = Rotate(bodyB, m_b.anchor);
    m_soft = soft;
    const Vec3 d = m_apart + b.dp - a.dp + m_rB - m_rA;
    const Mat3 axesA = glm::mat3_cast(frameA), axesB = glm::mat3_cast(frameB);
    const Vec3 inverseMass = a.inverseMass + b.inverseMass;
    m_rowCount = 0;
    m_linearBlock = m_angularBlock = false;

    const auto addRow = [&](int slot, const Vec3& u, const Vec3& armA, const Vec3& armB) -> Row&
    {
        Row& row = m_rows[m_rowCount++];
        row.u = u;
        row.armA = armA;
        row.armB = armB;
        row.turnA = a.inverseInertia * armA;
        row.turnB = b.inverseInertia * armB;
        const float k = glm::dot(u * u, inverseMass) + glm::dot(armA, row.turnA) + glm::dot(armB, row.turnB);
        row.mass = k > 1e-12f ? 1.f / k : 0.f;
        row.bias = 0.f;
        row.massScale = 1.f;
        row.impulseScale = 0.f;
        row.least = -FLT_MAX;
        row.most = FLT_MAX;
        row.relax = false;
        row.impulse = &m_rowImpulse[slot];
        return row;
    };
    const auto hold = [&](Row& row, float error)
    {
        row.bias = soft.bias * error;
        row.massScale = soft.mass;
        row.impulseScale = soft.impulse;
        row.relax = true;
    };
    // One axis with limits, spring and motor. position: where b is along it.
    const auto axis = [&](int slot, const Vec3& u, const Vec3& armA, const Vec3& armB, float position, float lower, float upper)
    {
        if (lower > upper) { m_rowImpulse[slot] = 0.f; return; }
        if (upper - lower < 1e-6f) return hold(addRow(slot, u, armA, armB), position - .5f * (lower + upper));
        const bool low = position - lower < upper - position;
        const float gap = low ? position - lower : upper - position;
        if (m_side[slot] != (low ? 1.f : -1.f)) { m_side[slot] = low ? 1.f : -1.f; m_rowImpulse[slot] = 0.f; }
        Row& row = addRow(slot, u, armA, armB);
        (low ? row.most : row.least) = low ? FLT_MAX : -FLT_MAX;
        (low ? row.least : row.most) = 0.f;
        if (gap > 0.f) row.bias = (low ? gap : -gap) / h;   // free up to the limit
        else hold(row, low ? gap : -gap);
    };
    const auto spring = [&](int slot, const Vec3& u, const Vec3& armA, const Vec3& armB, float position, float stiffness, float damping)
    {
        if (stiffness <= 0.f && damping <= 0.f) return;
        Row& row = addRow(slot, u, armA, armB);
        if (row.mass <= 0.f) { --m_rowCount; return; }
        const float c = settings.dampingIsRatio ? 2.f * damping * std::sqrt(stiffness * row.mass) : damping;
        const float gamma = 1.f / (h * (c + h * stiffness));
        row.bias = position * h * stiffness * gamma;
        row.mass = 1.f / (1.f / row.mass + gamma);
        row.impulseScale = gamma * row.mass;
    };
    const auto motor = [&](int slot, const Vec3& u, const Vec3& armA, const Vec3& armB, float speed, float strength)
    {
        Row& row = addRow(slot, u, armA, armB);
        row.bias = -speed;
        row.least = -strength * h;
        row.most = strength * h;
    };
    const auto linear = [&](int i, const auto& use)
    {
        const Vec3 u = axesA[i];
        use(u, glm::cross(m_rA + d, u), glm::cross(m_rB, u), glm::dot(d, u));
    };
    const Vec3 none(0.f);
    // Holds the direction x of both frames together: two rows across it.
    const auto align = [&](const Vec3& x, const Vec3& other, const Vec3& y, const Vec3& z)
    {
        const Vec3 error = glm::cross(x, other);
        hold(addRow(7 + 9, none, y, y), glm::dot(error, y));
        hold(addRow(7 + 10, none, z, z), glm::dot(error, z));
    };

    const JointSettings& s = settings;
    bool pointLocked = true;
    switch (s.type)
    {
    case JointType::Fixed: m_angularBlock = true; break;
    case JointType::Point: break;
    case JointType::Hinge:
    {
        const Vec3 z = axesA[2];
        const float angle = std::atan2(glm::dot(glm::cross(axesA[0], axesB[0]), z), glm::dot(axesA[0], axesB[0]));
        if (s.angularMotor) motor(13, none, z, z, s.angularSpeed, s.angularTorque);
        axis(9, none, z, z, angle, s.angularLower.z, s.angularUpper.z);
        align(z, axesB[2], axesA[0], axesA[1]);
        break;
    }
    case JointType::Slider:
    {
        pointLocked = false;
        const Vec3 x = axesA[0];
        const float angle = std::atan2(glm::dot(glm::cross(axesA[1], axesB[1]), x), glm::dot(axesA[1], axesB[1]));
        if (s.angularMotor) motor(13, none, x, x, -s.angularSpeed, s.angularTorque);   // Bullet's direction, which saved scenes rely on
        axis(7, none, x, x, angle, s.angularLower.x, s.angularUpper.x);
        align(x, axesB[0], axesA[1], axesA[2]);
        for (int i = 0; i < 3; ++i)
            linear(i, [&](const Vec3& u, const Vec3& armA, const Vec3& armB, float position)
            {
                if (i == 0 && s.linearMotor) motor(6, u, armA, armB, s.linearSpeed, s.linearForce);
                axis(i, u, armA, armB, position, i ? 0.f : s.linearLower.x, i ? 0.f : s.linearUpper.x);
            });
        break;
    }
    case JointType::ConeTwist:
    {
        Quat relative = glm::conjugate(frameA) * frameB;
        if (relative.w < 0.f) relative = -relative;
        if (s.poseMotor)
        {
            // Toward the target as fast as the torque allows, without passing it.
            const Vec3 error = Rotate(frameA, RotationBetween(s.poseTarget, relative));
            for (int i = 0; i < 3; ++i)
                motor(10 + i, none, axesA[i], axesA[i], -glm::dot(error, axesA[i]) * .2f / h, s.poseTorque);
        }
        const float length = std::sqrt(relative.w * relative.w + relative.x * relative.x);
        const Quat twist = length > 1e-6f ? Quat(relative.w / length, relative.x / length, 0.f, 0.f) : Quat(1.f, 0.f, 0.f, 0.f);
        const Quat swing = relative * glm::conjugate(twist);
        const float twistAngle = 2.f * std::atan2(twist.x, twist.w);
        const float along = glm::dot(axesA[0], axesB[0]);
        const Vec3 twistAxis = along > -.99f ? (axesA[0] + axesB[0]) / (1.f + along) : axesB[0];
        axis(7, none, twistAxis, twistAxis, twistAngle, -s.twist, s.twist);
        const float sine = std::sqrt(swing.y * swing.y + swing.z * swing.z);
        const float swingAngle = 2.f * std::atan2(sine, std::abs(swing.w));
        constexpr float Tight = .02f;
        const bool tightY = s.swingY < Tight, tightZ = s.swingZ < Tight;
        if (tightY || tightZ)
        {
            const float scale = sine > 1e-6f ? (swing.w < 0.f ? -swingAngle : swingAngle) / sine : 2.f;
            axis(8, none, axesA[1], axesA[1], swing.y * scale, -s.swingY, s.swingY);
            axis(9, none, axesA[2], axesA[2], swing.z * scale, -s.swingZ, s.swingZ);
        }
        else if (sine > 1e-4f)
        {
            const float sign = swing.w < 0.f ? -1.f : 1.f, y = sign * swing.y / sine, z = sign * swing.z / sine;
            const float limit = 1.f / std::sqrt(y * y / (s.swingY * s.swingY) + z * z / (s.swingZ * s.swingZ));
            if (limit < 3.14f)
            {
                const Vec3 u = axesA[1] * y + axesA[2] * z;
                axis(14, none, u, u, swingAngle, -FLT_MAX, limit);
            }
        }
        break;
    }
    case JointType::SixDof:
    {
        // R = Rz Ry Rx takes frame B to frame A; the counted angles are its negatives.
        const Vec3 x = axesB[0], z = axesA[2];
        Vec3 y = glm::cross(z, x);
        const float straight = glm::length(y);
        y = straight > 1e-4f ? y / straight : axesA[1];
        const auto element = [&](int row, int column) { return glm::dot(axesA[row], axesB[column]); };
        const Vec3 angles(-std::atan2(element(2, 1), element(2, 2)), std::asin(std::clamp(element(2, 0), -1.f, 1.f)),
            -std::atan2(element(1, 0), element(0, 0)));
        const bool allLocked = s.angularLower == Vec3(0.f) && s.angularUpper == Vec3(0.f);
        if (allLocked) m_angularBlock = true;
        else
        {
            // The turn about each axis alone, whatever the other two are.
            const Vec3 jx = glm::cross(y, z), jz = glm::cross(x, y);
            const float gx = std::max(glm::dot(x, jx), .1f), gz = std::max(glm::dot(z, jz), .1f);
            const Vec3 turns[3] = { -jx / gx, -y, -jz / gz };
            for (int i = 0; i < 3; ++i)
            {
                spring(10 + i, none, turns[i], turns[i], angles[i], s.angularStiffness[i], s.angularDamping[i]);
                axis(7 + i, none, turns[i], turns[i], angles[i], s.angularLower[i], s.angularUpper[i]);
            }
        }
        pointLocked = s.linearLower == Vec3(0.f) && s.linearUpper == Vec3(0.f);
        if (!pointLocked)
            for (int i = 0; i < 3; ++i)
                linear(i, [&](const Vec3& u, const Vec3& armA, const Vec3& armB, float position)
                {
                    spring(3 + i, u, armA, armB, position, s.linearStiffness[i], s.linearDamping[i]);
                    axis(i, u, armA, armB, position, s.linearLower[i], s.linearUpper[i]);
                });
        break;
    }
    }
    if (m_angularBlock)
    {
        m_angularError = RotationBetween(frameA, frameB);
        const Mat3 k = a.inverseInertia + b.inverseInertia;
        const float trace = k[0][0] + k[1][1] + k[2][2];
        m_angularMass = trace > 0.f ? glm::inverse(k + Mat3(1e-6f * trace)) : Mat3(0.f);
    }
    if (pointLocked)
    {
        m_linearBlock = true;
        m_linearError = d;
        const Mat3 sa = Skew(m_rA), sb = Skew(m_rB);
        Mat3 k = Mat3(inverseMass.x, 0, 0, 0, inverseMass.y, 0, 0, 0, inverseMass.z);
        k -= sa * a.inverseInertia * sa + sb * b.inverseInertia * sb;
        const float trace = k[0][0] + k[1][1] + k[2][2];
        m_linearMass = trace > 0.f ? glm::inverse(k + Mat3(1e-7f * trace)) : Mat3(0.f);
    }
}

template <class SolverBody> void Joint::WarmStart(SolverBody* bodies, int dynamicCount) const
{
    Vec3 push(0.f), turnA(0.f), turnB(0.f);
    if (m_linearBlock)
    {
        push = m_linearImpulse;
        turnA = glm::cross(m_rA, m_linearImpulse);
        turnB = glm::cross(m_rB, m_linearImpulse);
    }
    if (m_angularBlock) { turnA += m_angularImpulse; turnB += m_angularImpulse; }
    for (int i = 0; i < m_rowCount; ++i)
    {
        const Row& row = m_rows[i];
        push += row.u * *row.impulse;
        turnA += row.armA * *row.impulse;
        turnB += row.armB * *row.impulse;
    }
    if (solverA < dynamicCount)
    {
        SolverBody& a = bodies[solverA];
        a.v -= a.inverseMass * push;
        a.w -= a.inverseInertia * turnA;
    }
    if (solverB < dynamicCount)
    {
        SolverBody& b = bodies[solverB];
        b.v += b.inverseMass * push;
        b.w += b.inverseInertia * turnB;
    }
}

template <class SolverBody> void Joint::Solve(SolverBody* bodies, int dynamicCount, bool withBias)
{
    SolverBody& a = bodies[solverA];
    SolverBody& b = bodies[solverB];
    Vec3 va = a.v, wa = a.w, vb = b.v, wb = b.w;
    for (int i = 0; i < m_rowCount; ++i)
    {
        const Row& row = m_rows[i];
        const bool plain = row.relax && !withBias;
        const float speed = glm::dot(row.u, vb - va) + glm::dot(row.armB, wb) - glm::dot(row.armA, wa);
        const float before = *row.impulse;
        const float wanted = plain ? before - row.mass * speed
            : before - row.mass * row.massScale * (speed + row.bias) - row.impulseScale * before;
        const float after = std::clamp(wanted, row.least, row.most), change = after - before;
        *row.impulse = after;
        va -= a.inverseMass * row.u * change;
        wa -= row.turnA * change;
        vb += b.inverseMass * row.u * change;
        wb += row.turnB * change;
    }
    const float bias = withBias ? m_soft.bias : 0.f, massScale = withBias ? m_soft.mass : 1.f;
    const float impulseScale = withBias ? m_soft.impulse : 0.f;
    if (m_angularBlock)
    {
        const Vec3 change = m_angularMass * (wb - wa + m_angularError * bias) * -massScale - m_angularImpulse * impulseScale;
        m_angularImpulse += change;
        wa -= a.inverseInertia * change;
        wb += b.inverseInertia * change;
    }
    if (m_linearBlock)
    {
        const Vec3 speed = vb + glm::cross(wb, m_rB) - va - glm::cross(wa, m_rA);
        const Vec3 change = m_linearMass * (speed + m_linearError * bias) * -massScale - m_linearImpulse * impulseScale;
        m_linearImpulse += change;
        va -= a.inverseMass * change;
        wa -= a.inverseInertia * glm::cross(m_rA, change);
        vb += b.inverseMass * change;
        wb += b.inverseInertia * glm::cross(m_rB, change);
    }
    if (solverA < dynamicCount) { a.v = va; a.w = wa; }
    if (solverB < dynamicCount) { b.v = vb; b.w = wb; }
}
}
