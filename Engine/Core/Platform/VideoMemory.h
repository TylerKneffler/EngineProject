#pragma once
#include <cstdint>

namespace Engine::Core
{
struct VideoMemory { uint64_t budget = 0, usage = 0; };
// The graphics card's own memory that the system grants this process, and
// what it uses now, in bytes, for every renderer. Zeros when the system does
// not say.
VideoMemory QueryVideoMemory();
}
