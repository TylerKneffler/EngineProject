#pragma once

#include "Editor/UI/IEditorUiBackend.h"
#include <chrono>
#include "Core/UI/Kit/Types.h"
#include <string>

namespace Engine::UiKit { class Context; class FontAtlas; }

namespace Engine::Editor
{
class BaseUiAutomation;
class EditorShell;
class IUiRenderer;
class UiWindowInput;
class UiWindows;

// The Base UI: the editor on the engine's UI toolkit (Core/UI/Kit). Panels that leave the main window get windows of their own.
class BaseUiBackend final : public IEditorUiBackend
{
public:
    BaseUiBackend();
    ~BaseUiBackend() override;

    const char* Name() const override { return "Base"; }
    bool Initialize(void* nativeWindow, ::Engine::Renderers::IEditorRenderer& renderer) override;
    void Shutdown() override;
    bool HandleMessage(void* nativeWindow, uint32_t message, uintptr_t wParam, intptr_t lParam) override;
    void Resize(uint32_t, uint32_t) override {}
    void ClearFocus() override;
    void BeginFrame() override;
    bool NeedsContinuousRendering() const override;
    IUiAutomation* GetAutomation() override;
    void Render(void* commandBuffer) override;
    void EndFrame() override;
    void FramePresented() override;
    void DrawEditor(EditorState& state, PlayState playState, GameBuildManager* buildManager) override;

private:
    using Clock = std::chrono::steady_clock;
    void SaveLayoutFile();
    bool ReadMessage(uint32_t message, uintptr_t wParam, intptr_t lParam);

    void* m_window = nullptr;
    ::Engine::Renderers::IEditorRenderer* m_renderer = nullptr;
    std::unique_ptr<UiKit::FontAtlas> m_fonts;
    std::unique_ptr<UiKit::Context> m_ui;
    std::unique_ptr<IUiRenderer> m_drawing;
    std::unique_ptr<BaseUiAutomation> m_automation;
    std::unique_ptr<UiWindowInput> m_input;
    bool m_windowsLeft = false;             // for frames while it is minimized
    std::vector<UiKit::Rect> m_screens;
    std::vector<float> m_scales;
    std::unique_ptr<UiWindows> m_windows;   // null: everything stays in the main window
    UiKit::Vec2 m_size{ 1.f, 1.f };         // of the main window's client area, while it is not minimized
    std::unique_ptr<EditorShell> m_shell;
    std::string m_layoutFile;               // empty: the layout is not written
    bool m_layoutChanged = false, m_failedLayout = false;
    Clock::time_point m_layoutChangeTime{}, m_lastFrame{};
    float m_scale = 0.f, m_userScale = 1.f;     // in all, and the project setting's part
};
}
