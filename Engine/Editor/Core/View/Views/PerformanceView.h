#pragma once
#include "pch.h"
#include "Editor/Core/View/IEditorPanel.h"
#include "Editor/UI/IEditorUi.h"
#include <array>
#include <chrono>
#include <deque>
#include <condition_variable>
#include <mutex>
#include <thread>
#include "Core/Rendering/Diagnostics/RenderPerformance.h"
#include "Editor/Diagnostics/PerformanceMetrics.h"
#include "Editor/Diagnostics/EditorFrameProfiler.h"
#include "Core/Graphics/IGraphicsContext.h"
#include "Core/Serialization/Json.h"

namespace Engine::Scene { class Scene; }
namespace Engine::Renderers { class IEditorRenderer; }

namespace Engine::Editor
{
class PerformanceRecording;
struct PerformanceCoreLoad
{
    float user = 0.f;
    float kernel = 0.f;
};

struct PerformanceGpuEngineLoad
{
    std::string id;
    uint32_t category = 0;
    float usage = 0.f;
};

struct PerformanceSnapshot
{
    float cpuUser = 0.f;
    float cpuKernel = 0.f;
    float processCpuPercent=0.f, processCpuCores=0.f, mainThreadCpuPercent=0.f;
    std::vector<PerformanceCoreLoad> cores;
    uint64_t memoryTotal = 0;
    uint64_t memoryUsed = 0;
    uint64_t processMemory = 0;
    uint64_t systemCache = 0;
    uint64_t commitUsed = 0;
    uint64_t commitLimit = 0;
    std::array<float, 6> gpuEngines{};
    std::vector<PerformanceGpuEngineLoad> gpuEngineInstances;
    uint64_t gpuMemoryUsed = 0;
    uint64_t gpuMemoryBudget = 0;
};

struct PerformanceHardware
{
    std::string cpuName = "Unknown CPU";
    std::string gpuName = "Unknown GPU";
    uint32_t physicalCores = 0;
    uint32_t logicalCores = 0;
    uint32_t cpuMHz = 0;
    std::array<uint64_t, 4> cacheBytes{};
    uint64_t installedMemory = 0;
    uint64_t dedicatedVideoMemory = 0;
    uint64_t sharedVideoMemory = 0;
};

class PerformanceView final : public IEditorPanel
{
public:
    PerformanceView(Engine::Scene::Scene* scene,
        std::shared_ptr<PerformanceRecording> recording = {});
    ~PerformanceView() override;
    void DrawPanel(IEditorUi& ui) override;
    bool IsRecording() const;
    void StartRecording();
    void StopRecording();
    const std::string& GetRecordingPath() const { return m_recordingPath; }     // the running or last one
    const std::string& GetRecordingError() const { return m_recordingError; }
    // Keeps the counters running while the panel is closed.
    void SetSampling(bool sampling) { m_sampling = sampling; }
    bool NeedsFrames() const { return IsOpen() || KeepWhenClosed(); }
    bool KeepWhenClosed() const override { return m_sampling || IsRecording(); }
    // Frame, CPU, GPU and memory figures: frames since ResetFrameStatistics (at
    // most the last MaximumMeasuredFrames), the counters as last sampled.
    void ResetFrameStatistics() { m_measuredFrames.clear(); m_measuredGpu.clear(); m_measuredMainCpuMs = 0.; }
    Engine::Serialization::JsonValue GetFigures() const;
    Engine::Scene::Scene* GetScene() const { return m_scene; }
    void SetScene(Engine::Scene::Scene* scene) { m_scene = scene; }
    void SetFrameTimings(const EditorFrameProfileSample& sample,
        Renderers::IEditorRenderer* renderer);
    // "Count GPU work" was toggled in the panel since the last call: the
    // owner saves it (ProjectSettings::editorCountGpuWorkload) and applies it.
    bool TakeCountGpuWorkChange(bool& enabled);

private:
    class Sampler;
    void Refresh(float frameRate);
    void DrawOverview(IEditorUi& ui, float frameRate);
    void DrawCoreGrid(IEditorUi& ui);
    void DrawGpuEngineGrid(IEditorUi& ui);
    void DrawHardware(IEditorUi& ui);
    void DrawShadows(IEditorUi& ui);
    void DrawTimings(IEditorUi& ui);
    // Visibility funnel (RenderVisibilityFunnel) and GPU work counters.
    void DrawVisibility(IEditorUi& ui);
    void DrawRecording(IEditorUi& ui);
    void RecordSnapshot(float frameRate);
    void DrawMetric(IEditorUi& ui, const char* id, const char* title,
        const EditorUiPercentageSegment* segments, size_t count,
        const std::deque<float>& history, EditorUiColor historyColor);

    std::thread m_samplerWorker;
    std::mutex m_samplerMutex;
    std::condition_variable m_samplerWake;
    bool m_stopSampler = false;
    bool m_samplerActive = true;
    uint64_t m_samplerVersion = 0;
    uint64_t m_appliedSamplerVersion = 0;
    PerformanceSnapshot m_pendingSnapshot;
    PerformanceHardware m_pendingHardware;
    PerformanceSnapshot m_snapshot;
    PerformanceHardware m_hardware;
    FrameRateWindow m_editorFrameRate, m_submissionRate;
    bool m_submissionRateValid = false;
    double m_mainCpuMs=0, m_workerCpuMs=0, m_mainNonRunningMs=0, m_idleWaitMs=0, m_pacingMs=0;
    float m_lastUiFrameRate=0;
    float m_displayFrameRate = 0.f;
    double m_lastPanelDrawMs = 0.0;
    double m_lastCounterSampleMs = 0.0;
    double m_pendingCounterSampleMs = 0.0;
    std::deque<float> m_cpuHistory;
    std::deque<float> m_memoryHistory;
    std::deque<float> m_gpuHistory;
    std::deque<float> m_gpuMemoryHistory;
    std::deque<float> m_frameHistory;
    int m_visualMode = 0;
    Engine::Scene::Scene* m_scene = nullptr;
    std::shared_ptr<PerformanceRecording> m_recording;
    std::string m_recordingPath;
    std::string m_recordingError;
    struct TimingValue { const char* label; double milliseconds; };
    std::vector<TimingValue> m_frameTimings;
    std::vector<EditorFrameProfileSample::UiPanel> m_uiPanels;
    std::array<EditorFrameProfileSample::StageWork,5> m_stageWork{};
    double m_frameLatencyMs=0;
    std::vector<TimingValue> m_updateTimings;
    std::vector<TimingValue> m_renderTimings;
    std::vector<TimingValue> m_gpuQueryTimings;
    std::vector<TimingValue> m_gpuTimings;
    bool m_gpuTimingsValid = false;
    bool m_hasFrameTimings = false;
    Engine::Rendering::RenderCpuTimings m_renderCpu;
    static constexpr size_t MaximumMeasuredFrames = 100000;
    bool m_sampling = false;
    std::vector<double> m_measuredFrames, m_measuredGpu;    // ms
    double m_measuredMainCpuMs = 0.;
    std::deque<double> m_frameIntervals;
    double m_frameIntervalTotal=0, m_statisticsElapsed=0;
    FrameStatistics m_frameStatistics;
    double m_gpuTotalMs=0;
    uint64_t m_gpuSampleId=0;
    uint32_t m_gpuRegions=0;
    Engine::Graphics::NativeSubmissionTimings m_nativeTimings;
    bool m_nativeTimingRequested=false,m_nativeTimingChange=false;
    // Latest resolved GPU work counters (FrameTimingTelemetry::gpuWorkload).
    std::array<Engine::Graphics::FrameTimingTelemetry::Workload,
        static_cast<size_t>(Engine::Graphics::GpuTimingStage::Count)> m_gpuWorkload{};
    bool m_gpuWorkloadValid=false;
    uint64_t m_viewPixels=0;
    bool m_countGpuWork=false,m_countGpuWorkChange=false;
};
}
