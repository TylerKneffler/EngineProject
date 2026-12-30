#include "pch.h"
#include "Editor/UI/Base/Editor/BaseUiBackend.h"

#include "Core/Renderers/IEditorRenderer.h"
#include "Core/Startup/LaunchActivation.h"
#include "Editor/Commands/CommandPointer.h"
#include "Editor/Core/Paint/PaintInput.h"
#include "Editor/Core/View/EditorViewportSettings.h"
#include "Editor/Core/View/Views/PreferencesView.h"
#include "Editor/GameBuildManager.h"
#include "Editor/State/EditorState.h"
#include "Editor/UI/Base/Editor/BaseUiAutomation.h"
#include "Editor/UI/Base/Editor/UiWindowInput.h"
#include "Editor/UI/Base/Editor/UiWindows.h"
#include "Core/UI/Kit/Context.h"
#include "Editor/UI/Base/Rendering/UiRenderer.h"
#include "Editor/UI/Shell/EditorShell.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>

#ifndef ENGINE_ROOT_PATH
#define ENGINE_ROOT_PATH "."
#endif

namespace Engine::Editor
{
namespace
{
constexpr auto LayoutSaveDelay = std::chrono::seconds(2);

// The panels of a new project: Hierarchy left, Properties right, the rest below the views.
constexpr const char* DefaultLayout =
    "[Dock][Main]\n"
    "split 1 0 h 0.2 290\n"
    "leaf 2 1\nselected Hierarchy\n"
    "split 3 1 h 0.7 390\n"
    "split 4 3 v 0.7 280\n"
    "leaf 5 4 central\nselected Scene\ntab Game\n"
    "leaf 6 4\nselected Assets\ntab Console\ntab Problems\ntab Terminal\ntab Animation Timeline\n"
    "leaf 7 3\nselected Properties\n";

std::array<std::vector<std::string>, 5> AreaAnchors()
{
    const auto views = [](const std::string& name)
    {
        std::vector<std::string> names{ name };
        for (int slot = 2; slot <= 32; ++slot) names.push_back(name + " " + std::to_string(slot));
        return names;
    };
    std::vector<std::string> documents = views("Scene");
    for (std::string& name : views("Game")) documents.push_back(std::move(name));
    return { std::vector<std::string>{}, documents, { "Hierarchy", "Assets" }, { "Properties" }, { "Console", "Problems", "Terminal" } };
}

// Where a command uses the mouse (Commands/CommandPointer.h).
void DrawCommandPointer(const CommandPointer& pointer)
{
    constexpr float Radius = 5.f, RingRadius = 18.f, TrailWidth = 2.f;
    const auto now = CommandPointer::Clock::now();
    const float opacity = pointer.Opacity(now);
    if (opacity <= 0.f) return;
    const auto color = [opacity](float red, float green, float blue, float alpha)
    { return Gui::ColorConvertFloat4ToU32({ red, green, blue, alpha * opacity }); };
    GuiDrawList* draw = Gui::GetForegroundDrawList();
    const auto& trail = pointer.Trail();
    for (size_t index = 1; index < trail.size(); ++index)
        draw->AddLine({ trail[index - 1].x, trail[index - 1].y }, { trail[index].x, trail[index].y }, color(1.f, .15f, .15f, .6f), TrailWidth);
    if (const float ring = pointer.Ring(now); ring < 1.f)
        draw->AddCircle({ pointer.Pressed().x, pointer.Pressed().y }, Radius + (RingRadius - Radius) * ring, color(1.f, .15f, .15f, 1.f - ring), 0, 2.f);
    const GuiVec2 center{ pointer.Position().x, pointer.Position().y };
    const float radius = pointer.IsDown() ? Radius - 1.f : Radius;
    // The light edge keeps it visible on red and dark pictures.
    draw->AddCircleFilled(center, radius + 1.5f, color(1.f, 1.f, 1.f, .85f));
    draw->AddCircleFilled(center, radius, pointer.IsDown() ? color(.75f, 0.f, 0.f, 1.f) : color(1.f, .1f, .1f, 1.f));
}
}

BaseUiBackend::BaseUiBackend() = default;
BaseUiBackend::~BaseUiBackend() { Shutdown(); }

bool BaseUiBackend::Initialize(void* nativeWindow, ::Engine::Renderers::IEditorRenderer& renderer)
{
    Shutdown();
    std::string error;
    m_drawing = CreateUiRenderer(renderer, error);
    m_fonts = std::make_unique<UiKit::FontAtlas>();
    if (m_drawing && !m_fonts->LoadSystemFonts()) error = "No font could be read from the Windows font folder.";
    if (!error.empty() || !m_drawing)
    {
        std::fprintf(stderr, "[UI] %s\n", error.c_str());
        OutputDebugStringA(("[UI] " + error + "\n").c_str());
        Shutdown();
        return false;
    }
    m_window = nativeWindow;
    m_renderer = &renderer;
    m_ui = std::make_unique<UiKit::Context>(*m_fonts);
    m_ui->defaultLayout = DefaultLayout;
    m_ui->themeFolder = (std::filesystem::u8path(ENGINE_ROOT_PATH) / "Engine/Editor/UI/Base/Themes").lexically_normal().u8string();
    m_ui->areaAnchors = AreaAnchors();
    m_automation = std::make_unique<BaseUiAutomation>(*m_ui, nativeWindow);
    m_input = std::make_unique<UiWindowInput>(*m_ui, *m_automation, static_cast<HWND>(nativeWindow));
    Gui::SetBackend(m_ui.get());
    // Nothing of a hidden editor may show.
    if (!::Engine::Core::IsHiddenLaunch())
        m_windows = std::make_unique<UiWindows>(static_cast<HWND>(nativeWindow), *m_drawing,
            [this](HWND from, UINT message, WPARAM wParam, LPARAM lParam) -> LRESULT
            {
                m_input->SetSource(from);
                LRESULT result = 0;
                if (message >= WM_POINTERUPDATE && message <= WM_POINTERLEAVE) ReadMessage(message, wParam, lParam);
                else result = SendMessageW(static_cast<HWND>(m_window), message, wParam, lParam);
                m_input->SetSource(nullptr);
                return result;
            });

    // Opt-in performance audits keep their panel layout out of the user session.
    const char* given = std::getenv("ENGINE_EDITOR_PROFILE_LAYOUT");
    m_layoutFile = given && *given ? given : ".local/editor/ui_layout.txt";
    std::ifstream file(std::filesystem::u8path(m_layoutFile), std::ios::binary);
    m_ui->LoadLayout({ std::istreambuf_iterator<char>(file), {} });
    if (::Engine::Core::IsHiddenLaunch()) m_layoutFile.clear();     // the user's layout, read and never written
    m_ui->saveSettings = [this] { SaveLayoutFile(); };
    PanelHost::RegisterToolbarSettings();
    EditorViewportSettings::RegisterSettingsHandler();
    m_lastFrame = Clock::now();
    return true;
}

void BaseUiBackend::Shutdown()
{
    m_shell.reset();
    if (m_ui)
    {
        if (m_layoutChanged) SaveLayoutFile();
        Gui::SetBackend(nullptr);
    }
    if (m_drawing && m_renderer) m_renderer->WaitIdle();
    m_windows.reset();
    m_input.reset();
    m_automation.reset();
    m_ui.reset();
    m_drawing.reset();
    m_fonts.reset();
    m_renderer = nullptr;
    m_window = nullptr;
    m_scale = 0.f;
    m_layoutChanged = m_failedLayout = false;
}

void BaseUiBackend::SaveLayoutFile()
{
    m_layoutChanged = false;
    if (m_layoutFile.empty() || !m_ui) return;
    namespace fs = std::filesystem;
    const fs::path target = fs::u8path(m_layoutFile);
    fs::path written = target;
    written += ".new";
    std::error_code failure;
    if (target.has_parent_path()) fs::create_directories(target.parent_path(), failure);
    bool saved = false;
    {
        std::ofstream file(written, std::ios::binary | std::ios::trunc);
        file << m_ui->SaveLayout();
        file.flush();
        saved = static_cast<bool>(file);
    }
    failure.clear();
    if (saved) fs::rename(written, target, failure);
    if ((!saved || failure) && !std::exchange(m_failedLayout, true))
        std::fprintf(stderr, "[UI] Could not write the layout to %s.\n", m_layoutFile.c_str());
}

bool BaseUiBackend::HandleMessage(void*, uint32_t message, uintptr_t wParam, intptr_t lParam)
{ return ReadMessage(message, wParam, lParam); }

bool BaseUiBackend::ReadMessage(uint32_t message, uintptr_t wParam, intptr_t lParam)
{
    if (message == WM_POINTERDOWN || message == WM_POINTERUPDATE)
    {
        POINTER_PEN_INFO pen{};
        if (GetPointerPenInfo(GET_POINTERID_WPARAM(wParam), &pen))
            Paint::penPressure.store(std::clamp(static_cast<float>(pen.pressure) / 1024.f, 0.f, 1.f));
    }
    else if (message == WM_POINTERUP || message == WM_POINTERLEAVE || message == WM_CAPTURECHANGED)
        Paint::penPressure.store(1.f);
    return m_input && m_input->HandleMessage(message, static_cast<WPARAM>(wParam), static_cast<LPARAM>(lParam));
}

void BaseUiBackend::ClearFocus()
{
    if (m_ui) m_ui->ClearFocus();
}

void BaseUiBackend::BeginFrame()
{
    if (!m_ui) return;
    if (const float scale = std::clamp(m_input->Scale() * m_userScale, .5f, 6.f); scale != m_scale)
    {
        // Also when the window moves to a screen with another scale.
        m_scale = scale;
        m_ui->SetScale(scale);
    }
    m_automation->BeforeFrame();
    const auto window = static_cast<HWND>(m_window);
    RECT client{};
    if (GetClientRect(window, &client) && client.right > 0 && client.bottom > 0)
        m_size = { static_cast<float>(client.right), static_cast<float>(client.bottom) };
    const auto now = Clock::now();
    UiKit::Context::Frame frame;
    frame.size = m_size;
    if (m_windows && !IsIconic(window)) m_windows->DescribeScreens(frame);
    frame.deltaTime = std::chrono::duration<float>(now - m_lastFrame).count();
    frame.nativeWindow = m_window;
    m_lastFrame = now;
    if (m_windows && IsIconic(window)) { frame.windowsLeave = m_windowsLeft; frame.screens = m_screens; frame.scales = m_scales; }
    m_windowsLeft = frame.windowsLeave;
    m_screens = frame.screens;
    m_scales = frame.scales;
    m_ui->BeginFrame(frame);
}

void BaseUiBackend::DrawEditor(EditorState& state, PlayState playState, GameBuildManager* buildManager)
{
    if (!m_ui) return;
    if (!m_shell) m_shell = std::make_unique<EditorShell>(&state);
    m_shell->SetGameBuildManager(buildManager);
    m_shell->Draw(playState);
    if (const auto* preferences = state.GetPreferences()) m_userScale = preferences->GetSettings().editorUiScale;
    DrawCommandPointer(state.GetCommandPointer());
    state.TrackSceneChanges(playState == PlayState::Stopped || playState == PlayState::BuildFailed,
        Gui::IsAnyItemActive() || state.IsSceneEditInProgress());
}

IUiAutomation* BaseUiBackend::GetAutomation() { return m_automation.get(); }

bool BaseUiBackend::NeedsContinuousRendering() const
{
    return m_ui && (m_ui->NeedsFrame() || m_automation->NeedsFrame());
}

void BaseUiBackend::Render(void* commandBuffer)
{
    if (!m_ui) return;
    m_ui->EndFrame();
    m_automation->FrameEnded();
    m_drawing->Render(m_ui->DrawLists(), *m_fonts, UiKit::ToVec(m_ui->GetMainViewport()->Size), commandBuffer);
}

void BaseUiBackend::FramePresented()
{
    if (!m_ui || !m_windows || IsIconic(static_cast<HWND>(m_window))) return;
    try
    {
        m_windows->Present(m_ui->Surfaces(), *m_fonts, UiKit::ToColor(Gui::ColorConvertFloat4ToU32(m_ui->GetStyleColor(GuiCol_BorderShadow))));
        m_automation->FindWindows([this](UiKit::Id surface) -> void* { return m_windows->Find(surface); });
    }
    catch (const std::exception& failure)
    {
        std::fprintf(stderr, "[UI] Panels stay in the main window now: %s\n", failure.what());
        OutputDebugStringA((std::string("[UI] Panels stay in the main window now: ") + failure.what() + "\n").c_str());
        m_windows.reset();
        m_windowsLeft = false;
    }
}

void BaseUiBackend::EndFrame()
{
    if (!m_ui) return;
    m_input->UpdateCursor();
    if (m_ui->ConsumeLayoutDirty())
    {
        m_layoutChanged = true;
        m_layoutChangeTime = Clock::now();
    }
    if (m_layoutChanged && Clock::now() - m_layoutChangeTime > LayoutSaveDelay) SaveLayoutFile();
}
}
