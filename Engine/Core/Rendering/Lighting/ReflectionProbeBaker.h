#pragma once

#include "Core/Graphics/IGraphicsBuffer.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

namespace Engine::Components { class Camera; class ReflectionProbe; }
namespace Engine::Core { class Object; }
namespace Engine::Graphics { class IGraphicsContext; class IGraphicsProvider; }
namespace Engine::Scene { class Scene; }

namespace Engine::Rendering
{
// One copy of the main view's linear HDR colour (before post-processing) for
// the CPU. The owner thread arms it with the view it wants; the recording
// thread copies the first pass that shows that view.
struct SceneColorReadback
{
    enum class State { Idle, Armed, Recorded, Unsupported };
    std::atomic<State> state{ State::Idle };
    // Set before Armed.
    glm::vec3 eye{ 0.f }, forward{ 0.f, 0.f, 1.f };
    // Set before Recorded.
    glm::mat4 view{ 1.f }, projection{ 1.f };
    uint32_t width = 0, height = 0;
    std::unique_ptr<Engine::Graphics::IGraphicsBuffer> color, readback;
    uint64_t bytes = 0;

    // Recording thread, after the view's colour pass and outside any other
    // compute pass.
    void Record(Engine::Graphics::IGraphicsProvider* provider,
        Engine::Graphics::IGraphicsContext* context, const glm::mat4& passView,
        const glm::mat4& passProjection, uint32_t passWidth, uint32_t passHeight);
};

// Captures the scene's reflection probes with its own renderer: the game
// camera gives way to a 90-degree camera that looks along the six cube axes
// from each probe, and each view's colour is read back. Writes one
// equirectangular .hdr per probe and sets the probe's `cubemap`.
// The host ticks it once a frame on the scene's owner thread.
class ReflectionProbeBaker final
{
public:
    ReflectionProbeBaker();
    ~ReflectionProbeBaker();
    ReflectionProbeBaker(const ReflectionProbeBaker&) = delete;
    ReflectionProbeBaker& operator=(const ReflectionProbeBaker&) = delete;

    // Every enabled probe, into `directory` (created). False with Status()
    // set when there is nothing to bake.
    bool Start(Engine::Scene::Scene& scene, std::filesystem::path directory);
    void Tick();
    // Puts the game camera and the probes back. `sceneAlive` false when the
    // scene is already gone.
    void Cancel(bool sceneAlive = true);

    bool IsRunning() const { return m_scene != nullptr; }
    const Engine::Scene::Scene* GetScene() const { return m_scene; }
    float Progress() const;
    bool Succeeded() const { return m_succeeded; }
    const std::string& Status() const { return m_status; }

private:
    void AimCamera();
    void ReadFace();
    bool WriteProbe();
    void Finish(bool succeeded, std::string status);

    Engine::Scene::Scene* m_scene = nullptr;
    std::filesystem::path m_directory;
    std::vector<Engine::Components::ReflectionProbe*> m_probes;
    std::vector<std::string> m_files;
    size_t m_probe = 0;
    uint32_t m_face = 0, m_ticks = 0;
    uint32_t m_misfits = 0; // copies that did not cover their face
    std::chrono::steady_clock::time_point m_stepStart;
    uint32_t m_faceSize = 0;
    std::array<std::vector<glm::vec3>, 6> m_faces;
    std::unique_ptr<Engine::Core::Object> m_cameraObject;
    Engine::Components::Camera* m_camera = nullptr;
    bool m_succeeded = false;
    std::string m_status;
};
}
