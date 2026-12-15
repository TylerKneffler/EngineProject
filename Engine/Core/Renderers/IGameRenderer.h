#pragma once
#include "Core/Renderers/IRenderer.h"
#include "Core/Graphics/IGraphicsContext.h"
#include <memory>


namespace Engine::Graphics { class GraphicsCommandPacket; }
namespace Engine::Renderers
{
// ---------------------------------------------------------------------------
// IGameRenderer — Abstract interface for game renderers.
//
// A game renderer typically renders every frame unconditionally (v-synced or
// uncapped depending on settings). It provides per-frame setup/teardown methods
// that the game loop calls in sequence:
//   - BeginFrame()  prepare GPU work (reset allocators, transition targets, etc.)
//   - [draw calls]  caller issues draw commands
//   - EndFrame()    submit work, present, synchronize
// ---------------------------------------------------------------------------
class IGameRenderer : public IRenderer
{
public:
    virtual ~IGameRenderer() = default;

    // Prepare the renderer for a new frame. Called once per game tick before
    // any draw commands. Must be paired with a corresponding EndFrame().
    virtual void BeginFrame() = 0;

    // Pipelined recording (renderers that support it): the next frame's
    // commands are recorded while the previous frame replays. BeginRecording
    // is called on the recording side instead of waiting for that replay; it
    // waits only until the GPU has finished the frame that last used the
    // recording slot it hands out. BeginFrame then runs on the render thread
    // right before the replay. Every BeginRecording is followed by exactly one
    // BeginFrame/EndFrame, in order.
    virtual bool SupportsPipelinedRecording() const { return false; }
    virtual void BeginRecording() {}
    // Recording slots BeginRecording rotates through (2 by default, at most
    // 3), set before the first frame. The game's pipelined frame (todo.md B1)
    // records a frame one frame later, so a slot is reused while the frame
    // before it may still be on the GPU unless there are three.
    virtual void SetRecordingSlotCount(uint32_t) {}

    // Finish recording the current frame: execute command lists, present
    // buffers to screen, and synchronize GPU/CPU state. Must follow a
    // corresponding BeginFrame().
    virtual void EndFrame() = 0;

    // Size the scene renders at, which a renderer with an internal render
    // scale keeps below the output (GetWidth/GetHeight) and upscales in
    // post-processing. Scene views record with this viewport size.
    virtual uint32_t GetRenderWidth() const { return GetWidth(); }
    virtual uint32_t GetRenderHeight() const { return GetHeight(); }
    // Applies an internal render scale (0.5-1) between frames, recreating
    // size-dependent targets as needed; renderers without one ignore it.
    // Call with no frame in flight, as for Resize.
    virtual void ApplyRenderScale(float) {}
    // Present on the display's refresh (no tearing) instead of uncapped.
    // Call before Init: Vulkan chooses its present mode with the swapchain.
    virtual void SetVsync(bool) {}

    // Create a graphics context bound to the renderer's current frame command
    // stream. Call after BeginFrame() and before EndFrame().
    virtual std::unique_ptr<Engine::Graphics::IGraphicsContext> CreateFrameGraphicsContext() = 0;
    // Called on a recording worker after BeginFrame. The render owner joins
    // that worker and calls SubmitWorkerCommands before Clear/scene replay.
    virtual bool RecordWorkerCommands(const Engine::Graphics::GraphicsCommandPacket&) { return false; }
    virtual bool SupportsWorkerCommands() const { return false; }
    virtual void SetWorkerRecordingEnabled(bool) {}
    virtual void SubmitWorkerCommands() {}

    // Monotonic GPU completion watermark for resources retired after EndFrame.
    // Poll only on the renderer's owning thread. Token zero means no submission.
    virtual uint64_t GetSubmittedFrameToken() const = 0;
    virtual bool IsFrameComplete(uint64_t token) = 0;

    // Optional frame-accurate readback for standalone diagnostics.
    virtual void RequestSceneCapture() {}
    // Pixels are RGBA8, width x height of the scene image actually captured
    // (the render size, which need not match the window).
    virtual bool ReadSceneCaptureRGBA(std::vector<uint8_t>&, uint32_t& /*width*/,
        uint32_t& /*height*/) { return false; }
    // Non-stalling captures for real-speed diagnostics: the next EndFrame
    // copies the composed frame into one of a ring of readback buffers,
    // tagged; TakeAsyncSceneCapture returns the oldest copy whose GPU work has
    // finished, without waiting, so frames stay in flight as in play.
    // Request returns false when the renderer has no async path.
    virtual bool RequestAsyncSceneCapture(uint64_t /*tag*/) { return false; }
    virtual bool TakeAsyncSceneCapture(std::vector<uint8_t>& /*rgba*/, uint32_t& /*width*/,
        uint32_t& /*height*/, uint64_t& /*tag*/) { return false; }
    // Captures requested but not yet taken.
    virtual uint32_t PendingAsyncSceneCaptures() const { return 0; }

    // Screen-space UI for the next EndFrame: replayed on the presented image
    // right after post-processing composes it (before captures copy it), at
    // the output size, so TAA, FXAA, bloom, tone mapping and render-scale
    // upscaling never touch it. Its pipelines use SetPresentationTarget and
    // it sets its own viewport. Cleared by EndFrame; the caller keeps the
    // packet alive until the frame's GPU work completes.
    void SetOverlayCommands(std::shared_ptr<const Engine::Graphics::GraphicsCommandPacket> commands)
    { m_overlayCommands = std::move(commands); }

protected:
    // EndFrame: takes the overlay for this frame (empty when none was set).
    std::shared_ptr<const Engine::Graphics::GraphicsCommandPacket> TakeOverlayCommands()
    { return std::move(m_overlayCommands); }

private:
    std::shared_ptr<const Engine::Graphics::GraphicsCommandPacket> m_overlayCommands;
};
}
