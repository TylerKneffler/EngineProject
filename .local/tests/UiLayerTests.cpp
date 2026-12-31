// The draw order of the in-game UI: canvas Sorting Order, Z Order and the hierarchy (UILayout), and that the pointer goes by it.
#include "Core/Components/UI/Canvas.h"
#include "Core/Components/UI/UIButton.h"
#include "Core/Components/UI/UIObject.h"
#include "Core/Components/UI/UIText.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/UI/SafeArea.h"
#include "Core/UI/UIInteraction.h"
#include "Core/UI/UILayout.h"
#include <cmath>
#include <iostream>
#include <string>

using namespace Engine::Components;
using Engine::Core::Object;

namespace
{
int failures = 0;
void Check(bool ok, const char* what)
{
    if (!ok) { ++failures; std::cout << "FAILED: " << what << "\n"; }
}

Object* Widget(Engine::Scene::Scene& scene, const char* name, Object* parent, int zOrder, bool blocks = false)
{
    Object* object = scene.AddObject(name);
    scene.SetParentLocal(object, parent);
    auto* layout = object->AddComponent<UIObject>();
    layout->anchorMin = layout->anchorMax = layout->pivot = { 0.f, 0.f, 0.f };
    layout->anchoredPosition = { 0.f, 0.f, 0.f };
    layout->sizeDelta = { 100.f, 100.f, 0.f };
    layout->zOrder = zOrder;
    layout->blocksPointer = blocks;
    return object;
}

Object* MakeCanvas(Engine::Scene::Scene& scene, const char* name, int sortingOrder)
{
    Object* object = scene.AddObject(name);
    object->AddComponent<Canvas>()->sortingOrder = sortingOrder;
    return object;
}

int Order(Object* object) { return object->GetComponent<UIObject>()->GetComputedOrder(); }
int Layer(Object* object) { return object->GetComponent<UIObject>()->GetComputedLayer(); }
}

int main()
{
    Engine::Scene::Scene scene;
    Object* canvas = MakeCanvas(scene, "Canvas", 0);
    Object* popup = Widget(scene, "Popup", canvas, 10, true);
    Object* popupButton = Widget(scene, "Popup button", popup, 0);
    Object* popupBadge = Widget(scene, "Popup badge", popup, 5);
    Object* popupBack = Widget(scene, "Popup back", popup, -1);
    Object* plain = Widget(scene, "Plain", canvas, 0);
    Object* plainChild = Widget(scene, "Plain child", plain, 0);
    Object* top = Widget(scene, "Top", canvas, 12);
    Object* under = Widget(scene, "Under", canvas, -3);
    Object* same = Widget(scene, "Same", plain, 10);
    Object* overlay = MakeCanvas(scene, "Overlay", 1000);
    Object* overlayPlain = Widget(scene, "Overlay plain", overlay, 0);
    Object* overlayBack = Widget(scene, "Overlay back", overlay, -100);
    Object* second = MakeCanvas(scene, "Second", 0);
    Object* secondPlain = Widget(scene, "Second plain", second, 0);
    for (Object* object : { popup, plain, top }) object->AddComponent<UIText>()->text = object->name;
    popupButton->AddComponent<UIButton>();
    plain->AddComponent<UIButton>();

    const auto texts = Engine::UI::UILayout::Resolve(scene, 16.f / 9.f);
    Check(Layer(plain) == Layer(plainChild) && Layer(plain) == Layer(secondPlain), "widgets without a Z Order share a layer");
    Check(Order(plainChild) > Order(plain), "a child is over its parent");
    Check(Layer(popup) > Layer(plain) && Layer(popup) == Layer(popupButton), "a popup's children are raised with it");
    Check(Order(popupButton) > Order(popup), "and are over it");
    Check(Layer(popupBadge) > Layer(popup) && Layer(popupBadge) < Layer(top), "a child's Z Order counts inside its parent");
    Check(Layer(popupBack) < Layer(popup) && Layer(popupBack) > Layer(plain), "below 0 it is behind its parent only");
    Check(Layer(under) < Layer(plain), "below 0 it is behind the rest of the canvas");
    Check(Layer(same) == Layer(popup), "the same Z Orders share a layer");
    Check(Layer(overlayBack) > Layer(top) && Layer(overlayPlain) > Layer(overlayBack), "a canvas with a higher Sorting Order is over all");
    Check(texts.size() == 3 && texts[0].text->text == "Plain" && texts[1].text->text == "Popup" && texts[2].text->text == "Top",
        "texts come in the same order");

    // The pointer: over the popup and its button the button counts, not what the popup covers.
    top->enabled = false; same->enabled = false; overlay->enabled = false; popupBadge->enabled = false;
    Engine::UI::UILayout::Resolve(scene, 16.f / 9.f);
    const auto found = Engine::UI::FindPointerWidgets(scene, { .01f, .01f }, 16.f / 9.f);
    Check(found.top == popupButton && found.blocker == popup, "a popup's button is on top of it");
    Check(!found.Covers(Order(popupButton)) && found.Covers(Order(plain)), "the popup covers what is under it, not its own button");

    popup->GetComponent<UIObject>()->visible = false;
    Check(!Engine::UI::IsShown(popupButton) && Engine::UI::IsShown(plainChild), "a hidden parent hides its children");
    const auto without = Engine::UI::FindPointerWidgets(scene, { .01f, .01f }, 16.f / 9.f);
    Check(without.top == plain && !without.blocker, "and the pointer does not find them");

    // A phone's notch at the left and its bar at the bottom.
    auto* corner = plain->GetComponent<UIObject>();
    corner->anchorMin = corner->anchorMax = corner->pivot = { 0.f, 1.f, 0.f };
    Engine::UI::SetSafeAreaInsets({ .1f, 0.f, 0.f, .05f });
    Engine::UI::UILayout::Resolve(scene, 16.f / 9.f);
    const auto full = corner->GetComputedRect();
    corner->keepInSafeArea = true;
    Engine::UI::UILayout::Resolve(scene, 16.f / 9.f);
    const auto kept = corner->GetComputedRect();
    Check(full.x == 0.f && std::abs(full.y - 980.f) < .01f, "a widget reaches the screen's edges");
    Check(std::abs(kept.x - 192.f) < .01f && std::abs(kept.y - 926.f) < .01f && kept.width == full.width,
        "one kept in the safe area stays clear of the notch");
    Engine::UI::SetSafeAreaInsets({});
    Engine::UI::UILayout::Resolve(scene, 16.f / 9.f);
    Check(corner->GetComputedRect().x == full.x && corner->GetComputedRect().y == full.y, "without insets nothing changes");

    std::cout << (failures ? "UiLayerTests: " + std::to_string(failures) + " failed" : std::string("UiLayerTests: all passed")) << "\n";
    return failures ? 1 : 0;
}
