#include "Core/Rendering/Lod/DetailBudget.h"
#include "Core/Rendering/RenderSystem.h"
#include "Core/Rendering/SceneRenderer.h"
#include "Core/Runtime/Game.h"
#include "Core/Rendering/Lod/AutoQuality.h"
#include "Core/Rendering/Diagnostics/HardwareSimulation.h"
#include "Core/Rendering/Textures/MaterialCachePolicy.h"
#include "Core/Rendering/RenderingEffects.h"
#include "Game/Application/GameApplication.h"
#include "Core/Startup/WindowPlacementStore.h"

#include "Game/Startup/GameProjectStartup.h"
#include "Game/Startup/RendererStartup.h"
#include "Game/Benchmark/GameBenchmark.h"
#include "Core/ProjectLoader.h"
#include "Core/Window.h"
#include "Core/Startup/StartupSplash.h"
#include "Core/Graphics/IGraphicsContext.h"
#include "Core/Graphics/GraphicsCommandPacket.h"
#include "Core/Graphics/PostProcess.h"
#include "Core/Rendering/RenderJobs.h"
#include "Core/Renderers/RendererFactory.h"
#include "Core/Renderers/IGameRenderer.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Lighting/Light.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Particles/ParticleEmitter.h"
#include "Core/Components/UI/Canvas.h"
#include "Core/Components/UI/UIButton.h"
#include "Core/Components/UI/UIObject.h"
#include "Core/Components/UI/UIText.h"
#include "Core/Components/Path/SplineFollower.h"
#include "Core/Components/Path/SplinePath.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Physics/Physics.h"
#include "Core/Time/FramePacer.h"
#include "Core/Input/NativeInputSnapshot.h"
#include "Core/Rendering/RenderFramePlan.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <condition_variable>
#include <functional>
#include <future>
#include <chrono>
#include <deque>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include <vector>
#ifdef ENGINE_BUILTIN_ASSET_SCRIPTS
#include "Core/Assets/Scripts/Utilities/Rotate.h"
#include "Core/Assets/Scripts/Controllers/FirstPersonController.h"
#include "Core/Assets/Scripts/Controllers/PathCamera.h"
#include "Core/Assets/Scripts/Utilities/PerformanceOverlayView.h"
#include "Core/Assets/Scripts/Gameplay/MainMenuGameManager.h"
#include "Core/Assets/Scripts/Portals/PortalSplitAfterDelay.h"
#include "Core/Assets/Scripts/Physics/FoxRagdollBlend.h"
#include "Core/Serialization/SceneSerializer.h"
#include "Game/Application/PerformanceOverlay.h"
#include <DbgHelp.h>
#include <shellapi.h>
#pragma comment(lib, "Dbghelp.lib")
#endif

// Benchmark-only scene view render mode for the game camera (-1 = normal).
// The game camera's view mode for runs (renderMode, or the current renderModeCycle entry):
// written by the main loop, read by recording.
static std::atomic<int> g_benchmarkRenderMode{-1};


namespace
{
// Scene setting parallelShadowRecording; ENGINE_PARALLEL_SHADOW_RECORDING=0/1
// overrides it.
bool ParallelShadowRecording(const Engine::Scene::Scene& scene)
{
    static const char* overrideValue = std::getenv("ENGINE_PARALLEL_SHADOW_RECORDING");
    if (overrideValue && overrideValue[0]) return overrideValue[0] != '0';
    return scene.settings.parallelShadowRecording;
}
}

namespace Engine::Game
{
namespace
{
std::string CsvField(const std::string& value)
{
    std::string escaped = "\"";
    for (char character : value)
    {
        if (character == '"') escaped += '"';
        escaped += character;
    }
    escaped += '"';
    return escaped;
}

// Route viewer (benchmark route runs, window in the foreground): P pauses and
// resumes the walk, N steps one frame while paused, C captures the frame and
// the next ViewerCaptureFrames ones (pause_<frame>.ppm in the run folder),
// so a moment can be held and captured frame by frame (user, 2026-11-27).
std::atomic<uint64_t> g_viewerCaptureStart{UINT64_MAX}, g_viewerCaptureEnd{0};
constexpr uint64_t ViewerCaptureFrames = 10;

// Prefab review (--prefab): world bounds of an object's meshes and particle
// emitters, children included (as the editor's Focus frames an object);
// falls back to the objects' origins when nothing has mesh bounds.
struct ReviewBounds
{
    glm::vec3 minimum{0.f}, maximum{0.f};
    bool valid = false;
    void Include(const glm::vec3& point)
    {
        if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z)) return;
        minimum = valid ? glm::min(minimum, point) : point;
        maximum = valid ? glm::max(maximum, point) : point;
        valid = true;
    }
};

void IncludeReviewBounds(const Engine::Core::Object& object, ReviewBounds& meshes, ReviewBounds& origins)
{
    if (!object.enabled) return;
    const glm::mat4 world = object.transform.GetWorldMatrix();
    origins.Include(glm::vec3(world[3]));
    if (const auto* mesh = object.GetComponent<Engine::Components::Mesh>(); mesh && mesh->HasBounds())
    {
        const glm::vec3 low = mesh->GetBoundsMin(), high = mesh->GetBoundsMax();
        for (int corner = 0; corner < 8; ++corner)
            meshes.Include(glm::vec3(world * glm::vec4(corner & 1 ? high.x : low.x,
                corner & 2 ? high.y : low.y, corner & 4 ? high.z : low.z, 1.f)));
    }
    if (const auto* emitter = object.GetComponent<Engine::Components::ParticleEmitter>())
        if (const auto bounds = emitter->GetWorldBounds(world); bounds.valid)
        {
            meshes.Include(bounds.minimum);
            meshes.Include(bounds.maximum);
        }
    for (const Engine::Core::Object* child : object.Children)
        if (child) IncludeReviewBounds(*child, meshes, origins);
}

// Instantiates the prefab into the stage scene and aims the game camera at
// it so the whole bounding sphere fits the view from yaw / pitch degrees.
void SetUpPrefabReview(Engine::Scene::Scene& scene, const std::filesystem::path& prefab,
    float yawDegrees, float pitchDegrees, bool aimStageLights)
{
    auto* root = Engine::Serialization::SceneSerializer::InstantiatePrefab(
        scene, prefab.string(), scene.GetGraphicsProvider());
    if (!root) throw std::runtime_error("could not load prefab: " + prefab.string());
    auto* camera = scene.FindGameCamera();
    if (!camera || !camera->Owner)
        throw std::runtime_error("prefab review stage scene needs a game camera");
    // A stage camera that walks or follows a path would leave the framing.
    for (const auto& object : scene.GetObjects())
        if (auto* pathCamera = object ? object->GetComponent<PathCamera>() : nullptr)
            pathCamera->suspended = true;

    ReviewBounds meshes, origins;
    IncludeReviewBounds(*root, meshes, origins);
    const ReviewBounds& bounds = meshes.valid ? meshes : origins;
    const glm::vec3 center = bounds.valid ? (bounds.minimum + bounds.maximum) * .5f
        : root->transform.GetWorldPosition();
    const float radius = std::max(bounds.valid
        ? glm::length((bounds.maximum - bounds.minimum) * .5f) : 0.f, .25f);
    // Camera::fov is vertical; landscape windows are wider, so it bounds the fit.
    const float halfFov = glm::radians(std::clamp(camera->fov, 1.f, 179.f)) * .5f;
    const float distance = radius * 1.15f / std::sin(halfFov);
    const float yaw = glm::radians(yawDegrees), pitch = glm::radians(std::clamp(pitchDegrees, -89.f, 89.f));
    // Yaw 0 looks at the +Z face (imported props face +Z, e.g. ATM_Grey).
    const glm::vec3 direction(std::sin(yaw) * std::cos(pitch), std::sin(pitch),
        std::cos(yaw) * std::cos(pitch));

    camera->useTransformRotation = false;
    camera->Owner->transform.position = glm::dvec3(center + direction * distance);
    camera->Owner->transform.MarkDirty();
    camera->target = center;
    camera->up = glm::vec3(0.f, 1.f, 0.f);
    camera->nearPlane = std::clamp(distance - radius, .01f, 1.f) * .1f;
    camera->farPlane = std::max(camera->farPlane, (distance + radius) * 2.f);
    // Built-in stage: key light over the camera's shoulder (40 degrees to its
    // left, 50 up) so the faces in view are lit. A light shines along its
    // +Z; Transform rotation is Rz * Ry * Rx, so +Z = (sin y cos x, -sin x,
    // cos y cos x).
    if (aimStageLights)
    {
        const float lightYaw = yaw - glm::radians(40.f), lightPitch = glm::radians(50.f);
        const glm::vec3 ray = -glm::vec3(std::sin(lightYaw) * std::cos(lightPitch),
            std::sin(lightPitch), std::cos(lightYaw) * std::cos(lightPitch));
        for (const auto& object : scene.GetObjects())
            if (const auto* light = object ? object->GetComponent<Engine::Components::Light>() : nullptr)
                if (light->GetLightType() == Engine::Components::Light::Type::Directional)
                {
                    object->transform.rotation = glm::vec3(std::asin(-ray.y), std::atan2(ray.x, ray.z), 0.f);
                    object->transform.MarkDirty();
                }
    }
    std::printf("[PrefabReview] %s: bounds (%.2f %.2f %.2f)-(%.2f %.2f %.2f)%s, camera %.2f m away\n",
        prefab.filename().string().c_str(), bounds.minimum.x, bounds.minimum.y, bounds.minimum.z,
        bounds.maximum.x, bounds.maximum.y, bounds.maximum.z,
        meshes.valid ? "" : " (no mesh bounds: object origins)", distance);
}

// GameBenchmarkOptions::route: the SplinePath sampled every Step metres at
// constant speed, so a pose is a lookup (the scene belongs to the simulation
// worker once frames run).
struct BenchmarkRoute
{
    static constexpr float Step = .5f;
    std::vector<glm::dvec3> points;
    float lookAhead = 12.f;
    bool closed = false;   // a closed path: distances wrap, so a run may go round it again

    float Length() const { return points.size() > 1 ? Step * float(points.size() - 1) : 0.f; }
    // Past the end the last segment carries on, so the gaze never collapses
    // onto the eye there.
    glm::dvec3 At(float distance) const
    {
        if (points.size() < 2) return points.empty() ? glm::dvec3(0.0) : points.front();
        if (closed && Length() > 0.f) distance = std::fmod(std::max(distance, 0.f), Length());
        const float clamped = std::max(distance, 0.f);
        const size_t last = points.size() - 1;
        const size_t index = std::min(static_cast<size_t>(clamped / Step), last - 1);
        const double t = (double(clamped) - double(index) * Step) / Step;
        return points[index] + (points[index + 1] - points[index]) * t;
    }
    // Eye on the route; looking at the route lookAhead metres on, a little
    // below its eye height (about 3 degrees down at 12 m), so the gaze
    // follows the path's turns and slope as a walker's does.
    ::Engine::Components::Camera::Pose PoseAt(float distance) const
    {
        ::Engine::Components::Camera::Pose pose;
        if (!closed) distance = std::min(distance, Length());
        pose.eye = At(distance);
        pose.target = At(distance + lookAhead) - glm::dvec3(0.0, .05 * lookAhead, 0.0);
        return pose;
    }
};

std::optional<BenchmarkRoute> LoadBenchmarkRoute(const ::Engine::Scene::Scene& scene,
    const GameBenchmarkOptions& options)
{
    if (options.route.empty()) return std::nullopt;
    const auto* object = scene.FindObjectByName(options.route);
    const auto* path = object ? object->GetComponent<SplinePath>() : nullptr;
    if (!path || path->GetControlPointCount() < 2)
        throw std::runtime_error("route not found (needs an object with a SplinePath of two or more points): " +
            options.route);
    BenchmarkRoute route;
    route.lookAhead = std::max(options.routeLookAhead, 1.f);
    route.closed = path->closed;
    const float length = path->GetLength();
    const size_t count = std::max<size_t>(2, static_cast<size_t>(std::ceil(length / BenchmarkRoute::Step)) + 1);
    route.points.reserve(count);
    for (size_t i = 0; i < count; ++i)
        route.points.emplace_back(path->EvaluatePosition(
            std::min(1.f, float(i) * BenchmarkRoute::Step / std::max(length, 1.e-3f))));
    return route;
}

void RegisterGameComponents()
{
#ifdef ENGINE_BUILTIN_ASSET_SCRIPTS
    ::Engine::Serialization::RegisterComponentType<Rotate>("Rotate");
    ::Engine::Serialization::RegisterComponentType<FirstPersonController>("FirstPersonController");
    ::Engine::Serialization::RegisterComponentType<MainMenuGameManager>("MainMenuGameManager");
    ::Engine::Serialization::RegisterComponentType<PortalSplitAfterDelay>(
        "PortalSplitAfterDelay");
    ::Engine::Serialization::RegisterComponentType<FoxRagdollBlend>(
        "FoxRagdollBlend");
#endif
}

std::unique_ptr<::Engine::Renderers::IGameRenderer> CreateRenderer(
    const Engine::Model::ProjectSettings& settings,
    ::Engine::Core::Window& window, bool interactive)
{
    try
    {
        std::unique_ptr<::Engine::Renderers::IGameRenderer> renderer =
            ::Engine::Renderers::RendererFactory::CreateGameRenderer(settings);
        if (!renderer)
            throw std::runtime_error("The renderer factory returned no renderer.");
        renderer->SetVsync(settings.gameVsync);
        if (!renderer->Init(window.GetHWND(), window.GetWidth(), window.GetHeight()))
            throw std::runtime_error("Renderer initialization returned false.");
        return renderer;
    }
    catch (const std::exception& error)
    {
        if (!interactive) throw;
        const std::string message = "Failed to initialize the " +
            settings.gameRenderingAPI + " renderer.\n\n"
            "Please ensure it is installed, supported by your GPU, and that "
            "your graphics driver is current.\n\nDetails: " + error.what();
        MessageBoxA(window.GetHWND(), message.c_str(),
            "Renderer Initialization Error", MB_OK | MB_ICONERROR);
        return nullptr;
    }
}

// Flicker flag button (GameBenchmarkOptions::flagButton, or
// ENGINE_FLICKER_BUTTON=1 in normal play): bottom right, in logical units of
// a canvas matched to a 1920 wide reference, so one unit is clientWidth /
// 1920 pixels both ways. The window thread hit-tests the same rectangle.
constexpr float FlagCanvasWidth = 1920.f;
constexpr float FlagButtonWidth = 360.f, FlagButtonHeight = 56.f, FlagButtonMargin = 24.f;
inline bool FlagButtonHit(int x, int y, uint32_t clientWidth, uint32_t clientHeight)
{
    if (!clientWidth || !clientHeight) return false;
    const float scale = static_cast<float>(clientWidth) / FlagCanvasWidth;
    const float right = static_cast<float>(clientWidth) - FlagButtonMargin * scale;
    const float bottom = static_cast<float>(clientHeight) - FlagButtonMargin * scale;
    return x >= right - FlagButtonWidth * scale && x <= right &&
        y >= bottom - FlagButtonHeight * scale && y <= bottom;
}

// The scene owner records draw commands after the update. The graphics owner
// replays those value arguments without reading objects or components.
class SimulationLoop
{
public:
    struct TickResult
    {
        struct Timings
        {
            double simulationUpdateMs = 0.0;
            double updateHandoffWaitMs = 0.0;
            double scenePreparationMs = 0.0;
            double commandRecordingMs = 0.0;
            double packetPreparationMs = 0.0, shadowRecordingMs = 0.0;
            double cameraRecordingMs = 0.0, resourceRetentionMs = 0.0;
            double prepareHandoffWaitMs = 0.0;
            // Pipelined frame: waits for the recording thread (see
            // GameBenchmarkFrameSample).
            double frontHalfWaitMs = 0.0, fenceWaitMs = 0.0, harvestWaitMs = 0.0;
            // Stage busy/idle (todo.md B3): the simulation thread's two work
            // items whole (waits included), its wait for a recording slot (GPU
            // fence, BeginRecording), and the harvested recording's wall time
            // from launch to its end.
            double updateWorkMs = 0.0, prepareWorkMs = 0.0, recordingSlotWaitMs = 0.0;
            double recordingWallMs = 0.0;
            bool pipelined = false;   // recording ran on its own job
        } timings;
        std::chrono::steady_clock::time_point startedAt;
        ::Engine::Core::NativeInputSnapshot input;
        std::shared_ptr<const ::Engine::Scene::Scene::SceneSnapshot> snapshot;
        ::Engine::Scene::Scene::RetiredGraphicsResources retired;
        std::shared_ptr<const ::Engine::Graphics::GraphicsCommandPacket> computeCommands;
        std::shared_ptr<const ::Engine::Graphics::GraphicsCommandPacket> shadowCommands;
        std::shared_ptr<const ::Engine::Graphics::GraphicsCommandPacket> sceneCommands;
        // Screen-space UI, drawn on the presented image after post-processing.
        std::shared_ptr<const ::Engine::Graphics::GraphicsCommandPacket> overlayCommands;
        // Captured while recording sceneCommands; the render worker composes
        // on another thread, where the thread-local settings are not set.
        ::Engine::Graphics::PostProcessSettings postProcess;
        GameBenchmarkSceneSample benchmarkScene;
        double benchmarkCollectionMs = 0, intervalMs = 0, residencyWaitMs = 0;
        uint64_t benchmarkFrame = UINT64_MAX;
        bool flagged = false; // the flicker flag was pressed this frame
        int renderMode = -1;  // the view mode this frame was recorded with (runs)
        int tourStop = -1;    // the benchmark tour's stop (runs with a tour)
        std::string tourStopStarted; // its name on the stop's first counted frame
        // False: nothing recorded to show (the pipelined frame's first tick).
        bool hasFrame = true;
    };
    // pipelined (todo.md B1, project setting gamePipelinedFrame): frame N's
    // shadow and camera passes record on their own thread while frame N+1
    // updates; the window shows each frame one tick later. beginRecordingSlot
    // hands out the renderer's recording slot for the frame about to be
    // prepared (IGameRenderer::BeginRecording), called on the simulation
    // thread once the frame before it has recorded.
    SimulationLoop(::Engine::Scene::Scene& scene, bool collectBenchmark,
        bool pipelined = false, std::function<void()> beginRecordingSlot = {})
        : m_scene(scene), m_windowThread(std::this_thread::get_id()),
          m_collectBenchmark(collectBenchmark), m_pipelined(pipelined),
          m_beginRecordingSlot(std::move(beginRecordingSlot))
    {
        if (collectBenchmark) m_scene.SetUpdateProfilingEnabled(true);
        if (m_pipelined)
            m_scene.SetRenderReaderFence([this](const char* site, ::Engine::Scene::Scene::RenderReaderWait wait)
                { OnRenderReaderFence(site, wait); });
        m_worker = std::thread([this] { Run(); });
        m_scene.TransferOwnerTo(m_worker.get_id());
        {
            std::lock_guard lock(m_mutex);
            m_ready = true;
        }
        m_wake.notify_one();
    }

    ~SimulationLoop() { Stop(); }
    SimulationLoop(const SimulationLoop&) = delete;
    SimulationLoop& operator=(const SimulationLoop&) = delete;

    // renderWidth x renderHeight: the renderer's scene size (below the
    // client size with an internal render scale); views record with it.
    // cameraPose: placed on the game camera before the update (benchmark
    // routes); the scene belongs to the worker, so it is applied there.
    void BeginUpdate(float deltaTime,
        ::Engine::Core::NativeInputSnapshot input, uint32_t renderWidth, uint32_t renderHeight,
        std::optional<::Engine::Components::Camera::Pose> cameraPose = std::nullopt)
    {
        std::unique_lock lock(m_mutex);
        if (m_stopping || m_busy)
            throw std::logic_error("Simulation handoff already has a frame");
        m_deltaTime = deltaTime;
        m_cameraPose = cameraPose;
        m_frameStartedAt = std::chrono::steady_clock::now();
        m_timings = {};
        m_input = std::move(input);
        m_renderWidth = renderWidth ? renderWidth : m_input.clientWidth;
        m_renderHeight = renderHeight ? renderHeight : m_input.clientHeight;
        m_busy = true;
        m_work = Work::Update;
        m_wake.notify_one();
    }

    // Flicker flag overlay: shown when enabled, with this label. Window
    // thread, between frames (the worker is idle until BeginUpdate).
    // Window thread, before the first frame.
    void SetPerformanceOverlay(PerformanceOverlay* overlay) { m_performanceOverlay = overlay; }

    // Runs `edit` on the worker (the scene's owner) at the start of the next
    // update, before the scripts. Window thread.
    void QueueSceneEdit(std::function<void(::Engine::Scene::Scene&)> edit)
    {
        std::lock_guard lock(m_mutex);
        m_sceneEdits.push_back(std::move(edit));
    }

    void SetFlagOverlay(bool enabled, std::string label)
    {
        std::lock_guard lock(m_mutex);
        m_flagOverlay = enabled;
        m_flagLabel = std::move(label);
    }

    TickResult FinishFrame(bool renderFrame, uint32_t previousOcclusionCulled)
    {
        std::unique_lock lock(m_mutex);
        if (!m_busy)
            throw std::logic_error("Simulation update was not started");
        auto waitStart = std::chrono::steady_clock::now();
        m_wake.wait(lock, [this] { return m_updateCompleted; });
        m_timings.updateHandoffWaitMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - waitStart).count();
        m_updateCompleted = false;
        if (m_failure)
        {
            m_busy = false;
            auto failure = std::exchange(m_failure, nullptr);
            std::rethrow_exception(failure);
        }
        if (!renderFrame)
        {
            m_busy = false;
            TickResult result;
            result.timings = m_timings;
            result.startedAt = m_frameStartedAt;
            result.input = std::move(m_input);
            result.hasFrame = false;
            return result;
        }
        m_previousOcclusionCulled = previousOcclusionCulled;
        m_work = Work::Prepare;
        m_wake.notify_one();
        waitStart = std::chrono::steady_clock::now();
        m_wake.wait(lock, [this] { return m_completed; });
        m_timings.prepareHandoffWaitMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - waitStart).count();
        m_completed = false;
        m_busy = false;
        if (m_failure)
        {
            auto failure = std::exchange(m_failure, nullptr);
            std::rethrow_exception(failure);
        }
        TickResult result;
        result.timings = m_timings;
        result.startedAt = m_frameStartedAt;
        result.input = std::move(m_input);
        result.computeCommands = std::move(m_computeCommands);
        result.snapshot = std::move(m_snapshot);
        result.retired = std::move(m_retired);
        result.shadowCommands = std::move(m_shadowCommands);
        result.sceneCommands = std::move(m_sceneCommands);
        result.overlayCommands = std::move(m_overlayCommands);
        result.postProcess = m_postProcess;
        result.benchmarkScene = std::move(m_benchmarkScene);
        result.benchmarkCollectionMs = m_benchmarkCollectionMs;
        result.hasFrame = m_hasFrame;
        return result;
    }
    bool IsPipelined() const { return m_pipelined; }

    void Stop()
    {
        if (!m_worker.joinable()) return;
        {
            std::lock_guard lock(m_mutex);
            m_stopping = true;
        }
        m_wake.notify_one();
        m_worker.join();
    }

private:
    enum class Work { None, Update, Prepare };
    void Run()
    {
        std::unique_lock lock(m_mutex);
        m_wake.wait(lock, [this] { return m_ready; });
        while (true)
        {
            m_wake.wait(lock, [this]
            { return m_work != Work::None || m_stopping; });
            if (m_stopping) break;
            const Work work = std::exchange(m_work, Work::None);
            auto sceneEdits = work == Work::Update ? std::exchange(m_sceneEdits, {})
                : std::vector<std::function<void(::Engine::Scene::Scene&)>>{};
            lock.unlock();
            const auto workStart = std::chrono::steady_clock::now();
            std::exception_ptr failure;
            try
            {
                ::Engine::Core::SetCurrentNativeInputSnapshot(&m_input);
                if (work == Work::Update)
                {
                    // Pipelined: last tick's prepared frame starts recording;
                    // the update waits until its passes are past their front
                    // halves (they read the live scene), then runs beside the
                    // rest (they read the packet and mesh render states).
                    if (m_pendingFrame) LaunchRecording();
                    const auto updateStart = std::chrono::steady_clock::now();
                    ++m_frameCount;
                    // Script counters are per frame (the editor resets its own).
                    m_scene.GetCounters().Reset();
                    if (m_cameraPose)
                        if (auto* camera = m_scene.FindGameCamera())
                        {
                            camera->SetWorldPose(*m_cameraPose);
                            // A body (the explorer's) would write its own
                            // position back over the transform.
                            if (auto* body = camera->Owner->GetComponent<::Engine::Components::RigidBody>())
                            {
                                body->SetWorldPosition(glm::vec3(m_cameraPose->eye));
                                body->StopMotion();
                            }
                        }
                    for (auto& edit : sceneEdits) edit(m_scene);
                    if (auto* game = m_scene.GetGame())
                        game->Update(m_deltaTime);
                    if (m_flagOverlay) UpdateFlagOverlay();
                    if (m_performanceOverlay) m_performanceOverlay->Update(m_scene);
                    if (m_scene.GetGame()) m_scene.GetGame()->ProcessPendingSceneLoad();
                    m_timings.simulationUpdateMs = std::chrono::duration<double,
                        std::milli>(std::chrono::steady_clock::now() - updateStart).count();
                    m_timings.pipelined = m_pipelined;
                }
                else if (!m_pipelined)
                {
                    PreparedFrame frame = PrepareFrame();
                    RecordedFrame recorded;
                    RecordFrame(frame, recorded);
                    PublishRecorded(std::move(recorded));
                    m_retired = Engine::Rendering::RenderSystem::TakeRetiredGraphicsResources(m_scene);
                    m_hasFrame = true;
                }
                else
                {
                    // Pipelined: the frame recorded beside this update goes
                    // out now; this one is prepared (into the recording slot
                    // handed out here) and records beside the next update.
                    RecordedFrame recorded;
                    // B2a: the next frame is prepared beside the recording
                    // still running (both read only their own packets), then
                    // the recording is harvested. Not when the recording
                    // reads live scene state (portals, warp volumes) or with
                    // ENGINE_PREPARE_BESIDE_RECORDING=0 (A/B): harvest first.
                    static const bool prepareBesideRecording = [] {
                        const char* v = std::getenv("ENGINE_PREPARE_BESIDE_RECORDING"); return !(v && v[0] == '0'); }();
                    const bool prepareFirst = prepareBesideRecording && m_recording.valid() && m_recordingBesidePrepare;
                    // The scene snapshot that goes with the harvested frame
                    // (preparation publishes the next one).
                    auto recordedSnapshot = m_scene.GetPublishedSceneSnapshot();
                    const auto beginRecordingSlot = [this]
                    {
                        if (!m_beginRecordingSlot) return;
                        const auto slotStart = std::chrono::steady_clock::now();
                        m_beginRecordingSlot();
                        m_timings.recordingSlotWaitMs = std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - slotStart).count();
                    };
                    if (prepareFirst)
                    {
                        beginRecordingSlot();
                        m_pendingFrame = PrepareFrame();
                    }
                    const auto harvestStart = std::chrono::steady_clock::now();
                    const bool recordedFrame = HarvestRecording(recorded);
                    m_timings.harvestWaitMs = std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - harvestStart).count();
                    if (recordedFrame) PublishRecorded(std::move(recorded), std::move(recordedSnapshot));
                    if (!prepareFirst)
                    {
                        beginRecordingSlot();
                        m_pendingFrame = PrepareFrame();
                    }
                    // Retired after the recording: they go out with the frame
                    // recorded before their retirement, whose GPU work may
                    // still use them.
                    m_retired = Engine::Rendering::RenderSystem::TakeRetiredGraphicsResources(m_scene);
                    m_hasFrame = recordedFrame;
                    LogRenderReaderFences(false);
                }
            }
            catch (const std::exception& error)
            {
                // Rethrown on the window thread; said here too, as teardown may not get to it.
                std::fprintf(stderr, "[Game] simulation frame failed: %s\n", error.what());
                failure = std::current_exception();
            }
            catch (...) { failure = std::current_exception(); }
            ::Engine::Core::SetCurrentNativeInputSnapshot(nullptr);
            const double workMs = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - workStart).count();
            lock.lock();
            (work == Work::Update ? m_timings.updateWorkMs : m_timings.prepareWorkMs) = workMs;
            m_failure = failure;
            if (work == Work::Update) m_updateCompleted = true;
            else m_completed = true;
            m_wake.notify_one();
        }
        lock.unlock();
        if (m_recording.valid()) { m_recording.wait(); m_recording = {}; }
        // A prepared frame nobody recorded: its early occlusion build reads
        // the packet's items.
        if (m_pendingFrame)
        {
            if (m_pendingFrame->drawPacket)
                Engine::Rendering::RenderSystem::For(m_scene).EndNativePacketRecording(*m_pendingFrame->drawPacket);
            m_pendingFrame.reset();
        }
        LogRenderReaderFences(true);
        m_scene.SetRenderReaderFence({});
        m_scene.FenceBackgroundWork();
        m_scene.TransferOwnerTo(m_windowThread);
    }

    // Pipelined frame: both passes' front halves (Render phase 6, see
    // SceneRenderer::t_frontHalfSignal), or the recording's end.
    struct FrontHalfLatch
    {
        std::mutex mutex;
        std::condition_variable done;
        int remaining = 2;   // the shadow pass and the camera pass
        bool released = false;
        std::function<void()> arrive = [this]
        {
            std::lock_guard lock(mutex);
            if (--remaining <= 0 && !released) { released = true; done.notify_all(); }
        };
        void Release()
        {
            std::lock_guard lock(mutex);
            if (!released) { released = true; done.notify_all(); }
        }
        void Wait()
        {
            std::unique_lock lock(mutex);
            done.wait(lock, [this] { return released; });
        }
    };
    // A prepared frame: everything its recording needs, copied, so the next
    // update may replace the input and sizes meanwhile.
    struct PreparedFrame
    {
        decltype(std::declval<Engine::Rendering::SceneRenderer&>().TakeNativeRenderPacket()) drawPacket;
        std::shared_ptr<::Engine::Graphics::GraphicsCommandPacket> compute, shadow, scene, overlay;
        ::Engine::Core::NativeInputSnapshot input;
        uint32_t renderWidth = 0, renderHeight = 0, previousOcclusionCulled = 0;
        // Captured on the owner thread (no FindGameCamera while recording).
        ::Engine::Components::Camera* gameCamera = nullptr;
        bool uiOverlay = false;
        // The UI overlay's draw list (todo.md A3), built in PrepareFrame;
        // recording replays it into `overlay`.
        std::shared_ptr<const ::Engine::UI::UIDrawList> ui;
        std::chrono::steady_clock::time_point packetPrepared;
        double packetPreparationMs = 0;
        std::shared_ptr<FrontHalfLatch> frontHalf;   // pipelined recording only
    };
    struct RecordedFrame
    {
        std::shared_ptr<::Engine::Graphics::GraphicsCommandPacket> compute, shadow, scene, overlay;
        ::Engine::Graphics::PostProcessSettings postProcess;
        TickResult::Timings timings;
    };
    // Owner thread: the camera-independent scene walk, the frame's packets
    // and what recording needs from the live scene (the game camera, the UI
    // overlay's draw list).
    PreparedFrame PrepareFrame()
    {
        PreparedFrame frame;
        const auto prepareStart = std::chrono::steady_clock::now();
        // Update already publishes the simulation snapshot. Native
        // rendering consumes its own owned draw packet, so avoid
        // two more full-scene snapshot scans during preparation.
        Engine::Rendering::RenderSystem::For(m_scene).PrepareRenderFrame(false);
        const auto recordStart = std::chrono::steady_clock::now();
        m_timings.scenePreparationMs = std::chrono::duration<double,
            std::milli>(recordStart - prepareStart).count();
        // The game camera, and the UI drawn over it as a draw list (layout,
        // button interaction, text runs): preparation, before the read audit.
        if (m_input.clientWidth && m_input.clientHeight)
            frame.gameCamera = m_scene.FindGameCamera();
        if (frame.gameCamera)
        {
            auto& renderSystem = Engine::Rendering::RenderSystem::For(m_scene);
            // UI goes on the presented image after post-processing (no TAA /
            // FXAA / bloom / upscale on text), when the renderer has the
            // pipelines.
            frame.uiOverlay = renderSystem.SupportsUiOverlay();
            if (frame.uiOverlay)
                frame.ui = renderSystem.PrepareUiOverlay(m_input.clientWidth, m_input.clientHeight);
        }
        // Recording read audit (todo.md "Performance: the frame as a pipeline"): scene reads from here
        // to the end of recording are listed (RecordFrame ends it). Pipelined,
        // the window also holds the next update's reads: audit serial runs.
        ::Engine::Scene::SceneReadAudit::Begin();
        try
        {
            frame.drawPacket = Engine::Rendering::RenderSystem::For(m_scene).TakeNativeRenderPacket();
            frame.compute = AcquireCommands(0);
            frame.shadow = AcquireCommands(1);
            frame.scene = AcquireCommands(2);
            frame.overlay = AcquireCommands(3);
            Engine::Rendering::RenderSystem::For(m_scene).RecordGpuParticleSimulation(frame.compute.get());
            frame.packetPrepared = std::chrono::steady_clock::now();
            frame.packetPreparationMs = std::chrono::duration<double,
                std::milli>(frame.packetPrepared - recordStart).count();
            frame.input = m_input;
            frame.renderWidth = m_renderWidth;
            frame.renderHeight = m_renderHeight;
            frame.previousOcclusionCulled = m_previousOcclusionCulled;
            if (frame.gameCamera)
            {
                auto& renderSystem = Engine::Rendering::RenderSystem::For(m_scene);
                // LOD and texture detail follow the output size
                // when the renderer upscales.
                renderSystem.SetDetailResolutionScale(
                    m_renderHeight ? static_cast<float>(m_input.clientHeight) /
                        static_cast<float>(m_renderHeight) : 1.f);
                renderSystem.SetUiDrawnAsOverlay(frame.uiOverlay);
            }
        }
        catch (...) { ::Engine::Scene::SceneReadAudit::End(); throw; }
        return frame;
    }
    // The shadow and camera passes into the frame's packets: on the owner,
    // or (pipelined) on the recording thread while the next update runs.
    void RecordFrame(PreparedFrame& frame, RecordedFrame& out)
    {
        struct EndReadAudit { ~EndReadAudit() { ::Engine::Scene::SceneReadAudit::End(); } } endReadAudit;
        out.timings.packetPreparationMs = frame.packetPreparationMs;
        if (auto* gameCamera = frame.gameCamera)
        {
            const float aspect = static_cast<float>(frame.input.clientWidth) /
                static_cast<float>(frame.input.clientHeight);
            auto& renderSystem = Engine::Rendering::RenderSystem::For(m_scene);
            // Pipelined: each pass tells the waiting update when its front
            // half is done (SceneRenderer::t_frontHalfSignal).
            auto* frontHalf = frame.frontHalf ? &frame.frontHalf->arrive : nullptr;
            const auto renderShadow = [&] {
                Engine::Rendering::SceneRenderer::t_frontHalfSignal = frontHalf;
                renderSystem.Render(frame.shadow.get(), aspect,
                    gameCamera, false, frame.renderWidth,
                    frame.renderHeight, true, frame.drawPacket.get());
            };
            const auto renderCamera = [&] {
                Engine::Rendering::SceneRenderer::t_frontHalfSignal = frontHalf;
                renderSystem.Render(frame.scene.get(), aspect,
                    gameCamera, false, frame.renderWidth,
                    frame.renderHeight, false,
                    frame.drawPacket.get(), -1, g_benchmarkRenderMode.load(std::memory_order_relaxed));
            };
            if (ParallelShadowRecording(m_scene))
            {
                // The shadow pass records on a worker; the
                // camera pass starts once it has prepared its
                // cascades (.md/parallel_recording.md).
                std::promise<void> prepared;
                auto preparedFuture = prepared.get_future();
                double shadowMs = 0.0;
                auto shadowJob = std::async(std::launch::async, [&] {
                    Engine::Scene::Scene::ReadDelegate delegate(m_scene);
                    std::function<void()> signal = [&] { prepared.set_value(); };
                    Engine::Rendering::SceneRenderer::t_shadowPreparedSignal = &signal;
                    struct ClearSignal { ~ClearSignal() {
                        Engine::Rendering::SceneRenderer::t_shadowPreparedSignal = nullptr; } } clear;
                    const auto start = std::chrono::steady_clock::now();
                    renderShadow();
                    shadowMs = std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - start).count();
                });
                preparedFuture.wait();
                const auto split = std::chrono::steady_clock::now();
                // A shadow pass that failed before the split
                // throws here, before the camera records; one that
                // already finished leaves the camera on its own
                // (it used to skip the camera pass: blank frames in
                // small scenes and the odd bench run).
                if (shadowJob.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
                {
                    shadowJob.get();
                    renderCamera();
                }
                else
                {
                    struct ShareBuffers {
                        ShareBuffers() { Engine::Rendering::SceneRenderer::t_shareRenderPassBuffers = true; }
                        ~ShareBuffers() { Engine::Rendering::SceneRenderer::t_shareRenderPassBuffers = false; }
                    };
                    try { ShareBuffers share; renderCamera(); }
                    catch (...) { shadowJob.wait(); throw; }
                    shadowJob.get();
                }
                out.postProcess = ::Engine::Graphics::GetPostProcessSettings();
                const auto end = std::chrono::steady_clock::now();
                // Shadow: the worker's whole pass; camera:
                // the main thread from the split on.
                out.timings.shadowRecordingMs = shadowMs;
                out.timings.cameraRecordingMs = std::chrono::duration<double,
                    std::milli>(end - split).count();
            }
            else
            {
                const auto shadowStart = std::chrono::steady_clock::now();
                renderShadow();
                const auto shadowRecorded = std::chrono::steady_clock::now();
                // Serial: from the packet (as before); pipelined: the pass.
                out.timings.shadowRecordingMs = std::chrono::duration<double,
                    std::milli>(shadowRecorded - (frame.frontHalf ? shadowStart : frame.packetPrepared)).count();
                renderCamera();
                out.postProcess = ::Engine::Graphics::GetPostProcessSettings();
                out.timings.cameraRecordingMs = std::chrono::duration<double,
                    std::milli>(std::chrono::steady_clock::now() - shadowRecorded).count();
            }
            // The UI over the presented image: its draw list from PrepareFrame,
            // replayed here without reading the scene (todo.md A3).
            if (frame.uiOverlay)
                renderSystem.RecordUiOverlay(frame.overlay.get(),
                    frame.input.clientWidth, frame.input.clientHeight, frame.ui.get());
        }
        if (frame.frontHalf) frame.frontHalf->Release();
        if (frame.drawPacket)
            Engine::Rendering::RenderSystem::For(m_scene).EndNativePacketRecording(*frame.drawPacket);
        if (frame.frontHalf)
            Engine::Rendering::RenderSystem::For(m_scene).VerifyPacketInstanceData(*frame.drawPacket);
        const auto retainStart = std::chrono::steady_clock::now();
        Engine::Rendering::RenderSystem::For(m_scene).RetainNativePacketMeshBuffers(*frame.drawPacket,
            *frame.shadow);
        Engine::Rendering::RenderSystem::For(m_scene).SetLastNativeOcclusionCulledCount(
            frame.previousOcclusionCulled);
        const auto end = std::chrono::steady_clock::now();
        out.timings.resourceRetentionMs = std::chrono::duration<double, std::milli>(end - retainStart).count();
        if (frame.frontHalf)
            out.timings.recordingWallMs = std::chrono::duration<double, std::milli>(end - m_recordingStarted).count();
        // Serial: from the end of preparation; pipelined: packet preparation
        // plus this recording.
        out.timings.commandRecordingMs = frame.frontHalf
            ? frame.packetPreparationMs + std::chrono::duration<double, std::milli>(end - m_recordingStarted).count()
            : std::chrono::duration<double, std::milli>(end - frame.packetPrepared).count() + frame.packetPreparationMs;
        out.compute = std::move(frame.compute);
        out.shadow = std::move(frame.shadow);
        out.scene = std::move(frame.scene);
        out.overlay = frame.overlay->IsEmpty() ? nullptr : std::move(frame.overlay);
        frame.drawPacket.reset();
    }
    // Owner thread, after a recording: the frame's results for FinishFrame.
    void PublishRecorded(RecordedFrame recorded,
        std::shared_ptr<const ::Engine::Scene::Scene::SceneSnapshot> snapshot = nullptr)
    {
        m_timings.packetPreparationMs = recorded.timings.packetPreparationMs;
        m_timings.shadowRecordingMs = recorded.timings.shadowRecordingMs;
        m_timings.cameraRecordingMs = recorded.timings.cameraRecordingMs;
        m_timings.resourceRetentionMs = recorded.timings.resourceRetentionMs;
        m_timings.recordingWallMs = recorded.timings.recordingWallMs;
        m_timings.commandRecordingMs = recorded.timings.commandRecordingMs;
        m_postProcess = recorded.postProcess;
        if (m_collectBenchmark)
        {
            const auto collectionStart = std::chrono::steady_clock::now();
            m_benchmarkScene = GameBenchmark::CollectScene(m_scene);
            m_benchmarkCollectionMs = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - collectionStart).count();
        }
        m_snapshot = snapshot ? std::move(snapshot) : m_scene.GetPublishedSceneSnapshot();
        m_computeCommands = std::move(recorded.compute);
        m_shadowCommands = std::move(recorded.shadow);
        m_sceneCommands = std::move(recorded.scene);
        m_overlayCommands = std::move(recorded.overlay);
    }
    // Pipelined: the prepared frame records on its own thread (scene reads
    // through a read delegate) and the update waits only for its front
    // halves; changes recording could still see wait for the rest
    // (Scene::FenceRenderReaders).
    void LaunchRecording()
    {
        const auto launchStart = std::chrono::steady_clock::now();
        auto frame = std::make_shared<PreparedFrame>(std::move(*m_pendingFrame));
        m_pendingFrame.reset();
        // Late latch (todo.md B4, user decision 2026-12-06): this tick's input
        // (m_input, current here) turns the frame's camera as the update below
        // will, so mouse look reaches the image without the pipeline's extra
        // frame. Before recording starts and before the update changes anything.
        if (frame->gameCamera && frame->drawPacket)
            Engine::Rendering::RenderSystem::For(m_scene).LateLatchCamera(
                *frame->drawPacket, *frame->gameCamera);
        auto latch = std::make_shared<FrontHalfLatch>();
        frame->frontHalf = latch;
        m_recordingBesidePrepare = frame->drawPacket &&
            Engine::Rendering::RenderSystem::For(m_scene).RecordsBesidePreparation(*frame->drawPacket);
        m_recorded = std::make_shared<RecordedFrame>();
        m_recordingStarted = launchStart;
        m_recording = std::async(std::launch::async, [this, frame, latch, out = m_recorded] {
            struct Release { FrontHalfLatch& latch; ~Release() { latch.Release(); } } release{*latch};
            Engine::Scene::Scene::ReadDelegate delegate(m_scene);
            ::Engine::Core::SetCurrentNativeInputSnapshot(&frame->input);
            struct ClearInput { ~ClearInput() { ::Engine::Core::SetCurrentNativeInputSnapshot(nullptr); } } clearInput;
            RecordFrame(*frame, *out);
        });
        // B2b: the front half reads only the packet too, so the update need
        // not wait for it (still waits with portals or warp volumes).
        if (!frame->drawPacket ||
            !Engine::Rendering::RenderSystem::For(m_scene).RecordsWithoutFrontHalfWait(*frame->drawPacket))
            latch->Wait();
        m_timings.frontHalfWaitMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - launchStart).count();
    }
    bool RecordingInFlight() const
    {
        return m_recording.valid() &&
            m_recording.wait_for(std::chrono::seconds(0)) != std::future_status::ready;
    }
    bool HarvestRecording(RecordedFrame& recorded)
    {
        if (!m_recording.valid()) return false;
        m_recording.get();   // rethrows a recording failure
        recorded = std::move(*m_recorded);
        m_recorded.reset();
        return true;
    }
    // Scene::FenceRenderReaders / ProbeRenderReaders on the owner thread.
    // ENGINE_PIPELINE_FENCE_LOG=1 counts, per site, the calls, those made
    // while a recording was in flight (the fence waited there, or a probe
    // would have) and the time waited; printed every 600 frames and at exit.
    // LiveReaders waits only when the recording in flight reads the live
    // scene (not m_recordingBesidePrepare); ENGINE_LIVE_READER_FENCE=all
    // waits as for All (A/B runs).
    void OnRenderReaderFence(const char* site, ::Engine::Scene::Scene::RenderReaderWait mode)
    {
        using Wait = ::Engine::Scene::Scene::RenderReaderWait;
        const bool inFlight = RecordingInFlight();
        static const bool log = [] {
            const char* value = std::getenv("ENGINE_PIPELINE_FENCE_LOG");
            return value && value[0] == '1'; }();
        static const bool liveAsAll = [] {
            const char* value = std::getenv("ENGINE_LIVE_READER_FENCE");
            return value && std::string(value) == "all"; }();
        const bool wait = mode == Wait::All ||
            (mode == Wait::LiveReaders && (liveAsAll || !m_recordingBesidePrepare));
        double waitedMs = 0.0;
        if (wait && inFlight)
        {
            const auto start = std::chrono::steady_clock::now();
            m_recording.wait();
            waitedMs = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - start).count();
            m_timings.fenceWaitMs += waitedMs;
        }
        if (!log) return;
        auto& entry = m_fenceLog[std::string(site) + (wait ? "" : mode == Wait::Probe ? " (probe)" : " (packet: no wait)")];
        ++entry.calls;
        if (inFlight) { ++entry.inFlight; entry.waitedMs += waitedMs; }
    }
    void LogRenderReaderFences(bool final)
    {
        if (m_fenceLog.empty() || (!final && m_frameCount % 600)) return;
        std::printf("[PipelineFence] %llu frames%s\n", static_cast<unsigned long long>(m_frameCount),
            final ? " (exit)" : "");
        for (const auto& [site, entry] : m_fenceLog)
            std::printf("[PipelineFence]   %-48s calls %8llu  recording in flight %8llu  waited %9.1f ms\n",
                site.c_str(), static_cast<unsigned long long>(entry.calls),
                static_cast<unsigned long long>(entry.inFlight), entry.waitedMs);
        std::fflush(stdout);
    }
    struct FenceLogEntry { uint64_t calls = 0, inFlight = 0; double waitedMs = 0.0; };
    std::map<std::string, FenceLogEntry> m_fenceLog;
    uint64_t m_frameCount = 0;
    std::optional<PreparedFrame> m_pendingFrame;
    std::shared_ptr<RecordedFrame> m_recorded;
    std::future<void> m_recording;
    // The recording in flight reads only its packet: the next frame may be
    // prepared beside it (RecordsWithoutFrontHalfWait's conditions).
    bool m_recordingBesidePrepare = false;
    std::chrono::steady_clock::time_point m_recordingStarted;
    bool m_hasFrame = true;


    ::Engine::Scene::Scene& m_scene;
    const std::thread::id m_windowThread;
    std::vector<std::function<void(::Engine::Scene::Scene&)>> m_sceneEdits;
    const bool m_collectBenchmark;
    const bool m_pipelined;
    const std::function<void()> m_beginRecordingSlot;
    GameBenchmarkSceneSample m_benchmarkScene;
    double m_benchmarkCollectionMs = 0;
    std::mutex m_mutex;
    std::condition_variable m_wake;
    ::Engine::Core::NativeInputSnapshot m_input;
    std::optional<::Engine::Components::Camera::Pose> m_cameraPose;
    bool m_flagOverlay = false;
    std::string m_flagLabel;
    PerformanceOverlay* m_performanceOverlay = nullptr;
    ::Engine::Scene::Scene::ObjectId m_flagButtonId{};
    // The flag button: created in the running scene the first time (and again
    // after a scene load removed it), its label refreshed each frame.
    void UpdateFlagOverlay()
    {
        using namespace ::Engine::Components;
        auto* button = m_flagButtonId ? m_scene.FindObjectById(m_flagButtonId) : nullptr;
        if (!button)
        {
            auto* root = m_scene.AddObject("Flicker flag overlay");
            root->runtimeOnly = true;
            auto* canvas = root->AddComponent<Canvas>();
            canvas->referenceResolution = { FlagCanvasWidth, 1080.f, 0.f };
            canvas->scaleMode = "ScaleWithScreen";
            canvas->matchWidthOrHeight = 1.f;
            canvas->sortingOrder = 1000;
            auto* rootRect = root->AddComponent<UIObject>();
            rootRect->anchorMin = { 0.f, 0.f, 0.f };
            rootRect->anchorMax = { 1.f, 1.f, 0.f };
            rootRect->pivot = { 0.f, 0.f, 0.f };
            rootRect->sizeDelta = { 0.f, 0.f, 0.f };
            button = m_scene.AddObject("Flag flicker button");
            button->runtimeOnly = true;
            m_scene.SetParentLocal(button, root);
            auto* rect = button->AddComponent<UIObject>();
            rect->anchorMin = rect->anchorMax = { 1.f, 1.f, 0.f };
            rect->pivot = { 1.f, 1.f, 0.f };
            rect->anchoredPosition = { -FlagButtonMargin, -FlagButtonMargin, 0.f };
            rect->sizeDelta = { FlagButtonWidth, FlagButtonHeight, 0.f };
            rect->zOrder = 10;
            auto* look = button->AddComponent<UIButton>();
            look->normalColor = { 0.45f, 0.12f, 0.12f };
            look->hoverColor = { 0.60f, 0.18f, 0.18f };
            look->pressedColor = { 0.30f, 0.08f, 0.08f };
            look->alpha = 0.85f;
            auto* text = button->AddComponent<UIText>();
            text->fontSize = 26.f;
            text->horizontalAlignment = "Center";
            text->verticalAlignment = "Center";
            text->overflow = "Visible";
            text->color = { 1.f, 0.95f, 0.9f };
            m_flagButtonId = m_scene.GetObjectId(button);
        }
        if (auto* text = button->GetComponent<UIText>(); text && text->text != m_flagLabel)
            text->text = m_flagLabel;
    }
    uint32_t m_renderWidth = 0, m_renderHeight = 0;
    std::shared_ptr<const ::Engine::Scene::Scene::SceneSnapshot> m_snapshot;
    ::Engine::Scene::Scene::RetiredGraphicsResources m_retired;
    // RenderLoop retains submitted packets through GPU completion. An idle
    // pool entry is therefore safe only when this is its sole remaining owner.
    std::shared_ptr<::Engine::Graphics::GraphicsCommandPacket> AcquireCommands(size_t stream)
    {
        using Commands = ::Engine::Graphics::GraphicsCommandPacket;
        static const bool reuse = [] {
            char value[8]{};
            return GetEnvironmentVariableA("ENGINE_REUSE_GAME_COMMANDS", value, sizeof(value)) == 0 || value[0] != '0';
        }();
        if (!reuse) return std::make_shared<Commands>();
        return m_commandPools[stream].Acquire();
    }
    std::array<::Engine::Graphics::GraphicsCommandPacketPool, 4> m_commandPools;
    std::shared_ptr<const ::Engine::Graphics::GraphicsCommandPacket> m_computeCommands;
    std::shared_ptr<const ::Engine::Graphics::GraphicsCommandPacket> m_shadowCommands;
    std::shared_ptr<const ::Engine::Graphics::GraphicsCommandPacket> m_sceneCommands;
    std::shared_ptr<const ::Engine::Graphics::GraphicsCommandPacket> m_overlayCommands;
    ::Engine::Graphics::PostProcessSettings m_postProcess;
    std::exception_ptr m_failure;
    float m_deltaTime = 0.f;
    std::chrono::steady_clock::time_point m_frameStartedAt;
    TickResult::Timings m_timings;
    uint32_t m_previousOcclusionCulled = 0;
    bool m_ready = false;
    bool m_busy = false;
    Work m_work = Work::None;
    bool m_updateCompleted = false;
    bool m_completed = false;
    bool m_stopping = false;
    std::thread m_worker;
};

// Graphics calls have one owner. The render worker only replays commands and
// retains their resource references through the submitted frame fence.
class RenderLoop
{
public:
    RenderLoop(::Engine::Renderers::IGameRenderer& renderer, std::string scenePath,
        GameBenchmark* gameBenchmark, const GameBenchmarkOptions* benchmarkOptions)
        : m_renderer(renderer), m_scenePath(std::move(scenePath)),
          m_gameBenchmark(gameBenchmark), m_benchmarkOptions(benchmarkOptions)
    {
        char workerFlag[2]{};
        m_workerRecordingEnabled = GetEnvironmentVariableA(
            "ENGINE_WORKER_COMMAND_RECORDING", workerFlag, sizeof(workerFlag)) == 1 &&
            workerFlag[0] == '1';
        m_renderer.SetWorkerRecordingEnabled(
            m_workerRecordingEnabled && m_renderer.SupportsWorkerCommands());
        // Pipelined recording: the next frame records while this one replays
        // (Vulkan and DX12; the frame was replay + recording back to back,
        // ~10 + 20 ms in the city, 2026-12-05). ENGINE_PIPELINED_RECORDING=0:
        // in turn (A/B).
        char pipelinedFlag[2]{};
        const bool pipelinedOff = GetEnvironmentVariableA(
            "ENGINE_PIPELINED_RECORDING", pipelinedFlag, sizeof(pipelinedFlag)) == 1 &&
            pipelinedFlag[0] == '0';
        m_pipelinedRecording = !pipelinedOff && m_renderer.SupportsPipelinedRecording();
        wchar_t path[32768]{};
        const DWORD length = GetEnvironmentVariableW(
            L"ENGINE_COMMAND_RECORD_BENCHMARK", path, 32768);
        if (length && length < 32768)
        {
            m_benchmark.open(std::filesystem::path(path), std::ios::trunc);
            if (m_benchmark)
                m_benchmark << "frame,worker,shadow_ms,frame_ms,latency_ms,backend,scene,gpu,width,height,"
                    "simulation_update_ms,update_handoff_wait_ms,scene_prepare_ms,command_record_ms,"
                    "prepare_handoff_wait_ms,particle_replay_ms,worker_record_ms,shadow_replay_ms,clear_ms,scene_replay_ms,end_frame_ms,queue_submission_ms,"
                    "present_ms,gpu_valid,gpu_stage_sum_ms,gpu_shadow_ms,gpu_terrain_ms,gpu_grass_ms,"
                    "gpu_portal_ms,gpu_opaque_ms,gpu_transparent_ms\n";
        }
        m_worker = std::thread([this] { Run(); });
    }

    ~RenderLoop()
    {
        try { Stop(); }
        catch (...) { /* Destructors cannot report a failed shutdown. */ }
    }
    RenderLoop(const RenderLoop&) = delete;
    RenderLoop& operator=(const RenderLoop&) = delete;

    uint32_t BeginFrame()
    {
        // Pipelined: do not wait for the frame still replaying; only for the
        // GPU to free the recording slot. The replay begins its frame itself.
        if (m_pipelinedRecording)
        {
            m_renderer.BeginRecording();
            return m_lastOcclusionCulled.load(std::memory_order_acquire);
        }
        std::lock_guard submitLock(m_submitMutex);
        Submit(Work::BeginFrame, {});
        return m_lastOcclusionCulled.load(std::memory_order_acquire);
    }

    // The game's pipelined frame (SimulationLoop): the renderer records
    // frames on its recording side (this is true for DX12 and Vulkan).
    bool PipelinedRecording() const { return m_pipelinedRecording; }
    // Pipelined frame: the simulation thread hands out the recording slot of
    // the frame it is about to prepare (after the frame before it recorded),
    // not the window thread. The replay that last used the slot was submitted
    // two ticks earlier (three slots), so its fence value is known.
    void BeginRecordingSlot() { m_renderer.BeginRecording(); }
    uint32_t LastOcclusionCulled() const { return m_lastOcclusionCulled.load(std::memory_order_acquire); }

    void Render(uint32_t width, uint32_t height,
        SimulationLoop::TickResult tick)
    {
        std::lock_guard submitLock(m_submitMutex);
        Packet packet;
        packet.startedAt = tick.startedAt;
        packet.snapshot = std::move(tick.snapshot);
        packet.retired = std::move(tick.retired);
        packet.computeCommands = std::move(tick.computeCommands);
        packet.shadowCommands = std::move(tick.shadowCommands);
        packet.sceneCommands = std::move(tick.sceneCommands);
        packet.overlayCommands = std::move(tick.overlayCommands);
        packet.postProcess = tick.postProcess;
        packet.simulationTimings = tick.timings;
        packet.benchmarkScene = std::move(tick.benchmarkScene);
        packet.benchmarkCollectionMs = tick.benchmarkCollectionMs;
        packet.intervalMs = tick.intervalMs;
        packet.residencyWaitMs = tick.residencyWaitMs;
        packet.benchmarkFrame = tick.benchmarkFrame;
        packet.flagged = tick.flagged;
        packet.renderMode = tick.renderMode;
        packet.tourStop = tick.tourStop;
        packet.tourStopStarted = std::move(tick.tourStopStarted);
        packet.width = width;
        packet.height = height;
        SubmitAsync(Work::Frame, std::move(packet));
    }

    void Resize(uint32_t width, uint32_t height)
    {
        std::lock_guard submitLock(m_submitMutex);
        Packet packet;
        packet.width = width;
        packet.height = height;
        Submit(Work::Resize, std::move(packet));
    }

    // Synchronous like Resize: no frame is in flight when the renderer
    // recreates its size-dependent targets.
    void ApplyRenderScale(float scale)
    {
        std::lock_guard submitLock(m_submitMutex);
        Packet packet;
        packet.renderScale = scale;
        Submit(Work::RenderScale, std::move(packet));
    }

    void WaitIdle()
    {
        std::lock_guard submitLock(m_submitMutex);
        Submit(Work::Idle, {});
    }

    void Stop()
    {
        std::lock_guard submitLock(m_submitMutex);
        if (!m_worker.joinable()) return;
        std::exception_ptr pendingFailure;
        try { AwaitPending(); }
        catch (...) { pendingFailure = std::current_exception(); }
        {
            std::lock_guard lock(m_mutex);
            m_stopping = true;
        }
        m_wake.notify_one();
        m_worker.join();
        if (m_failure)
            std::rethrow_exception(m_failure);
        if (pendingFailure)
            std::rethrow_exception(pendingFailure);
    }

private:
    enum class Work { None, BeginFrame, Frame, Resize, RenderScale, Idle };
    struct Packet
    {
        std::chrono::steady_clock::time_point startedAt;
        double submitWaitMs = 0.0;   // SubmitAsync's wait for the render thread
        std::shared_ptr<const ::Engine::Scene::Scene::SceneSnapshot> snapshot;
        ::Engine::Scene::Scene::RetiredGraphicsResources retired;
        std::shared_ptr<const ::Engine::Graphics::GraphicsCommandPacket> computeCommands;
        std::shared_ptr<const ::Engine::Graphics::GraphicsCommandPacket> shadowCommands;
        std::shared_ptr<const ::Engine::Graphics::GraphicsCommandPacket> sceneCommands;
        std::shared_ptr<const ::Engine::Graphics::GraphicsCommandPacket> overlayCommands;
        ::Engine::Graphics::PostProcessSettings postProcess;
        SimulationLoop::TickResult::Timings simulationTimings;
        GameBenchmarkSceneSample benchmarkScene;
        double benchmarkCollectionMs = 0, intervalMs = 0, residencyWaitMs = 0;
        uint64_t benchmarkFrame = UINT64_MAX;
        bool flagged = false;
        int renderMode = -1;
        int tourStop = -1;
        std::string tourStopStarted;
        uint32_t width = 0, height = 0;
        float renderScale = 1.f; // Work::RenderScale
    };

    void Submit(Work work, Packet packet)
    {
        AwaitPending();
        std::unique_lock lock(m_mutex);
        if (m_stopping)
            throw std::logic_error("Render handoff already has a packet");
        m_packet = std::move(packet);
        m_busy = true;
        m_work = work;
        m_wake.notify_one();
        m_wake.wait(lock, [this] { return m_completed; });
        m_completed = false;
        m_busy = false;
        if (m_failure)
        {
            auto failure = std::exchange(m_failure, nullptr);
            std::rethrow_exception(failure);
        }
    }

    void SubmitAsync(Work work, Packet packet)
    {
        // Back-pressure: the window thread (and the next update it starts)
        // waits here while the render thread still has the last frame.
        const auto waitStart = std::chrono::steady_clock::now();
        AwaitPending();
        packet.submitWaitMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - waitStart).count();
        std::lock_guard lock(m_mutex);
        if (m_stopping)
            throw std::logic_error("Render handoff is stopping");
        m_packet = std::move(packet);
        m_busy = true;
        m_work = work;
        m_wake.notify_one();
    }

    void AwaitPending()
    {
        std::unique_lock lock(m_mutex);
        if (!m_busy) return;
        m_wake.wait(lock, [this] { return m_completed; });
        m_completed = false;
        m_busy = false;
        if (m_failure)
        {
            auto failure = std::exchange(m_failure, nullptr);
            std::rethrow_exception(failure);
        }
    }

    void Draw(Packet packet)
    {
        const auto frameStart = std::chrono::steady_clock::now();
        if (!packet.snapshot || !packet.computeCommands ||
            !packet.shadowCommands || !packet.sceneCommands)
            throw std::logic_error("Render handoff has no recorded frame");
        if (m_pipelinedRecording) m_renderer.BeginFrame();
        auto graphicsContext = m_renderer.CreateFrameGraphicsContext();
        using FramePlan = ::Engine::Rendering::RenderFramePlan;
        constexpr FramePlan::ResourceId SceneData = 1;
        constexpr FramePlan::ResourceId ParticleState = 2;
        constexpr FramePlan::ResourceId ShadowMap = 3;
        constexpr FramePlan::ResourceId SceneColor = 4;
        constexpr FramePlan::ResourceId SceneDepth = 5;
        constexpr FramePlan::ResourceId SwapChain = 6;
        FramePlan plan;
        double particleReplayMs = 0.0;
        double shadowMs = 0.0;
        bool workerRecorded = false;
        double workerRecordMs = 0.0;
        double shadowReplayMs = 0.0;
        double clearMs = 0.0;
        double sceneReplayMs = 0.0;
        double endFrameMs = 0.0;
        plan.AddPass("Particle simulation",
            {{SceneData, FramePlan::Access::Read},
             {ParticleState, FramePlan::Access::ReadWrite}},
            [&]
            {
                const auto started = std::chrono::steady_clock::now();
                if (graphicsContext) packet.computeCommands->Replay(*graphicsContext);
                particleReplayMs = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - started).count();
            });
        plan.AddPass("Shadow rendering",
            {{SceneData, FramePlan::Access::Read},
             {ParticleState, FramePlan::Access::Read},
             {ShadowMap, FramePlan::Access::Write}},
            [&]
            {
                const auto shadowStart = std::chrono::steady_clock::now();
                // The shadow stream has its own native allocator/pool. Keep
                // the render owner's frame context untouched while it records.
                if (m_workerRecordingEnabled && m_renderer.SupportsWorkerCommands())
                {
                    const auto workerRecordStart = std::chrono::steady_clock::now();
                    auto shadowRecording = ::Engine::Rendering::RenderJobs::Get().Submit(
                        [this, shadow = packet.shadowCommands]
                        { return m_renderer.RecordWorkerCommands(*shadow); });
                    workerRecorded = shadowRecording.get();
                    workerRecordMs = std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - workerRecordStart).count();
                }
                if (workerRecorded)
                    m_renderer.SubmitWorkerCommands();
                else if (graphicsContext)
                {
                    const auto replayStart = std::chrono::steady_clock::now();
                    packet.shadowCommands->Replay(*graphicsContext);
                    shadowReplayMs = std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - replayStart).count();
                }
                shadowMs = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - shadowStart).count();
            });
        plan.AddPass("Clear scene color and depth",
            {{SceneColor, FramePlan::Access::Write},
             {SceneDepth, FramePlan::Access::Write}},
            [&]
            {
                const auto started = std::chrono::steady_clock::now();
                m_renderer.Clear(0.1f, 0.1f, 0.1f);
                clearMs = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - started).count();
            });
        plan.AddPass("Scene color and depth",
            {{SceneData, FramePlan::Access::Read},
             {ParticleState, FramePlan::Access::Read},
             {ShadowMap, FramePlan::Access::Read},
             {SceneColor, FramePlan::Access::Write},
             {SceneDepth, FramePlan::Access::Write}},
            [&]
            {
                const auto started = std::chrono::steady_clock::now();
                if (graphicsContext) packet.sceneCommands->Replay(*graphicsContext);
                sceneReplayMs = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - started).count();
                m_lastOcclusionCulled.store(
                    packet.sceneCommands->GetReplayOcclusionCulledCount(),
                    std::memory_order_release);
            });
        plan.AddPass("Post-process, composition, and present",
            {{SceneColor, FramePlan::Access::Read},
             {SceneDepth, FramePlan::Access::Read},
             {SwapChain, FramePlan::Access::Write}},
            [&]
            {
                const auto started = std::chrono::steady_clock::now();
                // Sequence frames go through the async ring with captureAsync
                // (no wait for the GPU); the final capture stays synchronous.
                const bool sequenceFrame = m_gameBenchmark && !MovingCaptureName(packet.benchmarkFrame).empty();
                bool captured = false;
                if (sequenceFrame && m_benchmarkOptions->captureAsync &&
                    m_renderer.RequestAsyncSceneCapture(packet.benchmarkFrame))
                    m_asyncCaptureFrame = packet.benchmarkFrame, captured = true;
                else if (m_gameBenchmark && (packet.benchmarkFrame ==
                    uint64_t(m_benchmarkOptions->warmup) + m_benchmarkOptions->frames || sequenceFrame))
                    m_renderer.RequestSceneCapture(), captured = true;
                ::Engine::Graphics::SetPostProcessSettings(packet.postProcess);
                // A captured frame leaves the UI overlay (performance overlay,
                // flag) out of the image; the window shows it on every other frame.
                // ENGINE_PERF_OVERLAY_IN_CAPTURE=1 keeps it (to look at the overlay).
                static const bool overlayInCapture = [] {
                    const char* value = std::getenv("ENGINE_PERF_OVERLAY_IN_CAPTURE");
                    return value && value[0] == '1'; }();
                m_renderer.SetOverlayCommands(captured && !overlayInCapture ? nullptr : packet.overlayCommands);
                m_renderer.EndFrame();
                // ENGINE_GPU_SYNC_EACH_FRAME=1: wait for the GPU after every
                // frame (one frame in flight), to test for races between the
                // CPU preparing a frame and the GPU still running the last.
                static const bool syncEachFrame = [] {
                    const char* value = std::getenv("ENGINE_GPU_SYNC_EACH_FRAME");
                    return value && value[0] == '1'; }();
                if (syncEachFrame) m_renderer.WaitIdle();
                endFrameMs = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - started).count();
            });
        plan.Execute();
        const double frameMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - frameStart).count();
        const double latencyMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - packet.startedAt).count();
        const auto telemetry = m_renderer.GetFrameTimingTelemetry();
        if (m_performanceOverlay && m_performanceOverlay->IsEnabled())
        {
            using Stage = ::Engine::Graphics::GpuTimingStage;
            const auto stage = [&](Stage s) { return telemetry.gpuMilliseconds[static_cast<size_t>(s)]; };
            PerformanceOverlay::Sample sample;
            sample.frameMs = packet.intervalMs;
            sample.gpuValid = telemetry.gpuTimingsValid;
            for (const double value : telemetry.gpuMilliseconds) sample.gpuMs += value;
            sample.gpuTerrainMs = stage(Stage::Terrain);
            sample.gpuGrassMs = stage(Stage::Grass);
            sample.gpuCullMs = stage(Stage::InstanceCull);
            sample.gpuOpaqueMs = telemetry.OpaqueMilliseconds() - stage(Stage::InstanceCull);
            sample.gpuShadowMs = stage(Stage::Shadow);
            sample.gpuSkyCloudsMs = stage(Stage::Sky) + stage(Stage::Clouds);
            sample.updateMs = packet.simulationTimings.simulationUpdateMs;
            sample.prepareMs = packet.simulationTimings.scenePreparationMs;
            sample.cameraRecordMs = packet.simulationTimings.cameraRecordingMs;
            sample.shadowRecordMs = packet.simulationTimings.shadowRecordingMs;
            sample.recordMs = packet.simulationTimings.commandRecordingMs;
            sample.prepareWaitMs = packet.simulationTimings.prepareHandoffWaitMs;
            sample.pipelined = packet.simulationTimings.pipelined;
            sample.fenceWaitMs = packet.simulationTimings.fenceWaitMs;
            for (size_t i = 0; i < telemetry.gpuMilliseconds.size() && i < std::size(sample.gpuStageMs); ++i)
                sample.gpuStageMs[i] = telemetry.gpuMilliseconds[i];
            sample.renderThreadMs = frameMs;
            sample.width = m_renderer.GetWidth();
            sample.height = m_renderer.GetHeight();
            m_performanceOverlay->Push(sample);
        }
        if (m_gameBenchmark && packet.benchmarkFrame != UINT64_MAX)
        {
            const uint64_t warmup = m_benchmarkOptions->warmup;
            if (packet.benchmarkFrame >= warmup &&
                packet.benchmarkFrame < warmup + m_benchmarkOptions->frames)
            {
                GameBenchmarkFrameSample sample;
                sample.intervalMs = packet.intervalMs;
                sample.updateMs = packet.simulationTimings.simulationUpdateMs;
                sample.prepareMs = packet.simulationTimings.scenePreparationMs;
                sample.recordMs = packet.simulationTimings.commandRecordingMs;
                sample.packetPrepareMs = packet.simulationTimings.packetPreparationMs;
                sample.shadowRecordMs = packet.simulationTimings.shadowRecordingMs;
                sample.cameraRecordMs = packet.simulationTimings.cameraRecordingMs;
                sample.resourceRetainMs = packet.simulationTimings.resourceRetentionMs;
                sample.updateWaitMs = packet.simulationTimings.updateHandoffWaitMs;
                sample.prepareWaitMs = packet.simulationTimings.prepareHandoffWaitMs;
                sample.pipelineFrontWaitMs = packet.simulationTimings.frontHalfWaitMs;
                sample.pipelineFenceWaitMs = packet.simulationTimings.fenceWaitMs;
                sample.pipelineHarvestWaitMs = packet.simulationTimings.harvestWaitMs;
                sample.updateWorkMs = packet.simulationTimings.updateWorkMs;
                sample.prepareWorkMs = packet.simulationTimings.prepareWorkMs;
                sample.recordingSlotWaitMs = packet.simulationTimings.recordingSlotWaitMs;
                sample.recordingWallMs = packet.simulationTimings.recordingWallMs;
                sample.renderSubmitWaitMs = packet.submitWaitMs;
                sample.replayMs = sceneReplayMs;
                sample.endFrameMs = endFrameMs;
                sample.renderThreadMs = frameMs;
                sample.latencyMs = latencyMs;
                sample.metricsCollectionMs = packet.benchmarkCollectionMs;
                sample.residencyWaitMs = packet.residencyWaitMs;
                sample.width = m_renderer.GetWidth();
                sample.height = m_renderer.GetHeight();
                sample.renderScale = m_renderer.GetRenderScale();
                sample.renderMode = packet.renderMode;
                sample.tourStop = packet.tourStop;
                sample.gpu = telemetry;
                sample.scene = std::move(packet.benchmarkScene);
                if (packet.benchmarkFrame == warmup && m_benchmarkOptions->onMeasurementStart)
                    m_benchmarkOptions->onMeasurementStart();
                m_gameBenchmark->Record(packet.benchmarkFrame - warmup, sample);
                if (packet.flagged) m_gameBenchmark->Flag(packet.benchmarkFrame - warmup);
                if (!packet.tourStopStarted.empty())
                    m_gameBenchmark->TourStop(packet.benchmarkFrame - warmup, packet.tourStop, packet.tourStopStarted);
                if (const auto name = MovingCaptureName(packet.benchmarkFrame); !name.empty())
                {
                    if (m_asyncCaptureFrame == packet.benchmarkFrame)
                        m_gameBenchmark->QueueAsyncCapture(packet.benchmarkFrame, name);
                    else
                        m_gameBenchmark->Capture(m_renderer, name.c_str());
                }
                if (m_benchmarkOptions->captureAsync)
                    m_gameBenchmark->PollAsyncCaptures(m_renderer, false);
            }
            else if (packet.benchmarkFrame == warmup + m_benchmarkOptions->frames)
            {
                if (m_benchmarkOptions->onMeasurementEnd)
                    m_benchmarkOptions->onMeasurementEnd();
                if (m_benchmarkOptions->captureAsync)
                    m_gameBenchmark->PollAsyncCaptures(m_renderer, true);
                m_gameBenchmark->Capture(m_renderer);
            }
        }
        double gpuTotalMs = 0.0;
        for (double stageMs : telemetry.gpuMilliseconds) gpuTotalMs += stageMs;
        if (m_benchmark)
            m_benchmark << std::fixed << std::setprecision(4)
                << ++m_benchmarkFrame << ',' << (workerRecorded ? 1 : 0)
                << ',' << shadowMs << ',' << frameMs << ',' << latencyMs
                << ',' << CsvField(m_renderer.GetBackendName())
                << ',' << CsvField(m_scenePath)
                << ',' << CsvField(m_renderer.GetGraphicsDeviceName())
                << ',' << m_renderer.GetWidth() << ',' << m_renderer.GetHeight()
                << ',' << packet.simulationTimings.simulationUpdateMs
                << ',' << packet.simulationTimings.updateHandoffWaitMs
                << ',' << packet.simulationTimings.scenePreparationMs
                << ',' << packet.simulationTimings.commandRecordingMs
                << ',' << packet.simulationTimings.prepareHandoffWaitMs
                << ',' << particleReplayMs
                << ',' << workerRecordMs
                << ',' << shadowReplayMs
                << ',' << clearMs
                << ',' << sceneReplayMs
                << ',' << endFrameMs
                << ',' << m_renderer.GetLastQueueSubmissionMilliseconds()
                << ',' << m_renderer.GetLastPresentationMilliseconds()
                << ',' << (telemetry.gpuTimingsValid ? 1 : 0)
                << ',' << gpuTotalMs
                << ',' << telemetry.gpuMilliseconds[static_cast<size_t>(
                    ::Engine::Graphics::GpuTimingStage::Shadow)]
                << ',' << telemetry.gpuMilliseconds[static_cast<size_t>(
                    ::Engine::Graphics::GpuTimingStage::Terrain)]
                << ',' << telemetry.gpuMilliseconds[static_cast<size_t>(
                    ::Engine::Graphics::GpuTimingStage::Grass)]
                << ',' << telemetry.gpuMilliseconds[static_cast<size_t>(
                    ::Engine::Graphics::GpuTimingStage::Portal)]
                << ',' << telemetry.OpaqueMilliseconds()
                << ',' << telemetry.gpuMilliseconds[static_cast<size_t>(
                    ::Engine::Graphics::GpuTimingStage::Transparent)]
                << '\n';
        const uint64_t token = m_renderer.GetSubmittedFrameToken();
        if (token)
            m_inFlightFrames.push_back(token);
        // The packet owns mesh buffer references used by this submission.
        // Keep the packet and replaced scene resources until the GPU fence.
        m_retiredFrames.push_back({token, std::move(packet.retired),
            packet.computeCommands, packet.shadowCommands, packet.sceneCommands,
            packet.overlayCommands});
        RetireCompletedFrames();
    }

    void RetireCompletedFrames()
    {
        while (!m_inFlightFrames.empty() &&
            m_renderer.IsFrameComplete(m_inFlightFrames.front()))
            m_inFlightFrames.pop_front();
        while (!m_retiredFrames.empty() &&
            m_renderer.IsFrameComplete(m_retiredFrames.front().token))
            m_retiredFrames.pop_front();
        // Bound queued GPU work, including frames with no replaced resources.
        if (m_inFlightFrames.size() >= 3)
        {
            m_renderer.WaitIdle();
            m_inFlightFrames.clear();
            m_retiredFrames.clear();
        }
    }

    void Run()
    {
        std::unique_lock lock(m_mutex);
        while (true)
        {
            m_wake.wait(lock, [this]
            { return m_work != Work::None || m_stopping; });
            if (m_stopping) break;
            const Work work = std::exchange(m_work, Work::None);
            Packet packet = std::move(m_packet);
            lock.unlock();
            std::exception_ptr failure;
            try
            {
                if (work == Work::BeginFrame)
                    m_renderer.BeginFrame();
                else if (work == Work::Resize)
                {
                    m_renderer.WaitIdle();
                    m_inFlightFrames.clear();
                    m_retiredFrames.clear();
                    m_renderer.Resize(packet.width, packet.height);
                }
                else if (work == Work::RenderScale)
                {
                    m_renderer.WaitIdle();
                    m_inFlightFrames.clear();
                    m_retiredFrames.clear();
                    m_renderer.ApplyRenderScale(packet.renderScale);
                }
                else if (work == Work::Idle)
                {
                    m_renderer.WaitIdle();
                    m_inFlightFrames.clear();
                    m_retiredFrames.clear();
                }
                else
                    Draw(std::move(packet));
            }
            catch (...) { failure = std::current_exception(); }
            lock.lock();
            m_failure = failure;
            m_completed = true;
            m_wake.notify_one();
        }
        lock.unlock();
        try
        {
            m_renderer.WaitIdle();
            m_inFlightFrames.clear();
            m_retiredFrames.clear();
        }
        catch (...) { m_failure = std::current_exception(); }
    }

    ::Engine::Renderers::IGameRenderer& m_renderer;
    std::string m_scenePath;
    GameBenchmark* m_gameBenchmark;
    PerformanceOverlay* m_performanceOverlay = nullptr;
public:
    void SetPerformanceOverlay(PerformanceOverlay* overlay) { m_performanceOverlay = overlay; }
private:
    // The sequence frame whose async capture was requested (captureAsync).
    uint64_t m_asyncCaptureFrame = UINT64_MAX;
    // capture_a.ppm / capture_b.ppm for the two moving snapshots (see
    // GameBenchmarkOptions::movingCaptureGap), else null.
    // seq_<n>.ppm for captureBurst consecutive frames from every
    // captureEvery-th frame of the drive.
    std::string MovingCaptureName(uint64_t benchmarkFrame) const
    {
        const auto* options = m_benchmarkOptions;
        if (!options) return {};
        // Shot list: the last held frame of each shot.
        if (!options->shots.empty() && benchmarkFrame >= options->warmup)
        {
            const size_t shot = options->ShotAt(benchmarkFrame);
            if (benchmarkFrame == options->warmup + uint64_t(shot + 1) * options->shotFrames - 1u)
                return "shot_" + options->shots[shot].name + ".ppm";
        }
        if (std::binary_search(options->captureFrames.begin(), options->captureFrames.end(), benchmarkFrame))
        {
            char name[40];
            std::snprintf(name, sizeof(name), "at_%06llu.ppm", static_cast<unsigned long long>(benchmarkFrame));
            return name;
        }
        // Route viewer captures (C: this frame and the next ones), named by frame.
        if (benchmarkFrame >= g_viewerCaptureStart.load() && benchmarkFrame < g_viewerCaptureEnd.load())
        {
            char name[40];
            std::snprintf(name, sizeof(name), "pause_%06llu.ppm", static_cast<unsigned long long>(benchmarkFrame));
            return name;
        }
        const uint64_t start = uint64_t(options->warmup);
        // Without a drive, over the measured frames (a still camera: flicker).
        const uint64_t span = options->driveForwardFrames ? options->driveForwardFrames : options->frames;
        if (options->captureEvery && benchmarkFrame >= start &&
            benchmarkFrame < start + span &&
            (benchmarkFrame - start) % options->captureEvery <
                std::max<uint64_t>(1u, options->captureBurst))
        {
            char name[32];
            std::snprintf(name, sizeof(name), "seq_%04llu.ppm",
                static_cast<unsigned long long>(benchmarkFrame - start));
            return name;
        }
        if (!options->movingCaptureGap ||
            options->driveForwardFrames < options->movingCaptureGap + 4u) return {};
        const uint64_t second = start + options->driveForwardFrames - 2u;
        if (benchmarkFrame == second) return "capture_b.ppm";
        if (benchmarkFrame + options->movingCaptureGap == second) return "capture_a.ppm";
        return {};
    }
    const GameBenchmarkOptions* m_benchmarkOptions;
    bool m_workerRecordingEnabled = false;
    bool m_pipelinedRecording = false;
    std::ofstream m_benchmark;
    uint64_t m_benchmarkFrame = 0;
    std::atomic<uint32_t> m_lastOcclusionCulled{0};
    std::mutex m_submitMutex;
    std::mutex m_mutex;
    std::condition_variable m_wake;
    Packet m_packet;
    struct RetiredFrame
    {
        uint64_t token = 0;
        ::Engine::Scene::Scene::RetiredGraphicsResources resources;
        std::shared_ptr<const ::Engine::Graphics::GraphicsCommandPacket> computeCommands;
        std::shared_ptr<const ::Engine::Graphics::GraphicsCommandPacket> shadowCommands;
        std::shared_ptr<const ::Engine::Graphics::GraphicsCommandPacket> sceneCommands;
        std::shared_ptr<const ::Engine::Graphics::GraphicsCommandPacket> overlayCommands;
    };
    std::deque<RetiredFrame> m_retiredFrames;
    std::deque<uint64_t> m_inFlightFrames;
    std::exception_ptr m_failure;
    Work m_work = Work::None;
    bool m_busy = false;
    bool m_completed = false;
    bool m_stopping = false;
    std::thread m_worker;
};
}

namespace
{
// Crash dumps: any unhandled exception writes a minidump (threads, stacks,
// module list) to %LOCALAPPDATA%\Engine\crashes and prints where it is, so a
// crash can be read with a debugger or symbolizer afterwards.
LONG WINAPI WriteCrashDump(EXCEPTION_POINTERS* exception)
{
    wchar_t folder[MAX_PATH]{};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", folder, MAX_PATH)) return EXCEPTION_CONTINUE_SEARCH;
    std::wstring path = std::wstring(folder) + L"\\Engine\\crashes";
    CreateDirectoryW((std::wstring(folder) + L"\\Engine").c_str(), nullptr);
    CreateDirectoryW(path.c_str(), nullptr);
    SYSTEMTIME now{}; GetLocalTime(&now);
    wchar_t name[96];
    swprintf_s(name, L"\\crash-%04u%02u%02u-%02u%02u%02u-%lu.dmp", now.wYear, now.wMonth, now.wDay,
        now.wHour, now.wMinute, now.wSecond, GetCurrentProcessId());
    path += name;
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE)
    {
        MINIDUMP_EXCEPTION_INFORMATION info{ GetCurrentThreadId(), exception, FALSE };
        MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file,
            MINIDUMP_TYPE(MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory | MiniDumpScanMemory),
            &info, nullptr, nullptr);
        CloseHandle(file);
    }
    const auto* record = exception ? exception->ExceptionRecord : nullptr;
    HMODULE module = nullptr;
    if (record) GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        static_cast<LPCWSTR>(record->ExceptionAddress), &module);
    std::fprintf(stderr, "[crash] exception 0x%08lx at module offset 0x%llx; dump: %ls\n",
        record ? record->ExceptionCode : 0ul,
        record && module ? static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(record->ExceptionAddress) -
            reinterpret_cast<uintptr_t>(module)) : 0ull, path.c_str());
    // The faulting thread's stack as module+offset (unwound from the
    // exception context), so a crash inside a driver names its caller.
    if (exception && exception->ContextRecord)
    {
        CONTEXT context = *exception->ContextRecord;
        for (int frame = 0; frame < 32 && context.Rip; ++frame)
        {
            HMODULE frameModule = nullptr;
            wchar_t moduleName[MAX_PATH] = L"?";
            if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                    reinterpret_cast<LPCWSTR>(context.Rip), &frameModule))
                GetModuleFileNameW(frameModule, moduleName, MAX_PATH);
            const wchar_t* shortName = wcsrchr(moduleName, L'\\');
            std::fprintf(stderr, "[crash]   #%02d %ls+0x%llx\n", frame, shortName ? shortName + 1 : moduleName,
                static_cast<unsigned long long>(context.Rip - reinterpret_cast<uintptr_t>(frameModule)));
            DWORD64 imageBase = 0;
            const auto* function = RtlLookupFunctionEntry(context.Rip, &imageBase, nullptr);
            if (!function)
            {
                // Leaf function: the return address is on top of the stack.
                context.Rip = *reinterpret_cast<const DWORD64*>(context.Rsp);
                context.Rsp += 8;
                continue;
            }
            void* handlerData = nullptr;
            DWORD64 establisher = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, context.Rip, const_cast<PRUNTIME_FUNCTION>(function),
                &context, &handlerData, &establisher, nullptr);
        }
    }
    std::fflush(stderr);
    return EXCEPTION_CONTINUE_SEARCH;
}
}

int GameApplication::Run(HINSTANCE instance, const GameBenchmarkOptions* benchmarkArgument)
{
    // A copy the run may complete from the scene (a tour's frame count).
    std::optional<GameBenchmarkOptions> benchmarkOptions;
    if (benchmarkArgument) benchmarkOptions = *benchmarkArgument;
    const GameBenchmarkOptions* benchmark = benchmarkOptions ? &*benchmarkOptions : nullptr;
    const auto startupStart = std::chrono::steady_clock::now();
    SetUnhandledExceptionFilter(WriteCrashDump);
    // ENGINE_CRASH_FIRST_CHANCE=1 (debugging): also dump the first access
    // violations that are caught later (MSVC turns one inside typeid or
    // dynamic_cast of a dangling object into std::__non_rtti_object, which
    // the benchmark reports as "Access violation - no RTTI data!" with no stack).
    if (const char* firstChance = std::getenv("ENGINE_CRASH_FIRST_CHANCE"); firstChance && firstChance[0] == '1')
        AddVectoredExceptionHandler(1, [](EXCEPTION_POINTERS* exception) -> LONG
        {
            static std::atomic<int> written{0};
            if (exception && exception->ExceptionRecord &&
                exception->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && written++ < 3)
                WriteCrashDump(exception);
            return EXCEPTION_CONTINUE_SEARCH;
        });
    // Render at the display's real pixel size. A DPI-unaware process on a
    // scaled display (125 % here) gets a virtualized, smaller screen: the
    // game drew 1536 x 960 and Windows stretched it to 1920 x 1200, blurring
    // every frame, and captures asking for 1920 x 1080 were clamped.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    RegisterGameComponents();
    Engine::Model::ProjectSettings settings = benchmark && !benchmark->project.empty()
        ? Engine::Core::ProjectLoader{}.LoadProject(benchmark->project.string())
        : LoadGameProjectSettings();
    if (benchmark)
    {
        settings.gameRenderingAPI = benchmark->backend == "dx11" ? "DirectX11" :
            benchmark->backend == "dx12" ? "DirectX12" : "Vulkan";
        settings.viewportWidth = benchmark->width;
        settings.viewportHeight = benchmark->height;
        if (!benchmark->device.empty()) settings.graphicsDevice = benchmark->device;
        if (benchmark->maxFpsOverride) settings.gameMaxFps = *benchmark->maxFpsOverride;
        if (benchmark->disableClusteredLighting) settings.distanceLighting.clusteredLighting = false;
    }
    // Video profile (Preferences > Video Profiles): --profile, then
    // ENGINE_VIDEO_PROFILE, then the project's active profile. Applied before
    // the window, the renderer and the job workers exist.
    std::optional<Engine::Model::VideoProfile> videoProfile;
    GameBenchmarkOptions profiledBenchmark;
    {
        std::string name = settings.activeVideoProfile;
        if (const char* environment = std::getenv("ENGINE_VIDEO_PROFILE")) name = environment;
        if (benchmark && !benchmark->profile.empty()) name = benchmark->profile;
        if (!name.empty())
        {
            if (const auto* found = Engine::Model::FindVideoProfile(settings.videoProfiles, name))
                videoProfile = *found;
            else if (benchmark)
                throw std::runtime_error("unknown video profile: " + name);
        }
    }
    if (videoProfile)
    {
        if (videoProfile->width && videoProfile->height)
        {
            settings.viewportWidth = videoProfile->width;
            settings.viewportHeight = videoProfile->height;
            if (benchmark)
            {
                // The capture checks it got the size it asked for.
                profiledBenchmark = *benchmark;
                profiledBenchmark.width = videoProfile->width;
                profiledBenchmark.height = videoProfile->height;
                benchmark = &profiledBenchmark;
            }
        }
        if (videoProfile->maxFps >= 0 && !(benchmark && benchmark->maxFpsOverride))
            settings.gameMaxFps = static_cast<uint32_t>(videoProfile->maxFps);
        if (videoProfile->textureBudgetMiB > 0.f)
            settings.detailBudget.textureBudgetMiB = videoProfile->textureBudgetMiB;
        // The job scheduler reads its worker count when first used.
        if (videoProfile->cpuWorkers > 0)
            _putenv_s("ENGINE_WORKER_COUNT", std::to_string(videoProfile->cpuWorkers).c_str());
        Engine::Rendering::HardwareSimulation::Get().Configure(
            videoProfile->cpuLoadMs, videoProfile->gpuLoadMs);
        Engine::Rendering::HardwareSimulation::Get().SetProfileName(videoProfile->name);
    }
    // --renderer <DirectX12|DirectX11|Vulkan> (or dx12, dx11, vulkan) picks the
    // renderer for this run without the selection dialog (scripted launches);
    // the saved preference (Game.renderer.json) is left as it is.
    std::string rendererArgument;
    {
        int count = 0;
        if (LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &count))
        {
            for (int i = 1; i + 1 < count; ++i)
                if (std::wstring(arguments[i]) == L"--renderer")
                    rendererArgument = std::filesystem::path(arguments[i + 1]).string();
            LocalFree(arguments);
        }
        std::string lower = rendererArgument;
        std::transform(lower.begin(), lower.end(), lower.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (lower == "dx12" || lower == "d3d12" || lower == "directx12") rendererArgument = "DirectX12";
        else if (lower == "dx11" || lower == "d3d11" || lower == "directx11") rendererArgument = "DirectX11";
        else if (lower == "vulkan" || lower == "vk") rendererArgument = "Vulkan";
    }
    if (!rendererArgument.empty() &&
        ::Engine::Renderers::RendererFactory::IsRendererAvailable(rendererArgument))
        settings.gameRenderingAPI = rendererArgument;
    else if (!benchmark && !SelectStartupRenderer(settings))
        return 0;

    // Graphics profile: the project's, then the video profile's preset, then
    // ENGINE_QUALITY_PRESET (diagnostics: 0 Reference .. 3 Low, 4 Auto,
    // 5 Custom, e.g. for captures). It applies over the scene's own preset.
    // Set before the renderer, whose samplers read its texture filtering.
    {
        auto profile = settings.graphicsProfile;
        if (videoProfile && videoProfile->qualityPreset >= 0)
            profile.profile = videoProfile->qualityPreset;
        if (const char* preset = std::getenv("ENGINE_QUALITY_PRESET"))
            profile.profile = std::clamp(std::atoi(preset), 0,
                Engine::Model::GraphicsQualitySettings::CustomPreset);
        Engine::Model::ApplyGraphicsProfile(profile);
    }
    // Benchmarks and captures measure uncapped frames.
    if (benchmark)
        settings.gameVsync = false;

    const auto startupBackground =
        (std::filesystem::path(settings.assetsDirectory) / "Startup" / "Game.png").wstring();
    ::Engine::Core::StartupSplash splash(instance,
        settings.name.empty() ? L"Game" : std::filesystem::path(settings.name).wstring(),
        startupBackground, std::wstring(benchmark ? L"GameCapture" : L"Game"));
    splash.SetProgress(0.15f, L"Creating game window...");

    auto window = std::make_unique<::Engine::Core::Window>(instance, L"Game",
        settings.viewportWidth, settings.viewportHeight);
    splash.SetProgress(0.35f, L"Initializing renderer...");
    std::unique_ptr<::Engine::Renderers::IGameRenderer> renderer =
        CreateRenderer(settings, *window, benchmark == nullptr);
    if (!renderer)
        return 1;

    splash.SetProgress(0.60f, L"Loading scene...");

    ::Engine::Scene::Scene scene;
    scene.SetDeferredGraphicsRetirement(true);
    scene.Init(renderer->GetGraphicsProvider());
    scene.GetPhysics().ConfigureStepBudget(settings.physicsTargetMilliseconds,
        settings.physicsMaximumSubsteps);
    Engine::Rendering::RenderSystem::For(scene).SetRealtimeShadowSettings(settings.realtimeShadows);
    Engine::Rendering::RenderSystem::For(scene).SetDistanceLightingSettings(settings.distanceLighting);
    Engine::Rendering::DetailBudget::Get().Configure(settings.layers,
        settings.detailBudget);
    {
        // Diagnostics: ENGINE_MSAA=1|2|4|8, ENGINE_FXAA, ENGINE_AUTO_EXPOSURE, ENGINE_AMBIENT_OCCLUSION and
        // ENGINE_GRASS_MIN_WIDTH=0|1 override the project's rendering effects,
        // e.g. for anti-aliasing A/B captures.
        auto effects = settings.renderingEffects;
        // ENGINE_TAA_FEEDBACK, ENGINE_TAA_SHARPEN, ENGINE_TAA_STILL_CLIP, ENGINE_TAA_STILL_FEEDBACK and ENGINE_TAA_STILL_FLOOR set those for a run (flicker A/B).
        if (const char* value = std::getenv("ENGINE_MSAA"))
            effects.antiAliasing.msaaSamples = static_cast<unsigned>(std::max(1, std::atoi(value)));
        if (const char* value = std::getenv("ENGINE_FXAA"))
            effects.antiAliasing.fxaa = std::atoi(value) != 0;
        if (const char* value = std::getenv("ENGINE_GRASS_MIN_WIDTH"))
            effects.antiAliasing.grassMinimumWidth = std::atoi(value) != 0;
        if (const char* value = std::getenv("ENGINE_TAA"))
            effects.antiAliasing.taa = std::atoi(value) != 0;
        if (const char* value = std::getenv("ENGINE_TAA_MOTION_FEEDBACK"))
            effects.antiAliasing.taaMotionFeedback = static_cast<float>(std::atof(value));
        if (const char* value = std::getenv("ENGINE_TAA_FEEDBACK"))
            effects.antiAliasing.taaFeedback = static_cast<float>(std::atof(value));
        if (const char* value = std::getenv("ENGINE_TAA_SHARPEN"))
            effects.antiAliasing.taaSharpen = static_cast<float>(std::atof(value));
        if (const char* value = std::getenv("ENGINE_TAA_STILL_CLIP"))
            effects.antiAliasing.taaStillClip = static_cast<float>(std::atof(value));
        if (const char* value = std::getenv("ENGINE_TAA_STILL_FEEDBACK"))
            effects.antiAliasing.taaStillFeedback = static_cast<float>(std::atof(value));
        if (const char* value = std::getenv("ENGINE_TAA_STILL_FLOOR"))
            effects.antiAliasing.taaStillFloor = static_cast<float>(std::atof(value));
        if (const char* value = std::getenv("ENGINE_AUTO_EXPOSURE"))
            effects.postEffects.autoExposure = std::atoi(value) != 0;
        if (const char* value = std::getenv("ENGINE_AMBIENT_OCCLUSION"))
            effects.postEffects.ambientOcclusion = std::atoi(value) != 0;
        Engine::Rendering::RenderingEffects::Get().Configure(effects);
    }
    // Diagnostics: ENGINE_DETAIL_SCALE pins the global detail scale (the
    // budget stops adapting), e.g. to compare LOD bands in the Detail view.
    if (const char* fixedScale = std::getenv("ENGINE_DETAIL_SCALE"))
        if (const float scale = static_cast<float>(std::atof(fixedScale)); scale > 0.f)
            Engine::Rendering::DetailBudget::Get().SetFixedGlobalScale(scale);
    Engine::Rendering::MaterialCachePolicy::Get().SetProjectSettings(
        settings.materialCache);
    if (benchmark) scene.SetUpdateProfilingEnabled(true);
    if (benchmark) g_benchmarkRenderMode = benchmark->renderMode;
    // `Game.exe --scene <path>` opens that scene instead of the project's
    // default (runs and manual tests; the project setting is unchanged).
    // `Game.exe --prefab <file.prefab> [--prefab-yaw <deg>] [--prefab-pitch
    // <deg>]` views one prefab, framed, in the built-in stage scene (or in
    // --scene); see GameBenchmarkOptions::prefab.
    std::string sceneArgument;
    std::filesystem::path prefabArgument = benchmark ? benchmark->prefab : std::filesystem::path{};
    float prefabYaw = benchmark ? benchmark->prefabYaw : 35.f;
    float prefabPitch = benchmark ? benchmark->prefabPitch : 20.f;
    {
        int count = 0;
        if (LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &count))
        {
            for (int i = 1; i + 1 < count; ++i)
            {
                const std::wstring key = arguments[i];
                if (key == L"--scene")
                    sceneArgument = std::filesystem::path(arguments[i + 1]).string();
                else if (benchmark) continue;
                else if (key == L"--prefab") prefabArgument = std::filesystem::path(arguments[i + 1]);
                else if (key == L"--prefab-yaw") prefabYaw = std::wcstof(arguments[i + 1], nullptr);
                else if (key == L"--prefab-pitch") prefabPitch = std::wcstof(arguments[i + 1], nullptr);
            }
            LocalFree(arguments);
        }
    }
    const std::string defaultScene = benchmark && !benchmark->scene.empty() ? benchmark->scene.string()
        : !benchmark && !sceneArgument.empty() ? sceneArgument
        : !prefabArgument.empty() || benchmark ? GetFallbackScenePath()
        : settings.defaultScene.empty() ? GetFallbackScenePath() : settings.defaultScene;
    std::string loadedScenePath = defaultScene;
    if (!scene.Load(loadedScenePath))
    {
        if (benchmark) throw std::runtime_error("could not load benchmark scene: " + loadedScenePath);
        loadedScenePath = GetFallbackScenePath();
        scene.Load(loadedScenePath);
    }

    // Only the editor reads per-object scene snapshot contents.
    scene.SetSceneSnapshotObjectsEnabled(false);
    // Captures pose and drive the player's camera (--camera-position,
    // --viewpoint, --route, --drive-forward). A scene may start the game on a
    // camera that follows a path (landscape demo: MeadowWalkCamera); switch
    // those off so the game camera is the player's again.
    if (benchmark)
        for (const auto& object : scene.GetObjects())
            if (object && object->GetComponent<SplineFollower>())
                if (auto* camera = object->GetComponent<Engine::Components::Camera>())
                    camera->active = false;
    if (!prefabArgument.empty())
        SetUpPrefabReview(scene, std::filesystem::absolute(prefabArgument), prefabYaw, prefabPitch,
            loadedScenePath == GetFallbackScenePath());
    // --path-camera: that object's PathCamera takes the view on Play, no other.
    if (benchmark && !benchmark->pathCamera.empty())
    {
        bool found = false;
        for (const auto& object : scene.GetObjects())
            if (auto* pathCamera = object ? object->GetComponent<PathCamera>() : nullptr)
            {
                const bool chosen = object->name == benchmark->pathCamera;
                pathCamera->takeOverOnPlay = chosen;
                if (!chosen)
                    if (auto* camera = object->GetComponent<Engine::Components::Camera>()) camera->active = false;
                found |= chosen;
            }
        if (!found) throw std::runtime_error("--path-camera: no object '" + benchmark->pathCamera + "' with a PathCamera");
        std::printf("[Benchmark] path camera '%s' flies the run\n", benchmark->pathCamera.c_str());
    }
    // --tour: the path cameras with a tourOrder are the stops, flown in that
    // order for their tourFrames each; the frame loop switches between them
    // and waits for the world around each start, as at the first.
    struct TourStop { std::string name; uint64_t firstFrame = 0, frames = 0; };
    std::vector<TourStop> tour;
    if (benchmark && benchmark->tour)
    {
        if (!benchmark->pathCamera.empty())
            throw std::runtime_error("--tour and --path-camera exclude each other");
        std::vector<std::pair<uint32_t, PathCamera*>> stops;
        for (const auto& object : scene.GetObjects())
            if (auto* pathCamera = object ? object->GetComponent<PathCamera>() : nullptr)
            {
                pathCamera->takeOverOnPlay = false;
                if (auto* camera = object->GetComponent<Engine::Components::Camera>()) camera->active = false;
                if (pathCamera->tourOrder > 0) stops.emplace_back(pathCamera->tourOrder, pathCamera);
            }
        if (stops.empty()) throw std::runtime_error("--tour: no PathCamera in the scene has a tourOrder");
        std::stable_sort(stops.begin(), stops.end(),
            [](const auto& a, const auto& b) { return a.first < b.first; });
        stops.front().second->takeOverOnPlay = true;
        stops.front().second->held = true;
        uint64_t total = 0;
        for (const auto& [order, pathCamera] : stops)
        {
            const uint64_t frames = std::max<uint32_t>(1u, pathCamera->tourFrames);
            tour.push_back({pathCamera->Owner->name, total, frames});
            std::printf("[Benchmark] tour stop %zu: '%s', frames %llu-%llu\n", tour.size() - 1,
                pathCamera->Owner->name.c_str(), static_cast<unsigned long long>(total),
                static_cast<unsigned long long>(total + frames - 1));
            total += frames;
        }
        benchmarkOptions->frames = uint32_t(std::min<uint64_t>(total, UINT32_MAX));
    }
    const auto tourStopAt = [&tour, benchmark](uint64_t frame) -> size_t {
        if (tour.empty() || frame < benchmark->warmup) return 0;
        const uint64_t measured = frame - benchmark->warmup;
        for (size_t i = 0; i < tour.size(); ++i)
            if (measured < tour[i].firstFrame + tour[i].frames) return i;
        return tour.size() - 1;
    };
    // A pose on the command line wins over a scene's path camera too
    // (PathCamera with takeOverOnPlay became the game camera once scripts
    // started, so --camera-position captured the route's start instead,
    // 2026-11-29). Suspended, not removed: its camera may be the scene's
    // game camera, which the pose then places.
    if (benchmark && (benchmark->cameraPosition || benchmark->cameraTarget ||
        !benchmark->viewpoint.empty() || !benchmark->shots.empty()))
        for (const auto& object : scene.GetObjects())
            if (auto* pathCamera = object ? object->GetComponent<PathCamera>() : nullptr)
            {
                pathCamera->suspended = true;
                std::printf("[Benchmark] camera pose given: path camera '%s' suspended\n", object->name.c_str());
            }
    if (benchmark && (benchmark->cameraPosition || benchmark->cameraTarget ||
        !benchmark->viewpoint.empty()))
    {
        auto* camera = scene.FindGameCamera();
        if (!camera || !camera->Owner)
            throw std::runtime_error("benchmark camera pose needs a scene game camera");
        if (!benchmark->viewpoint.empty())
        {
            const auto* viewpointObject = scene.FindObjectByName(benchmark->viewpoint);
            const auto* viewpoint = viewpointObject
                ? viewpointObject->GetComponent<Engine::Components::Camera>() : nullptr;
            if (!viewpoint)
                throw std::runtime_error("viewpoint not found (needs an object with a Camera): " +
                    benchmark->viewpoint);
            // Aim by target point; FirstPersonController keeps aiming at it.
            camera->useTransformRotation = false;
            camera->SetWorldPose(viewpoint->GetWorldPose());
        }
        auto& transform = camera->Owner->transform;
        if (benchmark->cameraPosition)
        {
            const auto& p = *benchmark->cameraPosition;
            transform.position = glm::dvec3(p[0], p[1], p[2]);
            transform.MarkDirty();
        }
        if (benchmark->cameraTarget)
        {
            const auto& t = *benchmark->cameraTarget;
            camera->target = glm::vec3(float(t[0]), float(t[1]), float(t[2]));
            // Aim by target point; FirstPersonController keeps aiming at it.
            camera->useTransformRotation = false;
        }
    }
    // --route: warm up at the route's start; the frame loop walks it.
    const std::optional<BenchmarkRoute> benchmarkRoute = benchmark
        ? LoadBenchmarkRoute(scene, *benchmark) : std::nullopt;
    if (benchmarkRoute)
    {
        auto* camera = scene.FindGameCamera();
        if (!camera || !camera->Owner)
            throw std::runtime_error("benchmark route needs a scene game camera");
        camera->useTransformRotation = false;
        camera->SetWorldPose(benchmarkRoute->PoseAt(0.f));
    }
    // Shot list: load and warm up at the first pose; the frame loop moves on.
    const auto shotPose = [benchmark](size_t index) {
        ::Engine::Components::Camera::Pose pose;
        const auto& shot = benchmark->shots[index];
        pose.eye = glm::dvec3(shot.eye[0], shot.eye[1], shot.eye[2]);
        pose.target = glm::dvec3(shot.target[0], shot.target[1], shot.target[2]);
        return pose;
    };
    if (benchmark && !benchmark->shots.empty())
    {
        auto* camera = scene.FindGameCamera();
        if (!camera || !camera->Owner)
            throw std::runtime_error("benchmark shots need a scene game camera");
        camera->useTransformRotation = false;
        camera->SetWorldPose(shotPose(0));
    }
    // ENGINE_LOD_TRANSITION_SECONDS overrides SceneSettings::lodTransitionSeconds (A/B runs).
    if (const char* seconds = std::getenv("ENGINE_LOD_TRANSITION_SECONDS"))
        scene.settings.lodTransitionSeconds = std::clamp(static_cast<float>(std::atof(seconds)), 0.f, 2.f);
    // Diagnostics: ENGINE_ATMOSPHERE_FOG=0/1 forces the scene height fog off
    // or on (with the scene's or default parameters) for A/B captures.
    if (const char* fog = std::getenv("ENGINE_ATMOSPHERE_FOG"))
        scene.settings.atmosphereFog.enabled = std::atoi(fog) != 0;
    // ENGINE_LIGHT_SHAFTS=0 turns the fog's shadowed in-scatter off; N > 0
    // turns it on with N shadow samples per pixel.
    if (const char* shafts = std::getenv("ENGINE_LIGHT_SHAFTS"))
    {
        const int samples = std::atoi(shafts);
        scene.settings.atmosphereFog.lightShafts = samples > 0;
        if (samples > 0)
            scene.settings.atmosphereFog.lightShaftSamples = std::min(samples,
                Engine::Model::AtmosphereFogSettings::MaximumLightShaftSamples);
    }
    Engine::Runtime::Game game(scene);
    game.SetDefaultScenePath(defaultScene);
    game.Start();
    // Internal render scale: the scene's render scale times the quality
    // preset's (as the editor's game view applies them), or
    // ENGINE_RENDER_SCALE (0.5-1) for A/B runs. With TAA the post-process
    // upscales temporally, otherwise bilinearly. Steps of 1/100 keep small
    // drifts from recreating targets. Applied here before the first frame
    // (and before the benchmark records the renderer's settings), then
    // between frames whenever it changes.
    float renderScaleOverride = 0.f;
    if (const char* value = std::getenv("ENGINE_RENDER_SCALE"))
        if (const float scale = static_cast<float>(std::atof(value)); scale > 0.f)
            renderScaleOverride = std::clamp(scale, .5f, 1.f);
    const auto desiredRenderScale = [&]
    {
        const float scale = renderScaleOverride > 0.f ? renderScaleOverride
            : std::clamp(scene.settings.renderScale *
                scene.settings.graphicsQuality.Resolve().renderScale, .5f, 1.f);
        return std::round(scale * 100.f) / 100.f;
    };
    float appliedRenderScale = desiredRenderScale();
    renderer->ApplyRenderScale(appliedRenderScale);
    std::unique_ptr<GameBenchmark> gameBenchmark;
    if (benchmark)
        gameBenchmark = std::make_unique<GameBenchmark>(*benchmark, *renderer,
            loadedScenePath, settings.gameMaxFps, settings.distanceLighting.clusteredLighting,
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - startupStart).count());
    // Performance overlay: the project setting, overridden per run by
    // ENGINE_PERF_OVERLAY=0/1 (look captures turn it off); F3 toggles it.
    PerformanceOverlay performanceOverlay;
    // A scene object with a PerformanceOverlayView controls it (shown while
    // the object is enabled, F3 flips the object); without one, the project
    // setting. ENGINE_PERF_OVERLAY=0/1 overrides both.
    const char* overlayOverride = std::getenv("ENGINE_PERF_OVERLAY");
    // Found again only when the scene's structure changes.
    Engine::Core::Object* overlayCached = nullptr;
    uint64_t overlayRevision = UINT64_MAX;
    const auto overlayObject = [&]() -> Engine::Core::Object* {
        if (scene.GetStructureRevision() == overlayRevision) return overlayCached;
        overlayRevision = scene.GetStructureRevision();
        overlayCached = nullptr;
        for (const auto& object : scene.GetObjects())
            if (object && object->GetComponent<PerformanceOverlayView>()) { overlayCached = object.get(); break; }
        return overlayCached;
    };
    {
        auto* controller = overlayObject();
        performanceOverlay.SetEnabled(overlayOverride ? overlayOverride[0] == '1'
            : controller ? controller->enabled
            : prefabArgument.empty() && settings.showPerformanceOverlay);
    }
    Engine::Graphics::SetGpuWorkloadCounters(settings.countGpuWorkload);
    RenderLoop renderLoop(*renderer, loadedScenePath, gameBenchmark.get(), benchmark);
    renderLoop.SetPerformanceOverlay(&performanceOverlay);
    scene.SetBeforeGpuResourceDestruction([&renderLoop] { renderLoop.WaitIdle(); });
    // Pipelined frame (todo.md B1): the project setting, ENGINE_PIPELINED_UPDATE=0/1
    // overrides it for a run; only where the renderer records on its own side
    // (DX12, Vulkan) and the UI is drawn as an overlay (recorded in prepare).
    const bool pipelinedFrame = [&] {
        const char* value = std::getenv("ENGINE_PIPELINED_UPDATE");
        const bool wanted = value && value[0] ? value[0] != '0' : settings.gamePipelinedFrame;
        return wanted && renderLoop.PipelinedRecording() &&
            Engine::Rendering::RenderSystem::For(scene).SupportsUiOverlay();
    }();
    if (pipelinedFrame) renderer->SetRecordingSlotCount(3);
    std::printf("[Game] frame: %s\n", pipelinedFrame ? "pipelined (recording beside the next update)" : "serial");
    SimulationLoop simulation(scene, benchmark != nullptr, pipelinedFrame,
        pipelinedFrame ? std::function<void()>([&renderLoop] { renderLoop.BeginRecordingSlot(); })
            : std::function<void()>());
    simulation.SetPerformanceOverlay(&performanceOverlay);
    splash.SetProgress(0.90f, L"Starting game...");

    LARGE_INTEGER performanceFrequency{};
    LARGE_INTEGER lastCounter{};
    QueryPerformanceFrequency(&performanceFrequency);
    QueryPerformanceCounter(&lastCounter);
    Engine::Core::FramePacer gameFramePacer;
    bool benchmarkStarted = false;
    bool benchmarkReady = !benchmark || benchmark->residencyTimeoutSeconds == 0;
    auto benchmarkWaitStart = std::chrono::steady_clock::now();
    double residencyWaitMs = 0;
    uint64_t benchmarkFrame = 0;
    // Shot list: the pose shown and the window frame it was switched on (the
    // readiness of the frames still in flight from the old pose is not trusted).
    size_t shotShown = 0;
    uint64_t shotSwitchFrame = 0;
    // Tour: the stop shown and whether its camera still holds at its start
    // (until the world around it has loaded and warmup is over).
    size_t tourShown = 0;
    bool tourHeld = !tour.empty();
    constexpr uint64_t ShotSwitchFrames = 10;
    std::chrono::steady_clock::time_point renderModeCycleStart = std::chrono::steady_clock::now();
    // Flicker flag button state (window thread).
    const bool flagButton = benchmark ? benchmark->flagButton : [] {
        const char* value = std::getenv("ENGINE_FLICKER_BUTTON");
        return value && value[0] == '1'; }();
    bool flagKeyWasDown = false, flagClickWasDown = false;
    uint32_t flagCount = 0;
    uint64_t gameFrameCounter = 0;
    std::string flagLabel = "Flag flicker (F8)";
    auto flagLabelUntil = std::chrono::steady_clock::now();
    if (flagButton) performanceOverlay.SetTopOffset(FlagButtonHeight + 12.f);
    bool overlayKeyWasDown = false;

    window->OnResize = [&renderLoop](uint32_t width, uint32_t height)
    {
        renderLoop.Resize(width, height);
    };
    window->OnUpdate = [&]()
    {
        gameFramePacer.Wait(settings.gameMaxFps);
        LARGE_INTEGER currentCounter{};
        QueryPerformanceCounter(&currentCounter);
        const float deltaTime =
            static_cast<float>(currentCounter.QuadPart - lastCounter.QuadPart) /
            static_cast<float>(performanceFrequency.QuadPart);
        lastCounter = currentCounter;
        // Auto quality holds the frame-time target: the FPS limit when one is
        // set, otherwise the scene's render-scale target. The frame's work
        // time leaves out the limiter's sleep.
        {
            const double targetMs = settings.gameMaxFps > 0
                ? 1000.0 / settings.gameMaxFps : static_cast<double>(scene.settings.renderScaleTargetMs);
            const double workMs = std::max(0.0, (static_cast<double>(deltaTime) - gameFramePacer.LastWaitSeconds()) * 1000.0);
            Engine::Rendering::AutoQuality::Get().Update(
                scene.settings.graphicsQuality.EffectivePreset() == Engine::Model::GraphicsQualitySettings::AutoPreset,
                workMs, targetMs, deltaTime);
        }
        // Video profile hardware simulation: a slower CPU's extra frame time.
        Engine::Rendering::HardwareSimulation::Get().SpendCpu();

        const uint32_t width = window->GetWidth();
        const uint32_t height = window->GetHeight();
        // F3 toggles the performance overlay (window focused, not in benchmarks).
        if (!benchmark)
        {
            const bool f3 = GetForegroundWindow() == window->GetHWND() &&
                (GetAsyncKeyState(VK_F3) & 0x8000) != 0;
            auto* controller = overlayOverride ? nullptr : overlayObject();
            if (f3 && !overlayKeyWasDown)
            {
                if (controller) controller->enabled = !controller->enabled;
                else performanceOverlay.Toggle();
            }
            overlayKeyWasDown = f3;
            // The scene object decides (also when the editor or a script flips it).
            if (controller && controller->enabled != performanceOverlay.IsEnabled())
                performanceOverlay.SetEnabled(controller->enabled);
        }
        // Flicker flag (F8 or the button): read straight from the window, as
        // benchmark routes replace the input snapshot with scripted input.
        bool flagPressed = false;
        if (flagButton)
        {
            const HWND hwnd = window->GetHWND();
            const bool focused = GetForegroundWindow() == hwnd;
            const bool f8 = focused && (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
            bool click = false;
            if (focused && (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0)
            {
                POINT cursor{};
                if (GetCursorPos(&cursor) && ScreenToClient(hwnd, &cursor))
                    click = FlagButtonHit(cursor.x, cursor.y, width, height);
            }
            flagPressed = (f8 && !flagKeyWasDown) || (click && !flagClickWasDown);
            flagKeyWasDown = f8;
            flagClickWasDown = click;
            if (flagPressed)
            {
                ++flagCount;
                const auto now = std::chrono::system_clock::now();
                const auto stamp = std::chrono::duration_cast<std::chrono::milliseconds>(
                    now.time_since_epoch()).count();
                if (gameBenchmark && benchmarkReady)
                    std::cout << "[flag] #" << flagCount << " at measured frame "
                        << (benchmarkFrame >= benchmark->warmup ? benchmarkFrame - benchmark->warmup : 0)
                        << std::endl;
                else
                {
                    std::filesystem::create_directories(".local");
                    std::ofstream(".local/flicker-flags.txt", std::ios::app)
                        << "flag " << flagCount << " frame " << gameFrameCounter
                        << " unix_ms " << stamp << '\n';
                }
                flagLabel = "Flagged #" + std::to_string(flagCount) + "  (F8 again)";
                flagLabelUntil = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
            }
            else if (std::chrono::steady_clock::now() > flagLabelUntil)
                flagLabel = flagCount ? "Flag flicker (F8)  -  " + std::to_string(flagCount) + " so far"
                    : "Flag flicker (F8)";
            simulation.SetFlagOverlay(true, flagLabel);
        }
        ++gameFrameCounter;
        auto input = ::Engine::Core::CaptureNativeInput(window->GetHWND());
        // Benchmarks never see the host's mouse and keyboard: a capture window
        // that ended up in the foreground let the user's mouse turn the
        // camera during warmup, so runs of the same viewpoint diverged. Only
        // the synthetic input below drives them.
        if (benchmark)
        {
            input.focused = false;
            input.keys.fill(0);
            input.hasRawMouse = false;
            if (input.hasCenter) input.cursor = input.center;
        }
        // Route viewer controls (see g_viewerCaptureStart): read straight from
        // the window, as benchmarks replace the input snapshot.
        static bool routePaused = false;
        static uint64_t routePausedFrames = 0;
        static bool viewerKeysDown[3]{};
        if (benchmarkRoute)
        {
            const bool focused = GetForegroundWindow() == window->GetHWND();
            const auto pressed = [&](int key, int slot) {
                const bool down = focused && (GetAsyncKeyState(key) & 0x8000) != 0;
                const bool edge = down && !viewerKeysDown[slot];
                viewerKeysDown[slot] = down;
                return edge;
            };
            const bool togglePause = pressed('P', 0);
            const bool step = pressed('N', 1);
            const bool capture = pressed('C', 2);
            if (togglePause)
            {
                routePaused = !routePaused;
                std::cout << "[viewer] " << (routePaused ? "paused" : "resumed") << " at frame "
                    << benchmarkFrame << std::endl;
            }
            if (capture && benchmarkStarted && benchmarkReady)
            {
                g_viewerCaptureEnd = benchmarkFrame + ViewerCaptureFrames;
                g_viewerCaptureStart = benchmarkFrame;
                std::cout << "[viewer] capturing frames " << benchmarkFrame << "-"
                    << benchmarkFrame + ViewerCaptureFrames - 1 << " (pause_<frame>.ppm)" << std::endl;
            }
            // Paused: the walk holds (each paused frame is added back), the
            // run is extended by as much; N lets one frame through.
            if (routePaused && benchmarkStarted && benchmarkReady && !step) ++routePausedFrames;
            if (routePaused)
                simulation.SetFlagOverlay(true, "PAUSED  -  P resume, N step, C capture 10 frames");
            else if (!flagButton)   // the hint only while it can be used (not in captures)
                simulation.SetFlagOverlay(focused, "P pause, C capture 10 frames");
        }
        // A route walk moves the camera itself, from the frame W would go
        // down, routeSpeed / 60 metres per frame (see GameBenchmarkOptions).
        std::optional<::Engine::Components::Camera::Pose> routePose;
        if (benchmarkRoute)
        {
            const uint64_t moveStart = uint64_t(benchmark->warmup) + 8u + routePausedFrames;
            const uint64_t walked = benchmarkStarted && benchmarkReady && benchmarkFrame > moveStart
                ? std::min<uint64_t>(benchmarkFrame - moveStart,
                    benchmark->driveForwardFrames ? benchmark->driveForwardFrames : UINT64_MAX) : 0u;
            routePose = benchmarkRoute->PoseAt(float(walked) * benchmark->routeSpeed / 60.f);
            if (benchmark->routeLookSway != 0.f)
            {
                const double angle = glm::radians(double(benchmark->routeLookSway)) *
                    std::sin(double(walked) * 2.0 * 3.14159265358979 /
                        double(std::max(8u, benchmark->routeLookPeriod)));
                const glm::dvec3 gaze = routePose->target - routePose->eye;
                const double c = std::cos(angle), s = std::sin(angle);
                routePose->target = routePose->eye +
                    glm::dvec3(c * gaze.x + s * gaze.z, gaze.y, -s * gaze.x + c * gaze.z);
            }
        }
        if (benchmark && !benchmark->shots.empty())
        {
            if (const size_t shot = benchmark->ShotAt(benchmarkFrame); shot != shotShown && benchmarkReady)
            {
                // A new pose: wait for its residency as the first one did.
                shotShown = shot;
                shotSwitchFrame = gameFrameCounter;
                benchmarkReady = false;
                benchmarkWaitStart = std::chrono::steady_clock::now();
                std::cout << "[shot] " << shot + 1 << "/" << benchmark->shots.size() << " "
                    << benchmark->shots[shot].name << std::endl;
            }
            routePose = shotPose(shotShown);
        }
        if (!tour.empty() && benchmarkReady)
        {
            if (const size_t stop = tourStopAt(benchmarkFrame); stop != tourShown)
            {
                // The next stop: its camera takes the view, held at its start
                // while the world around it loads (as at the first stop).
                simulation.QueueSceneEdit([from = tour[tourShown].name, to = tour[stop].name](Engine::Scene::Scene& scene) {
                    const auto pathCameraOf = [&scene](const std::string& name) {
                        auto* object = scene.FindObjectByName(name);
                        return object ? object->GetComponent<PathCamera>() : nullptr;
                    };
                    if (auto* pathCamera = pathCameraOf(from)) { pathCamera->held = false; pathCamera->ReleaseView(); }
                    if (auto* pathCamera = pathCameraOf(to)) { pathCamera->held = true; pathCamera->TakeView(); }
                });
                tourShown = stop;
                tourHeld = true;
                shotSwitchFrame = gameFrameCounter;
                benchmarkReady = false;
                benchmarkWaitStart = std::chrono::steady_clock::now();
                std::cout << "[tour] stop " << stop + 1 << "/" << tour.size() << " " << tour[stop].name << std::endl;
            }
            else if (tourHeld && benchmarkFrame >= benchmark->warmup)
            {
                // Loaded and warmed up: the camera moves on from its start.
                simulation.QueueSceneEdit([name = tour[tourShown].name](Engine::Scene::Scene& scene) {
                    if (auto* object = scene.FindObjectByName(name))
                        if (auto* pathCamera = object->GetComponent<PathCamera>()) pathCamera->held = false;
                });
                tourHeld = false;
            }
        }
        if (benchmark && !benchmarkRoute && benchmarkStarted && benchmarkReady &&
            (benchmark->driveForwardFrames || benchmark->lookYawPixels))
        {
            // Feed a reproducible click and W hold through the normal input
            // snapshot path without moving the host cursor or keyboard.
            input.focused = true;
            input.keys.fill(0);
            input.hasRawMouse = false; // the look is driven through the cursor
            if (input.hasCenter) input.cursor = input.center;
            const uint64_t clickStart = uint64_t(benchmark->warmup) + 5u;
            if (benchmarkFrame >= clickStart && benchmarkFrame < clickStart + 3u)
                input.keys[VK_LBUTTON] = static_cast<SHORT>(0x8000);
            const uint64_t moveStart = clickStart + 3u;
            if (benchmark->lookYawPixels && benchmarkFrame >= moveStart && input.hasCenter)
                input.cursor.x = input.center.x + benchmark->lookYawPixels;
            if (benchmarkFrame >= moveStart &&
                benchmarkFrame < moveStart + benchmark->driveForwardFrames)
            {
                input.keys['W'] = static_cast<SHORT>(0x8000);
                if (benchmark->driveBoost)
                {
                    input.keys[VK_CONTROL] = static_cast<SHORT>(0x8000);
                    input.keys[VK_LCONTROL] = static_cast<SHORT>(0x8000);
                }
            }
        }
        if (const float scale = desiredRenderScale(); scale != appliedRenderScale)
        {
            renderLoop.ApplyRenderScale(scale);
            appliedRenderScale = scale;
        }
        simulation.BeginUpdate(deltaTime, std::move(input),
            renderer->GetRenderWidth(), renderer->GetRenderHeight(), routePose);
        uint32_t previousOcclusionCulled = 0;
        // Pipelined: the simulation thread hands out the recording slot.
        if (width && height)
            previousOcclusionCulled = simulation.IsPipelined()
                ? renderLoop.LastOcclusionCulled() : renderLoop.BeginFrame();
        auto tick = simulation.FinishFrame(width && height,
            previousOcclusionCulled);
        // Every frame, not only benchmark ones: the performance overlay reads
        // it too (it showed 0 fps in normal play).
        tick.intervalMs = double(deltaTime) * 1000.0;
        if (benchmarkStarted && width && height && tick.hasFrame)
        {
            if (!benchmarkReady)
            {
                const auto& state = tick.benchmarkScene;
                residencyWaitMs = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - benchmarkWaitStart).count();
                benchmarkReady = state.camera && state.render.physicalDraws &&
                    state.render.submittedTriangles &&
                    (!benchmark->requireTerrain || state.terrains) &&
                    (!benchmark->requireStreamedCells || state.loadedCells) &&
                    state.farObjectsSettled && state.terrainReady &&
                    gameFrameCounter >= shotSwitchFrame + (shotSwitchFrame ? ShotSwitchFrames : 0);
                if (!benchmarkReady && residencyWaitMs >=
                    1000.0 * benchmark->residencyTimeoutSeconds)
                {
                    std::cerr << "Timed out waiting for benchmark scene residency (camera "
                        << state.camera << ", draws " << state.render.physicalDraws
                        << ", terrains " << state.terrains << ", loaded cells " << state.loadedCells
                        << ", far objects settled " << state.farObjectsSettled
                        << ", terrain ready " << state.terrainReady << " (" << state.terrainNotReady << ")"
                        << ": cells " << state.farObjectCells << ", queued " << state.farObjectQueuedCells
                        << ", blocks " << state.farObjectBlocks << ", preparing "
                        << state.farObjectPreparingBlocks << ")\n";
                    PostQuitMessage(2);
                }
            }
            if (benchmarkReady)
            {
                tick.flagged = flagPressed;
                // renderModeCycle: the view for this frame, by time since the first counted frame.
                if (!benchmark->renderModeCycle.empty())
                {
                    const auto now = std::chrono::steady_clock::now();
                    if (benchmarkFrame == 0) renderModeCycleStart = now;
                    const double seconds = std::chrono::duration<double>(now - renderModeCycleStart).count();
                    const size_t step = size_t(seconds / std::max(0.1, double(benchmark->renderModeSeconds)));
                    g_benchmarkRenderMode.store(benchmark->renderModeCycle[step % benchmark->renderModeCycle.size()],
                        std::memory_order_relaxed);
                }
                tick.renderMode = g_benchmarkRenderMode.load(std::memory_order_relaxed);
                if (!tour.empty())
                {
                    tick.tourStop = int(tourShown);
                    if (benchmarkFrame == benchmark->warmup + tour[tourShown].firstFrame)
                        tick.tourStopStarted = tour[tourShown].name;
                }
                tick.benchmarkFrame = benchmarkFrame++;
                tick.residencyWaitMs = residencyWaitMs;
            }
        }
        if (!benchmark || (!benchmark->driveForwardFrames && !benchmark->lookYawPixels))
            ::Engine::Core::ApplyNativeCursorRequests(tick.input);

        if (width && height && tick.hasFrame)
            renderLoop.Render(width, height, std::move(tick));
        if (benchmarkStarted && benchmarkFrame >
            uint64_t(benchmark->warmup) + benchmark->frames + routePausedFrames)
            PostQuitMessage(0);
    };

    // Keep the native window hidden until it has a rendered frame to show.
    splash.SetProgress(0.95f, L"Drawing game...");
    window->OnUpdate();
    // Reopen where the game was last left (keeping the configured size), or
    // where the splash was dragged to. Benchmarks keep no placement and are
    // never moved: placement clamps to the monitor's work area, which shrank
    // a 1920x1080 capture to 1520x873 when the splash sat on a smaller
    // (or DPI-scaled) monitor. Parts off screen still render.
    const int showCommand = benchmark ? SW_SHOWDEFAULT
        : splash.PlaceWindow(window->GetHWND(), false);
    // Benchmark and capture windows remember only where they were left (their
    // own key, so they do not disturb the game's): moved there by the top-left
    // corner, never resized or clamped, for the reason above.
    if (benchmark)
        if (const auto saved = ::Engine::Core::LoadWindowPlacement(L"GameCapture"))
            SetWindowPos(window->GetHWND(), nullptr, saved->bounds.left, saved->bounds.top, 0, 0,
                SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    window->SetPlacementKey(benchmark ? L"GameCapture" : L"Game");
    splash.HoldAboveMainWindow();
    window->Show(showCommand);
    // Hidden swap chains may discard Present, so submit a visible frame too.
    window->OnUpdate();
    splash.Close();
    benchmarkWaitStart = std::chrono::steady_clock::now();
    benchmarkStarted = benchmark != nullptr;
    const int result = window->Run();
    // Shutdown can take seconds without pumping messages; hide the window
    // so Windows does not ghost it as "Not Responding" meanwhile.
    ShowWindow(window->GetHWND(), SW_HIDE);
    simulation.Stop();
    if (auto* game = scene.GetGame()) game->CancelPendingSceneLoad();
    scene.FenceBackgroundWork();
    renderLoop.Stop();
    const bool benchmarkValid = !gameBenchmark || gameBenchmark->Finish();
    scene.SetBeforeGpuResourceDestruction({});
    return benchmarkValid ? result : 2;
}
}
