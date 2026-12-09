#pragma once

#include "Core/Rendering/Lighting/Pipelines/ILightingPipeline.h"
#include "Core/Model/LightingData.h"
#include <cstdint>
#include <memory>
#include <array>
#include <string>
#include <vector>

namespace Engine::Scene { class Scene; }

namespace Engine::Rendering
{
    class RealtimeLightingPipeline final : public ILightingPipeline
    {
    public:
        using LightData = Engine::Model::LightData;

        // One enabled realtime light as the scene had it when the frame was
        // prepared (plan A2): everything selection reads, so a recorded frame
        // never walks the scene's lights. `variants` holds the light in both
        // charts (index 1 mapped through spatial volumes, which only a view in
        // the embedded chart uses) and, for a matrix-layer connection, the
        // connected copy after each.
        struct LightSource
        {
            struct Variant { LightData data{}; std::string stableKey; };
            std::array<std::vector<Variant>, 2> variants;   // [mapped]
            int type = 0;
            float range = 0.f, colorMax = 0.f;
            std::string cookieTexture, iesProfileTexture;
            bool castsShadows = false;
            float shadowStrength = 0.f, shadowDepthBias = 0.f, shadowNormalBias = 0.f;
            float shadowResolutionScale = 1.f, shadowFilterScale = 1.f;
        };

        RealtimeLightingPipeline();
        ~RealtimeLightingPipeline();

        LightingPipelineKind GetKind() const override
        {
            return LightingPipelineKind::Realtime;
        }

        // Reads the scene's lights (owner thread, before recording).
        static void Snapshot(const Engine::Scene::Scene& scene, std::vector<LightSource>& lights);

        // Per view: ranks the snapshot's lights by importance at the view,
        // writes the first `capacity` and picks the shadowed directional light.
        static uint32_t Select(
            const std::vector<LightSource>& lights,
            LightData* destination,
            uint32_t capacity,
            bool mapThroughSpatialVolumes = true,
            const Engine::Model::RealtimeShadowSettings* shadowSettings = nullptr,
            Engine::Model::RealtimeShadowSelection* shadowSelection = nullptr,
            const glm::vec3* importancePosition = nullptr,
            std::array<std::string, 4>* cookieTextures = nullptr,
            std::array<std::string, 4>* iesProfiles = nullptr);

        // Snapshot and Select in one call (paths without a recorded frame).
        uint32_t CollectLights(
            const Engine::Scene::Scene& scene,
            LightData* destination,
            uint32_t capacity,
            bool mapThroughSpatialVolumes = true,
            const Engine::Model::RealtimeShadowSettings* shadowSettings = nullptr,
            Engine::Model::RealtimeShadowSelection* shadowSelection = nullptr,
            const glm::vec3* importancePosition = nullptr,
            std::array<std::string, 4>* cookieTextures = nullptr,
            std::array<std::string, 4>* iesProfiles = nullptr) const;

    private:
        struct Scratch;
        mutable std::unique_ptr<Scratch> m_scratch;
    };
}
