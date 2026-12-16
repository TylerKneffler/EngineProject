#pragma once

#include <cstdint>
#include <vector>

// Standard library only.
namespace Engine::Editor
{
// Mean and maximum are luminance, 0 to 255, as tools/capture_view.py measures
// them. Changed pixels go by their largest channel: blue weighs little in luminance.
struct ImageDifference
{
    double mean = 0.;
    int maximum = 0;
    double changed = 0.;        // the share of pixels that differ by more than the threshold, 0 to 1
    // The area those pixels are in; empty (right < left) when none do.
    uint32_t left = 1, top = 1, right = 0, bottom = 0;
};

// Both are tightly packed RGBA8 of the same size. `picture`, when given, gets
// the difference of every channel times `gain`.
ImageDifference CompareImages(const std::vector<uint8_t>& first, const std::vector<uint8_t>& second,
    uint32_t width, uint32_t height, int threshold = 8, std::vector<uint8_t>* picture = nullptr, double gain = 4.);
}
