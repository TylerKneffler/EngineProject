#include "pch.h"
#if defined(ENGINE_WEBGPU_ENABLED)
#include "Core/Renderers/WebGPU/WebGPUDevice.h"
#include "Core/Graphics/IGraphicsTexture.h"
#include "Core/Model/Settings/GraphicsQualitySettings.h"
#include "Core/Platform/DebugOutput.h"
#include "Core/Platform/WindowThread.h"
#include <cctype>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <set>
#include <thread>

namespace Engine::Renderers
{
using Engine::Core::RunOnWindowThread;
namespace
{
// WebGPU repeats an error with every draw that has it: each text once.
void LogError(const std::string& message)
{
    static std::mutex mutex;
    static std::set<std::string> seen;
    std::lock_guard lock(mutex);
    if (seen.size() < 200 && seen.insert(message.substr(0, 300)).second) WebGPULog(message);
}

uint32_t ReadNumber(std::string_view text, size_t& at)
{
    uint32_t value = 0;
    while (at < text.size() && text[at] >= '0' && text[at] <= '9') value = value * 10 + uint32_t(text[at++] - '0');
    return value;
}
}

void WebGPULog(const std::string& message)
{
    const std::string line = "[WebGPU] " + message + "\n";
    Engine::Core::DebugOutput(line.c_str());
    std::fputs(line.c_str(), stderr);
}

uint64_t WebGPUDevice::NextIdentity()
{
    static std::atomic<uint64_t> next{0};
    return ++next;
}

// Tint writes one declaration a line:
//   @group(0u) @binding(7u) var<storage, read> sceneLights : S;
//   @group(0u) @binding(0u) var baseColorMap : texture_2d<f32>;
std::vector<WebGPUBinding> ParseWebGPUBindings(std::string_view wgsl, wgpu::ShaderStage stage)
{
    std::vector<WebGPUBinding> result;
    for (size_t at = wgsl.find("@group("); at != std::string_view::npos; at = wgsl.find("@group(", at))
    {
        const size_t end = std::min(wgsl.find('\n', at), wgsl.size());
        const std::string_view line = wgsl.substr(at, end - at);
        at = end;
        WebGPUBinding binding;
        binding.stages = stage;
        size_t cursor = 7;
        binding.group = ReadNumber(line, cursor);
        cursor = line.find("@binding(");
        const size_t colon = line.rfind(" : ");
        if (cursor == std::string_view::npos || colon == std::string_view::npos) continue;
        cursor += 9;
        binding.binding = ReadNumber(line, cursor);
        const std::string_view type = line.substr(colon + 3);
        const size_t nameStart = line.rfind(' ', colon - 1) + 1;
        const std::string name(line.substr(nameStart, colon - nameStart));
        if (line.find("var<storage, read_write") != std::string_view::npos) binding.kind = WebGPUBinding::Kind::WritableStorage;
        else if (line.find("var<storage") != std::string_view::npos) binding.kind = WebGPUBinding::Kind::Storage;
        else if (line.find("var<uniform") != std::string_view::npos) binding.kind = WebGPUBinding::Kind::Uniform;
        else if (type.substr(0, 7) == "sampler")
            binding.kind = name == "pointSampler" ? WebGPUBinding::Kind::PointSampler : WebGPUBinding::Kind::Sampler;
        else
        {
            binding.kind = type.substr(0, 16) == "texture_2d_array" ? WebGPUBinding::Kind::TextureArray
                : WebGPUBinding::Kind::Texture;
            for (size_t call = wgsl.find("textureSample"); call != std::string_view::npos && !binding.filtered;
                call = wgsl.find("textureSample", call + 1))
            {
                const size_t open = wgsl.find('(', call);
                binding.filtered = open != std::string_view::npos &&
                    wgsl.compare(open + 1, name.size() + 1, name + ",") == 0;
            }
        }
        result.push_back(binding);
    }
    return result;
}

std::string FitWebGPUShader(std::string_view wgsl, wgpu::ShaderStage stage, uint32_t textures, uint32_t attributes)
{
    std::string text(wgsl);
    if (stage == wgpu::ShaderStage::Vertex)
    {
        // "@location(16u) v_948 : vec4<f32>, " among the arguments becomes a constant of that name.
        const size_t function = text.find("\nfn VSMain(");
        if (function == std::string::npos) return text;
        std::string constants;
        for (uint32_t location = attributes;; ++location)
        {
            const std::string place = "@location(" + std::to_string(location) + "u) ";
            const size_t start = text.find(place, function), line = text.find('\n', function + 1);
            if (start == std::string::npos || start > line) break;
            const size_t name = start + place.size(), colon = text.find(" : ", name), end = text.find(", ", colon);
            if (end == std::string::npos || end > line) break;
            constants += "\nconst " + text.substr(name, end - name) + " = " + text.substr(colon + 3, end - colon - 3) + "();";
            text.erase(start, end + 2 - start);
        }
        text.insert(function, constants);
        return text;
    }
    uint32_t used = 0;
    for (const WebGPUBinding& binding : ParseWebGPUBindings(text, stage))
        used += binding.kind == WebGPUBinding::Kind::Texture || binding.kind == WebGPUBinding::Kind::TextureArray;
    for (const char* name : { "ies3", "ies2", "ies1", "cookie3", "cookie2", "cookie1", "ies0", "cookie0", "sphereMap", "toonMap" })
    {
        if (used <= textures) break;
        const size_t declared = text.find("var " + std::string(name) + " : texture_2d<f32>;");
        if (declared == std::string::npos) continue;
        const size_t line = text.rfind('\n', declared) + 1;
        text.erase(line, text.find('\n', declared) - line);
        --used;
        // Every read of it, "textureSampleLevel(ies3, ...)", becomes white.
        const std::string argument = "(" + std::string(name) + ",";
        for (size_t open = text.find(argument); open != std::string::npos; open = text.find(argument, open))
        {
            size_t start = open, end = open;
            while (start && std::isalnum(static_cast<unsigned char>(text[start - 1]))) --start;
            int depth = 0;
            do { depth += text[end] == '(' ? 1 : text[end] == ')' ? -1 : 0; } while (++end < text.size() && depth);
            text.replace(start, end - start, "vec4<f32>(1.0f)");
            open = start;
        }
    }
    return text;
}

namespace
{
// Asks the system for something that it hands to a callback, and waits for it.
// ask(mode, done) starts it; the callback must call done().
template <class Ask> void WaitForAnswer(const wgpu::Instance& instance, Ask&& ask)
{
#if defined(__EMSCRIPTEN__)
    // The page's thread answers when it is free, so this must run beside it (WindowThread.h).
    (void)instance;
    std::mutex mutex;
    std::condition_variable answered;
    bool done = false;
    RunOnWindowThread([&]
    {
        ask(wgpu::CallbackMode::AllowSpontaneous, [&]
        {
            std::lock_guard lock(mutex);
            done = true;
            answered.notify_one();
        });
    });
    std::unique_lock lock(mutex);
    answered.wait(lock, [&] { return done; });
#else
    instance.WaitAny(ask(wgpu::CallbackMode::WaitAnyOnly, [] {}), UINT64_MAX);
#endif
}
}

void WebGPUDevice::Init(void* window)
{
    RunOnWindowThread([&]
    {
        wgpu::InstanceDescriptor instanceDescription{};
#if !defined(__EMSCRIPTEN__)
        const wgpu::InstanceFeatureName instanceFeatures[] = { wgpu::InstanceFeatureName::TimedWaitAny };
        instanceDescription.requiredFeatureCount = 1;
        instanceDescription.requiredFeatures = instanceFeatures;
#endif
        instance = wgpu::CreateInstance(&instanceDescription);
        if (!instance) throw std::runtime_error("WebGPU could not be started.");
        surface = CreateWebGPUSurface(instance, window);
        if (!surface) throw std::runtime_error("WebGPU cannot draw into this window.");
    });

    wgpu::RequestAdapterOptions adapterOptions{};
    adapterOptions.compatibleSurface = surface;
    adapterOptions.powerPreference = wgpu::PowerPreference::HighPerformance;
    std::string reason;
    WaitForAnswer(instance, [&](wgpu::CallbackMode mode, auto done)
    {
        return instance.RequestAdapter(&adapterOptions, mode,
            [&, done](wgpu::RequestAdapterStatus status, wgpu::Adapter found, wgpu::StringView message)
            {
                if (status == wgpu::RequestAdapterStatus::Success) adapter = std::move(found);
                else reason = WebGPUText(message);
                done();
            });
    });
    if (!adapter) throw std::runtime_error("No GPU for WebGPU was found. " + reason);
    std::vector<wgpu::FeatureName> features;
    wgpu::Limits limits{};
    RunOnWindowThread([&]
    {
        wgpu::AdapterInfo info{};
        adapter.GetInfo(&info);
        adapterName = WebGPUText(info.device);
        if (adapterName.empty()) adapterName = WebGPUText(info.description);
        // A browser may keep the name to itself.
        if (adapterName.empty()) adapterName = WebGPUText(info.vendor) + " " + WebGPUText(info.architecture);

        // ENGINE_WEBGPU_MINIMUM=1: only what every WebGPU device has, to see how the game does on a phone.
        const char* minimum = std::getenv("ENGINE_WEBGPU_MINIMUM");
        const bool onlyMinimum = minimum && minimum[0] == '1';
        const auto want = [&](wgpu::FeatureName feature, bool forEngine = false)
        {
            const bool has = (forEngine || !onlyMinimum) && adapter.HasFeature(feature);
            if (has) features.push_back(feature);
            return has;
        };
        if (want(wgpu::FeatureName::Depth32FloatStencil8)) depthFormat = wgpu::TextureFormat::Depth32FloatStencil8;
        blockCompression = want(wgpu::FeatureName::TextureCompressionBC);
        Engine::Graphics::GraphicsBlockCompression() = blockCompression;
        filterFloat32 = want(wgpu::FeatureName::Float32Filterable);
#if !defined(__EMSCRIPTEN__)
        want(wgpu::FeatureName::ImplicitDeviceSynchronization, true);   // worker threads create buffers and textures
#endif
        // Everything the adapter allows: the scene's shader reads more textures than WebGPU promises.
        if (!onlyMinimum) adapter.GetLimits(&limits);
        limits.nextInChain = nullptr;
    });
    wgpu::DeviceDescriptor description{};
    description.requiredFeatureCount = features.size();
    description.requiredFeatures = features.data();
    description.requiredLimits = &limits;
#if !defined(__EMSCRIPTEN__)
    wgpu::DawnCacheDeviceDescriptor cache{};
    KeepWebGPUShaders(cache);
    description.nextInChain = &cache;
#endif
    description.SetUncapturedErrorCallback([](const wgpu::Device&, wgpu::ErrorType, wgpu::StringView message)
        { LogError(WebGPUText(message)); });
    description.SetDeviceLostCallback(wgpu::CallbackMode::AllowSpontaneous,
        [](const wgpu::Device&, wgpu::DeviceLostReason why, wgpu::StringView message)
        {
            if (why != wgpu::DeviceLostReason::Destroyed && why != wgpu::DeviceLostReason::CallbackCancelled)
                LogError("The GPU was lost: " + WebGPUText(message));
        });
    WaitForAnswer(instance, [&](wgpu::CallbackMode mode, auto done)
    {
        return adapter.RequestDevice(&description, mode,
            [&, done](wgpu::RequestDeviceStatus status, wgpu::Device found, wgpu::StringView message)
            {
                if (status == wgpu::RequestDeviceStatus::Success) device = std::move(found);
                else reason = WebGPUText(message);
                done();
            });
    });
    if (!device) throw std::runtime_error("The GPU could not be used with WebGPU. " + reason);
    RunOnWindowThread([&]
    {
        queue = device.GetQueue();
        device.GetLimits(&limits);
        limits.nextInChain = nullptr;
        m_constantStep = std::max(ConstantBytes, limits.minUniformBufferOffsetAlignment);

        // The composition writes sRGB-encoded colours itself: a format that stores them as they are.
        wgpu::SurfaceCapabilities capabilities{};
        surface.GetCapabilities(adapter, &capabilities);
        if (!capabilities.formatCount) throw std::runtime_error("WebGPU cannot draw into this window.");
        surfaceFormat = capabilities.formats[0];
        for (size_t index = capabilities.formatCount; index-- > 0;)
            if (capabilities.formats[index] == wgpu::TextureFormat::BGRA8Unorm ||
                capabilities.formats[index] == wgpu::TextureFormat::RGBA8Unorm)
                surfaceFormat = capabilities.formats[index];
        surfaceCopy = (capabilities.usages & wgpu::TextureUsage::CopySrc) != wgpu::TextureUsage::None;
        presentModes.assign(capabilities.presentModes, capabilities.presentModes + capabilities.presentModeCount);

        CreateSharedObjects();
    });
    textureLimit = limits.maxSampledTexturesPerShaderStage;
    attributeLimit = limits.maxVertexAttributes;
    WebGPULog("Drawing with " + adapterName + (blockCompression ? "" : ", without compressed textures") +
        "; " + std::to_string(limits.maxSampledTexturesPerShaderStage) + " textures and " +
        std::to_string(limits.maxStorageBuffersPerShaderStage) + " buffers a shader.");
}

WebGPUDevice::~WebGPUDevice()
{
    if (queue) WaitFor(m_submitted);
    if (surface) surface.Unconfigure();
}

void WebGPUDevice::CreateSharedObjects()
{
    wgpu::BindGroupLayoutEntry constants{};
    constants.visibility = wgpu::ShaderStage::Vertex | wgpu::ShaderStage::Fragment | wgpu::ShaderStage::Compute;
    constants.buffer.type = wgpu::BufferBindingType::Uniform;
    constants.buffer.hasDynamicOffset = true;
    wgpu::BindGroupLayoutDescriptor constantsDescription{};
    constantsDescription.entryCount = 1;
    constantsDescription.entries = &constants;
    constantsLayout = device.CreateBindGroupLayout(&constantsDescription);

    wgpu::BindGroupDescriptor empty{};
    empty.layout = GroupLayout(1, {})->layout;
    nothing = device.CreateBindGroup(&empty);

    wgpu::TextureDescriptor texture{};
    texture.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst;
    texture.size = { 1, 1, 1 };
    texture.format = wgpu::TextureFormat::RGBA8Unorm;
    const wgpu::Texture image = device.CreateTexture(&texture);
    const uint8_t pixel[4] = { 255, 255, 255, 255 };
    wgpu::TexelCopyTextureInfo target{};
    target.texture = image;
    wgpu::TexelCopyBufferLayout layout{};
    layout.bytesPerRow = 4;
    layout.rowsPerImage = 1;
    const wgpu::Extent3D extent{ 1, 1, 1 };
    queue.WriteTexture(&target, pixel, sizeof(pixel), &layout, &extent);
    white = image.CreateView();
    wgpu::TextureViewDescriptor arrayView{};
    arrayView.dimension = wgpu::TextureViewDimension::e2DArray;
    whiteArray = image.CreateView(&arrayView);

    wgpu::BufferDescriptor buffer{};
    buffer.size = EmptyBufferSize;
    buffer.usage = wgpu::BufferUsage::Storage | wgpu::BufferUsage::Vertex | wgpu::BufferUsage::Index;
    emptyBuffer = device.CreateBuffer(&buffer);

    wgpu::SamplerDescriptor sampler{};
    pointSampler = device.CreateSampler(&sampler);
    sampler.magFilter = sampler.minFilter = wgpu::FilterMode::Linear;
    sampler.mipmapFilter = wgpu::MipmapFilterMode::Linear;
    clampSampler = device.CreateSampler(&sampler);
    sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = wgpu::AddressMode::Repeat;
    sampler.maxAnisotropy = static_cast<uint16_t>(
        std::clamp(Engine::Model::SharedGraphicsProfile().anisotropy.load(), 1, 16));
    materialSampler = device.CreateSampler(&sampler);
}

WebGPUProgram::~WebGPUProgram()
{
    if (module) Engine::Core::RunLaterOnWindowThread([held = std::move(module)]() mutable { held = nullptr; });
}

std::shared_ptr<WebGPUProgram> WebGPUDevice::Program(std::string_view text, wgpu::ShaderStage stage)
{
    const std::string fitted = FitWebGPUShader(text, stage, textureLimit, attributeLimit);
    text = fitted;
    const size_t hash = std::hash<std::string_view>{}(text);
    std::lock_guard lock(m_sharedMutex);
    const auto [first, last] = m_programs.equal_range(hash);
    for (auto entry = first; entry != last;)
    {
        const auto program = entry->second.lock();
        if (program && program->text == text) return program;
        entry = program ? std::next(entry) : m_programs.erase(entry);
    }
    auto program = std::make_shared<WebGPUProgram>();
    program->text = text;
    program->bindings = ParseWebGPUBindings(program->text, stage);
    program->identity = NextIdentity();
    m_programs.emplace(hash, program);
    return program;
}

std::shared_ptr<const WebGPUGroupLayout> WebGPUDevice::GroupLayout(uint32_t group, std::vector<WebGPUBinding> all)
{
    // Both stages may declare the same resource.
    std::map<uint32_t, WebGPUBinding> merged;
    for (const WebGPUBinding& binding : all)
    {
        if (binding.group != group) continue;
        const auto [found, added] = merged.emplace(binding.binding, binding);
        if (added) continue;
        found->second.stages |= binding.stages;
        found->second.filtered |= binding.filtered;
    }
    std::string signature;
    for (const auto& [number, binding] : merged)
        signature += std::to_string(number) + ':' + std::to_string(int(binding.kind)) + (binding.filtered ? 'f' : 'l') +
            std::to_string(uint64_t(binding.stages)) + ' ';
    std::lock_guard lock(m_sharedMutex);
    auto& cached = m_layouts[signature];
    if (cached) return cached;

    auto result = std::make_shared<WebGPUGroupLayout>();
    std::vector<wgpu::BindGroupLayoutEntry> entries;
    for (const auto& [number, binding] : merged)
    {
        wgpu::BindGroupLayoutEntry entry{};
        entry.binding = number;
        entry.visibility = binding.stages;
        switch (binding.kind)
        {
        case WebGPUBinding::Kind::Storage: entry.buffer.type = wgpu::BufferBindingType::ReadOnlyStorage; break;
        case WebGPUBinding::Kind::WritableStorage: entry.buffer.type = wgpu::BufferBindingType::Storage; break;
        case WebGPUBinding::Kind::Uniform: entry.buffer.type = wgpu::BufferBindingType::Uniform; break;
        case WebGPUBinding::Kind::Sampler: entry.sampler.type = wgpu::SamplerBindingType::Filtering; break;
        case WebGPUBinding::Kind::PointSampler: entry.sampler.type = wgpu::SamplerBindingType::NonFiltering; break;
        default:
            entry.texture.sampleType = binding.filtered ? wgpu::TextureSampleType::Float
                : wgpu::TextureSampleType::UnfilterableFloat;
            entry.texture.viewDimension = binding.kind == WebGPUBinding::Kind::TextureArray
                ? wgpu::TextureViewDimension::e2DArray : wgpu::TextureViewDimension::e2D;
        }
        entries.push_back(entry);
        result->bindings.push_back(binding);
    }
    wgpu::BindGroupLayoutDescriptor description{};
    description.entryCount = entries.size();
    description.entries = entries.data();
    RunOnWindowThread([&] { result->layout = device.CreateBindGroupLayout(&description); });
    result->identity = NextIdentity();
    return cached = std::move(result);
}

WebGPUDevice::Constants WebGPUDevice::PushConstants(const void* data, uint32_t bytes)
{
    if (m_constants.empty()) m_constants.resize(BlockBytes);
    if (m_blockUsed + m_constantStep > BlockBytes) FlushBlock();
    if (m_block >= m_blocks.size())
    {
        ConstantBlock block;
        wgpu::BufferDescriptor buffer{};
        buffer.size = BlockBytes;
        buffer.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
        block.buffer = device.CreateBuffer(&buffer);
        wgpu::BindGroupEntry entry{};
        entry.buffer = block.buffer;
        entry.size = ConstantBytes;
        wgpu::BindGroupDescriptor group{};
        group.layout = constantsLayout;
        group.entryCount = 1;
        group.entries = &entry;
        block.group = device.CreateBindGroup(&group);
        m_blocks.push_back(std::move(block));
    }
    const uint32_t offset = m_blockUsed;
    const uint32_t copied = std::min(bytes, ConstantBytes);
    if (copied) std::memcpy(m_constants.data() + offset, data, copied);
    std::memset(m_constants.data() + offset + copied, 0, ConstantBytes - copied);
    m_blockUsed += m_constantStep;
    return { m_blocks[m_block].group, offset };
}

void WebGPUDevice::FlushBlock()
{
    if (!m_blockUsed) return;
    queue.WriteBuffer(m_blocks[m_block].buffer, 0, m_constants.data(), m_blockUsed);
    ++m_block;
    m_blockUsed = 0;
}

size_t WebGPUDevice::KeyHash::operator()(const std::vector<uint64_t>& key) const
{
    uint64_t hash = 1469598103934665603ull;
    for (const uint64_t value : key) hash = (hash ^ value) * 1099511628211ull;
    return static_cast<size_t>(hash ^ (hash >> 32));
}

wgpu::BindGroup WebGPUDevice::FindGroup(const std::vector<uint64_t>& key)
{
    const auto found = m_groups.find(key);
    if (found == m_groups.end()) return nullptr;
    found->second.used = m_submitted;
    return found->second.group;
}

void WebGPUDevice::KeepGroup(const std::vector<uint64_t>& key, wgpu::BindGroup group)
{
    m_groups[key] = { std::move(group), m_submitted };
}

uint64_t WebGPUDevice::Submit(const wgpu::CommandBuffer& commands)
{
    FlushBlock();
    m_block = 0;
    queue.Submit(1, &commands);
    const uint64_t serial = ++m_submitted;
#if defined(__EMSCRIPTEN__)
    constexpr auto mode = wgpu::CallbackMode::AllowSpontaneous;
#else
    constexpr auto mode = wgpu::CallbackMode::AllowProcessEvents;
#endif
    m_lastWork = queue.OnSubmittedWorkDone(mode,
        [completed = m_completed, serial](wgpu::QueueWorkDoneStatus, wgpu::StringView)
        { if (completed->load() < serial) completed->store(serial); });
    // A bind group keeps its textures and buffers alive: drop those of closed scenes.
    if (serial % 64 == 0)
        for (auto entry = m_groups.begin(); entry != m_groups.end();)
            entry = entry->second.used + 120 < serial ? m_groups.erase(entry) : std::next(entry);
    return serial;
}

bool WebGPUDevice::Complete(uint64_t serial)
{
    if (m_completed->load() >= serial) return true;
    Poll();
    return m_completed->load() >= serial;
}

void WebGPUDevice::WaitFor(uint64_t serial)
{
#if !defined(__EMSCRIPTEN__)   // a page cannot wait: the browser paces its frames
    const auto start = std::chrono::steady_clock::now();
    while (!Complete(serial))
    {
        if (std::chrono::steady_clock::now() - start > std::chrono::seconds(20))
        {
            LogError("The GPU did not finish a frame within 20 s.");
            return;
        }
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
#else
    (void)serial;
#endif
}
}
#endif
