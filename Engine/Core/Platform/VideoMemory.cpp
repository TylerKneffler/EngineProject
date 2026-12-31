#include "Core/Platform/VideoMemory.h"

#ifdef _WIN32
#include "Core/Renderers/D3D.h"
#endif

namespace Engine::Core
{
#ifdef _WIN32
// Of the high-performance adapter, the one the renderers pick. Windows counts
// what D3D and Vulkan allocate alike.
VideoMemory QueryVideoMemory()
{
    static Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter = [] {
        Microsoft::WRL::ComPtr<IDXGIAdapter3> result;
        Microsoft::WRL::ComPtr<IDXGIFactory6> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return result;
        for (UINT index = 0; ; ++index)
        {
            Microsoft::WRL::ComPtr<IDXGIAdapter1> candidate;
            if (factory->EnumAdapterByGpuPreference(index, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                IID_PPV_ARGS(&candidate)) == DXGI_ERROR_NOT_FOUND) break;
            DXGI_ADAPTER_DESC1 description{};
            candidate->GetDesc1(&description);
            if (description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
            candidate.As(&result);
            break;
        }
        return result;
    }();
    VideoMemory memory;
    DXGI_QUERY_VIDEO_MEMORY_INFO info{};
    if (adapter && SUCCEEDED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info)))
        memory = { info.Budget, info.CurrentUsage };
    return memory;
}
#else
VideoMemory QueryVideoMemory() { return {}; }
#endif
}
