#pragma once

#include <algorithm>
#include <cstdio>
#include <glm/glm.hpp>
#include <string>

namespace Engine::Model
{
// How the standalone game's window looks while it starts (Core/Startup/StartupSplash.h). Its picture is
// Startup/Game.png in the assets folder. Windows only: a browser shows the page, a phone the app's theme.
struct StartupSplashSettings
{
    // The dark panel with the game's name and what is loading. Without it: only the picture and a thin bar.
    // Always there without a picture.
    bool details = true;
    // As large as the game's picture and where its window will open, instead of a small window in the middle.
    bool fillWindow = false;
    glm::vec3 barColor{ 95 / 255.f, 188 / 255.f, 237 / 255.f };
    glm::vec3 barBackColor{ 65 / 255.f, 78 / 255.f, 96 / 255.f };
    // It fades out over the running game, which gets every click meanwhile. 0: it goes at once.
    float fadeSeconds = 0.f;
    // How long at most it stays, with the game's window still hidden behind it, until the scene is ready for play
    // (Scene::IsWorldReady: what its components wait for, and its textures). 0: only until the first frame is drawn.
    float waitSeconds = 0.f;
};

// "#5fbced", as the project file has colours of the splash.
inline std::string ColorToHex(const glm::vec3& color)
{
    const auto byte = [](float value) { return static_cast<unsigned>(std::clamp(value, 0.f, 1.f) * 255.f + 0.5f); };
    char text[8];
    std::snprintf(text, sizeof(text), "#%02x%02x%02x", byte(color.r), byte(color.g), byte(color.b));
    return text;
}
// Anything else than # and six digits gives the fallback.
inline glm::vec3 ColorFromHex(const std::string& text, const glm::vec3& fallback)
{
    if (text.size() != 7 || text[0] != '#' || text.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos) return fallback;
    const unsigned long value = std::stoul(text.substr(1), nullptr, 16);
    return glm::vec3(static_cast<float>((value >> 16) & 255), static_cast<float>((value >> 8) & 255), static_cast<float>(value & 255)) / 255.f;
}
}
