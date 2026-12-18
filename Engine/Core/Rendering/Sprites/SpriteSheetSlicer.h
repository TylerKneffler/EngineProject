#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Cuts an image into sprite frames and writes them into a .spritesheet (SpriteSheetAsset):
// the asset inspector's Slice section and `engine spritesheet slice` both use it.
namespace Engine::Rendering
{
struct SpriteSliceRect
{
    int x = 0, y = 0, width = 0, height = 0;
};

struct SpriteSliceSettings
{
    // Grid: cells of cellWidth x cellHeight after `margin`, `spacing` apart. Automatic (cellWidth 0):
    // the bounding box of every group of touching pixels whose alpha is above alphaThreshold,
    // boxes closer than `merge` pixels joined, smaller than minimumSize left out.
    int cellWidth = 0, cellHeight = 0;
    int margin = 0, spacing = 0;
    bool skipEmpty = true;      // grid: leave out cells without a visible pixel
    int alphaThreshold = 0;     // 0..254
    int merge = 1;              // automatic
    int minimumSize = 2;        // automatic, pixels on the longer side
};

class SpriteSheetSlicer
{
public:
    // RGBA8 pixels, rows from the top. Frames are in reading order: rows from the top, then left to right.
    static std::vector<SpriteSliceRect> Slice(const uint8_t* rgba, int width, int height, const SpriteSliceSettings& settings);
    // Decodes the image and slices it; false with the reason in error.
    static bool SliceFile(const std::string& imagePath, const SpriteSliceSettings& settings,
        std::vector<SpriteSliceRect>& frames, std::string& error, int* imageWidth = nullptr, int* imageHeight = nullptr);
    // Writes the frames as the animation `animation` of the sheet at sheetPath, keeping its other animations
    // (a new file when there is none). The image is stored from the sheet's folder. False with the reason in error.
    static bool WriteAnimation(const std::string& sheetPath, const std::string& imagePath, const std::string& animation,
        const std::vector<SpriteSliceRect>& frames, float frameDuration, bool loop, std::string& error);
};
}
