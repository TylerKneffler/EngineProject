#pragma once

#include "Core/Components/UI/UIOptions.h"

namespace Engine::Components
{
// A box that shows the chosen text and opens a list below it (above it where there is no room), over everything else of
// the game's UI. The box is the UIButton on the same object and the UIText on it is the text's font and place. A click, A
// or Enter opens it; Escape, B or a click elsewhere closes it.
class UIDropdown final : public UIOptions
{
public:
    UIDropdown();

    // Shown while no row is chosen.
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Dropdown")
    std::string placeholder = "Choose...";
    // More rows than this scroll.
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Dropdown", ClampMin = "1")
    int visibleRows = 6;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Dropdown")
    glm::vec3 listColor { 0.09f, 0.10f, 0.13f };
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Dropdown", Range = "0, 1")
    float listAlpha = 0.98f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Dropdown")
    glm::vec3 arrowColor { 0.8f };

    bool IsOpen() const { return m_open; }
    void SetOpen(bool open);
    // Where the open list is, for the box in a canvas of this size.
    Engine::Model::UIRect ListRect(const Engine::Model::UIRect& box, const glm::vec2& canvasSize) const;
    // The row that Enter chooses goes up or down.
    void MoveHover(int rows);
    float ListHeight() const;
    const std::string& ShownText() const { return SelectedText().empty() ? placeholder : SelectedText(); }
    std::string Describe() const;

private:
    bool m_open = false;
};
}
