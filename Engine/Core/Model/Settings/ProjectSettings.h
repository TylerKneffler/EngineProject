#pragma once

#include "Core/Model/LightingData.h"
#include "Core/Model/Settings/BuildTargets.h"
#include "Core/Model/Settings/GraphicsQualitySettings.h"
#include "Core/Model/Settings/MaterialCacheSettings.h"
#include "Core/Model/Settings/ProjectLayers.h"
#include "Core/Model/Settings/RenderingEffectsSettings.h"
#include "Core/Model/Settings/StartupSplashSettings.h"
#include "Core/Model/Settings/VideoProfiles.h"
#include <cstdint>
#include <glm/glm.hpp>
#include <string>
#include <vector>

namespace Engine::Model
{
struct ProjectSettings
{
    std::string name;
    std::string version;
    std::string description;
    std::string engineDirectory;
    std::string assetsDirectory;
    std::string sceneDirectory;
    std::string scriptsDirectory;
    std::string shadersDirectory;
    std::string buildDirectory;
    // Where the build takes the third-party libraries' sources from
    // (cmake/Libraries.cmake): "Engine" shares the engine's downloads,
    // "Project" downloads its own, anything else is a folder.
    std::string libraries = "Engine";
    std::string cmakeGenerator;
    std::string platform;
    std::string defaultScene;
    // Scene roots explicitly included by the project manifest. Assets contains
    // these scenes plus their recursively discovered file dependencies.
    std::vector<std::string> includedScenes;
    std::vector<std::string> includedAssets;
    uint32_t viewportWidth;
    uint32_t viewportHeight;
    float leftPanelWidth;
    float rightPanelWidth;
    bool debugHierarchyInteractions = true;
    uint32_t editorHistoryLimit = 100;
    std::string editorTheme = "Graphite";
    // The UI package the editor draws with (Editor/UI/EditorUiPackages.h); read when it starts.
    std::string editorUi = "Base";
    // Size of the engine's own editor UI, on top of the display scaling of Windows.
    float editorUiScale = 1.f;
    std::string codeEditor = "None";
    // A running editor takes commands from the `engine` terminal program
    // (same Windows user, this computer only). Editor/Commands.
    bool commandAccess = true;
    // A red dot where commands click and drag (Editor/Commands/CommandPointer.h).
    bool commandPointer = true;
    std::vector<std::string> leftPanelTabs;
    std::vector<std::string> centerPanelTabs;
    std::vector<std::string> rightPanelTabs;
    std::string renderingAPI;
    std::string editorRenderingAPI;
    std::string gameRenderingAPI;
    // The systems the game is exported for, each with its renderers and
    // settings (Preferences > Build Targets).
    std::vector<Engine::Model::BuildTargetSettings> buildTargets = Engine::Model::DefaultBuildTargets();
    // "Auto" lets the graphics API choose its preferred adapter. A named
    // adapter selects that device when it is available on this machine.
    std::string graphicsDevice = "Auto";
    glm::vec4 clearColor;
    uint32_t targetFramerate = 60; // Default video export frame rate.
    uint32_t editorMaxFps = 0;    // 0 means unlimited.
    uint32_t gameMaxFps = 0;      // 0 means unlimited.
    // Wait for the display's refresh before showing a frame (no tearing,
    // frame rate capped at the refresh rate). Standalone game only; read at
    // startup. Benchmarks and captures run without it.
    bool gameVsync = false;
    // Pipelined frame (todo.md B1): the standalone game records a frame's
    // commands on their own thread while the next frame's update runs, and
    // shows it one frame later. DX12 and Vulkan; read at startup;
    // ENGINE_PIPELINED_UPDATE=0/1 overrides it for a run. On by default:
    // ~-1.9 ms a frame in Midtown (2026-12-06), neutral in small scenes.
    bool gamePipelinedFrame = true;
    // Graphics profile (Low, Medium, High, Reference, Auto, Custom) applied
    // over every scene's own preset; Scene keeps the scenes' presets.
    Engine::Model::GraphicsProfileSettings graphicsProfile;
    // Live performance overlay (frame/GPU/CPU graph, top right) in the
    // standalone game; F3 toggles it while playing.
    bool showPerformanceOverlay = true;
    // The game's window while it starts.
    Engine::Model::StartupSplashSettings startupSplash;
    // GPU work counters (vertex, triangle, clipper and pixel counts per
    // stage; Graphics::SetGpuWorkloadCounters). They cost GPU time, so both
    // are off by default. The standalone game and GameBackendCapture apply
    // countGpuWorkload; the editor's Performance panel ("Count GPU work")
    // edits and saves editorCountGpuWorkload.
    bool countGpuWorkload = false;
    bool editorCountGpuWorkload = false;
    uint32_t physicsTargetMilliseconds = 30; // CPU budget per rendered frame.
    uint32_t physicsMaximumSubsteps = 6;     // Hard per-frame catch-up limit.
    Engine::Model::BakedLightingSettings bakedLighting;
    Engine::Model::RealtimeShadowSettings realtimeShadows;
    Engine::Model::DistanceLightingSettings distanceLighting;
    // Anti-aliasing and project-wide switches over scene look effects.
    Engine::Model::RenderingEffectsSettings renderingEffects;
    // Project defaults for material caching; player settings may override
    // them at runtime (Engine::Rendering::MaterialCachePolicy).
    Engine::Model::MaterialCacheSettings materialCache;
    // Object categories (Object::layer indexes this list) and the adaptive
    // detail budget that scales LOD distances per layer.
    std::vector<Engine::Model::ProjectLayer> layers =
        Engine::Model::DefaultProjectLayers();
    Engine::Model::DetailBudgetSettings detailBudget;
    // Named sorting layers for sprites and tilemaps (ProjectLayers.h).
    std::vector<Engine::Model::SortingLayer> sortingLayers =
        Engine::Model::DefaultSortingLayers();
    // Video profiles for testing lesser hardware (VideoProfiles.h). The game
    // applies the active one; empty applies none.
    std::vector<Engine::Model::VideoProfile> videoProfiles =
        Engine::Model::DefaultVideoProfiles();
    std::string activeVideoProfile;
    enum class AspectRatioMode { Free, Locked, Hardcoded };
    AspectRatioMode aspectRatioMode = AspectRatioMode::Locked;
    float gameAspectRatio = 1.777f;
    uint32_t gameWindowWidth = 1920;
    uint32_t gameWindowHeight = 1080;
    glm::vec4 letterboxColor = glm::vec4(0.f, 0.f, 0.f, 1.f);
    std::vector<std::string> builtInComponents;
};
}
