#include "Core/Components/Sprite/SpriteAnimator.h"
#include "Core/Components/Physics2D/CharacterController2D.h"
#include "Core/Components/Physics2D/RigidBody2D.h"
#include "Core/Components/Sprite/SpriteAnimationManager.h"
#include "Core/Diagnostics/EngineLog.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Physics2D/Physics2D.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace Engine::Components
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

std::vector<std::string> Split(const std::string& text, const std::string& separators)
{
    std::vector<std::string> parts;
    std::string current;
    for (const char c : text)
    {
        if (separators.find(c) != std::string::npos)
        {
            if (!Trim(current).empty()) parts.push_back(Trim(current));
            current.clear();
        }
        else current += c;
    }
    if (!Trim(current).empty()) parts.push_back(Trim(current));
    return parts;
}

std::string Number(float value)
{
    char text[32];
    std::snprintf(text, sizeof(text), "%g", value);
    return text;
}
}

SpriteAnimator::SpriteAnimator()
{
    SetTypeName(COMPONENT_TYPE_NAME(SpriteAnimator));
    singlecomponent = true;
    RegisterField("states", states);
    RegisterFieldTooltip("states", "The states, each playing a clip of the sprite sheet: 'Idle; Run; Jump=JumpUp' (a state "
        "is named after its clip, or Name=Clip).");
    RegisterField("transitions", transitions);
    RegisterFieldTooltip("transitions", "'From > To: conditions', separated by ';', checked in order every frame. "
        "Conditions joined by '&': 'speed > 0.5', 'grounded', '!grounded', 'hurt' (a trigger), 'finished' (a clip that "
        "plays once ended). 'Any > Hit: hurt' leaves from every state. Built in: vx, vy, speed (RigidBody2D), grounded, "
        "facing (CharacterController2D); scripts set others (SetFloat, SetBool, SetTrigger).");
    RegisterField("entryState", entryState);
    RegisterFieldTooltip("entryState", "The state at the start of play; empty: the first state.");
}

void SpriteAnimator::Parse()
{
    if (m_parsed && m_parsedStates == states && m_parsedTransitionText == transitions) return;
    m_parsed = true;
    m_parsedStates = states;
    m_parsedTransitionText = transitions;
    m_stateClips.clear();
    m_parsedTransitions.clear();
    m_problems.clear();
    for (const std::string& entry : Split(states, ";,\n"))
    {
        const size_t equals = entry.find('=');
        const std::string name = Trim(entry.substr(0, equals));
        const std::string clip = equals == std::string::npos ? name : Trim(entry.substr(equals + 1));
        if (name.empty() || clip.empty()) { m_problems.push_back("state '" + entry + "' needs a name"); continue; }
        m_stateClips.emplace_back(name, clip);
    }
    if (m_stateClips.empty()) m_problems.push_back("no states");
    const auto known = [&](const std::string& state)
    {
        return std::any_of(m_stateClips.begin(), m_stateClips.end(), [&](const auto& entry) { return entry.first == state; });
    };
    static const char* const Operators[] = { ">=", "<=", "==", "!=", ">", "<" };
    for (const std::string& entry : Split(transitions, ";\n"))
    {
        Transition transition;
        transition.text = entry;
        const size_t colon = entry.find(':');
        const std::string route = entry.substr(0, colon);
        const size_t arrow = route.find('>');
        if (arrow == std::string::npos) { m_problems.push_back("'" + entry + "': write From > To: conditions"); continue; }
        transition.from = Trim(route.substr(0, arrow));
        transition.to = Trim(route.substr(arrow + 1));
        if (transition.from != "Any" && !known(transition.from))
        { m_problems.push_back("'" + entry + "': no state '" + transition.from + "'"); continue; }
        if (!known(transition.to)) { m_problems.push_back("'" + entry + "': no state '" + transition.to + "'"); continue; }
        bool understood = true;
        if (colon != std::string::npos)
            for (const std::string& text : Split(entry.substr(colon + 1), "&"))
            {
                Condition condition;
                for (const char* op : Operators)
                    if (const size_t at = text.find(op); at != std::string::npos)
                    {
                        condition.parameter = Trim(text.substr(0, at));
                        condition.op = op;
                        const std::string number = Trim(text.substr(at + std::strlen(op)));
                        char* end = nullptr;
                        condition.value = std::strtof(number.c_str(), &end);
                        if (number.empty() || !end || *end) understood = false;
                        break;
                    }
                if (condition.op.empty())
                {
                    const bool negated = !text.empty() && text[0] == '!';
                    condition.parameter = Trim(negated ? text.substr(1) : text);
                    condition.op = negated ? "not" : "is";
                }
                if (condition.parameter.empty()) understood = false;
                if (!understood) { m_problems.push_back("'" + entry + "': cannot read '" + text + "'"); break; }
                transition.conditions.push_back(condition);
            }
        if (understood) m_parsedTransitions.push_back(std::move(transition));
    }
    if (!m_problems.empty() && Owner)
    {
        std::string all;
        for (const std::string& problem : m_problems) all += (all.empty() ? "" : "; ") + problem;
        Engine::Core::EngineLogOnce(Engine::Core::EngineLogLevel::Warning, "sprite-animator:" + Owner->name + ":" + all,
            "[Sprite] " + Owner->name + ": SpriteAnimator: " + all);
    }
}

const std::vector<std::string>& SpriteAnimator::GetProblems()
{
    Parse();
    return m_problems;
}

std::string SpriteAnimator::ClipOf(const std::string& state) const
{
    for (const auto& [name, clip] : m_stateClips)
        if (name == state) return clip;
    return {};
}

float SpriteAnimator::GetParameter(const std::string& name) const
{
    if (const auto found = m_parameters.find(name); found != m_parameters.end()) return found->second;
    if (const auto found = m_objectParameters.find(name); found != m_objectParameters.end()) return found->second;
    if (const auto found = m_triggers.find(name); found != m_triggers.end()) return found->second ? 1.f : 0.f;
    return 0.f;
}

void SpriteAnimator::ReadObjectParameters()
{
    m_objectParameters.clear();
    if (!Owner) return;
    if (const auto* body = Owner->GetComponent<RigidBody2D>())
    {
        const glm::vec2 velocity = body->GetVelocity();
        m_objectParameters["vx"] = velocity.x;
        m_objectParameters["vy"] = velocity.y;
        m_objectParameters["speed"] = std::abs(velocity.x);
    }
    if (const auto* controller = Owner->GetComponent<CharacterController2D>())
    {
        m_objectParameters["grounded"] = controller->IsGrounded() ? 1.f : 0.f;
        m_objectParameters["facing"] = controller->GetFacing();
    }
}

bool SpriteAnimator::Holds(const Transition& transition, SpriteAnimationManager& animation) const
{
    for (const Condition& condition : transition.conditions)
    {
        if (condition.parameter == "finished")
        {
            if (animation.IsFinished() != (condition.op != "not")) return false;
            continue;
        }
        const float value = GetParameter(condition.parameter);
        bool holds = false;
        if (condition.op == "is") holds = value > 0.f;
        else if (condition.op == "not") holds = !(value > 0.f);
        else if (condition.op == ">") holds = value > condition.value;
        else if (condition.op == "<") holds = value < condition.value;
        else if (condition.op == ">=") holds = value >= condition.value;
        else if (condition.op == "<=") holds = value <= condition.value;
        else if (condition.op == "==") holds = std::abs(value - condition.value) < 1e-5f;
        else if (condition.op == "!=") holds = std::abs(value - condition.value) >= 1e-5f;
        if (!holds) return false;
    }
    return true;
}

void SpriteAnimator::Enter(const std::string& state, SpriteAnimationManager& animation, const std::string& why)
{
    const std::string clip = ClipOf(state);
    if (!animation.Play(clip))
        Engine::Core::EngineLogOnce(Engine::Core::EngineLogLevel::Warning, "sprite-animator-clip:" + Owner->name + ":" + clip,
            "[Sprite] " + Owner->name + ": SpriteAnimator state " + state + " plays '" + clip + "', which its sprite sheet does not have.");
    char time[32];
    std::snprintf(time, sizeof(time), "%.2f s", m_time);
    m_recent.push_back(std::string(time) + ": " + (m_state.empty() ? "(start)" : m_state) + " > " + state +
        (why.empty() ? "" : " (" + why + ")"));
    while (m_recent.size() > 32) m_recent.pop_front();
    m_state = state;
}

bool SpriteAnimator::GoTo(const std::string& state)
{
    Parse();
    auto* animation = Owner ? Owner->GetComponent<SpriteAnimationManager>() : nullptr;
    if (!animation || ClipOf(state).empty()) return false;
    Enter(state, *animation, "GoTo");
    return true;
}

void SpriteAnimator::Start()
{
    m_state.clear();
    m_recent.clear();
    m_triggers.clear();
    m_time = 0.f;
    if (Owner && !Owner->GetComponent<SpriteAnimationManager>())
        Engine::Core::EngineLogOnce(Engine::Core::EngineLogLevel::Warning, "sprite-animator-manager:" + Owner->name,
            "[Sprite] " + Owner->name + ": the SpriteAnimator plays clips through a SpriteAnimationManager on the same object; add one.");
}

void SpriteAnimator::Update()
{
    if (!Owner || !Owner->GetScene()) return;
    auto* animation = Owner->GetComponent<SpriteAnimationManager>();
    if (!animation) return;
    Parse();
    if (m_stateClips.empty()) return;
    m_time += Owner->GetScene()->GetDeltaTime();
    ReadObjectParameters();
    if (m_state.empty())
    {
        const std::string entry = !entryState.empty() && !ClipOf(entryState).empty() ? entryState : m_stateClips.front().first;
        Enter(entry, *animation, "entry");
        return;
    }
    for (const Transition& transition : m_parsedTransitions)
    {
        if (transition.from != m_state && !(transition.from == "Any" && transition.to != m_state)) continue;
        if (!Holds(transition, *animation)) continue;
        // Triggers it read are used up.
        for (const Condition& condition : transition.conditions)
            if (condition.op == "is") m_triggers.erase(condition.parameter);
        Enter(transition.to, *animation, Trim(transition.text.substr(std::min(transition.text.find(':') + 1, transition.text.size()))));
        break;
    }
}

std::string SpriteAnimator::DescribeParameters() const
{
    std::string text;
    std::map<std::string, std::string> all;
    for (const auto& [name, value] : m_objectParameters) all[name] = Number(value);
    for (const auto& [name, value] : m_parameters) all[name] = Number(value);
    for (const auto& [name, set] : m_triggers) if (set) all[name] = "trigger";
    for (const auto& [name, value] : all) text += (text.empty() ? "" : ", ") + name + " " + value;
    return text;
}

bool SpriteAnimator::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    const bool changed = Component::DrawProperties(ui);
    Parse();
    const std::string summary = std::to_string(m_stateClips.size()) + " states, " +
        std::to_string(m_parsedTransitions.size()) + " transitions" + (m_state.empty() ? "" : ", now " + m_state);
    ui.ValueLabel("Read", summary.c_str());
    for (const std::string& problem : m_problems) ui.DisabledLabel(problem.c_str());
    return changed;
}
}
