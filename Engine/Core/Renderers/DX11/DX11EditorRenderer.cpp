#include "Core/Rendering/Lod/DetailBudget.h"
#include "pch.h"
#include "Core/Renderers/GraphicsDebugLayer.h"
#include "Core/Renderers/DX11/DX11EditorRenderer.h"
#include "Core/Renderers/DX11/D3D11View.h"
#include "Core/Renderers/GraphicsDeviceName.h"

namespace Engine::Renderers
{
std::string DX11EditorRenderer::GetGraphicsDeviceName() const
{
    if (!m_device) return "unknown";
    Microsoft::WRL::ComPtr<IDXGIDevice> dxgiDevice;
    Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC description{};
    if (FAILED(m_device.As(&dxgiDevice)) ||
        FAILED(dxgiDevice->GetAdapter(&adapter)) ||
        FAILED(adapter->GetDesc(&description))) return "unknown";
    return Details::GraphicsDeviceNameFromWide(description.Description);
}

DX11EditorRenderer::~DX11EditorRenderer()
{
    if (m_context) m_context->ClearState();
}

bool DX11EditorRenderer::Init(void* hwndHandle, uint32_t width, uint32_t height)
{
    try
    {
        HWND hwnd = static_cast<HWND>(hwndHandle);
        DXGI_SWAP_CHAIN_DESC swap{};
        swap.BufferDesc.Width = width;
        swap.BufferDesc.Height = height;
        swap.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        swap.SampleDesc.Count = 1;
        swap.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        swap.BufferCount = 2;
        swap.OutputWindow = hwnd;
        swap.Windowed = TRUE;
        swap.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        Microsoft::WRL::ComPtr<IDXGIFactory5> factory5;
        BOOL tearingSupported = FALSE;
        if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory5))) &&
            SUCCEEDED(factory5->CheckFeatureSupport(
                DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearingSupported,
                sizeof(tearingSupported))) && tearingSupported)
        {
            swap.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
            m_allowTearing = true;
        }

        const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
        D3D_FEATURE_LEVEL selected{};
        UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        if (IsGraphicsDebugLayerEnabled())
            flags |= D3D11_CREATE_DEVICE_DEBUG;
        Microsoft::WRL::ComPtr<IDXGIFactory1> dxgiFactory;
        Microsoft::WRL::ComPtr<IDXGIAdapter1> selectedAdapter;
        Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
        if (!m_graphicsDevice.empty() && m_graphicsDevice != "Auto" &&
            SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&dxgiFactory))))
        {
            for (UINT index = 0; dxgiFactory->EnumAdapters1(index, &adapter) != DXGI_ERROR_NOT_FOUND; ++index)
            {
                DXGI_ADAPTER_DESC1 desc{};
                adapter->GetDesc1(&desc);
                const int nameLength = MultiByteToWideChar(CP_UTF8, 0, m_graphicsDevice.c_str(), -1,
                    nullptr, 0);
                std::wstring name(static_cast<size_t>(nameLength > 0 ? nameLength : 1), L'\0');
                if (nameLength > 0)
                    MultiByteToWideChar(CP_UTF8, 0, m_graphicsDevice.c_str(), -1,
                        name.data(), nameLength);
                if (!name.empty() && name.back() == L'\0') name.pop_back();
                if (!(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) && desc.Description == name)
                { selectedAdapter = adapter; break; }
                adapter.Reset();
            }
            if (!selectedAdapter)
                throw std::runtime_error("Selected graphics device is no longer available: " + m_graphicsDevice);
        }
        const auto createDevice = [&](UINT deviceFlags, const D3D_FEATURE_LEVEL* requestedLevels,
            UINT levelCount) -> HRESULT
        {
            if (selectedAdapter)
                return D3D11CreateDeviceAndSwapChain(selectedAdapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                    deviceFlags, requestedLevels, levelCount, D3D11_SDK_VERSION, &swap, &m_swapChain,
                    &m_device, &selected, &m_context);
            return D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                deviceFlags, requestedLevels, levelCount, D3D11_SDK_VERSION, &swap, &m_swapChain,
                &m_device, &selected, &m_context);
        };
        HRESULT hr = createDevice(flags, levels, ARRAYSIZE(levels));
        if (hr == DXGI_ERROR_SDK_COMPONENT_MISSING)
        {
            flags &= ~D3D11_CREATE_DEVICE_DEBUG;
            hr = createDevice(flags, levels, ARRAYSIZE(levels));
        }
        if (hr == E_INVALIDARG)
            hr = createDevice(flags & ~D3D11_CREATE_DEVICE_DEBUG, levels + 1, 1);
        if (FAILED(hr))
        {
            m_swapChain.Reset(); m_context.Reset(); m_device.Reset();
            swap.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
            swap.Flags = 0;
            m_allowTearing = false;
            hr = createDevice(flags & ~D3D11_CREATE_DEVICE_DEBUG, levels + 1, 1);
        }
        ThrowIfFailed(hr);
        m_swapChainFlags = swap.Flags;
        m_width = width;
        m_height = height;
        CreateRenderTarget();
        m_graphicsProvider = std::make_unique<D3D11GraphicsProvider>(m_device.Get(), m_context.Get());

        for (uint32_t slot = MAX_SRV_SLOTS - 1; slot > 0; --slot)
            m_freeSrvSlots.push_back(slot);

        return true;
    }
    catch (const std::exception& error)
    {
        OutputDebugStringA((std::string("DX11 editor initialization failed: ") + error.what() + "\n").c_str());
        std::ofstream log("editor-startup.log", std::ios::app);
        if (log)
            log << "DirectX11 initialization error: " << error.what() << '\n';
        return false;
    }
}

void DX11EditorRenderer::CreateRenderTarget()
{
    Microsoft::WRL::ComPtr<ID3D11Texture2D> backBuffer;
    ThrowIfFailed(m_swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer)));
    ThrowIfFailed(m_device->CreateRenderTargetView(backBuffer.Get(), nullptr, &m_rtv));
}

void DX11EditorRenderer::Resize(uint32_t width, uint32_t height)
{
    if (!m_swapChain || width == 0 || height == 0 || (width == m_width && height == m_height)) return;
    m_context->OMSetRenderTargets(0, nullptr, nullptr);
    m_rtv.Reset();
    ThrowIfFailed(m_swapChain->ResizeBuffers(0, width, height,
        DXGI_FORMAT_UNKNOWN, m_swapChainFlags));
    m_width = width;
    m_height = height;
    CreateRenderTarget();
    if (m_uiHooks.beginFrame)
        m_dirty = true;
    m_dirty = true;
}

void DX11EditorRenderer::Clear(float r, float g, float b, float a)
{
    const float color[4] = { r, g, b, a };
    m_context->ClearRenderTargetView(m_rtv.Get(), color);
}

void DX11EditorRenderer::RenderIfNeeded(std::function<void()> drawFn)
{
    m_lastQueueSubmissionMilliseconds = 0.0;
    m_lastUiRenderMilliseconds = 0.0;
    m_lastPresentMilliseconds = 0.0;
    m_lastPrepareFrameMilliseconds = 0.0;
    m_lastBeginUiMilliseconds = 0.0;
    m_lastRenderSetupMilliseconds = 0.0;
    if (!m_dirty || !m_rtv) return;
    m_dirty = false;
    const auto setupBegin = std::chrono::steady_clock::now();
    if (m_graphicsProvider)
    {
        auto* factory=m_graphicsProvider->GetContextFactory();
        // The detail budget adapts LODs from these GPU timings.
        factory->SetGpuTimingEnabled(m_gpuTimingEnabled ||
            Engine::Rendering::DetailBudget::Get().Enabled());
        factory->PrepareFrame(0);
    }
    const auto afterPrepareFrame = std::chrono::steady_clock::now();
    ID3D11RenderTargetView* target = m_rtv.Get();
    m_context->OMSetRenderTargets(1, &target, nullptr);
    D3D11_VIEWPORT viewport{ 0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height), 0.0f, 1.0f };
    m_context->RSSetViewports(1, &viewport);
    const auto beforeBeginUi = std::chrono::steady_clock::now();
    if (m_uiHooks.beginFrame) m_uiHooks.beginFrame();
    const auto afterBeginUi = std::chrono::steady_clock::now();
    m_lastPrepareFrameMilliseconds = std::chrono::duration<double, std::milli>(
        afterPrepareFrame - setupBegin).count();
    m_lastRenderSetupMilliseconds = std::chrono::duration<double, std::milli>(
        beforeBeginUi - afterPrepareFrame).count();
    m_lastBeginUiMilliseconds = std::chrono::duration<double, std::milli>(
        afterBeginUi - beforeBeginUi).count();

    if (drawFn) drawFn(); else Clear(0.18f, 0.18f, 0.18f);

    target = m_rtv.Get();
    m_context->OMSetRenderTargets(1, &target, nullptr);
    const auto uiBegin = std::chrono::steady_clock::now();
    if (m_uiHooks.render) m_uiHooks.render(m_context.Get());
    if (m_uiHooks.endFrame) m_uiHooks.endFrame();
    if (m_graphicsProvider)
        m_graphicsProvider->GetContextFactory()->FinalizeFrame();
    if (m_graphicsProvider)
        m_lastQueueSubmissionMilliseconds = m_graphicsProvider->GetContextFactory()
            ->GetFrameTimingTelemetry().cpuSubmissionMilliseconds;
    const auto presentBegin = std::chrono::steady_clock::now();
    m_lastUiRenderMilliseconds = std::chrono::duration<double, std::milli>(
        presentBegin - uiBegin).count();
    ThrowIfFailed(m_swapChain->Present(0,
        m_allowTearing ? DXGI_PRESENT_ALLOW_TEARING : 0));
    D3D11_QUERY_DESC descriptor{};
    descriptor.Query = D3D11_QUERY_EVENT;
    Microsoft::WRL::ComPtr<ID3D11Query> completion;
    ThrowIfFailed(m_device->CreateQuery(&descriptor, &completion));
    m_context->End(completion.Get());
    m_frameCompletionQueries.emplace_back(++m_submittedFrameToken, std::move(completion));
    IsFrameComplete(m_submittedFrameToken);
    m_lastPresentMilliseconds = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - presentBegin).count();
}

std::pair<std::pair<void*, void*>, uint32_t> DX11EditorRenderer::AllocateSrvSlot()
{
    if (m_freeSrvSlots.empty())
        throw std::runtime_error("No available editor view slots");
    uint32_t slot = m_freeSrvSlots.back();
    m_freeSrvSlots.pop_back();
    return { { nullptr, nullptr }, slot };
}

void DX11EditorRenderer::FreeSrvSlot(uint32_t slot)
{
    if (slot == 0 || slot >= MAX_SRV_SLOTS) return;
    if (std::find(m_freeSrvSlots.begin(), m_freeSrvSlots.end(), slot) == m_freeSrvSlots.end())
        m_freeSrvSlots.push_back(slot);
}

std::unique_ptr<IView> DX11EditorRenderer::CreateViewBackend()
{
    return std::make_unique<D3D11View>();
}

void DX11EditorRenderer::WaitIdle()
{
    if (!m_device || !m_context) return;
    D3D11_QUERY_DESC descriptor{};
    descriptor.Query = D3D11_QUERY_EVENT;
    Microsoft::WRL::ComPtr<ID3D11Query> completion;
    ThrowIfFailed(m_device->CreateQuery(&descriptor, &completion));
    m_context->End(completion.Get());
    m_context->Flush();
    HRESULT status;
    while ((status = m_context->GetData(completion.Get(), nullptr, 0, 0)) == S_FALSE)
        SwitchToThread();
    ThrowIfFailed(status);
    m_completedFrameToken = m_submittedFrameToken;
    m_frameCompletionQueries.clear();
}

bool DX11EditorRenderer::IsFrameComplete(uint64_t token)
{
    while (!m_frameCompletionQueries.empty())
    {
        const auto& front = m_frameCompletionQueries.front();
        const HRESULT status = m_context->GetData(front.second.Get(), nullptr, 0,
            D3D11_ASYNC_GETDATA_DONOTFLUSH);
        if (status == S_FALSE) break;
        ThrowIfFailed(status);
        m_completedFrameToken = front.first;
        m_frameCompletionQueries.pop_front();
    }
    return token <= m_completedFrameToken;
}

void DX11EditorRenderer::WaitForFrame(uint64_t token)
{
    if (IsFrameComplete(token)) return;
    // GetData with DONOTFLUSH is only a poll. Submit pending commands once,
    // then wait for the event query already attached to the requested frame.
    m_context->Flush();
    while (!IsFrameComplete(token)) SwitchToThread();
}
}
