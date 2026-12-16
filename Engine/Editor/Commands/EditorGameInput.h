#pragma once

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
        unsigned viewWidth = 0, viewHeight = 0;
        unsigned ticks = 1;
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

private:
    Press m_press;
    unsigned m_remaining = 0;
    bool m_first = false;
    bool m_forced = false;          // gameplay input was enabled for this
    bool m_previousEnabled = false;
};

// "W", "Space", "Shift", "F5", "Up", "Mouse Left"... 0 when unknown.
int FindVirtualKey(const std::string& name);
}
