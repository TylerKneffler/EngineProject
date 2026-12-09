// Paths drawn on the ground (todo.md landscape demo step 7): SplinePath's
// Follow ground and Resample points, its new properties through a scene
// save and load, and point insertion order. (The terrain branch also times
// trail edits; that needs its terrain trails.)
#include "Core/Components/Path/SplineGround.h"
#include "Core/Components/Path/SplinePath.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/SceneSerializer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <random>
#include <string>
#include <vector>

namespace
{
int g_failures = 0;
void RequireAt(bool condition, const char* text, int line)
{
    if (condition) return;
    std::cerr << "SplineEditing failed at line " << line << ": " << text << '\n';
    ++g_failures;
}
#define Require(condition) RequireAt((condition), #condition, __LINE__)

bool Near(double a, double b, double tolerance = 1e-4) { return std::abs(a - b) <= tolerance; }

using Engine::Path::FollowGroundHeights;
using Engine::Path::FollowGroundSettings;
using Engine::Path::GroundFunction;
using Engine::Path::ResamplePolyline;

// A 50 m hill centred at x = 100 (sigma 20 m), flat elsewhere.
double Hill(double x, double) { return 50.0 * std::exp(-(x - 100.0) * (x - 100.0) / (2.0 * 20.0 * 20.0)); }

std::vector<glm::dvec3> StraightPath(double from, double to, double step)
{
    std::vector<glm::dvec3> points;
    for (double x = from; x <= to + 1e-9; x += step) points.push_back({x, 0.0, 0.0});
    return points;
}

SplinePath* MakePath(Engine::Scene::Scene& scene, const std::vector<glm::dvec3>& points,
    int interpolation = static_cast<int>(SplinePath::Interpolation::Linear))
{
    auto* object = scene.AddObject("Path");
    auto* path = object->AddComponent<SplinePath>();
    path->interpolation = interpolation;
    for (size_t i = 0; i < points.size(); ++i)
    {
        auto* point = scene.AddObject("Point " + std::to_string(i + 1));
        scene.SetParentLocal(point, object);
        point->transform.position = points[i];
    }
    return path;
}

void TestFollowGround()
{
    const GroundFunction ground = [](double x, double z) -> std::optional<double> { return Hill(x, z); };
    const auto points = StraightPath(0.0, 200.0, 10.0);

    // No window: the ground under each point plus the offset.
    FollowGroundSettings walk;
    walk.offset = 1.7;
    auto heights = FollowGroundHeights(points, false, walk, ground);
    Require(heights.size() == points.size());
    for (size_t i = 0; i < points.size(); ++i)
        Require(heights[i] && Near(*heights[i], Hill(points[i].x, 0.0) + 1.7));

    // Mean ground over 60 m: never under the ground at a point, and above it
    // at the hill's foot (the hill pulls the mean up).
    FollowGroundSettings average;
    average.window = 60.0;
    heights = FollowGroundHeights(points, false, average, ground);
    for (size_t i = 0; i < points.size(); ++i)
        Require(heights[i] && *heights[i] >= Hill(points[i].x, 0.0) - 1e-9);
    Require(*heights[6] > Hill(60.0, 0.0) + 3.0);       // x = 60
    Require(Near(*heights[10], Hill(100.0, 0.0), 1e-6)); // the top: clamped to the ground

    // Highest ground in a 100 m window, 30 m above: every point at least 30 m
    // above its ground, and the climb starts well before the hill (x = 60
    // sees the top, 40 m away, inside its +-50 m window).
    FollowGroundSettings flight;
    flight.offset = 30.0;
    flight.window = 100.0;
    flight.highest = true;
    heights = FollowGroundHeights(points, false, flight, ground);
    for (size_t i = 0; i < points.size(); ++i)
        Require(heights[i] && *heights[i] >= Hill(points[i].x, 0.0) + 30.0 - 1e-9);
    Require(*heights[6] > Hill(60.0, 0.0) + 30.0 + 30.0);
    Require(*heights[10] >= 80.0 - 1e-9);
    // Far from the hill (x = 0: its window ends at 50 m, the easing reaches
    // windows ending at 75 m) the flight stays low.
    Require(*heights[0] < 30.0 + 10.0);
    // Eased: neighbours differ by less than the raw window maximum jumps.
    for (size_t i = 1; i < points.size(); ++i) Require(std::abs(*heights[i] - *heights[i - 1]) < 25.0);

    // The window sees ground between points too (a narrow ridge between two
    // points 100 m apart).
    const GroundFunction ridge = [](double x, double) -> std::optional<double>
    { return std::abs(x - 50.0) < 3.0 ? 40.0 : 0.0; };
    FollowGroundSettings over;
    over.window = 120.0;
    over.highest = true;
    heights = FollowGroundHeights({{0, 0, 0}, {100, 0, 0}}, false, over, ridge);
    Require(heights[0] && Near(*heights[0], 40.0) && heights[1] && Near(*heights[1], 40.0));

    // A loop's window wraps past its first point: a bump near the last
    // point (on the closing segment) raises the first.
    const std::vector<glm::dvec3> square{{0, 0, 0}, {100, 0, 0}, {100, 0, 100}, {0, 0, 100}};
    const GroundFunction bump = [](double x, double z) -> std::optional<double>
    { return (x < 1.0 && z > 10.0 && z < 20.0) ? 25.0 : 0.0; };
    FollowGroundSettings loop;
    loop.window = 70.0;
    loop.highest = true;
    heights = FollowGroundHeights(square, true, loop, bump);
    Require(heights[0] && *heights[0] > 5.0);
    heights = FollowGroundHeights(square, false, loop, bump);
    Require(heights[0] && Near(*heights[0], 0.0)); // open: no closing segment

    // No ground: the point keeps its height.
    const GroundFunction half = [](double x, double) -> std::optional<double>
    { if (x < 50.0) return std::nullopt; return 5.0; };
    heights = FollowGroundHeights(StraightPath(0.0, 100.0, 25.0), false, walk, half);
    Require(!heights[0] && !heights[1] && heights[2] && Near(*heights[2], 6.7));

    // On a path's point objects, under a moved parent: world heights.
    Engine::Scene::Scene scene;
    SplinePath* path = MakePath(scene, StraightPath(0.0, 200.0, 20.0));
    path->Owner->transform.position = {0.0, 5.0, 0.0};
    path->groundOffset = 2.f;
    Require(path->FollowGround(ground) == 11);
    for (auto* point : path->GetControlPointObjects())
    {
        const glm::dvec3 world = point->transform.GetWorldPositionD();
        Require(Near(world.y, Hill(world.x, 0.0) + 2.0, 1e-3));
    }
    // Again on the same ground: nothing moves (no scene change).
    Require(path->FollowGround(ground) == 0);
}

void TestResample()
{
    // Even spacing fitted to the length.
    const auto line = StraightPath(0.0, 100.0, .5);
    auto points = ResamplePolyline(line, false, 10.0, 0.0);
    Require(points.size() == 11);
    for (size_t i = 0; i < points.size(); ++i) Require(Near(points[i].x, 10.0 * i, 1e-6));
    points = ResamplePolyline(line, false, 7.0, 0.0);
    Require(points.size() == 15); // 100 / 7 = 14.3: 14 gaps of 7.14 m
    for (size_t i = 1; i < points.size(); ++i)
        Require(Near(glm::length(points[i] - points[i - 1]), 100.0 / 14.0, 1e-6));

    // A closed square: the loop closes itself (no repeated first point).
    std::vector<glm::dvec3> square;
    for (const auto& corner : {glm::dvec3(0, 0, 0), glm::dvec3(100, 0, 0), glm::dvec3(100, 0, 100), glm::dvec3(0, 0, 100)})
        square.push_back(corner);
    std::vector<glm::dvec3> dense;
    for (size_t i = 0; i < square.size(); ++i)
        for (int s = 0; s < 100; ++s)
            dense.push_back(glm::mix(square[i], square[(i + 1) % 4], s / 100.0));
    points = ResamplePolyline(dense, true, 10.0, 0.0);
    Require(points.size() == 40);
    Require(glm::length(points.front() - points.back()) > 1.0);
    // Simplified, a square keeps its four corners.
    points = ResamplePolyline(dense, true, 10.0, .05);
    Require(points.size() == 4);
    for (const auto& corner : square)
        Require(Engine::Path::DistanceToPolyline(corner, points, true) < 1e-6);

    // An L keeps its ends and corner; an arc keeps its shape within the
    // tolerance with far fewer points.
    std::vector<glm::dvec3> l;
    for (int i = 0; i <= 200; ++i) l.push_back({std::min(i, 100) * 1.0, 0.0, std::max(i - 100, 0) * 1.0});
    points = ResamplePolyline(l, false, 5.0, .1);
    Require(points.size() == 3 && Near(points[1].x, 100.0) && Near(points[1].z, 0.0));
    std::vector<glm::dvec3> arc;
    for (int i = 0; i <= 2000; ++i)
    {
        const double angle = 1.5707963267948966 * i / 2000.0;
        arc.push_back({50.0 * std::cos(angle), 0.0, 50.0 * std::sin(angle)});
    }
    const auto even = ResamplePolyline(arc, false, 1.0, 0.0);
    const auto simple = ResamplePolyline(arc, false, 1.0, .25);
    Require(simple.size() < even.size() / 3 && simple.size() >= 4);
    double worst = 0.0;
    for (const auto& sample : arc) worst = std::max(worst, Engine::Path::DistanceToPolyline(sample, simple, false));
    // The tolerance plus the chord's sagitta at 1 m spacing (r = 50: 2.5 mm).
    Require(worst <= .25 + .003);
    Require(Near(simple.front().x, 50.0) && Near(simple.back().z, 50.0));

    // On a path: point objects reused, added and renumbered, in order.
    Engine::Scene::Scene scene;
    SplinePath* path = MakePath(scene, {{0, 0, 0}, {37, 0, 0}, {100, 0, 0}});
    auto* first = path->GetControlPointObjects().front();
    path->resampleSpacing = 10.f;
    Require(path->ResamplePoints());
    auto objects = path->GetControlPointObjects();
    Require(objects.size() == 11 && objects.front() == first);
    for (size_t i = 0; i < objects.size(); ++i)
    {
        Require(Near(objects[i]->transform.GetWorldPositionD().x, 10.0 * i, 1e-3));
        Require(objects[i]->name == "Point " + std::to_string(i + 1));
    }
    // Fewer points: the rest are removed.
    path->resampleSpacing = 50.f;
    Require(path->ResamplePoints());
    objects = path->GetControlPointObjects();
    Require(objects.size() == 3 && objects.front() == first && path->Owner->Children.size() == 3);
}

void TestInsertAndSerialize()
{
    Engine::Scene::Scene scene;
    SplinePath* path = MakePath(scene, {{0, 0, 0}, {10, 0, 0}});
    path->Owner->name = "Route";
    path->Owner->transform.position = {5.0, 0.0, 0.0};
    // Append, then insert before the second point; world positions.
    auto* appended = path->InsertControlPoint(99, {30.0, 1.0, 0.0});
    auto* inserted = path->InsertControlPoint(1, {7.0, 2.0, 0.0});
    auto objects = path->GetControlPointObjects();
    Require(objects.size() == 4 && objects[1] == inserted && objects[3] == appended);
    Require(Near(inserted->transform.GetWorldPositionD().x, 7.0) && Near(inserted->transform.position.x, 2.0));
    Require(Near(appended->transform.GetWorldPositionD().y, 1.0));

    path->groundObjectName = "Terrain";
    path->groundOffset = 1.7f;
    path->followGroundWindow = 400.f;
    path->followGroundHighest = true;
    path->followGroundOnTerrainEdit = true;
    path->resampleSpacing = 40.f;
    path->resampleTolerance = .5f;
    Engine::Serialization::SceneSerializer::EnsureBuiltinsRegistered();
    const std::string saved = Engine::Serialization::SceneSerializer::SaveToString(scene);
    Engine::Scene::Scene loaded;
    Require(Engine::Serialization::SceneSerializer::LoadFromString(loaded, saved));
    auto* object = loaded.FindObjectByName("Route");
    auto* copy = object ? object->GetComponent<SplinePath>() : nullptr;
    Require(copy != nullptr);
    if (!copy) return;
    Require(copy->groundObjectName == "Terrain");
    Require(copy->groundOffset == 1.7f && copy->followGroundWindow == 400.f);
    Require(copy->followGroundHighest && copy->followGroundOnTerrainEdit);
    Require(copy->resampleSpacing == 40.f && copy->resampleTolerance == .5f);
    const auto copied = copy->GetControlPointObjects();
    Require(copied.size() == 4);
    if (copied.size() == 4)
        Require(Near(copied[1]->transform.GetWorldPositionD().x, 7.0, 1e-4));

    // Defaults (scenes saved before step 7 load with them).
    SplinePath fresh;
    Require(fresh.groundObjectName.empty() && fresh.groundOffset == 0.f && fresh.followGroundWindow == 0.f);
    Require(!fresh.followGroundHighest && !fresh.followGroundOnTerrainEdit);
    Require(fresh.resampleSpacing == 10.f && fresh.resampleTolerance == 0.f);
}

// SampleCurve is EvaluatePosition at even times, in one pass.
void TestSampleCurve()
{
    Engine::Scene::Scene scene;
    SplinePath* path = MakePath(scene, {{0, 0, 0}, {30, 0, 10}, {60, 5, 0}, {90, 0, 40}},
        static_cast<int>(SplinePath::Interpolation::CatmullRom));
    for (bool closed : {false, true})
    {
        path->closed = closed;
        const auto curve = path->SampleCurve(64);
        Require(curve.size() == 65);
        for (size_t i = 0; i < curve.size(); ++i)
            Require(glm::length(curve[i] - path->EvaluatePosition(static_cast<float>(i) / 64.f)) < 1e-4f);
    }
}
}

int main()
{
    try
    {
        TestFollowGround();
        TestResample();
        TestInsertAndSerialize();
        TestSampleCurve();
    }
    catch (const std::exception& error)
    {
        std::cerr << "SplineEditing exception: " << error.what() << '\n';
        return 1;
    }
    if (g_failures) return 1;
    std::cout << "SplineEditing passed\n";
    return 0;
}
