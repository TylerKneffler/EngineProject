// SDL's events as the engine's input (Core/Platform/Sdl/SdlInput): made-up events, no window and no real device.
#include "Core/Platform/Sdl/SdlInput.h"

#include <cstdio>

using Engine::Core::NativeInputSnapshot;
using Engine::Core::SdlInput;

namespace
{
int failures = 0;
#define CHECK(what) do { if (!(what)) { ++failures; std::printf("FAILED %d: %s\n", __LINE__, #what); } } while (false)

SDL_Event Key(SDL_Scancode code, bool down, SDL_Keycode key = 0, SDL_Keymod mod = 0, bool repeat = false)
{
    SDL_Event event{};
    event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    event.key.scancode = code;
    event.key.key = key;
    event.key.mod = mod;
    event.key.down = down;
    event.key.repeat = repeat;
    return event;
}
SDL_Event Button(Uint8 button, bool down)
{
    SDL_Event event{};
    event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    event.button.button = button;
    return event;
}
SDL_Event Motion(float x, float y, SDL_MouseID which = 0)
{
    SDL_Event event{};
    event.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.which = which;
    event.motion.xrel = x;
    event.motion.yrel = y;
    return event;
}
SDL_Event Finger(SDL_EventType type, SDL_FingerID id, float x, float y)
{
    SDL_Event event{};
    event.type = type;
    event.tfinger.fingerID = id;
    event.tfinger.x = x;
    event.tfinger.y = y;
    return event;
}
NativeInputSnapshot Capture(SdlInput& input, bool focused = true)
{
    NativeInputSnapshot snapshot;
    input.Fill(snapshot, focused);
    return snapshot;
}
bool Down(const NativeInputSnapshot& snapshot, int key) { return (snapshot.keys[static_cast<size_t>(key)] & 0x8000) != 0; }
bool Pressed(const NativeInputSnapshot& snapshot, int key) { return (snapshot.keys[static_cast<size_t>(key)] & 1) != 0; }
int Code(SDL_Scancode code, SDL_Keycode key = 0, SDL_Keymod mod = 0) { return SdlInput::KeyCode(Key(code, true, key, mod).key); }

void KeyCodes()
{
    CHECK(Code(SDL_SCANCODE_W, SDLK_W) == 'W');
    CHECK(Code(SDL_SCANCODE_Q, SDLK_A) == 'A');         // AZERTY: what the key says, not where it is
    CHECK(Code(SDL_SCANCODE_W, 0x446) == 'W');          // Cyrillic: by its place
    CHECK(Code(SDL_SCANCODE_1, SDLK_AMPERSAND) == '1');
    CHECK(Code(SDL_SCANCODE_0) == '0' && Code(SDL_SCANCODE_9) == '9');
    CHECK(Code(SDL_SCANCODE_F1) == VK_F1 && Code(SDL_SCANCODE_F12) == VK_F12 && Code(SDL_SCANCODE_F13) == VK_F13 && Code(SDL_SCANCODE_F24) == VK_F24);
    CHECK(Code(SDL_SCANCODE_KP_4, 0, SDL_KMOD_NUM) == VK_NUMPAD4 && Code(SDL_SCANCODE_KP_4) == VK_LEFT);
    CHECK(Code(SDL_SCANCODE_KP_ENTER) == VK_RETURN && Code(SDL_SCANCODE_GRAVE) == VK_OEM_3);
    CHECK(Code(SDL_SCANCODE_UNKNOWN) == 0);
    // Every key name of the engine that a keyboard has can be pressed.
    static const std::pair<const char*, SDL_Scancode> Names[] = { { "Space", SDL_SCANCODE_SPACE }, { "Enter", SDL_SCANCODE_RETURN },
        { "Escape", SDL_SCANCODE_ESCAPE }, { "Tab", SDL_SCANCODE_TAB }, { "Backspace", SDL_SCANCODE_BACKSPACE }, { "Delete", SDL_SCANCODE_DELETE },
        { "Insert", SDL_SCANCODE_INSERT }, { "Home", SDL_SCANCODE_HOME }, { "End", SDL_SCANCODE_END }, { "PageUp", SDL_SCANCODE_PAGEUP },
        { "PageDown", SDL_SCANCODE_PAGEDOWN }, { "Up", SDL_SCANCODE_UP }, { "Down", SDL_SCANCODE_DOWN }, { "Left", SDL_SCANCODE_LEFT },
        { "Right", SDL_SCANCODE_RIGHT } };
    for (const auto& [name, code] : Names) CHECK(Code(code) == Engine::Core::FindVirtualKeyByName(name));
}

void KeysAndButtons()
{
    SdlInput input;
    input.Handle(Key(SDL_SCANCODE_W, true, SDLK_W));
    auto snapshot = Capture(input);
    CHECK(Down(snapshot, 'W') && Pressed(snapshot, 'W'));
    input.Handle(Key(SDL_SCANCODE_W, true, SDLK_W, 0, true));   // repeats are no new press
    snapshot = Capture(input);
    CHECK(Down(snapshot, 'W') && !Pressed(snapshot, 'W'));
    input.Handle(Key(SDL_SCANCODE_W, false, SDLK_W));
    CHECK(!Down(Capture(input), 'W'));

    // Shorter than a frame: down for one capture, else no button would see it.
    input.Handle(Button(SDL_BUTTON_LEFT, true));
    input.Handle(Button(SDL_BUTTON_LEFT, false));
    snapshot = Capture(input);
    CHECK(Down(snapshot, VK_LBUTTON) && Pressed(snapshot, VK_LBUTTON));
    snapshot = Capture(input);
    CHECK(!Down(snapshot, VK_LBUTTON) && !Pressed(snapshot, VK_LBUTTON));

    // Either of a pair is the pair, until both are up.
    input.Handle(Key(SDL_SCANCODE_LSHIFT, true));
    input.Handle(Key(SDL_SCANCODE_RSHIFT, true));
    input.Handle(Key(SDL_SCANCODE_LSHIFT, false));
    snapshot = Capture(input);
    CHECK(Down(snapshot, VK_SHIFT) && Pressed(snapshot, VK_SHIFT) && Down(snapshot, VK_RSHIFT) && Down(snapshot, VK_LSHIFT));
    CHECK(!Down(Capture(input), VK_LSHIFT));
    CHECK(input.IsKeyDown(VK_SHIFT));
    input.Handle(Key(SDL_SCANCODE_RSHIFT, false));
    CHECK(!input.IsKeyDown(VK_SHIFT));

    // Num Lock changes while the key is held: the press decides what is let go.
    input.Handle(Key(SDL_SCANCODE_KP_4, true, 0, SDL_KMOD_NUM));
    input.Handle(Key(SDL_SCANCODE_KP_4, false));
    CHECK(!input.IsKeyDown(VK_NUMPAD4) && !input.IsKeyDown(VK_LEFT));
}

void Focus()
{
    SdlInput input;
    input.Handle(Key(SDL_SCANCODE_W, true, SDLK_W));
    CHECK(!Down(Capture(input, false), 'W'));       // nothing for a window in the background
    SDL_Event lost{};
    lost.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    input.Handle(lost);
    CHECK(!Down(Capture(input), 'W'));              // nor a key that stays down
}

void Mouse()
{
    SdlInput input;
    input.Handle(Motion(5.f, 5.f));
    auto snapshot = Capture(input);
    CHECK(!snapshot.hasRawMouse && snapshot.rawMouseX == 0);
    input.SetRawMouse(true);
    input.Handle(Motion(3.f, -2.f));
    input.Handle(Motion(4.f, -2.f));
    input.Handle(Motion(100.f, 0.f, SDL_TOUCH_MOUSEID));    // a finger is no mouse
    snapshot = Capture(input);
    CHECK(snapshot.hasRawMouse && snapshot.rawMouseX == 7 && snapshot.rawMouseY == -4);
    // Fractions add up instead of being lost.
    long total = 0;
    for (int i = 0; i < 8; ++i) { input.Handle(Motion(0.25f, 0.f)); total += Capture(input).rawMouseX; }
    CHECK(total == 2);

    SDL_Event wheel{};
    wheel.type = SDL_EVENT_MOUSE_WHEEL;
    wheel.wheel.y = 1.5f;
    input.Handle(wheel);
    wheel.wheel.direction = SDL_MOUSEWHEEL_FLIPPED;
    wheel.wheel.y = 0.5f;
    input.Handle(wheel);
    CHECK(Capture(input).wheel == 1.f);
    CHECK(Capture(input).wheel == 0.f);
}

void Touch()
{
    SdlInput input;
    input.Handle(Finger(SDL_EVENT_FINGER_DOWN, 42, 0.25f, 0.5f));
    auto snapshot = Capture(input);
    CHECK(snapshot.touchCount == 1 && snapshot.touches[0].began && snapshot.touches[0].down && snapshot.touches[0].x == 0.25f);
    const uint32_t first = snapshot.touches[0].id;
    input.Handle(Finger(SDL_EVENT_FINGER_MOTION, 42, 0.5f, 0.5f));
    snapshot = Capture(input);
    CHECK(snapshot.touchCount == 1 && !snapshot.touches[0].began && snapshot.touches[0].x == 0.5f && snapshot.touches[0].id == first);
    input.Handle(Finger(SDL_EVENT_FINGER_UP, 42, 0.5f, 0.5f));
    snapshot = Capture(input);
    CHECK(snapshot.touchCount == 1 && snapshot.touches[0].ended && !snapshot.touches[0].down);
    CHECK(Capture(input).touchCount == 0);
    // A tap shorter than a frame, twice with the same finger id.
    for (int i = 0; i < 2; ++i)
    {
        input.Handle(Finger(SDL_EVENT_FINGER_DOWN, 7, 0.1f, 0.1f));
        input.Handle(Finger(SDL_EVENT_FINGER_UP, 7, 0.1f, 0.1f));
    }
    snapshot = Capture(input);
    CHECK(snapshot.touchCount == 2 && snapshot.touches[0].began && snapshot.touches[0].ended && snapshot.touches[0].id != snapshot.touches[1].id);
    for (int i = 0; i < 20; ++i) input.Handle(Finger(SDL_EVENT_FINGER_DOWN, static_cast<SDL_FingerID>(100 + i), 0.f, 0.f));
    CHECK(Capture(input).touchCount == 10);
}

// A controller without hardware: SDL's virtual one, through the same calls as a real one.
void Gamepad()
{
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) { std::printf("skipped controllers: %s\n", SDL_GetError()); ++failures; return; }
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.name = "Test pad";
    const SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
    CHECK(id != 0);
    {
        SdlInput input;
        SDL_Event event{};
        event.type = SDL_EVENT_GAMEPAD_ADDED;
        event.gdevice.which = id;
        input.Handle(event);
        input.Handle(event);    // twice is still one
        auto snapshot = Capture(input);
        CHECK(snapshot.gamepads[0].connected && !snapshot.gamepads[1].connected);
        SDL_Joystick* stick = SDL_GetJoystickFromID(id);
        CHECK(stick != nullptr);
        if (stick)
        {
            SDL_SetJoystickVirtualButton(stick, SDL_GAMEPAD_BUTTON_SOUTH, true);
            SDL_SetJoystickVirtualButton(stick, SDL_GAMEPAD_BUTTON_DPAD_LEFT, true);
            SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_LEFTX, 32767);
            SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_LEFTY, -32768);  // pushed up
            SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_RIGHTX, 3000);   // within the dead zone
            SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -32768);
            SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 32767);
            SDL_UpdateJoysticks();
            const auto pad = Capture(input).gamepads[0];
            CHECK(pad.buttons == (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_DPAD_LEFT));
            CHECK(pad.leftX == 1.f && pad.leftY == 1.f && pad.rightX == 0.f);
            CHECK(pad.leftTrigger == 0.f && pad.rightTrigger > 0.99f);
            CHECK(!Capture(input, false).gamepads[0].connected);
        }
        event.type = SDL_EVENT_GAMEPAD_REMOVED;
        input.Handle(event);
        CHECK(!Capture(input).gamepads[0].connected);
    }
    SDL_DetachVirtualJoystick(id);
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
}
}

int main(int, char**)
{
    KeyCodes();
    KeysAndButtons();
    Focus();
    Mouse();
    Touch();
    Gamepad();
    std::printf(failures ? "SdlInputTests: %d failed\n" : "SdlInputTests passed\n", failures);
    return failures ? 1 : 0;
}
