#pragma once

#include <glm/glm.hpp>
#include <string>

namespace Engine::Scene { class Scene; }
namespace Engine::Core { class Object; struct NativeInputSnapshot; }
namespace Engine::Components { class Canvas; class UIOptions; }

namespace Engine::UI
{
// Where a canvas's units land on the view. Screen canvases fill it; World canvases (Canvas::renderMode) are a
// panel at their object seen by the game camera.
struct CanvasMapping
{
    bool world = false;
    glm::vec2 size{ 1.f };             // canvas units
    glm::mat4 canvasToClip{ 1.f };     // World: canvas (x right, y down, z 0) to clip space
    glm::mat4 clipToCanvas{ 1.f };
    float pixelsPerUnit = 0.f;         // target pixels per canvas unit (World: as seen now)

    glm::vec2 ToNdc(float x, float y) const;
    // A pointer at `client` (0..1 from the top left of the view) in canvas units; false when it misses the panel.
    bool PointerToCanvas(const glm::vec2& client, glm::vec2& canvasPoint) const;
};

// The mapping of a top-level canvas for a view of this aspect and pixel height (World: through the game camera).
CanvasMapping MapCanvas(Engine::Scene::Scene& scene, const Engine::Components::Canvas& canvas, float viewportAspect,
    float viewportPixelHeight);
// The canvas an object's UI is drawn in (its nearest Canvas ancestor's top-level canvas).
Engine::Components::Canvas* FindCanvas(Engine::Core::Object* object);
// It and its parents are enabled and their UIObjects visible. A hidden object's rect is from an older layout.
bool IsShown(const Engine::Core::Object* object);

// What the pointer is on in the game's UI, from the last layout. A widget takes the pointer when it is a
// UIButton that can be pressed or a UIObject with Blocks Pointer, is shown (it and its parents enabled and
// visible) and has the pointer inside its rect and clip rect. An open drop-down list (UIDropdown) is above all.
struct PointerWidgets
{
    Engine::Core::Object* top = nullptr;       // the topmost widget that takes the pointer
    Engine::Core::Object* blocker = nullptr;   // the topmost one with Blocks Pointer
    int blockerOrder = 0;                      // its UIObject::GetComputedOrder: widgets below this are covered
    bool Covers(int order) const { return blocker && order < blockerOrder; }
};
// client: 0..1 from the top left of the view.
PointerWidgets FindPointerWidgets(Engine::Scene::Scene& scene, const glm::vec2& client, float viewportAspect);

// The game UI's focus and keyboard/gamepad handling, one per scene, on its owner thread. A focused widget is
// navigated from with the arrow keys, the d-pad or the left stick; A / Enter presses it (a button clicks, a text
// field starts or ends typing, a drop-down opens, a slider steps with left/right and a list with up/down instead),
// B / Escape leaves a text field or an open drop-down (or drops the focus). A mouse press focuses what it presses. The focus outline shows after keyboard or gamepad use.
class UIFocus
{
public:
    static UIFocus& For(Engine::Scene::Scene& scene);
    // Each play tick after the UI's layout (UIRenderer::UpdateNativeInteraction).
    void Update(Engine::Scene::Scene& scene, const Engine::Core::NativeInputSnapshot& input, float viewportAspect);
    Engine::Core::Object* Focused() const { return m_focused; }
    bool OutlineVisible() const { return m_focused && m_outline; }
    // Focuses a button, slider or text field (null: none) and scrolls its scroll views to it.
    void SetFocus(Engine::Core::Object* object, bool showOutline);
    std::string Describe() const;

private:
    void Navigate(Engine::Scene::Scene& scene, const glm::vec2& direction);
    void Type(Engine::Scene::Scene& scene, const Engine::Core::NativeInputSnapshot& input);
    // The pointer on tabs, lists and drop-downs (UIOptionInput.cpp). Returns the wheel they leave for the scroll views.
    float UpdateOptions(Engine::Scene::Scene& scene, const Engine::Core::NativeInputSnapshot& input);

    Engine::Core::Object* m_focused = nullptr;
    bool m_outline = false;
    float m_aspect = 1.f;
    unsigned char m_previousKeys[256] = {};
    unsigned short m_previousPad = 0;
    glm::vec2 m_previousStick{ 0.f };
    glm::vec2 m_heldDirection{ 0.f };
    double m_repeatAt = 0.0, m_clock = 0.0;
    bool m_previousMouse = false;
    const Engine::Components::UIOptions* m_optionHeld = nullptr;   // the mouse went down in its rows; only compared
    float m_optionDragY = 0.f;
    bool m_optionDragged = false;                 // moved since: it scrolls and chooses nothing
    glm::vec2 m_optionPointer{ -1.f };            // moves the marked row only when it moves; else the keys do
    glm::vec2 m_dragPointer{ 0.f };
    Engine::Core::Object* m_dragging = nullptr;   // the scroll view a drag moves
};
}
