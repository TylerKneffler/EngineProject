#include "Core/Input/Pointer.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Input/PointerTarget.h"
#include "Core/Components/Sprite/Sprite.h"
#include "Core/Input/NativeInputSnapshot.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/UI/UIInteraction.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <unordered_map>

namespace Engine::Input
{
namespace
{
constexpr int kButtonKeys[] = { VK_LBUTTON, VK_RBUTTON, VK_MBUTTON };
constexpr const char* kButtonNames[] = { "left", "right", "middle" };

bool IsSelfOrDescendant(const Engine::Core::Object* object, const Engine::Core::Object* ancestor)
{
    for (; object; object = object->Parent)
        if (object == ancestor) return true;
    return false;
}

struct Hit
{
    Engine::Core::Object* object = nullptr;
    int priority = 0, sorting = 0;
    float depth = 0.f;      // 2D: world z; 3D: distance along the line of sight. Lower is in front.
    size_t index = 0;       // later objects are in front at the same depth
};
}

Pointer& Pointer::For(Engine::Scene::Scene& scene)
{
    // On the scene, not in a static here: a scene script library links its own copy of this code.
    return scene.GetPointer();
}

bool Pointer::PointOnPlane(const glm::vec3& planePoint, const glm::vec3& planeNormal, glm::vec3& point) const
{
    const float along = glm::dot(m_rayDirection, planeNormal);
    if (std::abs(along) < 1e-7f) return false;
    const float distance = glm::dot(planePoint - m_rayOrigin, planeNormal) / along;
    if (m_perspective && distance < 0.f) return false;
    point = m_rayOrigin + m_rayDirection * distance;
    return true;
}

Pointer::Object* Pointer::HoveredExcept(const Object* skip) const
{
    for (Object* object : m_under)
        if (!IsSelfOrDescendant(object, skip)) return object;
    return nullptr;
}

void Pointer::FindTargets(Engine::Scene::Scene& scene)
{
    m_under.clear();
    m_hovered = nullptr;
    if (!m_inView || m_widget) return;
    const bool mode2D = scene.IsMode2D();
    std::vector<Hit> hits;
    const auto& targets = scene.GetComponents<Engine::Components::PointerTarget>();
    for (size_t index = 0; index < targets.size(); ++index)
    {
        const auto* target = targets[index];
        Object* object = target ? target->Owner : nullptr;
        if (!object || !target->interactable || !object->IsEnabledInHierarchy()) continue;
        glm::vec2 center, size;
        if (!target->GetArea(center, size)) continue;
        // The line of sight in the object's own space, met with its XY plane.
        const glm::mat4 world = object->transform.GetWorldMatrix();
        const glm::mat4 inverse = glm::inverse(world);
        const glm::vec3 origin = glm::vec3(inverse * glm::vec4(m_rayOrigin, 1.f));
        const glm::vec3 direction = glm::vec3(inverse * glm::vec4(m_rayDirection, 0.f));
        if (std::abs(direction.z) < 1e-8f) continue;
        const float distance = -origin.z / direction.z;
        if (m_perspective && distance < 0.f) continue;
        const glm::vec2 local = glm::vec2(origin + direction * distance) - center;
        if (std::abs(local.x) > size.x * 0.5f || std::abs(local.y) > size.y * 0.5f) continue;
        Hit hit;
        hit.object = object;
        hit.priority = target->priority;
        const auto* sprite = object->GetComponent<Engine::Components::Sprite>();
        hit.sorting = mode2D && sprite ? sprite->GetSortingOrder() : 0;
        hit.depth = mode2D ? world[3].z : distance;
        hit.index = index;
        hits.push_back(hit);
    }
    std::sort(hits.begin(), hits.end(), [](const Hit& first, const Hit& second)
    {
        if (first.priority != second.priority) return first.priority > second.priority;
        if (first.sorting != second.sorting) return first.sorting > second.sorting;
        if (first.depth != second.depth) return first.depth < second.depth;
        return first.index > second.index;
    });
    for (const Hit& hit : hits) m_under.push_back(hit.object);
    if (!m_under.empty()) m_hovered = m_under.front();
}

void Pointer::BeginTick(Engine::Scene::Scene& scene)
{
    const Engine::Core::NativeInputSnapshot* input = Engine::Core::CurrentNativeInputSnapshot();
    const bool available = input && input->clientWidth && input->clientHeight && scene.HasGameInput();
    const bool wasInView = m_inView;
    m_inView = available && input->cursorInWindow;
    m_wheel = available ? input->wheel : 0.f;
    // The view's size is known whether or not the game has the input: layouts follow it from the first frame.
    if (input && input->clientWidth && input->clientHeight)
        m_viewPixels = { static_cast<float>(input->clientWidth), static_cast<float>(input->clientHeight) };
    if (available)
        m_view = glm::vec2(static_cast<float>(input->clientCursor.x), static_cast<float>(input->clientCursor.y)) / m_viewPixels;

    // The line of sight through the pointer, from the game camera as the frame is drawn.
    Engine::Components::Camera* camera = scene.FindGameCamera();
    const glm::vec2 previousWorld = m_world;
    if (camera && camera->Owner)
    {
        const float aspect = m_viewPixels.x / std::max(m_viewPixels.y, 1.f);
        const glm::mat4 cameraWorld = camera->Owner->transform.GetWorldMatrix();
        const bool mode2D = scene.IsMode2D();
        const glm::mat4 view = mode2D
            ? Engine::Components::Camera::View2D(cameraWorld, camera->useTransformRotation) : camera->GetViewMatrix();
        const glm::mat4 projection = camera->GetProjectionMatrix(std::max(aspect, 0.01f), mode2D);
        const glm::mat4 clipToWorld = glm::inverse(projection * view);
        const glm::vec2 ndc(m_view.x * 2.f - 1.f, 1.f - m_view.y * 2.f);
        const auto unproject = [&](float depth)
        {
            const glm::vec4 point = clipToWorld * glm::vec4(ndc, depth, 1.f);
            return std::abs(point.w) > 1e-12f ? glm::vec3(point) / point.w : glm::vec3(point);
        };
        const glm::vec3 first = unproject(0.25f), second = unproject(0.75f);
        const glm::vec3 eye = glm::vec3(cameraWorld[3]);
        m_perspective = !(mode2D || camera->orthographic);
        glm::vec3 direction = second - first;
        if (glm::dot(direction, direction) > 1e-20f)
        {
            direction = glm::normalize(direction);
            // Away from the camera, whichever way the depth range runs.
            if (glm::dot(direction, first - eye) < 0.f) direction = -direction;
            m_rayDirection = direction;
            m_rayOrigin = m_perspective ? eye : first - direction * glm::dot(first - eye, direction);
        }
    }
    glm::vec3 onPlane;
    if (PointOnPlane(glm::vec3(0.f), glm::vec3(0.f, 0.f, 1.f), onPlane)) m_world = glm::vec2(onPlane);
    m_worldDelta = m_inView && wasInView && m_hadWorld ? m_world - previousWorld : glm::vec2(0.f);
    m_hadWorld = m_inView;

    // The UI first, then the scene's targets.
    m_widget = nullptr;
    if (m_inView)
    {
        const float aspect = m_viewPixels.x / std::max(m_viewPixels.y, 1.f);
        m_widget = Engine::UI::FindPointerWidgets(scene, m_view, aspect).top;
    }
    FindTargets(scene);

    // A target held from an earlier tick may have left the scene since.
    const auto stillThere = [&](const Object* object)
    {
        if (!object) return false;
        for (const auto* target : scene.GetComponents<Engine::Components::PointerTarget>())
            if (target && target->Owner == object) return true;
        return false;
    };
    for (size_t index = 0; index < m_buttons.size(); ++index)
    {
        ButtonState& button = m_buttons[index];
        const bool down = m_inView ? (input->keys[kButtonKeys[index]] & 0x8000) != 0
            : available && button.down && (input->keys[kButtonKeys[index]] & 0x8000) != 0;
        button.pressed = down && !button.down;
        button.released = !down && button.down;
        button.down = down;
        button.dragStarted = false;
        button.dropped = false;
        button.droppedObject = button.dropTarget = button.dropWidget = button.clicked = nullptr;
        if (button.target && !stillThere(button.target)) button.target = nullptr;
        if (button.pressed)
        {
            button.target = m_hovered;
            button.pressPixels = PixelPosition();
            button.pressWorld = m_world;
            button.dragging = false;
        }
        else if (button.down && !button.dragging &&
            glm::length(PixelPosition() - button.pressPixels) > std::max(dragThresholdPixels, 0.f))
        {
            button.dragging = true;
            button.dragStarted = true;
        }
        if (button.released)
        {
            if (button.dragging)
            {
                button.dropped = true;
                button.droppedObject = button.target;
                button.dropTarget = m_widget ? nullptr : HoveredExcept(button.target);
                button.dropWidget = m_widget;
                m_lastEvent = std::string(kButtonNames[index]) + " button dropped " + (button.droppedObject ? button.droppedObject->name : std::string("nothing")) +
                    " on " + (button.dropWidget ? "the UI widget " + button.dropWidget->name : button.dropTarget ? button.dropTarget->name : std::string("nothing"));
            }
            else if (button.target && button.target == m_hovered)
            {
                button.clicked = button.target;
                m_lastEvent = std::string(kButtonNames[index]) + " button clicked " + button.clicked->name;
            }
            button.target = nullptr;
            button.dragging = false;
        }
    }
}

std::string Pointer::Describe() const
{
    char text[256];
    std::snprintf(text, sizeof(text), "%s at %.3f, %.3f of the view (%.0f x %.0f pixels), world %.3f, %.3f",
        m_inView ? "in the view" : "not in the view", m_view.x, m_view.y, m_viewPixels.x, m_viewPixels.y, m_world.x, m_world.y);
    std::string description = text;
    description += m_widget ? "; over the UI widget " + m_widget->name : std::string("; not over the UI");
    description += m_hovered ? "; hovering " + m_hovered->name : std::string("; hovering nothing");
    if (m_under.size() > 1) description += " (" + std::to_string(m_under.size()) + " targets under it)";
    for (size_t index = 0; index < m_buttons.size(); ++index)
    {
        const ButtonState& button = m_buttons[index];
        if (!button.down) continue;
        description += std::string("; ") + kButtonNames[index] + " button down";
        if (button.target) description += " on " + button.target->name;
        if (button.dragging) description += ", dragging";
    }
    if (!m_lastEvent.empty()) description += "; last: " + m_lastEvent;
    return description;
}
}
