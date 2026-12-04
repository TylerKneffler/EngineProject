// Graphics profiles (GraphicsQualitySettings.h): the project profile replaces
// a scene's preset, Custom resolves to its own values, values stay inside
// their bounds, and the project file round-trips them (ProjectLoader).
#include "Core/Model/Settings/GraphicsQualitySettings.h"
#include "Core/ProjectLoader.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

using Engine::Model::GraphicsProfileSettings;
using Engine::Model::GraphicsQualitySettings;

namespace
{
void Require(bool value, const char* what)
{
    if (value) return;
    std::fprintf(stderr, "GraphicsProfileTests failed: %s\n", what);
    std::abort();
}
bool Near(float a, float b) { return std::abs(a - b) < 1.e-4f; }
}

int main()
{
    GraphicsQualitySettings scene;
    scene.preset = 2; // Medium

    // Scene profile (the default) leaves the scene's preset in charge.
    Engine::Model::ApplyGraphicsProfile(GraphicsProfileSettings{});
    Require(scene.EffectivePreset() == 2, "scene profile keeps the scene preset");
    Require(Near(scene.Resolve().shadows, .65f), "scene Medium shadows");
    Require(Engine::Model::SharedGraphicsProfile().anisotropy.load() == 16, "scene profile filters 16x");

    // A built-in project profile replaces it.
    GraphicsProfileSettings low;
    low.profile = 3;
    Engine::Model::ApplyGraphicsProfile(low);
    Require(scene.EffectivePreset() == 3, "project Low replaces the scene preset");
    Require(Near(scene.Resolve().vegetation, .4f), "Low vegetation");
    Require(Engine::Model::SharedGraphicsProfile().anisotropy.load() == 4, "Low filters 4x");

    // Custom resolves to its own values; scene overrides still apply on top.
    GraphicsProfileSettings custom;
    custom.profile = GraphicsQualitySettings::CustomPreset;
    custom.custom = GraphicsQualitySettings::BuiltInValues(3);
    custom.custom.shadows = .9f;
    custom.customAnisotropy = 8;
    Engine::Model::ApplyGraphicsProfile(custom);
    Require(Near(scene.Resolve().shadows, .9f), "Custom shadows");
    Require(Near(scene.Resolve().geometry, .45f), "Custom geometry copied from Low");
    Require(Engine::Model::SharedGraphicsProfile().anisotropy.load() == 8, "Custom filtering");
    scene.overrides.shadows = .2f;
    Require(Near(scene.Resolve().shadows, .2f), "scene override over Custom");
    scene.overrides.shadows = -1.f;

    // Bounds: out-of-range values clamp, anisotropy snaps down to a level.
    GraphicsProfileSettings wild;
    wild.profile = 42;
    wild.custom.renderScale = .1f;
    wild.custom.geometry = 7.f;
    wild.custom.texture = NAN;
    wild.customAnisotropy = 12;
    wild.Normalize();
    Require(wild.profile == GraphicsQualitySettings::CustomPreset, "profile clamps");
    Require(Near(wild.custom.renderScale, .5f), "render scale floor");
    Require(Near(wild.custom.geometry, 1.f), "channel ceiling");
    Require(Near(wild.custom.texture, 1.f), "NaN channel resets");
    Require(wild.customAnisotropy == 8, "anisotropy snaps to 8x");

    // Project file round trip (attributes written by PreferencesView::SaveSettings).
    const auto path = std::filesystem::temp_directory_path() / "GraphicsProfileTests.proj";
    {
        std::ofstream file(path);
        file << "<Project><PropertyGroup>"
                "<GameVsync>true</GameVsync>"
                "<GraphicsProfile Profile=\"5\" CustomAnisotropy=\"2\" Custom_shadows=\"0.3\""
                " Custom_renderScale=\"0.2\"/>"
                "</PropertyGroup></Project>";
    }
    const auto settings = Engine::Core::ProjectLoader{}.LoadProject(path.string());
    std::filesystem::remove(path);
    Require(settings.gameVsync, "vsync loads");
    Require(settings.graphicsProfile.profile == GraphicsQualitySettings::CustomPreset, "profile loads");
    Require(settings.graphicsProfile.customAnisotropy == 2, "filtering loads");
    Require(Near(settings.graphicsProfile.custom.shadows, .3f), "custom channel loads");
    Require(Near(settings.graphicsProfile.custom.renderScale, .5f), "loaded value clamps");
    Require(Near(settings.graphicsProfile.custom.geometry, .85f), "missing channel keeps High");

    Engine::Model::ApplyGraphicsProfile(GraphicsProfileSettings{});
    std::printf("GraphicsProfileTests passed\n");
    return 0;
}
