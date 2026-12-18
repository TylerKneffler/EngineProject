#pragma once

#include <cstdint>
#include <memory>
#include <future>
#include <string>
#include <vector>

#include "Core/Graphics/IGraphicsTexture.h"
#include "Core/Rendering/Textures/TextureStreamingPolicy.h"
#include <array>
#include <atomic>

namespace Engine::Graphics { class IGraphicsProvider; }

namespace Engine::Components
{
class Texture : public std::enable_shared_from_this<Texture>
{
public:
    using IGraphicsProvider = Engine::Graphics::IGraphicsProvider;
    using IGraphicsTexture = Engine::Graphics::IGraphicsTexture;
    using GraphicsTextureFormat = Engine::Graphics::GraphicsTextureFormat;

    static std::shared_ptr<Texture> Acquire(
        const std::string& path, bool srgb = true);
    // Worker-owned CPU decoding, independent of cached/live render textures.
    // Thumbnails sample only the base level and do not need a mip chain.
    static std::shared_ptr<Texture> DecodeDetached(
        const std::string& path, bool srgb = true);
    // Discard decoded/GPU data for a generated asset that was overwritten.
    // Existing shared references will lazily reload it on the next Prepare.
    static void Invalidate(const std::string& path);
    // A texture whose pixels are generated in memory (e.g. the physical sky
    // panorama). `pixels` holds the whole mip chain, mip 0 first; `key` names
    // it for caches (EnvironmentMap) and diagnostics. Upload it with
    // PrepareImmediate; the CPU pixels are kept for environment lighting.
    static std::shared_ptr<Texture> CreateFromPixels(std::string key, uint32_t width,
        uint32_t height, uint32_t mipLevels, GraphicsTextureFormat format,
        std::vector<uint8_t> pixels, bool srgb);

    bool Load();
    // Discards CPU/GPU copies so a rewritten generated texture is visible on
    // the next Prepare call.
    void Reload();
    // Replaces the decoded RGBA8 image during an editor paint stroke. The
    // caller persists the pixels separately when the stroke is committed.
    bool SetPreviewPixels(const std::vector<uint8_t>& rgba);
    bool Prepare(IGraphicsProvider* graphicsProvider);
    // Startup-only path for resources required before the first frame.
    bool PrepareImmediate(IGraphicsProvider* graphicsProvider);
    // Schedule CPU decoding; publication is pumped on the graphics owner.
    void QueuePrepare(IGraphicsProvider* graphicsProvider);
    static void PublishQueued(IGraphicsProvider* graphicsProvider, size_t maxUploads = 2);
    static void ConfigureStreaming(const Engine::Rendering::TextureStreamingSettings& settings);
    struct StreamingSnapshot
    {
        uint64_t budgetBytes=0, requestedBytes=0, allocatedBytes=0, retiredBytes=0, pinnedBytes=0;
        uint64_t stagingBytes=0, uploadBytes=0, evictions=0, unmet=0, blocked=0, frame=0;
        std::array<uint64_t,32> demandMips{}, residentMips{};
    };
    static StreamingSnapshot GetStreamingSnapshot();
    struct StreamingTextureInfo
    {
        std::string path;
        uint32_t width=0,height=0,levels=0,residentMip=0,demandMip=0;
        bool managed=false,queued=false,failed=false;
    };
    // Graphics-owner diagnostic inventory, keyed by path and color-space identity.
    static std::vector<StreamingTextureInfo> GetStreamingInventory();
    static void StreamFrame(IGraphicsProvider* provider);
    // Called for every submitted color/shadow view, outside material caches.
    // pixelsPerUvRepeat picks the mip the surface needs; screenCoverage (the
    // fraction of the view the surface covers, summed over requests) ranks
    // textures when the budget is short: mips go first where they show least.
    // A negative coverage means unknown and counts as the whole screen.
    void RequestMipFootprint(float pixelsPerUvRepeat, float screenCoverage = -1.f);
    static void RequestGraphicsFootprint(const IGraphicsTexture*, float pixelsPerUvRepeat,
        float screenCoverage = -1.f);
    uint32_t GetResidentFirstMip() const { return m_residentFirstMip; }
    uint32_t GetDemandFirstMip() const { return m_demandFirstMip; }
    void RetainPixelsForCpu() { m_retainPixelsForCpu = true; }

    const std::string& GetFilePath() const { return m_filePath; }
    uint32_t GetWidth() const { return m_width; }
    uint32_t GetHeight() const { return m_height; }
    uint32_t GetMipLevels() const { return m_mipLevels; }
    GraphicsTextureFormat GetFormat() const { return m_format; }
    bool HasPixels() const { return !m_pixels.empty(); }
    // The file could not be read or decoded; Prepare keeps returning false.
    bool HasLoadFailed() const { return m_decodeFailed; }
    // Decode on demand for editor tools after the render upload has released
    // its CPU copy. Always RGBA8 (or RGBA32F), even when the GPU copy is BC.
    const std::vector<uint8_t>& GetPixels() const;
    bool IsSrgb() const { return m_srgb; }
    const IGraphicsTexture* GetGraphicsTexture() const { return m_graphicsTexture.get(); }
    // Shared ownership, for a frame's draw data that outlives a swap (UI draw list).
    std::shared_ptr<IGraphicsTexture> GetGraphicsTextureOwner() const { return m_graphicsTexture; }
    bool IsPreparedFor(const IGraphicsProvider* provider) const
    {
        return provider && !m_forceFull && m_preparedProvider==provider && m_graphicsTexture &&
            m_graphicsTexture->GetNativeHandle();
    }

private:
    explicit Texture(std::string path, bool srgb)
        : m_filePath(std::move(path)), m_srgb(srgb) {}
    void InvalidateCache();
    bool IsStreamable() const;
    bool UploadMipTail(IGraphicsProvider*, uint32_t firstMip, bool replacement);

    std::string m_filePath;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
    uint32_t m_mipLevels = 0;
    std::vector<uint8_t> m_pixels;
    GraphicsTextureFormat m_format = GraphicsTextureFormat::Rgba8;
    bool m_srgb = true;
    bool m_generateMips = true;
    // Decode to RGBA8 even when the source holds GPU block-compressed data.
    bool m_cpuRgba = false;
    mutable std::shared_ptr<Texture> m_cpuCopy;
    bool m_retainPixelsForCpu = false;
    IGraphicsProvider* m_preparedProvider = nullptr;
    std::shared_ptr<IGraphicsTexture> m_graphicsTexture;
    std::future<std::shared_ptr<Texture>> m_decode;
    bool m_queued = false;
    IGraphicsProvider* m_queuedProvider = nullptr;
    bool m_decodeFailed = false;
    uint64_t m_generation = 0;
    std::atomic<float> m_projectedPixels{0.f};
    std::atomic<float> m_screenCoverage{0.f};
    uint32_t m_residentFirstMip = 0, m_demandFirstMip = 0, m_pendingFirstMip = 0;
    uint32_t m_targetFirstMip = 0;
    uint32_t m_fallbackFirstMip = 0;
    Engine::Rendering::TextureMipHistory m_mipHistory;
    std::shared_ptr<IGraphicsTexture> m_fallbackTexture, m_pendingTexture;
    std::future<std::shared_ptr<Texture>> m_streamDecode;
    std::shared_ptr<Texture> m_streamDecoded;
    bool m_managed = false;
    bool m_forceFull = false, m_budgetDenied = false;
    std::vector<uint64_t> m_mipAllocations;
};
}
