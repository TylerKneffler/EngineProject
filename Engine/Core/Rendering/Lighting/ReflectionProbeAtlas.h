#pragma once

#include <cstddef>
#include <cstdint>
#include <future>
#include <memory>
#include <string>
#include <vector>

#include <glm/vec3.hpp>

namespace Engine::Scene { class Scene; }

namespace Engine::Rendering
{
class EnvironmentMap;

// The sky and the scene's reflection probes in one texture, bound where the
// sky's cubemap alone is bound otherwise, so a draw needs no probe selection:
// the shader (EvaluateProbeReflectionRadiance, ObjectBrdf.hlsli) finds the
// probes around each pixel. Every cube is a 3x2 block of faces, blocks
// stacked downwards (block 0 the sky); the last rows of mip 0 hold the
// probes' boxes. Built on a worker, swapped in when ready.
class ReflectionProbeAtlas final
{
public:
    // Probes shaded at once; past it the largest boxes are left out.
    static constexpr size_t MaximumProbes = 16;

    struct Probe
    {
        std::string cubemap;
        glm::vec3 center{ 0.f };
        glm::vec3 axes[3]{};       // unit, world space
        glm::vec3 halfSize{ 0.f }; // world metres along the axes
        glm::vec3 capture{ 0.f };
        float fadeDistance = 0.f, intensity = 1.f;
        bool boxProjection = true;
        uint32_t resolution = 128;
        bool operator==(const Probe& other) const;
        bool operator!=(const Probe& other) const { return !(*this == other); }
    };

    // Enabled probes with a cubemap, the smallest box first.
    static std::vector<Probe> Collect(const Engine::Scene::Scene& scene);

    // Owner thread, once a frame: the texture for the scene's probes over
    // `sky` (may be null: black), or null without probes or before the first
    // build is done.
    std::shared_ptr<EnvironmentMap> Update(const Engine::Scene::Scene& scene,
        const std::shared_ptr<EnvironmentMap>& sky);

    // Off while probes are captured: they must not reflect older probes.
    void SetEnabled(bool enabled) { m_enabled = enabled; }

    // The build itself (any thread); null when no cubemap can be read.
    static std::shared_ptr<EnvironmentMap> Build(std::vector<Probe> probes,
        const std::shared_ptr<EnvironmentMap>& sky);

private:
    bool m_enabled = true;
    std::vector<Probe> m_probes;                // of the newest build started
    std::shared_ptr<EnvironmentMap> m_sky;      // likewise
    uint64_t m_revision = 0;
    std::shared_ptr<EnvironmentMap> m_current;
    std::future<std::shared_ptr<EnvironmentMap>> m_build;
};
}
