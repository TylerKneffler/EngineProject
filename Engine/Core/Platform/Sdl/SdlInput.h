#pragma once
#ifdef ENGINE_SDL3_ENABLED

#include "Core/Input/NativeInputSnapshot.h"
#include <SDL3/SDL.h>
#include <array>
#include <string>
#include <vector>

namespace Engine::Core
{
// Turns SDL's events into the engine's input snapshot: key codes as in
// KeyCodes.h, raw mouse motion, wheel, fingers and controllers. Main thread.
class SdlInput
{
public:
    ~SdlInput();

    // Takes the events it knows; the window looks at them as well.
    void Handle(const SDL_Event& event);
    // Keys, wheel, raw motion, fingers and controllers since the last call. The
    // window adds the cursor and its size.
    void Fill(NativeInputSnapshot& snapshot, bool focused);
    bool IsKeyDown(int key) const;
    // Mouse look: motion counts instead of the cursor (SDL's relative mode is on).
    void SetRawMouse(bool on);

    // The key code of a key; 0 when the engine has none.
    static int KeyCode(const SDL_KeyboardEvent& key);

private:
    void Press(int key);
    void Release(int key);
    void Finger(const SDL_TouchFingerEvent& finger, SDL_EventType type);
    void AddGamepad(SDL_JoystickID id);
    void RemoveGamepad(SDL_JoystickID id);
    NativeGamepad ReadGamepad(SDL_Gamepad* pad) const;

    struct Contact { SDL_FingerID id = 0; NativeTouch touch; };

    std::array<bool, 256> m_down{};
    std::array<bool, 256> m_pressed{};                      // since the last Fill
    std::array<uint8_t, SDL_SCANCODE_COUNT> m_heldKey{};    // what the press of a key was, for its release
    std::array<SDL_Gamepad*, 4> m_gamepads{};
    std::vector<Contact> m_contacts;
    uint32_t m_nextTouch = 1;
    bool m_rawMouse = false;
    double m_rawX = 0.0, m_rawY = 0.0;
    float m_wheel = 0.f;
    std::string m_text;
};
}
#endif
