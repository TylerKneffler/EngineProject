#pragma once
#if defined(ENGINE_VULKAN_ENABLED)

#include "Core/Renderers/Vulkan/VulkanCommon.h"
#include "Core/Graphics/PostProcess.h"
#include <array>

namespace Engine::Renderers
{
class VulkanPostProcess
{
public:
    ~VulkanPostProcess();
    void Init(VkPhysicalDevice physicalDevice, VkDevice device,
        VkRenderPass sceneRenderPass, VkRenderPass outputRenderPass,
        uint32_t width, uint32_t height);
    void Resize(uint32_t width, uint32_t height);
    void BeginScene(VkCommandBuffer command, const float clearColor[4]);
    void EndScene(VkCommandBuffer command);
    // Records the bloom passes (outside any render pass) before beginning
    // the output render pass and drawing the compose triangle.
    void BeginComposition(VkCommandBuffer command, VkFramebuffer output,
        uint32_t width, uint32_t height, const float clearColor[4]);
    void EndComposition(VkCommandBuffer command);
    VkImage GetSceneColor() const { return m_sceneColor.image; }

private:
    void CreateImages(uint32_t width, uint32_t height);
    void DestroyImages();
    // Bloom chain from the scene; with a lens flare, also that (reading
    // exposure target `exposure`). Skips the upsampling without bloom.
    void RenderBloom(VkCommandBuffer command, const Engine::Graphics::PostProcessSettings& settings,
        uint32_t exposure);
    void CreateExposureImages();
    void DestroyExposureImages();
    // Meters the scene (outside any render pass); returns the exposure target
    // it wrote.
    uint32_t RenderExposure(VkCommandBuffer command,
        const Engine::Graphics::PostProcessSettings& settings);
    VkPipeline CreatePipeline(VkShaderModule vertex, VkShaderModule fragment,
        VkRenderPass renderPass, bool additive);
    // TAA (TemporalResolvePS, outside any render pass): blends the scene with
    // its reprojected history into the other history image, then copies the
    // result over the scene, which bloom, exposure and compose then read.
    void RenderTemporal(VkCommandBuffer command, const Engine::Graphics::PostProcessSettings& settings);
    // Depth of field (DepthOfFieldPS): scene and depth into the history image
    // TAA no longer needs this frame, then copied over the scene.
    void RenderDepthOfField(VkCommandBuffer command, const Engine::Graphics::PostProcessSettings& settings);
    // The same at half resolution (DofPrefilterPS .. DofGatherPS), composited
    // over the scene; `focus` is the focus target to read.
    void RenderHalfDepthOfField(VkCommandBuffer command, const Engine::Graphics::PostProcessSettings& settings,
        uint32_t focus);
    // One full-screen pass into its own target.
    void DrawPass(VkCommandBuffer command, VkPipeline pipeline, VkFramebuffer framebuffer,
        uint32_t width, uint32_t height, VkDescriptorSet set,
        const Engine::Graphics::PostProcessConstants& constants);
    // Points the next compose sets at this frame's lens dirt texture.
    void UpdateLensDirt(const Engine::Graphics::PostProcessSettings& settings);
    // Auto focus easing (DofFocusPS) into the 1x1 focus target the depth of
    // field set then reads; returns that set.
    VkDescriptorSet RenderDofFocus(VkCommandBuffer command, const Engine::Graphics::PostProcessSettings& settings);
    // Camera motion blur (MotionBlurPS), the same shape as depth of field.
    void RenderMotionBlur(VkCommandBuffer command, const Engine::Graphics::PostProcessSettings& settings);
    // The shared shape of both: a full-screen pass reading the scene (and
    // its depth, moved to the read-only layout and back) into history
    // image `target`, copied over the scene colour.
    void RenderSceneToHistory(VkCommandBuffer command, VkPipeline pipeline, VkDescriptorSet set,
        uint32_t target, const Engine::Graphics::PostProcessConstants& constants);
    // History images start undefined: clears them into the shader-read
    // layout once.
    void PrepareHistoryImages(VkCommandBuffer command);
    VkPhysicalDevice m_physicalDevice = VK_NULL_HANDLE;
    VkDevice m_device = VK_NULL_HANDLE;
    VkRenderPass m_sceneRenderPass = VK_NULL_HANDLE;
    VkRenderPass m_sceneLoadPass = VK_NULL_HANDLE;
    VkRenderPass m_outputRenderPass = VK_NULL_HANDLE;
    // Bloom levels: cleared for downsampling, loaded for additive upsampling.
    VkRenderPass m_bloomClearPass = VK_NULL_HANDLE;
    VkRenderPass m_bloomLoadPass = VK_NULL_HANDLE;
    VulkanImageResource m_sceneColor;
    VulkanImageResource m_depth;
    VulkanImageResource m_bloom;
    std::array<VkImageView, Engine::Graphics::MaxBloomLevels> m_bloomViews{};
    std::array<VkFramebuffer, Engine::Graphics::MaxBloomLevels> m_bloomFramebuffers{};
    uint32_t m_bloomLevels = 0;
    VkFramebuffer m_sceneFramebuffer = VK_NULL_HANDLE;
    VkSampler m_sampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_descriptorLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_descriptorPool = VK_NULL_HANDLE;
    // Binding 0 = scene: the first downsample and exposure metering.
    VkDescriptorSet m_descriptorSet = VK_NULL_HANDLE;
    // Compose set [exposure][dirt]: binding 0 = scene, 2 = bloom level 0, 3 =
    // exposure target, 4 = lens dirt, 5 = lens flare. A new dirt texture goes
    // into the next dirt slot, as frames in flight still read the others.
    static constexpr uint32_t LensDirtSlots = 4;
    // PostProcess.hlsl bindings: sampler 1, images the rest.
    static constexpr uint32_t BindingCount = 6;
    std::array<std::array<VkDescriptorSet, LensDirtSlots>, 2> m_composeSets{};
    std::array<std::shared_ptr<Engine::Graphics::IGraphicsTexture>, LensDirtSlots> m_lensDirt{};
    uint32_t m_lensDirtSlot = 0;
    // Lens flare target, a quarter of the scene; set i reads the bloom level
    // it is made from and exposure i.
    VulkanImageResource m_flare;
    VkFramebuffer m_flareFramebuffer = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, 2> m_flareSets{};
    VkPipeline m_flarePipeline = VK_NULL_HANDLE;
    // Half-resolution depth of field targets: prefiltered scene, gather (half
    // size), blur per tile, the same dilated. Composite set i reads focus i.
    enum DofTarget : uint32_t { DofPrefilter, DofGather, DofTile, DofDilated, DofTargetCount };
    std::array<VulkanImageResource, DofTargetCount> m_dofImages{};
    std::array<VkFramebuffer, DofTargetCount> m_dofFramebuffers{};
    std::array<VkPipeline, DofTargetCount> m_dofPipelines{};
    VkPipeline m_dofCompositePipeline = VK_NULL_HANDLE;
    VkDescriptorSet m_dofTileSet = VK_NULL_HANDLE, m_dofDilateSet = VK_NULL_HANDLE,
        m_dofGatherSet = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, 2> m_dofCompositeSets{};
    // Binding 0 = bloom level k, for passes that read level k.
    std::array<VkDescriptorSet, Engine::Graphics::MaxBloomLevels> m_bloomSets{};
    // Auto exposure (Graphics/PostProcess.h): log-luminance map and
    // histogram (HDR format) and two 1x1 RGBA32F exposure targets that
    // alternate frames. Size-independent; created once.
    VulkanImageResource m_exposureMap;
    VulkanImageResource m_exposureHistogram;
    std::array<VulkanImageResource, 2> m_exposure{};
    VkFramebuffer m_exposureMapFramebuffer = VK_NULL_HANDLE;
    VkFramebuffer m_exposureHistogramFramebuffer = VK_NULL_HANDLE;
    std::array<VkFramebuffer, 2> m_exposureFramebuffers{};
    VkRenderPass m_exposurePass = VK_NULL_HANDLE; // RGBA32F, cleared
    // Binding 0 = exposure map (histogram pass); adapt set i: binding 0 =
    // histogram, binding 2 = exposure 1 - i (history), writes exposure i.
    VkDescriptorSet m_exposureMapSet = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, 2> m_adaptSets{};
    VkPipeline m_exposureLuminancePipeline = VK_NULL_HANDLE;
    VkPipeline m_exposureHistogramPipeline = VK_NULL_HANDLE;
    VkPipeline m_exposureAdaptPipeline = VK_NULL_HANDLE;
    Engine::Graphics::ExposureState m_exposureState;
    // Exposure images start undefined; the first composition clears them
    // into the shader-read layout every descriptor set expects.
    bool m_exposureImagesReady = false;
    VkPipelineLayout m_pipelineLayout = VK_NULL_HANDLE;
    VkPipeline m_pipeline = VK_NULL_HANDLE;
    VkPipeline m_bloomDownsamplePipeline = VK_NULL_HANDLE;
    VkPipeline m_bloomUpsamplePipeline = VK_NULL_HANDLE;
    // TAA history: two scene-sized HDR images alternating frames. Temporal set
    // i: binding 0 = scene, binding 2 = history i, binding 3 = scene depth
    // (depth aspect, read-only layout); it writes history 1 - i.
    std::array<VulkanImageResource, 2> m_history{};
    std::array<VkFramebuffer, 2> m_historyFramebuffers{};
    std::array<VkDescriptorSet, 2> m_temporalSets{};
    VkImageView m_depthSampleView = VK_NULL_HANDLE;
    VkPipeline m_temporalPipeline = VK_NULL_HANDLE;
    // Depth of field set i: binding 0 = scene, binding 2 = focus i, binding
    // 3 = scene depth; writes the free history. Set 0 also serves motion
    // blur (which ignores binding 2).
    std::array<VkDescriptorSet, 2> m_depthOfFieldSets{};
    VkPipeline m_depthOfFieldPipeline = VK_NULL_HANDLE;
    VkPipeline m_motionBlurPipeline = VK_NULL_HANDLE;
    // Auto focus: two 1x1 RGBA32F targets alternating frames (r = eased
    // focus distance). Focus set i: binding 2 = focus 1 - i (history),
    // binding 3 = scene depth; writes focus i.
    std::array<VulkanImageResource, 2> m_focus{};
    std::array<VkFramebuffer, 2> m_focusFramebuffers{};
    std::array<VkDescriptorSet, 2> m_focusSets{};
    VkPipeline m_dofFocusPipeline = VK_NULL_HANDLE;
    uint32_t m_focusIndex = 0;
    bool m_focusValid = false;
    uint32_t m_historyIndex = 0;
    bool m_historyValid = false;
    // History images start undefined; cleared into the shader-read layout
    // before the first resolve reads one.
    bool m_historyImagesReady = false;
    bool m_composeImagesReady = false;   // bloom and flare
    uint32_t m_width = 0, m_height = 0;
};
}
#endif
