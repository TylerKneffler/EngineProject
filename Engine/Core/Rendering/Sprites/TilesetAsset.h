#pragma once

#include <glm/glm.hpp>
#include <array>
#include <string>
#include <vector>

// A .tileset file: an image cut into equal tiles, numbered from 0 left to right, then top to
// bottom. JSON: { "type": "tileset", "image": "tiles.png", "tileWidth": 16, "tileHeight": 16,
// "margin": 0, "spacing": 0 }. The image is found beside the file.
//
// Optional:
//   "animations": [ { "tile": 4, "frames": [4, 5, 6, 7], "fps": 8 } ]  a cell with the tile shows the frames
//   "autoTiles": [ { "name": "Ground", "tiles": [16 tiles] } ]        a cell painted with the group gets the tile
//       for which of its four neighbours are of the group too: index = up 1 + right 2 + down 4 + left 8
//       (0 alone, 15 surrounded); -1 entries fall back to the last tile given.
//   "autoTiles": [ { "name": "Ground", "corners": true, "tiles": [47 tiles] } ]   the blob set: the corners count
//       too, a corner only when both sides beside it are of the group. Neighbour bits clockwise from up: up 1,
//       up-right 2, right 4, down-right 8, down 16, down-left 32, left 64, up-left 128; the 47 masks that can
//       occur, in increasing order, are the indices (BlobMask). A -1 entry falls back to the tile for the
//       same sides without corners, then to the last tile given.
namespace Engine::Rendering
{
class TilesetAsset
{
public:
    std::string image;
    int tileWidth = 16;
    int tileHeight = 16;
    int margin = 0;   // image pixels round the tiles
    int spacing = 0;  // image pixels between tiles

    struct Animation
    {
        int tile = 0;
        std::vector<int> frames;
        float fps = 8.f;
    };
    struct AutoTileGroup
    {
        std::string name;
        bool corners = false;      // the 47-tile blob set, else 16 by sides
        std::vector<int> tiles;    // 16 or 47 entries
        AutoTileGroup() { tiles.assign(16, -1); }
        // Takes up to 47 tiles: more than 16 (or `corners`) makes it a blob group; the rest are -1.
        void Assign(const std::vector<int>& given, bool withCorners);
    };
    static constexpr int BlobTileCount = 47;
    // The neighbour mask of blob index 0..46, and the index of a mask (corners without both sides dropped).
    static int BlobMask(int index);
    static int BlobIndex(int neighbours);
    // Corners kept only where both sides beside them are set.
    static int ReduceNeighbours(int neighbours);
    std::vector<Animation> animations;
    std::vector<AutoTileGroup> autoTiles;

    bool Load(const std::string& path);
    bool Save() const;
    bool SaveAs(const std::string& path);
    const std::string& GetPath() const { return m_path; }
    std::string ResolveImage() const;

    // Columns and rows of tiles in an image of this size.
    glm::ivec2 Grid(uint32_t imageWidth, uint32_t imageHeight) const;
    // The tile's left, top, width and height in image pixels (tile from 0).
    glm::vec4 TilePixels(int tile, int columns) const;

    // The tile a cell with `tile` shows `seconds` into its animation (the tile itself without one).
    int AnimatedTile(int tile, double seconds) const;
    bool IsAnimated(int tile) const;
    // The auto-tile group a tile belongs to, or -1; the group by name, or -1.
    int AutoTileGroupOf(int tile) const;
    int FindAutoTileGroup(const std::string& name) const;
    // The group's tile for the eight neighbours of the group (up 1, up-right 2, right 4, down-right 8,
    // down 16, down-left 32, left 64, up-left 128); a group by sides ignores the corners.
    int AutoTileFor(int group, int neighbours) const;
    // A side group's index (up 1 + right 2 + down 4 + left 8) for eight-neighbour bits.
    static int SideMask(int neighbours);

    // "4,5,6" and back; false for text that is not whole numbers separated by commas or spaces.
    static std::string FormatTiles(const int* tiles, size_t count);
    static bool ParseTiles(const std::string& text, std::vector<int>& tiles);

private:
    std::string m_path;
};
}
