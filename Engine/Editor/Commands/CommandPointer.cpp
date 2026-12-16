#include "Editor/Commands/CommandPointer.h"

#include <algorithm>

namespace Engine::Editor
{
namespace
{
constexpr float HoldSeconds = 1.f, FadeSeconds = .5f, RingSeconds = .4f;
constexpr size_t MaximumTrail = 512;

float Seconds(CommandPointer::Clock::time_point from, CommandPointer::Clock::time_point to)
{ return std::chrono::duration<float>(to - from).count(); }
}

void CommandPointer::Update(Point position, bool down, Clock::time_point now)
{
    if (down && !m_down)
    {
        m_pressed = position;
        m_pressTime = now;
        m_everPressed = true;
        m_trail.assign(1, position);
    }
    else if (m_down && (position.x != m_position.x || position.y != m_position.y))
    {
        if (m_trail.size() >= MaximumTrail) m_trail.erase(m_trail.begin());
        m_trail.push_back(position);
    }
    m_position = position;
    m_down = down;
    m_lastUse = now;
    m_used = true;
}

void CommandPointer::Click(Point position, Clock::time_point now)
{
    Update(position, false, now);
    Update(position, true, now);
    Update(position, false, now);
}

float CommandPointer::Opacity(Clock::time_point now) const
{
    if (!m_used) return 0.f;
    return std::clamp(1.f - (Seconds(m_lastUse, now) - HoldSeconds) / FadeSeconds, 0.f, 1.f);
}

float CommandPointer::Ring(Clock::time_point now) const
{
    return m_everPressed ? std::clamp(Seconds(m_pressTime, now) / RingSeconds, 0.f, 1.f) : 1.f;
}
}
