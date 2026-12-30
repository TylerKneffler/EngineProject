#include "Core/UI/UIInteraction.h"

#include "Core/Components/UI/Canvas.h"
#include "Core/Components/UI/UIButton.h"
#include "Core/Components/UI/UIDropdown.h"
#include "Core/Components/UI/UIList.h"
#include "Core/Components/UI/UIObject.h"
#include "Core/Components/UI/UITabs.h"
#include "Core/Input/NativeInputSnapshot.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include <cmath>

// The pointer on the game UI's tabs, lists and drop-downs. Runs after the buttons know the pointer; the keys and the gamepad
// are in UIFocus::Update.
namespace Engine::UI
{
using Engine::Components::Canvas;
using Engine::Components::UIButton;
using Engine::Components::UIDropdown;
using Engine::Components::UIList;
using Engine::Components::UIObject;
using Engine::Components::UITabs;
using Engine::Core::Object;

bool IsShown(const Object* object)
{
    if (!object || !object->IsEnabledInHierarchy()) return false;
    for (const Object* current = object; current; current = current->Parent)
        if (const auto* layout = current->GetComponent<UIObject>(); layout && !layout->visible) return false;
    return true;
}

namespace
{
constexpr float DragStart = 8.f;        // canvas units; less is a click
}

float UIFocus::UpdateOptions(Engine::Scene::Scene& scene, const Engine::Core::NativeInputSnapshot& input)
{
    const auto& allTabs = scene.GetComponents<UITabs>();
    const auto& lists = scene.GetComponents<UIList>();
    const auto& dropdowns = scene.GetComponents<UIDropdown>();
    float wheel = input.wheel;
    if (allTabs.empty() && lists.empty() && dropdowns.empty()) return wheel;

    const bool down = (input.keys[VK_LBUTTON] & 0x8000) != 0;
    const bool pressed = down && !m_previousMouse, released = !down && m_previousMouse;
    const glm::vec2 client(input.clientWidth ? float(input.clientCursor.x) / float(input.clientWidth) : 0.f,
        input.clientHeight ? float(input.clientCursor.y) / float(input.clientHeight) : 0.f);
    const bool moved = client != m_optionPointer;
    m_optionPointer = client;
    const auto pressedNow = [&](const UIButton* button)
    { return pressed && button && button->IsHovered() && button->IsPressed() && IsShown(button->Owner); };

    // A press in the rows and what becomes of it: dragged, it scrolls them; let go where it began, it chooses. True then.
    const auto chooses = [&](Engine::Components::UIOptions& options, bool pressedHere, bool over, float y, float height)
    {
        if (pressedHere)
        {
            m_optionHeld = &options;
            m_optionDragY = y;
            m_optionDragged = false;
        }
        if (m_optionHeld != &options) return false;
        if (released) return !m_optionDragged && over;
        if (!m_optionDragged && options.Scrolls(height) && std::abs(y - m_optionDragY) > DragStart) m_optionDragged = true;
        if (m_optionDragged)
        {
            options.ScrollBy(m_optionDragY - y, height);
            m_optionDragY = y;
        }
        return false;
    };

    // Open lists first: a press that closes one must not choose in what is under it.
    for (UIDropdown* dropdown : dropdowns)
    {
        Object* object = dropdown ? dropdown->Owner : nullptr;
        const UIButton* button = object ? object->GetComponent<UIButton>() : nullptr;
        const UIObject* layout = object && IsShown(object) ? object->GetComponent<UIObject>() : nullptr;
        Canvas* canvas = layout ? FindCanvas(object) : nullptr;
        if (!button || !button->interactable || !canvas) { if (dropdown) dropdown->SetOpen(false); continue; }
        if (pressedNow(button))
        {
            const bool open = !dropdown->IsOpen();
            for (UIDropdown* other : dropdowns) if (other) other->SetOpen(other == dropdown && open);
            continue;
        }
        if (!dropdown->IsOpen()) continue;
        const CanvasMapping mapping = MapCanvas(scene, *canvas, m_aspect, 0.f);
        const auto area = dropdown->ListRect(layout->GetComputedRect(), mapping.size);
        glm::vec2 point(-1e9f);
        const bool known = mapping.PointerToCanvas(client, point);
        const bool onList = input.cursorInWindow && known && point.x >= area.x &&
            point.x <= area.x + area.width && point.y >= area.y && point.y <= area.y + area.height;
        if (wheel != 0.f && onList) dropdown->ScrollBy(-wheel * dropdown->rowHeight, area.height);
        const int row = onList ? dropdown->RowAt(point.y - area.y, area.height) : -1;
        if (onList && (moved || pressed || wheel != 0.f)) dropdown->SetHoveredRow(row);
        if (onList) wheel = 0.f;
        if (pressed && !onList) dropdown->SetOpen(false);
        // Chosen on release, while the list still covers what is under it.
        if (known && chooses(*dropdown, pressed && onList, onList, point.y - area.y, area.height) && row >= 0)
        {
            dropdown->Select(row);
            dropdown->SetOpen(false);
        }
    }
    for (UITabs* tabs : allTabs)
        if (tabs && pressed)
            for (const UIButton* tab : tabs->Tabs())
                if (pressedNow(tab)) { tabs->SelectTab(tab); break; }

    for (UIList* list : lists)
    {
        Object* object = list ? list->Owner : nullptr;
        const UIButton* button = object ? object->GetComponent<UIButton>() : nullptr;
        const UIObject* layout = object ? object->GetComponent<UIObject>() : nullptr;
        if (!button || !layout) continue;
        const float height = layout->GetComputedRect().height, y = button->PointerPosition().y * height;
        const bool over = button->IsHovered() && button->interactable && IsShown(object);
        const int row = over ? list->RowAt(y, height) : -1;
        // A drag goes on past the list's edge.
        if (chooses(*list, over && pressedNow(button), over, y, height) && row >= 0) list->Select(row);
        list->SetHoveredRow(row);
        if (!over) continue;
        // At its end the wheel goes on to a scroll view it is in.
        if (wheel != 0.f && list->ScrollBy(-wheel * list->rowHeight, height)) wheel = 0.f;
    }
    if (!down) m_optionHeld = nullptr;
    return wheel;
}
}
