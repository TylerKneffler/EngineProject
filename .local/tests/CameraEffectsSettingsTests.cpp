// Camera effects and contact shadows: SceneSettings round trip through the
// on-disk XML transport, the Camera component's override fields, the
// physical exposure arithmetic, and soft shadows from the light and the
// project file to the renderer's shadow selection.
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Lighting/Light.h"
#include "Core/ProjectLoader.h"
#include "Core/Rendering/Lighting/Pipelines/Realtime/RealtimeLightingPipeline.h"
#include "Core/Scene/Settings/SceneSettingsSerialization.h"
#include "Core/Serialization/SceneSerializerInternal.h"

#include <pugixml.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace
{
void Require(bool value, const char* what)
{
    if (value) return;
    std::fprintf(stderr, "CameraEffectsSettingsTests failed: %s\n", what);
    std::abort();
}

bool Near(float a, float b, float tolerance = 1e-4f) { return std::abs(a - b) <= tolerance * (1.f + std::abs(b)); }

Engine::Model::SceneSettings RoundTripXml(const Engine::Model::SceneSettings& source)
{
    using Engine::Serialization::JsonValue;
    JsonValue root = JsonValue::MakeObject();
    root.Set("settings", Engine::Scene::SerializeSceneSettings(source));
    const std::string xml =
        Engine::Serialization::Detail::SceneXmlBehavior::WriteDocument(root);
    pugi::xml_document document;
    Require(static_cast<bool>(document.load_string(xml.c_str())), "XML parses");
    const JsonValue parsed =
        Engine::Serialization::Detail::SceneXmlBehavior::ReadNode(document.document_element());
    Engine::Model::SceneSettings result;
    Engine::Scene::DeserializeSceneSettings(result, parsed["settings"]);
    return result;
}

Engine::Model::CameraEffectsSettings SampleEffects()
{
    Engine::Model::CameraEffectsSettings effects;
    effects.physicalExposure = true;
    effects.aperture = 2.8f;
    effects.shutterSpeed = 250.f;
    effects.iso = 400.f;
    effects.referenceEv100 = 11.5f;
    effects.depthOfField = true;
    effects.autoFocus = true;
    effects.focusDistance = 7.25f;
    effects.sensorHeight = 15.6f;
    effects.maxBlur = 2.f;
    effects.vignetteIntensity = 0.4f;
    effects.vignetteFalloff = 3.f;
    effects.grainIntensity = 0.2f;
    effects.grainSize = 2.f;
    effects.chromaticAberration = 0.35f;
    effects.focusSpeed = 2.5f;
    effects.apertureBlades = 6;
    effects.bladeRotation = 15.f;
    effects.motionBlur = true;
    effects.motionBlurStrength = 0.75f;
    effects.lensFlareIntensity = 0.45f;
    effects.lensFlareThreshold = 3.5f;
    effects.lensFlareGhosts = 7;
    effects.lensFlareGhostSpacing = 0.2f;
    effects.lensFlareHalo = 0.6f;
    effects.lensFlareHaloRadius = 0.3f;
    effects.lensFlareColorSpread = 0.8f;
    effects.lensDirtTexture = "Assets/Textures/Lens/lens_dirt.png";
    effects.lensDirtIntensity = 6.f;
    return effects;
}

void RequireEffects(const Engine::Model::CameraEffectsSettings& read, const char* where)
{
    const auto expected = SampleEffects();
    const std::string prefix(where);
    const auto check = [&](bool value, const char* field) { Require(value, (prefix + " " + field).c_str()); };
    check(read.physicalExposure, "physicalExposure");
    check(Near(read.aperture, expected.aperture), "aperture");
    check(Near(read.shutterSpeed, expected.shutterSpeed), "shutterSpeed");
    check(Near(read.iso, expected.iso), "iso");
    check(Near(read.referenceEv100, expected.referenceEv100), "referenceEv100");
    check(read.depthOfField && read.autoFocus, "depthOfField/autoFocus");
    check(Near(read.focusDistance, expected.focusDistance), "focusDistance");
    check(Near(read.sensorHeight, expected.sensorHeight), "sensorHeight");
    check(Near(read.maxBlur, expected.maxBlur), "maxBlur");
    check(Near(read.vignetteIntensity, expected.vignetteIntensity), "vignetteIntensity");
    check(Near(read.vignetteFalloff, expected.vignetteFalloff), "vignetteFalloff");
    check(Near(read.grainIntensity, expected.grainIntensity), "grainIntensity");
    check(Near(read.grainSize, expected.grainSize), "grainSize");
    check(Near(read.chromaticAberration, expected.chromaticAberration), "chromaticAberration");
    check(Near(read.focusSpeed, expected.focusSpeed), "focusSpeed");
    check(read.apertureBlades == expected.apertureBlades, "apertureBlades");
    check(Near(read.bladeRotation, expected.bladeRotation), "bladeRotation");
    check(read.motionBlur, "motionBlur");
    check(Near(read.motionBlurStrength, expected.motionBlurStrength), "motionBlurStrength");
    check(Near(read.lensFlareIntensity, expected.lensFlareIntensity), "lensFlareIntensity");
    check(Near(read.lensFlareThreshold, expected.lensFlareThreshold), "lensFlareThreshold");
    check(read.lensFlareGhosts == expected.lensFlareGhosts, "lensFlareGhosts");
    check(Near(read.lensFlareGhostSpacing, expected.lensFlareGhostSpacing), "lensFlareGhostSpacing");
    check(Near(read.lensFlareHalo, expected.lensFlareHalo), "lensFlareHalo");
    check(Near(read.lensFlareHaloRadius, expected.lensFlareHaloRadius), "lensFlareHaloRadius");
    check(Near(read.lensFlareColorSpread, expected.lensFlareColorSpread), "lensFlareColorSpread");
    check(read.lensDirtTexture == expected.lensDirtTexture, "lensDirtTexture");
    check(Near(read.lensDirtIntensity, expected.lensDirtIntensity), "lensDirtIntensity");
}
}

int main()
{
    // Scene settings through XML.
    {
        Engine::Model::SceneSettings settings;
        settings.contactShadows.enabled = true;
        settings.contactShadows.length = 0.9f;
        settings.contactShadows.thickness = 0.4f;
        settings.contactShadows.steps = 20;
        settings.contactShadows.intensity = 0.75f;
        settings.screenSpaceReflections.enabled = true;
        settings.screenSpaceReflections.intensity = 0.8f;
        settings.screenSpaceReflections.maxRoughness = 0.35f;
        settings.screenSpaceReflections.maxDistance = 60.f;
        settings.screenSpaceReflections.thickness = 0.3f;
        settings.screenSpaceReflections.steps = 40;
        settings.screenSpaceReflections.edgeFade = 0.15f;
        settings.ambientOcclusion.specularOcclusion = 0.6f;
        settings.screenSpaceGI.enabled = true;
        settings.screenSpaceGI.intensity = 1.3f;
        settings.screenSpaceGI.radius = 6.f;
        settings.screenSpaceGI.thickness = 0.7f;
        settings.screenSpaceGI.steps = 12;
        settings.screenSpaceGI.temporalBlend = 0.12f;
        settings.screenSpaceGI.maxBrightness = 25.f;
        settings.cameraEffects = SampleEffects();
        const auto loaded = RoundTripXml(settings);
        const auto& reflections = loaded.screenSpaceReflections;
        Require(reflections.enabled, "reflections enabled");
        Require(Near(reflections.intensity, 0.8f), "reflections intensity");
        Require(Near(reflections.maxRoughness, 0.35f), "reflections maxRoughness");
        Require(Near(reflections.maxDistance, 60.f), "reflections maxDistance");
        Require(Near(reflections.thickness, 0.3f), "reflections thickness");
        Require(reflections.steps == 40, "reflections steps");
        Require(Near(reflections.edgeFade, 0.15f), "reflections edgeFade");
        Require(Near(loaded.ambientOcclusion.specularOcclusion, 0.6f), "specularOcclusion");
        const auto& indirect = loaded.screenSpaceGI;
        Require(indirect.enabled, "GI enabled");
        Require(Near(indirect.intensity, 1.3f), "GI intensity");
        Require(Near(indirect.radius, 6.f), "GI radius");
        Require(Near(indirect.thickness, 0.7f), "GI thickness");
        Require(indirect.steps == 12, "GI steps");
        Require(Near(indirect.temporalBlend, 0.12f), "GI temporalBlend");
        Require(Near(indirect.maxBrightness, 25.f), "GI maxBrightness");
        Require(loaded.contactShadows.enabled, "contact enabled");
        Require(Near(loaded.contactShadows.length, 0.9f), "contact length");
        Require(Near(loaded.contactShadows.thickness, 0.4f), "contact thickness");
        Require(loaded.contactShadows.steps == 20, "contact steps");
        Require(Near(loaded.contactShadows.intensity, 0.75f), "contact intensity");
        RequireEffects(loaded.cameraEffects, "scene");
    }
    // Defaults survive a round trip and a scene saved before these settings
    // loads them off.
    {
        const auto loaded = RoundTripXml({});
        Require(!loaded.contactShadows.enabled, "contact default off");
        Require(!loaded.screenSpaceReflections.enabled, "reflections default off");
        Require(loaded.screenSpaceReflections.steps == 24, "reflections default steps");
        Require(!loaded.screenSpaceGI.enabled, "GI default off");
        Require(loaded.ambientOcclusion.specularOcclusion == 0.f, "specular occlusion default off");
        Require(!loaded.cameraEffects.depthOfField && !loaded.cameraEffects.physicalExposure,
            "camera effects default off");
        Require(loaded.cameraEffects.vignetteIntensity == 0.f && loaded.cameraEffects.grainIntensity == 0.f &&
            loaded.cameraEffects.chromaticAberration == 0.f, "lens default off");
        Require(!loaded.cameraEffects.motionBlur && loaded.cameraEffects.apertureBlades == 0,
            "motion blur and bokeh blades default off");
        Require(loaded.cameraEffects.lensFlareIntensity == 0.f && loaded.cameraEffects.lensDirtTexture.empty(),
            "lens flare and dirt default off");
    }
    // Blade counts below 3 mean a round aperture.
    {
        Engine::Model::CameraEffectsSettings effects;
        effects.apertureBlades = 2;
        effects.Clamp();
        Require(effects.apertureBlades == 0, "two blades clamp to round");
        effects.apertureBlades = 40;
        effects.Clamp();
        Require(effects.apertureBlades == 16, "blade count capped at 16");
    }
    // Camera component override fields.
    {
        Engine::Components::Camera camera;
        camera.overrideSceneEffects = true;
        camera.effects = SampleEffects();
        const auto data = camera.Serialize();
        Engine::Components::Camera loaded;
        loaded.Deserialize(data);
        Require(loaded.overrideSceneEffects, "camera overrideSceneEffects");
        RequireEffects(loaded.effects, "camera");
        // Override off: the scene's effects are used.
        Engine::Model::CameraEffectsSettings scene;
        scene.vignetteIntensity = 0.1f;
        Require(Near(Engine::Components::Camera::ResolveEffects(false, loaded.effects, scene).vignetteIntensity, 0.1f),
            "resolve uses scene without override");
        Require(Near(Engine::Components::Camera::ResolveEffects(true, loaded.effects, scene).vignetteIntensity, 0.4f),
            "resolve uses camera with override");
    }
    // Physical exposure: EV100 = log2(N^2 * shutterSpeed) - log2(ISO / 100).
    {
        Engine::Model::CameraEffectsSettings effects;
        Require(Near(effects.Ev100(), std::log2(64.f * 125.f), 1e-5f), "default EV100 (f/8, 1/125, ISO 100)");
        Require(effects.ExposureOffsetEv() == 0.f, "no offset without physical exposure");
        effects.physicalExposure = true;
        effects.referenceEv100 = effects.Ev100();
        effects.aperture = 4.f; // two stops wider
        Require(Near(effects.ExposureOffsetEv(), 2.f, 1e-4f), "two stops wider is +2 EV");
        effects.iso = 50.f; // one stop less sensitive
        Require(Near(effects.ExposureOffsetEv(), 1.f, 1e-4f), "half the ISO is -1 EV");
        effects.shutterSpeed = 62.5f; // one stop longer
        Require(Near(effects.ExposureOffsetEv(), 2.f, 1e-4f), "twice the time is +1 EV");
    }
    // Soft shadows: the light's fields, and what selection hands the renderer.
    {
        using Pipeline = Engine::Rendering::RealtimeLightingPipeline;
        Engine::Components::Light light;
        Require(!light.softShadows, "soft shadows default off");
        light.softShadows = true;
        light.shadowLightAngle = 3.5f;
        const auto data = light.Serialize();
        Engine::Components::Light loaded;
        loaded.Deserialize(data);
        Require(loaded.softShadows && Near(loaded.shadowLightAngle, 3.5f), "light soft shadow fields");

        std::vector<Pipeline::LightSource> sources(1);
        sources[0].type = static_cast<int>(Engine::Components::Light::Type::Directional);
        sources[0].colorMax = 1.f;
        sources[0].castsShadows = true;
        sources[0].shadowStrength = 1.f;
        sources[0].softShadowAngle = 3.5f;
        sources[0].variant.data.positionRange = glm::vec4(0.f, 1.f, 0.f, 0.f);
        sources[0].variant.data.colorIntensity = glm::vec4(1.f);
        Engine::Model::LightData destination[1]{};
        Engine::Model::RealtimeShadowSettings shadows;
        Engine::Model::RealtimeShadowSelection selection;
        Pipeline::Select(sources, destination, 1u, &shadows, &selection);
        Require(selection.valid && Near(selection.softAngle, 3.5f), "selection soft angle");
        sources[0].softShadowAngle = 0.f;
        selection = {};
        Pipeline::Select(sources, destination, 1u, &shadows, &selection);
        Require(selection.valid && selection.softAngle == 0.f, "selection hard shadows");
    }
    // Soft shadow quality from a project file, and its defaults in an older one.
    {
        const auto path = std::filesystem::temp_directory_path() / "EngineSoftShadowSettings.proj";
        const auto load = [&](const char* attributes)
        {
            std::ofstream(path) << "<Project><PropertyGroup><RealtimeShadows Enabled=\"true\" " << attributes
                << "/></PropertyGroup></Project>";
            auto settings = Engine::Core::ProjectLoader().LoadProject(path.string());
            std::filesystem::remove(path);
            return settings.realtimeShadows;
        };
        const auto read = load("SoftBlockerTaps=\"9\" SoftFilterTaps=\"500\" SoftMaximumRadius=\"0.8\" ");
        Require(read.softBlockerTaps == 9u && read.softFilterTaps == 64u && Near(read.softMaximumRadius, 0.8f),
            "project soft shadow quality");
        const auto old = load("");
        const Engine::Model::RealtimeShadowSettings defaults;
        Require(old.softBlockerTaps == defaults.softBlockerTaps && old.softFilterTaps == defaults.softFilterTaps &&
            Near(old.softMaximumRadius, defaults.softMaximumRadius), "project soft shadow defaults");
    }
    // Half-resolution depth of field from a project file: on unless switched off.
    {
        const auto path = std::filesystem::temp_directory_path() / "EngineDepthOfFieldSettings.proj";
        const auto load = [&](const char* attributes)
        {
            std::ofstream(path) << "<Project><PropertyGroup><RenderingEffects " << attributes
                << "/></PropertyGroup></Project>";
            auto settings = Engine::Core::ProjectLoader().LoadProject(path.string());
            std::filesystem::remove(path);
            return settings.renderingEffects.postEffects.depthOfFieldHalfResolution;
        };
        Require(!load("DepthOfFieldHalfResolution=\"false\" "), "project half-resolution depth of field off");
        Require(load(""), "project half-resolution depth of field default");
    }
    std::printf("CameraEffectsSettingsTests passed\n");
    return 0;
}
