#include "Core/Components/Sprite/Tilemap.h"
#include "Core/Components/Sprite/Sprite.h"
#include "Core/Components/Sprite/SpriteAnimationManager.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Diagnostics/EngineLog.h"
#include "Core/Rendering/Sprites/SortingLayers.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Scene/Object.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <sstream>

namespace Engine::Components
{
namespace
{
constexpr const char* Blends[] = { "Alpha", "Additive", "Multiply", "Premultiplied" };
constexpr uint64_t RetireFrames = 8;

int BlendIndex(const std::string& value)
{
    for (int index = 0; index < 4; ++index)
        if (value == Blends[index]) return index;
    return 0;
}

int FloorDiv(int value, int divisor)
{
    return value >= 0 ? value / divisor : -((-value + divisor - 1) / divisor);
}
}

Tilemap::Tilemap()
{
    SetTypeName(COMPONENT_TYPE_NAME(Tilemap));
    singlecomponent = true;
    RegisterField("tileset", tileset);
    RegisterFieldTooltip("tileset", "A .tileset: the image and the size of its tiles.");
    RegisterField("sortingLayer", sortingLayer);
    RegisterField("sortingLayerName", sortingLayerName);
    RegisterField("lit", lit);
    RegisterFieldTooltip("lit", "Lit by 2D lights (Light2D) once the scene has one. Off: drawn as it is.");
    RegisterField("normalMap", normalMap);
    RegisterFieldTooltip("normalMap", "A normal map laid out like the tileset's image (+X right, +Y up), for 2D lights.");
    RegisterField("cellWidth", cellWidth);
    RegisterField("cellHeight", cellHeight);
    RegisterFieldTooltip("cellWidth", "A cell's width in world units.");
    RegisterField("chunkSize", chunkSize);
    RegisterFieldTooltip("chunkSize", "Cells along a chunk's side. Each chunk is one draw, rebuilt when one of its cells changes.");
    RegisterField("filter", filter);
    RegisterFieldTooltip("filter", "Smooth, or Nearest: hard pixels, for pixel art.");
    RegisterField("blend", blend);
    RegisterField("tint", tint);
    RegisterField("alpha", alpha);
    RegisterField("tiles", tiles);
    RegisterFieldTooltip("tiles", "The cells, as x,y,tile entries separated by ';'.");
    RegisterEditorFieldGroup("tiles", "Tile Data", false);
}

void Tilemap::Deserialize(const JsonValue& value)
{
    Component::Deserialize(value);
    cellWidth = std::max(cellWidth, 0.001f);
    cellHeight = std::max(cellHeight, 0.001f);
    chunkSize = std::clamp(chunkSize, 4, 128);
    alpha = std::clamp(alpha, 0.f, 1.f);
    m_tilesTextStale = false;
    DecodeTiles();
}

Engine::Serialization::JsonValue Tilemap::Serialize() const
{
    if (m_tilesTextStale)
    {
        // The text follows the cells lazily: once per save or undo step, not per painted cell.
        auto* self = const_cast<Tilemap*>(this);
        self->tiles = EncodeTiles();
        self->m_decodedTiles = tiles;
        m_tilesTextStale = false;
    }
    return Component::Serialize();
}

void Tilemap::OnAfterDeserialize(IGraphicsProvider* graphicsProvider)
{
    if (graphicsProvider && !DeferGraphicsPreparation(graphicsProvider))
    {
        std::vector<ChunkRenderData> chunks;
        PrepareRenderData(graphicsProvider, chunks);
    }
}

bool Tilemap::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    constexpr const char* Filters[] = { "Smooth", "Nearest" };
    const auto choice = [&](const char* label, std::string& value, const char* const* choices, int count)
    {
        int selected = 0;
        for (int index = 0; index < count; ++index)
            if (value == choices[index]) selected = index;
        if (!ui.Combo(label, &selected, choices, count)) return false;
        value = choices[selected];
        return true;
    };
    bool changed = DrawAssetPathPicker(ui, this, "tileset", "Tileset", "tileset", tileset);
    changed = Engine::Rendering::DrawSortingLayerField(ui, sortingLayerName, sortingLayer) || changed;
    changed = ui.Checkbox("Lit", &lit) || changed;
    if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("lit"));
    if (lit) changed = DrawAssetPathPicker(ui, this, "normalMap", "Normal Map", "texture", normalMap) || changed;
    changed = ui.DragFloat("Cell Width", &cellWidth, 0.01f, 0.001f, 1000.f) || changed;
    changed = ui.DragFloat("Cell Height", &cellHeight, 0.01f, 0.001f, 1000.f) || changed;
    changed = ui.SliderInt("Chunk Size", &chunkSize, 4, 128) || changed;
    if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("chunkSize"));
    changed = choice("Filter", filter, Filters, 2) || changed;
    changed = choice("Blend", blend, Blends, 4) || changed;
    changed = ui.ColorEdit3("Tint", &tint.x) || changed;
    changed = ui.DragFloat("Alpha", &alpha, 0.01f, 0.f, 1.f) || changed;
    cellWidth = std::max(cellWidth, 0.001f);
    cellHeight = std::max(cellHeight, 0.001f);
    alpha = std::clamp(alpha, 0.f, 1.f);
    changed = DrawActions(ui) || changed;
    ui.Separator();
    char summary[160];
    std::snprintf(summary, sizeof(summary), "%zu tiles in %zu chunks; tileset %d x %d tiles", m_tileCount,
        m_chunks.size(), m_grid.x, m_grid.y);
    ui.Label(summary);
    return changed;
}

std::vector<Engine::Core::Component::Action> Tilemap::GetActions()
{
    Action clear;
    clear.name = "Clear Tiles";
    clear.help = "Erases every cell.";
    clear.unavailable = m_tileCount ? "" : "There are no tiles.";
    clear.run = [this]()
    {
        const size_t count = m_tileCount;
        ClearTiles();
        return ActionResult{ count > 0, false, "Erased " + std::to_string(count) + " tiles." };
    };
    return { clear };
}

Tilemap::ChunkKey Tilemap::ChunkOf(int x, int y) const
{
    const int size = std::clamp(chunkSize, 4, 128);
    return { FloorDiv(x, size), FloorDiv(y, size) };
}

int Tilemap::GetTile(int x, int y) const
{
    if (!m_tilesTextStale && tiles != m_decodedTiles) const_cast<Tilemap*>(this)->DecodeTiles();
    const ChunkKey key = ChunkOf(x, y);
    const auto found = m_chunks.find(key);
    if (found == m_chunks.end()) return -1;
    const int size = m_builtChunkSize;
    return found->second.cells[size_t(y - key.second * size) * size + size_t(x - key.first * size)];
}

bool Tilemap::SetTile(int x, int y, int tile)
{
    if (!m_tilesTextStale && tiles != m_decodedTiles) DecodeTiles();
    if (m_builtChunkSize != std::clamp(chunkSize, 4, 128))
    {
        // A new chunk size: the cells are laid out again first.
        if (m_tilesTextStale) Serialize();
        DecodeTiles();
    }
    tile = std::max(tile, -1);
    const ChunkKey key = ChunkOf(x, y);
    auto found = m_chunks.find(key);
    if (found == m_chunks.end())
    {
        if (tile < 0) return false;
        Chunk chunk;
        chunk.cells.assign(size_t(m_builtChunkSize) * m_builtChunkSize, -1);
        chunk.index = m_nextChunkIndex++;
        found = m_chunks.emplace(key, std::move(chunk)).first;
    }
    Chunk& chunk = found->second;
    int32_t& cell = chunk.cells[size_t(y - key.second * m_builtChunkSize) * m_builtChunkSize +
        size_t(x - key.first * m_builtChunkSize)];
    if (cell == tile) return false;
    if (cell < 0) { ++chunk.count; ++m_tileCount; }
    if (tile < 0) { --chunk.count; --m_tileCount; }
    cell = tile;
    chunk.dirty = true;
    ++m_revision;
    if (chunk.count == 0)
    {
        RetireBuffer(std::move(chunk.vertexBuffer));
        m_chunks.erase(found);
    }
    m_tilesTextStale = true;
    MarkConfigurationDirty();
    return true;
}

int Tilemap::GetSortingOrder() const
{
    return Engine::Rendering::SortingLayers::Get().Resolve(sortingLayerName, sortingLayer);
}

int Tilemap::AutoTileGroupAt(int x, int y) const
{
    return m_tileset.AutoTileGroupOf(GetTile(x, y));
}

bool Tilemap::SetAutoTile(int x, int y, int group)
{
    const auto mask = [&](int cx, int cy, int g)
    {
        // Clockwise from up (TilesetAsset::AutoTileFor); cell y grows upward.
        static constexpr int around[8][2] = { { 0, 1 }, { 1, 1 }, { 1, 0 }, { 1, -1 }, { 0, -1 }, { -1, -1 }, { -1, 0 }, { -1, 1 } };
        int bits = 0;
        for (int bit = 0; bit < 8; ++bit)
            if (AutoTileGroupAt(cx + around[bit][0], cy + around[bit][1]) == g) bits |= 1 << bit;
        return bits;
    };
    const int previous = AutoTileGroupAt(x, y);
    bool changed = group < 0 ? SetTile(x, y, -1) : false;
    if (group >= 0)
    {
        const int tile = m_tileset.AutoTileFor(group, mask(x, y, group));
        if (tile < 0) return false;
        changed = SetTile(x, y, tile);
    }
    // All eight: a blob group's tiles depend on the corners too.
    const glm::ivec2 neighbours[8] = { { x, y + 1 }, { x + 1, y + 1 }, { x + 1, y }, { x + 1, y - 1 },
        { x, y - 1 }, { x - 1, y - 1 }, { x - 1, y }, { x - 1, y + 1 } };
    for (const glm::ivec2& cell : neighbours)
    {
        const int neighbourGroup = AutoTileGroupAt(cell.x, cell.y);
        if (neighbourGroup < 0 || (neighbourGroup != group && neighbourGroup != previous)) continue;
        const int tile = m_tileset.AutoTileFor(neighbourGroup, mask(cell.x, cell.y, neighbourGroup));
        if (tile >= 0) changed = SetTile(cell.x, cell.y, tile) || changed;
    }
    return changed;
}

void Tilemap::ClearTiles()
{
    for (auto& [key, chunk] : m_chunks) RetireBuffer(std::move(chunk.vertexBuffer));
    m_chunks.clear();
    m_tileCount = 0;
    ++m_revision;
    tiles.clear();
    m_decodedTiles.clear();
    m_tilesTextStale = false;
    MarkConfigurationDirty();
}

bool Tilemap::GetTileBounds(glm::ivec2& minimum, glm::ivec2& maximum) const
{
    bool any = false;
    for (const auto& [cell, tile] : GetTiles())
    {
        minimum = any ? glm::min(minimum, cell) : cell;
        maximum = any ? glm::max(maximum, cell) : cell;
        any = true;
    }
    return any;
}

std::vector<std::pair<glm::ivec2, int>> Tilemap::GetTiles() const
{
    if (!m_tilesTextStale && tiles != m_decodedTiles) const_cast<Tilemap*>(this)->DecodeTiles();
    std::vector<std::pair<glm::ivec2, int>> result;
    result.reserve(m_tileCount);
    const int size = m_builtChunkSize;
    for (const auto& [key, chunk] : m_chunks)
        for (int row = 0; row < size; ++row)
            for (int column = 0; column < size; ++column)
                if (const int tile = chunk.cells[size_t(row) * size + column]; tile >= 0)
                    result.push_back({ { key.first * size + column, key.second * size + row }, tile });
    return result;
}

glm::ivec2 Tilemap::LocalToCell(const glm::vec2& local) const
{
    return { static_cast<int>(std::floor(local.x / std::max(cellWidth, 0.001f))),
        static_cast<int>(std::floor(local.y / std::max(cellHeight, 0.001f))) };
}

glm::vec2 Tilemap::CellCenter(const glm::ivec2& cell) const
{
    return { (cell.x + .5f) * cellWidth, (cell.y + .5f) * cellHeight };
}

std::string Tilemap::EncodeTiles() const
{
    auto cells = GetTiles();
    // Row by row from the bottom, so the text is the same whatever the order of editing.
    std::sort(cells.begin(), cells.end(), [](const auto& first, const auto& second)
    {
        return first.first.y != second.first.y ? first.first.y < second.first.y : first.first.x < second.first.x;
    });
    std::string text;
    text.reserve(cells.size() * 10);
    char entry[48];
    for (const auto& [cell, tile] : cells)
    {
        std::snprintf(entry, sizeof(entry), "%s%d,%d,%d", text.empty() ? "" : ";", cell.x, cell.y, tile);
        text += entry;
    }
    return text;
}

void Tilemap::DecodeTiles()
{
    for (auto& [key, chunk] : m_chunks) RetireBuffer(std::move(chunk.vertexBuffer));
    m_chunks.clear();
    m_tileCount = 0;
    ++m_revision;
    m_builtChunkSize = std::clamp(chunkSize, 4, 128);
    m_decodedTiles = tiles;
    m_tilesTextStale = false;
    size_t bad = 0;
    std::stringstream stream(tiles);
    std::string entry;
    while (std::getline(stream, entry, ';'))
    {
        int x = 0, y = 0, tile = -1;
        if (entry.find_first_not_of(" \t\r\n") == std::string::npos) continue;
        if (sscanf_s(entry.c_str(), " %d , %d , %d", &x, &y, &tile) != 3 || tile < 0) { ++bad; continue; }
        const ChunkKey key = ChunkOf(x, y);
        auto found = m_chunks.find(key);
        if (found == m_chunks.end())
        {
            Chunk chunk;
            chunk.cells.assign(size_t(m_builtChunkSize) * m_builtChunkSize, -1);
            chunk.index = m_nextChunkIndex++;
            found = m_chunks.emplace(key, std::move(chunk)).first;
        }
        int32_t& cell = found->second.cells[size_t(y - key.second * m_builtChunkSize) * m_builtChunkSize +
            size_t(x - key.first * m_builtChunkSize)];
        if (cell < 0) { ++found->second.count; ++m_tileCount; }
        cell = tile;
    }
    if (bad)
        Engine::Core::EngineLog(Engine::Core::EngineLogLevel::Warning, "[Tilemap] " +
            (Owner ? Owner->name : std::string("?")) + ": " + std::to_string(bad) +
            " entries of Tiles are not x,y,tile and were left out");
}

void Tilemap::LoadTileset()
{
    m_loadedTileset = tileset;
    m_tilesetFile.clear();
    m_animationFrames.clear();
    m_tileset = {};
    m_texture.reset();
    m_grid = { 0, 0 };
    if (tileset.empty()) return;
    const std::string resolved = Mesh::ResolveFilePath(tileset);
    m_tilesetFile = resolved;
    std::error_code error;
    m_tilesetWriteTime = std::filesystem::last_write_time(std::filesystem::u8path(resolved), error);
    if (!m_tileset.Load(resolved))
    {
        ReportSpriteLoadFailure(*this, "the tileset", resolved);
        return;
    }
    const std::string image = m_tileset.ResolveImage();
    if (!std::filesystem::exists(image))
    {
        ReportSpriteLoadFailure(*this, "the tileset's image", image);
        return;
    }
    m_texture = Texture::Acquire(image, true);
}

void Tilemap::RetireBuffer(std::shared_ptr<IGraphicsBuffer> buffer)
{
    if (buffer) m_retired.emplace_back(m_prepareCount, std::move(buffer));
}

bool Tilemap::PrepareRenderData(IGraphicsProvider* graphicsProvider, std::vector<ChunkRenderData>& out)
{
    out.clear();
    if (!graphicsProvider) return false;
    ++m_prepareCount;
    m_retired.erase(std::remove_if(m_retired.begin(), m_retired.end(),
        [&](const auto& retired) { return m_prepareCount - retired.first > RetireFrames; }), m_retired.end());
    if (!m_tilesTextStale && tiles != m_decodedTiles) DecodeTiles();
    if (m_builtChunkSize != std::clamp(chunkSize, 4, 128))
    {
        if (m_tilesTextStale) Serialize();
        DecodeTiles();
    }
    // The tileset file was saved again (its inspector, `engine tileset`): read it again.
    if (!m_tilesetFile.empty() && m_prepareCount % 30 == 0)
    {
        std::error_code error;
        const auto written = std::filesystem::last_write_time(std::filesystem::u8path(m_tilesetFile), error);
        if (!error && written != m_tilesetWriteTime)
        {
            m_loadedTileset.clear();
            m_builtShape = glm::vec4(0.f);
        }
    }
    if (tileset != m_loadedTileset) LoadTileset();
    if (!m_texture || !CheckSpriteTexture(*this, m_texture.get(), "the tileset's image") ||
        !m_texture->Prepare(graphicsProvider) || !m_texture->GetGraphicsTexture())
        return false;
    m_grid = m_tileset.Grid(m_texture->GetWidth(), m_texture->GetHeight());
    const glm::vec4 shape(cellWidth, cellHeight, m_texture->GetWidth(), m_texture->GetHeight());
    if (shape != m_builtShape)
    {
        m_builtShape = shape;
        for (auto& [key, chunk] : m_chunks) chunk.dirty = true;
    }

    // Animated tiles: the chunks that have one are rebuilt when a frame changes.
    if (!m_tileset.animations.empty())
    {
        static const auto started = std::chrono::steady_clock::now();
        m_animationSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
        std::vector<int> frames;
        frames.reserve(m_tileset.animations.size());
        for (const auto& animation : m_tileset.animations)
            frames.push_back(m_tileset.AnimatedTile(animation.tile, m_animationSeconds));
        if (frames != m_animationFrames)
        {
            m_animationFrames = std::move(frames);
            for (auto& [key, chunk] : m_chunks)
                if (chunk.animated) chunk.dirty = true;
        }
    }
    const int size = m_builtChunkSize;
    const glm::vec2 cell(std::max(cellWidth, 0.001f), std::max(cellHeight, 0.001f));
    // The smallest mip whose texels never mix two tiles (as Sprite's LastMipInsideFrame).
    const uint32_t edges = uint32_t(m_tileset.margin) | uint32_t(m_tileset.tileWidth) |
        uint32_t(m_tileset.tileHeight) | uint32_t(m_tileset.tileWidth + m_tileset.spacing) |
        uint32_t(m_tileset.tileHeight + m_tileset.spacing);
    float lastMip = 0.f;
    for (uint32_t bits = edges; bits && !(bits & 1u); bits >>= 1u) ++lastMip;
    const uint32_t flags = filter == "Nearest" ? Sprite::NearestFilter : 0u;
    if (normalMap != m_loadedNormalMap)
    {
        m_loadedNormalMap = normalMap;
        m_normalTexture = nullptr;
        const std::string path = normalMap.empty() ? std::string{} : Mesh::ResolveFilePath(normalMap);
        if (!path.empty() && !std::filesystem::exists(path))
            ReportSpriteLoadFailure(*this, "the normal map", path);
        else if (!path.empty())
            m_normalTexture = Texture::Acquire(path, false);
    }
    const Texture* normalTexture = lit && m_normalTexture && m_normalTexture->Prepare(graphicsProvider) &&
        m_normalTexture->GetGraphicsTexture() ? m_normalTexture.get() : nullptr;
    for (auto& [key, chunk] : m_chunks)
    {
        if (chunk.dirty) RebuildChunk(graphicsProvider, key, chunk);
        if (!chunk.vertexBuffer || !chunk.vertexCount) continue;
        ChunkRenderData data;
        data.vertexBuffer = chunk.vertexBuffer.get();
        data.vertexCount = chunk.vertexCount;
        data.texture = m_texture.get();
        data.size = glm::vec2(static_cast<float>(size)) * cell;
        data.center = glm::vec2(static_cast<float>(key.first), static_cast<float>(key.second)) * data.size + data.size * .5f;
        data.parameters = { static_cast<float>(flags), lastMip, 0.f, 0.f };
        data.pixels = { float(m_tileset.tileWidth), float(m_tileset.tileHeight),
            float(m_tileset.tileWidth), float(m_tileset.tileHeight) };
        data.blend = BlendIndex(blend);
        data.chunkIndex = chunk.index;
        data.lit = lit;
        data.normalTexture = normalTexture;
        out.push_back(data);
    }
    return !out.empty();
}

void Tilemap::RebuildChunk(IGraphicsProvider* graphicsProvider, const ChunkKey&, Chunk& chunk)
{
    chunk.dirty = false;
    RetireBuffer(std::move(chunk.vertexBuffer));
    chunk.vertexCount = 0;
    chunk.animated = false;
    const int size = m_builtChunkSize;
    const int tileCount = m_grid.x * m_grid.y;
    const glm::vec2 image(std::max(1u, m_texture->GetWidth()), std::max(1u, m_texture->GetHeight()));
    std::vector<Vertex> vertices;
    vertices.reserve(size_t(chunk.count) * 6);
    size_t outside = 0;
    for (int row = 0; row < size; ++row)
        for (int column = 0; column < size; ++column)
        {
            const int painted = chunk.cells[size_t(row) * size + column];
            if (painted < 0) continue;
            chunk.animated = chunk.animated || m_tileset.IsAnimated(painted);
            const int tile = m_tileset.AnimatedTile(painted, m_animationSeconds);
            if (tile >= tileCount) { ++outside; continue; }
            const glm::vec4 pixels = m_tileset.TilePixels(tile, m_grid.x);
            // The tile's place in the image, per vertex (Sprite.hlsl reads it as the frame).
            const glm::vec4 rect(pixels.x / image.x, pixels.y / image.y, pixels.z / image.x, pixels.w / image.y);
            // Corners in the chunk's quad: -0.5..0.5 across the chunk.
            const float left = float(column) / size - .5f, right = float(column + 1) / size - .5f;
            const float bottom = float(row) / size - .5f, top = float(row + 1) / size - .5f;
            const auto corner = [&](float x, float y, float u, float v)
            {
                Vertex vertex{};
                vertex.pos[0] = x;
                vertex.pos[1] = y;
                // Cells along the chunk's side: Sprite.hlsl's mip follows the whole chunk.
                vertex.normal[0] = vertex.normal[1] = static_cast<float>(size);
                vertex.normal[2] = -1.f;
                vertex.uv[0] = u;
                vertex.uv[1] = v;
                vertex.tangent[0] = rect.x;
                vertex.tangent[1] = rect.y;
                vertex.tangent[2] = rect.z;
                vertex.tangent[3] = rect.w;
                return vertex;
            };
            vertices.push_back(corner(left, bottom, 0.f, 1.f));
            vertices.push_back(corner(right, top, 1.f, 0.f));
            vertices.push_back(corner(left, top, 0.f, 0.f));
            vertices.push_back(corner(left, bottom, 0.f, 1.f));
            vertices.push_back(corner(right, bottom, 1.f, 1.f));
            vertices.push_back(corner(right, top, 1.f, 0.f));
        }
    if (outside)
        Engine::Core::EngineLogOnce(Engine::Core::EngineLogLevel::Warning, "tilemap-outside:" + tileset,
            "[Tilemap] " + (Owner ? Owner->name : std::string("?")) + ": tiles past the last of " + tileset +
            " (" + std::to_string(tileCount) + " tiles) are not drawn");
    if (vertices.empty()) return;
    chunk.vertexBuffer = graphicsProvider->GetBufferFactory()->CreateBuffer(
        IGraphicsBuffer::Usage::VertexBuffer, IGraphicsBuffer::AccessMode::Upload,
        vertices.size() * sizeof(Vertex), vertices.data());
    chunk.vertexCount = chunk.vertexBuffer ? static_cast<uint32_t>(vertices.size()) : 0u;
}
}
