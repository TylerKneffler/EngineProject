#pragma once

// DirectX, for its renderers and what reads the graphics cards through DXGI.
#include "Core/Platform/WinApi.h"
#include <d3d12.h>
#include <d3d11.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>
#include <wrl/client.h>  // ComPtr

#include <stdexcept>
#include <string>

#include "Core/Renderers/GpuFailureHook.h"

using Microsoft::WRL::ComPtr;

inline void ThrowIfFailed(HRESULT hr)
{
    if (FAILED(hr))
    {
        Engine::Renderers::ReportGpuFailure("ThrowIfFailed");
        throw std::runtime_error("HRESULT failed: 0x" +
            std::to_string(static_cast<unsigned long>(hr)));
    }
}
