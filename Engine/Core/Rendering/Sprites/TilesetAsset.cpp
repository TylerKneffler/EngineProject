#include "Core/Rendering/Sprites/TilesetAsset.h"
#include "Core/Serialization/Json.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>

namespace Engine::Rendering
{
bool TilesetAsset::Load(const std::string& path)
{
    try
    {
        const Engine::Serialization::JsonValue root = Engine::Serialization::JsonParseFile(path);
        if (!root.IsObject())
            return false;
        const auto number = [&](const char* name, int fallback)
        { return root.Has(name) ? static_cast<int>(root[name].AsFloat()) : fallback; };
        image = root.Has("image") ? root["image"].AsString() : std::string{};
        tileWidth = std::max(number("tileWidth", 16), 1);
        tileHeight = std::max(number("tileHeight", 16), 1);
        margin = std::max(number("margin", 0), 0);
        spacing = std::max(number("spacing", 0), 0);
        animations.clear();
        autoTiles.clear();
        if (root.Has("animations") && root["animations"].IsArray())
            for (size_t at = 0; at < root["animations"].ArraySize(); ++at)
            {
                const auto& entry = root["animations"].ArrayAt(at);
                if (!entry.IsObject() || !entry.Has("frames") || !entry["frames"].IsArray()) continue;
                Animation animation;
                animation.tile = entry.Has("tile") ? static_cast<int>(entry["tile"].AsFloat()) : 0;
                animation.fps = entry.Has("fps") ? std::max(entry["fps"].AsFloat(), 0.01f) : 8.f;
                for (size_t frame = 0; frame < entry["frames"].ArraySize(); ++frame)
                    animation.frames.push_back(std::max(static_cast<int>(entry["frames"].ArrayAt(frame).AsFloat()), 0));
                if (!animation.frames.empty()) animations.push_back(std::move(animation));
            }
        if (root.Has("autoTiles") && root["autoTiles"].IsArray())
            for (size_t at = 0; at < root["autoTiles"].ArraySize(); ++at)
            {
                const auto& entry = root["autoTiles"].ArrayAt(at);
                if (!entry.IsObject() || !entry.Has("tiles") || !entry["tiles"].IsArray()) continue;
                AutoTileGroup group;
                group.name = entry.Has("name") ? entry["name"].AsString() : "Group " + std::to_string(autoTiles.size() + 1);
                std::vector<int> tiles;
                for (size_t index = 0; index < std::min<size_t>(entry["tiles"].ArraySize(), BlobTileCount); ++index)
                    tiles.push_back(static_cast<int>(entry["tiles"].ArrayAt(index).AsFloat()));
                group.Assign(tiles, entry.Has("corners") && entry["corners"].AsBool());
                autoTiles.push_back(std::move(group));
            }
        m_path = std::filesystem::path(path).lexically_normal().generic_string();
        return !image.empty();
    }
    catch (...)
    {
        return false;
    }
}

bool TilesetAsset::Save() const
{
    if (m_path.empty())
        return false;
    using Engine::Serialization::JsonValue;
    JsonValue root = JsonValue::MakeObject();
    root.Set("type", JsonValue("tileset"));
    root.Set("image", JsonValue(image));
    root.Set("tileWidth", JsonValue(tileWidth));
    root.Set("tileHeight", JsonValue(tileHeight));
    root.Set("margin", JsonValue(margin));
    root.Set("spacing", JsonValue(spacing));
    if (!animations.empty())
    {
        JsonValue list = JsonValue::MakeArray();
        for (const Animation& animation : animations)
        {
            JsonValue entry = JsonValue::MakeObject();
            entry.Set("tile", JsonValue(animation.tile));
            JsonValue frames = JsonValue::MakeArray();
            for (int frame : animation.frames) frames.Push(JsonValue(frame));
            entry.Set("frames", std::move(frames));
            entry.Set("fps", JsonValue(animation.fps));
            list.Push(std::move(entry));
        }
        root.Set("animations", std::move(list));
    }
    if (!autoTiles.empty())
    {
        JsonValue list = JsonValue::MakeArray();
        for (const AutoTileGroup& group : autoTiles)
        {
            JsonValue entry = JsonValue::MakeObject();
            entry.Set("name", JsonValue(group.name));
            if (group.corners) entry.Set("corners", JsonValue(true));
            JsonValue tiles = JsonValue::MakeArray();
            for (int tile : group.tiles) tiles.Push(JsonValue(tile));
            entry.Set("tiles", std::move(tiles));
            list.Push(std::move(entry));
        }
        root.Set("autoTiles", std::move(list));
    }
    std::ofstream output(m_path, std::ios::binary | std::ios::trunc);
    if (!output)
        return false;
    output << Engine::Serialization::JsonWrite(root) << '\n';
    return static_cast<bool>(output);
}

bool TilesetAsset::SaveAs(const std::string& path)
{
    m_path = std::filesystem::path(path).lexically_normal().generic_string();
    return Save();
}

std::string TilesetAsset::ResolveImage() const
{
    if (image.empty())
        return {};
    const std::filesystem::path requested(image);
    if (requested.is_absolute())
        return requested.lexically_normal().generic_string();
    return (std::filesystem::path(m_path).parent_path() / requested).lexically_normal().generic_string();
}

glm::ivec2 TilesetAsset::Grid(uint32_t imageWidth, uint32_t imageHeight) const
{
    const auto count = [&](uint32_t size, int tile)
    {
        const int usable = static_cast<int>(size) - 2 * margin + spacing;
        return std::max(usable / std::max(tile + spacing, 1), 0);
    };
    return { count(imageWidth, tileWidth), count(imageHeight, tileHeight) };
}

glm::vec4 TilesetAsset::TilePixels(int tile, int columns) const
{
    columns = std::max(columns, 1);
    const int column = tile % columns, row = tile / columns;
    return { static_cast<float>(margin + column * (tileWidth + spacing)),
        static_cast<float>(margin + row * (tileHeight + spacing)),
        static_cast<float>(tileWidth), static_cast<float>(tileHeight) };
}

int TilesetAsset::AnimatedTile(int tile, double seconds) const
{
    for (const Animation& animation : animations)
        if (animation.tile == tile && !animation.frames.empty())
        {
            const double frame = std::floor(std::max(seconds, 0.0) * std::max(animation.fps, 0.01f));
            return animation.frames[static_cast<size_t>(std::fmod(frame, double(animation.frames.size())))];
        }
    return tile;
}

bool TilesetAsset::IsAnimated(int tile) const
{
    for (const Animation& animation : animations)
        if (animation.tile == tile && animation.frames.size() > 1) return true;
    return false;
}

int TilesetAsset::AutoTileGroupOf(int tile) const
{
    if (tile < 0) return -1;
    for (size_t group = 0; group < autoTiles.size(); ++group)
        for (int member : autoTiles[group].tiles)
            if (member == tile) return static_cast<int>(group);
    return -1;
}

int TilesetAsset::FindAutoTileGroup(const std::string& name) const
{
    for (size_t group = 0; group < autoTiles.size(); ++group)
        if (autoTiles[group].name == name) return static_cast<int>(group);
    return -1;
}

void TilesetAsset::AutoTileGroup::Assign(const std::vector<int>& given, bool withCorners)
{
    corners = withCorners || given.size() > 16;
    tiles.assign(corners ? BlobTileCount : 16, -1);
    std::copy_n(given.begin(), std::min(given.size(), tiles.size()), tiles.begin());
}

int TilesetAsset::ReduceNeighbours(int neighbours)
{
    neighbours &= 255;
    const bool up = neighbours & 1, right = neighbours & 4, down = neighbours & 16, left = neighbours & 64;
    if (!(up && right)) neighbours &= ~2;
    if (!(right && down)) neighbours &= ~8;
    if (!(down && left)) neighbours &= ~32;
    if (!(left && up)) neighbours &= ~128;
    return neighbours;
}

namespace
{
struct BlobTable
{
    std::array<int, 47> masks{};
    std::array<int, 256> indices{};
    BlobTable()
    {
        int count = 0;
        for (int mask = 0; mask < 256; ++mask)
            if (TilesetAsset::ReduceNeighbours(mask) == mask) masks[static_cast<size_t>(count++)] = mask;
        for (int mask = 0; mask < 256; ++mask)
        {
            const int reduced = TilesetAsset::ReduceNeighbours(mask);
            indices[static_cast<size_t>(mask)] = static_cast<int>(
                std::find(masks.begin(), masks.end(), reduced) - masks.begin());
        }
    }
};
const BlobTable& Blob()
{
    static const BlobTable table;
    return table;
}
}

int TilesetAsset::BlobMask(int index)
{
    return index >= 0 && index < BlobTileCount ? Blob().masks[static_cast<size_t>(index)] : 0;
}

int TilesetAsset::BlobIndex(int neighbours)
{
    return Blob().indices[static_cast<size_t>(neighbours & 255)];
}

int TilesetAsset::SideMask(int neighbours)
{
    return (neighbours & 1 ? 1 : 0) | (neighbours & 4 ? 2 : 0) | (neighbours & 16 ? 4 : 0) | (neighbours & 64 ? 8 : 0);
}

int TilesetAsset::AutoTileFor(int group, int neighbours) const
{
    if (group < 0 || group >= static_cast<int>(autoTiles.size())) return -1;
    const AutoTileGroup& entry = autoTiles[static_cast<size_t>(group)];
    const auto& tiles = entry.tiles;
    const auto at = [&](int index) { return index >= 0 && index < static_cast<int>(tiles.size()) ? tiles[size_t(index)] : -1; };
    if (entry.corners)
    {
        if (const int tile = at(BlobIndex(neighbours)); tile >= 0) return tile;
        if (const int tile = at(BlobIndex(neighbours & (1 | 4 | 16 | 64))); tile >= 0) return tile;
    }
    else if (const int tile = at(SideMask(neighbours)); tile >= 0) return tile;
    for (size_t index = tiles.size(); index-- > 0;)
        if (tiles[index] >= 0) return tiles[index];
    return -1;
}

std::string TilesetAsset::FormatTiles(const int* tiles, size_t count)
{
    std::string text;
    for (size_t index = 0; index < count; ++index)
        text += (index ? "," : "") + std::to_string(tiles[index]);
    return text;
}

bool TilesetAsset::ParseTiles(const std::string& text, std::vector<int>& tiles)
{
    tiles.clear();
    std::string number;
    const auto flush = [&]()
    {
        if (number.empty()) return true;
        try { size_t used = 0; tiles.push_back(std::stoi(number, &used)); if (used != number.size()) return false; }
        catch (...) { return false; }
        number.clear();
        return true;
    };
    for (char c : text)
    {
        if (c == ',' || c == ' ' || c == ';' || c == '\t') { if (!flush()) return false; }
        else number += c;
    }
    return flush();
}
}
