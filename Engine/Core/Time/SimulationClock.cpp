#include "pch.h"
#include "SimulationClock.h"

#include <cstdlib>

namespace Engine::Time
{
void SimulationClock::Reset()
{
    m_deltaSeconds = 0.f;
    m_elapsedSeconds = 0.0;
    m_frameIndex = 0;
}

void SimulationClock::SetFixedStep(double seconds)
{
    if (!std::isfinite(seconds) || seconds <= 0.0)
        throw std::invalid_argument("A fixed simulation step must be finite and positive");
    m_fixedDeltaSeconds = seconds;
    m_fixedStep = true;
}

void SimulationClock::UseVariableStep()
{
    m_fixedStep = false;
}

float SimulationClock::Advance(double variableDeltaSeconds)
{
    double delta = m_fixedStep
        ? m_fixedDeltaSeconds
        : std::max(0.0, std::isfinite(variableDeltaSeconds)
            ? variableDeltaSeconds : 0.0);
    // Diagnostics: ENGINE_FREEZE_TIME=<seconds> stops simulation time there (a zero step after
    // it; frames still count), so everything driven by time (traffic, animation, particles,
    // wind, clouds, water) holds still for flicker checks on a still camera.
    static const double freezeAt = [] { const char* v = std::getenv("ENGINE_FREEZE_TIME"); return v && *v ? std::atof(v) : -1.0; }();
    if (freezeAt >= 0.0 && m_elapsedSeconds + delta >= freezeAt)
    {
        ++m_frameIndex;
        m_elapsedSeconds = std::max(m_elapsedSeconds, freezeAt);
        m_deltaSeconds = 0.f;
        return m_deltaSeconds;
    }
    ++m_frameIndex;
    // Derive fixed time from the integer frame index so long exports do not
    // accumulate a different rounding error based on frame history.
    m_elapsedSeconds = m_fixedStep
        ? static_cast<double>(m_frameIndex) * m_fixedDeltaSeconds
        : m_elapsedSeconds + delta;
    m_deltaSeconds = static_cast<float>(delta);
    return m_deltaSeconds;
}
}
