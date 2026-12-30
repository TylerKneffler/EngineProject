#include "Editor/Core/View/Views/Scene/SceneGeneratorGizmos.h"
#include "Editor/Core/View/Views/Scene/SceneTerrainTools.h"

#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Terrain/Editing/LandscapeGenerator.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/UI/Gui/Gui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace Engine::Editor
{
namespace
{
using Engine::Components::LandscapeGeneratorSettings;

Engine::Scene::Scene* g_scene = nullptr;
LandscapeGeneratorSettings* g_settings = nullptr;
int g_publishedFrame = -100;

enum class Handle { None, LakeCentre, LakeRadius, Start, Lowland, EscarpCentre, EscarpEnd, EscarpFacing, EscarpBack };

struct Drag
{
    Handle handle = Handle::None;
    int index = -1;            // lake
    double planeY = 0.0;       // world height of the plane the mouse moves on
    glm::dvec2 grab{0.0};      // handle minus the mouse's ground point at the press
};
Drag g_drag;

constexpr uint32_t LakeColour = GUI_COL32(70, 170, 255, 230);
constexpr uint32_t StartColour = GUI_COL32(255, 215, 60, 230);
constexpr uint32_t HillColour = GUI_COL32(120, 210, 110, 150);
constexpr uint32_t EscarpColour = GUI_COL32(255, 130, 50, 235);
constexpr uint32_t HoverColour = GUI_COL32(255, 255, 255, 255);

glm::dvec2 Facing(const LandscapeGeneratorSettings& s)
{
    const double length = std::hypot(s.escarpmentFacingX, s.escarpmentFacingZ);
    return length > 1e-9 ? glm::dvec2(s.escarpmentFacingX, s.escarpmentFacingZ) / length : glm::dvec2(0.0, 1.0);
}
}

void SceneGeneratorGizmos::Publish(Engine::Scene::Scene* scene, LandscapeGeneratorSettings* settings)
{
    g_scene = settings ? scene : nullptr;
    g_settings = scene ? settings : nullptr;
    g_publishedFrame = Gui::GetFrameCount();
    if (!g_settings) g_drag = {};
}

SceneGeneratorGizmos::Result SceneGeneratorGizmos::Draw(Engine::Scene::Scene& scene, const EditorUiViewportInput& input)
{
    Result result;
    if (!g_settings || g_scene != &scene || Gui::GetFrameCount() - g_publishedFrame > 2 ||
        input.available.x <= 0.f || input.available.y <= 0.f)
    {
        g_drag = {};
        return result;
    }
    auto& s = *g_settings;
    SceneTerrainTools::Target target;
    for (const auto& object : scene.GetObjects())
        if (auto* manager = object ? object->GetComponent<Engine::Components::TerrainManager>() : nullptr)
        {
            target.manager = manager;
            target.root = object.get();
            break;
        }
    auto* camera = scene.editorCamera.GetComponent<Engine::Components::Camera>();
    if (!target.manager || !camera) return result;
    const glm::dmat4 viewProjection = camera->GetProjectionMatrixD(
        double(input.available.x) / input.available.y) * camera->GetViewMatrixD();
    const glm::dmat4 rootWorld = target.root->transform.GetWorldMatrixD();
    const glm::vec2 screenMin(input.screenMin.x, input.screenMin.y);
    const glm::vec2 screenSize(input.available.x, input.available.y);

    // A map point on the ground where cells are loaded, else at the water
    // level; its world position and screen position.
    const auto ground = [&](const glm::dvec2& point, glm::dvec3& world) {
        glm::vec3 normal;
        if (!SceneTerrainTools::SampleSurface(target, point.x, point.y, world, normal))
            world = glm::dvec3(rootWorld * glm::dvec4(point.x, double(s.waterLevel), point.y, 1.0));
    };
    const auto project = [&](const glm::dvec3& world, GuiVec2& screen) {
        const glm::dvec4 clip = viewProjection * glm::dvec4(world, 1.0);
        if (clip.w <= 1e-6) return false;
        screen = {float(screenMin.x + (clip.x / clip.w + 1.0) * screenSize.x * .5),
            float(screenMin.y + (1.0 - clip.y / clip.w) * screenSize.y * .5)};
        return true;
    };
    auto* draw = Gui::GetForegroundDrawList();
    const auto polyline = [&](const std::vector<glm::dvec2>& points, bool closed, uint32_t colour, float thickness) {
        std::vector<GuiVec2> run;
        const auto flush = [&] {
            if (run.size() > 1) draw->AddPolyline(run.data(), int(run.size()), colour, 0, thickness);
            run.clear();
        };
        const size_t count = points.size();
        for (size_t i = 0; i <= (closed ? count : count - 1) && count > 0; ++i)
        {
            glm::dvec3 world;
            GuiVec2 screen;
            ground(points[i % count], world);
            if (project(world, screen)) run.push_back(screen);
            else flush();
        }
        flush();
    };
    const auto circle = [&](const glm::dvec2& centre, double radius, uint32_t colour, float thickness) {
        if (radius <= 0.0) return;
        std::vector<glm::dvec2> points;
        constexpr int Segments = 96;
        for (int i = 0; i < Segments; ++i)
        {
            const double angle = 6.283185307179586 * i / Segments;
            points.push_back(centre + radius * glm::dvec2(std::cos(angle), std::sin(angle)));
        }
        polyline(points, true, colour, thickness);
    };
    // A straight map segment, subdivided so it drapes.
    const auto segment = [&](const glm::dvec2& a, const glm::dvec2& b, uint32_t colour, float thickness) {
        const int pieces = std::clamp(int(glm::length(b - a) / 20.0), 1, 128);
        std::vector<glm::dvec2> points;
        for (int i = 0; i <= pieces; ++i) points.push_back(glm::mix(a, b, double(i) / pieces));
        polyline(points, false, colour, thickness);
    };

    // The handles, drawn last and hit-tested in screen space.
    struct Point { Handle handle; int index; glm::dvec2 at; uint32_t colour; std::string label; };
    std::vector<Point> handles;
    char text[128];
    if (s.hills)
        for (const double radius : {s.hillClearInner, s.hillClearOuter, s.hillReachInner, s.hillReachOuter})
            circle({s.startX, s.startZ}, radius, HillColour, 1.f);
    circle({s.startX, s.startZ}, s.lowlandRadius, StartColour, 1.5f);
    circle({s.startX, s.startZ}, s.startPadRadius, StartColour, 2.f);
    std::snprintf(text, sizeof(text), "Start (%.0f, %.0f)", s.startX, s.startZ);
    handles.push_back({Handle::Start, -1, {s.startX, s.startZ}, StartColour, text});
    std::snprintf(text, sizeof(text), "Lowland radius %.0f m", s.lowlandRadius);
    handles.push_back({Handle::Lowland, -1, {s.startX + s.lowlandRadius, s.startZ}, StartColour, text});
    if (s.lakes)
        for (size_t i = 0; i < s.lakeBasins.size(); ++i)
        {
            const auto& lake = s.lakeBasins[i];
            circle({lake.x, lake.z}, lake.radius, LakeColour, 2.f);
            std::snprintf(text, sizeof(text), "Lake %zu (%.0f, %.0f)", i + 1, lake.x, lake.z);
            handles.push_back({Handle::LakeCentre, int(i), {lake.x, lake.z}, LakeColour, text});
            std::snprintf(text, sizeof(text), "Lake %zu radius %.0f m", i + 1, lake.radius);
            handles.push_back({Handle::LakeRadius, int(i), {lake.x + lake.radius, lake.z}, LakeColour, text});
        }
    if (s.escarpment)
    {
        // The face runs along u (facing turned a quarter); the plateau lies
        // behind it, away from the facing direction, out to `back`.
        const glm::dvec2 centre(s.escarpmentX, s.escarpmentZ), facing = Facing(s), along(-facing.y, facing.x);
        const glm::dvec2 a = centre - along * s.escarpmentHalfLength, b = centre + along * s.escarpmentHalfLength;
        const glm::dvec2 back = -facing * s.escarpmentBack;
        segment(a, b, EscarpColour, 3.f);
        segment(a + back, b + back, (EscarpColour & 0x00ffffffu) | 0x80000000u, 1.5f);
        segment(a, a + back, (EscarpColour & 0x00ffffffu) | 0x80000000u, 1.f);
        segment(b, b + back, (EscarpColour & 0x00ffffffu) | 0x80000000u, 1.f);
        const double arrow = std::clamp(s.escarpmentHalfLength * .5, 60.0, 400.0);
        const glm::dvec2 tip = centre + facing * arrow;
        segment(centre, tip, EscarpColour, 2.f);
        segment(tip, tip - facing * (arrow * .25) + along * (arrow * .15), EscarpColour, 2.f);
        segment(tip, tip - facing * (arrow * .25) - along * (arrow * .15), EscarpColour, 2.f);
        std::snprintf(text, sizeof(text), "Escarpment (%.0f, %.0f), %.0f m high", s.escarpmentX, s.escarpmentZ,
            s.escarpmentHeight);
        handles.push_back({Handle::EscarpCentre, -1, centre, EscarpColour, text});
        std::snprintf(text, sizeof(text), "Escarpment half length %.0f m", s.escarpmentHalfLength);
        handles.push_back({Handle::EscarpEnd, -1, b, EscarpColour, text});
        handles.push_back({Handle::EscarpFacing, -1, tip, EscarpColour, "Escarpment facing (the low side)"});
        std::snprintf(text, sizeof(text), "Escarpment back %.0f m", s.escarpmentBack);
        handles.push_back({Handle::EscarpBack, -1, centre + back, EscarpColour, text});
    }

    // The mouse on a horizontal world plane, in map metres.
    const auto mouseOnPlane = [&](double planeY, glm::dvec2& map) {
        const glm::dmat4 inverse = glm::inverse(viewProjection);
        const double nx = double(input.mousePosInViewport.x) / input.available.x * 2.0 - 1.0;
        const double ny = 1.0 - double(input.mousePosInViewport.y) / input.available.y * 2.0;
        glm::dvec4 p0 = inverse * glm::dvec4(nx, ny, .25, 1.0), p1 = inverse * glm::dvec4(nx, ny, .75, 1.0);
        if (std::abs(p0.w) < 1e-12 || std::abs(p1.w) < 1e-12) return false;
        const glm::dvec3 a = glm::dvec3(p0) / p0.w, b = glm::dvec3(p1) / p1.w;
        const glm::dvec3 direction = b - a;
        if (std::abs(direction.y) < 1e-9) return false;
        const double t = (planeY - a.y) / direction.y;
        const glm::dvec3 hit = a + direction * t;
        const glm::dvec3 local = glm::dvec3(glm::inverse(rootWorld) * glm::dvec4(hit, 1.0));
        map = {local.x, local.z};
        return true;
    };

    const GuiVec2 mouse(input.screenMin.x + input.mousePosInViewport.x, input.screenMin.y + input.mousePosInViewport.y);
    int hovered = -1;
    float best = 10.f;
    std::vector<GuiVec2> screens(handles.size());
    std::vector<double> heights(handles.size());
    std::vector<bool> visible(handles.size());
    for (size_t i = 0; i < handles.size(); ++i)
    {
        glm::dvec3 world;
        ground(handles[i].at, world);
        heights[i] = world.y;
        visible[i] = project(world, screens[i]);
        if (!visible[i] || g_drag.handle != Handle::None) continue;
        const float distance = std::hypot(screens[i].x - mouse.x, screens[i].y - mouse.y);
        if (input.hovered && distance < best) { best = distance; hovered = int(i); }
    }

    // Press on a handle: drag it on the horizontal plane through it.
    if (g_drag.handle == Handle::None && hovered >= 0 && input.hovered && !input.rightDown && !input.middleDown &&
        Gui::IsMouseClicked(GuiMouseButton_Left))
    {
        g_drag.handle = handles[size_t(hovered)].handle;
        g_drag.index = handles[size_t(hovered)].index;
        g_drag.planeY = heights[size_t(hovered)];
        glm::dvec2 at;
        g_drag.grab = mouseOnPlane(g_drag.planeY, at) ? handles[size_t(hovered)].at - at : glm::dvec2(0.0);
    }
    if (g_drag.handle != Handle::None)
    {
        result.consumedClick = true;   // through the release frame, so it never selects
        if (!input.leftDown || (g_drag.index >= 0 && size_t(g_drag.index) >= s.lakeBasins.size()))
            g_drag = {};
        else
        {
            result.editing = true;
            glm::dvec2 at;
            if (mouseOnPlane(g_drag.planeY, at))
            {
                const glm::dvec2 p = at + g_drag.grab;
                const glm::dvec2 centre(s.escarpmentX, s.escarpmentZ), facing = Facing(s), along(-facing.y, facing.x);
                const auto round = [](double value) { return std::round(value); };   // whole metres
                switch (g_drag.handle)
                {
                case Handle::LakeCentre:
                    s.lakeBasins[size_t(g_drag.index)].x = round(p.x);
                    s.lakeBasins[size_t(g_drag.index)].z = round(p.y);
                    break;
                case Handle::LakeRadius:
                {
                    auto& lake = s.lakeBasins[size_t(g_drag.index)];
                    lake.radius = std::max(10.0, round(glm::length(p - glm::dvec2(lake.x, lake.z))));
                    break;
                }
                case Handle::Start: s.startX = round(p.x); s.startZ = round(p.y); break;
                case Handle::Lowland:
                    s.lowlandRadius = std::max(10.0, round(glm::length(p - glm::dvec2(s.startX, s.startZ))));
                    break;
                case Handle::EscarpCentre: s.escarpmentX = round(p.x); s.escarpmentZ = round(p.y); break;
                case Handle::EscarpEnd:
                    s.escarpmentHalfLength = std::max(10.0, round(std::abs(glm::dot(p - centre, along))));
                    break;
                case Handle::EscarpFacing:
                    if (glm::length(p - centre) > 1.0)
                    {
                        // Whole degrees, so typed and dragged facings read alike.
                        const double degrees = std::round(std::atan2(p.y - centre.y, p.x - centre.x) * 57.29577951308232);
                        s.escarpmentFacingX = std::cos(degrees / 57.29577951308232);
                        s.escarpmentFacingZ = std::sin(degrees / 57.29577951308232);
                    }
                    break;
                case Handle::EscarpBack:
                    s.escarpmentBack = std::max(10.0, round(-glm::dot(p - centre, facing)));
                    break;
                default: break;
                }
            }
        }
    }

    for (size_t i = 0; i < handles.size(); ++i)
    {
        if (!visible[i]) continue;
        const bool active = int(i) == hovered ||
            (g_drag.handle == handles[i].handle && g_drag.index == handles[i].index);
        const float size = handles[i].handle == Handle::LakeCentre || handles[i].handle == Handle::Start ||
            handles[i].handle == Handle::EscarpCentre ? 6.f : 4.5f;
        draw->AddCircleFilled(screens[i], size, active ? HoverColour : handles[i].colour);
        draw->AddCircle(screens[i], size + 1.f, GUI_COL32(0, 0, 0, 200), 0, 1.5f);
        if (active)
            draw->AddText({screens[i].x + 10.f, screens[i].y - 8.f}, HoverColour, handles[i].label.c_str());
    }
    return result;
}
}
