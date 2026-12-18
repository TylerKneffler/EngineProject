#include "Editor/Core/View/Views/Scene/SceneTilemapTool.h"

#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Components/Sprite/Tilemap.h"
#include "Core/Graphics/IGraphicsTexture.h"
#include "Core/Scene/Object.h"
#include "Editor/UI/IEditorUi.h"
#include "imgui.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <set>
#include <vector>

namespace Engine::Editor
{
using Engine::Components::Tilemap;

namespace
{
constexpr std::array<const char*, 6> ModeNames = { "select", "brush", "rectangle", "fill", "erase", "pick" };
constexpr std::array<const char*, 6> ModeLabels = { "Select", "Brush", "Rectangle", "Fill", "Erase", "Pick" };

// The tilemap's plane in clip space: world = object * local, local z = 0.
glm::dmat4 ViewProjection(Engine::Components::Camera& camera, glm::vec2 viewSize)
{
    return camera.GetProjectionMatrixD(static_cast<double>(viewSize.x) / std::max(viewSize.y, 1.f)) *
        camera.GetViewMatrixD();
}

bool ToScreen(const glm::dmat4& localToClip, glm::vec2 local, const EditorUiViewportInput& input, ImVec2& out)
{
    const glm::dvec4 clip = localToClip * glm::dvec4(local.x, local.y, 0.0, 1.0);
    if (clip.w <= 1e-9) return false;
    out = { static_cast<float>(input.screenMin.x + (clip.x / clip.w + 1.0) * input.available.x * .5),
        static_cast<float>(input.screenMin.y + (1.0 - clip.y / clip.w) * input.available.y * .5) };
    return true;
}
}

const char* SceneTilemapTool::ModeName(Mode mode) { return ModeNames[static_cast<size_t>(mode)]; }

std::optional<SceneTilemapTool::Mode> SceneTilemapTool::ModeFromName(const std::string& name)
{
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (lower == "rect") lower = "rectangle";
    if (lower == "flood") lower = "fill";
    if (lower == "paint") lower = "brush";
    for (size_t index = 0; index < ModeNames.size(); ++index)
        if (lower == ModeNames[index]) return static_cast<Mode>(index);
    return std::nullopt;
}

bool SceneTilemapTool::CellAt(Engine::Scene::Scene& scene, const Engine::Core::Object& object,
    const Tilemap& tilemap, glm::vec2 viewPixel, glm::vec2 viewSize, glm::ivec2& cell)
{
    auto* camera = scene.editorCamera.GetComponent<Engine::Components::Camera>();
    if (!camera || viewSize.x <= 0.f || viewSize.y <= 0.f) return false;
    const glm::dmat4 inverse = glm::inverse(ViewProjection(*camera, viewSize));
    const double x = viewPixel.x / viewSize.x * 2.0 - 1.0, y = 1.0 - viewPixel.y / viewSize.y * 2.0;
    glm::dvec4 nearPoint = inverse * glm::dvec4(x, y, 0.0, 1.0), farPoint = inverse * glm::dvec4(x, y, 1.0, 1.0);
    if (std::abs(nearPoint.w) < 1e-12 || std::abs(farPoint.w) < 1e-12) return false;
    nearPoint /= nearPoint.w;
    farPoint /= farPoint.w;
    const glm::dmat4 toLocal = glm::inverse(glm::dmat4(object.transform.GetWorldMatrix()));
    const glm::dvec3 origin = glm::dvec3(toLocal * glm::dvec4(glm::dvec3(nearPoint), 1.0));
    const glm::dvec3 direction = glm::dvec3(toLocal * glm::dvec4(glm::dvec3(farPoint - nearPoint), 0.0));
    if (std::abs(direction.z) < 1e-12) return false;
    const double distance = -origin.z / direction.z;
    const glm::dvec3 hit = origin + direction * distance;
    cell = tilemap.LocalToCell(glm::vec2(hit));
    return true;
}

size_t SceneTilemapTool::Apply(Tilemap& tilemap, glm::ivec2 from, glm::ivec2 to)
{
    size_t changed = 0;
    const auto& tileset = tilemap.GetTilesetAsset();
    const int group = m_autoTile.empty() ? -1 : tileset.FindAutoTileGroup(m_autoTile);
    const auto paint = [&](int x, int y, int tile)
    {
        if (tile < 0) return tilemap.SetAutoTile(x, y, -1);
        return group >= 0 ? tilemap.SetAutoTile(x, y, group) : tilemap.SetTile(x, y, tile);
    };
    switch (m_mode)
    {
    case Mode::Pick:
        if (const int tile = tilemap.GetTile(to.x, to.y); tile >= 0)
        {
            m_tile = tile;
            const int picked = tileset.AutoTileGroupOf(tile);
            m_autoTile = picked >= 0 ? tileset.autoTiles[size_t(picked)].name : std::string();
        }
        return 0;
    case Mode::Fill:
    {
        // The 4-connected cells with the clicked cell's tile; empty ones only within the painted
        // area's bounds (one cell around it), so an empty click does not flood forever.
        const int target = tilemap.GetTile(to.x, to.y);
        glm::ivec2 low = to, high = to;
        if (glm::ivec2 minimum, maximum; tilemap.GetTileBounds(minimum, maximum))
        {
            low = glm::min(low, minimum - 1);
            high = glm::max(high, maximum + 1);
        }
        if (target == m_tile && group < 0) return 0;
        std::vector<glm::ivec2> stack{ to }, cells;
        std::set<std::pair<int, int>> seen{ { to.x, to.y } };
        while (!stack.empty() && cells.size() < 200000)
        {
            const glm::ivec2 cell = stack.back();
            stack.pop_back();
            cells.push_back(cell);
            const glm::ivec2 next[4] = { cell + glm::ivec2(1, 0), cell - glm::ivec2(1, 0), cell + glm::ivec2(0, 1), cell - glm::ivec2(0, 1) };
            for (const glm::ivec2& n : next)
                if (n.x >= low.x && n.y >= low.y && n.x <= high.x && n.y <= high.y &&
                    tilemap.GetTile(n.x, n.y) == target && seen.insert({ n.x, n.y }).second)
                    stack.push_back(n);
        }
        for (const glm::ivec2& cell : cells) changed += paint(cell.x, cell.y, m_tile) ? 1u : 0u;
        return changed;
    }
    case Mode::Rectangle:
    {
        const glm::ivec2 low = glm::min(from, to), high = glm::max(from, to);
        for (int y = low.y; y <= high.y; ++y)
            for (int x = low.x; x <= high.x; ++x)
                changed += paint(x, y, m_tile) ? 1u : 0u;
        return changed;
    }
    case Mode::Brush:
    case Mode::Erase:
    {
        // Every cell on the line, so a fast drag leaves no gaps.
        const int tile = m_mode == Mode::Erase ? -1 : m_tile;
        glm::ivec2 cell = from;
        const glm::ivec2 delta(std::abs(to.x - from.x), -std::abs(to.y - from.y));
        const glm::ivec2 step(from.x < to.x ? 1 : -1, from.y < to.y ? 1 : -1);
        int error = delta.x + delta.y;
        for (;;)
        {
            changed += paint(cell.x, cell.y, tile) ? 1u : 0u;
            if (cell == to) break;
            const int twice = 2 * error;
            if (twice >= delta.y) { error += delta.y; cell.x += step.x; }
            if (twice <= delta.x) { error += delta.x; cell.y += step.y; }
        }
        return changed;
    }
    default:
        return 0;
    }
}

void SceneTilemapTool::DrawPalette(IEditorUi& ui, const EditorUiViewportInput& input,
    Engine::Core::Object& object, Tilemap& tilemap, bool& overUi)
{
    (void)ui;
    const float width = 280.f, height = std::min(520.f, input.available.y - 80.f);
    ImGui::SetCursorScreenPos({ input.screenMax.x - width - 10.f, input.screenMin.y + 40.f });
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(.08f, .09f, .11f, .92f));
    if (ImGui::BeginChild("##TilePalette", { width, height }, true))
    {
        ImGui::Text("Tiles: %s", object.name.c_str());
        ImGui::Separator();
        for (size_t index = 0; index < ModeLabels.size(); ++index)
        {
            if (index) ImGui::SameLine();
            if (ImGui::RadioButton(ModeLabels[index], m_mode == static_cast<Mode>(index)))
                SetMode(static_cast<Mode>(index));
        }
        const glm::ivec2 grid = tilemap.GetTilesetGrid();
        const Engine::Components::Texture* texture = tilemap.GetTexture();
        const auto* graphics = texture ? texture->GetGraphicsTexture() : nullptr;
        if (grid.x <= 0 || !graphics)
        {
            ImGui::TextWrapped(tilemap.tileset.empty()
                ? "Choose a .tileset for the Tilemap in the inspector ('engine tileset create' makes one)."
                : "The tileset is loading, or failed to load: see the Console.");
        }
        else
        {
            const auto& tileset = tilemap.GetTilesetAsset();
            const glm::vec2 image(float(texture->GetWidth()), float(texture->GetHeight()));
            // Whole pixels for pixel art when the image fits that way.
            float scale = (width - 24.f) / image.x;
            if (scale >= 1.f) scale = std::min(std::floor(scale), 8.f);
            const ImVec2 size(image.x * scale, image.y * scale);
            ImGui::Image(static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(graphics->GetUiHandle())), size);
            const ImVec2 origin = ImGui::GetItemRectMin();
            auto* draw = ImGui::GetWindowDrawList();
            const auto tileRect = [&](int tile, ImVec2& minimum, ImVec2& maximum)
            {
                const glm::vec4 pixels = tileset.TilePixels(tile, grid.x);
                minimum = { origin.x + pixels.x * scale, origin.y + pixels.y * scale };
                maximum = { minimum.x + pixels.z * scale, minimum.y + pixels.w * scale };
            };
            if (ImGui::IsItemHovered())
            {
                const ImVec2 mouse = ImGui::GetIO().MousePos;
                for (int tile = 0; tile < grid.x * grid.y; ++tile)
                {
                    ImVec2 minimum, maximum;
                    tileRect(tile, minimum, maximum);
                    if (mouse.x < minimum.x || mouse.y < minimum.y || mouse.x >= maximum.x || mouse.y >= maximum.y) continue;
                    draw->AddRect(minimum, maximum, IM_COL32(255, 255, 255, 160));
                    ImGui::SetTooltip("Tile %d", tile);
                    if (ImGui::IsMouseClicked(0))
                    {
                        m_tile = tile;
                        m_autoTile.clear();
                        if (m_mode == Mode::Select || m_mode == Mode::Erase || m_mode == Mode::Pick) SetMode(Mode::Brush);
                    }
                    break;
                }
            }
            if (!tileset.autoTiles.empty())
            {
                const char* current = m_autoTile.empty() ? "(none)" : m_autoTile.c_str();
                if (ImGui::BeginCombo("Auto-tile", current))
                {
                    if (ImGui::Selectable("(none)", m_autoTile.empty())) m_autoTile.clear();
                    for (const auto& group : tileset.autoTiles)
                        if (ImGui::Selectable(group.name.c_str(), group.name == m_autoTile))
                        {
                            m_autoTile = group.name;
                            if (m_mode == Mode::Select || m_mode == Mode::Pick) SetMode(Mode::Brush);
                        }
                    ImGui::EndCombo();
                }
            }
            if (m_autoTile.empty() && m_tile < grid.x * grid.y)
            {
                ImVec2 minimum, maximum;
                tileRect(m_tile, minimum, maximum);
                draw->AddRect(minimum, maximum, IM_COL32(255, 220, 90, 255), 0.f, 0, 2.5f);
            }
            if (m_autoTile.empty()) ImGui::Text("Tile %d of %d", m_tile, grid.x * grid.y);
            else ImGui::Text("Auto-tile %s", m_autoTile.c_str());
        }
        ImGui::Text("%zu tiles in %zu chunks", tilemap.GetTileCount(), tilemap.GetChunkCount());
        ImGui::TextDisabled("Esc: back to Select.");
    }
    overUi = overUi || ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

SceneTilemapTool::Result SceneTilemapTool::Update(IEditorUi& ui, Engine::Scene::Scene& scene,
    Engine::Core::Object* selected, const EditorUiViewportInput& input, bool allowEdit)
{
    Result result;
    Tilemap* tilemap = selected ? selected->GetComponent<Tilemap>() : nullptr;
    if (!tilemap || input.available.x <= 0.f || input.available.y <= 0.f)
    {
        m_dragging = false;
        return result;
    }
    const ImGuiIO& io = ImGui::GetIO();
    if (m_mode != Mode::Select && input.hovered && !io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        SetMode(Mode::Select);

    // The selected tilemap's painted area (the renderer outlines sprites, not tilemap chunks).
    if (auto* camera = scene.editorCamera.GetComponent<Engine::Components::Camera>())
        if (glm::ivec2 minimum, maximum; tilemap->GetTileBounds(minimum, maximum))
        {
            const glm::dmat4 localToClip = ViewProjection(*camera, { input.available.x, input.available.y }) *
                glm::dmat4(selected->transform.GetWorldMatrix());
            const glm::vec2 size(tilemap->cellWidth, tilemap->cellHeight);
            const glm::vec2 local[4] = { glm::vec2(minimum) * size, glm::vec2(maximum.x + 1, minimum.y) * size,
                glm::vec2(maximum + 1) * size, glm::vec2(minimum.x, maximum.y + 1) * size };
            ImVec2 corners[4];
            bool visible = true;
            for (int index = 0; index < 4 && visible; ++index) visible = ToScreen(localToClip, local[index], input, corners[index]);
            if (visible) ImGui::GetWindowDrawList()->AddPolyline(corners, 4, IM_COL32(255, 217, 26, 200), ImDrawFlags_Closed, 1.5f);
        }
    bool overUi = false;
    DrawPalette(ui, input, *selected, *tilemap, overUi);
    if (m_mode == Mode::Select)
    {
        m_dragging = false;
        result.consumedClick = overUi && input.rawLeftClicked;
        return result;
    }
    result.active = true;
    ui.DrawViewportText({ 14.f, input.available.y - 58.f },
        "Tiles: click or drag to paint; the palette at the right picks the tile and mode; Esc ends",
        { .55f, .8f, 1.f, 1.f });

    glm::ivec2 cell(0);
    const bool onPlane = input.hovered && !overUi && CellAt(scene, *selected, *tilemap,
        { input.mousePosInViewport.x, input.mousePosInViewport.y }, { input.available.x, input.available.y }, cell);

    // The hovered cell, or the rectangle being dragged.
    if (onPlane || m_dragging)
    {
        auto* camera = scene.editorCamera.GetComponent<Engine::Components::Camera>();
        if (camera)
        {
            const glm::dmat4 localToClip = ViewProjection(*camera, { input.available.x, input.available.y }) *
                glm::dmat4(selected->transform.GetWorldMatrix());
            const glm::ivec2 to = onPlane ? cell : m_lastCell;
            const glm::ivec2 from = m_dragging && m_mode == Mode::Rectangle ? m_dragStart : to;
            const glm::ivec2 low = glm::min(from, to), high = glm::max(from, to) + 1;
            const glm::vec2 size(tilemap->cellWidth, tilemap->cellHeight);
            ImVec2 corners[4];
            const glm::vec2 local[4] = { glm::vec2(low) * size, glm::vec2(high.x, low.y) * size,
                glm::vec2(high) * size, glm::vec2(low.x, high.y) * size };
            bool visible = true;
            for (int index = 0; index < 4 && visible; ++index) visible = ToScreen(localToClip, local[index], input, corners[index]);
            if (visible)
                ImGui::GetWindowDrawList()->AddPolyline(corners, 4, m_mode == Mode::Erase
                    ? IM_COL32(255, 110, 90, 240) : IM_COL32(120, 200, 255, 240), ImDrawFlags_Closed, 2.f);
        }
    }

    if (input.rawLeftClicked && onPlane)
    {
        result.consumedClick = true;
        if (allowEdit)
        {
            m_dragging = true;
            m_dragStart = m_lastCell = cell;
            m_strokeChanges = 0;
            if (m_mode != Mode::Rectangle) m_strokeChanges += Apply(*tilemap, cell, cell);
            if (m_mode == Mode::Pick) { SetMode(Mode::Brush); m_dragging = false; }
            if (m_mode == Mode::Fill) m_dragging = false, result.edited = m_strokeChanges > 0;
        }
    }
    else if (input.rawLeftClicked)
        result.consumedClick = overUi || input.hovered;

    if (m_dragging)
    {
        if (onPlane && cell != m_lastCell)
        {
            if (m_mode == Mode::Brush || m_mode == Mode::Erase) m_strokeChanges += Apply(*tilemap, m_lastCell, cell);
            m_lastCell = cell;
        }
        if (!ImGui::IsMouseDown(0))
        {
            if (m_mode == Mode::Rectangle) m_strokeChanges += Apply(*tilemap, m_dragStart, m_lastCell);
            m_dragging = false;
        }
        result.consumedClick = true;
    }
    result.editActive = m_dragging;
    result.edited = m_strokeChanges > 0 && !m_dragging;
    if (!m_dragging) m_strokeChanges = 0;
    return result;
}
}
