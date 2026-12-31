#pragma once
#include <cstdint>

namespace Engine::Core
{
// What the calling thread has used of its processor so far, for differences:
// clock cycles on Windows, nanoseconds elsewhere. 0 when unknown.
uint64_t ThreadProcessorTime();
}
