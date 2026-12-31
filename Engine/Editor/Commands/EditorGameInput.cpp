#include "pch.h"
#include "Editor/Commands/EditorGameInput.h"

#include "Core/Input/NativeInputSnapshot.h"
#include "Core/Rendering/RenderSystem.h"
#include "Core/Rendering/SceneRenderer.h"
#include "Core/Scene/Scene.h"

#include <algorithm>
#include <cctype>

namespace Engine::Editor
{
void EditorGameInput::Start(Press press)
{
    m_press = std::move(press);
    m_remaining = std::max(1u, m_press.ticks) + 1u;     // the last one releases
    m_first = true;
    m_mouse = {};
    m_mouseUsed = false;
}

std::optional<EditorGameInput::Mouse> EditorGameInput::TakeMouse()
{
    if (!m_mouseUsed) return std::nullopt;
    const Mouse mouse = m_mouse;
    m_mouse.pressed = m_mouseUsed = false;
    return mouse;
}

void EditorGameInput::Apply(Engine::Scene::Scene& scene, Engine::Core::NativeInputSnapshot& input)
{
    if (!IsActive()) return;
    const bool released = m_remaining == 1;
    if (!m_forced)
    {
        m_forced = true;
        m_previousEnabled = scene.IsGameplayInputEnabled();
    }
    scene.SetGameplayInputEnabled(true);
    const bool leftDown = !released && std::find(m_press.keys.begin(), m_press.keys.end(), VK_LBUTTON) != m_press.keys.end();
    float pointerX = m_press.pointerX, pointerY = m_press.pointerY;
    if (m_press.hasPointer && m_press.hasPointerTo)
    {
        // The first tick is at the start, the last held tick and the release tick at the end.
        const unsigned held = std::max(1u, m_press.ticks);
        const unsigned done = held + 1u - m_remaining;
        const float share = held > 1u ? std::min(1.f, static_cast<float>(done) / static_cast<float>(held - 1u)) : 1.f;
        pointerX += (m_press.pointerToX - pointerX) * share;
        pointerY += (m_press.pointerToY - pointerY) * share;
    }
    if (m_press.hasPointer)
    {
        auto& renderer = Engine::Rendering::RenderSystem::For(scene);
        renderer.SetUiPointerInput(pointerX * m_press.viewWidth, pointerY * m_press.viewHeight,
            static_cast<float>(m_press.viewWidth), static_cast<float>(m_press.viewHeight), true, leftDown);
        input.focused = true;
        renderer.CaptureEmbeddedUiInput(input);
    }
    input.synthetic = true;
    input.focused = true;
    input.keys.fill(0);
    if (!released)
        for (const int key : m_press.keys)
            input.keys[static_cast<size_t>(key)] = static_cast<int16_t>(0x8000 | (m_first ? 1 : 0));
    input.gamepads = {};
    if (m_press.hasPad && !released) input.gamepads[0] = m_press.pad;
    input.wheel = m_first ? m_press.wheel : 0.f;
    input.touchCount = 0;
    if (m_press.hasTouch)
    {
        Engine::Core::NativeTouch touch;
        touch.id = 1;
        touch.x = m_press.touchX;
        touch.y = m_press.touchY;
        touch.down = !released;
        touch.began = m_first;
        touch.ended = released;
        input.touches[0] = touch;
        input.touchCount = 1;
    }
    input.hasRawMouse = true;
    input.rawMouseX = released ? 0 : m_press.mouseX;
    input.rawMouseY = released ? 0 : m_press.mouseY;
    const bool hasButton = std::any_of(m_press.keys.begin(), m_press.keys.end(),
        [](int key) { return key == VK_LBUTTON || key == VK_RBUTTON || key == VK_MBUTTON; });
    if (hasButton || m_press.hasPointer || m_press.mouseX || m_press.mouseY)
    {
        m_mouseUsed = true;
        m_mouse.down = hasButton && !released;
        m_mouse.pressed |= hasButton && m_first;
        if (m_press.hasPointer) { m_mouse.x = pointerX; m_mouse.y = pointerY; }
        else if (m_press.viewWidth && m_press.viewHeight)
        {
            m_mouse.x = std::clamp(m_mouse.x + static_cast<float>(input.rawMouseX) / m_press.viewWidth, 0.f, 1.f);
            m_mouse.y = std::clamp(m_mouse.y + static_cast<float>(input.rawMouseY) / m_press.viewHeight, 0.f, 1.f);
        }
    }
    m_first = false;
    --m_remaining;
}

void EditorGameInput::Settle(Engine::Scene::Scene& scene)
{
    if (IsActive() || !m_forced) return;
    m_forced = false;
    scene.SetGameplayInputEnabled(m_previousEnabled);
}

int FindVirtualKey(const std::string& name)
{
    return Engine::Core::FindVirtualKeyByName(name);
}
}
