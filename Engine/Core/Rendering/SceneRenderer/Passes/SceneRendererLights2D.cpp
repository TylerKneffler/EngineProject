#include "Core/Rendering/SceneRenderer/Passes/SceneRendererLights2D.h"
#include "Core/Components/Light2D/Light2D.h"
#include "Core/Components/Light2D/ShadowCaster2D.h"
#include "Core/Diagnostics/EngineLog.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Engine::Rendering
{
namespace
{
// The distance from `point` to the segment a-b.
float SegmentDistance(const glm::vec2& point, const glm::vec2& a, const glm::vec2& b)
{
    const glm::vec2 along = b - a;
    const float length = glm::dot(along, along);
    const float t = length > 0.f ? std::clamp(glm::dot(point - a, along) / length, 0.f, 1.f) : 0.f;
    return glm::length(point - (a + along * t));
}
}

void Light2DFrame::Snapshot(Engine::Scene::Scene& scene, Light2DFrame& frame)
{
    using Engine::Components::Light2D;
    using Engine::Components::ShadowCaster2D;
    frame.active = false;
    frame.ambient = glm::vec3(0.f);
    frame.lights.clear();
    frame.segments.clear();
    frame.casterIds.clear();
    frame.droppedLights = frame.droppedSegments = frame.casterCount = 0;

    std::vector<Light2D*> lights;
    for (auto* light : scene.GetComponents<Light2D>())
        if (light && light->Owner && light->Owner->IsEnabledInHierarchy())
            lights.push_back(light);
    if (lights.empty()) return;
    frame.active = true;

    // Every caster's outline once; each shadowing light gets its own copy of the segments it reaches.
    struct Caster { std::vector<glm::vec4> segments; uint32_t id; };
    std::vector<Caster> casters;
    for (auto* caster : scene.GetComponents<ShadowCaster2D>())
    {
        if (!caster || !caster->Owner || !caster->Owner->IsEnabledInHierarchy()) continue;
        Caster entry{ {}, static_cast<uint32_t>(casters.size() + 1) };
        caster->CollectSegments(entry.segments);
        if (!caster->selfShadows) frame.casterIds[caster->Owner] = entry.id;
        casters.push_back(std::move(entry));
    }
    frame.casterCount = static_cast<uint32_t>(casters.size());

    for (auto* light : lights)
    {
        const glm::vec3 color = light->color * std::max(light->intensity, 0.f);
        if (light->GetType() == Light2D::Type::Global) { frame.ambient += color; continue; }
        if (frame.lights.size() >= MaxLights) { ++frame.droppedLights; continue; }
        const glm::mat4 world = light->Owner->transform.GetWorldMatrix();
        const glm::vec2 position(world[3]);
        const float radius = std::max(light->radius, 0.001f);
        Engine::Model::LightData data{};
        data.positionRange = glm::vec4(position, 0.f, radius);
        data.colorIntensity = glm::vec4(light->color, std::max(light->intensity, 0.f));
        data.params = glm::vec4(std::max(light->falloff, 0.1f), std::clamp(light->innerRadius, 0.f, radius),
            light->castsShadows ? std::clamp(light->shadowStrength, 0.f, 1.f) : 0.f, std::max(light->height, 0.01f));
        glm::vec2 direction(world[0]);
        direction = glm::length(direction) > 1e-6f ? glm::normalize(direction) : glm::vec2(1.f, 0.f);
        const bool spot = light->GetType() == Light2D::Type::Spot;
        const float outer = std::clamp(light->angle, 0.f, 360.f) * 0.5f * 0.01745329f;
        const float inner = std::clamp(std::min(light->innerAngle, light->angle), 0.f, 360.f) * 0.5f * 0.01745329f;
        data.directionCone = glm::vec4(direction, spot ? std::cos(outer) : -2.f, spot ? std::cos(inner) : -2.f);
        const uint32_t first = static_cast<uint32_t>(frame.segments.size());
        if (light->castsShadows && light->shadowStrength > 0.f)
            for (const auto& caster : casters)
                for (const glm::vec4& segment : caster.segments)
                {
                    if (SegmentDistance(position, glm::vec2(segment.x, segment.y), glm::vec2(segment.z, segment.w)) > radius)
                        continue;
                    if (frame.segments.size() >= MaxSegments) { ++frame.droppedSegments; continue; }
                    Engine::Model::LightData entry{};
                    entry.positionRange = segment;
                    entry.colorIntensity = glm::vec4(static_cast<float>(caster.id), 0.f, 0.f, 0.f);
                    frame.segments.push_back(entry);
                }
        data.attenuation = glm::vec4(static_cast<float>(first),
            static_cast<float>(frame.segments.size() - first), 0.f, 0.f);
        frame.lights.push_back(data);
    }
    if (frame.droppedLights || frame.droppedSegments)
    {
        char text[256];
        std::snprintf(text, sizeof(text), "[Light2D] %u lights and %u shadow segments over the limits (%u lights, %u segments "
            "within the lights' radii): they are left out. Fewer or smaller lights, or simpler casters.",
            frame.droppedLights, frame.droppedSegments, MaxLights, MaxSegments);
        Engine::Core::EngineLogOnce(Engine::Core::EngineLogLevel::Warning,
            "light2d-limit:" + std::to_string(frame.droppedLights) + ":" + std::to_string(frame.droppedSegments), text);
    }
}

void Light2DFrame::Write(Engine::Model::LightData* lightBuffer) const
{
    if (!lightBuffer) return;
    Engine::Model::LightData header{};
    header.positionRange = glm::vec4(ambient, active ? 1.f : 0.f);
    header.colorIntensity = glm::vec4(static_cast<float>(lights.size()), static_cast<float>(segments.size()), 0.f, 0.f);
    lightBuffer[Base] = header;
    std::copy(lights.begin(), lights.end(), lightBuffer + Base + 1);
    std::copy(segments.begin(), segments.end(), lightBuffer + Base + 1 + MaxLights);
}

uint32_t Light2DFrame::CasterId(const Engine::Core::Object* object) const
{
    const auto found = casterIds.find(object);
    return found == casterIds.end() ? 0u : found->second;
}

std::string Light2DFrame::Describe() const
{
    char text[256];
    std::snprintf(text, sizeof(text), "%s, ambient %.3g,%.3g,%.3g, %zu point/spot lights, %zu shadow segments, %zu casters",
        active ? "lit" : "unlit (no Light2D)", ambient.x, ambient.y, ambient.z, lights.size(), segments.size(), static_cast<size_t>(casterCount));
    return text;
}
}
