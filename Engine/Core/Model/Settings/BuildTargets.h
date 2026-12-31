#pragma once

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

// The systems a project's game can be exported for. BuildTargetTable is the
// one place that names them: Preferences > Build Targets, the terminal
// commands, the project file and the game's renderer choice all read it.
namespace Engine::Model
{
struct BuildTargetInfo
{
    std::string name;
    std::vector<std::string> renderers;     // that can run there, the preferred one first
    // Why the game cannot be exported for it yet; empty when it can.
    std::string notReady;
    // What can open the game's window and read its input there
    // (Core/Platform/GameWindow.h), the usual one first.
    std::vector<std::string> windows{ "SDL3" };
    // Renderers a project only gets when it chooses them.
    std::vector<std::string> onRequest;

    bool IsPhone() const { return name == "Android" || name == "iOS"; }
    // The name a system or a shop knows the game by.
    bool HasAppId() const { return IsPhone() || name == "macOS"; }
    // Linux programs have none in the file; the desktop entry of an installer would.
    bool HasIcon() const { return name != "Linux"; }

    std::vector<std::string> UsualRenderers() const
    {
        std::vector<std::string> usual;
        for (const auto& renderer : renderers)
            if (std::find(onRequest.begin(), onRequest.end(), renderer) == onRequest.end()) usual.push_back(renderer);
        return usual;
    }
};

inline const std::vector<BuildTargetInfo>& BuildTargetTable()
{
    static const std::vector<BuildTargetInfo> table{
        { "Windows", { "DirectX12", "DirectX11", "Vulkan", "WebGPU" }, "", { "Win32", "SDL3" }, { "WebGPU" } },
        { "Linux", { "Vulkan", "WebGPU" }, "", { "SDL3" }, { "WebGPU" } },
        { "Web", { "WebGPU" } },
        { "Android", { "Vulkan" } },
        { "iOS", { "WebGPU", "Vulkan" }, "The engine does not build for iOS yet." },
        { "macOS", { "WebGPU", "Vulkan" }, "The engine does not build for macOS yet." } };
    return table;
}

inline const BuildTargetInfo* FindBuildTargetInfo(const std::string& name)
{
    for (const auto& info : BuildTargetTable()) if (info.name == name) return &info;
    return nullptr;
}

// How a phone may hold the picture, the usual one first.
inline const std::vector<std::string>& BuildTargetOrientations()
{
    static const std::vector<std::string> orientations{ "Landscape", "Portrait", "Any" };
    return orientations;
}

// Why an app id would be refused, or empty. The rules Android and Apple share:
// two or more words with dots between them, each a letter followed by letters
// and digits.
inline std::string AppIdProblem(const std::string& id)
{
    size_t words = 1, length = 0;
    for (const char character : id + ".")
    {
        const bool letter = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
        const bool digit = character >= '0' && character <= '9';
        if (letter || (digit && length)) { ++length; continue; }
        if (character != '.') return "The app id may only have letters, digits and dots (com.mystudio.mygame).";
        if (!length) return "Every word of the app id starts with a letter (com.mystudio.mygame).";
        ++words;
        length = 0;
    }
    return words < 3 ? "The app id needs two words or more with a dot between them (com.mystudio.mygame)." : std::string();
}

// The id a game gets that has none yet: good for tests, not for a shop.
inline std::string TestAppId(const std::string& projectName)
{
    std::string word;
    for (const char character : projectName)
        if ((character >= 'a' && character <= 'z') || (character >= '0' && character <= '9')) word += character;
        else if (character >= 'A' && character <= 'Z') word += static_cast<char>(character - 'A' + 'a');
    return "com.example.game" + word;
}

// The target this program was built for.
inline const char* CurrentBuildTarget()
{
#if defined(__EMSCRIPTEN__)
    return "Web";
#elif defined(__ANDROID__)
    return "Android";
#elif defined(__APPLE__) && defined(ENGINE_TARGET_IOS)
    return "iOS";
#elif defined(__APPLE__)
    return "macOS";
#elif defined(__linux__)
    return "Linux";
#else
    return "Windows";
#endif
}

// One target as the project has set it up.
struct BuildTargetSettings
{
    // The project's own graphics profile (ProjectSettings::graphicsProfile);
    // other values are GraphicsProfileSettings::profile.
    static constexpr int ProjectProfile = -2;

    std::string name;
    // The renderers the exported game contains. It starts with the first one
    // that works on the player's computer.
    std::vector<std::string> renderers;
    int graphicsProfile = ProjectProfile;
    std::string window;     // one of BuildTargetInfo::windows
    // Only for systems that have it (BuildTargetInfo). It stays the same for
    // the life of a game: with another one it is another game to the system.
    std::string appId;
    std::string orientation;    // one of BuildTargetOrientations()
    // A picture in the project folder, relative to it; empty: the system's usual icon.
    std::string icon;

    bool HasRenderer(const std::string& renderer) const
    { return std::find(renderers.begin(), renderers.end(), renderer) != renderers.end(); }

    // Only renderers that exist there, each once; the usual ones when none is
    // left. The usual window for one that does not exist there.
    void Normalize()
    {
        const auto* info = FindBuildTargetInfo(name);
        if (!info) return;
        std::vector<std::string> kept;
        for (const auto& renderer : renderers)
            if (std::find(info->renderers.begin(), info->renderers.end(), renderer) != info->renderers.end() &&
                std::find(kept.begin(), kept.end(), renderer) == kept.end()) kept.push_back(renderer);
        renderers = kept.empty() ? info->UsualRenderers() : std::move(kept);
        // Scene (-1), then Reference, High, Medium, Low, Auto, Custom.
        graphicsProfile = std::clamp(graphicsProfile, int(ProjectProfile), 5);
        if (std::find(info->windows.begin(), info->windows.end(), window) == info->windows.end())
            window = info->windows.front();
        const auto& orientations = BuildTargetOrientations();
        if (std::find(orientations.begin(), orientations.end(), orientation) == orientations.end())
            orientation = orientations.front();
    }
};

inline std::vector<BuildTargetSettings> DefaultBuildTargets()
{
    std::vector<BuildTargetSettings> targets;
    for (const auto& info : BuildTargetTable())
        targets.push_back({ info.name, info.UsualRenderers(), BuildTargetSettings::ProjectProfile, info.windows.front(), {},
            BuildTargetOrientations().front(), {} });
    return targets;
}

inline const BuildTargetSettings* FindBuildTarget(const std::vector<BuildTargetSettings>& targets, const std::string& name)
{
    for (const auto& target : targets) if (target.name == name) return &target;
    return nullptr;
}
inline BuildTargetSettings* FindBuildTarget(std::vector<BuildTargetSettings>& targets, const std::string& name)
{
    for (auto& target : targets) if (target.name == name) return &target;
    return nullptr;
}

// The window system of the target this program was built for.
inline std::string CurrentGameWindow(const std::vector<BuildTargetSettings>& targets)
{
    const auto* target = FindBuildTarget(targets, CurrentBuildTarget());
    return target ? target->window : std::string();
}

// Names of the graphics profiles in the project file and the commands.
inline const std::vector<std::pair<int, std::string>>& BuildTargetProfiles()
{
    static const std::vector<std::pair<int, std::string>> profiles{
        { BuildTargetSettings::ProjectProfile, "Project" }, { -1, "Scene" }, { 3, "Low" }, { 2, "Medium" },
        { 1, "High" }, { 0, "Reference" }, { 4, "Auto" }, { 5, "Custom" } };
    return profiles;
}
}
