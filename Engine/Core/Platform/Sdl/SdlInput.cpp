#ifdef ENGINE_SDL3_ENABLED
#include "Core/Platform/Sdl/SdlInput.h"
#include "Core/Platform/WinApi.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace Engine::Core
{
namespace
{
constexpr std::pair<SDL_Scancode, int> Keys[] = {
    { SDL_SCANCODE_RETURN, VK_RETURN }, { SDL_SCANCODE_ESCAPE, VK_ESCAPE }, { SDL_SCANCODE_BACKSPACE, VK_BACK },
    { SDL_SCANCODE_TAB, VK_TAB }, { SDL_SCANCODE_SPACE, VK_SPACE }, { SDL_SCANCODE_CAPSLOCK, VK_CAPITAL },
    { SDL_SCANCODE_PRINTSCREEN, VK_SNAPSHOT }, { SDL_SCANCODE_SCROLLLOCK, VK_SCROLL }, { SDL_SCANCODE_PAUSE, VK_PAUSE },
    { SDL_SCANCODE_INSERT, VK_INSERT }, { SDL_SCANCODE_HOME, VK_HOME }, { SDL_SCANCODE_PAGEUP, VK_PRIOR },
    { SDL_SCANCODE_DELETE, VK_DELETE }, { SDL_SCANCODE_END, VK_END }, { SDL_SCANCODE_PAGEDOWN, VK_NEXT },
    { SDL_SCANCODE_RIGHT, VK_RIGHT }, { SDL_SCANCODE_LEFT, VK_LEFT }, { SDL_SCANCODE_DOWN, VK_DOWN }, { SDL_SCANCODE_UP, VK_UP },
    { SDL_SCANCODE_NUMLOCKCLEAR, VK_NUMLOCK }, { SDL_SCANCODE_KP_DIVIDE, VK_DIVIDE }, { SDL_SCANCODE_KP_MULTIPLY, VK_MULTIPLY },
    { SDL_SCANCODE_KP_MINUS, VK_SUBTRACT }, { SDL_SCANCODE_KP_PLUS, VK_ADD }, { SDL_SCANCODE_KP_ENTER, VK_RETURN },
    { SDL_SCANCODE_APPLICATION, VK_APPS }, { SDL_SCANCODE_HELP, VK_HELP },
    { SDL_SCANCODE_LCTRL, VK_LCONTROL }, { SDL_SCANCODE_LSHIFT, VK_LSHIFT }, { SDL_SCANCODE_LALT, VK_LMENU },
    { SDL_SCANCODE_RCTRL, VK_RCONTROL }, { SDL_SCANCODE_RSHIFT, VK_RSHIFT }, { SDL_SCANCODE_RALT, VK_RMENU },
    { SDL_SCANCODE_LGUI, VK_LWIN }, { SDL_SCANCODE_RGUI, VK_RWIN },
#ifdef __ANDROID__
    { SDL_SCANCODE_AC_BACK, VK_ESCAPE },    // the system's back button closes menus as Escape does
#endif
};

// Punctuation by its place on a US keyboard.
constexpr std::pair<SDL_Scancode, int> Punctuation[] = {
    { SDL_SCANCODE_MINUS, VK_OEM_MINUS }, { SDL_SCANCODE_EQUALS, VK_OEM_PLUS }, { SDL_SCANCODE_LEFTBRACKET, VK_OEM_4 },
    { SDL_SCANCODE_RIGHTBRACKET, VK_OEM_6 }, { SDL_SCANCODE_BACKSLASH, VK_OEM_5 }, { SDL_SCANCODE_NONUSHASH, VK_OEM_5 },
    { SDL_SCANCODE_SEMICOLON, VK_OEM_1 }, { SDL_SCANCODE_APOSTROPHE, VK_OEM_7 }, { SDL_SCANCODE_GRAVE, VK_OEM_3 },
    { SDL_SCANCODE_COMMA, VK_OEM_COMMA }, { SDL_SCANCODE_PERIOD, VK_OEM_PERIOD }, { SDL_SCANCODE_SLASH, VK_OEM_2 },
    { SDL_SCANCODE_NONUSBACKSLASH, VK_OEM_102 },
};

// The number pad with and without Num Lock.
struct PadKey { SDL_Scancode code; int digit, move; };
constexpr PadKey NumberPad[] = {
    { SDL_SCANCODE_KP_0, VK_NUMPAD0, VK_INSERT }, { SDL_SCANCODE_KP_1, VK_NUMPAD1, VK_END }, { SDL_SCANCODE_KP_2, VK_NUMPAD2, VK_DOWN },
    { SDL_SCANCODE_KP_3, VK_NUMPAD3, VK_NEXT }, { SDL_SCANCODE_KP_4, VK_NUMPAD4, VK_LEFT }, { SDL_SCANCODE_KP_5, VK_NUMPAD5, VK_CLEAR },
    { SDL_SCANCODE_KP_6, VK_NUMPAD6, VK_RIGHT }, { SDL_SCANCODE_KP_7, VK_NUMPAD7, VK_HOME }, { SDL_SCANCODE_KP_8, VK_NUMPAD8, VK_UP },
    { SDL_SCANCODE_KP_9, VK_NUMPAD9, VK_PRIOR }, { SDL_SCANCODE_KP_PERIOD, VK_DECIMAL, VK_DELETE },
};

int MouseButtonKey(Uint8 button)
{
    switch (button)
    {
    case SDL_BUTTON_LEFT: return VK_LBUTTON;
    case SDL_BUTTON_RIGHT: return VK_RBUTTON;
    case SDL_BUTTON_MIDDLE: return VK_MBUTTON;
    case SDL_BUTTON_X1: return VK_XBUTTON1;
    case SDL_BUTTON_X2: return VK_XBUTTON2;
    default: return 0;
    }
}
}

SdlInput::~SdlInput()
{
    for (SDL_Gamepad* pad : m_gamepads)
        if (pad) SDL_CloseGamepad(pad);
}

int SdlInput::KeyCode(const SDL_KeyboardEvent& key)
{
    const SDL_Scancode code = key.scancode;
    // Letters as the user's layout has them, else by their place.
    if (key.key >= SDLK_A && key.key <= SDLK_Z) return 'A' + static_cast<int>(key.key - SDLK_A);
    if (code >= SDL_SCANCODE_1 && code <= SDL_SCANCODE_9) return '1' + (code - SDL_SCANCODE_1);
    if (code == SDL_SCANCODE_0) return '0';
    if (code >= SDL_SCANCODE_F1 && code <= SDL_SCANCODE_F12) return VK_F1 + (code - SDL_SCANCODE_F1);
    if (code >= SDL_SCANCODE_F13 && code <= SDL_SCANCODE_F24) return VK_F13 + (code - SDL_SCANCODE_F13);
    for (const auto& [scancode, result] : Keys)
        if (scancode == code) return result;
    for (const PadKey& pad : NumberPad)
        if (pad.code == code) return (key.mod & SDL_KMOD_NUM) != 0 ? pad.digit : pad.move;
#ifdef _WIN32
    // The layout's own code: text entry gives it back to Windows (UIInteraction).
    if (key.raw)
        if (const UINT result = MapVirtualKeyW(key.raw, MAPVK_VSC_TO_VK_EX); result > 0 && result < 256) return static_cast<int>(result);
#endif
    for (const auto& [scancode, result] : Punctuation)
        if (scancode == code) return result;
    if (code >= SDL_SCANCODE_A && code <= SDL_SCANCODE_Z) return 'A' + (code - SDL_SCANCODE_A);
    return 0;
}

void SdlInput::Press(int key)
{
    if (key <= 0 || key >= 256) return;
    if (!m_down[static_cast<size_t>(key)]) m_pressed[static_cast<size_t>(key)] = true;
    m_down[static_cast<size_t>(key)] = true;
}

void SdlInput::Release(int key)
{
    if (key > 0 && key < 256) m_down[static_cast<size_t>(key)] = false;
}

bool SdlInput::IsKeyDown(int key) const
{
    switch (key)
    {
    case VK_SHIFT: return m_down[VK_LSHIFT] || m_down[VK_RSHIFT];
    case VK_CONTROL: return m_down[VK_LCONTROL] || m_down[VK_RCONTROL];
    case VK_MENU: return m_down[VK_LMENU] || m_down[VK_RMENU];
    default: return key > 0 && key < 256 && m_down[static_cast<size_t>(key)];
    }
}

void SdlInput::SetRawMouse(bool on)
{
    if (on == m_rawMouse) return;
    m_rawMouse = on;
    m_rawX = m_rawY = 0.0;
}

void SdlInput::Handle(const SDL_Event& event)
{
    switch (event.type)
    {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
    {
        const auto scancode = static_cast<size_t>(event.key.scancode);
        if (scancode >= m_heldKey.size()) break;
        if (event.type == SDL_EVENT_KEY_DOWN)
        {
            if (event.key.repeat) break;
            const int key = KeyCode(event.key);
            m_heldKey[scancode] = static_cast<uint8_t>(key);
            Press(key);
        }
        else
        {
            Release(m_heldKey[scancode]);
            m_heldKey[scancode] = 0;
        }
        break;
    }
    case SDL_EVENT_TEXT_INPUT: if (event.text.text) m_text += event.text.text; break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN: Press(MouseButtonKey(event.button.button)); break;
    case SDL_EVENT_MOUSE_BUTTON_UP: Release(MouseButtonKey(event.button.button)); break;
    case SDL_EVENT_MOUSE_MOTION:
        if (m_rawMouse && event.motion.which != SDL_TOUCH_MOUSEID)
        {
            m_rawX += event.motion.xrel;
            m_rawY += event.motion.yrel;
        }
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        m_wheel += event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -event.wheel.y : event.wheel.y;
        break;
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_CANCELED:
        Finger(event.tfinger, static_cast<SDL_EventType>(event.type));
        break;
    case SDL_EVENT_GAMEPAD_ADDED: AddGamepad(event.gdevice.which); break;
    case SDL_EVENT_GAMEPAD_REMOVED: RemoveGamepad(event.gdevice.which); break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        // SDL sends the releases too; a key held on another window must not stay down here.
        m_down.fill(false);
        m_heldKey.fill(0);
        break;
    default: break;
    }
}

void SdlInput::Finger(const SDL_TouchFingerEvent& finger, SDL_EventType type)
{
    auto found = std::find_if(m_contacts.begin(), m_contacts.end(),
        [&](const Contact& contact) { return contact.id == finger.fingerID && !contact.touch.ended; });
    if (found == m_contacts.end())
    {
        if (type != SDL_EVENT_FINGER_DOWN || m_contacts.size() >= NativeInputSnapshot{}.touches.size()) return;
        m_contacts.push_back({ finger.fingerID, {} });
        found = m_contacts.end() - 1;
        found->touch.id = m_nextTouch++;
        found->touch.began = true;
    }
    const bool lifted = type == SDL_EVENT_FINGER_UP || type == SDL_EVENT_FINGER_CANCELED;
    found->touch.x = finger.x;
    found->touch.y = finger.y;
    found->touch.down = !lifted;
    if (lifted) found->touch.ended = true;
}

void SdlInput::AddGamepad(SDL_JoystickID id)
{
    for (SDL_Gamepad* pad : m_gamepads)
        if (pad && SDL_GetGamepadID(pad) == id) return;
    const auto slot = std::find(m_gamepads.begin(), m_gamepads.end(), nullptr);
    if (slot != m_gamepads.end()) *slot = SDL_OpenGamepad(id);
}

void SdlInput::RemoveGamepad(SDL_JoystickID id)
{
    for (SDL_Gamepad*& pad : m_gamepads)
        if (pad && SDL_GetGamepadID(pad) == id)
        {
            SDL_CloseGamepad(pad);
            pad = nullptr;
        }
}

NativeGamepad SdlInput::ReadGamepad(SDL_Gamepad* pad) const
{
    NativeGamepad result;
    if (!pad || !SDL_GamepadConnected(pad)) return result;
    result.connected = true;
    static constexpr std::pair<SDL_GamepadButton, int> Buttons[] = {
        { SDL_GAMEPAD_BUTTON_SOUTH, XINPUT_GAMEPAD_A }, { SDL_GAMEPAD_BUTTON_EAST, XINPUT_GAMEPAD_B },
        { SDL_GAMEPAD_BUTTON_WEST, XINPUT_GAMEPAD_X }, { SDL_GAMEPAD_BUTTON_NORTH, XINPUT_GAMEPAD_Y },
        { SDL_GAMEPAD_BUTTON_BACK, XINPUT_GAMEPAD_BACK }, { SDL_GAMEPAD_BUTTON_START, XINPUT_GAMEPAD_START },
        { SDL_GAMEPAD_BUTTON_LEFT_STICK, XINPUT_GAMEPAD_LEFT_THUMB }, { SDL_GAMEPAD_BUTTON_RIGHT_STICK, XINPUT_GAMEPAD_RIGHT_THUMB },
        { SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, XINPUT_GAMEPAD_LEFT_SHOULDER }, { SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER },
        { SDL_GAMEPAD_BUTTON_DPAD_UP, XINPUT_GAMEPAD_DPAD_UP }, { SDL_GAMEPAD_BUTTON_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_DOWN },
        { SDL_GAMEPAD_BUTTON_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_LEFT }, { SDL_GAMEPAD_BUTTON_DPAD_RIGHT, XINPUT_GAMEPAD_DPAD_RIGHT },
    };
    for (const auto& [button, bit] : Buttons)
        if (SDL_GetGamepadButton(pad, button)) result.buttons = static_cast<uint16_t>(result.buttons | bit);
    // SDL's sticks point down, ours up.
    const auto axis = [pad](SDL_GamepadAxis which) { return static_cast<int>(SDL_GetGamepadAxis(pad, which)); };
    result.leftX = NativeStickValue(axis(SDL_GAMEPAD_AXIS_LEFTX), XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
    result.leftY = NativeStickValue(-axis(SDL_GAMEPAD_AXIS_LEFTY), XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
    result.rightX = NativeStickValue(axis(SDL_GAMEPAD_AXIS_RIGHTX), XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE);
    result.rightY = NativeStickValue(-axis(SDL_GAMEPAD_AXIS_RIGHTY), XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE);
    const auto trigger = [&axis](SDL_GamepadAxis which)
    {
        const float value = static_cast<float>(axis(which)) / 32767.f;
        return value > XINPUT_GAMEPAD_TRIGGER_THRESHOLD / 255.f ? value : 0.f;
    };
    result.leftTrigger = trigger(SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
    result.rightTrigger = trigger(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
    return result;
}

void SdlInput::Fill(NativeInputSnapshot& snapshot, bool focused)
{
    if (focused)
    {
        // A tap or click shorter than a frame is down for one capture: buttons go by the change from up to down.
        for (int key = 1; key < 256; ++key)
        {
            const bool pressed = m_pressed[static_cast<size_t>(key)];
            snapshot.keys[static_cast<size_t>(key)] = static_cast<int16_t>((pressed || IsKeyDown(key) ? 0x8000 : 0) | (pressed ? 1 : 0));
        }
        const auto either = [&](int both, int left, int right)
        {
            if (m_pressed[static_cast<size_t>(left)] || m_pressed[static_cast<size_t>(right)])
                snapshot.keys[static_cast<size_t>(both)] = static_cast<int16_t>(0x8001);
        };
        either(VK_SHIFT, VK_LSHIFT, VK_RSHIFT);
        either(VK_CONTROL, VK_LCONTROL, VK_RCONTROL);
        either(VK_MENU, VK_LMENU, VK_RMENU);
        for (size_t index = 0; index < m_gamepads.size(); ++index)
            snapshot.gamepads[index] = ReadGamepad(m_gamepads[index]);
        snapshot.wheel = m_wheel;
        for (const Contact& contact : m_contacts)
            snapshot.touches[snapshot.touchCount++] = contact.touch;
        snapshot.typedText = m_text;
    }
    m_pressed.fill(false);
    m_wheel = 0.f;
    m_text.clear();
    for (Contact& contact : m_contacts) contact.touch.began = false;
    m_contacts.erase(std::remove_if(m_contacts.begin(), m_contacts.end(),
        [](const Contact& contact) { return contact.touch.ended; }), m_contacts.end());

    // Whole counts; what is left over goes into the next capture.
    snapshot.hasRawMouse = m_rawMouse;
    snapshot.rawMouseX = static_cast<long>(m_rawX);
    snapshot.rawMouseY = static_cast<long>(m_rawY);
    m_rawX -= static_cast<double>(snapshot.rawMouseX);
    m_rawY -= static_cast<double>(snapshot.rawMouseY);
}
}
#endif
