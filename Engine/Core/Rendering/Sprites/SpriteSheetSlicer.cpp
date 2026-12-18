#include "Core/Rendering/Sprites/SpriteSheetSlicer.h"
#include "Core/Serialization/Json.h"

#include <stb_image.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace Engine::Rendering
{
namespace
{
bool Visible(const uint8_t* rgba, int width, int x, int y, int threshold)
{
    return rgba[(size_t(y) * width + x) * 4 + 3] > threshold;
}

bool Touch(const SpriteSliceRect& a, const SpriteSliceRect& b, int gap)
{
    return a.x - gap < b.x + b.width && b.x - gap < a.x + a.width &&
        a.y - gap < b.y + b.height && b.y - gap < a.y + a.height;
}

// Reading order: a frame belongs to the row of the first frame whose vertical span it overlaps.
void SortReadingOrder(std::vector<SpriteSliceRect>& frames)
{
    std::sort(frames.begin(), frames.end(), [](const auto& a, const auto& b) { return a.y < b.y; });
    std::vector<SpriteSliceRect> ordered;
    ordered.reserve(frames.size());
    size_t start = 0;
    while (start < frames.size())
    {
        int bottom = frames[start].y + frames[start].height;
        size_t end = start + 1;
        while (end < frames.size() && frames[end].y < bottom)
            bottom = std::max(bottom, frames[end].y + frames[end].height), ++end;
        std::sort(frames.begin() + std::ptrdiff_t(start), frames.begin() + std::ptrdiff_t(end),
            [](const auto& a, const auto& b) { return a.x < b.x; });
        ordered.insert(ordered.end(), frames.begin() + std::ptrdiff_t(start), frames.begin() + std::ptrdiff_t(end));
        start = end;
    }
    frames = std::move(ordered);
}
}

std::vector<SpriteSliceRect> SpriteSheetSlicer::Slice(const uint8_t* rgba, int width, int height,
    const SpriteSliceSettings& settings)
{
    std::vector<SpriteSliceRect> frames;
    if (!rgba || width <= 0 || height <= 0) return frames;
    const int threshold = std::clamp(settings.alphaThreshold, 0, 254);
    if (settings.cellWidth > 0 && settings.cellHeight > 0)
    {
        const int stepX = settings.cellWidth + std::max(settings.spacing, 0);
        const int stepY = settings.cellHeight + std::max(settings.spacing, 0);
        for (int y = std::max(settings.margin, 0); y + settings.cellHeight <= height; y += stepY)
            for (int x = std::max(settings.margin, 0); x + settings.cellWidth <= width; x += stepX)
            {
                bool visible = !settings.skipEmpty;
                for (int row = y; row < y + settings.cellHeight && !visible; ++row)
                    for (int column = x; column < x + settings.cellWidth && !visible; ++column)
                        visible = Visible(rgba, width, column, row, threshold);
                if (visible) frames.push_back({ x, y, settings.cellWidth, settings.cellHeight });
            }
        return frames;
    }

    // Automatic: flood the visible pixels into groups (4-connected), one box each.
    std::vector<uint8_t> seen(size_t(width) * height, 0);
    std::vector<int> stack;
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
        {
            const size_t index = size_t(y) * width + x;
            if (seen[index] || !Visible(rgba, width, x, y, threshold)) continue;
            SpriteSliceRect box{ x, y, 1, 1 };
            int right = x, bottom = y;
            seen[index] = 1;
            stack.assign(1, int(index));
            while (!stack.empty())
            {
                const int at = stack.back();
                stack.pop_back();
                const int px = at % width, py = at / width;
                box.x = std::min(box.x, px); box.y = std::min(box.y, py);
                right = std::max(right, px); bottom = std::max(bottom, py);
                const int neighbours[4][2] = { { px + 1, py }, { px - 1, py }, { px, py + 1 }, { px, py - 1 } };
                for (const auto& n : neighbours)
                {
                    if (n[0] < 0 || n[1] < 0 || n[0] >= width || n[1] >= height) continue;
                    const size_t next = size_t(n[1]) * width + n[0];
                    if (seen[next] || !Visible(rgba, width, n[0], n[1], threshold)) continue;
                    seen[next] = 1;
                    stack.push_back(int(next));
                }
            }
            box.width = right - box.x + 1;
            box.height = bottom - box.y + 1;
            frames.push_back(box);
        }
    // Join boxes that touch or nearly do (a sprite's loose pixels, eyes, sparks).
    const int gap = std::max(settings.merge, 0);
    for (bool joined = true; joined;)
    {
        joined = false;
        for (size_t a = 0; a < frames.size() && !joined; ++a)
            for (size_t b = a + 1; b < frames.size(); ++b)
                if (Touch(frames[a], frames[b], gap))
                {
                    const int left = std::min(frames[a].x, frames[b].x), top = std::min(frames[a].y, frames[b].y);
                    const int right = std::max(frames[a].x + frames[a].width, frames[b].x + frames[b].width);
                    const int bottom = std::max(frames[a].y + frames[a].height, frames[b].y + frames[b].height);
                    frames[a] = { left, top, right - left, bottom - top };
                    frames.erase(frames.begin() + std::ptrdiff_t(b));
                    joined = true;
                    break;
                }
    }
    frames.erase(std::remove_if(frames.begin(), frames.end(), [&](const auto& frame)
        { return std::max(frame.width, frame.height) < settings.minimumSize; }), frames.end());
    SortReadingOrder(frames);
    return frames;
}

bool SpriteSheetSlicer::SliceFile(const std::string& imagePath, const SpriteSliceSettings& settings,
    std::vector<SpriteSliceRect>& frames, std::string& error, int* imageWidth, int* imageHeight)
{
    int width = 0, height = 0, channels = 0;
    stbi_uc* pixels = stbi_load(imagePath.c_str(), &width, &height, &channels, 4);
    if (!pixels)
    {
        error = "Could not read the image " + imagePath + (stbi_failure_reason() ? std::string(": ") + stbi_failure_reason() : "");
        return false;
    }
    frames = Slice(pixels, width, height, settings);
    stbi_image_free(pixels);
    if (imageWidth) *imageWidth = width;
    if (imageHeight) *imageHeight = height;
    if (frames.empty())
        error = settings.cellWidth > 0 ? "No cell of the grid has a visible pixel." : "The image has no visible pixel.";
    return !frames.empty();
}

bool SpriteSheetSlicer::WriteAnimation(const std::string& sheetPath, const std::string& imagePath,
    const std::string& animation, const std::vector<SpriteSliceRect>& frames, float frameDuration, bool loop,
    std::string& error)
{
    namespace fs = std::filesystem;
    using Engine::Serialization::JsonValue;
    JsonValue root = JsonValue::MakeObject();
    std::error_code exists;
    if (fs::exists(fs::u8path(sheetPath), exists))
    {
        try { root = Engine::Serialization::JsonParseFile(sheetPath); }
        catch (const std::exception& failure) { error = sheetPath + " is not JSON: " + failure.what(); return false; }
        if (!root.IsObject()) { error = sheetPath + " is not a JSON sprite sheet."; return false; }
    }
    std::error_code relativeError;
    const fs::path relative = fs::relative(fs::u8path(imagePath), fs::u8path(sheetPath).parent_path(), relativeError);
    const std::string image = relativeError || relative.empty() ? imagePath : relative.generic_u8string();
    if (!root.Has("image")) root.Set("image", JsonValue(image));
    const bool otherImage = root["image"].AsString() != image;

    JsonValue list = JsonValue::MakeArray();
    for (const SpriteSliceRect& frame : frames)
    {
        JsonValue entry = JsonValue::MakeObject();
        if (otherImage) entry.Set("image", JsonValue(image));
        entry.Set("x", JsonValue(frame.x));
        entry.Set("y", JsonValue(frame.y));
        entry.Set("width", JsonValue(frame.width));
        entry.Set("height", JsonValue(frame.height));
        entry.Set("duration", JsonValue(frameDuration));
        list.Push(std::move(entry));
    }
    JsonValue clip = JsonValue::MakeObject();
    clip.Set("loop", JsonValue(loop));
    clip.Set("frames", std::move(list));
    if (!root.Has("animations") || !root["animations"].IsObject())
    {
        if (root.Has("animations"))
        {
            error = sheetPath + " lists its animations as an array; slicing writes the named form only.";
            return false;
        }
        root.Set("animations", JsonValue::MakeObject());
    }
    root["animations"].Set(animation, std::move(clip));
    std::ofstream output(fs::u8path(sheetPath), std::ios::binary | std::ios::trunc);
    if (!output) { error = "Could not write " + sheetPath; return false; }
    output << Engine::Serialization::JsonWrite(root) << '\n';
    return static_cast<bool>(output);
}
}
