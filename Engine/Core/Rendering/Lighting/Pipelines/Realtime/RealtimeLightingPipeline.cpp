#include "RealtimeLightingPipeline.h"
#include "Core/Scene/Scene.h"
#include "Core/Components/Lighting/Light.h"
#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>
#include <glm/common.hpp>
#include <optional>
#include <vector>

namespace Engine::Rendering
{
    constexpr float Pi = 3.14159265358979323846f;
    struct RealtimeLightingPipeline::Scratch
    {
        std::vector<LightSource> lights;
    };

    RealtimeLightingPipeline::RealtimeLightingPipeline()
        : m_scratch(std::make_unique<Scratch>())
    {
    }

    RealtimeLightingPipeline::~RealtimeLightingPipeline() = default;

    void RealtimeLightingPipeline::Snapshot(const Engine::Scene::Scene& scene,
        std::vector<LightSource>& sources)
    {
        sources.clear();
        const auto stableObjectPath = [](const Engine::Core::Object* object)
        {
            std::string path;
            for (const Engine::Core::Object* current = object;
                current; current = current->Parent)
            {
                path.insert(0, "/" + current->name);
            }
            return path;
        };
        const auto& lights = scene.GetComponents<Engine::Components::Light>();
        sources.reserve(lights.size());
        for (const auto* light : lights)
        {
            const auto* candidate = light->Owner;
            if (!candidate || !candidate->IsEnabledInHierarchy())
                continue;
            if (light->baked || light->intensity <= 0.f)
                continue;
            if (light->GetLightType() != Engine::Components::Light::Type::Directional && light->range <= 0.f)
                continue;

            LightSource& source = sources.emplace_back();
            const auto type = light->GetLightType();
            source.type = static_cast<int>(type);
            source.range = light->range;
            source.colorMax = std::max({ 0.f, light->color.r, light->color.g, light->color.b });
            source.cookieTexture = light->cookieTexture;
            source.iesProfileTexture = light->iesProfileTexture;
            source.castsShadows = light->castsShadows;
            source.shadowStrength = light->shadowStrength;
            source.shadowDepthBias = light->shadowDepthBias;
            source.shadowNormalBias = light->shadowNormalBias;
            source.shadowResolutionScale = light->shadowResolutionScale;
            source.shadowFilterScale = light->shadowFilterScale;
            const std::string stableKey = stableObjectPath(candidate);

            glm::mat4 authored = candidate->transform.GetWorldMatrix();
            if (candidate->transform.matrixLayer.enabled)
                authored = candidate->transform.matrixLayer.localToLayer * authored;
            for (int mappedChart = 0; mappedChart < 2; ++mappedChart)
            {
                glm::mat4 world = authored;
                if (mappedChart)
                {
                    world = scene.MapSpatialMatrix(world,
                        { Engine::Scene::Scene::SpatialQueryDomain::Rendering,
                            candidate });
                }
                LightData data{};
                const glm::vec3 rayDirection = glm::normalize(glm::vec3(world[2]));
                if (type == Engine::Components::Light::Type::Directional)
                {
                    data.positionRange = glm::vec4(-rayDirection, 0.f);
                }
                else
                {
                    data.positionRange = glm::vec4(
                        glm::vec3(world[3]), light->range);
                }
                const float outerRadians = glm::radians(std::clamp(
                    light->outerConeAngle, 0.1f, 89.f));
                const float innerRadians = glm::radians(std::clamp(
                    light->innerConeAngle, 0.f, light->outerConeAngle));
                float gpuIntensity = light->intensity;
                const bool physical = light->GetIntensityMode() ==
                    Engine::Components::Light::IntensityMode::Physical;
                if (physical && type == Engine::Components::Light::Type::Point)
                    gpuIntensity /= 4.f * Pi;
                else if (physical && type == Engine::Components::Light::Type::Spot)
                    gpuIntensity /= std::max(2.f * Pi *
                        (1.f - std::cos(outerRadians)), 0.0001f);
                data.colorIntensity = glm::vec4(light->color, gpuIntensity);
                data.params = glm::vec4(light->falloff, static_cast<float>(type),
                    -1.f, 0.f);
                data.directionCone = glm::vec4(rayDirection, std::cos(outerRadians));
                data.attenuation = glm::vec4(std::cos(innerRadians),
                    physical ? 1.f : 0.f,
                    glm::uintBitsToFloat(static_cast<uint32_t>(light->lightingChannels)), 0.f);
                data.cookieRight = glm::vec4(glm::normalize(glm::vec3(world[0])), 0.f);
                data.cookieUp = glm::vec4(glm::normalize(glm::vec3(world[1])), 0.f);
                data.photometry.z = std::max(light->cookieScale, 0.001f);
                // Directional cookie scroll as a texture-space offset (w lanes;
                // Object.hlsl DirectionalCookie), wrapped to keep precision.
                if (type == Engine::Components::Light::Type::Directional &&
                    (light->cookieScrollX != 0.f || light->cookieScrollY != 0.f))
                {
                    const double time = scene.GetElapsedTime();
                    const double scale = std::max(light->cookieScale, 0.001f);
                    data.cookieRight.w = static_cast<float>(std::fmod(time * light->cookieScrollX / scale, 1.0));
                    data.cookieUp.w = static_cast<float>(std::fmod(time * light->cookieScrollY / scale, 1.0));
                }
                auto& variants = source.variants[size_t(mappedChart)];
                variants.push_back({ data, stableKey });

                const Engine::Components::MatrixLayerConnection& connection =
                    candidate->transform.matrixLayer.connection;
                if (!connection.enabled)
                    continue;

                LightData mapped = data;
                if (type == Engine::Components::Light::Type::Directional)
                {
                    const glm::vec3 sourceDirection = -glm::vec3(data.positionRange);
                    const glm::vec3 mappedDirection = glm::normalize(glm::vec3(
                        connection.localToRemote * glm::vec4(sourceDirection, 0.f)));
                    mapped.positionRange = glm::vec4(-mappedDirection, 0.f);
                }
                else
                {
                    const glm::vec3 sourcePosition = glm::vec3(data.positionRange);
                    mapped.positionRange = glm::vec4(
                        connection.TransformPoint(sourcePosition), light->range);
                    if (type == Engine::Components::Light::Type::Spot)
                        mapped.directionCone = glm::vec4(glm::normalize(glm::vec3(
                            connection.localToRemote * glm::vec4(
                                glm::vec3(data.directionCone), 0.f))),
                            data.directionCone.w);
                    mapped.cookieRight = glm::vec4(glm::normalize(glm::vec3(
                        connection.localToRemote * glm::vec4(
                            glm::vec3(data.cookieRight), 0.f))), 0.f);
                    mapped.cookieUp = glm::vec4(glm::normalize(glm::vec3(
                        connection.localToRemote * glm::vec4(
                            glm::vec3(data.cookieUp), 0.f))), 0.f);
                }
                variants.push_back({ mapped, stableKey + "/mapped" });
            }
        }
    }

    uint32_t RealtimeLightingPipeline::Select(
        const std::vector<LightSource>& sources,
        LightData* destination,
        uint32_t capacity,
        bool mapThroughSpatialVolumes,
        const Engine::Model::RealtimeShadowSettings* shadowSettings,
        Engine::Model::RealtimeShadowSelection* shadowSelection,
        const glm::vec3* importancePosition,
        std::array<std::string, 4>* cookieTextures,
        std::array<std::string, 4>* iesProfiles)
    {
        if (cookieTextures) cookieTextures->fill({});
        if (iesProfiles) iesProfiles->fill({});
        if (shadowSelection)
            *shadowSelection = {};
        if (!destination || capacity == 0)
            return 0;

        struct ShadowCandidate
        {
            uint32_t lightIndex = 0;
            float score = 0.f;
            std::string stableKey;
            glm::vec3 directionToLight{ 0.f, 1.f, 0.f };
            float depthBias = 0.f;
            float normalBias = 0.f;
            float strength = 0.f;
            float resolutionScale = 1.f;
            float filterScale = 1.f;
        };
        std::optional<ShadowCandidate> selectedShadow;
        struct Candidate
        {
            const LightSource* source = nullptr;
            const LightSource::Variant* variant = nullptr;
            float importance = 0.f;
        };
        // Per thread: the camera and shadow passes select at the same time.
        thread_local std::vector<Candidate> candidates;
        candidates.clear();
        const size_t chart = mapThroughSpatialVolumes ? 1u : 0u;
        const auto importanceScore = [&](const LightData& data, const LightSource& source)
        {
            const float radiance = std::max(0.f, data.colorIntensity.w) * source.colorMax;
            if (source.type == static_cast<int>(Engine::Components::Light::Type::Directional))
                return radiance * 1000000.f;
            if (!importancePosition || source.range <= 0.f)
                return radiance * std::max(0.f, source.range);
            const float distance = glm::distance(
                glm::vec3(data.positionRange), *importancePosition);
            const float normalized = std::clamp(
                1.f - distance / source.range, 0.f, 1.f);
            return radiance * normalized * normalized;
        };
        for (const LightSource& source : sources)
            for (const auto& variant : source.variants[chart])
                candidates.push_back({ &source, &variant, importanceScore(variant.data, source) });

        std::stable_sort(candidates.begin(), candidates.end(),
            [](const Candidate& left, const Candidate& right)
            {
                constexpr float epsilon = 0.000001f;
                if (std::abs(left.importance - right.importance) > epsilon)
                    return left.importance > right.importance;
                return left.variant->stableKey < right.variant->stableKey;
            });
        const uint32_t count = std::min(capacity,
            static_cast<uint32_t>(candidates.size()));
        const auto assignTexture = [](const std::string& path,
            std::array<std::string, 4>* table) -> float
        {
            if (path.empty() || !table) return 0.f;
            for (size_t index = 0; index < table->size(); ++index)
            {
                if ((*table)[index] == path) return static_cast<float>(index + 1u);
                if ((*table)[index].empty())
                { (*table)[index] = path; return static_cast<float>(index + 1u); }
            }
            return 0.f;
        };
        for (uint32_t index = 0; index < count; ++index)
        {
            const LightSource& light = *candidates[index].source;
            const LightSource::Variant& variant = *candidates[index].variant;
            destination[index] = variant.data;
            destination[index].photometry.x = assignTexture(
                light.cookieTexture, cookieTextures);
            destination[index].photometry.y = assignTexture(
                light.iesProfileTexture, iesProfiles);
            const bool directional = light.type ==
                static_cast<int>(Engine::Components::Light::Type::Directional);
            if (!directional || !light.castsShadows || !shadowSettings ||
                !shadowSettings->enabled ||
                shadowSettings->maximumShadowedLights == 0u || !shadowSelection)
                continue;
            ShadowCandidate shadowCandidate{};
            shadowCandidate.lightIndex = index;
            shadowCandidate.strength = std::clamp(light.shadowStrength, 0.f, 1.f);
            shadowCandidate.score = candidates[index].importance *
                shadowCandidate.strength;
            shadowCandidate.stableKey = variant.stableKey;
            shadowCandidate.directionToLight = glm::normalize(
                glm::vec3(variant.data.positionRange));
            shadowCandidate.depthBias = std::clamp(light.shadowDepthBias, 0.f, 0.05f);
            shadowCandidate.normalBias = std::clamp(light.shadowNormalBias, 0.f, 0.1f);
            shadowCandidate.resolutionScale = std::clamp(
                light.shadowResolutionScale, 0.0625f, 2.f);
            shadowCandidate.filterScale = std::clamp(light.shadowFilterScale, 0.f, 1.f);
            if (!selectedShadow || shadowCandidate.score > selectedShadow->score ||
                (shadowCandidate.score == selectedShadow->score &&
                    shadowCandidate.stableKey < selectedShadow->stableKey))
                selectedShadow = std::move(shadowCandidate);
        }

        if (selectedShadow && selectedShadow->lightIndex < count)
        {
            destination[selectedShadow->lightIndex].params.z = 0.f;
            destination[selectedShadow->lightIndex].params.w =
                selectedShadow->strength;
            shadowSelection->stableLightKey = selectedShadow->stableKey;
            shadowSelection->directionToLight =
                selectedShadow->directionToLight;
            shadowSelection->depthBias = selectedShadow->depthBias;
            shadowSelection->normalBias = selectedShadow->normalBias;
            shadowSelection->strength = selectedShadow->strength;
            shadowSelection->resolutionScale = selectedShadow->resolutionScale;
            shadowSelection->filterScale = selectedShadow->filterScale;
            shadowSelection->lightIndex = selectedShadow->lightIndex;
            shadowSelection->valid = true;
        }
        return count;
    }

    uint32_t RealtimeLightingPipeline::CollectLights(
        const Engine::Scene::Scene& scene,
        LightData* destination,
        uint32_t capacity,
        bool mapThroughSpatialVolumes,
        const Engine::Model::RealtimeShadowSettings* shadowSettings,
        Engine::Model::RealtimeShadowSelection* shadowSelection,
        const glm::vec3* importancePosition,
        std::array<std::string, 4>* cookieTextures,
        std::array<std::string, 4>* iesProfiles) const
    {
        // Owner thread only: the scratch list is the pipeline's own.
        Snapshot(scene, m_scratch->lights);
        return Select(m_scratch->lights, destination, capacity, mapThroughSpatialVolumes,
            shadowSettings, shadowSelection, importancePosition, cookieTextures, iesProfiles);
    }
}
