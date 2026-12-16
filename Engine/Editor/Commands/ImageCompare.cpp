#include "Editor/Commands/ImageCompare.h"

#include <algorithm>
#include <cstdlib>

namespace Engine::Editor
{
ImageDifference CompareImages(const std::vector<uint8_t>& first, const std::vector<uint8_t>& second,
    uint32_t width, uint32_t height, int threshold, std::vector<uint8_t>* picture, double gain)
{
    ImageDifference result;
    const size_t pixels = static_cast<size_t>(width) * height;
    if (!pixels || first.size() < pixels * 4 || second.size() < pixels * 4) return result;
    if (picture) picture->assign(pixels * 4, 255);
    uint64_t sum = 0, changed = 0;
    for (size_t index = 0; index < pixels; ++index)
    {
        int difference[3];
        for (size_t channel = 0; channel < 3; ++channel)
        {
            const size_t at = index * 4 + channel;
            difference[channel] = std::abs(static_cast<int>(first[at]) - static_cast<int>(second[at]));
            if (picture) (*picture)[at] = static_cast<uint8_t>(std::min(255., difference[channel] * gain));
        }
        const int value = (difference[0] * 299 + difference[1] * 587 + difference[2] * 114 + 500) / 1000;
        sum += value;
        result.maximum = std::max(result.maximum, value);
        if (std::max({ difference[0], difference[1], difference[2] }) <= threshold) continue;
        const auto x = static_cast<uint32_t>(index % width), y = static_cast<uint32_t>(index / width);
        if (!changed++) { result.left = result.right = x; result.top = result.bottom = y; }
        result.left = std::min(result.left, x);
        result.right = std::max(result.right, x);
        result.bottom = y;
    }
    result.mean = static_cast<double>(sum) / static_cast<double>(pixels);
    result.changed = static_cast<double>(changed) / static_cast<double>(pixels);
    return result;
}
}
