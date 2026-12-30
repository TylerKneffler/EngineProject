#pragma once

// Four floats at once (SSE2, which every x64 processor has), for the solver's
// own files only.
#include "Core/Physics/Dynamics/DynamicsMath.h"
#include <atomic>
#include <emmintrin.h>
#include <thread>

namespace Engine::Dynamics
{
struct F4
{
    __m128 v;
    F4() : v(_mm_setzero_ps()) {}
    F4(__m128 value) : v(value) {}
    F4(float value) : v(_mm_set1_ps(value)) {}
};
inline F4 operator+(F4 a, F4 b) { return _mm_add_ps(a.v, b.v); }
inline F4 operator-(F4 a, F4 b) { return _mm_sub_ps(a.v, b.v); }
inline F4 operator*(F4 a, F4 b) { return _mm_mul_ps(a.v, b.v); }
inline F4 operator/(F4 a, F4 b) { return _mm_div_ps(a.v, b.v); }
inline F4 operator>(F4 a, F4 b) { return _mm_cmpgt_ps(a.v, b.v); }
inline F4 operator<=(F4 a, F4 b) { return _mm_cmple_ps(a.v, b.v); }
inline F4 operator&(F4 a, F4 b) { return _mm_and_ps(a.v, b.v); }
inline F4 Min(F4 a, F4 b) { return _mm_min_ps(a.v, b.v); }
inline F4 Max(F4 a, F4 b) { return _mm_max_ps(a.v, b.v); }
inline F4 Sqrt(F4 a) { return _mm_sqrt_ps(a.v); }
inline F4 Select(F4 mask, F4 yes, F4 no) { return _mm_or_ps(_mm_and_ps(mask.v, yes.v), _mm_andnot_ps(mask.v, no.v)); }
inline int Bits(F4 mask) { return _mm_movemask_ps(mask.v); }
inline float& Lane(F4& f, int lane) { return reinterpret_cast<float*>(&f)[lane]; }
inline float Lane(const F4& f, int lane) { return reinterpret_cast<const float*>(&f)[lane]; }

struct Wide3
{
    F4 x, y, z;
    void Set(int lane, const Vec3& p) { Lane(x, lane) = p.x; Lane(y, lane) = p.y; Lane(z, lane) = p.z; }
    Vec3 Get(int lane) const { return { Lane(x, lane), Lane(y, lane), Lane(z, lane) }; }
};
inline Wide3 operator+(const Wide3& a, const Wide3& b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline Wide3 operator-(const Wide3& a, const Wide3& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline Wide3 operator*(const Wide3& a, const Wide3& b) { return { a.x * b.x, a.y * b.y, a.z * b.z }; }
inline Wide3 operator*(const Wide3& a, F4 b) { return { a.x * b, a.y * b, a.z * b }; }
inline F4 Dot(const Wide3& a, const Wide3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Wide3 Cross(const Wide3& a, const Wide3& b)
{ return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }

// Threads that stay for many short loops. Waking a thread takes longer than
// one color of contacts; helpers wait in between instead. Nothing depends on
// a helper turning up: the first thread does whatever nobody else takes.
class Crew
{
public:
    // Runs main on one thread while up to `helpers` others take part in its loops.
    template <class F> void Run(const ParallelRunner& runner, int helpers, F&& main)
    {
        m_helpers = runner.run ? helpers : 0;
        if (m_helpers <= 0) { m_helpers = 0; main(); return; }
        m_state.store(0, std::memory_order_relaxed);
        m_finished.store(false, std::memory_order_relaxed);
        std::atomic<bool> taken { false };
        runner.For(size_t(m_helpers) + 1, 1, [&](size_t first, size_t last)
        {
            for (size_t i = first; i < last; ++i)
                if (taken.exchange(true)) Help();
                else { main(); m_finished.store(true, std::memory_order_release); }
        });
        m_helpers = 0;
    }
    template <class F> void For(size_t count, size_t grain, F&& function)
    {
        const size_t blocks = (count + grain - 1) / grain;
        if (!m_helpers || blocks < 2 || blocks >= Limit) { if (count) function(size_t(0), count); return; }
        m_count = count;
        m_grain = grain;
        m_context = &function;
        m_function = [](void* context, size_t first, size_t last)
            { (*static_cast<std::remove_reference_t<F>*>(context))(first, last); };
        m_done.store(0, std::memory_order_relaxed);
        m_stage = (m_stage + 1) & 0xffffffu;
        m_state.store(uint64_t(m_stage) << 40 | uint64_t(blocks) << 20, std::memory_order_release);
        while (Take()) {}
        while (m_done.load(std::memory_order_acquire) != blocks) _mm_pause();
    }

private:
    static constexpr uint64_t Limit = 1u << 20;
    // What a taken block needs can not change before that block is done.
    bool Take()
    {
        uint64_t state = m_state.load(std::memory_order_acquire);
        for (;;)
        {
            const uint64_t next = state & (Limit - 1), blocks = state >> 20 & (Limit - 1);
            if (next >= blocks) return false;
            if (!m_state.compare_exchange_weak(state, state + 1, std::memory_order_acq_rel, std::memory_order_acquire)) continue;
            m_function(m_context, size_t(next) * m_grain, std::min(m_count, size_t(next + 1) * m_grain));
            m_done.fetch_add(1, std::memory_order_release);
            return true;
        }
    }
    void Help()
    {
        for (int idle = 0; !m_finished.load(std::memory_order_acquire);)
        {
            if (Take()) { idle = 0; continue; }
            if (++idle < 4000) _mm_pause(); else std::this_thread::yield();
        }
    }
    std::atomic<uint64_t> m_state { 0 };      // stage, blocks, next block
    std::atomic<size_t> m_done { 0 };
    std::atomic<bool> m_finished { false };
    int m_helpers = 0;
    uint32_t m_stage = 0;
    size_t m_count = 0, m_grain = 1;
    void* m_context = nullptr;
    void (*m_function)(void*, size_t, size_t) = nullptr;
};
}
