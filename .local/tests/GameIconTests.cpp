// The game's icon (Editor/Export/GameIcon.h): scaling keeps colours and clear
// edges, and the Windows icon holds a readable picture for every size.
#include "Editor/Export/GameIcon.h"
#include "Editor/Core/Paint/PngPaintWriter.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>

namespace fs = std::filesystem;

namespace
{
void Require(bool value, const char* what)
{
    if (value) return;
    std::fprintf(stderr, "GameIconTests failed: %s\n", what);
    std::exit(1);
}
const uint8_t* Pixel(const Engine::Editor::IconPicture& icon, uint32_t x, uint32_t y) { return &icon.rgba[(y * icon.size + x) * 4]; }
}

int main()
{
    const fs::path folder = fs::temp_directory_path() / "GameIconTests";
    fs::remove_all(folder);
    fs::create_directories(folder);
    // 100 x 50: left half red, right half clear green.
    std::vector<uint8_t> rgba(100 * 50 * 4);
    for (int y = 0; y < 50; ++y)
        for (int x = 0; x < 100; ++x)
        {
            uint8_t* pixel = &rgba[(y * 100 + x) * 4];
            pixel[x < 50 ? 0 : 1] = 255;
            pixel[3] = x < 50 ? 255 : 0;
        }
    std::string error;
    Require(Engine::Editor::Paint::SavePng(folder / "wide.png", 100, 50, rgba, error), "the test's picture");

    for (const uint32_t size : { 10u, 16u, 100u, 256u })
    {
        const auto icon = Engine::Editor::LoadIconPicture(folder / "wide.png", size);
        Require(icon.size == size && icon.rgba.size() == size * size * 4, "the size asked for");
        const auto* red = Pixel(icon, size / 4, size / 2);
        Require(red[0] == 255 && red[1] == 0 && red[3] == 255, "the picture keeps its colour");
        Require(Pixel(icon, size * 3 / 4, size / 2)[3] == 0, "clear stays clear");
        Require(Pixel(icon, size / 4, 0)[3] == 0 && Pixel(icon, size / 4, size - 1)[3] == 0, "clear above and below a wide picture");
        const auto* edge = Pixel(icon, size / 2, size / 2);
        Require(edge[1] == 0, "a clear pixel's colour does not show at the edge");
    }

    const fs::path file = folder / "game.ico";
    Engine::Editor::WriteWindowsIcon(folder / "wide.png", file);
    std::ifstream stream(file, std::ios::binary);
    const std::vector<uint8_t> bytes{ std::istreambuf_iterator<char>(stream), {} };
    stream.close();
    const auto number = [&](size_t at) { uint32_t value; std::memcpy(&value, &bytes[at], 4); return value; };
    Require(bytes.size() > 6 && bytes[2] == 1 && bytes[4] == 6, "an icon file of six sizes");
    size_t end = 6 + 6 * 16;
    for (size_t i = 0; i < 6; ++i)
    {
        const size_t at = 6 + i * 16;
        Require(number(at + 12) == end, "each picture follows the one before");
        Require(std::memcmp(&bytes[end], "\x89PNG", 4) == 0, "each picture is a PNG");
        const uint32_t width = (bytes[end + 18] << 8) | bytes[end + 19];
        Require(width == (bytes[at] ? bytes[at] : 256u), "each has the size the directory says");
        end += number(at + 8);
    }
    Require(end == bytes.size(), "nothing else in the file");
    Require(std::distance(fs::directory_iterator(folder), {}) == 2, "no other file left behind");

    for (const char* bad : { "missing.png", "text.png" })
    {
        if (std::string(bad) == "text.png") std::ofstream(folder / bad) << "not a picture";
        bool refused = false;
        try { Engine::Editor::WriteWindowsIcon(folder / bad, folder / "bad.ico"); }
        catch (const std::runtime_error& problem) { refused = std::string(problem.what()).find(bad) != std::string::npos; }
        Require(refused, "a file that is no picture is named in the error");
    }
    fs::remove_all(folder);
    std::printf("GameIconTests passed\n");
    return 0;
}
