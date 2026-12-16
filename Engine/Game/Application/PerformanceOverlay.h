#pragma once

#include "Core/Scene/Scene.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <deque>
#include <memory>
#include <mutex>
#include <vector>

namespace Engine::Game
{
// Live performance overlay in the top right of the standalone game: a line
// graph of frame time, GPU time, main-thread CPU time and update time, with
// guide lines at 100 / 80 / 60 fps; under it a graph of whole-machine CPU and
// GPU usage (%, as Task Manager); stacked bars of where the frame goes
// (simulation thread, shadow worker, GPU stages) on one millisecond scale,
// each with its five biggest parts named; counts (triangles, draws,
// instances, placements tested); and memory against its budgets (system RAM
// and commit, VRAM, textures) as bars.
// Its UI is ordinary runtime-only scene objects
// (Canvas, UIObject, UIImage, UIText, UILineGraph), so the same graph can be
// built in the editor. Shown when the project setting
// `showPerformanceOverlay` is on; F3 toggles it.
class SystemUsageSampler;

class PerformanceOverlay
{
public:
    struct Sample
    {
        double frameMs = 0.0;          // interval since the last frame
        double gpuMs = 0.0;            // sum of the timed GPU stages
        double gpuTerrainMs = 0.0, gpuGrassMs = 0.0, gpuCullMs = 0.0, gpuOpaqueMs = 0.0;
        double gpuShadowMs = 0.0, gpuSkyCloudsMs = 0.0;
        double updateMs = 0.0, prepareMs = 0.0, cameraRecordMs = 0.0, shadowRecordMs = 0.0;
        // Whole command recording on the simulation thread (camera, and the
        // shadow pass when it is not on a worker), and the render thread's
        // wait for the simulation thread's packet.
        double recordMs = 0.0, prepareWaitMs = 0.0;
        double renderThreadMs = 0.0;
        // Pipelined frame (B1): recording runs on its own job, beside the
        // next update, so it is not simulation-thread time; the update's
        // waits for it (fences inside the update) are idle, not work.
        bool pipelined = false;
        double fenceWaitMs = 0.0;
        // Simulation-thread busy time: update and preparation (and the
        // recording when it runs on this thread), without the fence waits.
        double SimMs() const
        {
            return std::max(0.0, updateMs - fenceWaitMs) + prepareMs + (pipelined ? 0.0 : recordMs);
        }
        // Every GpuTimingStage, by index.
        double gpuStageMs[16] = {};
        uint32_t width = 0, height = 0;
        bool gpuValid = false;
    };

    void SetEnabled(bool enabled) { m_enabled.store(enabled); }
    bool IsEnabled() const { return m_enabled.load(); }
    void Toggle() { m_enabled.store(!m_enabled.load()); }
    // Canvas units to leave free above the panel (the flicker flag button).
    void SetTopOffset(float offset) { m_topOffset = offset; }
    // The whole panel's size, 1 = as designed. Simulation thread.
    void SetScale(float scale) { m_scale = std::clamp(scale, .25f, 2.f); }

    // Render thread: one sample per presented frame.
    void Push(const Sample& sample);
    // Simulation thread, during the update: builds the UI the first time
    // (and after a scene load removed it), feeds the graph, refreshes text.
    void Update(Engine::Scene::Scene& scene);

private:
    float m_scale = 1.f;
    // Once a second: samples the memory banks into the memory rows.
    void UpdateMemory(Engine::Scene::Scene& scene);
    // Each update: folds the renderer's last CPU sections and counts into
    // the running averages.
    void SampleDetail(Engine::Scene::Scene& scene);
    // Refreshes the stacked bars and their top-part legends.
    void UpdateBars(Engine::Scene::Scene& scene);
    void Average(size_t slot, double value);

    // A stacked bar: one fill image per segment (stacked by z order), and
    // swatch + text pairs naming the biggest segments.
    struct Bar
    {
        Engine::Scene::Scene::ObjectId title{};
        std::vector<Engine::Scene::Scene::ObjectId> segments, swatches, names;
    };
    Bar m_bars[3];
    // Running averages (exponential, per frame), by slot.
    std::vector<double> m_average;
    std::vector<bool> m_averageSet;

    std::atomic<bool> m_enabled{ false };
    std::mutex m_mutex;
    std::vector<Sample> m_pending;
    std::deque<Sample> m_window;   // the graph's span of samples, for statistics
    Engine::Scene::Scene::ObjectId m_rootId{};
    Engine::Scene::Scene::ObjectId m_graphId{};
    Engine::Scene::Scene::ObjectId m_usageGraphId{};   // whole-machine CPU / GPU %
    // Value texts: header (fps, frame line), legend values, metric cells.
    std::vector<Engine::Scene::Scene::ObjectId> m_valueIds;
    // Memory rows: value text and bar fill (UIImage fillAmount) per row.
    std::vector<Engine::Scene::Scene::ObjectId> m_memoryTextIds, m_memoryBarIds;
    double m_textAgeMs = 1.e9;
    double m_memoryAgeMs = 1.e9;
    // Usage for the header: the whole machine's CPU and GPU as Task Manager
    // shows them (sampled on their own thread, started with the first
    // header), and the simulation thread's busy share between refreshes.
    std::string SampleCpu();
    std::shared_ptr<SystemUsageSampler> m_usage;
    uint64_t m_cpuThreadTicks = 0;
    std::chrono::steady_clock::time_point m_cpuSampled{};
    float m_topOffset = 0.f;
    bool m_shown = false;
};
}
