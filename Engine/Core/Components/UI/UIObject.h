#pragma once

#include "Core/Component.h"
#include "Core/Components/PropertyMacros.h"
#include "Core/Model/UIData.h"
#include <glm/glm.hpp>
#include <string>

namespace Engine::Components
{
// RectTransform-style screen layout with an optional flex row/column for its
// immediate UIObject children. Normalized anchors use top-left as (0, 0).
class UIObject final : public Engine::Core::Component
{
public:
    using UIRect = Engine::Model::UIRect;

    UIObject();

    PROPERTY(Inspector, EditAnywhere, Category = "UI | Rect")
    glm::vec3 anchorMin { 0.f, 0.f, 0.f };
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Rect")
    glm::vec3 anchorMax { 0.f, 0.f, 0.f };
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Rect")
    glm::vec3 pivot { 0.5f, 0.5f, 0.f };
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Rect")
    glm::vec3 anchoredPosition { 0.f };
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Rect")
    glm::vec3 sizeDelta { 300.f, 80.f, 0.f };
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Rect")
    float minWidth = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Rect")
    float minHeight = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Rect")
    float maxWidth = 100000.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Rect")
    float maxHeight = 100000.f;

    PROPERTY(Inspector, EditAnywhere, Category = "UI | Spacing")
    float marginLeft = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Spacing")
    float marginTop = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Spacing")
    float marginRight = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Spacing")
    float marginBottom = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Spacing")
    float paddingLeft = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Spacing")
    float paddingTop = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Spacing")
    float paddingRight = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Spacing")
    float paddingBottom = 0.f;

    PROPERTY(Inspector, EditAnywhere, Category = "UI | Layout")
    std::string layoutDirection = "None"; // None, Row, Column
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Layout")
    std::string justifyContent = "Start"; // Start, Center, End, SpaceBetween
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Layout")
    std::string alignItems = "Start"; // Start, Center, End, Stretch
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Layout")
    float spacing = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Layout")
    float flexGrow = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Layout")
    bool clipChildren = false;
    PROPERTY(Inspector, EditAnywhere, Category = "UI")
    bool visible = true;
    // With all its children over (below 0: under) the widgets beside it, their texts included.
    PROPERTY(Inspector, EditAnywhere, Category = "UI")
    int zOrder = 0;
    // The pointer over this rect goes no further: buttons drawn under it are not hovered or pressed, and
    // objects in the scene are not picked (Engine::Input::Pointer). For panels and popups.
    PROPERTY(Inspector, EditAnywhere, Category = "UI")
    bool blocksPointer = false;
    // Anchored to the part of its parent that a phone's notch, rounded corners and system bars leave free
    // (Core/UI/SafeArea.h). For what is at the edges; backgrounds go without it. No change on a PC.
    PROPERTY(Inspector, EditAnywhere, Category = "UI")
    bool keepInSafeArea = false;

    const UIRect& GetComputedRect() const { return m_computedRect; }
    const UIRect& GetComputedClipRect() const { return m_computedClipRect; }
    void SetComputedLayout(const UIRect& rect, const UIRect& clip)
    { m_computedRect = rect; m_computedClipRect = clip; }
    // Where the last layout put it in the draw order (canvas sorting order, Z Order, hierarchy): higher is on top.
    int GetComputedOrder() const { return m_computedOrder; }
    // The widgets of one layer are drawn together: images, graphs, buttons, then texts. A widget with a Z Order starts a
    // layer over its parent's (under it below 0), which its children are in too.
    static constexpr int OrdersPerLayer = 100000;
    int GetComputedLayer() const { return m_computedOrder / OrdersPerLayer; }
    void SetComputedOrder(int order) { m_computedOrder = order; }

private:
    UIRect m_computedRect{};
    UIRect m_computedClipRect{};
    int m_computedOrder = 0;
};
}
