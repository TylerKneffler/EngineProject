#pragma once

#include "Core/UI/Kit/DrawList.h"
#include <functional>

namespace Engine::UiKit
{
// Draws draw lists into memory, for tests and pictures without a GPU or a window. ShadePixel in the .cpp is the same
// code as the pixel shader of UiKit.hlsl.
struct SoftwareImage
{
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> pixels;        // RGBA
    void Resize(uint32_t newWidth, uint32_t newHeight, const Color& fill);
};

// `sample`: the colour of any texture but the font's, by texture coordinates; may be empty.
void RenderSoftware(SoftwareImage& image, const std::vector<const DrawList*>& lists, const FontAtlas& fonts,
    const std::function<Color(TextureId, Vec2)>& sample = {});
}
