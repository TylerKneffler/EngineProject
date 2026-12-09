#include "Game/Application/PerformanceOverlay.h"

#include "Core/Components/Materials/Texture.h"
#include "Core/Components/UI/Canvas.h"
#include "Core/Components/UI/UIImage.h"
#include "Core/Components/UI/UILineGraph.h"
#include "Core/Components/UI/UIObject.h"
#include "Core/Components/UI/UIText.h"
#include "Core/Graphics/IGraphicsContext.h"
#include "Core/Rendering/Lod/DetailBudget.h"
#include "Core/Rendering/RenderSystem.h"
#include "Core/Rendering/SceneRenderer.h"
#include "Core/Runtime/Game.h"
#include "Core/Scene/Object.h"

#include <algorithm>
#include <cstdio>
#include <string>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>
#pragma comment(lib, "pdh.lib")
#pragma comment(lib, "psapi.lib")
#include <condition_variable>
#include <thread>
#include <unordered_map>

namespace Engine::Game
{
namespace
{
// Layout in canvas units (1080 high, y down: anchor y 0 is the top).
constexpr float PanelWidth = 720.f, Margin = 16.f, Pad = 16.f;
constexpr float HeaderHeight = 50.f, GraphHeight = 80.f, LegendHeight = 32.f;
constexpr float CellLabelHeight = 24.f, CellValueHeight = 32.f, RowGap = 10.f;
constexpr int CellsPerRow = 6;
// Usage graph under the frame-time graph: whole-machine CPU and GPU %.
constexpr float UsageGraphHeight = 60.f;
// Memory section: two columns, one group each (header + two rows); a row is
// a label and value line over a thin bar of used / budget.
constexpr float GroupHeaderHeight = 24.f, MemoryLineHeight = 24.f, BarHeight = 5.f, MemoryRowGap = 6.f;
constexpr float MemoryRowHeight = MemoryLineHeight + BarHeight + MemoryRowGap;
constexpr float MemoryLabelWidth = 100.f, ColumnGap = 24.f;
constexpr float MemoryHeight = GroupHeaderHeight + 2.f * MemoryRowHeight;
// Stacked bars: title left of the bar, the biggest parts named beneath.
constexpr float StackTitleWidth = 170.f, StackHeight = 20.f, StackLegendHeight = 24.f, StackGap = 8.f;
constexpr float StackBlockHeight = StackHeight + 4.f + StackLegendHeight + StackGap;
constexpr size_t StackLegendSlots = 5;
constexpr float PanelHeight = Pad + HeaderHeight + 6.f + GraphHeight + 6.f + LegendHeight + RowGap +
    UsageGraphHeight + 6.f + LegendHeight + RowGap + 3.f * StackBlockHeight + 2.f * (CellLabelHeight + CellValueHeight + RowGap) + MemoryHeight + Pad;
constexpr size_t GraphSamples = 300;
// Running averages: weight of the newest frame.
constexpr double AverageWeight = 0.05;

const glm::vec3 White { 0.96f, 0.96f, 0.96f };
const glm::vec3 Grey { 0.75f, 0.77f, 0.8f };
struct SeriesStyle { const char* name; glm::vec3 color; };
// The graph's series, all milliseconds per frame (top 25 ms): frame, GPU,
// the simulation thread's chain (update + prepare + record), update. Not
// usage: the header's CPU/GPU percentages are the whole machine's.
const SeriesStyle Series[] = {
    { "FRAME", { 1.f, 1.f, 1.f } },
    { "GPU", { 0.35f, 0.92f, 0.42f } },
    { "SIM THREAD", { 1.f, 0.64f, 0.22f } },
    { "UPDATE", { 0.38f, 0.76f, 1.f } },
};
// The usage graph's series: whole-machine percentages (0-100), as Task Manager.
const SeriesStyle UsageSeries[] = {
    { "CPU", { 0.55f, 0.78f, 1.f } },
    { "GPU", { 0.35f, 0.92f, 0.42f } },
};
// Count cells: two rows of six, label above value.
const char* const CellLabels[2][CellsPerRow] = {
    { "TRIANGLES", "DRAWS", "INSTANCES", "SHADOW DRAWS", "VISIBLE ITEMS", "PLACEMENTS" },
    { "TERRAIN TRIS", "OBJECTS", "RENDER THR", "SIM WAIT", "> 33 MS", "> 50 MS" },
};

// Running-average slots: per-frame values from the render thread's samples,
// then the renderer's CPU sections and counts read on the simulation thread.
enum Average : size_t
{
    AvgFrame, AvgUpdate, AvgPrepare, AvgRecord, AvgShadow, AvgRenderThread, AvgPrepareWait,
    AvgGpu0, AvgGpuEnd = AvgGpu0 + 16,
    AvgUpdateObjects = AvgGpuEnd, AvgPhysics, AvgPrefabs, AvgGraphics, AvgItems, AvgTransforms,
    AvgCull, AvgMaterial, AvgSubmit, AvgBatch, AvgUpload,
    AvgShadowPrepare, AvgShadowCull, AvgShadowUpload, AvgShadowSubmit,
    AvgTriangles, AvgDraws, AvgInstances, AvgShadowDraws, AvgVisible, AvgPlacements, AvgTerrainTriangles,
    AvgObjects, AverageCount
};
static_assert(size_t(Engine::Graphics::GpuTimingStage::Count) <= 16, "Sample::gpuStageMs holds 16 stages");

// Stacked bar segments, in drawing order (left to right); the last is idle.
struct Part { const char* name; glm::vec3 color; };
const glm::vec3 IdleColor { 0.24f, 0.24f, 0.27f };
// Simulation thread: update, scene preparation, command recording.
const Part MainParts[] = {
    { "UPD OBJECTS", { 0.38f, 0.76f, 1.f } }, { "PHYSICS", { 0.25f, 0.48f, 0.95f } },
    { "UPD OTHER", { 0.58f, 0.62f, 0.88f } },
    { "PREFABS", { 1.f, 0.62f, 0.2f } }, { "GFX PREP", { 1.f, 0.86f, 0.3f } },
    { "ITEMS", { 0.92f, 0.42f, 0.14f } }, { "TRANSFORMS", { 0.86f, 0.72f, 0.5f } },
    { "PREP OTHER", { 0.68f, 0.48f, 0.28f } },
    { "CULL", { 0.95f, 0.3f, 0.6f } }, { "MATERIALS", { 0.76f, 0.42f, 0.98f } },
    { "SUBMIT", { 1.f, 0.34f, 0.34f } }, { "BATCHING", { 0.52f, 0.34f, 0.82f } },
    { "UPLOAD", { 0.98f, 0.62f, 0.78f } }, { "REC OTHER", { 0.62f, 0.3f, 0.46f } },
    // Frame interval past the three sections: handoff waits, untimed work.
    { "WAIT", IdleColor },
};
// Shadow pass, recorded on a worker beside the camera.
const Part ShadowParts[] = {
    { "PREPARE", { 1.f, 0.62f, 0.2f } }, { "CULL", { 0.95f, 0.3f, 0.6f } },
    { "UPLOAD", { 0.98f, 0.62f, 0.78f } }, { "SUBMIT", { 1.f, 0.34f, 0.34f } },
    { "OTHER", { 0.62f, 0.3f, 0.46f } }, { "IDLE", IdleColor },
};
// GPU stages.
const Part GpuParts[] = {
    { "OPAQUE", { 0.35f, 0.92f, 0.42f } }, { "SHADOW", { 0.16f, 0.58f, 0.3f } },
    { "INST CULL", { 0.92f, 0.86f, 0.3f } }, { "TERRAIN", { 0.7f, 0.52f, 0.32f } },
    { "GRASS", { 0.62f, 1.f, 0.2f } }, { "TREES", { 0.14f, 0.76f, 0.62f } },
    { "TRANSPARENT", { 0.42f, 0.8f, 1.f } }, { "SKY+CLOUDS", { 0.62f, 0.7f, 1.f } },
    { "AO", { 0.82f, 0.82f, 0.82f } }, { "OTHER", { 0.62f, 0.42f, 0.62f } },
    { "IDLE", IdleColor },
};
struct BarStyle { const char* title; const Part* parts; size_t count; };
const BarStyle Bars[] = {
    { "SIM THREAD", MainParts, std::size(MainParts) },
    { "SHADOW WORKER", ShadowParts, std::size(ShadowParts) },
    { "GPU", GpuParts, std::size(GpuParts) },
};

// "12.3M": counts in thousands, millions, billions.
std::string Count(double value)
{
    char buffer[32];
    if (value >= 1.e9) std::snprintf(buffer, sizeof(buffer), "%.2fB", value / 1.e9);
    else if (value >= 1.e6) std::snprintf(buffer, sizeof(buffer), "%.1fM", value / 1.e6);
    else if (value >= 1.e4) std::snprintf(buffer, sizeof(buffer), "%.0fK", value / 1.e3);
    else std::snprintf(buffer, sizeof(buffer), "%.0f", value);
    return buffer;
}

// Splits `total` into the measured pieces and a remainder (appended):
// pieces measured on other threads or overlapping can sum past the total,
// then they are scaled down to fit and the remainder is zero.
std::vector<double> Split(double total, std::vector<double> pieces)
{
    double sum = 0.0;
    for (double& piece : pieces) sum += (piece = std::max(piece, 0.0));
    if (sum > total && sum > 0.0)
        for (double& piece : pieces) piece *= total / sum;
    pieces.push_back(std::max(total - sum, 0.0));
    return pieces;
}

// Memory groups, one per column: SYSTEM | GPU.
struct MemoryGroup { const char* name; const char* rows[2]; };
const MemoryGroup MemoryGroups[] = {
    // VIRTUAL MEM: committed memory (process | system charge against the
    // commit limit, RAM + page file), Task Manager's "virtual memory".
    { "SYSTEM", { "RAM", "VIRTUAL MEM" } },
    { "GPU", { "VRAM", "TEXTURES" } },
};
enum MemoryRow : size_t { RamRow, CommitRow, VramRow, TextureRow, MemoryRowCount };
const glm::vec3 GroupColor { 0.55f, 0.78f, 1.f };
const glm::vec3 BarTrack { 0.16f, 0.16f, 0.18f };

std::string Bytes(uint64_t bytes)
{
    constexpr double MiB = 1024.0 * 1024.0;
    const double mib = double(bytes) / MiB;
    char buffer[32];
    if (mib >= 1000.0) std::snprintf(buffer, sizeof(buffer), "%.1f GB", mib / 1024.0);
    else std::snprintf(buffer, sizeof(buffer), "%.0f MB", mib);
    return buffer;
}

// "used / budget"; the budget's unit only once when both share it.
std::string UsedOf(uint64_t used, uint64_t budget)
{
    if (!budget) return Bytes(used);
    std::string a = Bytes(used), b = Bytes(budget);
    if (a.size() > 3 && b.size() > 3 && a.substr(a.size() - 3) == b.substr(b.size() - 3))
        a.resize(a.size() - 3);
    return a + " / " + b;
}

// Bar colour by fill: green, amber from 75 %, red from 90 %.
glm::vec3 BarColor(float share)
{
    return share >= .9f ? glm::vec3(1.f, .32f, .28f)
        : share >= .75f ? glm::vec3(1.f, .7f, .25f) : glm::vec3(.35f, .85f, .45f);
}

// Value text slots in m_valueIds.
enum Slot : size_t { FpsSlot, FrameSlot, LegendSlot0, UsageSlot0 = LegendSlot0 + 4, CellSlot0 = UsageSlot0 + 2,
    SlotCount = CellSlot0 + 2 * CellsPerRow };

Engine::Core::Object* AddChild(Engine::Scene::Scene& scene, Engine::Core::Object* parent, const char* name)
{
    auto* object = scene.AddObject(name);
    object->runtimeOnly = true;
    if (parent) scene.SetParentLocal(object, parent);
    return object;
}

// A rect at (x, y) from its parent's top left, of the given size.
Engine::Components::UIObject* TopLeft(Engine::Core::Object* object, float x, float y, float width, float height, int zOrder)
{
    auto* rect = object->AddComponent<Engine::Components::UIObject>();
    rect->anchorMin = rect->anchorMax = { 0.f, 0.f, 0.f };
    rect->pivot = { 0.f, 0.f, 0.f };
    rect->anchoredPosition = { x, y, 0.f };
    rect->sizeDelta = { width, height, 0.f };
    rect->zOrder = zOrder;
    return rect;
}

Engine::Components::UIText* Text(Engine::Core::Object* object, float size, glm::vec3 color, const char* alignment = "Left")
{
    auto* text = object->AddComponent<Engine::Components::UIText>();
    text->fontSize = size;
    text->color = color;
    text->horizontalAlignment = alignment;
    text->verticalAlignment = "Center";
    text->overflow = "Clip";
    text->text.clear();
    return text;
}

double Percentile(std::vector<double> values, double share)
{
    if (values.empty()) return 0.0;
    const size_t index = std::min(values.size() - 1, size_t(share * double(values.size() - 1) + .5));
    std::nth_element(values.begin(), values.begin() + index, values.end());
    return values[index];
}

std::string Number(const char* pattern, double value)
{
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), pattern, value);
    return buffer;
}
}

// Whole-machine CPU and GPU utilisation, read the way Task Manager reads them
// (Windows performance counters), every half second on a thread of its own: a
// collection over every GPU engine instance of every process can take
// milliseconds. Values are percentages, or -1 before the first sample or when
// the counter is unavailable.
class SystemUsageSampler
{
public:
    SystemUsageSampler() : m_thread([this] { Run(); }) {}
    ~SystemUsageSampler()
    {
        { std::lock_guard lock(m_mutex); m_stop = true; }
        m_wake.notify_all();
        m_thread.join();
    }
    SystemUsageSampler(const SystemUsageSampler&) = delete;
    SystemUsageSampler& operator=(const SystemUsageSampler&) = delete;
    float Cpu() const { return m_cpu.load(std::memory_order_relaxed); }
    float Gpu() const { return m_gpu.load(std::memory_order_relaxed); }

private:
    std::atomic<float> m_cpu{ -1.f }, m_gpu{ -1.f };
    std::mutex m_mutex;
    std::condition_variable m_wake;
    bool m_stop = false;
    std::thread m_thread; // last: starts once the members above exist

    void Run()
    {
        PDH_HQUERY query = nullptr;
        PDH_HCOUNTER cpuCounter = nullptr, gpuCounter = nullptr;
        if (PdhOpenQueryW(nullptr, 0, &query) == ERROR_SUCCESS)
        {
            // Task Manager's CPU figure: processor utility (time scaled by
            // the clock's share of base frequency), capped at 100.
            if (PdhAddEnglishCounterW(query, L"\\Processor Information(_Total)\\% Processor Utility", 0, &cpuCounter) != ERROR_SUCCESS)
                cpuCounter = nullptr;
            if (PdhAddEnglishCounterW(query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &gpuCounter) != ERROR_SUCCESS)
                gpuCounter = nullptr;
            if (!cpuCounter && !gpuCounter) { PdhCloseQuery(query); query = nullptr; }
            else PdhCollectQueryData(query);
        }
        // Without the utility counter: busy time over all processors.
        const auto ticks = [](const FILETIME& time) { return (uint64_t(time.dwHighDateTime) << 32) | time.dwLowDateTime; };
        uint64_t previousIdle = 0, previousTotal = 0;
        std::vector<unsigned char> buffer;
        std::unordered_map<std::wstring, double> engines;
        for (;;)
        {
            {
                std::unique_lock lock(m_mutex);
                if (m_wake.wait_for(lock, std::chrono::milliseconds(500), [&] { return m_stop; })) break;
            }
            if (query && PdhCollectQueryData(query) == ERROR_SUCCESS)
            {
                PDH_FMT_COUNTERVALUE value{};
                if (cpuCounter && PdhGetFormattedCounterValue(cpuCounter, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100,
                        nullptr, &value) == ERROR_SUCCESS && value.CStatus == PDH_CSTATUS_VALID_DATA)
                    m_cpu = float(std::clamp(value.doubleValue, 0.0, 100.0));
                // Task Manager's GPU figure: each engine's utilisation summed
                // over the processes using it, then the busiest engine.
                DWORD size = 0, count = 0;
                if (gpuCounter && PdhGetFormattedCounterArrayW(gpuCounter, PDH_FMT_DOUBLE, &size, &count, nullptr) == PDH_MORE_DATA)
                {
                    buffer.resize(size);
                    auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer.data());
                    if (PdhGetFormattedCounterArrayW(gpuCounter, PDH_FMT_DOUBLE, &size, &count, items) == ERROR_SUCCESS)
                    {
                        // Instance: pid_<n>_luid_<a>_<b>_phys_<n>_eng_<n>_engtype_<type>.
                        engines.clear();
                        for (DWORD index = 0; index < count; ++index)
                        {
                            if (items[index].FmtValue.CStatus != PDH_CSTATUS_VALID_DATA || !items[index].szName) continue;
                            const std::wstring name(items[index].szName);
                            const size_t engine = name.find(L"luid_");
                            engines[engine == std::wstring::npos ? name : name.substr(engine)] += items[index].FmtValue.doubleValue;
                        }
                        double busiest = 0.0;
                        for (const auto& [engine, utilisation] : engines) busiest = std::max(busiest, utilisation);
                        m_gpu = float(std::clamp(busiest, 0.0, 100.0));
                    }
                }
            }
            if (!cpuCounter)
            {
                FILETIME idle{}, kernel{}, user{};
                if (GetSystemTimes(&idle, &kernel, &user))
                {
                    const uint64_t idleTicks = ticks(idle), total = ticks(kernel) + ticks(user); // kernel includes idle
                    if (previousTotal && total > previousTotal)
                        m_cpu = float(std::clamp(100.0 * (1.0 - double(idleTicks - previousIdle) /
                            double(total - previousTotal)), 0.0, 100.0));
                    previousIdle = idleTicks; previousTotal = total;
                }
            }
        }
        if (query) PdhCloseQuery(query);
    }
};

std::string PerformanceOverlay::SampleCpu()
{
    if (!m_usage) m_usage = std::make_shared<SystemUsageSampler>();
    const auto percent = [](const char* label, float value) {
        return value < 0.f ? std::string("   ") + label + " --" : Number((std::string("   ") + label + " %.0f%%").c_str(), value);
    };
    std::string text = percent("CPU", m_usage->Cpu()) + percent("GPU", m_usage->Gpu());
    const auto ticks = [](const FILETIME& time) { return (uint64_t(time.dwHighDateTime) << 32) | time.dwLowDateTime; };
    FILETIME creation{}, exit{}, kernel{}, user{};
    if (!GetThreadTimes(GetCurrentThread(), &creation, &exit, &kernel, &user)) return text;
    const uint64_t thread = ticks(kernel) + ticks(user);
    const auto now = std::chrono::steady_clock::now();
    if (m_cpuSampled.time_since_epoch().count() && thread >= m_cpuThreadTicks)
    {
        // 100 ns ticks over the elapsed wall time.
        const double elapsed = std::chrono::duration<double>(now - m_cpuSampled).count() * 1.e7;
        if (elapsed > 0.0)
            text += Number("   SIM %.0f%%", std::clamp(100.0 * double(thread - m_cpuThreadTicks) / elapsed, 0.0, 100.0));
    }
    m_cpuThreadTicks = thread; m_cpuSampled = now;
    return text;
}

void PerformanceOverlay::UpdateMemory(Engine::Scene::Scene& scene)
{
    using namespace Engine::Components;
    struct Row { std::string text; float share = 0.f; };
    std::vector<Row> rows(MemoryRowCount);
    const auto usedOf = [](uint64_t used, uint64_t budget) {
        return Row{ UsedOf(used, budget), budget ? float(double(used) / double(budget)) : 0.f };
    };

    // System: the process's working set and private commit (its virtual
    // memory), bars the whole system's RAM and commit charge against the
    // physical memory and the commit limit.
    MEMORYSTATUSEX system{};
    system.dwLength = sizeof(system);
    PROCESS_MEMORY_COUNTERS_EX process{};
    process.cb = sizeof(process);
    const bool haveSystem = GlobalMemoryStatusEx(&system) != FALSE;
    const bool haveProcess = GetProcessMemoryInfo(GetCurrentProcess(),
        reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&process), sizeof(process)) != FALSE;
    if (haveSystem)
    {
        const uint64_t ramUsed = system.ullTotalPhys - system.ullAvailPhys;
        const uint64_t commitUsed = system.ullTotalPageFile - system.ullAvailPageFile;
        rows[RamRow] = usedOf(ramUsed, system.ullTotalPhys);
        rows[CommitRow] = usedOf(commitUsed, system.ullTotalPageFile);
        if (haveProcess)
        {
            rows[RamRow].text = Bytes(process.WorkingSetSize) + "  |  SYS " + rows[RamRow].text;
            rows[CommitRow].text = Bytes(process.PrivateUsage) + "  |  SYS " + rows[CommitRow].text;
        }
    }

    // GPU: local video memory against the OS budget; streamed textures
    // against the texture budget (none when the budget is off).
    const auto video = Engine::Rendering::DetailBudget::SampleVideoMemory();
    rows[VramRow] = video.budgetBytes ? usedOf(video.usageBytes, video.budgetBytes) : Row{ "n/a" };
    const auto streaming = Texture::GetStreamingSnapshot();
    const auto textureBudget = Engine::Rendering::DetailBudget::Get().GetTextureBudgetStatus();
    const uint64_t textureLimit = streaming.budgetBytes ? streaming.budgetBytes : textureBudget.budgetBytes;
    rows[TextureRow] = usedOf(std::max(streaming.allocatedBytes, textureBudget.textureBytes), textureLimit);
    if (!textureLimit) rows[TextureRow].text += "   NO BUDGET";

    for (size_t row = 0; row < MemoryRowCount && row < m_memoryTextIds.size(); ++row)
    {
        if (auto* object = scene.FindObjectById(m_memoryTextIds[row]))
            if (auto* text = object->GetComponent<UIText>(); text && text->text != rows[row].text)
                text->text = rows[row].text;
        if (auto* object = scene.FindObjectById(m_memoryBarIds[row]))
            if (auto* image = object->GetComponent<UIImage>())
            {
                image->fillAmount = std::clamp(rows[row].share, 0.f, 1.f);
                image->color = BarColor(rows[row].share);
            }
    }
}

void PerformanceOverlay::Average(size_t slot, double value)
{
    if (m_average.size() != AverageCount)
    {
        m_average.assign(AverageCount, 0.0);
        m_averageSet.assign(AverageCount, false);
    }
    if (!m_averageSet[slot]) m_average[slot] = value, m_averageSet[slot] = true;
    else m_average[slot] += AverageWeight * (value - m_average[slot]);
}

void PerformanceOverlay::SampleDetail(Engine::Scene::Scene& scene)
{
    // The last recorded frame's sections and counts (this thread records).
    const auto& renderer = Engine::Rendering::RenderSystem::For(scene);
    const auto& r = renderer.GetLastRenderCpuTimings();
    const auto& p = renderer.GetLastPrepareTimings();
    const auto& shadow = renderer.GetLastShadowCpuTiming();
    const auto update = scene.GetGame()
        ? scene.GetGame()->GetLastUpdateTimings() : Engine::Runtime::Game::UpdateTimings{};
    Average(AvgUpdateObjects, update.objectsMs);
    Average(AvgPhysics, update.physicsMs);
    Average(AvgPrefabs, p.prefabInstancesMs);
    Average(AvgGraphics, p.graphicsPreparationMs);
    Average(AvgItems, p.itemsMs);
    Average(AvgTransforms, p.transformsMs);
    Average(AvgCull, r.cullingMs + r.occlusionMs);
    Average(AvgMaterial, r.materialMs);
    Average(AvgSubmit, r.submissionMs);
    Average(AvgBatch, r.batchingMs + r.instanceTilePrepareMs);
    Average(AvgUpload, r.uploadMs);
    Average(AvgShadowPrepare, shadow.scenePreparationMs);
    Average(AvgShadowCull, shadow.cascadeCullingMs);
    Average(AvgShadowUpload, shadow.recordUploadMs);
    Average(AvgShadowSubmit, shadow.drawSubmissionMs);
    Average(AvgTriangles, double(r.submittedTriangles));
    Average(AvgDraws, double(r.physicalDraws));
    Average(AvgInstances, double(r.submittedInstances));
    Average(AvgShadowDraws, double(shadow.explicitInstanceDraws + shadow.automaticDraws + shadow.ordinaryDraws));
    Average(AvgVisible, double(r.cameraVisibility.acceptedItems));
    Average(AvgPlacements, double(r.visibilityFunnel.PlacementTotal().objects));
    Average(AvgTerrainTriangles, double(r.terrainTriangles));
    Average(AvgObjects, double(scene.GetObjects().size()));
}

void PerformanceOverlay::UpdateBars(Engine::Scene::Scene& scene)
{
    using namespace Engine::Components;
    if (m_average.size() != AverageCount) return;
    const auto& a = m_average;
    const auto gpu = [&](Engine::Graphics::GpuTimingStage stage) { return a[AvgGpu0 + size_t(stage)]; };
    using Stage = Engine::Graphics::GpuTimingStage;
    const double frame = a[AvgFrame];

    // Busy parts of each bar (the remainder of each total last), then idle up
    // to the frame interval.
    std::vector<double> values[3];
    const double mainBusy = a[AvgUpdate] + a[AvgPrepare] + a[AvgRecord];
    {
        auto update = Split(a[AvgUpdate], { a[AvgUpdateObjects], a[AvgPhysics] });
        auto prepare = Split(a[AvgPrepare], { a[AvgPrefabs], a[AvgGraphics], a[AvgItems], a[AvgTransforms] });
        auto record = Split(a[AvgRecord], { a[AvgCull], a[AvgMaterial], a[AvgSubmit], a[AvgBatch], a[AvgUpload] });
        for (auto* part : { &update, &prepare, &record })
            values[0].insert(values[0].end(), part->begin(), part->end());
        values[0].push_back(std::max(frame - mainBusy, 0.0));
    }
    values[1] = Split(a[AvgShadow], { a[AvgShadowPrepare], a[AvgShadowCull], a[AvgShadowUpload], a[AvgShadowSubmit] });
    values[1].push_back(std::max(frame - a[AvgShadow], 0.0));
    double gpuSum = 0.0;
    for (size_t stage = 0; stage < size_t(Stage::Count); ++stage) gpuSum += a[AvgGpu0 + stage];
    {
        values[2] = {
            gpu(Stage::Opaque), gpu(Stage::Shadow), gpu(Stage::InstanceCull) + gpu(Stage::PrepassVisibility),
            gpu(Stage::Terrain), gpu(Stage::Grass),
            gpu(Stage::TreeBark) + gpu(Stage::TreeLeaves) + gpu(Stage::FoliageDepth),
            gpu(Stage::Transparent), gpu(Stage::Sky) + gpu(Stage::Clouds), gpu(Stage::AmbientOcclusion),
            gpu(Stage::Portal) + gpu(Stage::SyntheticLoad),
            std::max(frame - gpuSum, 0.0) };
    }
    const double busy[3] = { mainBusy, a[AvgShadow], gpuSum };

    // One scale for all three: the longest bar (frame, or a part past it).
    double scale = frame;
    for (const auto& bar : values)
    {
        double sum = 0.0;
        for (double v : bar) sum += v;
        scale = std::max(scale, sum);
    }
    if (scale <= 0.0) return;

    for (size_t b = 0; b < std::size(Bars); ++b)
    {
        const auto& style = Bars[b];
        const auto& ids = m_bars[b];
        if (values[b].size() != style.count || ids.segments.size() != style.count) continue;
        double cumulative = 0.0;
        for (size_t k = 0; k < style.count; ++k)
        {
            cumulative += values[b][k];
            if (auto* object = scene.FindObjectById(ids.segments[k]))
                if (auto* image = object->GetComponent<UIImage>())
                    image->fillAmount = float(std::clamp(cumulative / scale, 0.0, 1.0));
        }
        if (auto* object = scene.FindObjectById(ids.title))
            if (auto* text = object->GetComponent<UIText>())
                text->text = Number(std::string(style.title).append(" %.1f").c_str(), busy[b]);
        // The biggest parts, largest first.
        std::vector<size_t> order(style.count);
        for (size_t k = 0; k < style.count; ++k) order[k] = k;
        std::sort(order.begin(), order.end(), [&](size_t l, size_t r) { return values[b][l] > values[b][r]; });
        for (size_t slot = 0; slot < ids.names.size(); ++slot)
        {
            const bool used = slot < order.size() && values[b][order[slot]] >= 0.05;
            const Part* part = used ? &style.parts[order[slot]] : nullptr;
            if (auto* object = scene.FindObjectById(ids.swatches[slot]))
                if (auto* image = object->GetComponent<UIImage>())
                {
                    image->alpha = used ? 1.f : 0.f;
                    if (part) image->color = part->color;
                }
            if (auto* object = scene.FindObjectById(ids.names[slot]))
                if (auto* text = object->GetComponent<UIText>())
                {
                    std::string value = part ? Number((std::string(part->name) + " %.1f").c_str(), values[b][order[slot]]) : "";
                    if (text->text != value) text->text = std::move(value);
                }
        }
    }
}

void PerformanceOverlay::Push(const Sample& sample)
{
    if (!m_enabled.load()) return;
    std::lock_guard lock(m_mutex);
    if (m_pending.size() < 64) m_pending.push_back(sample);
}

void PerformanceOverlay::Update(Engine::Scene::Scene& scene)
{
    using namespace Engine::Components;
    auto* root = m_rootId ? scene.FindObjectById(m_rootId) : nullptr;
    if (!m_enabled.load())
    {
        if (root && root->enabled) root->enabled = false;
        std::lock_guard lock(m_mutex);
        m_pending.clear();
        return;
    }
    if (!root)
    {
        m_valueIds.assign(SlotCount, 0);
        root = scene.AddObject("Performance overlay");
        root->runtimeOnly = true;
        auto* canvas = root->AddComponent<Canvas>();
        canvas->referenceResolution = { 1920.f, 1080.f, 0.f };
        canvas->scaleMode = "ScaleWithScreen";
        canvas->matchWidthOrHeight = 1.f;
        canvas->sortingOrder = 1001;
        auto* rootRect = root->AddComponent<UIObject>();
        rootRect->anchorMin = { 0.f, 0.f, 0.f };
        rootRect->anchorMax = { 1.f, 1.f, 0.f };
        rootRect->pivot = { 0.f, 0.f, 0.f };
        rootRect->sizeDelta = { 0.f, 0.f, 0.f };

        // Panel: top right (anchor x 1, y 0), near-opaque black.
        auto* panel = AddChild(scene, root, "Performance panel");
        auto* panelRect = panel->AddComponent<UIObject>();
        panelRect->anchorMin = panelRect->anchorMax = { 1.f, 0.f, 0.f };
        panelRect->pivot = { 1.f, 0.f, 0.f };
        panelRect->anchoredPosition = { -Margin, Margin + m_topOffset, 0.f };
        panelRect->sizeDelta = { PanelWidth, PanelHeight, 0.f };
        panelRect->zOrder = 20;
        auto* background = panel->AddComponent<UIImage>();
        background->color = { 0.f, 0.f, 0.f };
        background->alpha = 1.f;

        const float inner = PanelWidth - 2.f * Pad;
        float y = Pad;
        // Header: big fps on the left, frame time and p99 on the right.
        auto* fps = AddChild(scene, panel, "Performance fps");
        TopLeft(fps, Pad, y, 220.f, HeaderHeight, 21);
        Text(fps, 40.f, White);
        m_valueIds[FpsSlot] = scene.GetObjectId(fps);
        auto* frame = AddChild(scene, panel, "Performance frame");
        TopLeft(frame, Pad + 220.f, y, inner - 220.f, HeaderHeight, 21);
        // Frame time, p99, whole-machine CPU and GPU usage (as Task Manager),
        // simulation thread usage.
        Text(frame, 22.f, White, "Right");
        m_valueIds[FrameSlot] = scene.GetObjectId(frame);
        y += HeaderHeight + 6.f;

        auto* graphObject = AddChild(scene, panel, "Performance graph");
        TopLeft(graphObject, Pad, y, inner, GraphHeight, 21);
        auto* graph = graphObject->AddComponent<UILineGraph>();
        graph->sampleCount = int(GraphSamples);
        graph->minimum = 0.f;
        // Fixed 0-25 ms: spikes clip at the top instead of flattening the
        // lines, and the 100 / 80 / 60 fps guides stay readable.
        graph->maximum = 25.f;
        graph->autoRange = false;
        graph->lineWidth = 2.f;
        graph->backgroundColor = { 0.f, 0.f, 0.f };
        graph->backgroundAlpha = 1.f;
        graph->guideValues = "10,12.5,16.67";
        graph->guideColor = { 0.7f, 0.7f, 0.7f };
        graph->guideAlpha = 0.3f;
        for (size_t i = 0; i < std::size(Series); ++i)
            graph->SetSeries(i, Series[i].name, Series[i].color);
        m_graphId = scene.GetObjectId(graphObject);
        y += GraphHeight + 6.f;

        // Legend: each series' name and current value in its colour.
        const float legendWidth = inner / float(std::size(Series));
        for (size_t i = 0; i < std::size(Series); ++i)
        {
            auto* legend = AddChild(scene, panel, "Performance legend");
            TopLeft(legend, Pad + legendWidth * float(i), y, legendWidth, LegendHeight, 21);
            Text(legend, 22.f, Series[i].color);
            m_valueIds[LegendSlot0 + i] = scene.GetObjectId(legend);
        }
        y += LegendHeight + RowGap;

        // Usage graph: whole-machine CPU and GPU %, fixed 0-100.
        auto* usageObject = AddChild(scene, panel, "Performance usage graph");
        TopLeft(usageObject, Pad, y, inner, UsageGraphHeight, 21);
        auto* usage = usageObject->AddComponent<UILineGraph>();
        usage->sampleCount = int(GraphSamples);
        usage->minimum = 0.f;
        usage->maximum = 100.f;
        usage->autoRange = false;
        usage->lineWidth = 2.f;
        usage->backgroundColor = { 0.f, 0.f, 0.f };
        usage->backgroundAlpha = 1.f;
        usage->guideValues = "25,50,75";
        usage->guideColor = { 0.7f, 0.7f, 0.7f };
        usage->guideAlpha = 0.3f;
        for (size_t i = 0; i < std::size(UsageSeries); ++i)
            usage->SetSeries(i, UsageSeries[i].name, UsageSeries[i].color);
        m_usageGraphId = scene.GetObjectId(usageObject);
        y += UsageGraphHeight + 6.f;
        for (size_t i = 0; i < std::size(UsageSeries); ++i)
        {
            auto* legend = AddChild(scene, panel, "Performance usage legend");
            TopLeft(legend, Pad + legendWidth * float(i), y, legendWidth, LegendHeight, 21);
            Text(legend, 22.f, UsageSeries[i].color);
            m_valueIds[UsageSlot0 + i] = scene.GetObjectId(legend);
        }
        y += LegendHeight + RowGap;

        // Stacked bars: title, then the track and one fill image per segment
        // over it, the first segment on top (each fills from the left to the
        // sum up to it); beneath, swatch + name slots for the biggest parts.
        const float barWidth = inner - StackTitleWidth;
        const float slotWidth = inner / float(StackLegendSlots);
        for (size_t b = 0; b < std::size(Bars); ++b)
        {
            auto& ids = m_bars[b];
            ids = {};
            auto* title = AddChild(scene, panel, "Performance bar title");
            TopLeft(title, Pad, y, StackTitleWidth, StackHeight, 21);
            Text(title, 18.f, White);
            ids.title = scene.GetObjectId(title);
            auto* track = AddChild(scene, panel, "Performance bar track");
            TopLeft(track, Pad + StackTitleWidth, y, barWidth, StackHeight, 21);
            track->AddComponent<UIImage>()->color = BarTrack;
            // Images draw in creation order (z order sorts text only), so the
            // last segment is created first and the first ends on top.
            ids.segments.assign(Bars[b].count, 0);
            for (size_t k = Bars[b].count; k-- > 0;)
            {
                auto* segment = AddChild(scene, panel, "Performance bar segment");
                TopLeft(segment, Pad + StackTitleWidth, y, barWidth, StackHeight, 22);
                auto* image = segment->AddComponent<UIImage>();
                image->color = Bars[b].parts[k].color;
                image->fillAmount = 0.f;
                image->fillDirection = "LeftToRight";
                ids.segments[k] = scene.GetObjectId(segment);
            }
            const float legendY = y + StackHeight + 4.f;
            for (size_t slot = 0; slot < StackLegendSlots; ++slot)
            {
                const float x = Pad + slotWidth * float(slot);
                auto* swatch = AddChild(scene, panel, "Performance bar swatch");
                TopLeft(swatch, x, legendY + 6.f, 12.f, 12.f, 21);
                auto* swatchImage = swatch->AddComponent<UIImage>();
                swatchImage->alpha = 0.f;
                ids.swatches.push_back(scene.GetObjectId(swatch));
                auto* name = AddChild(scene, panel, "Performance bar part");
                TopLeft(name, x + 17.f, legendY, slotWidth - 19.f, StackLegendHeight, 21);
                Text(name, 16.f, Grey);
                ids.names.push_back(scene.GetObjectId(name));
            }
            y += StackBlockHeight;
        }

        // Count cells: small grey label over a larger value.
        const float cellWidth = inner / float(CellsPerRow);
        for (int row = 0; row < 2; ++row)
        {
            for (int column = 0; column < CellsPerRow; ++column)
            {
                const float x = Pad + cellWidth * float(column);
                auto* label = AddChild(scene, panel, "Performance cell label");
                TopLeft(label, x, y, cellWidth, CellLabelHeight, 21);
                Text(label, 18.f, Grey)->text = CellLabels[row][column];
                auto* value = AddChild(scene, panel, "Performance cell value");
                TopLeft(value, x, y + CellLabelHeight, cellWidth, CellValueHeight, 21);
                Text(value, 26.f, White);
                m_valueIds[CellSlot0 + size_t(row * CellsPerRow + column)] = scene.GetObjectId(value);
            }
            y += CellLabelHeight + CellValueHeight + RowGap;
        }

        // Memory: grouped rows, label left, value right, bar beneath.
        m_memoryTextIds.assign(MemoryRowCount, 0);
        m_memoryBarIds.assign(MemoryRowCount, 0);
        const float columnWidth = (inner - ColumnGap) * .5f;
        for (size_t group = 0; group < std::size(MemoryGroups); ++group)
        {
            const float x = Pad + float(group) * (columnWidth + ColumnGap);
            float rowY = y;
            auto* header = AddChild(scene, panel, "Performance memory group");
            TopLeft(header, x, rowY, columnWidth, GroupHeaderHeight, 21);
            Text(header, 17.f, GroupColor)->text = MemoryGroups[group].name;
            rowY += GroupHeaderHeight;
            for (size_t row = 0; row < 2; ++row, rowY += MemoryRowHeight)
            {
                const size_t index = group * 2 + row;
                auto* label = AddChild(scene, panel, "Performance memory label");
                TopLeft(label, x, rowY, MemoryLabelWidth + 40.f, MemoryLineHeight, 21);
                Text(label, 17.f, Grey)->text = MemoryGroups[group].rows[row];
                auto* value = AddChild(scene, panel, "Performance memory value");
                TopLeft(value, x + MemoryLabelWidth, rowY, columnWidth - MemoryLabelWidth, MemoryLineHeight, 21);
                Text(value, 19.f, White, "Right");
                m_memoryTextIds[index] = scene.GetObjectId(value);
                auto* track = AddChild(scene, panel, "Performance memory track");
                TopLeft(track, x, rowY + MemoryLineHeight, columnWidth, BarHeight, 21);
                auto* trackImage = track->AddComponent<UIImage>();
                trackImage->color = BarTrack;
                auto* fill = AddChild(scene, panel, "Performance memory bar");
                TopLeft(fill, x, rowY + MemoryLineHeight, columnWidth, BarHeight, 22);
                auto* fillImage = fill->AddComponent<UIImage>();
                fillImage->fillAmount = 0.f;
                fillImage->fillDirection = "LeftToRight";
                m_memoryBarIds[index] = scene.GetObjectId(fill);
            }
        }
        m_rootId = scene.GetObjectId(root);
        m_textAgeMs = m_memoryAgeMs = 1.e9;
    }
    if (!root->enabled) root->enabled = true;

    std::vector<Sample> samples;
    {
        std::lock_guard lock(m_mutex);
        samples.swap(m_pending);
    }
    auto* graphObject = scene.FindObjectById(m_graphId);
    auto* graph = graphObject ? graphObject->GetComponent<UILineGraph>() : nullptr;
    auto* usageObject = scene.FindObjectById(m_usageGraphId);
    auto* usage = usageObject ? usageObject->GetComponent<UILineGraph>() : nullptr;
    if (!m_usage) m_usage = std::make_shared<SystemUsageSampler>();
    // The sampler refreshes twice a second; the graph steps between readings.
    const float cpuUsage = m_usage->Cpu(), gpuUsage = m_usage->Gpu();
    SampleDetail(scene);
    for (const auto& sample : samples)
    {
        // Simulation thread: update and preparation, and the recording when
        // it runs here (serial frame; pipelined, it is a job of its own);
        // the update's fence waits for that job count as WAIT, not work.
        const double mainMs = sample.SimMs();
        Average(AvgFrame, sample.frameMs);
        Average(AvgUpdate, std::max(0.0, sample.updateMs - sample.fenceWaitMs));
        Average(AvgPrepare, sample.prepareMs);
        Average(AvgRecord, sample.pipelined ? 0.0 : sample.recordMs);
        Average(AvgShadow, sample.shadowRecordMs);
        Average(AvgRenderThread, sample.renderThreadMs);
        Average(AvgPrepareWait, sample.prepareWaitMs);
        if (sample.gpuValid)
            for (size_t stage = 0; stage < 16; ++stage) Average(AvgGpu0 + stage, sample.gpuStageMs[stage]);
        if (graph)
        {
            graph->Push(0, float(sample.frameMs));
            if (sample.gpuValid) graph->Push(1, float(sample.gpuMs));
            graph->Push(2, float(mainMs));
            graph->Push(3, float(sample.updateMs));
            graph->Advance();
        }
        if (usage)
        {
            if (cpuUsage >= 0.f) usage->Push(0, cpuUsage);
            if (gpuUsage >= 0.f) usage->Push(1, gpuUsage);
            usage->Advance();
        }
        m_window.push_back(sample);
        if (m_window.size() > GraphSamples) m_window.pop_front();
        m_textAgeMs += sample.frameMs;
        m_memoryAgeMs += sample.frameMs;
    }
    if (m_memoryAgeMs >= 1000.0)
    {
        m_memoryAgeMs = 0.0;
        UpdateMemory(scene);
    }

    // Values four times a second (text layout is not free).
    if (m_window.empty() || m_textAgeMs < 250.0) return;
    m_textAgeMs = 0.0;
    // Averages over the last second; p99 and spikes over the graph's span.
    double frameSum = 0, gpu = 0, update = 0, sim = 0;
    size_t count = 0, gpuCount = 0;
    for (auto it = m_window.rbegin(); it != m_window.rend() && frameSum < 1000.0; ++it, ++count)
    {
        frameSum += it->frameMs;
        update += std::max(0.0, it->updateMs - it->fenceWaitMs);
        sim += it->SimMs();
        if (it->gpuValid) ++gpuCount, gpu += it->gpuMs;
    }
    const double n = double(std::max<size_t>(count, 1)), g = double(std::max<size_t>(gpuCount, 1));
    std::vector<double> frames;
    frames.reserve(m_window.size());
    size_t over33 = 0, over50 = 0;
    for (const auto& sample : m_window)
    {
        frames.push_back(sample.frameMs);
        over33 += sample.frameMs > 33.3 ? 1 : 0;
        over50 += sample.frameMs > 50.0 ? 1 : 0;
    }
    const double frameMs = frameSum / n;
    const double mainMs = sim / n;
    std::vector<std::string> values(SlotCount);
    values[FpsSlot] = Number("%.0f FPS", frameMs > 0 ? 1000.0 / frameMs : 0.0);
    values[FrameSlot] = Number("%.1f MS", frameMs) + Number("   P99 %.1f", Percentile(frames, .99)) + SampleCpu();
    values[LegendSlot0 + 0] = Number("FRAME %.1f ms", frameMs);
    values[LegendSlot0 + 1] = Number("GPU %.1f ms", gpu / g);
    // The simulation thread's milliseconds (not a usage percentage).
    values[LegendSlot0 + 2] = Number("SIM %.1f ms", mainMs);
    values[LegendSlot0 + 3] = Number("UPDATE %.1f ms", update / n);
    values[UsageSlot0 + 0] = cpuUsage < 0.f ? std::string("CPU --") : Number("CPU %.0f%%", cpuUsage);
    values[UsageSlot0 + 1] = gpuUsage < 0.f ? std::string("GPU --") : Number("GPU %.0f%%", gpuUsage);
    if (m_average.size() == AverageCount)
    {
        const auto& a = m_average;
        const std::string cells[2][CellsPerRow] = {
            { Count(a[AvgTriangles]), Count(a[AvgDraws]), Count(a[AvgInstances]), Count(a[AvgShadowDraws]),
              Count(a[AvgVisible]), Count(a[AvgPlacements]) },
            { Count(a[AvgTerrainTriangles]), Count(a[AvgObjects]), Number("%.1f MS", a[AvgRenderThread]),
              Number("%.1f MS", a[AvgPrepareWait]), Number("%.0f", double(over33)), Number("%.0f", double(over50)) },
        };
        for (int row = 0; row < 2; ++row)
            for (int column = 0; column < CellsPerRow; ++column)
                values[CellSlot0 + size_t(row * CellsPerRow + column)] = cells[row][column];
    }
    UpdateBars(scene);
    for (size_t slot = 0; slot < SlotCount; ++slot)
    {
        auto* object = m_valueIds[slot] ? scene.FindObjectById(m_valueIds[slot]) : nullptr;
        auto* text = object ? object->GetComponent<UIText>() : nullptr;
        if (text && text->text != values[slot]) text->text = std::move(values[slot]);
    }
}
}
