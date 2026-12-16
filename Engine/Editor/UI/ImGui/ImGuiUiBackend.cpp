#include <cstdlib>
#include <cstdio>
#include "pch.h"
#include "Editor/UI/ImGui/ImGuiUiBackend.h"
#include "Editor/Core/View/EditorViewportSettings.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "imgui_impl_win32.h"
#include "Core/Startup/LaunchActivation.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_dx12.h"
#if defined(ENGINE_VULKAN_ENABLED)
#include "imgui_impl_vulkan.h"
#endif
#include "Core/Renderers/IEditorRenderer.h"
#include "Core/Renderers/DX11/DX11EditorRenderer.h"
#include "Core/Renderers/DX12/DX12EditorRenderer.h"
#include "Editor/UI/ImGui/Automation/ImGuiUiAutomation.h"
#include "Editor/UI/ImGui/EditorUI.h"
#include "Editor/UI/ImGui/ImGuiCommandPointer.h"
#include "Editor/Input/EditorKeyBindings.h"
#include "Editor/State/EditorState.h"
#include "Editor/Core/Paint/PaintInput.h"
#include "Editor/GameBuildManager.h"
#if defined(ENGINE_VULKAN_ENABLED)
#include "Core/Renderers/Vulkan/VulkanEditorRenderer.h"
#include "Core/Renderers/Vulkan/VulkanQueueMutex.h"
#endif

extern LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace Engine::Editor
{
namespace
{
void ConfigureEditorFonts()
{
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();

    ImFontConfig textConfig{};
    textConfig.OversampleH = 2;
    textConfig.OversampleV = 2;
    textConfig.RasterizerDensity = 1.1f;
    const std::filesystem::path textFont("C:/Windows/Fonts/segoeui.ttf");
    if (std::filesystem::exists(textFont))
        io.FontDefault = io.Fonts->AddFontFromFileTTF(
            textFont.string().c_str(), 16.f, &textConfig);
    if (!io.FontDefault)
        io.FontDefault = io.Fonts->AddFontDefault();

    // Imported MMD bone names are UTF-8, but Segoe UI lacks Japanese glyphs.
    // Merge a system Japanese font into the same atlas used by every editor panel.
    for (const std::filesystem::path japaneseFont : {
        std::filesystem::path("C:/Windows/Fonts/YuGothR.ttc"),
        std::filesystem::path("C:/Windows/Fonts/msgothic.ttc") })
    {
        if (!std::filesystem::exists(japaneseFont)) continue;
        ImFontConfig japaneseConfig{};
        japaneseConfig.MergeMode = true;
        japaneseConfig.OversampleH = 1;
        japaneseConfig.OversampleV = 1;
        if (io.Fonts->AddFontFromFileTTF(japaneseFont.string().c_str(),
            16.f, &japaneseConfig, io.Fonts->GetGlyphRangesJapanese()))
            break;
    }

    const std::filesystem::path iconFont("C:/Windows/Fonts/segmdl2.ttf");
    if (std::filesystem::exists(iconFont))
    {
        static constexpr ImWchar iconRanges[] = { 0xE700, 0xF8FF, 0 };
        ImFontConfig iconConfig{};
        iconConfig.MergeMode = true;
        iconConfig.PixelSnapH = true;
        iconConfig.GlyphMinAdvanceX = 16.f;
        io.Fonts->AddFontFromFileTTF(iconFont.string().c_str(), 16.f,
            &iconConfig, iconRanges);
    }
}

#if defined(ENGINE_VULKAN_ENABLED)
PFN_vkVoidFunction LoadVulkanFunction(const char* name, void* instance)
{
    return vkGetInstanceProcAddr(reinterpret_cast<VkInstance>(instance), name);
}

int CreateImGuiWin32VulkanSurface(ImGuiViewport* viewport, ImU64 instance,
    const void* allocator, ImU64* outSurface)
{
    VkWin32SurfaceCreateInfoKHR createInfo{ VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR };
    createInfo.hwnd = static_cast<HWND>(viewport->PlatformHandleRaw);
    createInfo.hinstance = GetModuleHandle(nullptr);
    return static_cast<int>(vkCreateWin32SurfaceKHR(
        reinterpret_cast<VkInstance>(instance), &createInfo,
        static_cast<const VkAllocationCallbacks*>(allocator),
        reinterpret_cast<VkSurfaceKHR*>(outSurface)));
}
#endif
}

ImGuiUiBackend::ImGuiUiBackend() = default;

ImGuiUiBackend::~ImGuiUiBackend()
{
    Shutdown();
}

bool ImGuiUiBackend::Initialize(void* nativeWindow, ::Engine::Renderers::IEditorRenderer& renderer)
{
    Shutdown();
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    // Opt-in performance audits keep their panel layout out of the user session.
    if(const char* path=std::getenv("ENGINE_EDITOR_PROFILE_LAYOUT"))
    {
        static const std::string profileLayout(path);
        ImGui::GetIO().IniFilename=profileLayout.c_str();
    }
    ImGuiPanelHost::RegisterToolbarSettings();
    EditorViewportSettings::RegisterSettingsHandler();
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    if (Engine::Core::IsHiddenLaunch())
    {
        // The user's layout, read once and never written; no windows of its own.
        if (const char* layout = ImGui::GetIO().IniFilename) ImGui::LoadIniSettingsFromDisk(layout);
        ImGui::GetIO().IniFilename = nullptr;
    }
    else ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
    ConfigureEditorFonts();

    HWND window = static_cast<HWND>(nativeWindow);
    if (!ImGui_ImplWin32_Init(window))
    {
        Shutdown();
        return false;
    }
    // Background launches: floating panel windows (restored from the saved
    // layout) appear without focus while another app is in the foreground.
    if (::Engine::Core::IsBackgroundLaunch())
    {
        static void (*showWindow)(ImGuiViewport*) = nullptr;
        static void (*setWindowFocus)(ImGuiViewport*) = nullptr;
        ImGuiPlatformIO& platform = ImGui::GetPlatformIO();
        showWindow = platform.Platform_ShowWindow;
        setWindowFocus = platform.Platform_SetWindowFocus;
        // ImGui focusing a window calls SetForegroundWindow on its viewport;
        // skip that while the user is in another app.
        platform.Platform_SetWindowFocus = [](ImGuiViewport* viewport)
        {
            if (!::Engine::Core::IsAnotherProcessInForeground() && setWindowFocus)
                setWindowFocus(viewport);
        };
        platform.Platform_ShowWindow = [](ImGuiViewport* viewport)
        {
            if (::Engine::Core::IsAnotherProcessInForeground())
                ::Engine::Core::ShowStartupWindow(
                    static_cast<HWND>(viewport->PlatformHandleRaw
                        ? viewport->PlatformHandleRaw : viewport->PlatformHandle));
            else if (showWindow)
                showWindow(viewport);
        };
    }

    if (auto* dx11 = dynamic_cast<::Engine::Renderers::DX11EditorRenderer*>(&renderer))
    {
        if (!ImGui_ImplDX11_Init(dx11->GetDevice(), dx11->GetDeviceContext()))
        {
            Shutdown();
            return false;
        }
        m_graphicsApi = GraphicsApi::DirectX11;
    }
    else if (auto* dx12 = dynamic_cast<::Engine::Renderers::DX12EditorRenderer*>(&renderer))
    {
        ImGui_ImplDX12_InitInfo info{};
        info.Device = dx12->GetDevice();
        info.CommandQueue = dx12->GetCommandQueue();
        info.NumFramesInFlight = static_cast<int>(::Engine::Renderers::DX12EditorRenderer::FRAME_COUNT);
        info.RTVFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
        info.DSVFormat = DXGI_FORMAT_UNKNOWN;
        info.SrvDescriptorHeap = dx12->GetUiDescriptorHeap();
        info.SrvDescriptorAllocFn = [](ImGui_ImplDX12_InitInfo* initInfo,
            D3D12_CPU_DESCRIPTOR_HANDLE* cpu, D3D12_GPU_DESCRIPTOR_HANDLE* gpu)
        {
            *cpu = initInfo->SrvDescriptorHeap->GetCPUDescriptorHandleForHeapStart();
            *gpu = initInfo->SrvDescriptorHeap->GetGPUDescriptorHandleForHeapStart();
        };
        info.SrvDescriptorFreeFn = [](ImGui_ImplDX12_InitInfo*,
            D3D12_CPU_DESCRIPTOR_HANDLE, D3D12_GPU_DESCRIPTOR_HANDLE) {};
        if (!ImGui_ImplDX12_Init(&info))
        {
            Shutdown();
            return false;
        }
        m_graphicsApi = GraphicsApi::DirectX12;
    }
#if defined(ENGINE_VULKAN_ENABLED)
    else if (auto* vulkan = dynamic_cast<::Engine::Renderers::VulkanEditorRenderer*>(&renderer))
    {
        auto& core = vulkan->GetRenderCore();
        ImGui::GetPlatformIO().Platform_CreateVkSurface = CreateImGuiWin32VulkanSurface;
        if (!ImGui_ImplVulkan_LoadFunctions(VK_API_VERSION_1_1, LoadVulkanFunction,
            reinterpret_cast<void*>(core.GetInstance())))
        {
            Shutdown();
            return false;
        }
        ImGui_ImplVulkan_InitInfo info{};
        info.ApiVersion = VK_API_VERSION_1_1;
        info.Instance = core.GetInstance();
        info.PhysicalDevice = core.GetPhysicalDevice();
        info.Device = core.GetDevice();
        info.QueueFamily = core.GetQueueFamily();
        info.Queue = core.GetQueue();
        info.DescriptorPoolSize = 1024;
        info.MinImageCount = core.GetMinImageCount();
        info.ImageCount = core.GetImageCount();
        info.PipelineInfoMain.RenderPass = core.GetMainRenderPass();
        info.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
        if (!ImGui_ImplVulkan_Init(&info))
        {
            Shutdown();
            return false;
        }
        renderer.SetUiTextureHooks({
            [](void* sampler, void* imageView, uint32_t layout) -> void*
            {
                VkDescriptorSet descriptor = ImGui_ImplVulkan_AddTexture(
                    reinterpret_cast<VkSampler>(sampler),
                    reinterpret_cast<VkImageView>(imageView),
                    static_cast<VkImageLayout>(layout));
                return reinterpret_cast<void*>(descriptor);
            },
            [](void* texture)
            {
                ImGui_ImplVulkan_RemoveTexture(reinterpret_cast<VkDescriptorSet>(texture));
            }
        });
        m_graphicsApi = GraphicsApi::Vulkan;
    }
#endif
    else
    {
        Shutdown();
        return false;
    }

    m_renderer = &renderer;
    m_automation = std::make_unique<ImGuiUiAutomation>();
    m_initialized = true;
    return true;
}

void ImGuiUiBackend::Shutdown()
{
    m_presentation.reset();
    m_automation.reset();
    if (ImGui::GetCurrentContext())
    {
        if (m_graphicsApi == GraphicsApi::DirectX11 && ImGui::GetIO().BackendRendererUserData)
            ImGui_ImplDX11_Shutdown();
        else if (m_graphicsApi == GraphicsApi::DirectX12 && ImGui::GetIO().BackendRendererUserData)
            ImGui_ImplDX12_Shutdown();
#if defined(ENGINE_VULKAN_ENABLED)
        else if (m_graphicsApi == GraphicsApi::Vulkan && ImGui::GetIO().BackendRendererUserData)
            ImGui_ImplVulkan_Shutdown();
#endif
        if (ImGui::GetIO().BackendPlatformUserData)
            ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
    }
    m_graphicsApi = GraphicsApi::None;
    m_renderer = nullptr;
    m_editorState = nullptr;
    m_buildManager = nullptr;
    m_initialized = false;
}

void ImGuiUiBackend::DrawEditor(EditorState& state, PlayState playState,
    GameBuildManager* buildManager)
{
    m_editorState = &state;
    m_buildManager = buildManager;
    if (!m_presentation)
        m_presentation = std::make_unique<EditorUI>(&state);
    state.ResetSceneEditInProgress();
    EditorKeyBindings& keybinds = EditorKeyBindings::Get();
    const bool historyAvailable = playState == PlayState::Stopped ||
        playState == PlayState::BuildFailed;
    if (historyAvailable && keybinds.Pressed(EditorCommand::Undo)) state.Undo();
    if (historyAvailable && keybinds.Pressed(EditorCommand::Redo)) state.Redo();
    if (historyAvailable && keybinds.Pressed(EditorCommand::SaveScene)) state.SaveScene();
    if (historyAvailable && keybinds.Pressed(EditorCommand::SaveAll)) state.SaveAll();
    if (keybinds.Pressed(EditorCommand::Preferences)) state.SetShowPreferences(true);
    if (keybinds.Pressed(EditorCommand::ImportAsset)) state.ImportAsset();
    if (historyAvailable && keybinds.Pressed(EditorCommand::BakeLighting)) state.BakeLighting();
    if (historyAvailable && keybinds.Pressed(EditorCommand::ClearBakedLighting)) state.ClearBakedLighting();
    if (buildManager)
    {
        if (historyAvailable && keybinds.Pressed(EditorCommand::Build))
            buildManager->StartBuild(PostBuildAction::Nothing);
        if (historyAvailable && keybinds.Pressed(EditorCommand::BuildAndPlay))
            buildManager->StartBuild(PostBuildAction::PlayInEditor);
        if (historyAvailable && keybinds.Pressed(EditorCommand::BuildStandalone))
            buildManager->StartBuild(PostBuildAction::LaunchStandalone);
    }
    if (state.IsAnimationEditorFocused())
    {
        if (keybinds.Pressed(EditorCommand::Stop))
            state.StopAnimationPlayback();
        else if (keybinds.Pressed(EditorCommand::PlayPause))
            state.ToggleAnimationPlayback();
    }
    else if (buildManager)
    {
        if (keybinds.Pressed(EditorCommand::Stop) &&
            (playState == PlayState::Playing || playState == PlayState::Paused))
            buildManager->Stop();
        else if (keybinds.Pressed(EditorCommand::PlayPause))
        {
            if (playState == PlayState::Stopped || playState == PlayState::BuildFailed)
                buildManager->PlayInEditor();
            else if (playState == PlayState::Playing) buildManager->Pause();
            else if (playState == PlayState::Paused) buildManager->Resume();
        }
    }
    m_presentation->SetGameBuildManager(buildManager);
    m_presentation->Render(playState);
    DrawCommandPointer(state.GetCommandPointer());
    state.TrackSceneChanges(
        playState == PlayState::Stopped || playState == PlayState::BuildFailed,
        ImGui::IsAnyItemActive() || state.IsSceneEditInProgress());
}

bool ImGuiUiBackend::HandleMessage(void* nativeWindow, uint32_t message,
    uintptr_t wParam, intptr_t lParam)
{
    if (message == WM_POINTERDOWN || message == WM_POINTERUPDATE)
    {
        POINTER_PEN_INFO pen{};
        if (GetPointerPenInfo(GET_POINTERID_WPARAM(wParam), &pen))
            Paint::penPressure.store(std::clamp(pen.pressure / 1024.f,
                0.f, 1.f));
    }
    else if (message == WM_POINTERUP || message == WM_POINTERLEAVE ||
        message == WM_CAPTURECHANGED)
        Paint::penPressure.store(1.f);
    return m_initialized && ::ImGui_ImplWin32_WndProcHandler(
        static_cast<HWND>(nativeWindow), message,
        static_cast<WPARAM>(wParam), static_cast<LPARAM>(lParam)) != 0;
}

void ImGuiUiBackend::Resize(uint32_t, uint32_t) {}

void ImGuiUiBackend::ClearFocus()
{
    if (!m_initialized || !ImGui::GetCurrentContext())
        return;
    ImGui::ClearActiveID();
    ImGui::SetWindowFocus(nullptr);
}

void ImGuiUiBackend::BeginFrame()
{
    if (!m_initialized) return;
    if (m_graphicsApi == GraphicsApi::DirectX11) ImGui_ImplDX11_NewFrame();
    else if (m_graphicsApi == GraphicsApi::DirectX12) ImGui_ImplDX12_NewFrame();
#if defined(ENGINE_VULKAN_ENABLED)
    else if (m_graphicsApi == GraphicsApi::Vulkan) ImGui_ImplVulkan_NewFrame();
#endif
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    // ImGui outlines items sharing an ID in red with an error box at the mouse; its recoverable
    // errors already go to stdout (ImGuiDebugLogFlags_OutputToTTY). The conflict goes there too,
    // once, with the window the mouse is over, to find the code.
    const ImGuiContext& context = *ImGui::GetCurrentContext();
    if (context.DebugDrawIdConflictsId && context.DebugDrawIdConflictsId != m_loggedIdConflict)
    {
        m_loggedIdConflict = context.DebugDrawIdConflictsId;
        std::printf("[ImGui] %d items share ID 0x%08X (window \"%s\")\n", context.HoveredIdPreviousFrameItemCount,
            context.DebugDrawIdConflictsId, context.HoveredWindow ? context.HoveredWindow->Name : "");
        std::fflush(stdout);
    }
}

IUiAutomation* ImGuiUiBackend::GetAutomation() { return m_automation.get(); }

bool ImGuiUiBackend::NeedsContinuousRendering() const
{
    if (!m_initialized || !ImGui::GetCurrentContext())
        return false;

    // Secondary ImGui platform windows use ImGui's Win32 window procedure,
    // rather than Engine::Core::Window::WndProc. Input delivered to a detached
    // editor window therefore does not pass through the main window's
    // MessageRequestsRedraw hook. Request a frame while those queued events
    // are waiting so they are consumed by NewFrame instead of leaving the
    // detached window looking frozen.
    if (m_automation && m_automation->NeedsFrame()) return true;
    if (!ImGui::GetCurrentContext()->InputEventsQueue.empty())
        return true;
    if (ImGui::IsAnyItemActive() || ImGui::IsAnyMouseDown())
        return true;

    // Held viewport-navigation keys need updates between Win32 key-repeat
    // messages, otherwise camera motion becomes visibly stepped.
    for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; ++key)
        if (ImGui::IsKeyDown(static_cast<ImGuiKey>(key)))
            return true;
    return false;
}

void ImGuiUiBackend::Render(void* commandBuffer)
{
    if (!m_initialized) return;
    ImGui::Render();
    RenderDrawData(ImGui::GetDrawData(), commandBuffer);
}

void ImGuiUiBackend::RenderDrawData(::ImDrawData* drawData, void* commandBuffer)
{
    if (!m_initialized || !drawData) return;
    if (m_graphicsApi == GraphicsApi::DirectX11)
        ImGui_ImplDX11_RenderDrawData(drawData);
    else if (m_graphicsApi == GraphicsApi::DirectX12)
    {
        auto* dx12 = static_cast<::Engine::Renderers::DX12EditorRenderer*>(m_renderer);
        ID3D12DescriptorHeap* const uiHeap = dx12->GetUiDescriptorHeap();
        if (!uiHeap) return;
        ID3D12DescriptorHeap* heaps[] = { uiHeap };
        auto* commands = static_cast<ID3D12GraphicsCommandList*>(commandBuffer);
        if (!commands) return;
        commands->SetDescriptorHeaps(1, heaps);

        // DX12 ImGui rendering requires every ImTextureID to reference a
        // descriptor in the currently-bound heap. Some editor panels pass
        // backend-native texture handles from non-ImGui paths, which can be
        // non-descriptor pointers in DX12 and trigger SDK-layer exceptions.
        // Clamp unsupported IDs to the UI heap start so the frame stays valid.
        const auto heapStart = uiHeap->GetGPUDescriptorHandleForHeapStart();
        const auto heapDesc = uiHeap->GetDesc();
        const UINT descriptorSize = dx12->GetDevice()
            ->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        const uint64_t first = static_cast<uint64_t>(heapStart.ptr);
        const uint64_t span = static_cast<uint64_t>(descriptorSize) *
            static_cast<uint64_t>(heapDesc.NumDescriptors);
        const uint64_t end = first + span;
        const ImTextureID fallback = static_cast<ImTextureID>(first);

        for (int listIndex = 0; listIndex < drawData->CmdListsCount; ++listIndex)
        {
            ImDrawList* drawList = const_cast<ImDrawList*>(drawData->CmdLists[listIndex]);
            for (int cmdIndex = 0; cmdIndex < drawList->CmdBuffer.Size; ++cmdIndex)
            {
                ImDrawCmd& cmd = drawList->CmdBuffer[cmdIndex];
                const ImTextureID texId = cmd.TexRef._TexData
                    ? cmd.TexRef._TexData->TexID
                    : cmd.TexRef._TexID;
                const uint64_t texture = static_cast<uint64_t>(texId);
                const bool inRange = texture >= first && texture < end;
                const bool aligned = descriptorSize != 0 &&
                    ((texture - first) % descriptorSize) == 0;
                if (!inRange || !aligned)
                {
                    cmd.TexRef._TexData = nullptr;
                    cmd.TexRef._TexID = fallback;
                }
            }
        }

        ImGui_ImplDX12_RenderDrawData(drawData, commands);
    }
#if defined(ENGINE_VULKAN_ENABLED)
    else if (m_graphicsApi == GraphicsApi::Vulkan)
    {
        // ImGui uploads its font atlas (new glyphs, e.g. after a resize) with its own
        // vkQueueSubmit and vkQueueWaitIdle on the engine's queue. Vulkan queues need external
        // synchronization and engine threads submit uploads to the same queue: do the uploads
        // here under the queue mutex, so RenderDrawData finds every texture ready.
        if (drawData->Textures)
            for (ImTextureData* texture : *drawData->Textures)
                if (texture->Status != ImTextureStatus_OK)
                {
                    std::lock_guard queueLock(::Engine::Renderers::VulkanQueueMutex());
                    ImGui_ImplVulkan_UpdateTexture(texture);
                }
        ImGui_ImplVulkan_RenderDrawData(drawData,
            reinterpret_cast<VkCommandBuffer>(commandBuffer));
    }
#endif
}

void ImGuiUiBackend::EndFrame()
{
    if (!m_initialized) return;
    if (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable)
    {
        ImGui::UpdatePlatformWindows();
#if defined(ENGINE_VULKAN_ENABLED)
        // Floating panel windows submit and present on the engine's queue (see RenderDrawData).
        if (m_graphicsApi == GraphicsApi::Vulkan)
        {
            std::lock_guard queueLock(::Engine::Renderers::VulkanQueueMutex());
            ImGui::RenderPlatformWindowsDefault();
            return;
        }
#endif
        ImGui::RenderPlatformWindowsDefault();
    }
}

std::unique_ptr<IEditorUiBackend> CreateEditorUiBackend()
{
    return std::make_unique<ImGuiUiBackend>();
}
}
