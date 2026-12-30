#pragma once
#include <memory>
#include <cstdint>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <vector>
#include "Core/Graphics/DepthConvention.h"
#include "Core/Graphics/IPipelineState.h"
#include "Core/Graphics/IGraphicsBuffer.h"
#include "Core/Graphics/IGraphicsTexture.h"
#include "Core/Graphics/NativeSubmissionTimings.h"

namespace Engine::Graphics
{
enum class GpuTimingStage : uint32_t
{
    Shadow,
    Terrain,
    Grass,
    Opaque,
    Transparent,
    TreeBark,
    TreeLeaves,
    FoliageDepth,
    // Hardware simulation's calibrated GPU load (Rendering/HardwareSimulation.h).
    SyntheticLoad,
    // Skybox (with its horizon fog) drawn behind the scene.
    Sky,
    // Volumetric cloud march (compute, half resolution); the composite is in Sky.
    Clouds,
    // Screen-space ambient occlusion (depth copy + GTAO compute).
    AmbientOcclusion,
    // Camera view's hoisted instance culls (one compute pass), formerly in Opaque.
    InstanceCull,
    // Prepass visibility culling: the ID copy, mark and compaction (compute).
    PrepassVisibility,
    Count
};

// Row pitch, in floats, of IGraphicsContext::CopySceneDepth's output: rows
// start on 256-byte boundaries (D3D12's copy footprint alignment).
inline constexpr uint32_t SceneDepthRowPitch(uint32_t width)
{
    return (width + 63u) & ~63u;
}

// Row pitch, in pixels, of IGraphicsContext::CopySceneColor's output (8 bytes,
// four f16 channels, per pixel): rows on 256-byte boundaries as above.
inline constexpr uint32_t SceneColorRowPitch(uint32_t width)
{
    return (width + 31u) & ~31u;
}

// Pipeline-statistics queries per draw (FrameTimingTelemetry::gpuWorkload).
// Off by default: a query around every draw costs CPU and GPU time. The
// editor's Performance panel ("Count GPU work") and the project setting turn
// them on at run time; ENGINE_GPU_WORKLOAD_COUNTERS forces them on (A/B runs).
// Backends read it when they start recording a frame.
inline std::atomic<bool>& GpuWorkloadCountersFlag()
{
    static std::atomic<bool> enabled{false};
    return enabled;
}
inline void SetGpuWorkloadCounters(bool enabled) { GpuWorkloadCountersFlag().store(enabled, std::memory_order_relaxed); }
inline bool GpuWorkloadCountersEnabled()
{
    static const bool forced = std::getenv("ENGINE_GPU_WORKLOAD_COUNTERS") != nullptr;
    return forced || GpuWorkloadCountersFlag().load(std::memory_order_relaxed);
}

struct FrameTimingTelemetry
{
    std::array<double, static_cast<size_t>(GpuTimingStage::Count)>
        gpuMilliseconds{};
    // Pipeline invocation counts, resolved with the same frame as timestamps.
    // They measure workload, never independent vertex/fragment elapsed time.
    // clipInvocations: triangles that reached the clipper (after vertex
    // shading); clipPrimitives: what left it, i.e. triangles at least partly
    // on screen (back faces and sub-pixel triangles included, clipped ones
    // can count more than once). fragments / screen pixels is the overdraw.
    struct Workload { uint64_t vertices = 0, primitives = 0, fragments = 0, clipInvocations = 0, clipPrimitives = 0; };
    std::array<Workload, static_cast<size_t>(GpuTimingStage::Count)> gpuWorkload{};
    bool gpuWorkloadValid = false;
    // The frame's whole GPU time: from its command buffer starting (or the
    // previous frame's ending, if later) to its last command finishing. The
    // stages above overlap (each starts at top of pipe), so their sum overstates it.
    double gpuFrameMilliseconds = 0.0;
    double cpuSubmissionMilliseconds = 0.0;
    double cpuPresentationMilliseconds = 0.0;
    double cpuGpuQueryResolveMilliseconds = 0.0;
    double cpuGpuQueryBeginMilliseconds = 0.0;
    uint64_t gpuSampleId = 0;
    uint32_t gpuRegionCount = 0;
    bool gpuTimingsValid = false;
    bool flipModelSwapChain = false;
    double OpaqueMilliseconds() const
    {
        return gpuMilliseconds[static_cast<size_t>(GpuTimingStage::Opaque)] +
            gpuMilliseconds[static_cast<size_t>(GpuTimingStage::TreeBark)] +
            gpuMilliseconds[static_cast<size_t>(GpuTimingStage::TreeLeaves)] +
            gpuMilliseconds[static_cast<size_t>(GpuTimingStage::FoliageDepth)] +
            gpuMilliseconds[static_cast<size_t>(GpuTimingStage::InstanceCull)] +
            gpuMilliseconds[static_cast<size_t>(GpuTimingStage::PrepassVisibility)];
    }
    template<class Stream> void WriteOpaqueJson(Stream& output) const
    {
        output << ",\"gpu_workload_valid\":" << (gpuWorkloadValid ? "true" : "false");
        const char* names[] = {"opaque_other", "tree_bark", "tree_leaves", "foliage_depth", "grass",
            "terrain", "shadow"};
        const GpuTimingStage stages[] = {GpuTimingStage::Opaque, GpuTimingStage::TreeBark, GpuTimingStage::TreeLeaves,
            GpuTimingStage::FoliageDepth, GpuTimingStage::Grass, GpuTimingStage::Terrain, GpuTimingStage::Shadow};
        for (size_t i = 0; i < std::size(stages); ++i)
        {
            const auto index = static_cast<size_t>(stages[i]);
            // gpu_grass/terrain/shadow_ms are written with the other stage timings.
            if (stages[i] != GpuTimingStage::Grass && stages[i] != GpuTimingStage::Terrain &&
                stages[i] != GpuTimingStage::Shadow)
                output << ",\"gpu_" << names[i] << "_ms\":" << gpuMilliseconds[index];
            output << ",\"gpu_" << names[i] << "_vs_invocations\":" << gpuWorkload[index].vertices;
            output << ",\"gpu_" << names[i] << "_primitives\":" << gpuWorkload[index].primitives;
            output << ",\"gpu_" << names[i] << "_ps_invocations\":" << gpuWorkload[index].fragments;
            output << ",\"gpu_" << names[i] << "_clip_invocations\":" << gpuWorkload[index].clipInvocations;
            output << ",\"gpu_" << names[i] << "_clip_primitives\":" << gpuWorkload[index].clipPrimitives;
        }
    }
};

// ---------------------------------------------------------------------------
// IGraphicsContext — Rendering command recorder
// 
// Abstracts ID3D12GraphicsCommandList and VkCommandBuffer
// This is the primary interface Scene uses to record rendering commands.
// 
// Instead of:
//   cmd->SetGraphicsRootSignature(...)
//   cmd->SetPipelineState(...)
//   cmd->SetGraphicsRootConstantBufferView(...)
//   cmd->DrawInstanced(...)
//
// Scene uses:
//   context->SetPipeline(pipeline)
//   context->SetConstantBuffer(slot, buffer)
//   context->DrawInstanced(vertexCount, instanceCount, ...)
// ---------------------------------------------------------------------------
// A finished debug texture readback, parked by a replayed packet for the
// recording side (IGraphicsContext::TakeTextureReadback).
struct TextureReadbackSlot
{
    std::mutex mutex;
    bool ready = false;
    std::vector<uint8_t> bytes;
    uint32_t width = 0, height = 0, rowPitch = 0;
    static TextureReadbackSlot& Get() { static TextureReadbackSlot slot; return slot; }
};

// D1 GPU-driven submission, stage 1 (engine_notes.md "D1 GPU-driven
// submission"). A/B switches, all on by default; ENGINE_D1=0 turns every
// stage-1 path off at once (the old per-call recording and replay).
inline bool D1SubmissionSwitch(const char* name)
{
    const char* all = std::getenv("ENGINE_D1");
    if (all && all[0] == '0') return false;
    const char* value = std::getenv(name);
    return !(value && value[0] == '0');
}
// One packet command per prepared instance draw (IGraphicsContext::
// SubmitInstanceDraw) instead of eight setters and a draw.
// ENGINE_PACKED_INSTANCE_DRAWS=0: the setters, recorded one by one.
inline bool PackedInstanceDrawsEnabled()
{
    static const bool enabled = D1SubmissionSwitch("ENGINE_PACKED_INSTANCE_DRAWS");
    return enabled;
}

// Everything one prepared instance draw binds and draws
// (Rendering/Instancing/PreparedInstanceDraw.h).
struct InstanceDrawCommand
{
    const IPipelineState* pipeline = nullptr;
    const IGraphicsBuffer* constants = nullptr;     // b0
    const IGraphicsBuffer* visible = nullptr;       // t45; indirect arguments at offset 0
    const IGraphicsBuffer* placements = nullptr;    // t46
    const IGraphicsBuffer* morphDelta = nullptr;    // t10
    const IGraphicsBuffer* morphWeights = nullptr;  // t11
    const IGraphicsBuffer* vertices = nullptr;
    const IGraphicsBuffer* indices = nullptr;
    uint32_t stride = 0, indexCount = 0, elementCount = 0, firstElement = 0, instanceCount = 0;
    bool indirect = false;
};

class IGraphicsContext
{
public:
    virtual ~IGraphicsContext() = default;
    virtual NativePhase GetNativeTimingPhase() const { return NativePhase::Other; }
    virtual void SetNativeTimingPhase(NativePhase) {}

    // Pipeline state
    virtual void SetPipeline(const IPipelineState* pipeline) = 0;
    // Dynamic stencil reference; pipelines still define compare/write
    // operations and masks.
    virtual void SetStencilReference(uint32_t) {}

    // Optional batched snapshot of immutable draw constants. Explicit APIs
    // already bind ranges directly; DX11 can upload a pass in one map.
    virtual void PrepareConstantBuffer(const IGraphicsBuffer*, uint64_t) {}

    // Constant buffer binding
    virtual void SetConstantBuffer(uint32_t slot, const IGraphicsBuffer* buffer, uint64_t offset = 0) = 0;
    virtual void SetStructuredBuffer(uint32_t slot, const IGraphicsBuffer* buffer) = 0;
    // Returns false if this backend/context cannot dispatch compute here.
    // Callers must issue an explicit storage barrier before graphics reads.
    virtual bool SetComputePipeline(const IPipelineState*) { return false; }
    virtual void SetComputeConstants(const void*, uint32_t) {}
    virtual void SetComputeReadBuffer(const IGraphicsBuffer*, uint32_t = 0) {}
    virtual void SetComputeWriteBuffer(const IGraphicsBuffer*) {}
    // Slot flag for SetComputeReadBuffer, and SetComputeWriteArena: bind the
    // native buffer an arena buffer lives in from its start (shaders add
    // IGraphicsBuffer::GetArenaOffset), where the buffer factory
    // SupportsComputeArenaBinding. Slot 3 (t3) is a fourth read buffer there.
    static constexpr uint32_t ComputeArenaBase = 0x100u;
    virtual void SetComputeWriteArena(const IGraphicsBuffer* buffer) { SetComputeWriteBuffer(buffer); }
    // A second read-write buffer (u1) for the bound compute pipeline, where
    // the device supports it (IGraphicsContextFactory::SupportsComputeWriteBuffer1).
    virtual void SetComputeWriteBuffer1(const IGraphicsBuffer*) {}
    virtual void DispatchCompute(uint32_t, uint32_t = 1, uint32_t = 1) {}
    virtual void StorageBarrier(const IGraphicsBuffer*) {}
    // Several StorageBarrier calls in a row, as one where the backend can
    // (GraphicsCommandPacket replays consecutive barriers through it).
    virtual void StorageBarriers(const IGraphicsBuffer* const* buffers, size_t count)
    { for (size_t i = 0; i < count; ++i) StorageBarrier(buffers[i]); }
    virtual bool BeginComputePass() { return true; }
    virtual void EndComputePass() {}
    // Before a compute pass's first dispatch: every buffer the pass writes and
    // every buffer it only reads. Backends with per-resource states (DX12) move
    // them all in one barrier, so the dispatches that follow need none of their
    // own and are not serialised by one transition each (~1,400 culls a frame
    // in the city). Packet replay calls it from BeginComputePass's run.
    virtual void PrepareComputePass(const IGraphicsBuffer* const* /*writes*/, size_t /*writeCount*/,
        const IGraphicsBuffer* const* /*reads*/, size_t /*readCount*/) {}
    // Copies the top-left width x height of the scene's depth target (the
    // main framebuffer's depth as drawn so far this frame; reverse-Z, 0 at
    // the far plane) into a storage buffer as one float per pixel, rows
    // SceneDepthRowPitch(width) floats apart, ready for compute reads. Call
    // between BeginComputePass and EndComputePass, and only when
    // SupportsSceneDepthCopy() (or the factory's) says so.
    virtual bool SupportsSceneDepthCopy() const { return false; }
    virtual void CopySceneDepth(IGraphicsBuffer*, uint32_t /*width*/, uint32_t /*height*/) {}
    // Copies the top-left width x height of the single-sample HDR scene colour
    // target (RGBA16F, as drawn so far this frame) into a storage buffer as two
    // uints per pixel (f16 r | g << 16, b | a << 16), rows
    // SceneColorRowPitch(width) pixels apart, ready for compute reads (screen-
    // space reflections). Same rules as CopySceneDepth; with MSAA the average of the samples.
    virtual bool SupportsSceneColorCopy() const { return false; }
    virtual void CopySceneColor(IGraphicsBuffer*, uint32_t /*width*/, uint32_t /*height*/) {}
    // Prepass visibility culling (SceneRenderer): a pass drawing into one
    // uint per pixel (a target the backend owns, cleared to 0) against the
    // scene depth. End copies it into a storage buffer, rows
    // SceneDepthRowPitch(width) apart, and restores the scene's targets; it
    // returns false when nothing was copied. Unsupported: Begin is false.
    virtual bool BeginSceneIdPass() { return false; }
    virtual bool EndSceneIdPass(IGraphicsBuffer* /*destination*/, uint32_t /*width*/, uint32_t /*height*/)
    { return false; }
    virtual bool SupportsIndirectDraws() const { return false; }
    virtual bool DrawInstancesIndirect(const IGraphicsBuffer*, uint64_t, bool) { return false; }
    // One prepared instance draw: its bindings in the order
    // PreparedInstanceDraw::Submit always used, then (with `draw`) the draw.
    // Without `draw` only the bindings, as a packet replay does for a draw an
    // occlusion decision skips. Backends may override to bind more cheaply.
    virtual void SubmitInstanceDraw(const InstanceDrawCommand& command, bool draw = true)
    {
        SetPipeline(command.pipeline);
        SetConstantBuffer(0, command.constants);
        SetStructuredBuffer(45, command.visible);
        SetStructuredBuffer(46, command.placements);
        SetStructuredBuffer(10, command.morphDelta);
        SetStructuredBuffer(11, command.morphWeights);
        SetVertexBuffer(0, command.vertices, command.stride, 0);
        if (command.indices) SetIndexBuffer(command.indices, command.indexCount, 0);
        if (!draw) return;
        if (command.indirect) DrawInstancesIndirect(command.visible, 0, command.indices != nullptr);
        else if (command.indices) DrawIndexedInstanced(command.elementCount, command.instanceCount, command.firstElement, 0, 0);
        else DrawInstanced(command.elementCount, command.instanceCount, command.firstElement, 0);
    }
    // Around GraphicsCommandPacket::Replay: between the two, only the packet
    // drives this context's command stream (host code runs before or after,
    // or inside the pass-restore callbacks the backend knows about), so a
    // backend may skip binds that repeat what it bound last.
    virtual void BeginPacketReplay() {}
    virtual void EndPacketReplay() {}
    // Debug readback of a texture's first subresource (ENGINE_SHADOW_DUMP: the
    // sun's shadow atlas): Request records a copy into a CPU-readable buffer
    // (one at a time); Take returns false until the copy has surely completed
    // (a few calls, one per frame, later), then the bytes with their row
    // pitch. Backends without it keep the defaults.
    // Recorded contexts (GraphicsCommandPacket) replay both on the backend and
    // hand the finished bytes back through TextureReadbackSlot().
    virtual bool RequestTextureReadback(const IGraphicsTexture*) { return false; }
    virtual bool TakeTextureReadback(std::vector<uint8_t>& /*bytes*/, uint32_t& /*width*/,
        uint32_t& /*height*/, uint32_t& /*rowPitch*/) { return false; }
    // Copies GPU data into a Readback buffer. The caller must wait for the
    // submitting frame's fence before mapping on explicit APIs.
    virtual bool CopyBuffer(const IGraphicsBuffer*, IGraphicsBuffer*,
        uint64_t = 0) { return false; }
    // Several CopyBuffer calls in a row, synchronised once where the backend
    // can (GraphicsCommandPacket replays consecutive copies through it).
    struct BufferCopy { const IGraphicsBuffer* source = nullptr; IGraphicsBuffer* destination = nullptr; uint64_t bytes = 0; };
    virtual void CopyBuffers(const BufferCopy* copies, size_t count)
    { for (size_t i = 0; i < count; ++i) CopyBuffer(copies[i].source, copies[i].destination, copies[i].bytes); }
    // Copies bytes from an Upload buffer into a Default (GPU-memory) buffer,
    // in command order; the destination is left readable by every shader
    // stage. Only where IGraphicsBufferFactory::SupportsBufferRegionCopy(), and
    // between BeginComputePass and EndComputePass.
    virtual bool CopyBufferRegion(const IGraphicsBuffer* /*source*/, uint64_t /*sourceOffset*/,
        IGraphicsBuffer* /*destination*/, uint64_t /*destinationOffset*/, uint64_t /*bytes*/) { return false; }

    // Vertex buffer binding
    virtual void SetVertexBuffer(uint32_t slot, const IGraphicsBuffer* buffer, uint32_t stride, uint64_t offset = 0) = 0;

    // Index buffer binding
    virtual void SetIndexBuffer(const IGraphicsBuffer* buffer, uint32_t indexCount, uint64_t offset = 0) = 0;

    // Pixel-shader texture binding (t0, t1, ...). Backends without sampled
    // texture support may retain the default no-op.
    virtual void SetTexture(uint32_t, const IGraphicsTexture*) {}

    // Temporarily replaces the active framebuffer with a depth-only target.
    // EndDepthOnlyPass restores the framebuffer, viewport, and scissor that
    // were active when the pass began. False means the backend cannot render
    // this pass and callers must retain unshadowed lighting.
    virtual bool BeginDepthOnlyPass(const IGraphicsTexture*, float = Depth::ClearValue)
    { return false; }
    virtual void EndDepthOnlyPass() {}

    // Viewport and scissor
    struct Viewport
    {
        float x, y, width, height, minDepth, maxDepth;
    };
    struct ScissorRect
    {
        int32_t left, top, right, bottom;
    };
    // Clear a region of the active depth-only target without touching retained
    // atlas tiles. Callers must use a full refresh when unsupported.
    virtual bool SupportsDepthRectangleClear() const { return false; }
    virtual void ClearDepthRectangle(const ScissorRect&, float = Depth::ClearValue) {}
    virtual void SetViewport(const Viewport& vp) = 0;
    virtual void SetScissorRect(const ScissorRect& rect) = 0;
    // Renders into slice `slice` of 1-4 render-target arrays
    // (IGraphicsTextureFactory::CreateRenderTargetArray) with an optional
    // depth texture (CreateDepthTexture2D), not cleared. EndColorPass leaves
    // the targets readable by pixel shaders and restores the framebuffer,
    // viewport and scissor, as EndDepthOnlyPass does. False: unsupported.
    virtual bool BeginColorPass(const IGraphicsTexture* const* /*targets*/, uint32_t /*count*/,
        uint32_t /*slice*/, const IGraphicsTexture* /*depth*/) { return false; }
    virtual void EndColorPass() {}
    // Inside a colour pass: clears a rectangle of every colour target to
    // `color` (none when null) and of the depth target to `depth`.
    virtual void ClearColorPassRectangle(const ScissorRect&, const float* /*color*/, float /*depth*/) {}

    // Rendering commands
    virtual void Clear(float r, float g, float b, float a, float depth = 1.0f) = 0;
    virtual void DrawInstanced(
        uint32_t vertexCountPerInstance,
        uint32_t instanceCount,
        uint32_t startVertexLocation = 0,
        uint32_t startInstanceLocation = 0) = 0;

    virtual void DrawIndexedInstanced(
        uint32_t indexCountPerInstance,
        uint32_t instanceCount,
        uint32_t startIndexLocation = 0,
        int32_t baseVertexLocation = 0,
        uint32_t startInstanceLocation = 0) = 0;

    // Optional asynchronous visibility feedback. Unsupported backends retain
    // the safe default of drawing everything. Implementations must never wait
    // for the GPU when answering IsOccluded.
    // Returns true when the current view is stable enough to issue queries.
    virtual bool BeginOcclusionFrame(uint64_t, uint64_t) { return false; }
    virtual bool IsOccluded(uint64_t) { return false; }
    virtual void BeginOcclusionQuery(uint64_t) {}
    virtual void EndOcclusionQuery() {}

    // Asynchronous GPU timestamp regions. A stage may contain multiple
    // regions; backends aggregate completed regions without stalling.
    virtual void BeginGpuTiming(GpuTimingStage) {}
    virtual void EndGpuTiming(GpuTimingStage) {}

    // A numbered marker in the command stream for GPU hang reports
    // (Core/Rendering/Diagnostics/DebugDrawTags.h). Backends without such reports ignore it.
    virtual void SetDebugMarker(uint64_t) {}

    // Resource barriers / state transitions
    // These are needed for render-to-texture workflows
    enum class ResourceState
    {
        Common,
        VertexAndConstantBuffer,
        IndexBuffer,
        RenderTarget,
        UnorderedAccess,
        DepthWrite,
        DepthRead,
        ShaderResource,
        StreamOut,
        IndirectArgument,
        CopyDest,
        CopySrc,
        Present,
    };
    virtual void TransitionResource(void* resource, ResourceState stateBefore, ResourceState stateAfter) = 0;

    // Get the underlying native handle for API-specific operations
    // E.g., ID3D12GraphicsCommandList* for D3D12, VkCommandBuffer for Vulkan
    virtual void* GetNativeHandle() const = 0;
};

// ---------------------------------------------------------------------------
// IGraphicsContextFactory — Creates graphics contexts
// 
// Obtained from the renderer to record commands for a frame
// ---------------------------------------------------------------------------
class IGraphicsContextFactory
{
public:
    virtual ~IGraphicsContextFactory() = default;
    // Set the command buffer/list to wrap for the upcoming CreateContext() call.
    // For DX12: ID3D12GraphicsCommandList*. For Vulkan: VkCommandBuffer.
    // The default is a no-op; override in each backend.
    virtual void SetCommandBuffer(void* /*cmd*/) {}
    // Called after the renderer's existing per-slot fence wait and before any
    // commands are recorded. Explicit APIs use this to consume completed
    // asynchronous query results and recycle that slot's query storage.
    virtual void PrepareFrame(uint32_t /*frameSlot*/) {}
    // The slot whose fence was waited before PrepareFrame. Persistent upload
    // buffers may be reused only within this slot.
    virtual uint32_t GetPreparedFrameSlot() const { return 0; }
    virtual uint64_t GetPreparedFrameSerial() const { return 0; }
    // The frame scene recording writes into (its packet's slot and serial),
    // set by the scene renderer when a pass starts. With the pipelined frame
    // the next frame may already be prepared (the prepared slot advanced)
    // while this one records: per-slot recording state (instance pools and
    // batches) keys by these. The prepared frame until a recording sets them.
    void SetRecordingFrame(uint32_t slot, uint64_t serial)
    {
        m_recordingFrameSlot.store(slot, std::memory_order_relaxed);
        m_recordingFrameSerial.store(serial, std::memory_order_release);
    }
    uint32_t GetRecordingFrameSlot() const
    {
        return m_recordingFrameSerial.load(std::memory_order_acquire)
            ? m_recordingFrameSlot.load(std::memory_order_relaxed) : GetPreparedFrameSlot();
    }
    uint64_t GetRecordingFrameSerial() const
    {
        const uint64_t serial = m_recordingFrameSerial.load(std::memory_order_acquire);
        return serial ? serial : GetPreparedFrameSerial();
    }
    virtual void FinalizeFrame() {}
    virtual FrameTimingTelemetry GetFrameTimingTelemetry() const { return {}; }
    virtual void SetNativeCallTimingEnabled(bool) {}
    virtual void SetGpuTimingEnabled(bool) {}
    virtual NativeSubmissionTimings GetNativeSubmissionTimings() const { return {}; }
    virtual bool UsesPersistentConstantBufferArena() const { return false; }
    virtual uint32_t GetConstantBufferArenaWrites() const { return 0; }
    virtual uint32_t GetConstantBufferDiscardMaps() const { return 0; }
    virtual std::unique_ptr<IGraphicsContext> CreateContext() = 0;
    virtual bool SupportsDepthRectangleClear() const { return false; }
    // Whether the host's post-process resolves temporal anti-aliasing. The
    // scene renderer only jitters the camera when it does.
    virtual bool SupportsTemporalAntiAliasing() const { return false; }
    // Contexts this factory creates can copy the scene depth (see
    // IGraphicsContext::CopySceneDepth).
    virtual bool SupportsSceneDepthCopy() const { return false; }
    // Contexts this factory creates can copy the scene colour (see
    // IGraphicsContext::CopySceneColor).
    virtual bool SupportsSceneColorCopy() const { return false; }
    // IGraphicsContext::BeginSceneIdPass works on this device's scene
    // contexts (recorded packets ask before recording one).
    virtual bool SupportsSceneIdPass() const { return false; }
    // Compute pipelines take a second read-write buffer (u1,
    // IGraphicsContext::SetComputeWriteBuffer1).
    virtual bool SupportsComputeWriteBuffer1() const { return false; }
    // Build a context around a worker-owned native command stream without
    // changing the factory's current frame stream.
    virtual std::unique_ptr<IGraphicsContext> CreateContextForCommandBuffer(void*)
    { return nullptr; }
private:
    std::atomic<uint32_t> m_recordingFrameSlot{0};
    std::atomic<uint64_t> m_recordingFrameSerial{0};
};
}
