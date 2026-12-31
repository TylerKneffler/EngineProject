#include "Core/Platform/ThreadTime.h"

#ifdef _WIN32
#include "Core/Platform/WinApi.h"
#else
#include <ctime>
#endif

namespace Engine::Core
{
uint64_t ThreadProcessorTime()
{
#ifdef _WIN32
    ULONG64 cycles = 0;
    return QueryThreadCycleTime(GetCurrentThread(), &cycles) ? cycles : 0;
#else
    timespec time{};
    return clock_gettime(CLOCK_THREAD_CPUTIME_ID, &time) == 0
        ? static_cast<uint64_t>(time.tv_sec) * 1'000'000'000ull + static_cast<uint64_t>(time.tv_nsec) : 0;
#endif
}
}
