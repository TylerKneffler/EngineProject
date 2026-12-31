#include "Core/Diagnostics/EngineLog.h"
#include "Core/ProjectLoader.h"
#include "Core/Serialization/BuildTargetsXml.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <pugixml.hpp>
#include <cctype>
#include <set>

namespace
{
// Asset formats that are text and can name other assets.
bool CanReferenceAssets(const std::filesystem::path& file)
{
    std::string extension = file.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    static const char* const textFormats[] = {".scene", ".prefab", ".rig",
        ".material", ".gltf", ".spriteanim", ".spritesheet", ".json"};
    for (const char* format : textFormats)
        if (extension == format)
            return true;
    return false;
}

bool IsPathCharacter(char c)
{
    const unsigned char u = static_cast<unsigned char>(c);
    return std::isalnum(u) || c == '_' || c == '.' || c == '/' || c == '\\' ||
        c == ' ' || c == '-';
}

// Length of the asset extension that starts at text[at], or 0. The extension
// must end the path (the next character is not a letter or digit).
size_t AssetExtensionLength(const std::string& text, size_t at, size_t end)
{
    static const char* const extensions[] = {"scene", "prefab", "rig", "controlrig", "obj",
        "fbx", "gltf", "glb", "material", "png", "jpg", "jpeg", "dds", "ktx2",
        "ktx", "hdr", "exr", "wav", "ogg", "mp3", "ttf", "otf", "spriteanim",
        "spritesheet", "json", "hlsl", "glsl", "vert", "frag", "comp"};
    for (const char* extension : extensions)
    {
        size_t length = 0;
        while (extension[length] && at + length < end &&
               std::tolower(static_cast<unsigned char>(text[at + length])) ==
                   extension[length])
            ++length;
        if (extension[length] != '\0')
            continue;
        const size_t after = at + length;
        if (after < end &&
            std::isalnum(static_cast<unsigned char>(text[after])))
            continue;
        return length;
    }
    return 0;
}

// Calls onReference for every path-shaped value ending in an asset extension:
// a run of path characters, optionally led by a drive ("C:"), cut after the
// last asset extension in the run. Linear in the size of the text.
template <typename Callback>
void ForEachAssetReference(const std::string& text, Callback&& onReference)
{
    size_t index = 0;
    while (index < text.size())
    {
        if (!IsPathCharacter(text[index]))
        {
            ++index;
            continue;
        }
        size_t start = index;
        size_t end = index;
        if (std::isalpha(static_cast<unsigned char>(text[end])) &&
            end + 1 < text.size() && text[end + 1] == ':')
            end += 2;
        while (end < text.size() && IsPathCharacter(text[end]))
            ++end;
        index = end;

        size_t extensionDot = end;
        size_t matchEnd = 0;
        for (size_t dot = end; dot-- > start;)
        {
            if (text[dot] != '.')
                continue;
            const size_t length = AssetExtensionLength(text, dot + 1, end);
            if (length > 0)
            {
                extensionDot = dot;
                matchEnd = dot + 1 + length;
                break;
            }
        }
        if (matchEnd == 0)
            continue;
        while (start < extensionDot && text[start] == ' ')
            ++start;
        if (start < extensionDot)
            onReference(text.substr(start, matchEnd - start));
    }
}
}

// ---------------------------------------------------------------------------
// LoadProject
// ---------------------------------------------------------------------------
namespace Engine::Core
{
ProjectLoader::ProjectSettings ProjectLoader::LoadProject(const std::string& projFilePath)
{
    pugi::xml_document doc;
    pugi::xml_parse_result result = doc.load_file(projFilePath.c_str());

    if (!result)
    {
        throw std::runtime_error(
            std::string("Failed to load project file: ") + projFilePath +
            " Error: " + result.description()
        );
    }

    ProjectSettings settings;

    auto projectNode = doc.child("Project");
    if (!projectNode)
    {
        throw std::runtime_error("Project file missing <Project> root element");
    }

    ParseMetadata(projectNode, settings);
    ParsePaths(projectNode, settings);
    ParseBuild(projectNode, settings);
    ParseEditor(projectNode, settings);
    ParseRendering(projectNode, settings);
    ParseAspectRatio(projectNode, settings);
    ParseDependencies(projectNode, settings, projFilePath);
    ParseComponents(projectNode, settings);

    return settings;
}

void ProjectLoader::ReadPreferences(const pugi::xml_node& projectNode, ProjectSettings& settings)
{
    ParseMetadata(projectNode, settings);
    ParsePaths(projectNode, settings);
    ParseEditor(projectNode, settings);
    ParseRendering(projectNode, settings);
    ParseAspectRatio(projectNode, settings);
}

// ---------------------------------------------------------------------------
// ParseMetadata
// ---------------------------------------------------------------------------
void ProjectLoader::ParseMetadata(const pugi::xml_node& projectNode, ProjectSettings& settings)
{
    for (auto prop : projectNode.children("PropertyGroup"))
    {
        auto nameNode = prop.child("ProjectName");
        if (nameNode)
            settings.name = nameNode.child_value();

        auto versionNode = prop.child("ProjectVersion");
        if (versionNode)
            settings.version = versionNode.child_value();

        auto descNode = prop.child("ProjectDescription");
        if (descNode)
            settings.description = descNode.child_value();

        if (!settings.name.empty())
            break;
    }
}

// ---------------------------------------------------------------------------
// ParsePaths
// ---------------------------------------------------------------------------
void ProjectLoader::ParsePaths(const pugi::xml_node& projectNode, ProjectSettings& settings)
{
    for (auto prop : projectNode.children("PropertyGroup"))
    {
        auto engineDir = prop.child("EngineDirectory");
        if (engineDir)
            settings.engineDirectory = engineDir.child_value();

        const std::string libraries = prop.child("Libraries").text().as_string();
        if (!libraries.empty())
            settings.libraries = libraries;

        auto assetsDir = prop.child("AssetsDirectory");
        if (assetsDir)
            settings.assetsDirectory = assetsDir.child_value();

        auto sceneDir = prop.child("SceneDirectory");
        if (sceneDir)
            settings.sceneDirectory = sceneDir.child_value();

        auto scriptsDir = prop.child("ScriptsDirectory");
        if (scriptsDir)
            settings.scriptsDirectory = scriptsDir.child_value();

        auto shadersDir = prop.child("ShadersDirectory");
        if (shadersDir)
            settings.shadersDirectory = shadersDir.child_value();

        auto buildDir = prop.child("BuildDirectory");
        if (buildDir)
            settings.buildDirectory = buildDir.child_value();

        if (!settings.assetsDirectory.empty())
            break;
    }
}

// ---------------------------------------------------------------------------
// ParseBuild
// ---------------------------------------------------------------------------
void ProjectLoader::ParseBuild(const pugi::xml_node& projectNode, ProjectSettings& settings)
{
    for (auto prop : projectNode.children("PropertyGroup"))
    {
        auto gen = prop.child("CMakeGenerator");
        if (gen)
            settings.cmakeGenerator = gen.child_value();

        auto plat = prop.child("Platform");
        if (plat)
            settings.platform = plat.child_value();

        if (!settings.cmakeGenerator.empty())
            break;
    }
}

// ---------------------------------------------------------------------------
// ParseEditor
// ---------------------------------------------------------------------------
void ProjectLoader::ParseEditor(const pugi::xml_node& projectNode, ProjectSettings& settings)
{
    for (auto prop : projectNode.children("PropertyGroup"))
    {
        auto defaultScene = prop.child("DefaultScene");
        if (defaultScene)
            settings.defaultScene = defaultScene.child_value();

        auto width = prop.child("ViewportWidth");
        if (width)
            settings.viewportWidth = std::stoul(width.child_value());

        auto height = prop.child("ViewportHeight");
        if (height)
            settings.viewportHeight = std::stoul(height.child_value());

        auto leftWidth = prop.child("LeftPanelWidth");
        if (leftWidth)
            settings.leftPanelWidth = std::stof(leftWidth.child_value());

        auto rightWidth = prop.child("RightPanelWidth");
        if (rightWidth)
            settings.rightPanelWidth = std::stof(rightWidth.child_value());

        auto hierarchyDebug = prop.child("DebugHierarchyInteractions");
        if (hierarchyDebug)
        {
            std::string value = hierarchyDebug.child_value();
            std::transform(value.begin(), value.end(), value.begin(),
                [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
            settings.debugHierarchyInteractions = value != "false" && value != "0" && value != "off";
        }

        auto historyLimit = prop.child("EditorHistoryLimit");
        if (historyLimit)
            settings.editorHistoryLimit = static_cast<uint32_t>(
                std::min<unsigned long>(std::stoul(historyLimit.child_value()), 1000ul));

        auto editorTheme = prop.child("EditorTheme");
        if (editorTheme && *editorTheme.child_value())
            settings.editorTheme = editorTheme.child_value();

        if (auto editorUi = prop.child("EditorUi"); editorUi && *editorUi.child_value())
            settings.editorUi = editorUi.child_value();
        if (auto scale = prop.child("EditorUiScale"); scale && *scale.child_value())
            settings.editorUiScale = std::clamp(std::stof(scale.child_value()), 0.5f, 4.f);

        if (auto codeEditor = prop.child("CodeEditor"))
            settings.codeEditor = codeEditor.child_value();
        if (auto commandAccess = prop.child("CommandAccess"))
            settings.commandAccess = commandAccess.text().as_bool(true);
        if (auto commandPointer = prop.child("CommandPointer"))
            settings.commandPointer = commandPointer.text().as_bool(true);

    }

    // Parse panel tabs
    for (auto tab : projectNode.children("LeftPanelTab"))
    {
        const char* name = tab.attribute("Include").value();
        if (name && *name)
            settings.leftPanelTabs.push_back(name);
    }

    for (auto tab : projectNode.children("CenterPanelTab"))
    {
        const char* name = tab.attribute("Include").value();
        if (name && *name)
            settings.centerPanelTabs.push_back(name);
    }

    for (auto tab : projectNode.children("RightPanel"))
    {
        const char* name = tab.attribute("Include").value();
        if (name && *name)
            settings.rightPanelTabs.push_back(name);
    }
}

// ---------------------------------------------------------------------------
// ParseRendering
// ---------------------------------------------------------------------------
void ProjectLoader::ParseRendering(const pugi::xml_node& projectNode, ProjectSettings& settings)
{
    for (auto prop : projectNode.children("PropertyGroup"))
    {
        auto api = prop.child("RenderingAPI");
        if (api)
            settings.renderingAPI = api.child_value();

        auto editorApi = prop.child("EditorRenderingAPI");
        if (editorApi)
            settings.editorRenderingAPI = editorApi.child_value();

        auto gameApi = prop.child("GameRenderingAPI");
        if (gameApi)
            settings.gameRenderingAPI = gameApi.child_value();

        auto graphicsDevice = prop.child("GraphicsDevice");
        if (graphicsDevice)
            settings.graphicsDevice = graphicsDevice.child_value();

        auto r = prop.child("ClearColorR");
        if (r)
            settings.clearColor.r = std::stof(r.child_value());

        auto g = prop.child("ClearColorG");
        if (g)
            settings.clearColor.g = std::stof(g.child_value());

        auto b = prop.child("ClearColorB");
        if (b)
            settings.clearColor.b = std::stof(b.child_value());

        auto a = prop.child("ClearColorA");
        if (a)
            settings.clearColor.a = std::stof(a.child_value());

        auto framerate = prop.child("TargetFramerate");
        if (framerate)
            settings.targetFramerate = std::stoul(framerate.child_value());
        if (auto editorMaxFps = prop.child("EditorMaxFPS"))
            settings.editorMaxFps = editorMaxFps.text().as_uint();
        if (auto gameMaxFps = prop.child("GameMaxFPS"))
            settings.gameMaxFps = gameMaxFps.text().as_uint();
        if (auto vsync = prop.child("GameVsync"))
            settings.gameVsync = vsync.text().as_bool(false);
        if (auto pipelined = prop.child("GamePipelinedFrame"))
            settings.gamePipelinedFrame = pipelined.text().as_bool(settings.gamePipelinedFrame);
        if (auto profileNode = prop.child("GraphicsProfile"))
        {
            auto& profile = settings.graphicsProfile;
            profile.profile = profileNode.attribute("Profile").as_int(
                Engine::Model::GraphicsProfileSettings::SceneProfile);
            profile.customAnisotropy = profileNode.attribute("CustomAnisotropy").as_int(16);
            auto channels = Engine::Model::GraphicsQualitySettings::Channels(profile.custom);
            for (size_t i = 0; i < channels.size(); ++i)
            {
                const std::string key = std::string("Custom_") +
                    Engine::Model::GraphicsQualitySettings::Keys[i];
                *channels[i] = profileNode.attribute(key.c_str()).as_float(*channels[i]);
            }
            profile.Normalize();
        }
        if (auto overlay = prop.child("ShowPerformanceOverlay"))
            settings.showPerformanceOverlay = overlay.text().as_bool(true);
        if (auto splash = prop.child("StartupSplash"))
        {
            const Engine::Model::StartupSplashSettings usual;
            auto& look = settings.startupSplash;
            look.details = splash.attribute("Details").as_bool(usual.details);
            look.fillWindow = splash.attribute("FillWindow").as_bool(usual.fillWindow);
            look.barColor = Engine::Model::ColorFromHex(splash.attribute("BarColor").as_string(), usual.barColor);
            look.barBackColor = Engine::Model::ColorFromHex(splash.attribute("BarBackColor").as_string(), usual.barBackColor);
            look.fadeSeconds = std::clamp(splash.attribute("FadeSeconds").as_float(usual.fadeSeconds), 0.f, 3.f);
            look.waitSeconds = std::clamp(splash.attribute("WaitSeconds").as_float(usual.waitSeconds), 0.f, 60.f);
        }
        if (auto counters = prop.child("CountGpuWork"))
            settings.countGpuWorkload = counters.text().as_bool(false);
        if (auto counters = prop.child("EditorCountGpuWork"))
            settings.editorCountGpuWorkload = counters.text().as_bool(false);
        if (auto physicsTarget = prop.child("PhysicsTargetMilliseconds"))
            settings.physicsTargetMilliseconds = std::clamp(
                physicsTarget.text().as_uint(), 1u, 100u);
        if (auto physicsMaximum = prop.child("PhysicsMaximumSubsteps"))
            settings.physicsMaximumSubsteps = std::clamp(
                physicsMaximum.text().as_uint(), 1u, 12u);

        auto lightmapResolution = prop.child("BakedLightmapResolution");
        if (lightmapResolution)
            settings.bakedLighting.lightmapResolution =
                std::stoul(lightmapResolution.child_value());
        auto shadowBias = prop.child("BakedShadowBias");
        if (shadowBias)
            settings.bakedLighting.shadowBias = std::stof(shadowBias.child_value());
        auto dilationPasses = prop.child("BakedDilationPasses");
        if (dilationPasses)
            settings.bakedLighting.dilationPasses =
                std::stoul(dilationPasses.child_value());
        auto accumulate = prop.child("BakedPreserveSourceEmission");
        if (accumulate)
            settings.bakedLighting.accumulate =
                std::string(accumulate.child_value()) != "false";

        auto realtimeShadows = prop.child("RealtimeShadows");
        if (realtimeShadows)
        {
            settings.realtimeShadows.quality = static_cast<
                Engine::Model::ShadowQualityPreset>(std::min<uint32_t>(
                    realtimeShadows.attribute("Quality").as_uint(0u), 5u));
            settings.realtimeShadows.enabled =
                realtimeShadows.attribute("Enabled").as_bool(true);
            settings.realtimeShadows.maximumShadowedLights = std::clamp<uint32_t>(
                realtimeShadows.attribute("MaximumLights").as_uint(1u), 0u, 1u);
            settings.realtimeShadows.directionalResolution = std::clamp<uint32_t>(
                realtimeShadows.attribute("DirectionalResolution").as_uint(2048u),
                256u, 8192u);
            settings.realtimeShadows.directionalCascadeCount = std::clamp<uint32_t>(
                realtimeShadows.attribute("DirectionalCascades").as_uint(4u),
                1u, 4u);
            settings.realtimeShadows.directionalCascadeCasterBudget =
                realtimeShadows.attribute("DirectionalCascadeCasterBudget")
                    .as_uint(0u);
            settings.realtimeShadows.directionalDistance = std::clamp(
                realtimeShadows.attribute("DirectionalDistance").as_float(250.f),
                1.f, 100000.f);
            // Projects written before the far range existed keep it off.
            settings.realtimeShadows.directionalFarDistance = std::clamp(
                realtimeShadows.attribute("DirectionalFarDistance").as_float(0.f),
                0.f, 100000.f);
            settings.realtimeShadows.grassCasterDistance = std::clamp(
                realtimeShadows.attribute("GrassCasterDistance").as_float(150.f),0.f,100000.f);
            settings.realtimeShadows.foliageCasterDistance = std::clamp(
                realtimeShadows.attribute("FoliageCasterDistance").as_float(250.f),0.f,100000.f);
            settings.realtimeShadows.contentRefreshFrames = std::clamp<uint32_t>(
                realtimeShadows.attribute("ContentRefreshFrames").as_uint(30u), 1u, 600u);
            settings.realtimeShadows.farRegionRefreshFrames = std::clamp<uint32_t>(
                realtimeShadows.attribute("FarRegionRefreshFrames").as_uint(30u), 1u, 600u);
            settings.realtimeShadows.movingRefreshFrames = std::min<uint32_t>(
                realtimeShadows.attribute("MovingRefreshFrames").as_uint(2u), 600u);
            settings.realtimeShadows.pcfRadius = std::min<uint32_t>(
                realtimeShadows.attribute("PcfRadius").as_uint(1u), 4u);
            settings.realtimeShadows.softBlockerTaps = std::clamp<uint32_t>(
                realtimeShadows.attribute("SoftBlockerTaps").as_uint(12u), 1u, 64u);
            settings.realtimeShadows.softFilterTaps = std::clamp<uint32_t>(
                realtimeShadows.attribute("SoftFilterTaps").as_uint(20u), 1u, 64u);
            settings.realtimeShadows.softMaximumRadius = std::clamp(
                realtimeShadows.attribute("SoftMaximumRadius").as_float(0.5f), 0.01f, 10.f);
            settings.realtimeShadows.cascadeSplitLambda = std::clamp(
                realtimeShadows.attribute("CascadeSplitLambda").as_float(0.79f),
                0.f, 1.f);
            settings.realtimeShadows.cascadeTransitionFraction = std::clamp(
                realtimeShadows.attribute("CascadeTransitionFraction").as_float(0.1f),
                0.f, 0.3f);
        }

        if (auto effects = prop.child("RenderingEffects"))
        {
            auto& aa = settings.renderingEffects.antiAliasing;
            aa.fxaa = effects.attribute("Fxaa").as_bool(aa.fxaa);
            aa.fxaaSubpixel = effects.attribute("FxaaSubpixel").as_float(aa.fxaaSubpixel);
            aa.fxaaEdgeThreshold = effects.attribute("FxaaEdgeThreshold").as_float(aa.fxaaEdgeThreshold);
            aa.msaaSamples = effects.attribute("MsaaSamples").as_uint(aa.msaaSamples);
            aa.taa = effects.attribute("Taa").as_bool(aa.taa);
            aa.taaFeedback = effects.attribute("TaaFeedback").as_float(aa.taaFeedback);
            aa.taaMotionFeedback = effects.attribute("TaaMotionFeedback").as_float(aa.taaMotionFeedback);
            aa.taaSharpen = effects.attribute("TaaSharpen").as_float(aa.taaSharpen);
            aa.taaFastSettle = effects.attribute("TaaFastSettle").as_bool(aa.taaFastSettle);
            aa.taaStillClip = effects.attribute("TaaStillClip").as_float(aa.taaStillClip);
            aa.taaStillFeedback = effects.attribute("TaaStillFeedback").as_float(aa.taaStillFeedback);
            aa.taaStillFloor = effects.attribute("TaaStillFloor").as_float(aa.taaStillFloor);
            aa.grassMinimumWidth = effects.attribute("GrassMinimumWidth").as_bool(aa.grassMinimumWidth);
            aa.grassMinimumPixels = effects.attribute("GrassMinimumPixels").as_float(aa.grassMinimumPixels);
            auto& post = settings.renderingEffects.postEffects;
            post.bloom = effects.attribute("Bloom").as_bool(post.bloom);
            post.bloomScale = effects.attribute("BloomScale").as_float(post.bloomScale);
            post.autoExposure = effects.attribute("AutoExposure").as_bool(post.autoExposure);
            post.exposureBias = effects.attribute("ExposureBias").as_float(post.exposureBias);
            post.colorGrading = effects.attribute("ColorGrading").as_bool(post.colorGrading);
            post.gradingStrength = effects.attribute("GradingStrength").as_float(post.gradingStrength);
            post.ambientOcclusion = effects.attribute("AmbientOcclusion").as_bool(post.ambientOcclusion);
            post.contactShadows = effects.attribute("ContactShadows").as_bool(post.contactShadows);
            post.contactShadowStepScale = effects.attribute("ContactShadowStepScale").as_float(post.contactShadowStepScale);
            post.screenSpaceReflections = effects.attribute("ScreenSpaceReflections").as_bool(post.screenSpaceReflections);
            post.reflectionStepScale = effects.attribute("ReflectionStepScale").as_float(post.reflectionStepScale);
            post.screenSpaceGI = effects.attribute("ScreenSpaceGI").as_bool(post.screenSpaceGI);
            post.giStepScale = effects.attribute("GIStepScale").as_float(post.giStepScale);
            post.depthOfField = effects.attribute("DepthOfField").as_bool(post.depthOfField);
            post.depthOfFieldSamples = effects.attribute("DepthOfFieldSamples").as_int(post.depthOfFieldSamples);
            post.depthOfFieldHalfResolution = effects.attribute("DepthOfFieldHalfResolution").as_bool(post.depthOfFieldHalfResolution);
            post.motionBlur = effects.attribute("MotionBlur").as_bool(post.motionBlur);
            post.motionBlurSamples = effects.attribute("MotionBlurSamples").as_int(post.motionBlurSamples);
            post.lensEffects = effects.attribute("LensEffects").as_bool(post.lensEffects);
            post.physicalExposure = effects.attribute("PhysicalExposure").as_bool(post.physicalExposure);
            settings.renderingEffects.Clamp();
        }

        auto distanceLighting = prop.child("DistanceLighting");
        if (distanceLighting)
        {
            settings.distanceLighting.enabled =
                distanceLighting.attribute("Enabled").as_bool(true);
            settings.distanceLighting.maximumDistance = std::max(1.f,
                distanceLighting.attribute("MaximumDistance").as_float(1000.f));
            settings.distanceLighting.maximumRealtimeLights =
                std::min<uint32_t>(distanceLighting.attribute(
                    "MaximumRealtimeLights").as_uint(
                        Engine::Model::MaxRealtimeLights),
                    Engine::Model::MaxRealtimeLights);
            settings.distanceLighting.clusteredLighting =
                distanceLighting.attribute("ClusteredLighting").as_bool(true);
            settings.distanceLighting.clusterTileSize = std::clamp<uint32_t>(
                distanceLighting.attribute("ClusterTileSize").as_uint(64u),
                16u, 256u);
            settings.distanceLighting.clusterDepthSlices = std::clamp<uint32_t>(
                distanceLighting.attribute("ClusterDepthSlices").as_uint(16u),
                1u, 64u);
            settings.distanceLighting.maximumLightsPerCluster =
                std::clamp<uint32_t>(distanceLighting.attribute(
                    "MaximumLightsPerCluster").as_uint(32u), 1u,
                    Engine::Model::MaxRealtimeLights);
            std::vector<Engine::Model::DistanceLightingBand> bands;
            float previousEnd = 0.f;
            for (auto bandNode : distanceLighting.children("Band"))
            {
                Engine::Model::DistanceLightingBand band;
                band.name = bandNode.attribute("Name").as_string("Quality");
                band.endDistance = std::clamp(
                    bandNode.attribute("EndDistance").as_float(
                        settings.distanceLighting.maximumDistance),
                    previousEnd, settings.distanceLighting.maximumDistance);
                band.maxRealtimeLights = std::min<uint32_t>(
                    bandNode.attribute("MaxRealtimeLights").as_uint(
                        Engine::Model::MaxRealtimeLights),
                    Engine::Model::MaxRealtimeLights);
                band.normalMapping =
                    bandNode.attribute("NormalMapping").as_bool(true);
                band.parallaxMapping =
                    bandNode.attribute("ParallaxMapping").as_bool(true);
                band.subsurfaceScattering =
                    bandNode.attribute("SubsurfaceScattering").as_bool(true);
                band.environmentDiffuse =
                    bandNode.attribute("EnvironmentDiffuse").as_bool(true);
                band.reflections =
                    bandNode.attribute("Reflections").as_bool(true);
                band.realtimeShadows =
                    bandNode.attribute("RealtimeShadows").as_bool(true);
                band.shadowDistanceScale = std::clamp(
                    bandNode.attribute("ShadowDistanceScale").as_float(1.f),
                    0.f, 1.f);
                band.maximumShadowPcfRadius = std::min<uint32_t>(
                    bandNode.attribute("MaximumShadowPcfRadius").as_uint(4u),
                    4u);
                band.minimumProjectedPixels = std::clamp(
                    bandNode.attribute("MinimumProjectedPixels").as_float(0.f),
                    0.f, 64.f);
                previousEnd = band.endDistance;
                bands.push_back(std::move(band));
            }
            if (!bands.empty())
                settings.distanceLighting.bands = std::move(bands);
        }

        if (auto layersNode = prop.child("Layers"))
        {
            std::vector<Engine::Model::ProjectLayer> layers;
            for (auto layerNode : layersNode.children("Layer"))
            {
                if (layers.size() >= Engine::Model::MaxProjectLayers) break;
                Engine::Model::ProjectLayer layer;
                layer.name = layerNode.attribute("Name").as_string();
                layer.lodDistanceScale = std::clamp(
                    layerNode.attribute("LodDistanceScale").as_float(1.f), 0.f, 100.f);
                layer.budgetWeight = std::clamp(
                    layerNode.attribute("BudgetWeight").as_float(1.f), 0.f, 4.f);
                layers.push_back(std::move(layer));
            }
            if (!layers.empty())
            {
                if (layers.front().name.empty()) layers.front().name = "Default";
                settings.layers = std::move(layers);
            }
        }
        if (auto sortingNode = prop.child("SortingLayers"))
        {
            std::vector<Engine::Model::SortingLayer> layers;
            for (auto layerNode : sortingNode.children("SortingLayer"))
            {
                if (layers.size() >= Engine::Model::MaxSortingLayers) break;
                Engine::Model::SortingLayer layer;
                layer.name = layerNode.attribute("Name").as_string();
                layer.order = std::clamp(layerNode.attribute("Order").as_int(0), -100000, 100000);
                if (!layer.name.empty()) layers.push_back(std::move(layer));
            }
            settings.sortingLayers = std::move(layers);
        }
        if (auto budgetNode = prop.child("DetailBudget"))
        {
            auto& budget = settings.detailBudget;
            budget.enabled = budgetNode.attribute("Enabled").as_bool(true);
            budget.geometryBudgetMs = std::clamp(
                budgetNode.attribute("GeometryBudgetMs").as_float(6.f), .1f, 1000.f);
            budget.cpuRenderBudgetMs = std::clamp(
                budgetNode.attribute("CpuRenderBudgetMs").as_float(4.f), .1f, 1000.f);
            budget.minimumScale = std::clamp(
                budgetNode.attribute("MinimumScale").as_float(1.f), .05f, 1.f);
            budget.maximumScale = std::clamp(
                budgetNode.attribute("MaximumScale").as_float(8.f), 1.f, 20.f);
            budget.responseSeconds = std::clamp(
                budgetNode.attribute("ResponseSeconds").as_float(1.5f), .05f, 30.f);
            budget.textureBudgetEnabled =
                budgetNode.attribute("TextureBudgetEnabled").as_bool(true);
            budget.textureBudgetMiB = std::clamp(
                budgetNode.attribute("TextureBudgetMiB").as_float(1024.f), 64.f, 65536.f);
            budget.extendedTextureBudget = std::clamp(
                budgetNode.attribute("ExtendedTextureBudget").as_float(.5f), 0.f, 1.f);
            budget.geometryBudgetEnabled =
                budgetNode.attribute("GeometryMemoryBudgetEnabled").as_bool(true);
        }
        if (auto profilesNode = prop.child("VideoProfiles"))
        {
            // A present (even empty) list replaces the defaults, so deleted
            // profiles stay deleted.
            settings.videoProfiles.clear();
            settings.activeVideoProfile = profilesNode.attribute("Active").as_string();
            for (auto profileNode : profilesNode.children("Profile"))
            {
                Engine::Model::VideoProfile profile;
                profile.name = profileNode.attribute("Name").as_string();
                if (profile.name.empty()) continue;
                profile.qualityPreset = profileNode.attribute("QualityPreset").as_int(-1);
                profile.width = profileNode.attribute("Width").as_uint(0);
                profile.height = profileNode.attribute("Height").as_uint(0);
                profile.maxFps = profileNode.attribute("MaxFps").as_int(-1);
                profile.textureBudgetMiB = profileNode.attribute("TextureBudgetMiB").as_float(0.f);
                profile.cpuWorkers = profileNode.attribute("CpuWorkers").as_uint(0);
                profile.cpuLoadMs = profileNode.attribute("CpuLoadMs").as_float(0.f);
                profile.gpuLoadMs = profileNode.attribute("GpuLoadMs").as_float(0.f);
                profile.Normalize();
                settings.videoProfiles.push_back(std::move(profile));
            }
            if (!Engine::Model::FindVideoProfile(settings.videoProfiles, settings.activeVideoProfile))
                settings.activeVideoProfile.clear();
        }
        if (auto cacheNode = prop.child("MaterialCache"))
        {
            auto& cache = settings.materialCache;
            cache.renderMaterialCache =
                cacheNode.attribute("RenderMaterialCache").as_bool(true);
            cache.descriptorSetsPerPool =
                cacheNode.attribute("DescriptorSetsPerPool").as_uint(512u);
            cache.descriptorCacheLimit =
                cacheNode.attribute("DescriptorCacheLimit").as_uint(384u);
            cache.Normalize();
        }
        if (auto targetsNode = prop.child("BuildTargets"))
            Engine::Serialization::ReadBuildTargets(targetsNode, settings.buildTargets);
        else if (auto* windows = Engine::Model::FindBuildTarget(settings.buildTargets, "Windows");
            windows && gameApi && windows->HasRenderer(settings.gameRenderingAPI))
        {
            // A project from before build targets: its export starts with the
            // renderer the game used.
            windows->renderers.insert(windows->renderers.begin(), settings.gameRenderingAPI);
            windows->Normalize();
        }

        if (!settings.renderingAPI.empty() || !settings.editorRenderingAPI.empty())
            break;
    }
    
    // Fallback to legacy renderingAPI field if separate APIs not specified
    if (settings.editorRenderingAPI.empty() && !settings.renderingAPI.empty())
        settings.editorRenderingAPI = settings.renderingAPI;
    if (settings.gameRenderingAPI.empty() && !settings.renderingAPI.empty())
        settings.gameRenderingAPI = settings.renderingAPI;
}

// ---------------------------------------------------------------------------
// ParseAspectRatio
// ---------------------------------------------------------------------------
void ProjectLoader::ParseAspectRatio(const pugi::xml_node& projectNode, ProjectSettings& settings)
{
    for (auto prop : projectNode.children("PropertyGroup"))
    {
        auto modeNode = prop.child("AspectRatioMode");
        if (modeNode)
        {
            std::string mode = modeNode.child_value();
            if (mode == "Free")
                settings.aspectRatioMode = ProjectSettings::AspectRatioMode::Free;
            else if (mode == "Locked")
                settings.aspectRatioMode = ProjectSettings::AspectRatioMode::Locked;
            else if (mode == "Hardcoded")
                settings.aspectRatioMode = ProjectSettings::AspectRatioMode::Hardcoded;
        }

        auto aspectNode = prop.child("GameAspectRatio");
        if (aspectNode)
            settings.gameAspectRatio = std::stof(aspectNode.child_value());

        auto widthNode = prop.child("GameWindowWidth");
        if (widthNode)
            settings.gameWindowWidth = std::stoul(widthNode.child_value());

        auto heightNode = prop.child("GameWindowHeight");
        if (heightNode)
            settings.gameWindowHeight = std::stoul(heightNode.child_value());

        auto lbR = prop.child("LetterboxColorR");
        if (lbR)
            settings.letterboxColor.r = std::stof(lbR.child_value());

        auto lbG = prop.child("LetterboxColorG");
        if (lbG)
            settings.letterboxColor.g = std::stof(lbG.child_value());

        auto lbB = prop.child("LetterboxColorB");
        if (lbB)
            settings.letterboxColor.b = std::stof(lbB.child_value());

        auto lbA = prop.child("LetterboxColorA");
        if (lbA)
            settings.letterboxColor.a = std::stof(lbA.child_value());

        if (modeNode)
            break;
    }
}

// ---------------------------------------------------------------------------
// ParseDependencies
// ---------------------------------------------------------------------------
void ProjectLoader::ParseDependencies(const pugi::xml_node& projectNode,
    ProjectSettings& settings, const std::string& projectFilePath)
{
    namespace fs = std::filesystem;
    const fs::path projectRoot = fs::absolute(fs::path(projectFilePath)).parent_path();
    std::set<std::string> included;
    std::vector<std::pair<std::string, fs::path>> pending;

    const auto normalizedManifestPath = [&projectRoot](const fs::path& path)
    {
        std::string generic = path.generic_string();
        const std::string engineAssets = "Engine/Core/Assets/";
        const size_t engineAssetsOffset = generic.find(engineAssets);
        if (engineAssetsOffset != std::string::npos)
            return std::string("Assets/") + generic.substr(
                engineAssetsOffset + engineAssets.size());
        if (path.is_absolute())
        {
            std::error_code error;
            const fs::path relative = fs::relative(path, projectRoot, error);
            if (!error && !relative.empty() &&
                *relative.begin() != fs::path(".."))
                generic = relative.generic_string();
        }
        while (generic.rfind("./", 0) == 0)
            generic.erase(0, 2);
        return fs::path(generic).lexically_normal().generic_string();
    };

    const auto physicalPath = [&projectRoot](const std::string& manifestPath,
        const fs::path& referringFile)
    {
        fs::path reference(manifestPath);
        if (reference.is_absolute())
            return reference;
        const std::string generic = reference.generic_string();
        const fs::path projectRelative = projectRoot / reference;
        std::error_code existsError;
        if (fs::exists(projectRelative, existsError))
            return projectRelative;
        if (generic.rfind("Assets/", 0) == 0 ||
            generic.rfind("Engine/Core/Assets/", 0) == 0)
            return projectRelative;
        return referringFile.empty() ? projectRelative :
            referringFile.parent_path() / reference;
    };

    const auto enqueue = [&](const std::string& reference,
        const fs::path& referringFile)
    {
        if (reference.empty())
            return;
        const fs::path file = physicalPath(reference, referringFile)
            .lexically_normal();
        const std::string manifestPath = normalizedManifestPath(file);
        if (included.insert(manifestPath).second)
            pending.emplace_back(manifestPath, file);
    };

    const auto includeScene = [&](const pugi::xml_node& scene)
    {
        const std::string path = scene.attribute("Include").value();
        if (path.empty())
            return;
        const std::string manifestPath = normalizedManifestPath(path);
        if (std::find(settings.includedScenes.begin(),
                settings.includedScenes.end(), manifestPath) ==
            settings.includedScenes.end())
            settings.includedScenes.push_back(manifestPath);
        enqueue(path, {});
    };
    for (auto scene : projectNode.children("Scene"))
        includeScene(scene);
    for (auto itemGroup : projectNode.children("ItemGroup"))
        for (auto scene : itemGroup.children("Scene"))
            includeScene(scene);

    // Asset-bearing scene formats are deliberately text based. Extracting
    // path-shaped values keeps the manifest independent of component types and
    // also follows prefab, material, sprite-animation, and spritesheet chains.
    // Only those text formats are scanned (binary textures and meshes hold no
    // references), and the scan is linear: city scenes are tens of megabytes.
    for (size_t index = 0; index < pending.size(); ++index)
    {
        const fs::path file = pending[index].second;
        if (!CanReferenceAssets(file))
            continue;
        std::ifstream input(file, std::ios::binary);
        if (!input)
            continue;
        const std::string content((std::istreambuf_iterator<char>(input)),
            std::istreambuf_iterator<char>());
        ForEachAssetReference(content, [&](const std::string& reference)
        {
            enqueue(reference, file);
        });
    }
    settings.includedAssets.assign(included.begin(), included.end());
}

// ---------------------------------------------------------------------------
// ParseComponents
// ---------------------------------------------------------------------------
void ProjectLoader::ParseComponents(const pugi::xml_node& projectNode, ProjectSettings& settings)
{
    for (auto component : projectNode.children("BuiltInComponent"))
    {
        const char* name = component.attribute("Include").value();
        if (name && *name)
            settings.builtInComponents.push_back(name);
    }
}
}
