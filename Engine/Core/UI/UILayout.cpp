#include "Core/UI/UILayout.h"
#include "Core/UI/SafeArea.h"
#include "Core/Components/UI/UIObject.h"

#include "Core/Components/UI/Canvas.h"
#include "Core/Components/UI/UIText.h"
#include "Core/Components/UI/UIScrollView.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include <algorithm>
#include <cmath>

namespace Engine::UI
{
Engine::Model::UIRect Intersect(const Engine::Model::UIRect& first, const Engine::Model::UIRect& second)
{
    const float left = std::max(first.x, second.x);
    const float top = std::max(first.y, second.y);
    const float right = std::min(first.x + first.width, second.x + second.width);
    const float bottom = std::min(first.y + first.height, second.y + second.height);
    return { left, top, std::max(0.f, right - left), std::max(0.f, bottom - top) };
}

Engine::Model::UIRect AnchoredRect(const Engine::Components::UIObject& item, const Engine::Model::UIRect& parent)
{
    const float anchorWidth = (item.anchorMax.x - item.anchorMin.x) * parent.width;
    const float anchorHeight = (item.anchorMax.y - item.anchorMin.y) * parent.height;
    const float width = std::clamp(anchorWidth + item.sizeDelta.x,
        std::max(0.f, item.minWidth), std::max(item.minWidth, item.maxWidth));
    const float height = std::clamp(anchorHeight + item.sizeDelta.y,
        std::max(0.f, item.minHeight), std::max(item.minHeight, item.maxHeight));
    const float anchorX = parent.x + parent.width * item.anchorMin.x;
    const float anchorY = parent.y + parent.height * item.anchorMin.y;
    return {
        anchorX + item.anchoredPosition.x - item.pivot.x * width,
        anchorY + item.anchoredPosition.y - item.pivot.y * height,
        width, height
    };
}

// The draw order. A layer is a canvas sorting order and the Z Orders on the way down to a widget, those of 0 left out: widgets
// with the same ones share it, whatever canvas or parent they are in. A layer's own layers are over it, or under it below 0.
class Layers
{
public:
    void StartCanvas() { m_order = 0; }

    int Inside(int parent, int z)
    {
        if (z == 0) return parent;
        for (int layer = parent + 1; layer < static_cast<int>(m_layers.size()); ++layer)
            if (m_layers[layer].parent == parent && m_layers[layer].z == z) return layer;
        m_layers.push_back({ parent, z });
        return static_cast<int>(m_layers.size()) - 1;
    }

    // The next widget of the canvas in hierarchy order. Returns the layer that its children are in.
    int Place(Engine::Components::UIObject& layout, int parent)
    {
        const int layer = Inside(parent, layout.zOrder);
        m_placed.push_back({ &layout, layer, std::min(m_order++, Engine::Components::UIObject::OrdersPerLayer - 1) });
        return layer;
    }

    void Finish()
    {
        int next = 0;
        Rank(0, next);
        for (const Placed& placed : m_placed)
            placed.layout->SetComputedOrder(m_layers[placed.layer].rank * Engine::Components::UIObject::OrdersPerLayer + placed.order);
    }

private:
    struct Layer { int parent = -1, z = 0, rank = 0; };
    struct Placed { Engine::Components::UIObject* layout = nullptr; int layer = 0, order = 0; };

    void Rank(int layer, int& next)
    {
        std::vector<int> inside;
        for (int other = layer + 1; other < static_cast<int>(m_layers.size()); ++other)
            if (m_layers[other].parent == layer) inside.push_back(other);
        std::sort(inside.begin(), inside.end(), [this](int a, int b) { return m_layers[a].z < m_layers[b].z; });
        const auto over = std::find_if(inside.begin(), inside.end(), [this](int other) { return m_layers[other].z > 0; });
        for (auto other = inside.begin(); other != over; ++other) Rank(*other, next);
        m_layers[layer].rank = next++;
        for (auto other = over; other != inside.end(); ++other) Rank(*other, next);
    }

    std::vector<Layer> m_layers{ Layer{} };
    std::vector<Placed> m_placed;
    int m_order = 0;
};

void ResolveObject(Engine::Core::Object* object, Engine::Components::Canvas* canvas, const glm::vec2& canvasSize,
    const Engine::Model::UIRect& parentRect, const Engine::Model::UIRect& parentClip, int layer, Layers& layers,
    std::vector<Engine::Model::UITextLayout>& output);

// A scroll view's children (UIScrollView): laid out from its rect moved by Scroll, clipped to the rect, and their
// extent reported back so the scroll stays inside it.
struct ScrollExtent
{
    Engine::Core::Object* object;
    Engine::Components::UIScrollView* view;
    Engine::Model::UIRect viewRect, contentOrigin;
    ~ScrollExtent()
    {
        if (!view) return;
        glm::vec2 extent(0.f);
        for (Engine::Core::Object* child : object->Children)
            if (child && child->IsEnabledInHierarchy())
                if (auto* layout = child->GetComponent<Engine::Components::UIObject>(); layout && layout->visible)
                {
                    const auto& rect = layout->GetComputedRect();
                    extent = glm::max(extent, glm::vec2(rect.x + rect.width + layout->marginRight - contentOrigin.x,
                        rect.y + rect.height + layout->marginBottom - contentOrigin.y));
                }
        view->SetExtent(extent, glm::vec2(viewRect.width, viewRect.height));
    }
};

void ResolveChildren(Engine::Core::Object* object, Engine::Components::Canvas* canvas, const glm::vec2& canvasSize,
    Engine::Components::UIObject* parentLayout, const Engine::Model::UIRect& viewRect, const Engine::Model::UIRect& viewClip,
    int layer, Layers& layers, std::vector<Engine::Model::UITextLayout>& output)
{
    auto* scrollView = parentLayout ? object->GetComponent<Engine::Components::UIScrollView>() : nullptr;
    Engine::Model::UIRect parentRect = viewRect;
    const Engine::Model::UIRect parentClip = scrollView ? Intersect(viewClip, viewRect) : viewClip;
    if (scrollView)
    {
        parentRect.x -= scrollView->horizontal ? scrollView->scroll.x : 0.f;
        parentRect.y -= scrollView->vertical ? scrollView->scroll.y : 0.f;
    }
    const ScrollExtent extent{ object, scrollView, viewRect, parentRect };
    const bool row = parentLayout && parentLayout->layoutDirection == "Row";
    const bool column = parentLayout && parentLayout->layoutDirection == "Column";
    if (!row && !column)
    {
        const Engine::Model::UIRect childClip = parentLayout && parentLayout->clipChildren
            ? Intersect(parentClip, viewRect) : parentClip;
        for (Engine::Core::Object* child : object->Children)
            ResolveObject(child, canvas, canvasSize, parentRect, childClip,
                layer, layers, output);
        return;
    }

    Engine::Model::UIRect content = parentRect;
    content.x += parentLayout->paddingLeft;
    content.y += parentLayout->paddingTop;
    content.width = std::max(0.f, content.width - parentLayout->paddingLeft - parentLayout->paddingRight);
    content.height = std::max(0.f, content.height - parentLayout->paddingTop - parentLayout->paddingBottom);

    std::vector<std::pair<Engine::Core::Object*, Engine::Components::UIObject*>> children;
    for (Engine::Core::Object* child : object->Children)
        if (child && child->IsEnabledInHierarchy())
            if (Engine::Components::UIObject* layout = child->GetComponent<Engine::Components::UIObject>(); layout && layout->visible)
                children.emplace_back(child, layout);

    float fixed = 0.f;
    float totalGrow = 0.f;
    for (const auto& [child, layout] : children)
    {
        (void)child;
        fixed += row
            ? std::max(0.f, layout->sizeDelta.x) + layout->marginLeft + layout->marginRight
            : std::max(0.f, layout->sizeDelta.y) + layout->marginTop + layout->marginBottom;
        totalGrow += std::max(0.f, layout->flexGrow);
    }
    if (children.size() > 1) fixed += parentLayout->spacing * (children.size() - 1);
    const float mainExtent = row ? content.width : content.height;
    const float remaining = std::max(0.f, mainExtent - fixed);
    float gap = parentLayout->spacing;
    float cursor = row ? content.x : content.y;
    if (parentLayout->justifyContent == "Center") cursor += remaining * 0.5f;
    else if (parentLayout->justifyContent == "End") cursor += remaining;
    else if (parentLayout->justifyContent == "SpaceBetween" && children.size() > 1 && totalGrow <= 0.f)
        gap += remaining / static_cast<float>(children.size() - 1);

    for (const auto& [child, layout] : children)
    {
        const float grow = totalGrow > 0.f
            ? remaining * std::max(0.f, layout->flexGrow) / totalGrow : 0.f;
        Engine::Model::UIRect rect{};
        if (row)
        {
            rect.width = std::clamp(std::max(0.f, layout->sizeDelta.x) + grow,
                std::max(0.f, layout->minWidth), std::max(layout->minWidth, layout->maxWidth));
            rect.height = std::clamp(std::max(0.f, layout->sizeDelta.y),
                std::max(0.f, layout->minHeight), std::max(layout->minHeight, layout->maxHeight));
            if (parentLayout->alignItems == "Stretch")
                rect.height = std::max(0.f, content.height - layout->marginTop - layout->marginBottom);
            rect.x = cursor + layout->marginLeft;
            rect.y = content.y + layout->marginTop;
            if (parentLayout->alignItems == "Center")
                rect.y = content.y + (content.height - rect.height) * 0.5f;
            else if (parentLayout->alignItems == "End")
                rect.y = content.y + content.height - rect.height - layout->marginBottom;
            cursor += layout->marginLeft + rect.width + layout->marginRight + gap;
        }
        else
        {
            rect.height = std::clamp(std::max(0.f, layout->sizeDelta.y) + grow,
                std::max(0.f, layout->minHeight), std::max(layout->minHeight, layout->maxHeight));
            rect.width = std::clamp(std::max(0.f, layout->sizeDelta.x),
                std::max(0.f, layout->minWidth), std::max(layout->minWidth, layout->maxWidth));
            if (parentLayout->alignItems == "Stretch")
                rect.width = std::max(0.f, content.width - layout->marginLeft - layout->marginRight);
            rect.y = cursor + layout->marginTop;
            rect.x = content.x + layout->marginLeft;
            if (parentLayout->alignItems == "Center")
                rect.x = content.x + (content.width - rect.width) * 0.5f;
            else if (parentLayout->alignItems == "End")
                rect.x = content.x + content.width - rect.width - layout->marginRight;
            cursor += layout->marginTop + rect.height + layout->marginBottom + gap;
        }

        const Engine::Model::UIRect clip = parentLayout->clipChildren
            ? Intersect(parentClip, viewRect) : parentClip;
        layout->SetComputedLayout(rect, clip);
        const int childLayer = layers.Place(*layout, layer);
        if (Engine::Components::UIText* text = child->GetComponent<Engine::Components::UIText>())
            output.push_back({ canvas, layout, text, canvasSize });
        ResolveChildren(child, canvas, canvasSize, layout, rect,
            layout->GetComputedClipRect(), childLayer, layers, output);
    }

    // Non-layout grouping objects still pass their descendants through.
    for (Engine::Core::Object* child : object->Children)
        if (!child->GetComponent<Engine::Components::UIObject>())
            ResolveChildren(child, canvas, canvasSize, parentLayout, parentRect,
                parentClip, layer, layers, output);
}

void ResolveObject(Engine::Core::Object* object, Engine::Components::Canvas* canvas, const glm::vec2& canvasSize,
    const Engine::Model::UIRect& parentRect, const Engine::Model::UIRect& parentClip, int layer, Layers& layers,
    std::vector<Engine::Model::UITextLayout>& output)
{
    if (!object || !object->IsEnabledInHierarchy()) return;
    Engine::Components::UIObject* layout = object->GetComponent<Engine::Components::UIObject>();
    if (!layout)
    {
        ResolveChildren(object, canvas, canvasSize, nullptr, parentRect,
            parentClip, layer, layers, output);
        return;
    }
    if (!layout->visible) return;
    const bool safe = layout->keepInSafeArea && !canvas->IsWorld();
    layout->SetComputedLayout(AnchoredRect(*layout, safe ? Intersect(parentRect, SafeCanvasRect(canvasSize)) : parentRect), parentClip);
    const int ownLayer = layers.Place(*layout, layer);
    if (Engine::Components::UIText* text = object->GetComponent<Engine::Components::UIText>())
        output.push_back({ canvas, layout, text, canvasSize });
    ResolveChildren(object, canvas, canvasSize, layout, layout->GetComputedRect(),
        layout->GetComputedClipRect(), ownLayer, layers, output);
}
std::vector<Engine::Model::UITextLayout> UILayout::Resolve(
    Engine::Scene::Scene& scene, float viewportAspect)
{
    scene.AssertOwnerThread();
    std::vector<Engine::Model::UITextLayout> output;
    Layers layers;
    // Canvases from the component registry, in scene object order (the old
    // walk over every object cost ~0.5 ms twice a frame on the 6.6k-object
    // landscape once any canvas existed, e.g. the performance overlay).
    // Draw order comes from the sort keys below (canvas sorting order, z).
    for (auto* component : scene.GetComponents<Engine::Components::Canvas>())
    {
        Engine::Core::Object* object = component ? component->Owner : nullptr;
        Engine::Components::Canvas* canvas = object && object->IsEnabledInHierarchy()
            ? object->GetComponent<Engine::Components::Canvas>() : nullptr;
        for (Engine::Core::Object* ancestor = object ? object->Parent : nullptr;
            canvas && ancestor; ancestor = ancestor->Parent)
            if (ancestor->GetComponent<Engine::Components::Canvas>()) canvas = nullptr;
        if (!canvas) continue;
        const glm::vec2 size = canvas->GetLogicalSize(viewportAspect);
        const Engine::Model::UIRect root { 0.f, 0.f, size.x, size.y };
        layers.StartCanvas();
        int layer = layers.Inside(0, canvas->sortingOrder);
        if (Engine::Components::UIObject* rootLayout = object->GetComponent<Engine::Components::UIObject>())
        {
            rootLayout->SetComputedLayout(root, root);
            layer = layers.Place(*rootLayout, layer);
            if (Engine::Components::UIText* text = object->GetComponent<Engine::Components::UIText>())
                output.push_back({ canvas, rootLayout, text, size });
            ResolveChildren(object, canvas, size, rootLayout, root, root,
                layer, layers, output);
        }
        else
            ResolveChildren(object, canvas, size, nullptr, root, root,
                layer, layers, output);
    }
    layers.Finish();
    for (Engine::Model::UITextLayout& item : output) item.sortKey = item.layout->GetComputedOrder();
    std::stable_sort(output.begin(), output.end(), [](const auto& first, const auto& second)
    { return first.sortKey < second.sortKey; });
    return output;
}
}
