#pragma once

#include "Core/Renderers/GraphicsDeviceName.h"

#include <dxgi1_6.h>
#include <wrl/client.h>

#include <stdexcept>
#include <string>

namespace Engine::Renderers::Details
{
// The adapter named in the project's graphics device setting. "Auto" takes the
// fastest one, as DX12 does: the default adapter is the one the display hangs
// on, often an integrated GPU. Null when Windows cannot rank them: the caller
// then creates the default device.
inline Microsoft::WRL::ComPtr<IDXGIAdapter1> ChooseDX11Adapter(const std::string& graphicsDevice)
{
    const bool automatic = graphicsDevice.empty() || graphicsDevice == "Auto";
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    Microsoft::WRL::ComPtr<IDXGIFactory6> ranked;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return nullptr;
    if (automatic && FAILED(factory.As(&ranked))) return nullptr;
    for (UINT index = 0;; ++index)
    {
        Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
        const HRESULT found = automatic
            ? ranked->EnumAdapterByGpuPreference(index, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter))
            : factory->EnumAdapters1(index, &adapter);
        if (FAILED(found)) break;
        DXGI_ADAPTER_DESC1 description{};
        if (FAILED(adapter->GetDesc1(&description)) || (description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) continue;
        if (automatic || GraphicsDeviceNameFromWide(description.Description) == graphicsDevice) return adapter;
    }
    if (!automatic) throw std::runtime_error("Selected graphics device is no longer available: " + graphicsDevice);
    return nullptr;
}
}
