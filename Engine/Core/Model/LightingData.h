#pragma once

#include <cstdint>
#include <glm/glm.hpp>
#include <string>
#include <vector>

namespace Engine::Model
{
    inline constexpr uint32_t MaxRealtimeLights = 64;

    enum class ShadowQualityPreset : uint32_t
    {
        Custom = 0, Off = 1, Low = 2, Medium = 3, High = 4, Ultra = 5
    };

    struct BakedLightingSettings
    {
        uint32_t lightmapResolution = 256;
        float shadowBias = 0.002f;
        uint32_t dilationPasses = 4;
        bool accumulate = true;
    };

    // Project-wide budget and quality policy for realtime raster shadows.
    // Directional resolution is the total square atlas size. A single cascade
    // uses the whole atlas; two to four cascades use its 2x2 tile layout.
    struct RealtimeShadowSettings
    {
        ShadowQualityPreset quality = ShadowQualityPreset::Custom;
        bool enabled = true;
        uint32_t maximumShadowedLights = 1;
        uint32_t directionalResolution = 2048;
        uint32_t directionalCascadeCount = 4;
        uint32_t directionalCascadeCasterBudget = 0;
        // Near cascades to 250 m (trees cast with their LOD1 mesh to 220 m),
        // split so the first cascade keeps the extent it had at 150 m and
        // lambda 0.65 (~18 m); stepped outer cascades keep this cheap.
        float directionalDistance = 250.f;
        // Far shadow range. When greater than directionalDistance (and two or
        // more cascades are enabled), the earlier cascades share the near
        // range and the last cascade alone covers directionalDistance ..
        // directionalFarDistance: coarse texels for hills, forests and
        // distant buildings, refreshed only when the camera crosses a coarse
        // grid step. 0 disables.
        float directionalFarDistance = 2000.f;
        float grassCasterDistance = 150.f;
        // Wind-animated casters (trees among them) end here.
        float foliageCasterDistance = 250.f;
        // Cached cascades redrawn because their casters changed (objects streamed in or out):
        // a stepped middle cascade at most every contentRefreshFrames frames, the far
        // cascade's changed regions checked every farRegionRefreshFrames. Each redraw is a
        // frame with a whole extra cascade drawn (in a city ~20 M triangles, +8-15 ms CPU);
        // longer intervals leave a streamed-in object's shadow missing a little longer
        // (30: up to half a second at 60 fps; 8 and 4 before, then counted in half frames,
        // redrew an extra cascade in 35-42 % of the city walk's frames, 2026-12-08).
        uint32_t contentRefreshFrames = 30;
        uint32_t farRegionRefreshFrames = 30;
        // Frames between redraws of moving casters' shadows in the cached cascades (only the
        // part of the cascade they cover). 2: together with the nearest cascade, so no frame
        // draws shadows that would not anyway; 0: not redrawn until the cascade is. An object's
        // Mesh::shadowUpdates can ask for every frame, or for none.
        uint32_t movingRefreshFrames = 2;
        uint32_t pcfRadius = 1;
        // Soft shadows (Light::softShadows): depth reads that look for casters and that filter
        // the shadow, per pixel (four texels each), and the widest penumbra's radius in metres.
        uint32_t softBlockerTaps = 12;
        uint32_t softFilterTaps = 20;
        float softMaximumRadius = 0.5f;
        float cascadeSplitLambda = 0.79f;
        float cascadeTransitionFraction = 0.1f;
    };

    inline void ApplyShadowQualityPreset(RealtimeShadowSettings& settings,
        ShadowQualityPreset quality)
    {
        settings.quality = quality;
        if (quality == ShadowQualityPreset::Custom) return;
        settings.enabled = quality != ShadowQualityPreset::Off;
        settings.maximumShadowedLights = settings.enabled ? 1u : 0u;
        settings.cascadeSplitLambda = 0.65f;
        settings.cascadeTransitionFraction = 0.1f;
        settings.directionalFarDistance = 0.f;
        settings.softBlockerTaps = quality == ShadowQualityPreset::Ultra ? 16u
            : quality == ShadowQualityPreset::High ? 12u : 8u;
        settings.softFilterTaps = quality == ShadowQualityPreset::Ultra ? 32u
            : quality == ShadowQualityPreset::High ? 20u : 12u;
        switch (quality)
        {
        case ShadowQualityPreset::Off:
            settings.directionalResolution = 256;
            settings.directionalCascadeCount = 1;
            settings.directionalCascadeCasterBudget = 64;
            settings.directionalDistance = 32.f;
            settings.grassCasterDistance = 4.f;
            settings.foliageCasterDistance = 12.f;
            settings.pcfRadius = 0;
            break;
        case ShadowQualityPreset::Low:
            settings.directionalResolution = 256;
            settings.directionalCascadeCount = 1;
            settings.directionalCascadeCasterBudget = 96;
            settings.directionalDistance = 40.f;
            settings.grassCasterDistance = 4.f;
            settings.foliageCasterDistance = 16.f;
            settings.pcfRadius = 0;
            break;
        case ShadowQualityPreset::Medium:
            settings.directionalResolution = 768;
            settings.directionalCascadeCount = 2;
            settings.directionalCascadeCasterBudget = 160;
            settings.directionalDistance = 72.f;
            settings.grassCasterDistance = 8.f;
            settings.foliageCasterDistance = 28.f;
            settings.pcfRadius = 1;
            break;
        case ShadowQualityPreset::High:
            settings.directionalResolution = 2048;
            settings.directionalCascadeCount = 4;
            settings.directionalCascadeCasterBudget = 0;
            settings.directionalDistance = 150.f;
            settings.directionalFarDistance = 2000.f;
            settings.grassCasterDistance = 16.f;
            settings.foliageCasterDistance = 56.f;
            settings.pcfRadius = 1;
            break;
        case ShadowQualityPreset::Ultra:
            settings.directionalResolution = 4096;
            settings.directionalCascadeCount = 4;
            settings.directionalCascadeCasterBudget = 0;
            settings.directionalDistance = 250.f;
            settings.directionalFarDistance = 3000.f;
            settings.grassCasterDistance = 24.f;
            settings.foliageCasterDistance = 96.f;
            settings.pcfRadius = 2;
            break;
        default: break;
        }
    }

    // Project-wide lighting work selected from the nearest visible point of
    // each object. Bands are evaluated in order and may be freely renamed or
    // reconfigured by a project.
    struct DistanceLightingBand
    {
        std::string name = "Quality";
        float endDistance = 1000.f;
        uint32_t maxRealtimeLights = MaxRealtimeLights;
        bool normalMapping = true;
        bool parallaxMapping = true;
        bool subsurfaceScattering = true;
        bool environmentDiffuse = true;
        bool reflections = true;
        bool realtimeShadows = true;
        float shadowDistanceScale = 1.f;
        uint32_t maximumShadowPcfRadius = 4;
        float minimumProjectedPixels = 0.f;
    };

    struct DistanceLightingSettings
    {
        bool enabled = true;
        // Reaches the far shadow range (RealtimeShadowSettings::
        // directionalFarDistance): the Low band keeps only realtime shadows.
        float maximumDistance = 3000.f;
        uint32_t maximumRealtimeLights = MaxRealtimeLights;
        bool clusteredLighting = true;
        uint32_t clusterTileSize = 64;
        uint32_t clusterDepthSlices = 16;
        uint32_t maximumLightsPerCluster = 32;
        std::vector<DistanceLightingBand> bands = {
            { "High", 250.f, MaxRealtimeLights, true, true, true, true,
                true, true, 1.f, 4u, 0.f },
            { "Medium", 600.f, 8u, true, false, false, true, false,
                true, 0.65f, 1u, 1.f },
            // Low keeps sky light and a one-texel shadow filter: without them
            // a building's shadow side lost the sky (about half its light)
            // and its shadow edges went hard as it crossed 600 m, so far
            // buildings changed as the camera moved (city, 2026-12-02).
            { "Low", 3000.f, 2u, false, false, false, true, false,
                true, 1.f, 1u, 2.f }
        };
    };

    struct LightData
    {
        glm::vec4 positionRange{};
        glm::vec4 colorIntensity{};
        // x = legacy falloff, y = type (0 point, 1 directional, 2 spot),
        // z = shadow map index (-1 when
        // unshadowed), w = shadow strength. Object.hlsl currently ignores z/w
        // until the shadow sampling pass is connected.
        glm::vec4 params{ 0.f, 0.f, -1.f, 0.f };
        // xyz = direction emitted by a spot, w = cosine of its outer cone.
        glm::vec4 directionCone{ 0.f, 0.f, 1.f, -1.f };
        // x = cosine inner cone, y = physical attenuation flag.
        glm::vec4 attenuation{ 1.f, 0.f, 0.f, 0.f };
        // Local cookie axes and projection metadata. photometry.x/y are
        // one-based cookie/IES table indices; z is cookie scale.
        glm::vec4 cookieRight{ 1.f, 0.f, 0.f, 0.f };
        glm::vec4 cookieUp{ 0.f, 1.f, 0.f, 0.f };
        glm::vec4 photometry{};
    };

    struct RealtimeShadowSelection
    {
        std::string stableLightKey;
        glm::vec3 directionToLight{ 0.f, 1.f, 0.f };
        float depthBias = 0.0015f;
        float normalBias = 0.01f;
        float strength = 1.f;
        float resolutionScale = 1.f;
        float filterScale = 1.f;
        float softAngle = 0.f; // apparent light size in degrees, 0 hard shadows
        uint32_t lightIndex = 0;
        bool valid = false;
    };

    struct BakeResult
    {
        bool succeeded = false;
        uint32_t bakedLightCount = 0;
        uint32_t receiverCount = 0;
        std::string message;
    };
}
