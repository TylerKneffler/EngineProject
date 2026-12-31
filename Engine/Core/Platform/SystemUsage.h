#pragma once
#include <cstdint>
#include <memory>

namespace Engine::Core
{
// How busy the whole computer is, for the performance overlay.
class SystemLoadCounter
{
public:
    SystemLoadCounter();
    ~SystemLoadCounter();
    SystemLoadCounter(const SystemLoadCounter&) = delete;
    SystemLoadCounter& operator=(const SystemLoadCounter&) = delete;

    // Percent since the last call, -1 where the system does not say. Reading
    // takes a few milliseconds: not on a thread that makes frames.
    struct Load { float cpu = -1.f, gpu = -1.f; };
    Load Sample();

private:
    struct State;
    std::unique_ptr<State> m_state;
};

struct SystemMemory
{
    uint64_t ram = 0, ramUsed = 0;              // the computer's; 0: unknown
    uint64_t commitLimit = 0, commitUsed = 0;   // memory promised to programs, page or swap file included
    uint64_t processRam = 0, processCommit = 0; // this process; 0: unknown
};
SystemMemory QuerySystemMemory();

// Processor time of the calling thread so far, in nanoseconds; 0: unknown.
uint64_t ThreadBusyNanoseconds();
}
