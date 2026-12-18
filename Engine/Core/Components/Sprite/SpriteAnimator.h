#pragma once

#include "Core/Components/Component.h"
#include "Core/Components/PropertyMacros.h"
#include <deque>
#include <map>
#include <string>
#include <vector>

namespace Engine::Components
{
class SpriteAnimationManager;

// A state machine over the clips of the SpriteAnimationManager on its object. Each state plays one sheet animation;
// transitions move between states when their conditions hold, checked every frame in the order written.
//
// States: "Idle; Run; Jump=JumpUp" (a state is named after its clip, or Name=Clip).
// Transitions, separated by ';' or new lines: "Idle > Run: speed > 0.5", "Any > Hit: hurt", "Hit > Idle: finished",
// "Jump > Fall: vy < 0 & !grounded". A condition is "param op number" (op: > < >= <= == !=), "param" (true or
// above 0; a trigger is used up by the transition it fires) or "!param"; "finished" holds once a clip that plays
// once has ended. "Any" leaves from every state but the target.
// Parameters come from scripts (SetFloat, SetBool, SetTrigger) and, when not set by them, from the object:
// vx, vy, speed (|vx|) from its RigidBody2D, grounded and facing from its CharacterController2D.
class SpriteAnimator : public Engine::Core::Component
{
public:
    SpriteAnimator();

    PROPERTY(Inspector, EditAnywhere, Category = "Sprite Animator")
    std::string states = "Idle";
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite Animator")
    std::string transitions;
    // The state at the start of play; empty: the first state.
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite Animator")
    std::string entryState;

    void Start() override;
    void Update() override;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;

    void SetFloat(const std::string& name, float value) { m_parameters[name] = value; }
    void SetBool(const std::string& name, bool value) { m_parameters[name] = value ? 1.f : 0.f; }
    void SetTrigger(const std::string& name) { m_triggers[name] = true; }
    float GetParameter(const std::string& name) const;
    // Goes to a state now (no transition needed); false when there is none of that name.
    bool GoTo(const std::string& state);

    const std::string& GetState() const { return m_state; }
    std::string DescribeParameters() const;
    const std::deque<std::string>& RecentTransitions() const { return m_recent; }
    // What could not be read in States and Transitions; empty when all was understood.
    const std::vector<std::string>& GetProblems();
    size_t GetTransitionCount() { Parse(); return m_parsedTransitions.size(); }

private:
    struct Condition { std::string parameter; std::string op; float value = 0.f; };
    struct Transition { std::string from, to; std::vector<Condition> conditions; std::string text; };

    void Parse();
    bool Holds(const Transition& transition, SpriteAnimationManager& animation) const;
    void Enter(const std::string& state, SpriteAnimationManager& animation, const std::string& why);
    void ReadObjectParameters();
    std::string ClipOf(const std::string& state) const;

    std::string m_parsedStates, m_parsedTransitionText;
    bool m_parsed = false;
    std::vector<std::pair<std::string, std::string>> m_stateClips;   // state, clip
    std::vector<Transition> m_parsedTransitions;
    std::vector<std::string> m_problems;
    std::map<std::string, float> m_parameters;   // from scripts
    std::map<std::string, float> m_objectParameters;
    std::map<std::string, bool> m_triggers;
    std::string m_state;
    std::deque<std::string> m_recent;
    float m_time = 0.f;
};
}
