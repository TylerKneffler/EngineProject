#pragma once

#include "Core/Model/LightingData.h"
#include <glm/glm.hpp>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace Engine::Core { class Object; }
namespace Engine::Scene { class Scene; }

namespace Engine::Rendering
{
// 2D lights (Light2D) and shadow outlines (ShadowCaster2D) for a frame, read on the owner thread when
// the frame is prepared. Recording writes them after the 3D lights in the light buffer (slot 6), in
// LightData entries Sprite.hlsl reads:
//   [Base]                      header: ambient rgb, w 1; colorIntensity.x lights, .y segments
//   [Base + 1 ...]              lights: positionRange (x, y, -, radius), colorIntensity (rgb, intensity),
//                               params (falloff, inner radius, shadow strength or 0, height),
//                               directionCone (dir x, y, cos outer half angle or -2, cos inner),
//                               attenuation (first segment, segment count)
//   [Base + 1 + MaxLights ...]  segments: positionRange (x0, y0, x1, y1), colorIntensity.x caster id
// A sprite's ObjectGPUData::textureFilter (Sprite.hlsl reservedLayout): y lit, z normal map, w its caster id (0 none).
struct Light2DFrame
{
    static constexpr uint32_t Base = Engine::Model::MaxRealtimeLights;
    static constexpr uint32_t MaxLights = 32;
    static constexpr uint32_t MaxSegments = 512;
    static constexpr uint32_t Entries = 1 + MaxLights + MaxSegments;

    bool active = false;   // the scene has a Light2D: lit sprites are lit
    glm::vec3 ambient{ 0.f };
    std::vector<Engine::Model::LightData> lights;
    std::vector<Engine::Model::LightData> segments;
    // A caster's id for its own sprite (not shadowed by itself unless selfShadows).
    std::unordered_map<const Engine::Core::Object*, uint32_t> casterIds;
    uint32_t droppedLights = 0, droppedSegments = 0, casterCount = 0;

    static void Snapshot(Engine::Scene::Scene& scene, Light2DFrame& frame);
    // The entries above, for the light buffer at Base.
    void Write(Engine::Model::LightData* lightBuffer) const;
    uint32_t CasterId(const Engine::Core::Object* object) const;
    std::string Describe() const;
};
}
