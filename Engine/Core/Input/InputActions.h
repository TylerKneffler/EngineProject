#pragma once

#include <map>
#include <string>
#include <vector>

namespace Engine::Input
{
// Named actions over keys, mouse, wheel, gamepads and touch, read once per game tick (Scene::GetInputActions).
// Bindings come from the scene setting input.actions, one action per line or ';':
//   Jump = Space | Pad.A
//   MoveX = A- | D+ | Left- | Right+ | Pad.LeftX | Pad.DpadLeft- | Pad.DpadRight+
//   Fire = MouseLeft | Pad.RT
//   Zoom = Mouse.Wheel
//   Tap = Touch
// A binding is a key name (as `play step --keys`), Mouse.Wheel (notches this tick), Touch (a finger down), or a
// controller part: Pad.A B X Y LB RB Back Start LS RS DpadUp DpadDown DpadLeft DpadRight, axes Pad.LeftX LeftY
// RightX RightY (up +), triggers Pad.LT RT. "Pad" is any controller, Pad1..Pad4 one. A trailing - or + makes a
// button count as -1 or +1 (and flips or keeps an axis). The value is the bindings' sum, kept in -1..1 unless the
// wheel is among them; the action is down above 0.5 (by size).
class InputActions
{
public:
    struct State { float value = 0.f; bool down = false, pressed = false, released = false; };

    // The bindings text; parsed again only when it changed.
    void Configure(const std::string& text);
    // Reads the devices for this tick. available: the game has the input (else every action is released).
    void BeginTick(bool available);

    float Value(const std::string& action) const;
    bool IsDown(const std::string& action) const;
    bool WasPressed(const std::string& action) const;
    bool WasReleased(const std::string& action) const;
    bool Has(const std::string& action) const { return m_states.count(action) != 0; }
    // The first finger's position, 0..1 from the top left of the view; false when none is down.
    bool GetTouch(float& x, float& y) const;

    std::vector<std::string> GetActionNames() const;
    std::string DescribeBindings(const std::string& action) const;
    const std::vector<std::string>& GetProblems() const { return m_problems; }
    // Lines "Name = bindings" in the scene setting's form.
    static std::vector<std::pair<std::string, std::string>> SplitActions(const std::string& text);
    static const char* DefaultActions();

private:
    enum class Source { Key, Wheel, Touch, PadButton, PadAxis };
    struct Binding
    {
        Source source = Source::Key;
        int code = 0;          // virtual key, XInput button bit, or axis index
        int pad = -1;          // -1: any controller
        float sign = 1.f;
        bool signed_ = false;  // a trailing - or + was given
        std::string text;
    };
    struct Action { std::string name; std::vector<Binding> bindings; bool unbounded = false; };

    float Read(const Binding& binding) const;

    std::string m_text;
    bool m_configured = false;
    std::vector<Action> m_actions;
    std::map<std::string, State> m_states;
    std::vector<std::string> m_problems;
    bool m_touchDown = false;
    float m_touchX = 0.f, m_touchY = 0.f;
};
}
