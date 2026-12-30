#pragma once

// Shared by the solver's own files only.
#include "Core/Physics/Dynamics/World.h"

namespace Engine::Dynamics
{
// What the solver changes: velocities, and the movement since the step began.
struct alignas(16) World::SolverBody       // the four wide code loads it as it lies here
{
    Vec3 v { 0.f };
    Vec3 w { 0.f };
    Vec3 dp { 0.f };
    Quat dq { 1.f, 0.f, 0.f, 0.f };
    Mat3 inverseInertia { 0.f };
    Vec3 inverseMass { 0.f };     // per world axis: zero where frozen
    float unused[3] {};
};
struct World::SolverBodyInput
{
    Body* body = nullptr;
    Quat axes { 1.f, 0.f, 0.f, 0.f };   // principal axes in the world at the start
    Vec3 inertia { 0.f }, inverseInertia { 0.f };
    Vec3 acceleration { 0.f }, torque { 0.f };
    float linearKeep = 1.f, angularKeep = 1.f;
    bool round = true;            // the same inertia about every axis
};

// How strongly an error is taken back in a substep. Stiff, but it can not
// add energy: the correction is that of a damped spring solved implicitly.
struct Softness { float bias = 0.f, mass = 1.f, impulse = 0.f; };
inline Softness MakeSoftness(float hertz, float damping, float h)
{
    if (hertz <= 0.f) return {};
    const float omega = 6.28318531f * hertz;
    const float a = 2.f * damping + h * omega, b = h * omega * a, c = 1.f / (1.f + b);
    return { omega / a, b * c, c };
}

Mat3 WorldInverseInertia(const Quat& axes, const Vec3& inertia, const Vec3& inverseInertia, bool anyFrozen,
    const glm::bvec3& frozen);

class Joint
{
public:
    explicit Joint(const JointSettings& value) : settings(value) {}
    // Limits, springs and motors may change at any time; the bodies not.
    JointSettings settings;
    Body* A() const { return settings.a; }
    Body* B() const { return settings.b; }

    struct Row
    {
        Vec3 u, armA, armB, turnA, turnB;   // turn: inverse inertia times arm
        float mass, bias, massScale, impulseScale, least, most;
        bool relax;                         // drop the bias in the second pass
        float* impulse;
    };
    void Prepare(int indexA, int indexB);
    template <class SolverBody> void Build(const SolverBody* bodies, float h, const Softness& soft);
    template <class SolverBody> void WarmStart(SolverBody* bodies, int dynamicCount) const;
    template <class SolverBody> void Solve(SolverBody* bodies, int dynamicCount, bool withBias);

    int solverA = 0, solverB = 0;

private:
    struct Side { Vec3 anchor; Quat body, frame; } m_a, m_b;
    Vec3 m_apart { 0.f };        // from center to center at the start
    Vec3 m_linearImpulse { 0.f }, m_angularImpulse { 0.f };
    float m_rowImpulse[20] {};
    float m_side[20] {};         // which limit the row held last
    Row m_rows[20];
    int m_rowCount = 0;
    bool m_linearBlock = false, m_angularBlock = false;
    Vec3 m_rA { 0.f }, m_rB { 0.f }, m_linearError { 0.f }, m_angularError { 0.f };
    Mat3 m_linearMass { 0.f }, m_angularMass { 0.f };
    Softness m_soft;
};
}
