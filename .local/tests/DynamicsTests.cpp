// Engine::Dynamics against known physics. Each row has the error and the
// largest one allowed; a row fails when it is over that.
#include "DynamicsSims.h"
#include <cstdio>
#include <cstring>
#include <random>

using namespace Sims;

namespace
{
int failures = 0, rows = 0;
const char* only = nullptr;
unsigned firstScene = 1, lastScene = 16;   // of the soak test, to split it over processes

// Errors: zero is right.
void Row(const char* what, float error, float allowed, const char* unit = "")
{
    ++rows;
    const bool good = error <= allowed;   // not for a broken number
    failures += !good;
    std::printf("  %-58s %11.5f %11.5f %-6s %s\n", what, error, allowed, unit, good ? "ok" : "FAIL");
}
void Check(const char* what, bool ok)
{
    ++rows;
    failures += !ok;
    std::printf("  %-58s %23s %-6s %s\n", what, "", "", ok ? "ok" : "FAIL");
}
template <class F> void Scenario(const char* what, float allowed, const char* unit, F&& scenario)
{
    Sim sim;
    Row(what, scenario(sim), allowed, unit);
}
bool Section(const char* name)
{
    if (only && std::strncmp(name, only, std::strlen(only))) return false;
    std::printf("%s\n", name);
    return true;
}

BodySpec Ground(float friction = 1.f, float restitution = 0.f)
{
    BodySpec s;
    s.parts = { Box({ 50, 1, 50 }) };
    s.motion = Motion::Static;
    s.pose.p = { 0, -1, 0 };
    s.friction = friction;
    s.restitution = restitution;
    return s;
}
BodySpec Dynamic(Part part, const Vec3& at, float mass = 1.f)
{
    BodySpec s;
    s.parts = { std::move(part) };
    s.pose.p = at;
    s.mass = mass;
    return s;
}
Quat Turn(float angle, const Vec3& axis) { return glm::angleAxis(angle, glm::normalize(axis)); }
float Tilt(const Quat& q) { return std::acos(std::clamp(Rotate(q, { 0, 1, 0 }).y, -1.f, 1.f)); }
// A square of n by n cells in the plane y = 0 with side length size.
Part Grid(int n, float size)
{
    std::vector<Vec3> points;
    std::vector<uint32_t> indices;
    for (int z = 0; z <= n; ++z) for (int x = 0; x <= n; ++x) points.push_back({ (float(x) / n - .5f) * size, 0, (float(z) / n - .5f) * size });
    for (int z = 0; z < n; ++z)
        for (int x = 0; x < n; ++x)
        {
            const uint32_t a = z * (n + 1) + x, b = a + 1, c = a + n + 1, d = c + 1;
            for (uint32_t i : { a, c, b, b, c, d }) indices.push_back(i);
        }
    return Mesh(std::move(points), std::move(indices));
}

void Movement()
{
    if (!Section("Free movement")) return;
    Scenario("fall of 2 s: height", .1f, "m", [](Sim& s)
    {
        const int b = s.Add(Dynamic(Ball(.5f), { 0, 100, 0 }));
        s.Run(2.f);
        return std::abs(s.GetPose(b).p.y - (100.f - .5f * 9.81f * 4.f));
    });
    Scenario("linear damping .3 for 2 s: speed of 10 m/s", .01f, "m/s", [](Sim& s)
    {
        BodySpec b = Dynamic(Ball(.5f), {});
        b.gravity = Vec3(0.f);
        b.velocity = { 10, 0, 0 };
        b.linearDamping = .3f;
        const int i = s.Add(b);
        s.Run(2.f);
        return std::abs(s.Velocity(i).x - 10.f * std::pow(.7f, 2.f));
    });
    // Free tumbling about the middle axis, 10 s.
    const auto tumble = [](Sim& s, bool energy)
    {
        BodySpec b = Dynamic(Box({ .5f, .2f, .05f }), {}, 2.f);
        b.gravity = Vec3(0.f);
        b.spin = { .05f, 6.f, .05f };
        b.allowSleep = false;
        const int i = s.Add(b);
        const Vec3 inertia = 2.f / 3.f * Vec3(.04f + .0025f, .25f + .0025f, .25f + .04f);
        const auto momentum = [&] { const Quat q = s.GetPose(i).q; return Rotate(q, inertia * InverseRotate(q, s.Spin(i))); };
        const auto work = [&] { return .5f * glm::dot(s.Spin(i), momentum()); };
        const Vec3 l0 = momentum();
        const float e0 = work();
        float most = 0.f;
        for (int step = 0; step < 600; ++step)
        {
            s.Step();
            most = std::max(most, energy ? std::abs(work() / e0 - 1.f) : glm::length(momentum() - l0) / glm::length(l0));
        }
        return most;
    };
    Scenario("tumbling 10 s: change of angular momentum", .02f, "", [&](Sim& s) { return tumble(s, false); });
    Scenario("tumbling 10 s: change of energy", .02f, "", [&](Sim& s) { return tumble(s, true); });
    Scenario("force of 6 N on 2 kg for 1 s: speed", .01f, "m/s", [](Sim& s)
    {
        BodySpec b = Dynamic(Box(Vec3(.5f)), {}, 2.f);
        b.gravity = Vec3(0.f);
        const int i = s.Add(b);
        for (int step = 0; step < 60; ++step) { s.Force(i, { 6, 0, 0 }); s.Step(); }
        return std::abs(s.Velocity(i).x - 3.f);
    });
}

void Inertia()
{
    if (!Section("Rolling and sliding")) return;
    // A slope of 20 degrees as a turned box; distance along it after 1 s.
    const auto slope = [](Sim& s, Part part, float friction, float rest, float expected, const Quat& turned = Quat(1, 0, 0, 0))
    {
        const float angle = glm::radians(20.f);
        BodySpec ground = Ground(1.f);
        ground.pose.q = Turn(-angle, { 0, 0, 1 });
        const Vec3 up = Rotate(ground.pose.q, { 0, 1, 0 }), along = Rotate(ground.pose.q, { 1, 0, 0 });
        ground.pose.p = -up;
        s.Add(ground);
        BodySpec b = Dynamic(std::move(part), up * rest);
        b.pose.q = ground.pose.q * turned;
        b.friction = friction;
        const int i = s.Add(b);
        s.Run(1.f);
        return std::abs(glm::dot(s.GetPose(i).p - b.pose.p, along) - .5f * expected * 9.81f) / std::max(.5f * expected * 9.81f, .1f);
    };
    const float sine = std::sin(glm::radians(20.f)), cosine = std::cos(glm::radians(20.f));
    Scenario("ball rolls down 20 degrees: way after 1 s (part)", .04f, "", [&](Sim& s) { return slope(s, Ball(.5f), 1.f, .5f, sine * 5.f / 7.f); });
    Scenario("cylinder rolls down: way after 1 s (part)", .05f, "", [&](Sim& s)
        { return slope(s, Cylinder(.5f, .5f), 1.f, .5f, sine * 2.f / 3.f, Turn(1.5707963f, { 1, 0, 0 })); });
    Scenario("box slides, friction .2: way after 1 s (part)", .04f, "", [&](Sim& s) { return slope(s, Box(Vec3(.5f)), .2f, .5f, sine - .2f * cosine); });
    Scenario("box holds, friction .4: way after 1 s", .02f, "", [&](Sim& s) { return slope(s, Box(Vec3(.5f)), .4f, .5f, 0.f); });
    Scenario("spinning puck, friction .3: time to stop (part)", .1f, "", [](Sim& s)
    {
        s.Add(Ground(1.f));
        BodySpec b = Dynamic(Box({ .5f, .1f, .5f }), { 0, .1f, 0 });
        b.friction = .3f;
        b.velocity = { 3, 0, 0 };
        const int i = s.Add(b);
        int steps = 0;
        for (; steps < 300 && glm::length(s.Velocity(i)) > .05f; ++steps) s.Step();
        const float expected = 3.f / (.3f * 9.81f);
        return std::abs(steps / 60.f - expected) / expected;
    });
}

void Impacts()
{
    if (!Section("Impacts")) return;
    for (float e : { 0.f, .5f, .9f })
    {
        char name[96];
        std::snprintf(name, sizeof(name), "ball from 5 m, restitution %.1f: height of the bounce (part)", e);
        Scenario(name, .06f, "", [&](Sim& s)
        {
            s.Add(Ground(1.f, 1.f));
            BodySpec b = Dynamic(Ball(.25f), { 0, 5.25f, 0 });
            b.restitution = e;
            b.allowSleep = false;
            const int i = s.Add(b);
            bool hit = false;
            float top = 0.f;
            for (int step = 0; step < 150; ++step)
            {
                s.Step();
                if (!hit && s.Velocity(i).y > -.5f * 9.9f && step > 30) hit = true;
                if (hit) top = std::max(top, s.GetPose(i).p.y - .25f);
                if (hit && s.Velocity(i).y < -.1f && top > .1f) break;
            }
            return std::abs(top - e * e * 5.f) / 5.f;
        });
    }
    Scenario("two balls head-on, 3 kg into 1 kg: speeds after", .05f, "m/s", [](Sim& s)
    {
        BodySpec a = Dynamic(Ball(.5f), { -2, 0, 0 }, 3.f), b = Dynamic(Ball(.5f), { 2, 0, 0 }, 1.f);
        a.gravity = b.gravity = Vec3(0.f);
        a.restitution = b.restitution = 1.f;
        a.velocity = { 4, 0, 0 };
        const int i = s.Add(a), j = s.Add(b);
        s.Run(2.f);
        return std::max(std::abs(s.Velocity(i).x - 2.f), std::abs(s.Velocity(j).x - 6.f));
    });
    Scenario("box of 1 m dropped 10 m: deepest it gets into the ground", .05f, "m", [](Sim& s)
    {
        s.Add(Ground());
        const int i = s.Add(Dynamic(Box(Vec3(.5f)), { 0, 10.5f, 0 }));
        float lowest = 0.f;
        for (int step = 0; step < 180; ++step) { s.Step(); lowest = std::max(lowest, .5f - s.GetPose(i).p.y); }
        return lowest;
    });
    const auto wall = [](Sim& s, Part part, bool flagged)
    {
        BodySpec w = Ground();
        w.parts = { Box({ .05f, 5, 5 }) };
        w.pose.p = Vec3(0.f);
        s.Add(w);
        BodySpec b = Dynamic(std::move(part), { -5, 0, 0 });
        b.gravity = Vec3(0.f);
        b.velocity = { 200, 0, 0 };
        b.continuous = flagged;
        const int i = s.Add(b);
        s.Run(.5f);
        return s.GetPose(i).p.x > 0.f ? 1.f : 0.f;
    };
    Scenario("ball at 200 m/s, continuous: passes a 10 cm wall", 0.f, "", [&](Sim& s) { return wall(s, Ball(.1f), true); });
    Scenario("box at 200 m/s, continuous: passes the wall", 0.f, "", [&](Sim& s) { return wall(s, Box({ .3f, .05f, .05f }), true); });
    Scenario("ball at 200 m/s, not flagged: passes the wall", 0.f, "", [&](Sim& s) { return wall(s, Ball(.1f), false); });
}

void Resting()
{
    if (!Section("Resting and stacking")) return;
    struct Shape { const char* name; Part part; float rest; Quat q; };
    std::vector<Vec3> corners;
    for (int i = 0; i < 8; ++i) corners.push_back({ i & 1 ? .5f : -.5f, i & 2 ? .4f : -.4f, i & 4 ? .3f : -.3f });
    for (const Shape& shape : { Shape { "box", Box({ .5f, .4f, .3f }), .4f, {} }, Shape { "ball", Ball(.5f), .5f, {} },
        Shape { "capsule standing", Capsule(.3f, .5f), .8f, {} }, Shape { "capsule lying", Capsule(.3f, .5f), .3f, Turn(1.5707963f, { 0, 0, 1 }) },
        Shape { "cylinder standing", Cylinder(.4f, .5f), .5f, {} }, Shape { "cylinder lying", Cylinder(.4f, .5f), .4f, Turn(1.5707963f, { 0, 0, 1 }) },
        Shape { "hull", Hull(corners), .4f, {} } })
        for (bool mesh : { false, true })
        {
            char name[96];
            std::snprintf(name, sizeof(name), "%s on a %s: height after 3 s", shape.name, mesh ? "mesh" : "box");
            Scenario(name, .006f, "m", [&](Sim& s)
            {
                BodySpec ground = Ground();
                if (mesh) { ground.parts = { Grid(20, 10.f) }; ground.pose.p = Vec3(0.f); }
                s.Add(ground);
                BodySpec b = Dynamic(shape.part, { .13f, shape.rest + .3f, .21f });
                b.pose.q = shape.q.w == 0.f && shape.q.x == 0.f && shape.q.z == 0.f ? Quat(1, 0, 0, 0) : shape.q;
                b.friction = 1.f;
                b.angularDamping = .1f;
                b.linearDamping = .1f;
                const int i = s.Add(b);
                s.Run(3.f);
                return std::abs(s.GetPose(i).p.y - shape.rest);
            });
        }
    const auto tower = [](Sim& s, int count, float ratio, bool lean)
    {
        s.Add(Ground());
        std::vector<int> boxes;
        for (int i = 0; i < count; ++i)
        {
            BodySpec b = Dynamic(Box(Vec3(.5f)), { 0, .5f + i, 0 }, i == count - 1 ? ratio : 1.f);
            b.friction = .7f;
            b.allowSleep = false;
            boxes.push_back(s.Add(b));
        }
        s.Run(10.f);
        float most = 0.f;
        for (int i = 0; i < count; ++i)
        {
            const Pose p = s.GetPose(boxes[i]);
            most = std::max(most, lean ? glm::length(Vec3(p.p.x, 0, p.p.z)) : std::abs(p.p.y - .5f - i));
        }
        return most;
    };
    Scenario("tower of 10 boxes, 10 s: sideways", .02f, "m", [&](Sim& s) { return tower(s, 10, 1.f, true); });
    Scenario("tower of 10 boxes, 10 s: sinking", .06f, "m", [&](Sim& s) { return tower(s, 10, 1.f, false); });
    Scenario("tower of 30 boxes, 10 s: sideways", .05f, "m", [&](Sim& s) { return tower(s, 30, 1.f, true); });
    Scenario("10 boxes, the top one 50 times heavier: sinking", .15f, "m", [&](Sim& s) { return tower(s, 10, 50.f, false); });
    Scenario("pyramid of 15 rows, 10 s: farthest slip", .05f, "m", [](Sim& s)
    {
        s.Add(Ground());
        std::vector<std::pair<int, Vec3>> boxes;
        for (int row = 0; row < 15; ++row)
            for (int i = 0; i < 15 - row; ++i)
            {
                BodySpec b = Dynamic(Box(Vec3(.5f)), { (i - .5f * (14 - row)) * 1.05f, .5f + row, 0 });
                b.friction = .7f;
                boxes.push_back({ s.Add(b), b.pose.p });
            }
        s.Run(10.f);
        float most = 0.f;
        for (const auto& [i, p] : boxes) most = std::max(most, glm::distance(s.GetPose(i).p, p));
        return most;
    });
    Scenario("two overlapping boxes: speed they part with", 3.5f, "m/s", [](Sim& s)
    {
        BodySpec a = Dynamic(Box(Vec3(.5f)), { 0, 0, 0 }), b = Dynamic(Box(Vec3(.5f)), { .5f, .02f, .01f });
        a.gravity = b.gravity = Vec3(0.f);
        const int i = s.Add(a), j = s.Add(b);
        float most = 0.f;
        for (int step = 0; step < 120; ++step) { s.Step(); most = std::max(most, glm::length(s.Velocity(i) - s.Velocity(j))); }
        return most;
    });
}

void Surfaces()
{
    if (!Section("Sliding over triangles")) return;
    struct Shape { const char* name; Part part; float rest; };
    for (const Shape& shape : { Shape { "box", Box({ .4f, .3f, .4f }), .3f }, Shape { "ball", Ball(.3f), .3f },
        Shape { "capsule", Capsule(.3f, .4f), .7f }, Shape { "cylinder", Cylinder(.3f, .4f), .4f } })
    {
        char name[96];
        std::snprintf(name, sizeof(name), "%s across a flat mesh at 5 m/s: jumps up", shape.name);
        Scenario(name, .004f, "m", [&](Sim& s)
        {
            BodySpec ground = Ground(0.f);
            ground.parts = { Grid(60, 30.f) };
            ground.pose.p = Vec3(0.f);
            s.Add(ground);
            BodySpec b = Dynamic(shape.part, { -12, shape.rest, .17f });
            b.friction = 0.f;
            b.velocity = { 5, 0, .9f };
            b.frozenRotation = glm::bvec3(true);
            const int i = s.Add(b);
            float most = 0.f;
            for (int step = 0; step < 240; ++step) { s.Step(); if (step > 20) most = std::max(most, s.GetPose(i).p.y - shape.rest); }
            return most;
        });
        std::snprintf(name, sizeof(name), "%s across a flat mesh at 5 m/s: speed lost", shape.name);
        Scenario(name, .02f, "m/s", [&](Sim& s)
        {
            BodySpec ground = Ground(0.f);
            ground.parts = { Grid(60, 30.f) };
            ground.pose.p = Vec3(0.f);
            s.Add(ground);
            BodySpec b = Dynamic(shape.part, { -12, shape.rest, .17f });
            b.friction = 0.f;
            b.velocity = { 5, 0, .9f };
            b.frozenRotation = glm::bvec3(true);
            const int i = s.Add(b);
            s.Run(4.f);
            return glm::length(s.Velocity(i) - b.velocity);
        });
    }
}

// Bodies dropped on hills may lose energy, never gain any.
void HillEnergy()
{
    if (!Section("Rolling over hills")) return;
    std::vector<Vec3> points, corners;
    std::vector<uint32_t> indices;
    const int n = 80;
    const auto height = [](float x, float z) { return .6f * std::sin(x * .5f) * std::cos(z * .4f); };
    for (int z = 0; z <= n; ++z) for (int x = 0; x <= n; ++x)
    {
        const float u = (float(x) / n - .5f) * 40.f, v = (float(z) / n - .5f) * 40.f;
        points.push_back({ u, height(u, v), v });
    }
    for (uint32_t z = 0; z < n; ++z) for (uint32_t x = 0; x < n; ++x)
    {
        const uint32_t a = z * (n + 1) + x, b = a + 1, c = a + n + 1, d = c + 1;
        for (uint32_t i : { a, c, b, b, c, d }) indices.push_back(i);
    }
    for (int i = 0; i < 14; ++i)
    {
        const float a = i * 2.4f, y = 1.f - (i + .5f) / 7.f, r = std::sqrt(1.f - y * y);
        corners.push_back(.3f * Vec3(std::cos(a) * r, y, std::sin(a) * r));
    }
    std::vector<Vec3> slab;   // wide and thin: its center comes behind the planes of triangles past a ridge
    for (int i = 0; i < 36; ++i)
    {
        const float x = (i % 6 - 2.5f) * .2f, z = (i / 6 - 2.5f) * .2f;
        slab.push_back({ x, .2f * std::sin(x * 1.7f) * std::cos(z * 1.3f), z });
    }
    struct Shape { const char* name; Part part; };
    for (const Shape& shape : { Shape { "box", Box({ .3f, .2f, .25f }) }, Shape { "ball", Ball(.25f) }, Shape { "capsule", Capsule(.15f, .2f) },
        Shape { "cylinder", Cylinder(.2f, .25f) }, Shape { "hull", Hull(corners) },
        Shape { "plate", Box({ .5f, .08f, .5f }) }, Shape { "slab", Hull(slab) } })
        for (bool through : { false, true })
        {
            char name[96];
            std::snprintf(name, sizeof(name), "30 %s drops, 5 s: %s", shape.name, through ? "deepest center below the ground" : "energy gained (J/kg)");
            Scenario(name, through ? .015f : .05f, through ? "m" : "", [&](Sim& s)
            {
                BodySpec ground = Ground();
                ground.parts = { Mesh(points, indices) };
                ground.pose.p = Vec3(0.f);
                s.Add(ground);
                std::vector<int> bodies;
                for (int i = 0; i < 30; ++i)   // far enough apart to stay alone; the masks see to the rest
                {
                    BodySpec b = Dynamic(shape.part, { i * .47f - 7.f, 1.5f, i * .31f - 4.f });
                    b.pose.q = Turn(i * .7f, { 1.f, 1.2f, float(i % 3) });
                    b.friction = .6f;
                    b.layer = 2;
                    b.mask = 1;
                    bodies.push_back(s.Add(b));
                }
                float gained = 0.f, below = 0.f;
                for (int step = 0; step < 300; ++step)
                {
                    s.Step();
                    for (int i : bodies)
                    {
                        const Vec3 p = s.GetPose(i).p;
                        gained = std::max(gained, .5f * LengthSquared(s.Velocity(i)) + 9.81f * (p.y - 1.5f));
                        below = std::max(below, height(p.x, p.z) - p.y);
                    }
                }
                return through ? below : gained;
            });
        }
    // Bumps as large as the bodies, also with triangles wound either way.
    const auto bump = [](float x, float z) { return .4f * std::sin(x * 1.7f) * std::cos(z * 1.3f); };
    std::vector<Vec3> bumps;
    std::vector<uint32_t> even, mixed;
    for (int z = 0; z <= 32; ++z) for (int x = 0; x <= 32; ++x)
    {
        const float u = (x - 16) * .5f + .25f, v = (z - 16) * .5f + .25f;
        bumps.push_back({ u, bump(u, v), v });
    }
    for (uint32_t z = 0; z < 32; ++z) for (uint32_t x = 0; x < 32; ++x)
    {
        const uint32_t a = z * 33 + x, b = a + 1, c = a + 33, d = c + 1;
        for (uint32_t i : { a, c, b, b, c, d }) even.push_back(i);
        const bool turn = (x * 7 + z * 5) % 3 == 0;
        for (uint32_t i : { a, turn ? b : c, turn ? c : b, b, c, d }) mixed.push_back(i);
    }
    for (const Shape& shape : { Shape { "slabs", Hull(slab) }, Shape { "plates", Box({ .5f, .08f, .5f }) }, Shape { "hulls", Hull(corners) } })
        for (bool turned : { false, true })
        {
            char name[96];
            std::snprintf(name, sizeof(name), "100 %s on bumps%s: largest kick", shape.name, turned ? ", wound either way" : "");
            Scenario(name, 2.5f, "J/kg", [&](Sim& s)
            {
                BodySpec ground = Ground();
                ground.parts = { Mesh(bumps, turned ? mixed : even) };
                ground.pose.p = Vec3(0.f);
                s.Add(ground);
                std::vector<int> bodies;
                for (int i = 0; i < 100; ++i)
                {
                    BodySpec b = Dynamic(shape.part, { (i % 10 - 5) * .61f, 1.5f, (i / 10 - 5) * .47f });
                    b.pose.q = Turn(i * .37f, { 1.f, 1.2f, float(i % 3) });
                    b.friction = .6f;
                    b.layer = 2;
                    b.mask = 1;
                    bodies.push_back(s.Add(b));
                }
                std::vector<float> least(bodies.size(), FLT_MAX);
                float kick = 0.f;
                for (int step = 0; step < 300; ++step)
                {
                    s.Step();
                    if (step <= 30) continue;
                    for (size_t i = 0; i < bodies.size(); ++i)
                    {
                        const Vec3 p = s.GetPose(bodies[i]).p;
                        const float energy = .5f * LengthSquared(s.Velocity(bodies[i])) + 9.81f * p.y;
                        kick = std::max(kick, energy - least[i]);
                        least[i] = std::min(least[i], energy);
                        if (bump(p.x, p.z) - p.y > .1f) kick = 100.f;   // fell in
                    }
                }
                return kick;
            });
        }
    Scenario("400 bodies in a heap on hills, 5 s: fastest at the end", 3.5f, "m/s", [&](Sim& s)
    {
        BodySpec ground = Ground();
        ground.parts = { Mesh(points, indices) };
        ground.pose.p = Vec3(0.f);
        s.Add(ground);
        for (int i = 0; i < 400; ++i)
        {
            BodySpec b = Dynamic(i % 5 == 0 ? Box({ .3f, .2f, .25f }) : i % 5 == 1 ? Ball(.25f) : i % 5 == 2 ? Capsule(.15f, .2f)
                : i % 5 == 3 ? Cylinder(.2f, .25f) : Hull(corners), { (i % 7 - 3) * .75f, 1.5f + i / 49 * .75f, (i / 7 % 7 - 3) * .75f });
            b.pose.q = Turn(i * .7f, { 1.f, 1.2f, float(i % 3) });
            b.friction = .6f;
            b.angularDamping = .05f;
            b.allowSleep = false;
            s.Add(b);
        }
        s.Run(5.f);
        float most = 0.f;
        for (int i = 1; i <= 400; ++i) most = std::max(most, glm::length(s.Velocity(i)));
        return most;
    });
}

void Joints()
{
    if (!Section("Joints")) return;
    Scenario("pendulum of 1 m from 10 degrees: period (part)", .02f, "", [](Sim& s)
    {
        BodySpec b = Dynamic(Ball(.02f), { std::sin(.17453f), -std::cos(.17453f), 0 });
        b.allowSleep = false;
        const int i = s.Add(b);
        JointSettings j;
        j.type = JointType::Point;
        j.frameB.p = -b.pose.p;
        s.Join(j, -1, i);
        std::vector<float> crossings;
        float last = b.pose.p.x;
        for (int step = 1; step < 1200; ++step)
        {
            s.Step();
            const float x = s.GetPose(i).p.x;
            if (last > 0.f && x <= 0.f) crossings.push_back((step - 1 + last / (last - x)) / 60.f);
            last = x;
        }
        if (crossings.size() < 3) return 1.f;
        const float period = (crossings.back() - crossings.front()) / float(crossings.size() - 1);
        const float expected = 6.2831853f * std::sqrt(1.f / 9.81f) * (1.f + .17453f * .17453f / 16.f);
        return std::abs(period / expected - 1.f);
    });
    Scenario("pendulum with a ball of 30 cm: period (part)", .02f, "", [](Sim& s)
    {
        BodySpec b = Dynamic(Ball(.3f), { std::sin(.17453f), -std::cos(.17453f), 0 });
        b.allowSleep = false;
        b.pose.q = Turn(.17453f, { 0, 0, 1 });
        const int i = s.Add(b);
        JointSettings j;
        j.type = JointType::Point;
        j.frameB.p = { 0, 1, 0 };
        s.Join(j, -1, i);
        std::vector<float> crossings;
        float last = b.pose.p.x;
        for (int step = 1; step < 1200; ++step)
        {
            s.Step();
            const float x = s.GetPose(i).p.x;
            if (last > 0.f && x <= 0.f) crossings.push_back((step - 1 + last / (last - x)) / 60.f);
            last = x;
        }
        if (crossings.size() < 3) return 1.f;
        const float period = (crossings.back() - crossings.front()) / float(crossings.size() - 1);
        const float expected = 6.2831853f * std::sqrt((1.f + .4f * .09f) / 9.81f) * (1.f + .17453f * .17453f / 16.f);
        return std::abs(period / expected - 1.f);
    });
    Scenario("the same pendulum: height kept after 20 s (part lost)", .1f, "", [](Sim& s)
    {
        BodySpec b = Dynamic(Ball(.02f), { std::sin(.17453f), -std::cos(.17453f), 0 });
        b.allowSleep = false;
        const int i = s.Add(b);
        JointSettings j;
        j.type = JointType::Point;
        j.frameB.p = -b.pose.p;
        s.Join(j, -1, i);
        s.Run(18.f);
        float top = -2.f;
        for (int step = 0; step < 130; ++step) { s.Step(); top = std::max(top, s.GetPose(i).p.y); }
        return std::abs(1.f - (top + 1.f) / (1.f - std::cos(.17453f)));
    });
    const auto chain = [](Sim& s, float load, JointType type)
    {
        int before = -1;
        std::vector<int> links;
        for (int i = 0; i < 20; ++i)
        {
            BodySpec b = Dynamic(Capsule(.05f, .15f), { .25f + .5f * i, 0, 0 }, .5f);
            b.pose.q = Turn(1.5707963f, { 0, 0, -1 });   // along x
            if (i == 19) { b.parts = { Ball(.3f) }; b.mass = load; }
            b.allowSleep = false;
            b.angularDamping = .3f;
            b.linearDamping = .1f;
            links.push_back(s.Add(b));
            JointSettings j;
            j.type = type;
            j.swingY = j.swingZ = 1.2f;
            j.twist = .5f;
            const Quat along = glm::conjugate(b.pose.q);
            j.frameA = before < 0 ? Pose { { 0, 0, 0 }, { 1, 0, 0, 0 } } : Pose { { 0, .25f, 0 }, along };
            j.frameB = { { 0, -.25f, 0 }, along };
            s.Join(j, before, links.back());
            before = links.back();
        }
        float most = 0.f;
        for (int step = 0; step < 600; ++step)
        {
            s.Step();
            if (step < 60) continue;
            for (int i = 1; i < 20; ++i)
                most = std::max(most, glm::distance(Transform(s.GetPose(links[i - 1]), { 0, .25f, 0 }), Transform(s.GetPose(links[i]), { 0, -.25f, 0 })));
        }
        return most;
    };
    Scenario("chain of 20 swinging down: widest gap in a joint", .02f, "m", [&](Sim& s) { return chain(s, .5f, JointType::Point); });
    Scenario("the same with 50 kg at its end (100 to 1): widest gap", .2f, "m", [&](Sim& s) { return chain(s, 50.f, JointType::Point); });
    Scenario("chain of cone-twist joints: widest gap", .02f, "m", [&](Sim& s) { return chain(s, .5f, JointType::ConeTwist); });
    Scenario("beam of 6 boxes, fixed joints, held at one end: sag", .1f, "m", [](Sim& s)
    {
        int before = -1;
        for (int i = 0; i < 6; ++i)
        {
            BodySpec b = Dynamic(Box({ .25f, .1f, .1f }), { .25f + .5f * i, 0, 0 });
            b.allowSleep = false;
            const int now = s.Add(b);
            JointSettings j;
            j.frameA.p = { before < 0 ? 0.f : .25f, 0, 0 };
            j.frameB.p = { -.25f, 0, 0 };
            s.Join(j, before, now);
            before = now;
        }
        s.Run(5.f);
        return -s.GetPose(before).p.y;
    });
    Scenario("spring of 100 N/m, 1 kg: period (part)", .02f, "", [](Sim& s)
    {
        BodySpec b = Dynamic(Ball(.1f), { .3f, 0, 0 });
        b.gravity = Vec3(0.f);
        b.allowSleep = false;
        const int i = s.Add(b);
        JointSettings j;
        j.type = JointType::SixDof;
        j.linearLower = { 1, 0, 0 };
        j.linearUpper = { -1, 0, 0 };
        j.linearStiffness = { 100, 0, 0 };
        s.Join(j, -1, i);
        std::vector<float> crossings;
        float last = .3f;
        for (int step = 1; step < 600; ++step)
        {
            s.Step();
            const float x = s.GetPose(i).p.x;
            if (last > 0.f && x <= 0.f) crossings.push_back((step - 1 + last / (last - x)) / 60.f);
            last = x;
        }
        if (crossings.size() < 3) return 1.f;
        return std::abs((crossings.back() - crossings.front()) / float(crossings.size() - 1) / .62831853f - 1.f);
    });
    Scenario("weight on that spring: length at rest (part)", .02f, "", [](Sim& s)
    {
        BodySpec b = Dynamic(Ball(.1f), { 0, 0, 0 });
        b.linearDamping = .9f;
        b.allowSleep = false;
        const int i = s.Add(b);
        JointSettings j;
        j.type = JointType::SixDof;
        j.linearLower = { 0, 1, 0 };
        j.linearUpper = { 0, -1, 0 };
        j.linearStiffness = { 0, 100, 0 };
        s.Join(j, -1, i);
        s.Run(10.f);
        return std::abs(s.GetPose(i).p.y / -.0981f - 1.f);
    });
}

// Which way angles, positions and motors count: saved scenes and imported
// joints rely on it. Pushed to a limit, a body stands exactly there.
void JointDirections()
{
    if (!Section("Joint limits and motors, their direction")) return;
    const auto pushed = [](const char* what, const JointSettings& settings, const Vec3& torque, const Vec3& force, const Pose& end, float allowed)
    {
        Sim s;
        BodySpec b = Dynamic(Box({ .5f, .4f, .3f }), {});
        b.gravity = force;
        b.linearDamping = b.angularDamping = .6f;
        b.allowSleep = false;
        const int i = s.Add(b);
        s.Join(settings, -1, i);
        for (int step = 0; step < 240; ++step)
        {
            s.bodies[i]->AddTorque(torque);
            s.Step();
        }
        const Pose at = s.GetPose(i);
        Row(what, std::max(glm::length(RotationBetween(end.q, at.q)), glm::distance(end.p, at.p)), allowed, "m, rad");
    };
    const Vec3 x(1, 0, 0), y(0, 1, 0), z(0, 0, 1);
    JointSettings j;
    j.type = JointType::Hinge;
    j.angularLower = { 0, 0, -.3f };
    j.angularUpper = { 0, 0, .8f };
    pushed("hinge pushed to its upper limit", j, { 0, 0, 5 }, {}, { {}, Turn(.8f, z) }, .04f);
    pushed("hinge pushed to its lower limit", j, { 0, 0, -5 }, {}, { {}, Turn(-.3f, z) }, .04f);
    j.type = JointType::Slider;
    j.linearLower = { -.4f, 0, 0 };
    j.linearUpper = { .7f, 0, 0 };
    j.angularLower = { -.2f, 0, 0 };
    j.angularUpper = { .5f, 0, 0 };
    pushed("slider pushed and turned up", j, { 5, 0, 0 }, { 5, 0, 0 }, { { .7f, 0, 0 }, Turn(.5f, x) }, .04f);
    pushed("slider pushed and turned down", j, { -5, 0, 0 }, { -5, 0, 0 }, { { -.4f, 0, 0 }, Turn(-.2f, x) }, .04f);
    j = {};
    j.type = JointType::SixDof;
    j.linearLower = { -.1f, -.2f, -.3f };
    j.linearUpper = { .2f, .3f, .4f };
    for (int axis = 0; axis < 3; ++axis)
        for (float sign : { 1.f, -1.f })
        {
            char name[96];
            JointSettings one = j;
            one.angularLower[axis] = -.25f;
            one.angularUpper[axis] = .6f;
            Vec3 torque(0.f), force(0.f), about(0.f), way(0.f);
            about[axis] = 1.f;
            way[axis] = sign > 0 ? one.linearUpper[axis] : one.linearLower[axis];
            torque[axis] = 5.f * sign;
            force[axis] = 5.f * sign;
            std::snprintf(name, sizeof(name), "six axes: %c pushed %s", "xyz"[axis], sign > 0 ? "up" : "down");
            // The angles are those of the world seen from the body: the other way round.
            pushed(name, one, torque, force, { way, Turn(sign > 0 ? .25f : -.6f, about) }, .04f);
        }
    JointSettings all = j;
    all.angularLower = { -.3f, -.4f, -.2f };
    all.angularUpper = { .5f, .3f, .6f };
    pushed("six axes: all pushed at once", all, { 4, 5, 3 }, { 3, -4, 5 },
        { { .2f, -.2f, .4f }, Quat(.96718f, .12612f, .21008f, .0672f) }, .06f);
    j = {};
    j.type = JointType::ConeTwist;
    j.swingY = .3f;
    j.swingZ = .7f;
    j.twist = .4f;
    pushed("cone twist: swing about y", j, { 0, 5, 0 }, {}, { {}, Turn(.3f, y) }, .06f);
    pushed("cone twist: swing about z", j, { 0, 0, 5 }, {}, { {}, Turn(.7f, z) }, .06f);
    pushed("cone twist: twist", j, { 5, 0, 0 }, {}, { {}, Turn(.4f, x) }, .06f);

    const auto motor = [](const char* what, const JointSettings& settings, bool linear, float speed, float allowed)
    {
        Sim s;
        BodySpec b = Dynamic(Box({ .5f, .4f, .3f }), {});
        b.gravity = Vec3(0.f);
        b.allowSleep = false;
        const int i = s.Add(b);
        s.Join(settings, -1, i);
        s.Run(2.f);
        const Vec3 v = linear ? s.Velocity(i) : s.Spin(i);
        Row(what, std::abs(v.x + v.y + v.z - speed), allowed, "/s");
    };
    j = {};
    j.type = JointType::Hinge;
    j.angularLower = { 0, 0, 1 };
    j.angularUpper = { 0, 0, -1 };
    j.angularMotor = true;
    j.angularSpeed = 2.f;
    j.angularTorque = 50.f;
    motor("hinge motor at 2 rad/s", j, false, 2.f, .05f);
    j = {};
    j.type = JointType::Slider;
    j.linearLower = { 1, 0, 0 };
    j.linearUpper = { -1, 0, 0 };
    j.linearMotor = true;
    j.linearSpeed = 1.5f;
    j.linearForce = 50.f;
    motor("slider motor at 1.5 m/s", j, true, 1.5f, .05f);
    j = {};
    j.type = JointType::Slider;
    j.angularLower = { 1, 0, 0 };
    j.angularUpper = { -1, 0, 0 };
    j.angularMotor = true;
    j.angularSpeed = 1.5f;
    j.angularTorque = 50.f;
    motor("slider turn motor at 1.5 rad/s, against x", j, false, -1.5f, .05f);
}

// The exact distance to a shape, to judge rays and sweeps by.
float DistanceTo(const Part& part, const Vec3& p)
{
    if (part.type == ShapeType::Sphere) return glm::length(p) - part.half.x;
    if (part.type == ShapeType::Capsule)
        return glm::length(p - Vec3(0, std::clamp(p.y, -part.half.y, part.half.y), 0)) - part.half.x;
    if (part.type == ShapeType::TriangleMesh)   // a square in y = 0
        return glm::length(p - Vec3(std::clamp(p.x, -.75f, .75f), 0, std::clamp(p.z, -.75f, .75f)));
    const Vec3 d = part.type == ShapeType::Box ? glm::abs(p) - part.half
        : Vec3(std::sqrt(p.x * p.x + p.z * p.z) - part.half.x, std::abs(p.y) - part.half.y, -FLT_MAX);
    return glm::length(glm::max(d, Vec3(0.f))) + std::min(std::max({ d.x, d.y, d.z }), 0.f);
}
void Queries()
{
    if (!Section("Queries")) return;
    struct Shape { const char* name; Part part; };
    const Shape shapes[] = { { "ball", Ball(.7f) }, { "box", Box({ .6f, .4f, .8f }) }, { "capsule", Capsule(.3f, .5f) },
        { "cylinder", Cylinder(.5f, .4f) }, { "hull", {} }, { "mesh", Grid(4, 1.5f) } };
    for (Shape shape : shapes)
    {
        // The hull is a box given as points, so that its distance is known too.
        const bool hull = shape.part.half == Vec3(.5f) && shape.part.type == ShapeType::Box;
        if (hull) shape.part = Box({ .6f, .4f, .8f });
        const Part exact = shape.part;
        if (hull)
        {
            std::vector<Vec3> corners;
            for (int i = 0; i < 8; ++i) corners.push_back(exact.half * Vec3(i & 1 ? 1 : -1, i & 2 ? 1 : -1, i & 4 ? 1 : -1));
            shape.part = Hull(std::move(corners));
        }
        for (float radius : { 0.f, .25f })
        {
            const auto measure = [&](Sim& s, bool misses)
            {
                std::mt19937 random(7);
                std::uniform_real_distribution<float> unit(-1.f, 1.f);
                const auto direction = [&]
                {
                    Vec3 v;
                    do v = { unit(random), unit(random), unit(random) }; while (LengthSquared(v) < .01f || LengthSquared(v) > 1.f);
                    return glm::normalize(v);
                };
                BodySpec b;
                b.parts = { shape.part };
                b.motion = Motion::Static;
                b.pose = { { 10, 20, -30 }, Turn(.8f, { 1, 2, 3 }) };
                s.Add(b);
                s.Step();
                float worst = 0.f;
                int wrong = 0;
                for (int i = 0; i < 4000; ++i)
                {
                    const Vec3 from = b.pose.p + direction() * 3.f, to = b.pose.p + direction() * .5f + (b.pose.p - from) * .6f;
                    const float length = glm::distance(from, to);
                    float way = 0.f;
                    bool hit = false;
                    for (int k = 0; k < 1000 && way <= length && !hit; ++k)
                    {
                        const float d = DistanceTo(exact, InverseTransform(b.pose, from + (to - from) * (way / length))) - radius;
                        hit = d < 2e-5f;
                        way += std::max(d, 1e-5f);
                    }
                    const auto hits = radius > 0.f ? s.Sweep(from, to, radius) : s.Ray(from, to);
                    if (hits.empty() == hit) { ++wrong; continue; }
                    if (hit) worst = std::max(worst, std::abs(DistanceTo(exact, InverseTransform(b.pose, from + (to - from) * hits[0].fraction)) - radius));
                }
                return misses ? float(wrong) / 4000.f : worst;
            };
            char name[128];
            std::snprintf(name, sizeof(name), "%s: %s off the surface by", shape.name, radius > 0.f ? "sweeps end" : "rays end");
            Scenario(name, .002f, "m", [&](Sim& s) { return measure(s, false); });
            std::snprintf(name, sizeof(name), "%s: %s wrongly hit or missed (part)", shape.name, radius > 0.f ? "sweeps" : "rays");
            Scenario(name, .001f, "", [&](Sim& s) { return measure(s, true); });
        }
    }
    Sim s;
    BodySpec b;
    b.parts = { Box(Vec3(1.f)) };
    b.motion = Motion::Static;
    b.layer = 4;
    s.Add(b);
    std::vector<RayHit> hits;
    s.world.RayCast({ -5, 0, 0 }, { 10, 0, 0 }, 4, hits);
    Check("a ray hits a body placed since the last step", hits.size() == 1 && std::abs(hits[0].fraction - .4f) < 1e-4f);
    hits.clear();
    s.world.RayCast({ -5, 0, 0 }, { 10, 0, 0 }, 3, hits);
    Check("and not one on another layer", hits.empty());
}

void Behaviour()
{
    if (!Section("Sleep, triggers, layers, moving ground")) return;
    {
        Sim s;
        const int ground = s.Add(Ground());
        std::vector<int> boxes;
        for (int i = 0; i < 5; ++i) boxes.push_back(s.Add(Dynamic(Box(Vec3(.5f)), { 0, .5f + i, 0 })));
        s.Run(3.f);
        Check("a tower at rest falls asleep", !s.Awake(boxes[0]) && !s.Awake(boxes[4]));
        Check("asleep, it still reports its contacts", s.Touching(ground, boxes[0]) && s.Touching(boxes[0], boxes[1]));
        BodySpec ball = Dynamic(Ball(.3f), { -5, 4.5f, 0 }, 3.f);
        ball.velocity = { 15, 0, 0 };
        s.Add(ball);
        s.Run(1.f);
        Check("a ball wakes it", s.Awake(boxes[4]) || std::abs(s.GetPose(boxes[4]).p.x) > .1f);
        s.Run(8.f);
        s.Remove(ground);
        s.Run(1.f);
        Check("without its ground it falls", s.GetPose(boxes[0]).p.y < -1.f);
    }
    {
        Sim s;
        BodySpec zone;
        zone.parts = { Box(Vec3(1.f)) };
        zone.motion = Motion::Static;
        zone.trigger = true;
        const int trigger = s.Add(zone), ball = s.Add(Dynamic(Ball(.2f), { 0, 3, 0 }));
        bool inside = false;
        for (int i = 0; i < 120; ++i) { s.Step(1.f / 60.f); inside |= s.Touching(trigger, ball); }
        Check("a trigger notices a ball and lets it through", inside && s.GetPose(ball).p.y < -5.f && !s.Touching(trigger, ball));
        BodySpec walker = zone;
        walker.motion = Motion::Kinematic;
        walker.trigger = false;
        walker.pose.p = { 5, 0, 0 };
        const int kinematic = s.Add(walker);
        s.SetPose(kinematic, { { 1.5f, 0, 0 }, { 1, 0, 0, 0 } });
        s.Step(1.f / 60.f);
        s.Step(1.f / 60.f);
        Check("a trigger notices a kinematic body", s.Touching(trigger, kinematic));
    }
    {
        Sim s;
        BodySpec ground = Ground();
        ground.layer = 2;
        s.Add(ground);
        BodySpec b = Dynamic(Ball(.2f), { 0, 1, 0 });
        b.mask = 1;
        const int through = s.Add(b);
        b.mask = 3;
        b.pose.p.x = 3.f;
        const int stays = s.Add(b);
        s.Run(2.f);
        Check("masks decide who collides", s.GetPose(through).p.y < -3.f && s.GetPose(stays).p.y > 0.f);
    }
    Scenario("box on a platform moving at 2 m/s: slips behind in 3 s", .15f, "m", [](Sim& s)
    {
        BodySpec p;
        p.parts = { Box({ 3, .25f, 3 }) };
        p.motion = Motion::Kinematic;
        const int platform = s.Add(p);
        BodySpec b = Dynamic(Box(Vec3(.5f)), { 0, .75f, 0 });
        b.friction = .8f;
        const int i = s.Add(b);
        s.Run(.5f);
        float x = 0.f;
        for (int step = 0; step < 180; ++step) { x += 2.f / 60.f; s.SetPose(platform, { { x, 0, 0 }, { 1, 0, 0, 0 } }); s.Step(); }
        return std::max(0.f, std::abs(x - s.GetPose(i).p.x) - 4.f / (2.f * .4f * 9.81f));   // less what starting up costs
    });
    Scenario("lift going up at 3 m/s: box off its floor", .03f, "m", [](Sim& s)
    {
        BodySpec p;
        p.parts = { Box({ 3, .25f, 3 }) };
        p.motion = Motion::Kinematic;
        const int platform = s.Add(p), i = s.Add(Dynamic(Box(Vec3(.5f)), { 0, .75f, 0 }));
        s.Run(.5f);
        float y = 0.f, most = 0.f;
        for (int step = 0; step < 120; ++step)
        {
            y += 3.f / 60.f;
            s.SetPose(platform, { { 0, y, 0 }, { 1, 0, 0, 0 } });
            s.Step();
            if (step > 30) most = std::max(most, std::abs(s.GetPose(i).p.y - y - .75f));
        }
        return most;
    });
    {
        // The same pile on one and on many threads, to the last bit.
        const auto pile = [](bool threads)
        {
            Sim s(threads);
            s.Add(Ground());
            std::mt19937 random(3);
            std::uniform_real_distribution<float> unit(-1.f, 1.f);
            for (int i = 0; i < 600; ++i)
            {
                // One number after the other: a compiler may take a call's arguments in any order.
                const float atZ = unit(random) * 3.f, atX = unit(random) * 3.f;
                const Vec3 at(atX, 1.f + i * .08f, atZ);
                BodySpec b = Dynamic(i % 4 == 0 ? Ball(.25f) : i % 4 == 1 ? Capsule(.15f, .2f) : i % 4 == 2 ? Cylinder(.2f, .2f) : Box({ .25f, .2f, .3f }), at);
                const float axisX = unit(random), axisZ = unit(random), angle = unit(random) * 3.f;
                b.pose.q = Turn(angle, { axisX, 1.1f, axisZ });
                s.Add(b);
            }
            s.Run(4.f);
            uint64_t hash = 1469598103934665603ull;
            for (const Body* body : s.world.Bodies())
            {
                const Pose pose = body->GetPose();
                unsigned char bytes[sizeof(Pose)];
                std::memcpy(bytes, &pose, sizeof(pose));
                for (unsigned char byte : bytes) hash = (hash ^ byte) * 1099511628211ull;
            }
            return hash;
        };
        const uint64_t one = pile(false);
        Check("600 bodies: the same result on one and on many threads", one == pile(true));
        Check("and the same again", one == pile(true));
    }
}

void Cloth()
{
    if (!Section("Cloth")) return;
    Scenario("20 x 20 nodes hung from one side: longest stretch (part)", .06f, "", [](Sim& s)
    {
        s.Cloth(20, .1f, 3.f, 1.f, 1, 10, .02f);
        s.Run(5.f);
        const auto nodes = s.ClothNodes();
        float most = 0.f;
        for (int z = 0; z + 1 < 20; ++z) for (int x = 0; x < 20; ++x)
            most = std::max(most, glm::distance(nodes[z * 20 + x], nodes[(z + 1) * 20 + x]) / .1f - 1.f);
        return most;
    });
    Scenario("swinging 5 s: highest above its hold", .05f, "m", [](Sim& s)
    {
        s.Cloth(20, .1f, 3.f, 1.f, 1, 10, .02f);
        float most = 0.f;
        for (int i = 0; i < 300; ++i)
        {
            s.Step();
            float middle = 0.f;
            const auto nodes = s.ClothNodes();
            for (const Vec3& p : nodes) middle += p.y / float(nodes.size());
            most = std::max(most, middle - 3.f);
        }
        return most;
    });
    Scenario("dropped on a ball: deepest node inside it", .005f, "m", [](Sim& s)
    {
        BodySpec b;
        b.parts = { Ball(.5f) };
        b.motion = Motion::Static;
        s.Add(b);
        s.Cloth(30, .08f, 1.f, 1.f, 0, 10, .02f);
        float most = 0.f;
        for (int i = 0; i < 150; ++i) { s.Step(); for (const Vec3& p : s.ClothNodes()) most = std::max(most, .5f - glm::length(p)); }
        return most;
    });
    Scenario("trampoline: how far a 1 kg ball sags into it", 1.f, "m", [](Sim& s)
    {
        s.Cloth(20, .1f, 1.f, 1.f, 3, 10, .02f);
        const int i = s.Add(Dynamic(Ball(.25f), { 0, 1.5f, 0 }));
        s.Run(5.f);
        return std::abs(s.GetPose(i).p.y - 1.25f);
    });
    Scenario("small ball (r 6 cm) on a net of 20 cm: falls through", 0.f, "", [](Sim& s)
    {
        s.Cloth(10, .2f, 1.f, 1.f, 3, 10, .02f);
        const int i = s.Add(Dynamic(Ball(.06f), { .1f, 1.4f, .07f }, .1f));
        s.Run(3.f);
        return s.GetPose(i).p.y < .3f ? 1.f : 0.f;
    });
}

// Everything at once, at random: nothing may explode, vanish or differ
// between one thread and many.
void Soak(bool crush)
{
    // crush: the paddle presses bodies into the ground with a force nothing can resist.
    if (!Section(crush ? "Crushing soak" : "Soak")) return;
    float fastest = 0.f, gap = 0.f, lowest = 0.f;
    int broken = 0, differing = 0;
    for (unsigned scene = firstScene; scene <= lastScene; ++scene)
    {
        uint64_t hashes[2] = {};
        for (const bool threads : { false, true })
        {
            Sim s(threads);
            std::vector<char> gone(1000, 0);
            std::mt19937 random(scene);
            std::uniform_real_distribution<float> unit(-1.f, 1.f);
            const auto size = [&] { return .15f + .1f * (unit(random) + 1.f); };
            // Numbers are drawn one after the other: a compiler may take a call's arguments in any order,
            // and Windows and Linux would test other scenes.
            const auto turn = [&]
            {
                const float axisX = unit(random), axisZ = unit(random), angle = 3.f * unit(random);
                return Turn(angle, { axisX, 1.1f, axisZ });
            };
            BodySpec ground = Ground();
            if (scene & 1) { ground.parts = { Grid(40, 40.f) }; ground.pose.p = Vec3(0.f); }
            s.Add(ground);
            for (int side = 0; side < 4; ++side)
            {
                BodySpec wall = Ground();
                wall.parts = { Box(side < 2 ? Vec3(.5f, 10, 6) : Vec3(6, 10, .5f)) };
                wall.pose.p = side < 2 ? Vec3(side ? 5.5f : -5.5f, 9, 0) : Vec3(0, 9, side == 2 ? 5.5f : -5.5f);
                s.Add(wall);
            }
            BodySpec paddle = Ground();
            paddle.motion = Motion::Kinematic;
            paddle.parts = { Box({ 3, .3f, .2f }) };
            paddle.pose.p = { 0, 1.3f, 0 };
            const int mover = s.Add(paddle);
            struct Link { int a, b; Vec3 onA, onB; };
            std::vector<Link> links;
            std::vector<int> live;
            const auto add = [&](const Vec3& at)
            {
                Part part;
                switch (random() % 5)
                {
                case 0: part = Box({ size(), size(), size() }); break;
                case 1: part = Ball(size()); break;
                case 2: { const float height = size(), radius = size() * .7f; part = Capsule(radius, height); break; }
                case 3: { const float height = size(), radius = size(); part = Cylinder(radius, height); break; }
                default:
                {
                    std::vector<Vec3> points;
                    for (int i = 0; i < 12; ++i)
                    {
                        const float z = unit(random), y = unit(random), x = unit(random);
                        points.push_back(Vec3(x, y, z) * .3f);
                    }
                    part = Hull(std::move(points));
                }
                }
                BodySpec b = Dynamic(std::move(part), at, .2f + 5.f * (unit(random) + 1.f));
                if (random() % 4 == 0) b.parts.push_back(Ball(.15f, { { .25f, .1f, 0 }, { 1, 0, 0, 0 } }));
                b.pose.q = turn();
                b.friction = .5f + .5f * unit(random);
                b.restitution = random() % 3 ? 0.f : .5f;
                b.continuous = random() % 8 == 0;
                live.push_back(s.Add(b));
                return live.back();
            };
            for (int i = 0; i < 60; ++i) add({ unit(random) * 4.f, 1.5f + .12f * i, unit(random) * 4.f });
            for (int chain = 0; chain < 6; ++chain)
            {
                int before = -1;
                const float startZ = unit(random) * 3.f, startX = unit(random) * 3.f;
                const Vec3 start(startX, 5.f + chain, startZ);
                for (int i = 0; i < 5; ++i)
                {
                    const int now = add(start + Vec3(0, i * .8f, 0));
                    const Pose p = s.GetPose(now);
                    if (before >= 0)
                    {
                        JointSettings j;
                        j.type = JointType((chain + i) % 6);
                        if (j.type == JointType::Slider) j.type = JointType::Point;   // its ends may part
                        const Pose q = s.GetPose(before);
                        const Vec3 middle = .5f * (p.p + q.p);
                        j.frameA = { InverseTransform(q, middle), glm::conjugate(q.q) };
                        j.frameB = { InverseTransform(p, middle), glm::conjugate(p.q) };
                        j.swingY = j.swingZ = .6f; j.twist = .3f;
                        j.angularLower = Vec3(-.5f); j.angularUpper = Vec3(.5f);
                        s.Join(j, before, now);
                        links.push_back({ before, now, j.frameA.p, j.frameB.p });
                    }
                    before = now;
                }
            }
            if (scene % 4 == 0) s.Cloth(12, .3f, 4.f, 2.f, 2, 8, .02f);
            for (int step = 0; step < 420; ++step)
            {
                const float angle = step * .02f;
                s.SetPose(mover, { { 0, crush ? .6f + .3f * std::sin(angle) : 1.3f + .1f * std::sin(angle), 0 }, Turn(angle, { 0, 1, 0 }) });
                if (step % 60 == 30) { const int i = live[random() % 60]; s.Remove(i); gone[i] = 1; live.erase(std::find(live.begin(), live.end(), i)); }
                s.Step(step % 50 == 7 ? 1.f / 30.f : 1.f / 60.f);
                for (int i : live)
                {
                    const Vec3 p = s.GetPose(i).p;
                    if (!IsFinite(p) || !IsFinite(s.Spin(i))) { ++broken; continue; }
                    if (step > 200) fastest = std::max(fastest, glm::length(s.Velocity(i)));
                    if (!threads && std::getenv("DYNAMICS_TRACE") && (p.y < -.05f || (step > 200 && glm::length(s.Velocity(i)) > 14.f)))
                        std::printf("    scene %u step %d body %d at %.2f %.2f %.2f, %.1f m/s, spin %.1f\n", scene, step, i, p.x, p.y, p.z,
                            glm::length(s.Velocity(i)), glm::length(s.Spin(i)));
                    lowest = std::max(lowest, -p.y);
                }
                if (step > 200)
                    for (const Link& link : links)
                        if (!gone[link.a] && !gone[link.b])
                            gap = std::max(gap, glm::distance(Transform(s.GetPose(link.a), link.onA), Transform(s.GetPose(link.b), link.onB)));
            }
            uint64_t hash = 1469598103934665603ull;
            for (int i : live)
            {
                const Pose pose = s.GetPose(i);
                unsigned char bytes[sizeof(Pose)];
                std::memcpy(bytes, &pose, sizeof(pose));
                for (unsigned char byte : bytes) hash = (hash ^ byte) * 1099511628211ull;
            }
            hashes[threads] = hash;
        }
        differing += hashes[0] != hashes[1];
    }
    Row("random scenes: broken numbers", float(broken), 0.f);
    Row("fastest body once things have settled", fastest, crush ? 25.f : 20.f, "m/s");
    Row("deepest center below the ground", lowest, crush ? .3f : .05f, "m");
    Row("widest gap in a joint", gap, crush ? .6f : .12f, "m");
    Row("scenes that differ with threads", float(differing), 0.f);
}
}

int main(int count, char** arguments)
{
    if (count > 1) only = arguments[1];
    if (count > 3) { firstScene = unsigned(std::atoi(arguments[2])); lastScene = unsigned(std::atoi(arguments[3])); }
    std::printf("  %-58s %11s %11s\n", "error of", "is", "allowed");
    Movement();
    Inertia();
    Impacts();
    Resting();
    Surfaces();
    HillEnergy();
    Joints();
    JointDirections();
    Queries();
    Behaviour();
    Cloth();
    Soak(false);
    Soak(true);
    std::printf("%d checks, %d failed\n", rows, failures);
    return failures ? 1 : 0;
}
