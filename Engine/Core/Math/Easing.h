#pragma once
#include <algorithm>
#include <cmath>

// Easing curves for motion made in code: each takes progress 0..1 (clamped) and returns the eased
// share of the way, 0 at the start and 1 at the end (Back and Elastic go a little past on the way).
//
//   position = glm::mix(from, to, Engine::Math::EaseOutCubic(elapsed / duration));
//   // or towards a moving goal, the same at any frame rate:
//   position += (goal - position) * Engine::Math::Approach(12.f, deltaTime);
namespace Engine::Math
{
inline float Clamp01(float t) { return std::clamp(t, 0.f, 1.f); }

inline float EaseLinear(float t) { return Clamp01(t); }
inline float EaseInQuad(float t) { t = Clamp01(t); return t * t; }
inline float EaseOutQuad(float t) { t = Clamp01(t); return 1.f - (1.f - t) * (1.f - t); }
inline float EaseInOutQuad(float t)
{
    t = Clamp01(t);
    return t < 0.5f ? 2.f * t * t : 1.f - 2.f * (1.f - t) * (1.f - t);
}
inline float EaseInCubic(float t) { t = Clamp01(t); return t * t * t; }
inline float EaseOutCubic(float t) { t = 1.f - Clamp01(t); return 1.f - t * t * t; }
inline float EaseInOutCubic(float t)
{
    t = Clamp01(t);
    if (t < 0.5f) return 4.f * t * t * t;
    t = 1.f - t;
    return 1.f - 4.f * t * t * t;
}
// Smooth start and stop (3t^2 - 2t^3).
inline float SmoothStep(float t) { t = Clamp01(t); return t * t * (3.f - 2.f * t); }
// Past the goal and back: overshoot 1.70158 goes about a tenth too far.
inline float EaseOutBack(float t, float overshoot = 1.70158f)
{
    t = Clamp01(t) - 1.f;
    return 1.f + t * t * ((overshoot + 1.f) * t + overshoot);
}
inline float EaseInBack(float t, float overshoot = 1.70158f)
{
    t = Clamp01(t);
    return t * t * ((overshoot + 1.f) * t - overshoot);
}
// Lands and bounces three times.
inline float EaseOutBounce(float t)
{
    t = Clamp01(t);
    const float strength = 7.5625f, span = 2.75f;
    if (t < 1.f / span) return strength * t * t;
    if (t < 2.f / span) { t -= 1.5f / span; return strength * t * t + 0.75f; }
    if (t < 2.5f / span) { t -= 2.25f / span; return strength * t * t + 0.9375f; }
    t -= 2.625f / span;
    return strength * t * t + 0.984375f;
}
// Springs past the goal and settles.
inline float EaseOutElastic(float t)
{
    t = Clamp01(t);
    if (t <= 0.f || t >= 1.f) return t;
    return std::pow(2.f, -10.f * t) * std::sin((t * 10.f - 0.75f) * 2.0943951f) + 1.f;
}
// Up and back down over 0..1: 0 at both ends, 1 in the middle (a hop's height).
inline float Arc(float t) { t = Clamp01(t); return 4.f * t * (1.f - t); }

// The share of the remaining way to cover this frame so that a value follows its goal equally fast
// at any frame rate: about 63 % of the way after 1 / rate seconds.
inline float Approach(float rate, float deltaSeconds)
{
    return 1.f - std::exp(-std::max(rate, 0.f) * std::max(deltaSeconds, 0.f));
}
}
