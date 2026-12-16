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
    if (m_press.hasPointer)
    {
        auto& renderer = Engine::Rendering::RenderSystem::For(scene);
        renderer.SetUiPointerInput(m_press.pointerX * m_press.viewWidth, m_press.pointerY * m_press.viewHeight,
            static_cast<float>(m_press.viewWidth), static_cast<float>(m_press.viewHeight), true, leftDown);
        input.focused = true;
        renderer.CaptureEmbeddedUiInput(input);
    }
    input.synthetic = true;
    input.focused = true;
    input.keys.fill(0);
    if (!released)
        for (const int key : m_press.keys)
            input.keys[static_cast<size_t>(key)] = static_cast<SHORT>(0x8000 | (m_first ? 1 : 0));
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
        if (m_press.hasPointer) { m_mouse.x = m_press.pointerX; m_mouse.y = m_press.pointerY; }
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
    std::string key;
    for (const char character : name)
        if (character != ' ' && character != '_' && character != '-')
            key += static_cast<char>(std::toupper(static_cast<unsigned char>(character)));
    if (key.size() == 1 && std::isalnum(static_cast<unsigned char>(key[0]))) return key[0];
    if (key.size() >= 2 && key.size() <= 3 && key[0] == 'F' &&
        std::all_of(key.begin() + 1, key.end(), [](unsigned char digit) { return std::isdigit(digit) != 0; }))
    {
        const int number = std::stoi(key.substr(1));
        return number >= 1 && number <= 24 ? VK_F1 + number - 1 : 0;
    }
    static const std::pair<const char*, int> Names[] = {
        { "SPACE", VK_SPACE }, { "ENTER", VK_RETURN }, { "RETURN", VK_RETURN }, { "ESCAPE", VK_ESCAPE },
        { "ESC", VK_ESCAPE }, { "TAB", VK_TAB }, { "BACKSPACE", VK_BACK }, { "DELETE", VK_DELETE },
        { "INSERT", VK_INSERT }, { "HOME", VK_HOME }, { "END", VK_END }, { "PAGEUP", VK_PRIOR },
        { "PAGEDOWN", VK_NEXT }, { "SHIFT", VK_SHIFT }, { "CTRL", VK_CONTROL }, { "CONTROL", VK_CONTROL },
        { "ALT", VK_MENU }, { "UP", VK_UP }, { "DOWN", VK_DOWN }, { "LEFT", VK_LEFT }, { "RIGHT", VK_RIGHT },
        { "UPARROW", VK_UP }, { "DOWNARROW", VK_DOWN }, { "LEFTARROW", VK_LEFT }, { "RIGHTARROW", VK_RIGHT },
        { "MOUSELEFT", VK_LBUTTON }, { "MOUSERIGHT", VK_RBUTTON }, { "MOUSEMIDDLE", VK_MBUTTON }
    };
    for (const auto& [label, code] : Names)
        if (key == label) return code;
    return 0;
}
}
