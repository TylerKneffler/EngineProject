#include "Core/Platform/SystemUsage.h"

#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#include "Core/Platform/WinApi.h"
#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>
#pragma comment(lib, "pdh.lib")
#pragma comment(lib, "psapi.lib")
#else
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <unistd.h>
#endif

namespace Engine::Core
{
#ifdef _WIN32
namespace
{
uint64_t Ticks(const FILETIME& time) { return (uint64_t(time.dwHighDateTime) << 32) | time.dwLowDateTime; }
}

struct SystemLoadCounter::State
{
    PDH_HQUERY query = nullptr;
    PDH_HCOUNTER cpuCounter = nullptr, gpuCounter = nullptr;
    uint64_t previousIdle = 0, previousTotal = 0;
    std::vector<unsigned char> buffer;
    std::unordered_map<std::wstring, double> engines;
    Load load;
};

SystemLoadCounter::SystemLoadCounter() : m_state(std::make_unique<State>())
{
    auto& s = *m_state;
    if (PdhOpenQueryW(nullptr, 0, &s.query) != ERROR_SUCCESS) { s.query = nullptr; return; }
    // Task Manager's CPU figure: processor utility (time scaled by
    // the clock's share of base frequency), capped at 100.
    if (PdhAddEnglishCounterW(s.query, L"\\Processor Information(_Total)\\% Processor Utility", 0, &s.cpuCounter) != ERROR_SUCCESS)
        s.cpuCounter = nullptr;
    if (PdhAddEnglishCounterW(s.query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &s.gpuCounter) != ERROR_SUCCESS)
        s.gpuCounter = nullptr;
    if (!s.cpuCounter && !s.gpuCounter) { PdhCloseQuery(s.query); s.query = nullptr; }
    else PdhCollectQueryData(s.query);
}

SystemLoadCounter::~SystemLoadCounter() { if (m_state->query) PdhCloseQuery(m_state->query); }

SystemLoadCounter::Load SystemLoadCounter::Sample()
{
    auto& s = *m_state;
    if (s.query && PdhCollectQueryData(s.query) == ERROR_SUCCESS)
    {
        PDH_FMT_COUNTERVALUE value{};
        if (s.cpuCounter && PdhGetFormattedCounterValue(s.cpuCounter, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100,
                nullptr, &value) == ERROR_SUCCESS && value.CStatus == PDH_CSTATUS_VALID_DATA)
            s.load.cpu = float(std::clamp(value.doubleValue, 0.0, 100.0));
        // Task Manager's GPU figure: each engine's utilisation summed
        // over the processes using it, then the busiest engine.
        DWORD size = 0, count = 0;
        if (s.gpuCounter && PdhGetFormattedCounterArrayW(s.gpuCounter, PDH_FMT_DOUBLE, &size, &count, nullptr) == PDH_MORE_DATA)
        {
            s.buffer.resize(size);
            auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(s.buffer.data());
            if (PdhGetFormattedCounterArrayW(s.gpuCounter, PDH_FMT_DOUBLE, &size, &count, items) == ERROR_SUCCESS)
            {
                // Instance: pid_<n>_luid_<a>_<b>_phys_<n>_eng_<n>_engtype_<type>.
                s.engines.clear();
                for (DWORD index = 0; index < count; ++index)
                {
                    if (items[index].FmtValue.CStatus != PDH_CSTATUS_VALID_DATA || !items[index].szName) continue;
                    const std::wstring name(items[index].szName);
                    const size_t engine = name.find(L"luid_");
                    s.engines[engine == std::wstring::npos ? name : name.substr(engine)] += items[index].FmtValue.doubleValue;
                }
                double busiest = 0.0;
                for (const auto& [engine, utilisation] : s.engines) busiest = std::max(busiest, utilisation);
                s.load.gpu = float(std::clamp(busiest, 0.0, 100.0));
            }
        }
    }
    // Without the utility counter: busy time over all processors.
    FILETIME idle{}, kernel{}, user{};
    if (!s.cpuCounter && GetSystemTimes(&idle, &kernel, &user))
    {
        const uint64_t idleTicks = Ticks(idle), total = Ticks(kernel) + Ticks(user); // kernel includes idle
        if (s.previousTotal && total > s.previousTotal)
            s.load.cpu = float(std::clamp(100.0 * (1.0 - double(idleTicks - s.previousIdle) /
                double(total - s.previousTotal)), 0.0, 100.0));
        s.previousIdle = idleTicks; s.previousTotal = total;
    }
    return s.load;
}

SystemMemory QuerySystemMemory()
{
    SystemMemory result;
    MEMORYSTATUSEX system{};
    system.dwLength = sizeof(system);
    if (GlobalMemoryStatusEx(&system))
    {
        result.ram = system.ullTotalPhys;
        result.ramUsed = system.ullTotalPhys - system.ullAvailPhys;
        result.commitLimit = system.ullTotalPageFile;
        result.commitUsed = system.ullTotalPageFile - system.ullAvailPageFile;
    }
    PROCESS_MEMORY_COUNTERS_EX process{};
    process.cb = sizeof(process);
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&process), sizeof(process)))
    {
        result.processRam = process.WorkingSetSize;
        result.processCommit = process.PrivateUsage;
    }
    return result;
}

uint64_t ThreadBusyNanoseconds()
{
    FILETIME creation{}, exit{}, kernel{}, user{};
    if (!GetThreadTimes(GetCurrentThread(), &creation, &exit, &kernel, &user)) return 0;
    return (Ticks(kernel) + Ticks(user)) * 100;
}
#else
// The kernel's own text files (Linux, Android).
struct SystemLoadCounter::State
{
    uint64_t previousIdle = 0, previousTotal = 0;
    std::string gpuFile;    // amdgpu and some others count this themselves
    Load load;
};

SystemLoadCounter::SystemLoadCounter() : m_state(std::make_unique<State>())
{
    for (int card = 0; card < 8; ++card)
    {
        const std::string file = "/sys/class/drm/card" + std::to_string(card) + "/device/gpu_busy_percent";
        if (std::ifstream(file)) { m_state->gpuFile = file; break; }
    }
}

SystemLoadCounter::~SystemLoadCounter() = default;

SystemLoadCounter::Load SystemLoadCounter::Sample()
{
    auto& s = *m_state;
    std::ifstream file("/proc/stat");
    std::string label;
    uint64_t values[8]{};   // user nice system idle iowait irq softirq steal
    if (file >> label && label == "cpu")
    {
        uint64_t total = 0;
        for (auto& value : values) if (file >> value) total += value;
        const uint64_t idle = values[3] + values[4];
        if (s.previousTotal && total > s.previousTotal)
            s.load.cpu = float(std::clamp(100.0 * (1.0 - double(idle - s.previousIdle) / double(total - s.previousTotal)), 0.0, 100.0));
        s.previousIdle = idle; s.previousTotal = total;
    }
    float gpu = 0.f;
    if (!s.gpuFile.empty() && std::ifstream(s.gpuFile) >> gpu) s.load.gpu = std::clamp(gpu, 0.f, 100.f);
    return s.load;
}

SystemMemory QuerySystemMemory()
{
    SystemMemory result;
    const auto read = [](const char* path, auto&& take) {
        std::ifstream file(path);
        for (std::string line; std::getline(file, line);)
        {
            const size_t colon = line.find(':');
            if (colon == std::string::npos) continue;
            const uint64_t kilobytes = std::strtoull(line.c_str() + colon + 1, nullptr, 10);
            take(line.substr(0, colon), kilobytes * 1024);
        }
    };
    uint64_t available = 0;
    read("/proc/meminfo", [&](const std::string& name, uint64_t bytes) {
        if (name == "MemTotal") result.ram = bytes;
        else if (name == "MemAvailable") available = bytes;
        else if (name == "CommitLimit") result.commitLimit = bytes;
        else if (name == "Committed_AS") result.commitUsed = bytes;
    });
    result.ramUsed = result.ram > available ? result.ram - available : 0;
    read("/proc/self/status", [&](const std::string& name, uint64_t bytes) {
        if (name == "VmRSS") result.processRam = bytes;
        else if (name == "VmData") result.processCommit = bytes;
    });
    return result;
}

uint64_t ThreadBusyNanoseconds()
{
    timespec time{};
    return clock_gettime(CLOCK_THREAD_CPUTIME_ID, &time) == 0
        ? static_cast<uint64_t>(time.tv_sec) * 1'000'000'000ull + static_cast<uint64_t>(time.tv_nsec) : 0;
}
#endif
}
