#pragma once

#include "Core/Component.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Rendering/Sprites/TilesetAsset.h"
#include <filesystem>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace Engine::Components
{
class Texture;

// A grid of tiles from a .tileset (TilesetAsset). Cell (x, y) covers x..x+1 by y..y+1 cells
// from the object's origin, y up. The tiles are kept in chunks of Chunk Size x Chunk Size
// cells; each chunk is one draw, with Sprite.hlsl (unlit, the same filter, blend and sorting
// as sprites), rebuilt only when one of its cells changes.
class Tilemap : public Engine::Core::Component
{
public:
    using Vertex = Engine::Model::AnimationVertex;
    using IGraphicsBuffer = Engine::Graphics::IGraphicsBuffer;

    Tilemap();
    bool RequiresUpdate() const override { return false; }

    PROPERTY(Inspector, EditAnywhere, Category = "Tilemap")
    std::string tileset;
    PROPERTY(Inspector, EditAnywhere, Category = "Tilemap")
    int sortingLayer = 0;
    // A named sorting layer of the project; its order replaces sortingLayer.
    PROPERTY(Inspector, EditAnywhere, Category = "Tilemap")
    std::string sortingLayerName;
    int GetSortingOrder() const;
    // 2D lights (Light2D): lit by them once the scene has one; off draws it as it is (UI, glowing things).
    PROPERTY(Inspector, EditAnywhere, Category = "Tilemap")
    bool lit = true;
    // A normal map laid out like the tileset's image, for 2D lights.
    PROPERTY(Inspector, EditAnywhere, Category = "Tilemap")
    std::string normalMap;
    // A cell's size in world units.
    PROPERTY(Inspector, EditAnywhere, Category = "Tilemap", ClampMin = "0.001")
    float cellWidth = 1.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Tilemap", ClampMin = "0.001")
    float cellHeight = 1.f;
    // Cells along a chunk's side: one draw and one rebuild for each chunk.
    PROPERTY(Inspector, EditAnywhere, Category = "Tilemap", ClampMin = "4", ClampMax = "128")
    int chunkSize = 16;
    // Smooth, or Nearest: hard pixels, for pixel art.
    PROPERTY(Inspector, EditAnywhere, Category = "Tilemap")
    std::string filter = "Nearest";
    // Alpha, Additive, Multiply or Premultiplied.
    PROPERTY(Inspector, EditAnywhere, Category = "Tilemap")
    std::string blend = "Alpha";
    PROPERTY(Inspector, EditAnywhere, Category = "Tilemap")
    glm::vec3 tint { 1.f, 1.f, 1.f };
    PROPERTY(Inspector, EditAnywhere, Category = "Tilemap")
    float alpha = 1.f;
    // The cells, saved as "x,y,tile" entries separated by ';'. Edit them with SetTile (the
    // editor's tile tools and `engine tilemap` commands).
    PROPERTY(Inspector, EditAnywhere, Category = "Tilemap")
    std::string tiles;

    void Deserialize(const JsonValue& value) override;
    JsonValue Serialize() const override;
    void OnAfterDeserialize(IGraphicsProvider* graphicsProvider) override;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;
    std::vector<Action> GetActions() override;

    // -1: no tile.
    int GetTile(int x, int y) const;
    // A tile below 0 erases the cell. True when the cell changed.
    bool SetTile(int x, int y, int tile);
    void ClearTiles();
    // Paints a cell with one of the tileset's auto-tile groups (-1 erases), then fits it and its
    // four neighbours of the same group to their neighbours. True when a cell changed.
    bool SetAutoTile(int x, int y, int group);
    // The auto-tile group of the cell's tile, or -1.
    int AutoTileGroupAt(int x, int y) const;
    size_t GetTileCount() const { return m_tileCount; }
    // Changes whenever a cell does (a tilemap collider rebuilds on it).
    uint64_t GetRevision() const { return m_revision; }
    // The smallest and largest cell with a tile; false when there is none.
    bool GetTileBounds(glm::ivec2& minimum, glm::ivec2& maximum) const;
    // Every cell with a tile, in no particular order.
    std::vector<std::pair<glm::ivec2, int>> GetTiles() const;
    // The cell a point of the object's local plane falls in, and a cell's centre there.
    glm::ivec2 LocalToCell(const glm::vec2& local) const;
    glm::vec2 CellCenter(const glm::ivec2& cell) const;
    // The tileset's columns and rows; 0, 0 until its image has loaded.
    glm::ivec2 GetTilesetGrid() const { return m_grid; }
    const Engine::Rendering::TilesetAsset& GetTilesetAsset() const { return m_tileset; }
    const Texture* GetTexture() const { return m_texture.get(); }
    size_t GetChunkCount() const { return m_chunks.size(); }

    // What the renderer needs for one chunk (SceneRendererFramePreparation): the quad is
    // the chunk's area, center and size in the object's local plane, as a sprite's.
    struct ChunkRenderData
    {
        IGraphicsBuffer* vertexBuffer = nullptr;
        uint32_t vertexCount = 0;
        const Texture* texture = nullptr;
        glm::vec2 center{ 0.f };
        glm::vec2 size{ 1.f };
        glm::vec4 parameters{ 0.f }; // Sprite.hlsl flags, the last mip without neighbouring tiles
        glm::vec4 pixels{ 1.f };     // a tile's size, drawn and in the image
        int blend = 0;
        uint32_t chunkIndex = 0;     // stable while the chunk has tiles
        const Texture* normalTexture = nullptr;   // normalMap, loaded
        bool lit = true;
    };
    // Loads the tileset and rebuilds the chunks that changed; the chunks with tiles, in out.
    bool PrepareRenderData(IGraphicsProvider* graphicsProvider, std::vector<ChunkRenderData>& out);
    uint32_t GetVertexStride() const { return sizeof(Vertex); }

private:
    using ChunkKey = std::pair<int, int>;
    struct Chunk
    {
        std::vector<int32_t> cells; // chunkSize * chunkSize, row by row, -1 empty
        uint32_t count = 0;
        uint32_t index = 0;
        bool dirty = true;
        bool animated = false;  // has a tile with an animation: rebuilt when its frame changes
        std::shared_ptr<IGraphicsBuffer> vertexBuffer; // shared: see Sprite::m_vertexBuffer
        uint32_t vertexCount = 0;
    };
    ChunkKey ChunkOf(int x, int y) const;
    void DecodeTiles();
    std::string EncodeTiles() const;
    void LoadTileset();
    void RebuildChunk(IGraphicsProvider* graphicsProvider, const ChunkKey& key, Chunk& chunk);
    void RetireBuffer(std::shared_ptr<IGraphicsBuffer> buffer);

    std::map<ChunkKey, Chunk> m_chunks;
    size_t m_tileCount = 0;
    uint64_t m_revision = 1;
    uint32_t m_nextChunkIndex = 0;
    int m_builtChunkSize = 0;
    mutable bool m_tilesTextStale = false; // `tiles` is behind m_chunks
    std::string m_decodedTiles;             // the `tiles` text m_chunks were read from
    std::string m_loadedTileset;
    std::string m_tilesetFile;             // resolved; checked for changes now and then
    std::filesystem::file_time_type m_tilesetWriteTime{};
    std::vector<int> m_animationFrames;     // each animation's frame shown now
    double m_animationSeconds = 0.0;
    Engine::Rendering::TilesetAsset m_tileset;
    std::shared_ptr<Texture> m_texture;
    std::string m_loadedNormalMap;
    std::shared_ptr<Texture> m_normalTexture;
    glm::ivec2 m_grid{ 0 };
    glm::vec4 m_builtShape{ 0.f };          // cell size and image size the buffers were built for
    // Replaced buffers wait some frames: a frame still being drawn may use them.
    std::vector<std::pair<uint64_t, std::shared_ptr<IGraphicsBuffer>>> m_retired;
    uint64_t m_prepareCount = 0;
};
}
