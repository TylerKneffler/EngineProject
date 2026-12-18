#pragma once

#include "Core/Scene/Scene.h"
#include <glm/glm.hpp>
#include <optional>
#include <string>

namespace Engine::Core { class Object; }
namespace Engine::Components { class Tilemap; }

namespace Engine::Editor
{
class IEditorUi;
struct EditorUiViewportInput;

// Scene View tile painting (Components/Tilemap): shown while an object with a Tilemap is
// selected. Its palette at the right holds the tileset's image (click a tile to take it) and
// the modes: Brush paints the cells the mouse is dragged over, Rectangle fills the dragged
// rectangle, Fill floods the clicked cell's area of the same tile (empty cells: within the painted
// area's bounds), Erase empties cells, Pick takes the tile of the clicked cell (or its auto-tile
// group). With an auto-tile group chosen, painted cells and their neighbours of the group take
// the group's tile for their neighbours; erasing refits them too. Select leaves the
// mouse to selection and the transform tools; Esc goes back to it. One drag is one undo step.
// `engine tilemap tool` and `engine tilemap stroke` drive it.
class SceneTilemapTool
{
public:
    enum class Mode { Select, Brush, Rectangle, Fill, Erase, Pick };
    static const char* ModeName(Mode mode);
    static std::optional<Mode> ModeFromName(const std::string& name);

    struct Result
    {
        bool consumedClick = false;
        bool active = false;      // a mode other than Select, with a tilemap selected
        bool editActive = false;  // a drag is under way: one undo step when it ends
        bool edited = false;      // cells changed this frame
    };
    Result Update(IEditorUi& ui, Engine::Scene::Scene& scene, Engine::Core::Object* selected,
        const EditorUiViewportInput& input, bool allowEdit);

    Mode GetMode() const { return m_mode; }
    void SetMode(Mode mode) { m_mode = mode; m_dragging = false; }
    int GetTile() const { return m_tile; }
    void SetTile(int tile) { m_tile = tile < 0 ? 0 : tile; m_autoTile.clear(); }
    // An auto-tile group of the tileset to paint with instead of the tile; empty for none.
    const std::string& GetAutoTile() const { return m_autoTile; }
    void SetAutoTile(const std::string& group) { m_autoTile = group; }

    // The cell under a point of the view (pixels from its top left), in the tilemap's plane.
    static bool CellAt(Engine::Scene::Scene& scene, const Engine::Core::Object& object,
        const Engine::Components::Tilemap& tilemap, glm::vec2 viewPixel, glm::vec2 viewSize, glm::ivec2& cell);
    // What a mode does from one cell to another (Brush and Erase: the cells on the line
    // between them; Rectangle: all cells between them; Pick: takes the tile of `to`).
    // Returns the cells changed.
    size_t Apply(Engine::Components::Tilemap& tilemap, glm::ivec2 from, glm::ivec2 to);

private:
    void DrawPalette(IEditorUi& ui, const EditorUiViewportInput& input,
        Engine::Core::Object& object, Engine::Components::Tilemap& tilemap, bool& overUi);

    Mode m_mode = Mode::Select;
    int m_tile = 0;
    std::string m_autoTile;
    bool m_dragging = false;
    glm::ivec2 m_dragStart{ 0 }, m_lastCell{ 0 };
    size_t m_strokeChanges = 0;
};
}
