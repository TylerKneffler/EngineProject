#pragma once

// Four contact patches at a time, for World.cpp only. The patches of a group
// share no dynamic body.
#include "Core/Physics/Dynamics/Solver.h"
#include "Core/Physics/Dynamics/Wide.h"

namespace Engine::Dynamics
{
struct WideContact
{
    static constexpr uint32_t None = ~0u;
    struct Point
    {
        Wide3 rA, rB;
        F4 gap;                 // separation without the movement of this step
        F4 mass;                // zero where a patch has fewer points
        F4 impulse, largest, total;
        F4 speed;               // along the normal before the step
    };
    int a[4], b[4];
    int count = 0;
    bool bounces = false, rubs = false;
    uint32_t contact[4], patch[4];
    F4 friction, restitution;
    Wide3 normal, tangentA, tangentB;
    Wide3 middleA, middleB;     // where the friction of the whole patch acts
    F4 mass00, mass01, mass11, twistMass;
    F4 slideA, slideB, twist;
    F4 softBias, softMass, softImpulse;
    F4 reach[4];                // of each point from the middle
    Point points[4];
};

struct WideBody
{
    Wide3 v, w, dp, q, inverseMass;
    F4 qw, xx, xy, xz, yy, yz, zz;
    template <class SolverBody> void Load(const SolverBody* bodies, const int* index)
    {
        static_assert(sizeof(SolverBody) == 28 * sizeof(float) && alignof(SolverBody) == 16);
        const float* p[4];
        for (int i = 0; i < 4; ++i) p[i] = reinterpret_cast<const float*>(bodies + index[i]);
        const auto row = [&](int at, F4& a, F4& b, F4& c, F4& d)
        {
            a = Dynamics::Load(p[0] + at); b = Dynamics::Load(p[1] + at); c = Dynamics::Load(p[2] + at); d = Dynamics::Load(p[3] + at);
            Transpose(a, b, c, d);
        };
        F4 skip, skip2, skip3;
        row(0, v.x, v.y, v.z, w.x);
        row(4, w.y, w.z, dp.x, dp.y);
        row(8, dp.z, q.x, q.y, q.z);
        row(12, qw, xx, xy, xz);
        row(16, skip, yy, yz, skip2);
        row(20, skip, zz, inverseMass.x, inverseMass.y);
        row(24, inverseMass.z, skip, skip2, skip3);
    }
    template <class SolverBody> void Store(SolverBody* bodies, const int* index, int dynamicCount) const
    {
        F4 a = v.x, b = v.y, c = v.z, d = w.x;
        Transpose(a, b, c, d);
        const F4 lo = LowPairs(w.y, w.z), hi = HighPairs(w.y, w.z);
        const F4 rows[4] = { a, b, c, d };
        for (int i = 0; i < 4; ++i)
        {
            if (index[i] >= dynamicCount) continue;
            float* p = reinterpret_cast<float*>(bodies + index[i]);
            Dynamics::Store(p, rows[i]);
            if (i & 1) StoreSecondPair(p + 4, i < 2 ? lo : hi);
            else StoreFirstPair(p + 4, i < 2 ? lo : hi);
        }
    }
    Wide3 Turn(const Wide3& u) const
    { return { xx * u.x + xy * u.y + xz * u.z, xy * u.x + yy * u.y + yz * u.z, xz * u.x + yz * u.y + zz * u.z }; }
    // Its rotation since the step began, applied to a point.
    Wide3 Rotated(const Wide3& p) const
    {
        const Wide3 t = Cross(q, p) * F4(2.f);
        return p + t * qw + Cross(q, t);
    }
    void Push(const Wide3& push, const Wide3& turn) { v = v + inverseMass * push; w = w + Turn(turn); }
    void Pull(const Wide3& push, const Wide3& turn) { v = v - inverseMass * push; w = w - Turn(turn); }
};

template <class SolverBody> void WarmStart(const WideContact& c, SolverBody* bodies, int dynamicCount)
{
    WideBody a, b;
    a.Load(bodies, c.a);
    b.Load(bodies, c.b);
    Wide3 push = c.tangentA * c.slideA + c.tangentB * c.slideB;
    Wide3 turnA = Cross(c.middleA, push) + c.normal * c.twist, turnB = Cross(c.middleB, push) + c.normal * c.twist;
    for (int i = 0; i < c.count; ++i)
    {
        const Wide3 p = c.normal * c.points[i].impulse;
        push = push + p;
        turnA = turnA + Cross(c.points[i].rA, p);
        turnB = turnB + Cross(c.points[i].rB, p);
    }
    a.Pull(push, turnA);
    b.Push(push, turnB);
    a.Store(bodies, c.a, dynamicCount);
    b.Store(bodies, c.b, dynamicCount);
}

template <class SolverBody> void SolveContact(WideContact& c, SolverBody* bodies, int dynamicCount,
    float inverseH, float pushSpeed, float slop, bool withBias)
{
    const F4 zero;
    WideBody a, b;
    a.Load(bodies, c.a);
    b.Load(bodies, c.b);
    F4 pressure, turning;
    const auto pressing = [&]
    {
        pressure = turning = zero;
        for (int i = 0; i < c.count; ++i) { pressure = pressure + c.points[i].impulse; turning = turning + c.points[i].impulse * c.reach[i]; }
    };
    const auto rub = [&](F4 lanes)
    {
        const F4 most = c.friction * pressure;
        const Wide3 speed = b.v + Cross(b.w, c.middleB) - a.v - Cross(a.w, c.middleA);
        const F4 sa = Dot(speed, c.tangentA), sb = Dot(speed, c.tangentB);
        F4 slideA = c.slideA - (c.mass00 * sa + c.mass01 * sb), slideB = c.slideB - (c.mass01 * sa + c.mass11 * sb);
        const F4 length = Sqrt(slideA * slideA + slideB * slideB);
        const F4 scale = Select(length > most, most / Max(length, 1e-30f), 1.f);
        slideA = Select(lanes, slideA * scale, c.slideA);
        slideB = Select(lanes, slideB * scale, c.slideB);
        const Wide3 push = c.tangentA * (slideA - c.slideA) + c.tangentB * (slideB - c.slideB);
        c.slideA = slideA;
        c.slideB = slideB;
        const F4 mostTwist = c.friction * turning;
        const F4 twist = Select(lanes, Min(Max(c.twist - c.twistMass * Dot(c.normal, b.w - a.w), zero - mostTwist), mostTwist), c.twist);
        const Wide3 turn = c.normal * (twist - c.twist);
        c.twist = twist;
        a.Pull(push, Cross(c.middleA, push) + turn);
        b.Push(push, Cross(c.middleB, push) + turn);
    };
    // Friction first: that nothing sinks in has the last word. Only a new
    // contact has to find out how hard it presses before it can rub.
    F4 known;
    if (c.rubs)
    {
        pressing();
        known = pressure > zero;
        if (Bits(known)) rub(known);
    }
    const Wide3 moved = b.dp - a.dp;
    for (int i = 0; i < c.count; ++i)
    {
        auto& point = c.points[i];
        const F4 separation = point.gap + Dot(moved + b.Rotated(point.rB) - a.Rotated(point.rA), c.normal);
        const F4 apart = separation > zero;
        F4 bias = apart & (separation * inverseH), massScale(1.f), impulseScale;
        if (withBias)
        {
            bias = Select(apart, bias, Max(c.softBias * Min(separation + slop, zero), -pushSpeed));
            massScale = Select(apart, 1.f, c.softMass);
            impulseScale = Select(apart, zero, c.softImpulse);
        }
        const F4 speed = Dot(b.v + Cross(b.w, point.rB) - a.v - Cross(a.w, point.rA), c.normal);
        const F4 impulse = Max(point.impulse - point.mass * massScale * (speed + bias) - impulseScale * point.impulse, zero);
        const Wide3 push = c.normal * (impulse - point.impulse);
        point.impulse = impulse;
        point.largest = Max(point.largest, impulse);
        if (!withBias) point.total = point.total + impulse;
        a.Pull(push, Cross(point.rA, push));
        b.Push(push, Cross(point.rB, push));
    }
    if (c.rubs && Bits(known) != 15)
    {
        // Also where nothing presses any more: that takes the old friction back.
        pressing();
        rub(Not(known));
    }
    a.Store(bodies, c.a, dynamicCount);
    b.Store(bodies, c.b, dynamicCount);
}

template <class SolverBody> void Bounce(WideContact& c, SolverBody* bodies, int dynamicCount, float slowest)
{
    if (!c.bounces) return;
    const F4 zero;
    WideBody a, b;
    a.Load(bodies, c.a);
    b.Load(bodies, c.b);
    for (int i = 0; i < c.count; ++i)
    {
        auto& point = c.points[i];
        const F4 lanes = (point.speed <= -slowest) & (point.largest > zero) & (c.restitution > zero);
        if (!Bits(lanes)) continue;
        const F4 speed = Dot(b.v + Cross(b.w, point.rB) - a.v - Cross(a.w, point.rA), c.normal);
        const F4 impulse = Select(lanes, Max(point.impulse - point.mass * (speed + c.restitution * point.speed), zero), point.impulse);
        const F4 change = impulse - point.impulse;
        const Wide3 push = c.normal * change;
        point.impulse = impulse;
        point.total = point.total + change;
        a.Pull(push, Cross(point.rA, push));
        b.Push(push, Cross(point.rB, push));
    }
    a.Store(bodies, c.a, dynamicCount);
    b.Store(bodies, c.b, dynamicCount);
}
}
