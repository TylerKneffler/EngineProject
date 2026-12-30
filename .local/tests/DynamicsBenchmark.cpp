// How long a step takes in Bullet, in Engine::Dynamics on one thread and on
// all of them. The same bodies in the same places; the median of the steps
// while everything moves, and after it has come to rest (sleep turned off).
#include "DynamicsSims.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>

using namespace Sims;

namespace
{
using Clock = std::chrono::steady_clock;
BodySpec Fixed(Part part, const Vec3& at) { BodySpec s; s.parts = { std::move(part) }; s.motion = Motion::Static; s.pose.p = at; s.friction = 1.f; return s; }
BodySpec Loose(Part part, const Vec3& at, const Quat& q = { 1, 0, 0, 0 })
{ BodySpec s; s.parts = { std::move(part) }; s.pose = { at, q }; s.friction = .6f; s.allowSleep = false; s.angularDamping = .05f; return s; }
Part Hills(int n, float size)
{
    std::vector<Vec3> points;
    std::vector<uint32_t> indices;
    for (int z = 0; z <= n; ++z) for (int x = 0; x <= n; ++x)
    {
        const float u = (float(x) / n - .5f) * size, v = (float(z) / n - .5f) * size;
        points.push_back({ u, .6f * std::sin(u * .5f) * std::cos(v * .4f), v });
    }
    for (int z = 0; z < n; ++z) for (int x = 0; x < n; ++x)
    {
        const uint32_t a = z * (n + 1) + x, b = a + 1, c = a + n + 1, d = c + 1;
        for (uint32_t i : { a, c, b, b, c, d }) indices.push_back(i);
    }
    return Mesh(std::move(points), std::move(indices));
}
void Pile(Sim& s, int count, bool mesh, bool boxesOnly)
{
    s.Add(mesh ? Fixed(Hills(120, 60.f), {}) : Fixed(Box({ 40, 1, 40 }), { 0, -1, 0 }));
    std::mt19937 random(5);
    std::uniform_real_distribution<float> unit(-1.f, 1.f);
    std::vector<Vec3> corners;
    for (int i = 0; i < 14; ++i) { const float a = i * 2.4f, y = 1.f - (i + .5f) / 7.f; corners.push_back(.3f * Vec3(std::cos(a) * std::sqrt(1 - y * y), y, std::sin(a) * std::sqrt(1 - y * y))); }
    const int side = int(std::ceil(std::cbrt(float(count) * 2.f)));
    for (int i = 0; i < count; ++i)
    {
        const Vec3 at((i % side - .5f * side) * .75f + .1f * unit(random), 1.5f + (i / (side * side)) * .75f, (i / side % side - .5f * side) * .75f + .1f * unit(random));
        const Quat q = glm::angleAxis(3.f * unit(random), glm::normalize(Vec3(unit(random), 1.2f, unit(random))));
        const int kind = boxesOnly ? 0 : i % 5;
        s.Add(Loose(kind == 0 ? Box({ .3f, .2f, .25f }) : kind == 1 ? Ball(.25f) : kind == 2 ? Capsule(.15f, .2f) : kind == 3 ? Cylinder(.2f, .25f) : Hull(corners), at, q));
    }
}
void Ragdolls(Sim& s, int count)
{
    s.Add(Fixed(Box({ 40, 1, 40 }), { 0, -1, 0 }));
    const int side = int(std::ceil(std::sqrt(float(count))));
    for (int i = 0; i < count; ++i)
    {
        const Vec3 at((i % side - .5f * side) * 1.6f, 1.6f, (i / side - .5f * side) * 1.6f);
        const auto part = [&](float r, float half, const Vec3& p) { BodySpec b = Loose(Capsule(r, half), at + p); b.mass = 5.f; return s.Add(b); };
        const auto join = [&](int a, int b, const Vec3& onA, const Vec3& onB, JointType type)
        {
            JointSettings j;
            j.type = type;
            j.frameA.p = onA; j.frameB.p = onB;
            j.swingY = j.swingZ = .8f; j.twist = .4f;
            j.angularLower = { 0, 0, -1.6f }; j.angularUpper = { 0, 0, 0 };
            s.Join(j, a, b);
        };
        const int hips = part(.14f, .08f, { 0, 0, 0 }), chest = part(.16f, .12f, { 0, .42f, 0 }), head = part(.12f, .05f, { 0, .85f, 0 });
        join(hips, chest, { 0, .2f, 0 }, { 0, -.22f, 0 }, JointType::ConeTwist);
        join(chest, head, { 0, .27f, 0 }, { 0, -.16f, 0 }, JointType::ConeTwist);
        for (float x : { -1.f, 1.f })
        {
            const int upper = part(.07f, .13f, { x * .3f, .35f, 0 }), lower = part(.06f, .13f, { x * .3f, -.02f, 0 });
            join(chest, upper, { x * .3f, .12f, 0 }, { 0, .19f, 0 }, JointType::ConeTwist);
            join(upper, lower, { 0, -.19f, 0 }, { 0, .18f, 0 }, JointType::Hinge);
            const int thigh = part(.09f, .16f, { x * .12f, -.45f, 0 }), shin = part(.07f, .17f, { x * .12f, -.9f, 0 });
            join(hips, thigh, { x * .12f, -.2f, 0 }, { 0, .25f, 0 }, JointType::ConeTwist);
            join(thigh, shin, { 0, -.23f, 0 }, { 0, .22f, 0 }, JointType::Hinge);
        }
    }
}
template <class F> void Compare(const char* name, F&& build, int steps)
{
    // Step by step in turn, so that whatever else the computer does hits all alike.
    std::unique_ptr<Sim> sims[3] = { std::make_unique<BulletSim>(), std::make_unique<OwnSim>(false), std::make_unique<OwnSim>(true) };
    std::vector<float> times[3][2];
    for (auto& s : sims) build(*s);
    for (int i = 0; i < steps; ++i)
        for (int which = 0; which < 3; ++which)
        {
            const auto start = Clock::now();
            sims[which]->Step();
            times[which][i * 2 >= steps].push_back(std::chrono::duration<float, std::milli>(Clock::now() - start).count());
        }
    float medians[3][2];
    for (int which = 0; which < 3; ++which)
        for (int half = 0; half < 2; ++half)
        {
            auto& t = times[which][half];
            std::nth_element(t.begin(), t.begin() + t.size() / 2, t.end());
            medians[which][half] = t[t.size() / 2];
        }
    std::printf("%-30s", name);
    for (int half = 0; half < 2; ++half)
        std::printf("  %s: Bullet %6.2f, ours %6.2f, threads %5.2f ms", half ? "resting" : "moving", medians[0][half], medians[1][half], medians[2][half]);
    const WorldStatistics& x = static_cast<OwnSim&>(*sims[1]).world.Statistics();
    std::printf("\n    %d patches, %d colors; pairs %.2f, shapes %.2f, solver %.2f, rest %.2f, soft %.2f ms\n",
        x.patches, x.colors, x.broadMs, x.narrowMs, x.solveMs, x.finishMs, x.softMs);
}
}
int main(int count, char** arguments)
{
    const auto wanted = [&](const char* name) { return count < 2 || std::strstr(name, arguments[1]); };
    const auto run = [&](const char* name, int steps, auto&& build) { if (wanted(name)) Compare(name, build, steps); };
    run("1000 mixed bodies on a box", 360, [](Sim& s) { Pile(s, 1000, false, false); });
    run("1000 boxes on a box", 360, [](Sim& s) { Pile(s, 1000, false, true); });
    run("1000 mixed bodies on hills", 360, [](Sim& s) { Pile(s, 1000, true, false); });
    run("100 ragdolls", 360, [](Sim& s) { Ragdolls(s, 100); });
    run("pyramid of 30 rows", 240, [](Sim& s)
    {
        s.Add(Fixed(Box({ 40, 1, 40 }), { 0, -1, 0 }));
        for (int row = 0; row < 30; ++row) for (int i = 0; i < 30 - row; ++i)
            s.Add(Loose(Box(Vec3(.5f)), { (i - .5f * (29 - row)) * 1.05f, .5f + row, 0 }));
    });
    run("30 bodies", 600, [](Sim& s) { Pile(s, 30, false, false); });
    run("cloth of 40 x 40 on a ball", 240, [](Sim& s) { s.Add(Fixed(Ball(.7f), {})); s.Cloth(40, .06f, 1.f, 1.f, 0, 8, .02f); });
    return 0;
}
