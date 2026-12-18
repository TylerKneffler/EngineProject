#pragma once

#include "Core/Input/NativeInputSnapshot.h"
#include <optional>
#include <string>
#include <vector>

namespace Engine::Core { struct NativeInputSnapshot; }
namespace Engine::Scene { class Scene; }

namespace Engine::Editor
{
// Keyboard and mouse input for the running game, sent by a command. It replaces
// the devices' input for the ticks it lasts, whatever window has focus, and
// never moves or hides the user's own cursor.
class EditorGameInput
{
public:
    struct Press
    {
        std::vector<int> keys;              // virtual-key codes held down
        long mouseX = 0, mouseY = 0;        // mouse-look counts, each tick
        bool hasPointer = false;            // a position on the game's UI
        float pointerX = 0.f, pointerY = 0.f;   // 0..1 from the top left
        // The pointer goes from there to here in a straight line over the ticks (a drag); it is here on the release tick.
        bool hasPointerTo = false;
        float pointerToX = 0.f, pointerToY = 0.f;
        unsigned viewWidth = 0, viewHeight = 0;
        unsigned ticks = 1;
        // Controller 1 (connected while given), wheel notches on the first tick, and a finger held at 0..1 of the view.
        bool hasPad = false;
        Engine::Core::NativeGamepad pad;
        float wheel = 0.f;
        bool hasTouch = false;
        float touchX = 0.f, touchY = 0.f;
    };

    // Holds the input for press.ticks game ticks, then one tick with it released.
    void Start(Press press);
    bool IsActive() const { return m_remaining > 0; }
    // Before a game tick, with the input captured from the devices.
    void Apply(Engine::Scene::Scene& scene, Engine::Core::NativeInputSnapshot& input);
    // Between frames: gives the scene its own input state back once done.
    void Settle(Engine::Scene::Scene& scene);
    // Play stopped: the scene it was for is gone.
    void Cancel() { m_remaining = 0; m_forced = false; }
    // Ends the press early: the next tick is its release tick.
    void ReleaseNext() { if (m_remaining > 1) m_remaining = 1; }

    // What the mouse did since the last call, for the person watching; empty
    // when it was not used. Mouse-look starts in the middle of the view.
    struct Mouse { float x = .5f, y = .5f; bool down = false, pressed = false; };
    std::optional<Mouse> TakeMouse();

private:
    Press m_press;
    unsigned m_remaining = 0;
    bool m_first = false;
    bool m_mouseUsed = false;
    Mouse m_mouse;
    bool m_forced = false;          // gameplay input was enabled for this
    bool m_previousEnabled = false;
};

// "W", "Space", "Shift", "F5", "Up", "Mouse Left"... 0 when unknown.
int FindVirtualKey(const std::string& name);
}
