#pragma once

// Four floats at once (SSE2, which every x64 processor has, or ARM's NEON), for the
// solver's own files only.
#include "Core/Physics/Dynamics/DynamicsMath.h"
#include <atomic>
#include <thread>
#if defined(__aarch64__) || defined(_M_ARM64)
#define ENGINE_DYNAMICS_NEON
#include <arm_neon.h>
#else
#include <emmintrin.h>
#endif

namespace Engine::Dynamics
{
#ifdef ENGINE_DYNAMICS_NEON
// The same with the vectors of ARM processors.
struct F4
{
    float32x4_t v;
    F4() : v(vdupq_n_f32(0.f)) {}
    F4(float32x4_t value) : v(value) {}
    F4(uint32x4_t mask) : v(vreinterpretq_f32_u32(mask)) {}
    F4(float value) : v(vdupq_n_f32(value)) {}
    uint32x4_t Mask() const { return vreinterpretq_u32_f32(v); }
};
inline F4 operator+(F4 a, F4 b) { return vaddq_f32(a.v, b.v); }
inline F4 operator-(F4 a, F4 b) { return vsubq_f32(a.v, b.v); }
inline F4 operator*(F4 a, F4 b) { return vmulq_f32(a.v, b.v); }
inline F4 operator/(F4 a, F4 b) { return vdivq_f32(a.v, b.v); }
inline F4 operator>(F4 a, F4 b) { return vcgtq_f32(a.v, b.v); }
inline F4 operator<=(F4 a, F4 b) { return vcleq_f32(a.v, b.v); }
inline F4 operator&(F4 a, F4 b) { return vandq_u32(a.Mask(), b.Mask()); }
// As SSE picks: the second one when the two do not compare.
inline F4 Min(F4 a, F4 b) { return vbslq_f32(vcltq_f32(a.v, b.v), a.v, b.v); }
inline F4 Max(F4 a, F4 b) { return vbslq_f32(vcgtq_f32(a.v, b.v), a.v, b.v); }
inline F4 Sqrt(F4 a) { return vsqrtq_f32(a.v); }
inline F4 Select(F4 mask, F4 yes, F4 no) { return vbslq_f32(mask.Mask(), yes.v, no.v); }
inline int Bits(F4 mask)
{
    static const int32_t places[4] { 0, 1, 2, 3 };
    return int(vaddvq_u32(vshlq_u32(vshrq_n_u32(mask.Mask(), 31), vld1q_s32(places))));
}
inline F4 Not(F4 mask) { return vmvnq_u32(mask.Mask()); }
inline F4 Load(const float* from) { return vld1q_f32(from); }
inline void Store(float* to, F4 a) { vst1q_f32(to, a.v); }
// Rows to columns.
inline void Transpose(F4& a, F4& b, F4& c, F4& d)
{
    const float32x4x2_t ab = vtrnq_f32(a.v, b.v), cd = vtrnq_f32(c.v, d.v);
    a = vcombine_f32(vget_low_f32(ab.val[0]), vget_low_f32(cd.val[0]));
    b = vcombine_f32(vget_low_f32(ab.val[1]), vget_low_f32(cd.val[1]));
    c = vcombine_f32(vget_high_f32(ab.val[0]), vget_high_f32(cd.val[0]));
    d = vcombine_f32(vget_high_f32(ab.val[1]), vget_high_f32(cd.val[1]));
}
// a and b of the lanes 0 and 1, and of 2 and 3, side by side.
inline F4 LowPairs(F4 a, F4 b) { return vzip1q_f32(a.v, b.v); }
inline F4 HighPairs(F4 a, F4 b) { return vzip2q_f32(a.v, b.v); }
inline void StoreFirstPair(float* to, F4 a) { vst1_f32(to, vget_low_f32(a.v)); }
inline void StoreSecondPair(float* to, F4 a) { vst1_f32(to, vget_high_f32(a.v)); }
inline void Pause() { __asm__ __volatile__("yield"); }
#else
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
inline F4 Not(F4 mask) { return _mm_andnot_ps(mask.v, _mm_castsi128_ps(_mm_set1_epi32(-1))); }
inline F4 Load(const float* from) { return _mm_loadu_ps(from); }
inline void Store(float* to, F4 a) { _mm_storeu_ps(to, a.v); }
// Rows to columns.
inline void Transpose(F4& a, F4& b, F4& c, F4& d) { _MM_TRANSPOSE4_PS(a.v, b.v, c.v, d.v); }
// a and b of the lanes 0 and 1, and of 2 and 3, side by side.
inline F4 LowPairs(F4 a, F4 b) { return _mm_unpacklo_ps(a.v, b.v); }
inline F4 HighPairs(F4 a, F4 b) { return _mm_unpackhi_ps(a.v, b.v); }
inline void StoreFirstPair(float* to, F4 a) { _mm_storel_pi(reinterpret_cast<__m64*>(to), a.v); }
inline void StoreSecondPair(float* to, F4 a) { _mm_storeh_pi(reinterpret_cast<__m64*>(to), a.v); }
inline void Pause() { _mm_pause(); }
#endif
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
        while (m_done.load(std::memory_order_acquire) != blocks) Pause();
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
            if (++idle < 4000) Pause(); else std::this_thread::yield();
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
