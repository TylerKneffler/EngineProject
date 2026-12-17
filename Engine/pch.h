#pragma once

// This is a C++ precompiled header. Some editor language services inspect C
// sources with workspace-wide settings, so keep all C++/DirectX declarations
// out of a C translation unit even if the header is injected accidentally.
#ifdef __cplusplus

// Windows
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#if defined(ENGINE_VULKAN_ENABLED)
#include <volk.h>
#endif

// DirectX 12
#include <d3d12.h>
#include <d3d11.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>

// DirectX 12 helper (from Microsoft DirectX-Headers or d3dx12.h)
// We include a minimal inline helper below instead of requiring an extra dependency.

// C++ Standard Library
#include <wrl/client.h>  // ComPtr
#include <stdexcept>
#include <string>
#include <functional>
#include <cassert>
#include <cstdint>
#include <array>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <iterator>
#include <map>
#include <numeric>
#include <set>
#include <utility>
#include <vector>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <iostream>
#include <fstream>
#include <sstream>
#include <filesystem>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <future>
#include <mutex>
#include <thread>
#include <variant>

// Math, in nearly every file. Only headers that rarely change belong here: an
// edit to one rebuilds everything.
#include <glm/glm.hpp>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

// Lib links (can also be done in .vcxproj)
#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")

using Microsoft::WRL::ComPtr;

#include "Core/Renderers/GpuFailureHook.h"

// --------------------------------------------------------------------------
// Helpers
// --------------------------------------------------------------------------

inline void ThrowIfFailed(HRESULT hr)
{
    if (FAILED(hr))
    {
        Engine::Renderers::ReportGpuFailure("ThrowIfFailed");
        throw std::runtime_error("HRESULT failed: 0x" +
            std::to_string(static_cast<unsigned long>(hr)));
    }
}

#endif // __cplusplus
