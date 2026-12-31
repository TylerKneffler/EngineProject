#include "Core/UI/SafeArea.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <optional>

namespace Engine::UI
{
namespace
{
std::mutex g_mutex;
SafeAreaInsets g_insets;

std::optional<SafeAreaInsets> InsetsForRun()
{
    SafeAreaInsets insets;
    const char* text = std::getenv("ENGINE_SAFE_AREA");
    if (!text || std::sscanf(text, "%f,%f,%f,%f", &insets.left, &insets.top, &insets.right, &insets.bottom) != 4) return std::nullopt;
    return insets;
}
}

void SetSafeAreaInsets(const SafeAreaInsets& insets)
{
    std::lock_guard lock(g_mutex);
    g_insets = insets;
}

SafeAreaInsets GetSafeAreaInsets()
{
    static const std::optional<SafeAreaInsets> forRun = InsetsForRun();
    if (forRun) return *forRun;
    std::lock_guard lock(g_mutex);
    return g_insets;
}

Engine::Model::UIRect SafeCanvasRect(const glm::vec2& canvasSize)
{
    const SafeAreaInsets insets = GetSafeAreaInsets();
    // Never past the middle: a wrong value must not make the UI vanish.
    const auto edge = [](float fraction) { return std::clamp(fraction, 0.f, .45f); };
    const float left = edge(insets.left) * canvasSize.x, top = edge(insets.top) * canvasSize.y;
    return { left, top, canvasSize.x * (1.f - edge(insets.right)) - left, canvasSize.y * (1.f - edge(insets.bottom)) - top };
}
}
