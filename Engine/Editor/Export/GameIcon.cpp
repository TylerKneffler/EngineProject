#include "pch.h"
#include "Editor/Export/GameIcon.h"
#include "Editor/Core/Paint/PngPaintWriter.h"

#include <stb_image.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>

namespace Engine::Editor
{
namespace fs = std::filesystem;

namespace
{
std::vector<uint8_t> ReadBytes(const fs::path& file)
{
    std::ifstream stream(file, std::ios::binary);
    return { std::istreambuf_iterator<char>(stream), {} };
}

struct Source
{
    int width = 0, height = 0;
    std::unique_ptr<stbi_uc, void(*)(void*)> pixels{ nullptr, stbi_image_free };
};

Source Load(const fs::path& picture)
{
    const auto bytes = ReadBytes(picture);
    Source source;
    if (!bytes.empty())
        source.pixels.reset(stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &source.width, &source.height, nullptr, 4));
    if (!source.pixels)
        throw std::runtime_error("The icon " + picture.string() + (bytes.empty() ? " does not exist" : " is not a picture (PNG, JPEG, BMP or TGA)"));
    return source;
}

IconPicture Scale(const Source& source, uint32_t size)
{
    IconPicture icon{ size, std::vector<uint8_t>(static_cast<size_t>(size) * size * 4) };
    const float side = static_cast<float>(std::max(source.width, source.height)), step = side / static_cast<float>(size);
    const float left = (side - static_cast<float>(source.width)) * .5f, top = (side - static_cast<float>(source.height)) * .5f;
    // The pixels under one of the icon, each weighed by how much of it is covered.
    const float reach = std::max(step, 1.f);
    for (uint32_t y = 0; y < size; ++y)
        for (uint32_t x = 0; x < size; ++x)
        {
            const float centerX = (static_cast<float>(x) + .5f) * step - left, centerY = (static_cast<float>(y) + .5f) * step - top;
            const float x0 = centerX - reach * .5f, x1 = centerX + reach * .5f, y0 = centerY - reach * .5f, y1 = centerY + reach * .5f;
            float sum[3]{}, alpha = 0.f, total = 0.f;
            for (int row = static_cast<int>(std::floor(y0)); row < static_cast<int>(std::ceil(y1)); ++row)
                for (int column = static_cast<int>(std::floor(x0)); column < static_cast<int>(std::ceil(x1)); ++column)
                {
                    const float weight = std::max(0.f, std::min(x1, column + 1.f) - std::max(x0, static_cast<float>(column))) *
                        std::max(0.f, std::min(y1, row + 1.f) - std::max(y0, static_cast<float>(row)));
                    total += weight;
                    if (row < 0 || column < 0 || row >= source.height || column >= source.width) continue;
                    const stbi_uc* pixel = source.pixels.get() + (static_cast<size_t>(row) * source.width + column) * 4;
                    alpha += weight * pixel[3];
                    for (int channel = 0; channel < 3; ++channel) sum[channel] += weight * pixel[3] * pixel[channel];
                }
            uint8_t* out = &icon.rgba[(static_cast<size_t>(y) * size + x) * 4];
            for (int channel = 0; channel < 3; ++channel)
                out[channel] = alpha > 0.f ? static_cast<uint8_t>(std::clamp(sum[channel] / alpha + .5f, 0.f, 255.f)) : 0;
            out[3] = total > 0.f ? static_cast<uint8_t>(std::clamp(alpha / total + .5f, 0.f, 255.f)) : 0;
        }
    return icon;
}

void Save(const IconPicture& icon, const fs::path& file)
{
    std::string error;
    fs::create_directories(file.parent_path());
    if (!Paint::SavePng(file, icon.size, icon.size, icon.rgba, error)) throw std::runtime_error("The icon was not written: " + error);
}
}

IconPicture LoadIconPicture(const fs::path& picture, uint32_t size) { return Scale(Load(picture), size); }

void WriteIconPng(const fs::path& picture, uint32_t size, const fs::path& file) { Save(LoadIconPicture(picture, size), file); }

// A directory of pictures, each a whole PNG file.
void WriteWindowsIcon(const fs::path& picture, const fs::path& file)
{
    const Source source = Load(picture);
    const uint32_t sizes[] = { 256, 64, 48, 32, 24, 16 };
    std::vector<uint8_t> header, pictures;
    const auto number = [&](uint32_t value, int bytes) { for (int i = 0; i < bytes; ++i) header.push_back(static_cast<uint8_t>(value >> (8 * i))); };
    number(0, 2);
    number(1, 2);   // icons, not cursors
    number(static_cast<uint32_t>(std::size(sizes)), 2);
    const size_t begin = 6 + 16 * std::size(sizes);
    fs::path one = file;
    one += ".png";
    for (const uint32_t size : sizes)
    {
        Save(Scale(source, size), one);
        const auto png = ReadBytes(one);
        number(size == 256 ? 0 : size, 1);
        number(size == 256 ? 0 : size, 1);
        number(0, 2);
        number(1, 2);
        number(32, 2);
        number(static_cast<uint32_t>(png.size()), 4);
        number(static_cast<uint32_t>(begin + pictures.size()), 4);
        pictures.insert(pictures.end(), png.begin(), png.end());
    }
    std::error_code ignored;
    fs::remove(one, ignored);
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(header.data()), static_cast<std::streamsize>(header.size()));
    out.write(reinterpret_cast<const char*>(pictures.data()), static_cast<std::streamsize>(pictures.size()));
    if (!out.flush()) throw std::runtime_error("Could not write " + file.string());
}
}
