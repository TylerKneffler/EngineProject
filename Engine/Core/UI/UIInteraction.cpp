#include "Core/UI/UIInteraction.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/UI/Canvas.h"
#include "Core/Components/UI/UIButton.h"
#include "Core/Components/UI/UIDropdown.h"
#include "Core/Components/UI/UIList.h"
#include "Core/Components/UI/UIObject.h"
#include "Core/Components/UI/UIScrollView.h"
#include "Core/Components/UI/UISlider.h"
#include "Core/Components/UI/UITabs.h"
#include "Core/Components/UI/UITextField.h"
#include "Core/Input/NativeInputSnapshot.h"
#include "Core/Platform/WinApi.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/UI/Kit/FontAtlas.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <unordered_map>
#include <vector>

namespace Engine::UI
{
using Engine::Components::Canvas;
using Engine::Components::UIButton;
using Engine::Components::UIObject;
using Engine::Components::UIScrollView;
using Engine::Components::UISlider;
using Engine::Components::UITextField;
using Engine::Core::Object;

glm::vec2 CanvasMapping::ToNdc(float x, float y) const
{
    if (!world) return { x / size.x * 2.f - 1.f, 1.f - y / size.y * 2.f };
    const glm::vec4 clip = canvasToClip * glm::vec4(x, y, 0.f, 1.f);
    // Behind the camera: off the view (a perspective camera; never for 2D).
    if (clip.w <= 1e-5f) return { 4.f, 4.f };
    return glm::vec2(clip) / clip.w;
}

bool CanvasMapping::PointerToCanvas(const glm::vec2& client, glm::vec2& canvasPoint) const
{
    if (!world)
    {
        canvasPoint = client * size;
        return true;
    }
    // The ray through the pointer, met with the panel's plane (canvas z = 0).
    const glm::vec2 ndc(client.x * 2.f - 1.f, 1.f - client.y * 2.f);
    glm::vec4 nearPoint = clipToCanvas * glm::vec4(ndc, 0.f, 1.f);
    glm::vec4 farPoint = clipToCanvas * glm::vec4(ndc, 1.f, 1.f);
    if (std::abs(nearPoint.w) < 1e-8f || std::abs(farPoint.w) < 1e-8f) return false;
    const glm::vec3 a = glm::vec3(nearPoint) / nearPoint.w, b = glm::vec3(farPoint) / farPoint.w;
    if (std::abs(b.z - a.z) < 1e-8f) { canvasPoint = glm::vec2(a); return true; }
    const float t = -a.z / (b.z - a.z);
    canvasPoint = glm::vec2(a + (b - a) * t);
    return true;
}

CanvasMapping MapCanvas(Engine::Scene::Scene& scene, const Canvas& canvas, float viewportAspect, float viewportPixelHeight)
{
    CanvasMapping mapping;
    mapping.size = canvas.GetLogicalSize(viewportAspect);
    mapping.pixelsPerUnit = viewportPixelHeight > 0.f ? viewportPixelHeight / mapping.size.y : 1.f;
    if (!canvas.IsWorld() || !canvas.Owner) return mapping;
    Engine::Components::Camera* camera = scene.FindGameCamera();
    if (!camera || !camera->Owner) return mapping;
    mapping.world = true;
    const glm::mat4 cameraWorld = camera->Owner->transform.GetWorldMatrix();
    const glm::mat4 view = scene.IsMode2D()
        ? Engine::Components::Camera::View2D(cameraWorld, camera->useTransformRotation) : camera->GetViewMatrix();
    const glm::mat4 projection = camera->GetProjectionMatrix(std::max(viewportAspect, 0.01f), scene.IsMode2D());
    // Canvas units: x right, y down from the top left; the panel's centre at the object.
    const float scale = std::max(canvas.worldScale, 1e-6f);
    glm::mat4 local(1.f);
    local[0] = glm::vec4(scale, 0.f, 0.f, 0.f);
    local[1] = glm::vec4(0.f, -scale, 0.f, 0.f);
    local[2] = glm::vec4(0.f, 0.f, scale, 0.f);
    local[3] = glm::vec4(-mapping.size.x * 0.5f * scale, mapping.size.y * 0.5f * scale, 0.f, 1.f);
    mapping.canvasToClip = projection * view * canvas.Owner->transform.GetWorldMatrix() * local;
    mapping.clipToCanvas = glm::inverse(mapping.canvasToClip);
    const glm::vec2 top = mapping.ToNdc(mapping.size.x * 0.5f, 0.f), bottom = mapping.ToNdc(mapping.size.x * 0.5f, mapping.size.y);
    mapping.pixelsPerUnit = viewportPixelHeight > 0.f
        ? std::max(glm::length(top - bottom) * 0.5f * viewportPixelHeight / mapping.size.y, 1e-3f) : 1.f;
    return mapping;
}

PointerWidgets FindPointerWidgets(Engine::Scene::Scene& scene, const glm::vec2& client, float viewportAspect)
{
    PointerWidgets found;
    int topOrder = 0;
    for (auto* dropdown : scene.GetComponents<Engine::Components::UIDropdown>())
    {
        Object* object = dropdown && dropdown->IsOpen() ? dropdown->Owner : nullptr;
        const auto* layout = object && IsShown(object) ? object->GetComponent<UIObject>() : nullptr;
        Canvas* canvas = layout ? FindCanvas(object) : nullptr;
        if (!canvas) continue;
        const CanvasMapping mapping = MapCanvas(scene, *canvas, viewportAspect, 0.f);
        glm::vec2 point(-1e9f);
        if (!mapping.PointerToCanvas(client, point)) continue;
        const auto rect = dropdown->ListRect(layout->GetComputedRect(), mapping.size);
        if (point.x < rect.x || point.x > rect.x + rect.width || point.y < rect.y || point.y > rect.y + rect.height) continue;
        found.top = found.blocker = object;
        found.blockerOrder = std::numeric_limits<int>::max();
        return found;
    }
    std::unordered_map<Canvas*, CanvasMapping> mappings;
    for (auto* layout : scene.GetComponents<UIObject>())
    {
        Object* object = layout ? layout->Owner : nullptr;
        if (!object || !object->IsEnabledInHierarchy()) continue;
        const auto* button = object->GetComponent<UIButton>();
        if (!layout->blocksPointer && !(button && button->interactable)) continue;
        if (!IsShown(object)) continue;
        Canvas* canvas = FindCanvas(object);
        if (!canvas) continue;
        auto mapping = mappings.find(canvas);
        if (mapping == mappings.end())
            mapping = mappings.emplace(canvas, MapCanvas(scene, *canvas, viewportAspect, 0.f)).first;
        glm::vec2 point(-1e9f);
        if (!mapping->second.PointerToCanvas(client, point)) continue;
        const auto& rect = layout->GetComputedRect();
        const auto& clip = layout->GetComputedClipRect();
        if (point.x < rect.x || point.x > rect.x + rect.width || point.y < rect.y || point.y > rect.y + rect.height ||
            point.x < clip.x || point.x > clip.x + clip.width || point.y < clip.y || point.y > clip.y + clip.height)
            continue;
        const int order = layout->GetComputedOrder();
        if (!found.top || order >= topOrder) { found.top = object; topOrder = order; }
        if (layout->blocksPointer && (!found.blocker || order >= found.blockerOrder))
        {
            found.blocker = object;
            found.blockerOrder = order;
        }
    }
    return found;
}

Canvas* FindCanvas(Object* object)
{
    Canvas* found = nullptr;
    for (Object* current = object; current; current = current->Parent)
        if (auto* canvas = current->GetComponent<Canvas>()) found = canvas;
    return found;
}

namespace
{
bool Pressed(const Engine::Core::NativeInputSnapshot& input, const unsigned char* previous, int key)
{
    return (input.keys[key] & 0x8000) != 0 && !previous[key];
}

struct Candidate { Object* object; glm::vec2 centre; };

// The focusable widgets (interactable UIButtons, shown) with their centres in view coordinates (NDC, y up).
std::vector<Candidate> Candidates(Engine::Scene::Scene& scene, float aspect)
{
    std::vector<Candidate> result;
    std::unordered_map<Canvas*, CanvasMapping> mappings;
    for (auto* button : scene.GetComponents<UIButton>())
    {
        Object* object = button ? button->Owner : nullptr;
        if (!object || !object->IsEnabledInHierarchy() || !button->interactable) continue;
        auto* layout = object->GetComponent<UIObject>();
        Canvas* canvas = FindCanvas(object);
        if (!layout || !layout->visible || !canvas) continue;
        const auto& rect = layout->GetComputedRect();
        if (rect.width <= 0.f || rect.height <= 0.f) continue;
        auto found = mappings.find(canvas);
        if (found == mappings.end()) found = mappings.emplace(canvas, MapCanvas(scene, *canvas, aspect, 0.f)).first;
        result.push_back({ object, found->second.ToNdc(rect.x + rect.width * 0.5f, rect.y + rect.height * 0.5f) });
    }
    return result;
}

bool Inside(const Engine::Model::UIRect& rect, const glm::vec2& point)
{
    return point.x >= rect.x && point.x <= rect.x + rect.width && point.y >= rect.y && point.y <= rect.y + rect.height;
}
}

UIFocus& UIFocus::For(Engine::Scene::Scene& scene)
{
    static std::unordered_map<const Engine::Scene::Scene*, UIFocus> states;
    UIFocus& state = states[&scene];
    // Stopping the game deletes the scene's objects but not this state. What is no longer in the scene is forgotten here,
    // before anyone reads it (the outline was drawn from a deleted button, which closed the editor).
    const auto holds = [](const auto& components, const Object* object)
    {
        return std::any_of(components.begin(), components.end(),
            [&](const auto* component) { return component && component->Owner == object; });
    };
    if (state.m_focused && !holds(scene.GetComponents<UIButton>(), state.m_focused))
    {
        state.m_focused = nullptr;
        state.m_outline = false;
    }
    if (state.m_dragging && !holds(scene.GetComponents<UIScrollView>(), state.m_dragging)) state.m_dragging = nullptr;
    return state;
}

void UIFocus::SetFocus(Object* object, bool showOutline)
{
    if (m_focused != object)
        if (auto* field = m_focused ? m_focused->GetComponent<UITextField>() : nullptr) field->EndEditing(true);
    m_focused = object;
    m_outline = showOutline && object;
    if (!object) return;
    // Scroll every scroll view it is in so that it shows.
    auto* layout = object->GetComponent<UIObject>();
    if (!layout) return;
    const auto& item = layout->GetComputedRect();
    for (Object* ancestor = object->Parent; ancestor; ancestor = ancestor->Parent)
    {
        auto* view = ancestor->GetComponent<UIScrollView>();
        auto* viewLayout = ancestor->GetComponent<UIObject>();
        if (!view || !viewLayout) continue;
        const auto& rect = viewLayout->GetComputedRect();
        glm::vec2 delta(0.f);
        if (item.y < rect.y) delta.y = item.y - rect.y;
        else if (item.y + item.height > rect.y + rect.height) delta.y = item.y + item.height - rect.y - rect.height;
        if (item.x < rect.x) delta.x = item.x - rect.x;
        else if (item.x + item.width > rect.x + rect.width) delta.x = item.x + item.width - rect.x - rect.width;
        view->ScrollBy(delta);
    }
}

void UIFocus::Navigate(Engine::Scene::Scene& scene, const glm::vec2& direction)
{
    m_outline = true;
    const auto candidates = Candidates(scene, m_aspect);
    if (candidates.empty()) return;
    const auto current = std::find_if(candidates.begin(), candidates.end(),
        [&](const Candidate& candidate) { return candidate.object == m_focused; });
    if (current == candidates.end())
    {
        // Nothing focused yet: the top-left widget.
        const auto first = std::min_element(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b)
            { return std::abs(a.centre.y - b.centre.y) > 1e-3f ? a.centre.y > b.centre.y : a.centre.x < b.centre.x; });
        SetFocus(first->object, true);
        return;
    }
    // The nearest widget that way, favouring ones in line with it.
    const Candidate* best = nullptr;
    float bestScore = 0.f;
    for (const auto& candidate : candidates)
    {
        if (candidate.object == m_focused) continue;
        const glm::vec2 offset = candidate.centre - current->centre;
        const float along = glm::dot(offset, direction);
        if (along <= 1e-4f) continue;
        const float across = std::abs(offset.x * direction.y - offset.y * direction.x);
        const float score = along + across * 2.f;
        if (!best || score < bestScore) { best = &candidate; bestScore = score; }
    }
    if (best) SetFocus(best->object, true);
}

void UIFocus::Type(Engine::Scene::Scene& scene, const Engine::Core::NativeInputSnapshot& input)
{
    (void)scene;
    auto* field = m_focused ? m_focused->GetComponent<UITextField>() : nullptr;
    if (!field || !field->IsEditing()) return;
    if (Pressed(input, m_previousKeys, VK_BACK)) field->Backspace();
    const bool control = (input.keys[VK_CONTROL] & 0x8000) != 0;
    if (control) return;
    if (input.hasTypedText)
    {
        if (!input.typedText.empty()) field->Type(input.typedText);
        return;
    }
#ifdef _WIN32
    BYTE state[256] = {};
    for (int key = 0; key < 256; ++key) state[key] = (input.keys[key] & 0x8000) ? 0x80 : 0;
    if (GetKeyState(VK_CAPITAL) & 1) state[VK_CAPITAL] = 1;
    std::string typed;
    for (int key = 0x20; key <= 0xDF; ++key)
    {
        if (!Pressed(input, m_previousKeys, key)) continue;
        if (key >= VK_PRIOR && key <= VK_HELP) continue;   // navigation and editing keys
        if (key >= VK_LWIN && key <= VK_SLEEP) continue;
        if (key >= VK_F1 && key <= VK_SCROLL) continue;
        if (key >= VK_LSHIFT && key <= VK_LAUNCH_APP2) continue;
        WCHAR buffer[4] = {};
        const int count = ToUnicode(static_cast<UINT>(key), MapVirtualKeyW(static_cast<UINT>(key), MAPVK_VK_TO_VSC), state,
            buffer, 4, 0);
        for (int index = 0; index < count; ++index)
            if (buffer[index] >= 32 && (buffer[index] < 0xD800 || buffer[index] > 0xDFFF)) UiKit::AppendUtf8(typed, buffer[index]);
    }
    if (!typed.empty()) field->Type(typed);
#endif
}

void UIFocus::Update(Engine::Scene::Scene& scene, const Engine::Core::NativeInputSnapshot& input, float viewportAspect)
{
    m_clock += std::max(0.0, static_cast<double>(scene.GetDeltaTime()));
    m_aspect = viewportAspect;
    {
        const auto* field = m_focused ? m_focused->GetComponent<UITextField>() : nullptr;
        Engine::Core::SetTextInputWanted(field && field->IsEditing());
    }
    // A focus on something gone or hidden is dropped.
    const auto candidates = Candidates(scene, viewportAspect);
    const auto known = [&](Object* object) { return std::any_of(candidates.begin(), candidates.end(),
        [&](const Candidate& candidate) { return candidate.object == object; }); };
    if (m_focused && !known(m_focused)) { m_focused = nullptr; m_outline = false; }

    const bool mouseDown = (input.keys[VK_LBUTTON] & 0x8000) != 0;
    const bool mousePressed = mouseDown && !m_previousMouse;
    // A mouse press focuses the widget under it, or ends typing elsewhere.
    if (mousePressed)
    {
        Object* pressed = nullptr;
        for (auto* button : scene.GetComponents<UIButton>())
            if (button && button->Owner && button->IsHovered() && known(button->Owner)) pressed = button->Owner;
        if (pressed) SetFocus(pressed, false);
        else if (auto* field = m_focused ? m_focused->GetComponent<UITextField>() : nullptr) field->EndEditing(true);
    }

    const float wheel = UpdateOptions(scene, input);

    // Keyboard and gamepad.
    const auto& pad = input.gamepads[0];
    const unsigned short buttons = pad.connected ? pad.buttons : 0;
    const auto padPressed = [&](unsigned short bit) { return (buttons & bit) && !(m_previousPad & bit); };
    auto* field = m_focused ? m_focused->GetComponent<UITextField>() : nullptr;
    auto* slider = m_focused ? m_focused->GetComponent<UISlider>() : nullptr;
    auto* list = m_focused ? m_focused->GetComponent<Engine::Components::UIList>() : nullptr;
    auto* dropdown = m_focused ? m_focused->GetComponent<Engine::Components::UIDropdown>() : nullptr;
    const bool open = dropdown && dropdown->IsOpen();
    const bool typing = field && field->IsEditing();
    const bool submit = (!typing && Pressed(input, m_previousKeys, VK_RETURN)) || padPressed(XINPUT_GAMEPAD_A) ||
        (typing && Pressed(input, m_previousKeys, VK_RETURN));
    const bool cancel = Pressed(input, m_previousKeys, VK_ESCAPE) || padPressed(XINPUT_GAMEPAD_B);
    if (typing)
    {
        Type(scene, input);
        if (submit) field->EndEditing(true);
        else if (cancel) field->EndEditing(false);
    }
    else
    {
        glm::vec2 direction(0.f);
        if ((input.keys[VK_LEFT] & 0x8000) || (buttons & XINPUT_GAMEPAD_DPAD_LEFT) || pad.leftX < -0.5f) direction.x = -1.f;
        else if ((input.keys[VK_RIGHT] & 0x8000) || (buttons & XINPUT_GAMEPAD_DPAD_RIGHT) || pad.leftX > 0.5f) direction.x = 1.f;
        else if ((input.keys[VK_UP] & 0x8000) || (buttons & XINPUT_GAMEPAD_DPAD_UP) || pad.leftY > 0.5f) direction.y = 1.f;
        else if ((input.keys[VK_DOWN] & 0x8000) || (buttons & XINPUT_GAMEPAD_DPAD_DOWN) || pad.leftY < -0.5f) direction.y = -1.f;
        // A new direction moves at once; held, it repeats after 0.4 s every 0.12 s.
        bool move = false;
        if (direction != glm::vec2(0.f) && direction != m_heldDirection) { move = true; m_repeatAt = m_clock + 0.4; }
        else if (direction != glm::vec2(0.f) && m_clock >= m_repeatAt) { move = true; m_repeatAt = m_clock + 0.12; }
        m_heldDirection = direction;
        if (move && !candidates.empty())
        {
            // A focused slider takes the direction along its track.
            const bool alongSlider = slider && (slider->Vertical() ? direction.y != 0.f : direction.x != 0.f);
            // An open drop-down and a focused list take up and down for their rows; at a list's end the focus goes on.
            const int rows = direction.y > 0.f ? -1 : direction.y < 0.f ? 1 : 0;
            const int row = list ? std::clamp(list->selected + rows, 0, std::max(static_cast<int>(list->Items().size()) - 1, 0)) : 0;
            if (open)
            {
                if (rows) dropdown->MoveHover(rows);
            }
            else if (list && rows && !list->Items().empty() && row != list->selected)
            {
                list->Select(row);
                m_outline = true;
            }
            else if (alongSlider)
            {
                const float sign = slider->Vertical() ? direction.y : direction.x;
                const bool reversed = slider->direction == "RightToLeft" || slider->direction == "TopToBottom";
                slider->StepBy((sign > 0.f) != reversed ? 1 : -1);
                m_outline = true;
            }
            else
                Navigate(scene, direction);
        }
        if (submit && m_focused)
        {
            m_outline = true;
            if (open)
            {
                if (dropdown->HoveredRow() >= 0) dropdown->Select(dropdown->HoveredRow());
                dropdown->SetOpen(false);
            }
            else if (dropdown) dropdown->SetOpen(true);
            if (auto* tabs = m_focused->Parent ? m_focused->Parent->GetComponent<Engine::Components::UITabs>() : nullptr)
                tabs->SelectTab(m_focused->GetComponent<UIButton>());
            if (field) field->BeginEditing();
            else if (auto* button = m_focused->GetComponent<UIButton>()) button->Submit();
        }
        else if (cancel && open) dropdown->SetOpen(false);
        else if (cancel && m_focused) SetFocus(nullptr, false);
    }

    // Scroll views: the wheel over one, or a drag not started on a button.
    std::unordered_map<Canvas*, CanvasMapping> mappings;
    const glm::vec2 client(input.clientWidth ? float(input.clientCursor.x) / float(input.clientWidth) : 0.f,
        input.clientHeight ? float(input.clientCursor.y) / float(input.clientHeight) : 0.f);
    const auto pointerOn = [&](Object* object, glm::vec2& point)
    {
        Canvas* canvas = FindCanvas(object);
        if (!canvas || !input.cursorInWindow) return false;
        auto found = mappings.find(canvas);
        if (found == mappings.end()) found = mappings.emplace(canvas, MapCanvas(scene, *canvas, viewportAspect, 0.f)).first;
        return found->second.PointerToCanvas(client, point);
    };
    if (m_dragging && (!mouseDown || !m_dragging->IsEnabledInHierarchy())) m_dragging = nullptr;
    if (m_dragging)
    {
        glm::vec2 point;
        if (auto* view = m_dragging->GetComponent<UIScrollView>(); view && pointerOn(m_dragging, point))
        {
            view->ScrollBy(m_dragPointer - point);
            m_dragPointer = point;
        }
    }
    Object* under = nullptr;
    float underArea = 0.f;
    glm::vec2 underPoint(0.f);
    for (auto* view : scene.GetComponents<UIScrollView>())
    {
        Object* object = view ? view->Owner : nullptr;
        auto* layout = object ? object->GetComponent<UIObject>() : nullptr;
        if (!layout || !object->IsEnabledInHierarchy() || !layout->visible) continue;
        glm::vec2 point;
        if (!pointerOn(object, point) || !Inside(layout->GetComputedRect(), point) ||
            !Inside(layout->GetComputedClipRect(), point)) continue;
        // The innermost (smallest) one under the pointer.
        const float area = layout->GetComputedRect().width * layout->GetComputedRect().height;
        if (!under || area < underArea) { under = object; underArea = area; underPoint = point; }
    }
    if (under)
    {
        auto* view = under->GetComponent<UIScrollView>();
        if (wheel != 0.f)
            view->ScrollBy(view->vertical ? glm::vec2(0.f, -wheel * view->wheelStep)
                : glm::vec2(-wheel * view->wheelStep, 0.f));
        const auto allButtons = scene.GetComponents<UIButton>();
        const bool onButton = std::any_of(allButtons.begin(), allButtons.end(),
            [](UIButton* button) { return button && button->IsHovered(); });
        if (mousePressed && view->dragToScroll && !onButton) { m_dragging = under; m_dragPointer = underPoint; }
    }

    for (int key = 0; key < 256; ++key) m_previousKeys[key] = (input.keys[key] & 0x8000) ? 1 : 0;
    m_previousPad = buttons;
    m_previousMouse = mouseDown;
    field = m_focused ? m_focused->GetComponent<UITextField>() : nullptr;
    scene.SetUiTextInput(field && field->IsEditing());
}

std::string UIFocus::Describe() const
{
    if (!m_focused) return "no focus";
    std::string text = "focus on " + m_focused->name + (m_outline ? " (outlined)" : "");
    if (auto* field = m_focused->GetComponent<UITextField>(); field && field->IsEditing()) text += ", typing";
    if (auto* dropdown = m_focused->GetComponent<Engine::Components::UIDropdown>(); dropdown && dropdown->IsOpen())
        text += ", open at row " + std::to_string(dropdown->HoveredRow());
    return text;
}
}
