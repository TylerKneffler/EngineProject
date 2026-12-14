#pragma once

#include "Core/Graphics/IGraphicsContext.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <atomic>
#include <iterator>
#include <cstdlib>
#include <cstring>
#include <unordered_set>
#include <vector>
#include <stdexcept>

namespace Engine::Graphics
{
// Records value arguments and resource handles on the scene owner. Replay is
// the only operation that calls the backend graphics context.
class GraphicsCommandPacket final : public IGraphicsContext
{
public:
    // Reuse only after GPU completion and after the last external reader has
    // released the packet. Preserve command capacity, release resource owners.
    void Reset()
    {
        m_commandCount = 0;
        m_instanceDrawCount = 0;
        m_ownedBuffers.clear();
        m_sharedBuffers.clear();
        m_ownedTextures.clear();
        m_children.clear();
        m_trackId = NextTrackId();
        std::fill(std::begin(m_recentBuffers), std::end(m_recentBuffers), nullptr);
        m_phase = NativePhase::Other;
        m_depthRectangleClearSupported=false;
        m_sceneIdPassSupported=false;
        m_replayOcclusionCulled.store(0, std::memory_order_relaxed);
    }
    void RetainBuffer(std::unique_ptr<IGraphicsBuffer> buffer)
    { if (buffer) m_ownedBuffers.push_back(std::move(buffer)); }
    void RetainBuffer(std::shared_ptr<IGraphicsBuffer> buffer)
    { if (buffer) m_sharedBuffers.push_back(std::move(buffer)); }
    uint32_t GetReplayOcclusionCulledCount() const
    { return m_replayOcclusionCulled.load(std::memory_order_acquire); }
    bool IsEmpty() const { return m_commandCount == 0; }
    // A packet recorded on its own (another thread) whose commands replay
    // here, at this point of this packet's stream: the shadow cascades record
    // in parallel, each into one (todo.md C1). The child is kept until this
    // packet is reset. It must be finished before this packet replays.
    void AppendPacket(std::shared_ptr<const GraphicsCommandPacket> child)
    {
        if (!child || child->IsEmpty()) return;
        Add(Op::SubPacket).pointer = child.get();
        m_children.push_back(std::move(child));
    }
    // The capability answers a parent gives (SupportsDepthRectangleClear and
    // the others), for a child recording part of its stream.
    void CopyCapabilities(const GraphicsCommandPacket& parent)
    {
        m_depthRectangleClearSupported = parent.m_depthRectangleClearSupported;
        m_sceneDepthCopySupported = parent.m_sceneDepthCopySupported;
        m_sceneColorCopySupported = parent.m_sceneColorCopySupported;
        m_sceneIdPassSupported = parent.m_sceneIdPassSupported;
    }
    void Replay(IGraphicsContext& target) const
    {
        // Begin/EndPacketReplay around the loop, also when a command throws.
        struct ReplayScope
        {
            IGraphicsContext& target;
            explicit ReplayScope(IGraphicsContext& context) : target(context) { target.BeginPacketReplay(); }
            ~ReplayScope() { target.EndPacketReplay(); }
        } replayScope(target);
        ReplayCommands(target);
    }
private:
    void ReplayCommands(IGraphicsContext& target) const
    {
        unsigned skippedDepthPasses = 0;
        unsigned skippedColorPasses = 0;
        bool skipOccludedDraw = false;
        uint32_t occlusionCulled = 0;
        for (size_t index = 0; index < m_commandCount; ++index)
        {
            const Command& command = m_commands[index];
            if (skippedDepthPasses)
            {
                if (command.op == Op::BeginDepthOnlyPass) ++skippedDepthPasses;
                else if (command.op == Op::EndDepthOnlyPass) --skippedDepthPasses;
                continue;
            }
            if (skippedColorPasses)
            {
                if (command.op == Op::BeginColorPass) ++skippedColorPasses;
                else if (command.op == Op::EndColorPass) --skippedColorPasses;
                continue;
            }
            if (command.op == Op::OcclusionDecision)
            {
                skipOccludedDraw = target.IsOccluded(command.n[0]);
                if (skipOccludedDraw) ++occlusionCulled;
                continue;
            }
            if (skipOccludedDraw)
            {
                if (command.op == Op::EndOcclusionQuery)
                {
                    skipOccludedDraw = false;
                    continue;
                }
                if (command.op == Op::Draw ||
                    command.op == Op::DrawIndexed ||
                    command.op == Op::DrawIndirect ||
                    command.op == Op::BeginOcclusionQuery)
                    continue;
                // Bindings still apply, as the separate setters did.
                if (command.op == Op::InstanceDraw)
                {
                    target.SubmitInstanceDraw(m_instanceDraws[command.n[0]], false);
                    continue;
                }
            }
            struct OpTimer
            {
                size_t op = 0;
                std::chrono::steady_clock::time_point start{};
                bool on = ReplayProfile::Enabled();
                explicit OpTimer(size_t value) : op(value) { if (on) start = std::chrono::steady_clock::now(); }
                ~OpTimer()
                {
                    if (on) ReplayProfile::Get().Add(op, static_cast<uint64_t>(std::chrono::duration_cast<
                        std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count()));
                }
            } opTimer(static_cast<size_t>(command.op));
            switch (command.op)
            {
            case Op::NativePhase: target.SetNativeTimingPhase(static_cast<NativePhase>(command.n[0])); break;
            case Op::Pipeline: target.SetPipeline(static_cast<const IPipelineState*>(command.pointer)); break;
            case Op::Stencil: target.SetStencilReference(static_cast<uint32_t>(command.n[0])); break;
            case Op::PrepareConstants: target.PrepareConstantBuffer(static_cast<const IGraphicsBuffer*>(command.pointer), command.n[0]); break;
            case Op::ConstantBuffer: target.SetConstantBuffer(static_cast<uint32_t>(command.n[0]), static_cast<const IGraphicsBuffer*>(command.pointer), command.n[1]); break;
            case Op::StructuredBuffer: target.SetStructuredBuffer(static_cast<uint32_t>(command.n[0]), static_cast<const IGraphicsBuffer*>(command.pointer)); break;
            case Op::ComputePipeline: target.SetComputePipeline(static_cast<const IPipelineState*>(command.pointer)); break;
            case Op::ComputeConstants: target.SetComputeConstants(command.bytes.data(), static_cast<uint32_t>(command.bytes.size())); break;
            case Op::ComputeRead: target.SetComputeReadBuffer(static_cast<const IGraphicsBuffer*>(command.pointer), static_cast<uint32_t>(command.n[0])); break;
            case Op::ComputeWrite: target.SetComputeWriteBuffer(static_cast<const IGraphicsBuffer*>(command.pointer)); break;
            case Op::ComputeWrite1: target.SetComputeWriteBuffer1(static_cast<const IGraphicsBuffer*>(command.pointer)); break;
            case Op::ComputeWriteArena: target.SetComputeWriteArena(static_cast<const IGraphicsBuffer*>(command.pointer)); break;
            case Op::Dispatch: target.DispatchCompute(static_cast<uint32_t>(command.n[0]), static_cast<uint32_t>(command.n[1]), static_cast<uint32_t>(command.n[2])); break;
            case Op::StorageBarrier:
            {
                // A run of barriers (every hoisted cull's output) as one
                // backend call. ENGINE_BATCH_BARRIERS=0: one by one (A/B).
                thread_local std::vector<const IGraphicsBuffer*> barriers;
                barriers.clear();
                barriers.push_back(static_cast<const IGraphicsBuffer*>(command.pointer));
                while (BatchBarriers() && index + 1 < m_commandCount && m_commands[index + 1].op == Op::StorageBarrier)
                    barriers.push_back(static_cast<const IGraphicsBuffer*>(m_commands[++index].pointer));
                target.StorageBarriers(barriers.data(), barriers.size());
                break;
            }
            case Op::BeginCompute:
            {
                target.BeginComputePass();
                // The pass's buffers, ahead of its dispatches (one barrier on
                // DX12). Same switch as the barrier runs.
                if (!BatchBarriers()) break;
                thread_local std::vector<const IGraphicsBuffer*> writes, reads;
                writes.clear(); reads.clear();
                for (size_t ahead = index + 1; ahead < m_commandCount; ++ahead)
                {
                    const Command& next = m_commands[ahead];
                    if (next.op == Op::EndCompute || next.op == Op::BeginCompute) break;
                    if (next.op == Op::ComputeWrite || next.op == Op::ComputeWrite1 || next.op == Op::ComputeWriteArena)
                        writes.push_back(static_cast<const IGraphicsBuffer*>(next.pointer));
                    else if (next.op == Op::ComputeRead)
                        reads.push_back(static_cast<const IGraphicsBuffer*>(next.pointer));
                }
                if (!writes.empty() || !reads.empty())
                    target.PrepareComputePass(writes.data(), writes.size(), reads.data(), reads.size());
                break;
            }
            case Op::EndCompute: target.EndComputePass(); break;
            case Op::CopySceneDepth:
                if (target.SupportsSceneDepthCopy())
                    target.CopySceneDepth(static_cast<IGraphicsBuffer*>(command.mutablePointer),
                        static_cast<uint32_t>(command.n[0]), static_cast<uint32_t>(command.n[1]));
                break;
            case Op::CopySceneColor:
                if (target.SupportsSceneColorCopy())
                    target.CopySceneColor(static_cast<IGraphicsBuffer*>(command.mutablePointer),
                        static_cast<uint32_t>(command.n[0]), static_cast<uint32_t>(command.n[1]));
                break;
            case Op::InstanceDraw: target.SubmitInstanceDraw(m_instanceDraws[command.n[0]]); break;
            case Op::SubPacket: static_cast<const GraphicsCommandPacket*>(command.pointer)->ReplayCommands(target); break;
            case Op::DrawIndirect: target.DrawInstancesIndirect(static_cast<const IGraphicsBuffer*>(command.pointer), command.n[0], command.n[1] != 0); break;
            case Op::CopyBuffer:
            {
                // A run of readback copies (the culls' counters), synchronised once.
                thread_local std::vector<BufferCopy> copies;
                copies.clear();
                copies.push_back({static_cast<const IGraphicsBuffer*>(command.pointer),
                    static_cast<IGraphicsBuffer*>(command.mutablePointer), command.n[0]});
                while (BatchBarriers() && index + 1 < m_commandCount && m_commands[index + 1].op == Op::CopyBuffer)
                {
                    const Command& next = m_commands[++index];
                    copies.push_back({static_cast<const IGraphicsBuffer*>(next.pointer),
                        static_cast<IGraphicsBuffer*>(next.mutablePointer), next.n[0]});
                }
                target.CopyBuffers(copies.data(), copies.size());
                break;
            }
            case Op::CopyBufferRegion: target.CopyBufferRegion(static_cast<const IGraphicsBuffer*>(command.pointer), command.n[0], static_cast<IGraphicsBuffer*>(command.mutablePointer), command.n[1], command.n[2]); break;
            case Op::VertexBuffer: target.SetVertexBuffer(static_cast<uint32_t>(command.n[0]), static_cast<const IGraphicsBuffer*>(command.pointer), static_cast<uint32_t>(command.n[1]), command.n[2]); break;
            case Op::IndexBuffer: target.SetIndexBuffer(static_cast<const IGraphicsBuffer*>(command.pointer), static_cast<uint32_t>(command.n[0]), command.n[1]); break;
            case Op::Texture: target.SetTexture(static_cast<uint32_t>(command.n[0]), static_cast<const IGraphicsTexture*>(command.pointer)); break;
            case Op::BeginDepthOnlyPass:
                if (!target.BeginDepthOnlyPass(static_cast<const IGraphicsTexture*>(command.pointer), command.f[0]))
                    skippedDepthPasses = 1;
                break;
            case Op::EndDepthOnlyPass: target.EndDepthOnlyPass(); break;
            case Op::BeginSceneIdPass:
                // Recorded only when the factory supported it; the prepass
                // draws after it use the ID target's pipelines.
                if (!target.BeginSceneIdPass())
                    throw std::logic_error("Recorded scene ID pass unsupported by replay target");
                break;
            case Op::EndSceneIdPass:
                target.EndSceneIdPass(static_cast<IGraphicsBuffer*>(command.mutablePointer),
                    static_cast<uint32_t>(command.n[0]), static_cast<uint32_t>(command.n[1]));
                break;
            case Op::BeginColorPass:
            {
                const IGraphicsTexture* targets[4]{};
                std::memcpy(targets, command.bytes.data(), sizeof(targets));
                if (!target.BeginColorPass(targets, static_cast<uint32_t>(command.n[0]),
                    static_cast<uint32_t>(command.n[1]), static_cast<const IGraphicsTexture*>(command.pointer)))
                    skippedColorPasses = 1;
                break;
            }
            case Op::EndColorPass: target.EndColorPass(); break;
            case Op::ClearColorPassRectangle: target.ClearColorPassRectangle(command.scissor, command.n[0] ? command.f : nullptr, command.f[4]); break;
            case Op::ClearDepthRectangle:
                if(!target.SupportsDepthRectangleClear())
                    throw std::logic_error("Recorded depth rectangle clear unsupported by replay target");
                target.ClearDepthRectangle(command.scissor,command.f[0]); break;
            case Op::Viewport: target.SetViewport(command.viewport); break;
            case Op::Scissor: target.SetScissorRect(command.scissor); break;
            case Op::Clear: target.Clear(command.f[0], command.f[1], command.f[2], command.f[3], command.f[4]); break;
            case Op::Draw: target.DrawInstanced(static_cast<uint32_t>(command.n[0]), static_cast<uint32_t>(command.n[1]), static_cast<uint32_t>(command.n[2]), static_cast<uint32_t>(command.n[3])); break;
            case Op::DrawIndexed: target.DrawIndexedInstanced(static_cast<uint32_t>(command.n[0]), static_cast<uint32_t>(command.n[1]), static_cast<uint32_t>(command.n[2]), command.signedValue, static_cast<uint32_t>(command.n[3])); break;
            case Op::BeginOcclusionQuery: target.BeginOcclusionQuery(command.n[0]); break;
            case Op::EndOcclusionQuery: target.EndOcclusionQuery(); break;
            case Op::BeginOcclusionFrame: target.BeginOcclusionFrame(command.n[0], command.n[1]); break;
            case Op::OcclusionDecision: break;
            case Op::BeginGpuTiming: target.BeginGpuTiming(static_cast<GpuTimingStage>(command.n[0])); break;
            case Op::EndGpuTiming: target.EndGpuTiming(static_cast<GpuTimingStage>(command.n[0])); break;
            case Op::DebugMarker: target.SetDebugMarker(command.n[0]); break;
            case Op::Transition: target.TransitionResource(command.mutablePointer, static_cast<ResourceState>(command.n[0]), static_cast<ResourceState>(command.n[1])); break;
            case Op::TextureReadback: target.RequestTextureReadback(static_cast<const IGraphicsTexture*>(command.pointer)); break;
            case Op::TakeTextureReadback:
            {
                std::vector<uint8_t> bytes;
                uint32_t width = 0, height = 0, rowPitch = 0;
                if (target.TakeTextureReadback(bytes, width, height, rowPitch))
                {
                    auto& slot = TextureReadbackSlot::Get();
                    std::lock_guard lock(slot.mutex);
                    slot.bytes = std::move(bytes);
                    slot.width = width; slot.height = height; slot.rowPitch = rowPitch;
                    slot.ready = true;
                }
                break;
            }
            }
        }
        m_replayOcclusionCulled.store(occlusionCulled,
            std::memory_order_release);
    }
public:

    NativePhase GetNativeTimingPhase() const override { return m_phase; }
    void SetNativeTimingPhase(NativePhase phase) override
    { m_phase = phase; Add(Op::NativePhase).n[0] = static_cast<uint64_t>(phase); }
    void SetPipeline(const IPipelineState* pipeline) override { Add(Op::Pipeline).pointer = pipeline; }
    void SetStencilReference(uint32_t reference) override { Add(Op::Stencil).n[0] = reference; }
    void PrepareConstantBuffer(const IGraphicsBuffer* buffer, uint64_t count) override
    { TrackBuffer(buffer); auto& c = Add(Op::PrepareConstants); c.pointer = buffer; c.n[0] = count; }
    void SetConstantBuffer(uint32_t slot, const IGraphicsBuffer* buffer, uint64_t offset = 0) override
    { TrackBuffer(buffer); auto& c = Add(Op::ConstantBuffer); c.pointer = buffer; c.n[0] = slot; c.n[1] = offset; }
    void SetStructuredBuffer(uint32_t slot, const IGraphicsBuffer* buffer) override
    { TrackBuffer(buffer); auto& c = Add(Op::StructuredBuffer); c.pointer = buffer; c.n[0] = slot; }
    bool SetComputePipeline(const IPipelineState* pipeline) override
    { if (!pipeline) return false; Add(Op::ComputePipeline).pointer = pipeline; return true; }
    void SetComputeConstants(const void* data, uint32_t size) override
    {
        auto& c = Add(Op::ComputeConstants);
        if (data && size)
        {
            c.bytes.resize(size);
            std::memcpy(c.bytes.data(), data, size);
        }
        else c.bytes.clear();
    }
    void SetComputeReadBuffer(const IGraphicsBuffer* buffer, uint32_t slot = 0) override
    { TrackBuffer(buffer); auto& c = Add(Op::ComputeRead); c.pointer = buffer; c.n[0] = slot; }
    void SetComputeWriteBuffer(const IGraphicsBuffer* buffer) override
    { TrackBuffer(buffer); Add(Op::ComputeWrite).pointer = buffer; }
    void SetComputeWriteBuffer1(const IGraphicsBuffer* buffer) override
    { TrackBuffer(buffer); Add(Op::ComputeWrite1).pointer = buffer; }
    void SetComputeWriteArena(const IGraphicsBuffer* buffer) override
    { TrackBuffer(buffer); Add(Op::ComputeWriteArena).pointer = buffer; }
    void DispatchCompute(uint32_t x, uint32_t y = 1, uint32_t z = 1) override
    { auto& c = Add(Op::Dispatch); c.n[0] = x; c.n[1] = y; c.n[2] = z; }
    void StorageBarrier(const IGraphicsBuffer* buffer) override
    { TrackBuffer(buffer); Add(Op::StorageBarrier).pointer = buffer; }
    bool BeginComputePass() override { Add(Op::BeginCompute); return true; }
    void EndComputePass() override { Add(Op::EndCompute); }
    void SetSceneDepthCopySupported(bool supported) { m_sceneDepthCopySupported = supported; }
    bool SupportsSceneDepthCopy() const override { return m_sceneDepthCopySupported; }
    void CopySceneDepth(IGraphicsBuffer* destination, uint32_t width, uint32_t height) override
    {
        if (!destination) return;
        TrackBuffer(destination);
        auto& c = Add(Op::CopySceneDepth); c.mutablePointer = destination;
        c.n[0] = width; c.n[1] = height;
    }
    void SetSceneColorCopySupported(bool supported) { m_sceneColorCopySupported = supported; }
    bool SupportsSceneColorCopy() const override { return m_sceneColorCopySupported; }
    void CopySceneColor(IGraphicsBuffer* destination, uint32_t width, uint32_t height) override
    {
        if (!destination) return;
        TrackBuffer(destination);
        auto& c = Add(Op::CopySceneColor); c.mutablePointer = destination;
        c.n[0] = width; c.n[1] = height;
    }
    bool SupportsIndirectDraws() const override { return true; }
    bool DrawInstancesIndirect(const IGraphicsBuffer* buffer, uint64_t offset, bool indexed) override
    { if (!buffer) return false; TrackBuffer(buffer); auto& c = Add(Op::DrawIndirect); c.pointer = buffer; c.n[0] = offset; c.n[1] = indexed; return true; }
    // One command for the whole prepared instance draw (D1 stage 1): the
    // record lives in a side array, the command holds its index.
    void SubmitInstanceDraw(const InstanceDrawCommand& draw, bool submit = true) override
    {
        if (!submit) { IGraphicsContext::SubmitInstanceDraw(draw, false); return; }
        TrackBuffer(draw.constants); TrackBuffer(draw.visible); TrackBuffer(draw.placements);
        TrackBuffer(draw.morphDelta); TrackBuffer(draw.morphWeights); TrackBuffer(draw.vertices);
        if (draw.indices) TrackBuffer(draw.indices);
        if (m_instanceDrawCount == m_instanceDraws.size()) m_instanceDraws.emplace_back();
        m_instanceDraws[m_instanceDrawCount] = draw;
        Add(Op::InstanceDraw).n[0] = m_instanceDrawCount++;
    }
    bool CopyBuffer(const IGraphicsBuffer* source, IGraphicsBuffer* destination, uint64_t size = 0) override
    { if (!source || !destination) return false; TrackBuffer(source); TrackBuffer(destination); auto& c = Add(Op::CopyBuffer); c.pointer = source; c.mutablePointer = destination; c.n[0] = size; return true; }
    bool CopyBufferRegion(const IGraphicsBuffer* source, uint64_t sourceOffset, IGraphicsBuffer* destination,
        uint64_t destinationOffset, uint64_t bytes) override
    { if (!source || !destination || !bytes) return false; TrackBuffer(source); TrackBuffer(destination); auto& c = Add(Op::CopyBufferRegion); c.pointer = source; c.mutablePointer = destination; c.n[0] = sourceOffset; c.n[1] = destinationOffset; c.n[2] = bytes; return true; }
    void SetVertexBuffer(uint32_t slot, const IGraphicsBuffer* buffer, uint32_t stride, uint64_t offset = 0) override
    { TrackBuffer(buffer); auto& c = Add(Op::VertexBuffer); c.pointer = buffer; c.n[0] = slot; c.n[1] = stride; c.n[2] = offset; }
    void SetIndexBuffer(const IGraphicsBuffer* buffer, uint32_t count, uint64_t offset = 0) override
    { TrackBuffer(buffer); auto& c = Add(Op::IndexBuffer); c.pointer = buffer; c.n[0] = count; c.n[1] = offset; }
    void SetTexture(uint32_t slot, const IGraphicsTexture* texture) override
    {
        TrackTexture(texture);
        auto& c = Add(Op::Texture); c.pointer = texture; c.n[0] = slot;
    }
    bool BeginDepthOnlyPass(const IGraphicsTexture* texture, float depth = Depth::ClearValue) override
    {
        if (!texture) return false;
        TrackTexture(texture);
        auto& c = Add(Op::BeginDepthOnlyPass); c.pointer = texture;
        c.f[0] = depth; return true;
    }
    void EndDepthOnlyPass() override { Add(Op::EndDepthOnlyPass); }
    void SetSceneIdPassSupported(bool supported) { m_sceneIdPassSupported = supported; }
    bool BeginSceneIdPass() override
    { if (!m_sceneIdPassSupported) return false; Add(Op::BeginSceneIdPass); return true; }
    bool EndSceneIdPass(IGraphicsBuffer* destination, uint32_t width, uint32_t height) override
    {
        if (!destination) return false;
        TrackBuffer(destination);
        auto& c = Add(Op::EndSceneIdPass); c.mutablePointer = destination;
        c.n[0] = width; c.n[1] = height;
        return true;
    }
    bool BeginColorPass(const IGraphicsTexture* const* targets, uint32_t count, uint32_t slice,
        const IGraphicsTexture* depth) override
    {
        if (!targets || !count || count > 4) return false;
        const IGraphicsTexture* stored[4]{};
        for (uint32_t i = 0; i < count; ++i)
        {
            stored[i] = targets[i];
            TrackTexture(targets[i]);
        }
        TrackTexture(depth);
        auto& c = Add(Op::BeginColorPass);
        c.bytes.resize(sizeof(stored));
        std::memcpy(c.bytes.data(), stored, sizeof(stored));
        c.pointer = depth; c.n[0] = count; c.n[1] = slice;
        return true;
    }
    void EndColorPass() override { Add(Op::EndColorPass); }
    void ClearColorPassRectangle(const ScissorRect& rect, const float* color, float depth) override
    {
        auto& c = Add(Op::ClearColorPassRectangle); c.scissor = rect;
        c.n[0] = color ? 1u : 0u;
        for (int i = 0; i < 4; ++i) c.f[i] = color ? color[i] : 0.f;
        c.f[4] = depth;
    }
    void SetDepthRectangleClearSupported(bool supported) { m_depthRectangleClearSupported=supported; }
    bool SupportsDepthRectangleClear() const override { return m_depthRectangleClearSupported; }
    void ClearDepthRectangle(const ScissorRect& rect,float depth=Depth::ClearValue) override
    { auto& c=Add(Op::ClearDepthRectangle); c.scissor=rect; c.f[0]=depth; }
    void SetViewport(const Viewport& viewport) override { Add(Op::Viewport).viewport = viewport; }
    void SetScissorRect(const ScissorRect& scissor) override { Add(Op::Scissor).scissor = scissor; }
    void Clear(float r, float g, float b, float a, float depth = 1.f) override
    { auto& c = Add(Op::Clear); c.f[0] = r; c.f[1] = g; c.f[2] = b; c.f[3] = a; c.f[4] = depth; }
    void DrawInstanced(uint32_t vertices, uint32_t instances, uint32_t firstVertex = 0, uint32_t firstInstance = 0) override
    { auto& c = Add(Op::Draw); c.n[0] = vertices; c.n[1] = instances; c.n[2] = firstVertex; c.n[3] = firstInstance; }
    void DrawIndexedInstanced(uint32_t indices, uint32_t instances, uint32_t firstIndex = 0, int32_t baseVertex = 0, uint32_t firstInstance = 0) override
    { auto& c = Add(Op::DrawIndexed); c.n[0] = indices; c.n[1] = instances; c.n[2] = firstIndex; c.signedValue = baseVertex; c.n[3] = firstInstance; }
    bool BeginOcclusionFrame(uint64_t viewId, uint64_t signature) override
    { auto& c = Add(Op::BeginOcclusionFrame); c.n[0] = viewId; c.n[1] = signature; return true; }
    bool IsOccluded(uint64_t objectId) override
    { Add(Op::OcclusionDecision).n[0] = objectId; return false; }
    void BeginOcclusionQuery(uint64_t id) override { Add(Op::BeginOcclusionQuery).n[0] = id; }
    void EndOcclusionQuery() override { Add(Op::EndOcclusionQuery); }
    void BeginGpuTiming(GpuTimingStage stage) override { Add(Op::BeginGpuTiming).n[0] = static_cast<uint64_t>(stage); }
    void EndGpuTiming(GpuTimingStage stage) override { Add(Op::EndGpuTiming).n[0] = static_cast<uint64_t>(stage); }
    void SetDebugMarker(uint64_t tag) override { Add(Op::DebugMarker).n[0] = tag; }
    void TransitionResource(void* resource, ResourceState before, ResourceState after) override
    { auto& c = Add(Op::Transition); c.mutablePointer = resource; c.n[0] = static_cast<uint64_t>(before); c.n[1] = static_cast<uint64_t>(after); }
    // Debug readback (IGraphicsContext): replayed on the backend; the bytes come
    // back through TextureReadbackSlot once a replay has taken them.
    bool RequestTextureReadback(const IGraphicsTexture* texture) override
    { if (!texture) return false; Add(Op::TextureReadback).pointer = texture; return true; }
    bool TakeTextureReadback(std::vector<uint8_t>& bytes, uint32_t& width, uint32_t& height,
        uint32_t& rowPitch) override
    {
        Add(Op::TakeTextureReadback);
        auto& slot = TextureReadbackSlot::Get();
        std::lock_guard lock(slot.mutex);
        if (!slot.ready) return false;
        slot.ready = false;
        bytes = std::move(slot.bytes);
        width = slot.width; height = slot.height; rowPitch = slot.rowPitch;
        return true;
    }
    void* GetNativeHandle() const override { return nullptr; }

private:
    static bool BatchBarriers()
    {
        static const bool enabled = [] { const char* v = std::getenv("ENGINE_BATCH_BARRIERS"); return !(v && v[0] == '0'); }();
        return enabled;
    }
    // ENGINE_REPLAY_PROFILE=1 (diagnostics): time per command op over all replays, printed to
    // stderr at exit, to find what a backend's replay spends its time on.
    struct ReplayProfile
    {
        static constexpr size_t Ops = 64;
        std::atomic<uint64_t> nanoseconds[Ops]{};
        std::atomic<uint64_t> counts[Ops]{};
        static bool Enabled()
        {
            static const bool enabled = [] { const char* v = std::getenv("ENGINE_REPLAY_PROFILE"); return v && v[0] == '1'; }();
            return enabled;
        }
        static ReplayProfile& Get() { static ReplayProfile profile; return profile; }
        void Add(size_t op, uint64_t ns)
        {
            nanoseconds[op % Ops].fetch_add(ns, std::memory_order_relaxed);
            counts[op % Ops].fetch_add(1, std::memory_order_relaxed);
        }
        ~ReplayProfile()
        {
            for (size_t op = 0; op < Ops; ++op)
                if (const uint64_t count = counts[op].load())
                    std::fprintf(stderr, "[ReplayProfile] op %2zu: %10.1f ms over %9llu calls (%.2f us each)\n",
                        op, nanoseconds[op].load() / 1e6, static_cast<unsigned long long>(count),
                        nanoseconds[op].load() / 1e3 / double(count));
        }
    };
    enum class Op : uint8_t
    {
        NativePhase, Pipeline, Stencil, PrepareConstants, ConstantBuffer,
        StructuredBuffer, ComputePipeline, ComputeConstants, ComputeRead,
        ComputeWrite, ComputeWrite1, ComputeWriteArena, Dispatch, StorageBarrier, BeginCompute, EndCompute, CopySceneDepth, CopySceneColor,
        DrawIndirect, CopyBuffer, CopyBufferRegion, VertexBuffer, IndexBuffer, Texture,
        BeginDepthOnlyPass, EndDepthOnlyPass, BeginSceneIdPass, EndSceneIdPass,
        ClearDepthRectangle, Viewport, Scissor, Clear,
        BeginColorPass, EndColorPass, ClearColorPassRectangle,
        Draw, DrawIndexed, BeginOcclusionFrame, OcclusionDecision,
        BeginOcclusionQuery, EndOcclusionQuery,
        BeginGpuTiming, EndGpuTiming, Transition, DebugMarker, TextureReadback, TakeTextureReadback,
        InstanceDraw, SubPacket
    };
    struct Command
    {
        Op op{};
        const void* pointer = nullptr;
        void* mutablePointer = nullptr;
        uint64_t n[4]{};
        int32_t signedValue = 0;
        float f[5]{};
        Viewport viewport{};
        ScissorRect scissor{};
        std::vector<uint8_t> bytes;
    };
    Command& Add(Op op)
    {
        if (m_commandCount == m_commands.size()) m_commands.emplace_back();
        auto& command = m_commands[m_commandCount++];
        // Every operation setter supplies all fields consumed by its replay
        // case. Reuse the record and its byte-vector allocation after Reset.
        command.op = op;
        return command;
    }
    // A resource stamped with this packet's id is in its seen-set already:
    // repeat binds skip the hash insert (3.6 % of the city's simulation thread,
    // 2026-12-05). Packets recording in parallel may overwrite each other's
    // stamp; the set still dedupes then.
    static uint64_t NextTrackId()
    {
        static std::atomic<uint64_t> ids{0};
        return ++ids;
    }
    void TrackBuffer(const IGraphicsBuffer* buffer)
    {
        // The last few buffers tracked: a draw rebinds mostly the same ones,
        // and this skips touching their memory.
        for (const auto* recent : m_recentBuffers) if (recent == buffer) return;
        m_recentBuffers[m_recentBuffer++ & 3u] = buffer;
        // The stamp keeps one reference per packet; a buffer tracked by two
        // packets recording at once can be kept twice, which is harmless.
        if (buffer && buffer->MarkPacketTracked(m_trackId))
            if (auto owner = buffer->weak_from_this().lock())
                m_sharedBuffers.push_back(std::move(owner));
    }
    void TrackTexture(const IGraphicsTexture* texture)
    {
        if (texture && texture->MarkPacketTracked(m_trackId))
            if (auto owner = texture->weak_from_this().lock())
                m_ownedTextures.push_back(std::move(owner));
    }
    uint64_t m_trackId = NextTrackId();
    const IGraphicsBuffer* m_recentBuffers[4]{};
    uint32_t m_recentBuffer = 0;
    std::vector<Command> m_commands;
    size_t m_commandCount = 0;
    std::vector<InstanceDrawCommand> m_instanceDraws;
    size_t m_instanceDrawCount = 0;
    std::vector<std::unique_ptr<IGraphicsBuffer>> m_ownedBuffers;
    std::vector<std::shared_ptr<const IGraphicsBuffer>> m_sharedBuffers;
    std::vector<std::shared_ptr<const IGraphicsTexture>> m_ownedTextures;
    std::vector<std::shared_ptr<const GraphicsCommandPacket>> m_children;
    NativePhase m_phase = NativePhase::Other;
    bool m_depthRectangleClearSupported=false;
    bool m_sceneDepthCopySupported = false;
    bool m_sceneColorCopySupported = false;
    bool m_sceneIdPassSupported = false;
    mutable std::atomic<uint32_t> m_replayOcclusionCulled{0};
};

// Single producer. Submitted frames must retain packets until GPU completion;
// reader ownership then prevents recycling while replay or the GPU still uses
// their resources. Each pass can keep a pool to preserve its command layout.
class GraphicsCommandPacketPool
{
public:
    std::shared_ptr<GraphicsCommandPacket> Acquire()
    {
        for (auto& packet : m_packets)
            if (packet.use_count() == 1)
            {
                packet->Reset();
                return packet;
            }
        auto packet = std::make_shared<GraphicsCommandPacket>();
        if (m_packets.size() < 8) m_packets.push_back(packet);
        return packet;
    }
private:
    std::vector<std::shared_ptr<GraphicsCommandPacket>> m_packets;
};
}
