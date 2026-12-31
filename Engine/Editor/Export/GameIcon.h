#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

// The game's icon in the forms the systems want, from one picture of any size
// (BuildTargetSettings::icon).
namespace Engine::Editor
{
struct IconPicture
{
    uint32_t size = 0;              // square
    std::vector<uint8_t> rgba;
};

// Smaller by averaging, larger by interpolation; a picture that is not square
// gets clear edges. Throws std::runtime_error when the file is no picture.
IconPicture LoadIconPicture(const std::filesystem::path& picture, uint32_t size);

// Both throw std::runtime_error. The .ico holds 16 to 256 pixels.
void WriteIconPng(const std::filesystem::path& picture, uint32_t size, const std::filesystem::path& file);
void WriteWindowsIcon(const std::filesystem::path& picture, const std::filesystem::path& file);
}
