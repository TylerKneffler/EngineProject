#include "Scripts/Utilities/LodCycle.h"
#include "Core/Components/Terrain/Volume/VolumeTerrain.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Input/NativeInputSnapshot.h"
#include "Core/Rendering/Lod/ScreenCoverage.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/SceneSerializer.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

LodCycle::LodCycle()
{
    SetTypeName(COMPONENT_TYPE_NAME(LodCycle));
    RegisterField("sweepSeconds", sweepSeconds);
    RegisterField("holdSeconds", holdSeconds);
    RegisterField("cycleObjects", cycleObjects);
    RegisterField("cycleTerrain", cycleTerrain);
    RegisterField("maxLevel", maxLevel);
}

namespace
{
struct LodCycleRegistration
{
    LodCycleRegistration() { Engine::Serialization::RegisterComponentType<LodCycle>("LodCycle"); }
};
LodCycleRegistration g_lodCycleRegistration;
}

void LodCycle::Start()
{
    m_time = 0.0;
    m_paused = false;
    m_printedLevel = -2;
    m_printedPosition = -1.f;
}

void LodCycle::SetPosition(float position)
{
    const float top = float(std::clamp(maxLevel, 1, 3));
    m_time = std::max(0.f, holdSeconds) + std::max(1.f, sweepSeconds) * std::clamp(position, 0.f, top) / top;
}

void LodCycle::Update()
{
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    if (!scene) return;
    const bool pauseDown = (Engine::Core::ReadNativeKeyState('P') & 0x8000) != 0;
    if (pauseDown && !m_pauseKeyDown) m_paused = !m_paused;
    m_pauseKeyDown = pauseDown;
    if (!m_paused) m_time += std::clamp(double(scene->GetDeltaTime()), 0.0, .25);

    // One period: hold at LOD 0, sweep up, hold at the top, sweep down.
    const double sweep = std::max(1.f, sweepSeconds), hold = std::max(0.f, holdSeconds);
    const double period = 2.0 * (sweep + hold);
    const double t = std::fmod(m_time, period);
    double u = 0.0;
    if (t < hold) u = 0.0;
    else if (t < hold + sweep) u = (t - hold) / sweep;
    else if (t < 2.0 * hold + sweep) u = 1.0;
    else u = 1.0 - (t - 2.0 * hold - sweep) / sweep;
    const int top = std::clamp(maxLevel, 1, 3);
    m_position = float(u * top);

    Engine::Rendering::ReviewLodPosition().store(cycleObjects ? m_position : -1.f, std::memory_order_relaxed);
    m_level = cycleTerrain ? std::clamp(int(std::floor(m_position + .5f)), 0, top) : -1;
    Engine::Components::VolumeTerrain::SetReviewLevel(m_level);

    // Log at each terrain level and each quarter step of the position.
    if (m_level != m_printedLevel || std::abs(m_position - m_printedPosition) >= .25f)
    {
        std::printf("[LodCycle] t=%.1fs position %.2f, terrain level %d%s\n",
            m_time, m_position, m_level, m_paused ? " (paused)" : "");
        std::fflush(stdout);
        m_printedLevel = m_level;
        m_printedPosition = m_position;
    }
}

void LodCycle::Restore()
{
    Engine::Rendering::ReviewLodPosition().store(-1.f, std::memory_order_relaxed);
    Engine::Components::VolumeTerrain::SetReviewLevel(-1);
    m_level = -1;
}

void LodCycle::Disabled() { Restore(); }

bool LodCycle::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    bool changed = false;
    changed |= ui.DragFloat("Sweep (s)", &sweepSeconds, .5f, 1.f, 600.f);
    ui.Tooltip("Seconds from LOD 0 to the last level; the way back takes as long.");
    changed |= ui.DragFloat("Hold at ends (s)", &holdSeconds, .25f, 0.f, 60.f);
    changed |= ui.Checkbox("Cycle object LODs", &cycleObjects);
    changed |= ui.Checkbox("Cycle terrain level", &cycleTerrain);
    changed |= ui.SliderInt("Last level", &maxLevel, 1, 3);
    ui.Tooltip("The far end of the scale. Terrain has levels 0..3; objects stop at their own last level (LOD 2 for trees).");
    char line[96];
    std::snprintf(line, sizeof(line), "Now: position %.2f, terrain level %d%s", m_position, m_level, m_paused ? " (paused, P)" : "");
    ui.Label(line);
    return changed;
}
