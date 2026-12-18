#include "Core/Input/InputActions.h"
#include "Core/Diagnostics/EngineLog.h"
#include "Core/Input/NativeInputSnapshot.h"

#include <Xinput.h>
#include <algorithm>
#include <cctype>
#include <cmath>

namespace Engine::Input
{
namespace
{
std::string Trim(const std::string& text)
{
    const size_t first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const size_t last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

std::string Upper(std::string text)
{
    for (char& c : text) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return text;
}

struct PadPart { const char* name; bool axis; int code; };
const PadPart PadParts[] = {
    { "A", false, XINPUT_GAMEPAD_A }, { "B", false, XINPUT_GAMEPAD_B }, { "X", false, XINPUT_GAMEPAD_X },
    { "Y", false, XINPUT_GAMEPAD_Y }, { "LB", false, XINPUT_GAMEPAD_LEFT_SHOULDER },
    { "RB", false, XINPUT_GAMEPAD_RIGHT_SHOULDER }, { "BACK", false, XINPUT_GAMEPAD_BACK },
    { "START", false, XINPUT_GAMEPAD_START }, { "LS", false, XINPUT_GAMEPAD_LEFT_THUMB },
    { "RS", false, XINPUT_GAMEPAD_RIGHT_THUMB }, { "DPADUP", false, XINPUT_GAMEPAD_DPAD_UP },
    { "DPADDOWN", false, XINPUT_GAMEPAD_DPAD_DOWN }, { "DPADLEFT", false, XINPUT_GAMEPAD_DPAD_LEFT },
    { "DPADRIGHT", false, XINPUT_GAMEPAD_DPAD_RIGHT },
    { "LEFTX", true, 0 }, { "LEFTY", true, 1 }, { "RIGHTX", true, 2 }, { "RIGHTY", true, 3 },
    { "LT", true, 4 }, { "RT", true, 5 } };

float Axis(const Engine::Core::NativeGamepad& pad, int axis)
{
    switch (axis)
    {
    case 0: return pad.leftX;
    case 1: return pad.leftY;
    case 2: return pad.rightX;
    case 3: return pad.rightY;
    case 4: return pad.leftTrigger;
    case 5: return pad.rightTrigger;
    default: return 0.f;
    }
}
}

const char* InputActions::DefaultActions()
{
    return "MoveX = A- | D+ | Left- | Right+ | Pad.LeftX | Pad.DpadLeft- | Pad.DpadRight+\n"
           "MoveY = S- | W+ | Down- | Up+ | Pad.LeftY | Pad.DpadDown- | Pad.DpadUp+\n"
           "Jump = Space | Pad.A\n"
           "Fire = MouseLeft | Pad.RT | Pad.X\n"
           "Zoom = Mouse.Wheel\n"
           "Tap = Touch";
}

std::vector<std::pair<std::string, std::string>> InputActions::SplitActions(const std::string& text)
{
    std::vector<std::pair<std::string, std::string>> actions;
    std::string line;
    const auto take = [&]()
    {
        const std::string entry = Trim(line);
        line.clear();
        if (entry.empty()) return;
        const size_t equals = entry.find('=');
        actions.emplace_back(Trim(entry.substr(0, equals)), equals == std::string::npos ? std::string() : Trim(entry.substr(equals + 1)));
    };
    for (const char c : text)
    {
        if (c == '\n' || c == ';') take();
        else line += c;
    }
    take();
    return actions;
}

void InputActions::Configure(const std::string& text)
{
    if (m_configured && text == m_text) return;
    m_configured = true;
    m_text = text;
    m_actions.clear();
    m_problems.clear();
    for (const auto& [name, bindings] : SplitActions(text))
    {
        if (name.empty()) { m_problems.push_back("an action without a name: '= " + bindings + "'"); continue; }
        Action action;
        action.name = name;
        std::string part;
        const auto add = [&](std::string entry)
        {
            entry = Trim(entry);
            if (entry.empty()) return;
            Binding binding;
            binding.text = entry;
            if (entry.size() > 1 && (entry.back() == '-' || entry.back() == '+'))
            {
                binding.sign = entry.back() == '-' ? -1.f : 1.f;
                binding.signed_ = true;
                entry = Trim(entry.substr(0, entry.size() - 1));
            }
            const std::string upper = Upper(entry);
            if (upper == "MOUSE.WHEEL" || upper == "WHEEL") { binding.source = Source::Wheel; action.unbounded = true; }
            else if (upper == "TOUCH") binding.source = Source::Touch;
            else if (upper.rfind("PAD", 0) == 0 && upper.find('.') != std::string::npos)
            {
                const size_t dot = upper.find('.');
                const std::string which = upper.substr(3, dot - 3);
                if (!which.empty())
                {
                    if (which.size() != 1 || which[0] < '1' || which[0] > '4')
                    { m_problems.push_back(name + ": '" + binding.text + "': controllers are Pad (any) or Pad1..Pad4"); return; }
                    binding.pad = which[0] - '1';
                }
                const std::string control = upper.substr(dot + 1);
                const auto found = std::find_if(std::begin(PadParts), std::end(PadParts),
                    [&](const PadPart& padPart) { return control == padPart.name; });
                if (found == std::end(PadParts))
                { m_problems.push_back(name + ": '" + binding.text + "': no controller part '" + control + "'"); return; }
                binding.source = found->axis ? Source::PadAxis : Source::PadButton;
                binding.code = found->code;
            }
            else
            {
                binding.source = Source::Key;
                binding.code = Engine::Core::FindVirtualKeyByName(entry);
                if (!binding.code) { m_problems.push_back(name + ": '" + binding.text + "': no key of that name"); return; }
            }
            action.bindings.push_back(binding);
        };
        for (const char c : bindings)
        {
            if (c == '|' || c == ',') { add(part); part.clear(); }
            else part += c;
        }
        add(part);
        if (action.bindings.empty()) m_problems.push_back(name + ": no bindings");
        m_actions.push_back(std::move(action));
    }
    for (auto it = m_states.begin(); it != m_states.end();)
        it = std::none_of(m_actions.begin(), m_actions.end(), [&](const Action& action) { return action.name == it->first; })
            ? m_states.erase(it) : std::next(it);
    if (!m_problems.empty())
    {
        std::string all;
        for (const std::string& problem : m_problems) all += (all.empty() ? "" : "; ") + problem;
        Engine::Core::EngineLogOnce(Engine::Core::EngineLogLevel::Warning, "input-actions:" + all,
            "[Input] scene setting input.actions: " + all);
    }
}

float InputActions::Read(const Binding& binding) const
{
    const auto* snapshot = Engine::Core::CurrentNativeInputSnapshot();
    switch (binding.source)
    {
    case Source::Key:
        return (Engine::Core::ReadNativeKeyState(binding.code) & 0x8000) != 0 ? binding.sign : 0.f;
    case Source::Wheel:
        return snapshot ? snapshot->wheel * binding.sign : 0.f;
    case Source::Touch:
        return m_touchDown ? binding.sign : 0.f;
    case Source::PadButton:
    case Source::PadAxis:
    {
        float best = 0.f;
        for (int index = 0; index < 4; ++index)
        {
            if (binding.pad >= 0 && binding.pad != index) continue;
            const Engine::Core::NativeGamepad pad = Engine::Core::ReadNativeGamepad(index);
            if (!pad.connected) continue;
            const float value = binding.source == Source::PadButton
                ? ((pad.buttons & binding.code) != 0 ? binding.sign : 0.f)
                : Axis(pad, binding.code) * binding.sign;
            if (std::abs(value) > std::abs(best)) best = value;
        }
        return best;
    }
    }
    return 0.f;
}

void InputActions::BeginTick(bool available)
{
    m_touchDown = false;
    if (available)
        if (const auto* snapshot = Engine::Core::CurrentNativeInputSnapshot())
            for (uint32_t index = 0; index < snapshot->touchCount; ++index)
            {
                const auto& touch = snapshot->touches[index];
                if (!touch.down && !touch.began) continue;
                m_touchDown = true;
                m_touchX = touch.x;
                m_touchY = touch.y;
                break;
            }
    for (const Action& action : m_actions)
    {
        State& state = m_states[action.name];
        float value = 0.f;
        if (available)
            for (const Binding& binding : action.bindings) value += Read(binding);
        if (!action.unbounded) value = std::clamp(value, -1.f, 1.f);
        const bool down = std::abs(value) > 0.5f;
        state.pressed = down && !state.down;
        state.released = !down && state.down;
        state.down = down;
        state.value = value;
    }
}

float InputActions::Value(const std::string& action) const
{
    const auto found = m_states.find(action);
    return found != m_states.end() ? found->second.value : 0.f;
}

bool InputActions::IsDown(const std::string& action) const
{
    const auto found = m_states.find(action);
    return found != m_states.end() && found->second.down;
}

bool InputActions::WasPressed(const std::string& action) const
{
    const auto found = m_states.find(action);
    return found != m_states.end() && found->second.pressed;
}

bool InputActions::WasReleased(const std::string& action) const
{
    const auto found = m_states.find(action);
    return found != m_states.end() && found->second.released;
}

bool InputActions::GetTouch(float& x, float& y) const
{
    if (!m_touchDown) return false;
    x = m_touchX;
    y = m_touchY;
    return true;
}

std::vector<std::string> InputActions::GetActionNames() const
{
    std::vector<std::string> names;
    for (const Action& action : m_actions) names.push_back(action.name);
    return names;
}

std::string InputActions::DescribeBindings(const std::string& name) const
{
    for (const Action& action : m_actions)
        if (action.name == name)
        {
            std::string text;
            for (const Binding& binding : action.bindings) text += (text.empty() ? "" : " | ") + binding.text;
            return text;
        }
    return {};
}
}
