// webgpu_dawn.dll (cmake/WebGPU.cmake): everything is in Dawn's library, but for this.
//
// Dawn's published build comes from a newer Visual Studio, whose standard library calls
// these helpers of its runtime. An older one lacks them: /ALTERNATENAME takes the ones
// here where the linker finds no others.
#include <cstdint>

#pragma comment(linker, "/ALTERNATENAME:__std_min_element_4u=engine_min_element_4u")
#pragma comment(linker, "/ALTERNATENAME:__std_min_element_8u=engine_min_element_8u")
#pragma comment(linker, "/ALTERNATENAME:__std_max_element_4u=engine_max_element_4u")
#pragma comment(linker, "/ALTERNATENAME:__std_rotate=engine_rotate")
#pragma comment(linker, "/ALTERNATENAME:__std_unique_4=engine_unique_4")
#pragma comment(linker, "/ALTERNATENAME:__std_unique_8=engine_unique_8")

namespace
{
// The first smallest (or, with Greater, largest) one; plain loops, or this would call itself.
template<class T, bool Greater> const void* Extreme(const void* first, const void* last)
{
    const T* best = static_cast<const T*>(first);
    for (const T* at = best; at != last; ++at)
        if (Greater ? *best < *at : *at < *best) best = at;
    return best;
}

template<class T> void* Unique(void* first, void* last)
{
    T* const begin = static_cast<T*>(first);
    T* const end = static_cast<T*>(last);
    if (begin == end) return end;
    T* kept = begin;
    for (T* at = begin + 1; at != end; ++at)
        if (*at != *kept) *++kept = *at;
    return kept + 1;
}

void Reverse(char* first, char* last)
{
    while (first < last)
    {
        const char other = *--last;
        *last = *first;
        *first++ = other;
        if (first >= last) break;
    }
}
}

extern "C"
{
const void* engine_min_element_4u(const void* first, const void* last) noexcept { return Extreme<uint32_t, false>(first, last); }
const void* engine_min_element_8u(const void* first, const void* last) noexcept { return Extreme<uint64_t, false>(first, last); }
const void* engine_max_element_4u(const void* first, const void* last) noexcept { return Extreme<uint32_t, true>(first, last); }
void* engine_unique_4(void* first, void* last) noexcept { return Unique<uint32_t>(first, last); }
void* engine_unique_8(void* first, void* last) noexcept { return Unique<uint64_t>(first, last); }
void engine_rotate(void* first, void* middle, void* last) noexcept
{
    char* const begin = static_cast<char*>(first);
    char* const mid = static_cast<char*>(middle);
    char* const end = static_cast<char*>(last);
    Reverse(begin, mid);
    Reverse(mid, end);
    Reverse(begin, end);
}
}
