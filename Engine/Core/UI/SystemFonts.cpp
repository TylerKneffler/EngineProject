#include "Core/UI/SystemFonts.h"

#include <cstddef>
#include <fstream>
#include <initializer_list>

#ifndef ENGINE_ASSETS_PATH
#define ENGINE_ASSETS_PATH "Engine/Core/Assets/"
#endif

namespace Engine::UI
{
namespace fs = std::filesystem;

namespace
{
// Selawik's line heights for Windows (usWinAscent and -Descent in the OS/2
// table) are Segoe UI's, the ones readers take (hhea) are not: texts would be
// a tenth larger. This puts the first where the second are.
void UseWindowsLineHeight(std::vector<uint8_t>& font)
{
    const auto number = [&](size_t at) { return at + 2 <= font.size() ? font[at] << 8 | font[at + 1] : 0; };
    const auto table = [&](const char* name) -> size_t
    {
        for (int i = 0; i < number(4); ++i)
        {
            const size_t entry = 12 + static_cast<size_t>(i) * 16;
            if (entry + 16 > font.size()) break;
            if (std::string(font.begin() + static_cast<std::ptrdiff_t>(entry), font.begin() + static_cast<std::ptrdiff_t>(entry) + 4) == name)
                return static_cast<size_t>(number(entry + 8)) << 16 | static_cast<size_t>(number(entry + 10));
        }
        return 0;
    };
    const size_t lines = table("hhea"), windows = table("OS/2");
    if (!lines || !windows || lines + 10 > font.size() || windows + 78 > font.size()) return;
    const auto write = [&](size_t at, int value) { font[at] = static_cast<uint8_t>(value >> 8); font[at + 1] = static_cast<uint8_t>(value); };
    write(lines + 4, number(windows + 74));
    write(lines + 6, -number(windows + 76));
}

fs::path FirstOf(std::initializer_list<fs::path> paths)
{
    std::error_code error;
    for (const auto& path : paths) if (fs::is_regular_file(path, error)) return path;
    return {};
}
}

const std::vector<std::string>& BundledFonts()
{
    static const std::vector<std::string> fonts{ "Fonts/Selawik-Regular.ttf", "Fonts/Selawik-Semibold.ttf", "Fonts/Selawik-Bold.ttf", "Fonts/Selawik-LICENSE.txt" };
    return fonts;
}

std::vector<uint8_t> ReadFontFile(const fs::path& path)
{
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) return {};
    const std::streamsize size = input.tellg();
    if (size <= 0) return {};
    std::vector<uint8_t> data(static_cast<size_t>(size));
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(data.data()), size)) return {};
    if (path.filename().string().rfind("Selawik", 0) == 0) UseWindowsLineHeight(data);
    return data;
}

const fs::path& DefaultFont(bool bold)
{
    const fs::path assets(ENGINE_ASSETS_PATH);
    if (bold)
    {
        static const fs::path font = FirstOf({
#ifdef _WIN32
            "C:/Windows/Fonts/seguisb.ttf", "C:/Windows/Fonts/segoeuib.ttf", "C:/Windows/Fonts/arialbd.ttf",
#endif
            assets / "Fonts/Selawik-Semibold.ttf" });
        return font;
    }
    static const fs::path font = FirstOf({
#ifdef _WIN32
        "C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/arial.ttf",
#endif
        assets / "Fonts/Selawik-Regular.ttf" });
    return font;
}

const std::vector<std::string>& ScriptFonts()
{
    static const std::vector<std::string> fonts = []
    {
        std::vector<std::string> found;
        // One of each group: every file stays in memory.
        const auto add = [&](std::initializer_list<fs::path> paths) { if (const fs::path path = FirstOf(paths); !path.empty()) found.push_back(path.generic_string()); };
#if defined(_WIN32)
        add({ "C:/Windows/Fonts/segoeui.ttf" });
        add({ "C:/Windows/Fonts/YuGothR.ttc", "C:/Windows/Fonts/msgothic.ttc" });
        add({ "C:/Windows/Fonts/seguisym.ttf" });
        add({ "C:/Windows/Fonts/malgun.ttf" });
        add({ "C:/Windows/Fonts/msyh.ttc" });
#elif defined(__APPLE__)
        add({ "/System/Library/Fonts/Supplemental/Arial.ttf", "/System/Library/Fonts/Helvetica.ttc", "/System/Library/Fonts/Core/Helvetica.ttc" });
        add({ "/System/Library/Fonts/Supplemental/Arial Unicode.ttf" });
        add({ "/System/Library/Fonts/Hiragino Sans GB.ttc", "/System/Library/Fonts/PingFang.ttc" });
#elif defined(__ANDROID__)
        add({ "/system/fonts/Roboto-Regular.ttf" });
        add({ "/system/fonts/NotoSansCJK-Regular.ttc" });
        add({ "/system/fonts/NotoSansSymbols-Regular-Subsetted.ttf" });
#elif defined(__linux__)
        // Debian and Ubuntu, Arch and SteamOS, Fedora.
        add({ "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf", "/usr/share/fonts/noto/NotoSans-Regular.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/TTF/DejaVuSans.ttf", "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",
            "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf" });
        add({ "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc", "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
            "/usr/share/fonts/google-noto-sans-cjk-fonts/NotoSansCJK-Regular.ttc" });
        add({ "/usr/share/fonts/truetype/noto/NotoSansSymbols2-Regular.ttf", "/usr/share/fonts/noto/NotoSansSymbols2-Regular.ttf" });
#endif
        return found;
    }();
    return fonts;
}
}
