#pragma once
#if defined(ENGINE_WEBGPU_ENABLED)
#include <webgpu/webgpu_cpp.h>
#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Engine::Renderers
{
// One resource a shader declares, read from its WGSL text.
struct WebGPUBinding
{
    enum class Kind : uint8_t { Texture, TextureArray, Sampler, PointSampler, Storage, WritableStorage, Uniform };
    uint32_t group = 0, binding = 0;
    Kind kind = Kind::Texture;
    // Sampled with a filtering sampler somewhere; otherwise only read by textureLoad,
    // and then depth and 32-bit float textures fit too.
    bool filtered = false;
    wgpu::ShaderStage stages = wgpu::ShaderStage::None;
};
std::vector<WebGPUBinding> ParseWebGPUBindings(std::string_view wgsl, wgpu::ShaderStage stage);
// The scene's shader reads up to 24 textures and 18 vertex values. For a GPU that allows fewer, leaves
// out the rarest: light cookies and profiles count as white, vertex values past the limit as zero.
std::string FitWebGPUShader(std::string_view wgsl, wgpu::ShaderStage stage, uint32_t textures, uint32_t attributes);

// The layout of one bind group, shared by every pipeline that declares the same resources.
struct WebGPUGroupLayout
{
    wgpu::BindGroupLayout layout;
    std::vector<WebGPUBinding> bindings;
    uint64_t identity = 0;
};

// A shader text and what is made from it, shared by every pipeline that uses it.
struct WebGPUProgram
{
    std::string text;
    std::vector<WebGPUBinding> bindings;
    uint64_t identity = 0;
    wgpu::ShaderModule module;   // made when first drawn with
    ~WebGPUProgram();
};

// The GPU device and what all WebGPU objects of a renderer share. In a browser its objects are
// made, used and let go of on the page's thread alone (Core/Platform/WindowThread.h).
class WebGPUDevice
{
public:
    // Throws std::runtime_error when there is no usable GPU.
    void Init(void* window);
    ~WebGPUDevice();

    wgpu::Instance instance;
    wgpu::Surface surface;
    wgpu::Adapter adapter;
    wgpu::Device device;
    wgpu::Queue queue;
    std::string adapterName;
    wgpu::TextureFormat surfaceFormat = wgpu::TextureFormat::BGRA8Unorm;
    wgpu::TextureFormat depthFormat = wgpu::TextureFormat::Depth24PlusStencil8;
    static constexpr wgpu::TextureFormat SceneFormat = wgpu::TextureFormat::RGBA16Float;
    bool blockCompression = false, filterFloat32 = false, surfaceCopy = false;
    std::vector<wgpu::PresentMode> presentModes;
    // What a shader may use; WebGPU promises 16 of each.
    uint32_t textureLimit = 16, attributeLimit = 16;

    // Group 0: the material's textures and buffers. Group 1: buffers that change with
    // each draw. Group 2: the small constants of a draw (push constants elsewhere).
    std::shared_ptr<const WebGPUGroupLayout> GroupLayout(uint32_t group, std::vector<WebGPUBinding> bindings);
    std::shared_ptr<WebGPUProgram> Program(std::string_view text, wgpu::ShaderStage stage);
    // Pipelines by what is in them. Conversion and compiling take seconds for the scene's
    // shader, so a pipeline is made when first drawn with, and once for equal ones.
    template <class Make> wgpu::RenderPipeline FindPipeline(const std::vector<uint64_t>& key, Make&& make)
    {
        std::lock_guard lock(m_pipelineMutex);
        wgpu::RenderPipeline& pipeline = m_pipelines[key];
        if (!pipeline) pipeline = make();
        return pipeline;
    }
    wgpu::BindGroupLayout constantsLayout;
    wgpu::BindGroup nothing;   // for a group a shader does not use

    // Stand-ins for slots nothing is bound to.
    wgpu::TextureView white, whiteArray;
    wgpu::Buffer emptyBuffer;
    static constexpr uint64_t EmptyBufferSize = 65536;
    wgpu::Sampler materialSampler, pointSampler, clampSampler;
    wgpu::RenderPipeline depthClear;   // WebGPUGraphicsContext::ClearDepthRectangle

    // Draw constants of the frame being recorded; written to the GPU before its submission.
    struct Constants { wgpu::BindGroup group; uint32_t offset = 0; };
    static constexpr uint32_t ConstantBytes = 128;
    Constants PushConstants(const void* data, uint32_t bytes);

    // Bind groups by what is in them; those unused for a while are dropped.
    wgpu::BindGroup FindGroup(const std::vector<uint64_t>& key);
    void KeepGroup(const std::vector<uint64_t>& key, wgpu::BindGroup group);

    // Submits, and counts the frame as complete once the GPU has finished it.
    uint64_t Submit(const wgpu::CommandBuffer& commands);
    uint64_t Submitted() const { return m_submitted; }
    bool Complete(uint64_t serial);
    void WaitFor(uint64_t serial);
    void Poll() { instance.ProcessEvents(); }

    static uint64_t NextIdentity();

private:
    void CreateSharedObjects();
    struct ConstantBlock { wgpu::Buffer buffer; wgpu::BindGroup group; };
    static constexpr uint32_t BlockBytes = 1u << 20;
    std::vector<ConstantBlock> m_blocks;
    std::vector<uint8_t> m_constants;   // the block being filled
    size_t m_block = 0;
    uint32_t m_blockUsed = 0;
    uint32_t m_constantStep = 256;
    void FlushBlock();
    std::mutex m_sharedMutex, m_pipelineMutex;
    std::map<std::string, std::shared_ptr<const WebGPUGroupLayout>> m_layouts;
    std::unordered_multimap<size_t, std::weak_ptr<WebGPUProgram>> m_programs;
    std::map<std::vector<uint64_t>, wgpu::RenderPipeline> m_pipelines;
    struct KeyHash { size_t operator()(const std::vector<uint64_t>& key) const; };
    struct CachedGroup { wgpu::BindGroup group; uint64_t used = 0; };
    std::unordered_map<std::vector<uint64_t>, CachedGroup, KeyHash> m_groups;
    uint64_t m_submitted = 0;
    // Also held by the callbacks, which may come after the device is gone.
    std::shared_ptr<std::atomic<uint64_t>> m_completed = std::make_shared<std::atomic<uint64_t>>(0);
    wgpu::Future m_lastWork{};
};

// The surface of the game's window (WebGPUSurface.cpp).
wgpu::Surface CreateWebGPUSurface(const wgpu::Instance& instance, void* window);

#if !defined(__EMSCRIPTEN__)
// Compiled shaders stay on disk for the next start, beside those of DirectX (D3DShaderCache.h);
// a browser does this itself.
void KeepWebGPUShaders(wgpu::DawnCacheDeviceDescriptor& description);
#endif

void WebGPULog(const std::string& message);
inline std::string WebGPUText(wgpu::StringView text) { return std::string(std::string_view(text)); }
}
#endif
