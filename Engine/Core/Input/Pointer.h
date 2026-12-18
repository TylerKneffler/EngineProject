#pragma once
#include <glm/glm.hpp>
#include <array>
#include <string>
#include <vector>

namespace Engine::Scene { class Scene; }
namespace Engine::Core { class Object; }

namespace Engine::Input
{
enum class PointerButton { Left, Right, Middle, Count };

// The mouse pointer in the game's view, one per scene, read once at the start of each game tick
// (Game::Update): where it is in the view and in the world, what it is over, and presses, clicks,
// drags and drops on objects with a PointerTarget. Scripts ask it in Update:
//
//   auto& pointer = Engine::Input::Pointer::For(*Owner->GetScene());
//   if (pointer.DragStarted() && pointer.Dragged() == Owner) ...      // picked up
//   if (pointer.Dragged() == Owner) follow pointer.WorldPosition() ...
//   if (pointer.WasDropped() && pointer.Dropped() == Owner) use pointer.DropTarget() or DropWidget()
//
// The game's UI comes first: over a button that can be pressed, or a UIObject with Blocks Pointer,
// no scene object is hovered or pressed (OverUi). A press that began on a scene object stays with
// it until the button is released, wherever the pointer goes.
class Pointer
{
public:
    using Object = Engine::Core::Object;
    static Pointer& For(Engine::Scene::Scene& scene);

    // The pointer moved this many view pixels from where a button went down before it is a drag.
    float dragThresholdPixels = 6.f;

    // Each game tick, before the scene's updates.
    void BeginTick(Engine::Scene::Scene& scene);

    // False while the pointer is outside the view or the game has no input: nothing is hovered then
    // and held buttons count as released.
    bool InView() const { return m_inView; }
    // 0..1 from the top left of the view, and in pixels.
    glm::vec2 ViewPosition() const { return m_view; }
    glm::vec2 PixelPosition() const { return m_view * m_viewPixels; }
    glm::vec2 ViewPixels() const { return m_viewPixels; }
    // The line of sight through the pointer (the game camera).
    glm::vec3 RayOrigin() const { return m_rayOrigin; }
    glm::vec3 RayDirection() const { return m_rayDirection; }
    // Where that line meets the world's z = 0 plane: in a 2D scene, the point under the pointer.
    glm::vec2 WorldPosition() const { return m_world; }
    // How far that point moved since the last tick (0 on the first tick in the view).
    glm::vec2 WorldDelta() const { return m_worldDelta; }
    // Where the line meets another plane; false when it runs along it or the plane is behind the camera.
    bool PointOnPlane(const glm::vec3& planePoint, const glm::vec3& planeNormal, glm::vec3& point) const;
    // Wheel notches this tick, away from the user positive.
    float Wheel() const { return m_wheel; }

    bool IsDown(PointerButton button = PointerButton::Left) const { return State(button).down; }
    bool WasPressed(PointerButton button = PointerButton::Left) const { return State(button).pressed; }
    bool WasReleased(PointerButton button = PointerButton::Left) const { return State(button).released; }

    // The game's UI under the pointer: the topmost button or blocking panel, and whether there is one.
    bool OverUi() const { return m_widget != nullptr; }
    Object* Widget() const { return m_widget; }
    // The PointerTarget object in front under the pointer; null over the UI or outside the view.
    Object* Hovered() const { return m_hovered; }
    // Every target under the pointer, the one in front first (empty over the UI).
    const std::vector<Object*>& AllUnder() const { return m_under; }
    // The one in front that is neither `skip` nor one of its descendants: what a dragged object is over.
    Object* HoveredExcept(const Object* skip) const;

    // The target a button went down on, until that button is released (null: it went down on nothing or the UI).
    Object* Pressed(PointerButton button = PointerButton::Left) const { return State(button).target; }
    // Where the pointer was on the z = 0 plane when the button went down.
    glm::vec2 PressWorldPosition(PointerButton button = PointerButton::Left) const { return State(button).pressWorld; }
    // The button is held and the pointer has moved past the drag threshold since it went down.
    bool IsDragging(PointerButton button = PointerButton::Left) const { return State(button).dragging; }
    bool DragStarted(PointerButton button = PointerButton::Left) const { return State(button).dragStarted; }
    // Pressed(button) while dragging, else null.
    Object* Dragged(PointerButton button = PointerButton::Left) const
    { return State(button).dragging ? State(button).target : nullptr; }

    // This tick the button was released after a drag: what was dragged (may be null: a drag that began on
    // nothing), the target it was let go over (never the dragged object or its descendants) and the UI
    // widget it was let go over.
    bool WasDropped(PointerButton button = PointerButton::Left) const { return State(button).dropped; }
    Object* Dropped(PointerButton button = PointerButton::Left) const { return State(button).droppedObject; }
    Object* DropTarget(PointerButton button = PointerButton::Left) const { return State(button).dropTarget; }
    Object* DropWidget(PointerButton button = PointerButton::Left) const { return State(button).dropWidget; }
    // This tick the button was released without a drag over the target it went down on.
    bool WasClicked(PointerButton button = PointerButton::Left) const { return State(button).clicked != nullptr; }
    Object* Clicked(PointerButton button = PointerButton::Left) const { return State(button).clicked; }

    std::string Describe() const;

private:
    struct ButtonState
    {
        bool down = false, pressed = false, released = false;
        Object* target = nullptr;
        glm::vec2 pressPixels{ 0.f }, pressWorld{ 0.f };
        bool dragging = false, dragStarted = false;
        bool dropped = false;
        Object* droppedObject = nullptr;
        Object* dropTarget = nullptr;
        Object* dropWidget = nullptr;
        Object* clicked = nullptr;
    };
    const ButtonState& State(PointerButton button) const { return m_buttons[static_cast<size_t>(button)]; }
    void FindTargets(Engine::Scene::Scene& scene);

    bool m_inView = false, m_hadWorld = false;
    glm::vec2 m_view{ 0.5f }, m_viewPixels{ 1.f };
    glm::vec3 m_rayOrigin{ 0.f }, m_rayDirection{ 0.f, 0.f, 1.f };
    bool m_perspective = false;
    glm::vec2 m_world{ 0.f }, m_worldDelta{ 0.f };
    float m_wheel = 0.f;
    Object* m_widget = nullptr;
    Object* m_hovered = nullptr;
    std::vector<Object*> m_under;
    std::array<ButtonState, static_cast<size_t>(PointerButton::Count)> m_buttons{};
    std::string m_lastEvent;   // the last click or drop, for Describe
};
}
