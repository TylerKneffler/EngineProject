#pragma once

#include "Core/Rendering/VertexBendData.h"

#include <functional>
#include <string>
#include <vector>

namespace Engine::Graphics { class IGraphicsProvider; }
namespace Engine::Model { struct SceneSettings; }
namespace Engine::Scene { class Scene; }

namespace Engine
{
// Extension points through which a project's Engine/ overlay adds runtime
// features without replacing engine files. A project registers them in
// RegisterProjectEngineExtensions (Core/ProjectEngineExtensions.cpp, which the
// project's overlay replaces): its component types
// (Serialization::RegisterComponentType), content preparers, scene settings and
// the rest below, terrain cell content (Components/Terrain/TerrainCellContent.h)
// and a ground overlay (Components/Terrain/TerrainGroundOverlay.h). Code in
// the project's Assets/ registers itself with a static object instead, as its
// component types do.

// Geometry components build before a frame is drawn: called on the simulation
// side each frame by SceneRenderer::PrepareRenderFrame, after the engine's own
// (spline geometry, decals) and before the scene commits its changes,
// in registration order.
struct ContentPreparer
{
    std::string name;   // SceneRenderer::PrepareTimings::projectContentMs, by index
    std::function<void(Engine::Scene::Scene&, Engine::Graphics::IGraphicsProvider*)> prepare;
};

// A scene setting of the project's own: saved with the scene under its key and
// shown with the engine's streaming settings (Model::SceneSettings::projectValues).
struct ProjectSceneSetting
{
    std::string key, label, tooltip;
    float defaultValue = 0.f;
    bool toggle = false;                // a checkbox: 0 or 1
    float minimum = 0.f, maximum = 1.f, speed = .1f;
};

class EngineExtensions
{
public:
    static void RegisterContentPreparer(std::string name,
        std::function<void(Engine::Scene::Scene&, Engine::Graphics::IGraphicsProvider*)> prepare);
    static const std::vector<ContentPreparer>& ContentPreparers();

    static void RegisterSceneSetting(ProjectSceneSetting setting);
    static const std::vector<ProjectSceneSetting>& SceneSettings();
    // A registered setting's value in a scene (its default when never set).
    static float SceneSetting(const Engine::Model::SceneSettings& settings, const std::string& key);

    // Material shaders (project path, "Assets/Shaders/X.hlsl") built on
    // Foliage.hlsl: opaque or masked, drawn by the cheaper foliage passes.
    static void RegisterFoliageShader(std::string shader);
    static bool IsFoliageShader(const std::string& shader);

    // One source (VertexBendData.h); both functions empty without one.
    static void SetVertexBendSource(Engine::Rendering::VertexBendSource source);
    static const Engine::Rendering::VertexBendSource& VertexBendSource();

    // Runs the project's registration, once.
    static void EnsureRegistered();
};

// Defined in Core/ProjectEngineExtensions.cpp; a project overlay replaces that file.
void RegisterProjectEngineExtensions();
}
