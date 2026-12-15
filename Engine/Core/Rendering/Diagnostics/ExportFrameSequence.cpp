#include "Core/Rendering/Diagnostics/ExportFrameSequence.h"
#include "Core/Rendering/RenderSystem.h"
#include "Core/Rendering/SceneRenderer.h"
#include "Core/Runtime/Game.h"

#include "Core/Scene/Scene.h"

#include <stdexcept>

namespace Engine::Rendering
{
void ExportFrameSequence::PrepareNextFrame()
{
    if (!m_scene.GetClock().IsFixedStep())
        throw std::logic_error(
            "ExportFrameSequence requires a fixed scene time step");

    if (m_preparedFrameCount > 0u)
        AdvanceFixedSteps(1u);
    PrepareCurrentFrame();
}

void ExportFrameSequence::PrepareCurrentFrame()
{
    if (!m_scene.GetClock().IsFixedStep())
        throw std::logic_error(
            "ExportFrameSequence requires a fixed scene time step");
    RenderSystem::For(m_scene).PrepareRenderFrame();
    ++m_preparedFrameCount;
}

void ExportFrameSequence::AdvanceFixedSteps(uint32_t stepCount)
{
    AdvanceFixedSteps(stepCount, {});
}

bool ExportFrameSequence::AdvanceFixedSteps(uint32_t stepCount,
    const std::function<bool(double, double)>& beforeStep)
{
    if (!m_scene.GetClock().IsFixedStep())
        throw std::logic_error(
            "ExportFrameSequence requires a fixed scene time step");
    for (uint32_t step = 0; step < stepCount; ++step)
    {
        const double stepStartTime = m_scene.GetElapsedTime();
        const double stepDuration = m_scene.GetClock().GetFixedStep();
        if (beforeStep && !beforeStep(stepStartTime, stepDuration))
            return false;
        Engine::Runtime::Game* game = m_scene.GetGame();
        if (!game)
            throw std::logic_error("ExportFrameSequence requires a running Game");
        game->UpdateFixedFrame();
        game->ProcessPendingSceneLoad();
    }
    return true;
}
}
