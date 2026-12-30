#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

// The Base UI's toolkit (.md/base_ui.md). Everything in Kit/ uses the standard library only: no
// editor and no renderer, so the editor and a game can both use it. Coordinates are pixels
// from the top left of the surface the UI is drawn on.
namespace Engine::UiKit
{
using Id = uint32_t;            // 0: none
using TextureId = uint64_t;     // the renderer gives it a meaning; 0: no texture
constexpr TextureId FontTexture = 1;

struct Vec2
{
    float x = 0.f, y = 0.f;
    Vec2 operator+(Vec2 other) const { return { x + other.x, y + other.y }; }
    Vec2 operator-(Vec2 other) const { return { x - other.x, y - other.y }; }
    Vec2 operator*(float scale) const { return { x * scale, y * scale }; }
};

struct Rect
{
    float x0 = 0.f, y0 = 0.f, x1 = 0.f, y1 = 0.f;
    static Rect FromSize(Vec2 position, Vec2 size)
    { return { position.x, position.y, position.x + size.x, position.y + size.y }; }
    float Width() const { return x1 - x0; }
    float Height() const { return y1 - y0; }
    Vec2 Min() const { return { x0, y0 }; }
    Vec2 Center() const { return { (x0 + x1) * .5f, (y0 + y1) * .5f }; }
    bool Contains(Vec2 point) const { return point.x >= x0 && point.x < x1 && point.y >= y0 && point.y < y1; }
    bool IsEmpty() const { return x1 <= x0 || y1 <= y0; }
    bool Overlaps(const Rect& other) const
    { return x0 < other.x1 && other.x0 < x1 && y0 < other.y1 && other.y0 < y1; }
    Rect Expanded(float amount) const { return { x0 - amount, y0 - amount, x1 + amount, y1 + amount }; }
    Rect Offset(Vec2 by) const { return { x0 + by.x, y0 + by.y, x1 + by.x, y1 + by.y }; }
    Rect Intersected(const Rect& other) const
    {
        Rect result{ std::max(x0, other.x0), std::max(y0, other.y0), std::min(x1, other.x1), std::min(y1, other.y1) };
        result.x1 = std::max(result.x0, result.x1);
        result.y1 = std::max(result.y0, result.y1);
        return result;
    }
    bool operator==(const Rect& other) const
    { return x0 == other.x0 && y0 == other.y0 && x1 == other.x1 && y1 == other.y1; }
};

// Display-referred (sRGB) colour, not premultiplied.
struct Color
{
    float r = 1.f, g = 1.f, b = 1.f, a = 1.f;
    static constexpr Color Hex(uint32_t rgb, float alpha = 1.f)
    {
        return { static_cast<float>((rgb >> 16) & 255u) / 255.f, static_cast<float>((rgb >> 8) & 255u) / 255.f,
            static_cast<float>(rgb & 255u) / 255.f, alpha };
    }
    Color WithAlpha(float alpha) const { return { r, g, b, alpha }; }
    Color Faded(float factor) const { return { r, g, b, a * factor }; }
};

inline float Lerp(float from, float to, float t) { return from + (to - from) * t; }
inline Color Lerp(const Color& from, const Color& to, float t)
{ return { Lerp(from.r, to.r, t), Lerp(from.g, to.g, t), Lerp(from.b, to.b, t), Lerp(from.a, to.a, t) }; }
inline float Saturate(float value) { return std::clamp(value, 0.f, 1.f); }
}
