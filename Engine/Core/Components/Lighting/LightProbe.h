#pragma once

#include "Core/Components/Component.h"
#include "Core/Components/PropertyMacros.h"
#include <glm/glm.hpp>
#include <vector>

namespace Engine::Scene { class Scene; }

namespace Engine::Components
{
struct ProbeLightingSample
{
    glm::vec3 irradiance{0.f};
    glm::vec3 directionalIrradiance{0.f};
    glm::vec3 direction{0.f,1.f,0.f};
    bool valid=false;
};

// A manually positioned baked-light sample used by movable objects.
class LightProbe final : public Engine::Core::Component
{
public:
    LightProbe();

    glm::vec3 irradiance{0.f};
    glm::vec3 directionalIrradiance{0.f};
    glm::vec3 lightDirection{0.f,1.f,0.f};
    bool valid=false;

    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;
};

// A box-shaped regular grid of baked probes. Samples are stored in X-major,
// then Y, then Z order and trilinearly interpolated at runtime.
class LightProbeGroup final : public Engine::Core::Component
{
public:
    // Probe payload is CPU-side baked lighting data. Keep the estimate next to
    // the sampling API so editor diagnostics and bake budgets use the same
    // accounting (three RGB vectors per probe).
    static constexpr size_t BytesPerProbe() { return sizeof(glm::vec3) * 3u; }
    static constexpr size_t MaximumProbeCount() { return 32768u; }
    LightProbeGroup();

    PROPERTY(Inspector,EditAnywhere,Category="Probe Volume")
    glm::vec3 size{10.f,5.f,10.f};
    PROPERTY(Inspector,EditAnywhere,Category="Probe Volume")
    int countX=4;
    PROPERTY(Inspector,EditAnywhere,Category="Probe Volume")
    int countY=3;
    PROPERTY(Inspector,EditAnywhere,Category="Probe Volume")
    int countZ=4;

    std::vector<glm::vec3> irradiance;
    std::vector<glm::vec3> directionalIrradiance;
    std::vector<glm::vec3> lightDirections;
    bool valid=false;

    size_t SampleCount() const;
    size_t EstimatedStorageBytes() const { return SampleCount() * BytesPerProbe(); }
    glm::vec3 LocalSamplePosition(int x,int y,int z) const;
    void ResizeSamples();
    bool SampleAt(const glm::vec3& worldPosition,
        ProbeLightingSample& result) const;
    // SampleAt with the inverse world matrix given (a snapshot's).
    bool SampleAtLocal(const glm::mat4& worldToLocal, const glm::vec3& worldPosition,
        ProbeLightingSample& result) const;

    JsonValue Serialize() const override;
    void Deserialize(const JsonValue& value) override;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;
};

// The scene's probes as they were when a frame was prepared, so the renderer
// samples them per draw without walking the scene (plan A2). Groups keep the
// inverse of their world matrix; their sample arrays are read through the
// component (they change only when lighting is baked, on the owner thread).
struct LightProbeSnapshot
{
    struct Group
    {
        const LightProbeGroup* group=nullptr;
        glm::mat4 worldToLocal{1.f};
    };
    struct Point
    {
        glm::vec3 position{0.f};
        glm::vec3 irradiance{0.f}, directionalIrradiance{0.f}, direction{0.f,1.f,0.f};
    };
    std::vector<Group> groups;   // valid, enabled, invertible, in object order
    std::vector<Point> points;   // valid, enabled, in object order
    // Any valid enabled group or probe (the renderer's "sample probes at all").
    bool contributors=false;
    void Capture(const Engine::Scene::Scene& scene);
    ProbeLightingSample Sample(const glm::vec3& worldPosition) const;
};

ProbeLightingSample SampleLightProbes(const Engine::Scene::Scene& scene,
    const glm::vec3& worldPosition);
}
