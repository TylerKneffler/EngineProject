#pragma once
#include <filesystem>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>

namespace Engine::Graphics
{
class IGraphicsTexture;

struct PostProcessSettings
{
    float exposure = 1.0f;
    uint32_t toneMapping = 1;
    // Fraction of the blurred bloom chain mixed into the HDR image. Zero
    // skips the bloom passes entirely.
    float bloomIntensity = 0.f;
    bool colorGrading = false;
    float shadowTint[3] = { 1.f, 1.f, 1.f };
    float highlightTint[3] = { 1.f, 1.f, 1.f };
    float gradingBalance = 0.f;
    float gradingContrast = 1.f;
    float gradingSaturation = 1.f;
    // Auto exposure (eye adaptation): the scene's log-luminance histogram,
    // trimmed to the [lowPercent, highPercent] range, gives its average
    // brightness; `exposure` above becomes compensation on top of mapping
    // that average to mid grey. EVs are log2 luminance, clamped to
    // [minEv, maxEv]. Speeds are in 1/s toward a brighter (up) or darker
    // (down) scene.
    bool autoExposure = false;
    float autoExposureMinEv = -8.f;
    float autoExposureMaxEv = 4.f;
    float autoExposureSpeedUp = 3.f;
    float autoExposureSpeedDown = 1.f;
    float autoExposureLowPercent = 0.5f;
    float autoExposureHighPercent = 0.95f;
    // 0-1: metering weight toward the lower part of the frame (SceneSettings
    // AutoExposureSettings::groundWeight).
    float autoExposureGroundWeight = 0.f;
    // FXAA in the compose pass (Model::AntiAliasingSettings). Off by default
    // so offline paths (video export) keep their own settings.
    bool fxaa = false;
    float fxaaSubpixel = 0.75f;
    float fxaaEdgeThreshold = 0.125f;
    // Temporal anti-aliasing, filled per view by the scene renderer: the
    // camera was jittered, and taaReprojection (row-major) maps this frame's
    // clip position (NDC x, y, device depth, 1) to the previous frame's clip
    // space (unjittered). History is unusable after a cut or resize.
    bool taa = false;
    bool taaHistoryValid = false;
    float taaFeedback = 0.9f;
    float taaMotionFeedback = 0.6f; // RenderingEffectsSettings::taaMotionFeedback
    float taaSharpen = 0.f; // compose unsharp mask after TAA
    bool taaFastSettle = true; // RenderingEffectsSettings::taaFastSettle
    float taaStillClip = 1.25f; // RenderingEffectsSettings::taaStillClip
    float taaStillFeedback = 0.75f; // RenderingEffectsSettings::taaStillFeedback
    float taaStillFloor = 0.f; // RenderingEffectsSettings::taaStillFloor
    float taaReprojection[16] = { 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f,
        0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f };
    // This frame's sub-pixel jitter in render pixels (x right, y down): the
    // scene pixel centred at p shows the unjittered image at p - jitter.
    // Temporal upscaling (render size below the output) places each sample
    // by it.
    float taaJitter[2] = {};
    // Lens imperfections in the compose pass (Model::CameraEffectsSettings);
    // all zero is off, which offline paths (video export) keep.
    float vignetteIntensity = 0.f;
    float vignetteFalloff = 2.f;
    float grainIntensity = 0.f;
    float grainSize = 1.f;
    float chromaticAberration = 0.f;
    // Depth of field (DepthOfFieldPS), after TAA and before bloom, filled per
    // view by the scene renderer. Needs single-sample scene depth.
    bool depthOfField = false;
    float dofFocusDistance = 10.f; // metres; <= 0 focuses on the screen centre
    float dofFocalLength = 0.05f;  // metres
    float dofFNumber = 8.f;
    float dofSensorHeight = 0.024f; // metres
    float dofMaxRadius = 0.04f;     // share of the image height
    uint32_t dofSamples = 48;
    // Auto focus (dofFocusDistance <= 0) eases toward the centre depth at
    // this rate (1/s; 0 snaps), over dofFocusDeltaSeconds since the last
    // frame. DofFocusPS keeps the eased distance in a 1x1 target per
    // renderer.
    float dofFocusSpeed = 4.f;
    float dofFocusDeltaSeconds = 0.f;
    // Bokeh: aperture blades (0 round, 3..16 a polygon) and their rotation
    // in radians.
    uint32_t dofApertureBlades = 0;
    float dofBladeRotation = 0.f;
    // Camera motion blur (MotionBlurPS), after depth of field, filled per
    // view by the scene renderer. motionReprojection (row-major) maps this
    // frame's (NDC x, y, device depth, 1) to the previous frame's clip space,
    // like taaReprojection but unjittered and kept without TAA;
    // motionBlurScale is the share of the frame's motion the shutter sees
    // (exposure time / frame time * strength).
    bool motionBlur = false;
    float motionBlurScale = 0.f;
    float motionBlurMaxRadius = 0.04f; // share of the image height
    uint32_t motionBlurSamples = 12;
    float motionReprojection[16] = { 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f,
        0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f };
    // View depth from reverse-Z device depth d: w = B / (d - A), (A, B).
    float depthReconstruct[2] = {};
    // Depth of field gathers at half resolution and composites at full
    // (PostEffectsSettings::depthOfFieldHalfResolution); false gathers every
    // output pixel in one pass (DepthOfFieldPS).
    bool dofHalfResolution = true;
    // Lens flare (LensFlarePS) from the bloom chain, added in compose;
    // intensity 0 is off. Threshold is in exposed brightness (1 = white).
    float lensFlareIntensity = 0.f;
    float lensFlareThreshold = 2.f;
    uint32_t lensFlareGhosts = 5;
    float lensFlareGhostSpacing = 0.35f;
    float lensFlareHalo = 0.25f;
    float lensFlareHaloRadius = 0.45f; // share of the image height
    float lensFlareColorSpread = 0.5f;
    // Dirt on the front lens element: an image over the screen that adds to
    // the bloom and flare where it is bright. Null until it is loaded.
    std::shared_ptr<IGraphicsTexture> lensDirtTexture;
    float lensDirtIntensity = 0.f;
};

void SetPostProcessSettings(const PostProcessSettings& settings);
PostProcessSettings GetPostProcessSettings();

// Every post-process pass shares this 112-byte constant block (a DX cbuffer,
// DX12 root constants, or a Vulkan push-constant range). Layout matches
// Shaders/PostProcess/PostProcess.hlsl.
struct PostProcessConstants
{
    // Compose: exposure, operator (uint bits), bloom intensity, sample weight
    // (operator 4) or FXAA (other operators; see MakeComposeConstants).
    // Bloom passes: source texel size xy.
    float params0[4] = {};
    float shadowTint[4] = {}; // rgb, w = grading enabled
    float highlightTint[4] = {}; // rgb, w = shadow/highlight balance
    float grade[4] = {}; // contrast, saturation, 1 / bloom levels, auto exposure (1/0)
    // Temporal resolve: history weight, history valid (1/0), jitter x, y in
    // render pixels. The temporal pass reads its reprojection matrix rows
    // from the four vectors above.
    // Compose: z = sharpening amount after TAA (0 off).
    float temporal[4] = {};
    // Compose: vignette intensity, vignette falloff, grain intensity,
    // chromatic aberration.
    float lens[4] = {};
    // Compose: grain size (pixels), grain frame seed, lens flare intensity,
    // lens dirt intensity.
    float lensExtra[4] = {};
};
static_assert(sizeof(PostProcessConstants) == 112);

PostProcessConstants MakeComposeConstants(const PostProcessSettings& settings,
    uint32_t bloomLevels, float sampleWeight = 1.f);
PostProcessConstants MakeBloomPassConstants(uint32_t sourceWidth, uint32_t sourceHeight);
// DepthOfFieldPS (scene t0, scene depth t2 / Vulkan binding 3): params0 =
// (focus distance, focal length, f-number, max radius share of height),
// shadowTint = (depth A, depth B, sensor height, sample count).
PostProcessConstants MakeDepthOfFieldConstants(const PostProcessSettings& settings);
// Depth of field can run: enabled, perspective depth reconstruction, a blur
// of at least a pixel possible.
inline bool DepthOfFieldActive(const PostProcessSettings& settings)
{
    return settings.depthOfField && settings.toneMapping != 4u &&
        settings.depthReconstruct[1] != 0.f && settings.dofMaxRadius > 0.f;
}
// The half-resolution depth of field (DofPrefilterPS, DofTilePS, DofDilatePS,
// DofGatherPS, DofCompositePS; same constants): the prefilter and gather
// targets are half the scene, the tile targets a sixteenth of that.
constexpr uint32_t DofTileSize = 16;
constexpr uint32_t DofHalfExtent(uint32_t extent) { return std::max(1u, (extent + 1u) / 2u); }
constexpr uint32_t DofTileExtent(uint32_t extent)
{ return (DofHalfExtent(extent) + DofTileSize - 1u) / DofTileSize; }
// highlightTint.w for DofDilatePS: the tiles the largest blur crosses in an
// image `height` pixels high.
PostProcessConstants MakeDofDilateConstants(const PostProcessSettings& settings, uint32_t height);
// Auto focus runs DofFocusPS first: (null, previous focus t1, depth t2)
// into a 1x1 focus target (ExposureFormat-like float), which DepthOfFieldPS
// then reads as t1 (Vulkan binding 2). params0 = (seconds since the last
// frame, focus speed, history valid 1/0, 0), shadowTint = (depth A, depth B).
inline bool DepthOfFieldAutoFocus(const PostProcessSettings& settings)
{
    return DepthOfFieldActive(settings) && settings.dofFocusDistance <= 0.f;
}
PostProcessConstants MakeDofFocusConstants(const PostProcessSettings& settings, bool history);
// MotionBlurPS (scene t0, scene depth t2 / Vulkan binding 3, the depth of
// field table): reprojection rows in params0/shadowTint/highlightTint/grade,
// temporal = (blur scale, max radius in pixels, sample count, 0).
PostProcessConstants MakeMotionBlurConstants(const PostProcessSettings& settings, uint32_t height);
inline bool MotionBlurActive(const PostProcessSettings& settings)
{
    return settings.motionBlur && settings.toneMapping != 4u && settings.motionBlurScale > 0.f &&
        settings.motionBlurMaxRadius > 0.f;
}
// LensFlarePS (bloom levels of at most LensFlareGhostRows t0 and
// LensFlareHaloRows t1, exposure t2) into a quarter-resolution target, between
// the bloom's downsampling and upsampling (so it reads those levels alone).
// Exposure is metered before. Level 0 is half the image height.
constexpr uint32_t LensFlareGhostRows = 72, LensFlareHaloRows = 36;
constexpr uint32_t LensFlareLevel(uint32_t height, uint32_t levels, uint32_t rows)
{
    uint32_t level = 0;
    while (level + 1 < levels && (height >> (level + 1)) > rows) ++level;
    return level;
}
constexpr uint32_t LensFlareExtent(uint32_t extent) { return std::max(1u, extent / 4u); }
inline bool LensFlareActive(const PostProcessSettings& settings)
{
    return settings.lensFlareIntensity > 0.f && settings.toneMapping != 4u &&
        ((settings.lensFlareGhosts > 0u && settings.lensFlareGhostSpacing > 0.f) ||
            settings.lensFlareHalo > 0.f);
}
PostProcessConstants MakeLensFlareConstants(const PostProcessSettings& settings);
// TemporalResolvePS: reprojection rows in params0/shadowTint/highlightTint/
// grade, temporal = (history weight, history valid, jitter x, jitter y).
// historyValid is false when the renderer's own history is new (first frame,
// resize).
PostProcessConstants MakeTemporalConstants(const PostProcessSettings& settings, bool historyValid);

// Auto exposure runs three small passes before compose, on every backend:
//   luminance  scene -> LuminanceMap (log2 luminance, metering weight)
//   histogram  LuminanceMap -> ExposureBins x 1 (weighted counts)
//   adapt      histogram (t0) + previous exposure (t1) -> 1 x 1 exposure
//              (adapted EV, history valid, target EV)
// Two 1x1 exposure targets alternate frames; compose reads the current one
// as t2 (Vulkan binding 3). `history` false (first frame, resize, re-enable)
// snaps to the target without reading the previous target.
constexpr uint32_t ExposureMapWidth = 64, ExposureMapHeight = 32;
constexpr uint32_t ExposureBins = 64;
constexpr float ExposureHistogramMinEv = -14.f, ExposureHistogramMaxEv = 10.f;
PostProcessConstants MakeExposureConstants(const PostProcessSettings& settings,
    float deltaSeconds, bool history);

// Per-renderer auto exposure bookkeeping.
struct ExposureFrame
{
    uint32_t target = 0; // exposure target written this frame
    bool history = false; // the other target holds last frame's result
    float deltaSeconds = 0.f;
};
class ExposureState
{
public:
    // Once per composed frame with auto exposure on.
    ExposureFrame Next()
    {
        const auto now = std::chrono::steady_clock::now();
        ExposureFrame frame;
        frame.target = 1u - m_target;
        frame.history = m_history;
        frame.deltaSeconds = m_history
            ? std::chrono::duration<float>(now - m_last).count() : 0.f;
        m_target = frame.target;
        m_history = true;
        m_last = now;
        return frame;
    }
    // Targets recreated, or a frame composed without auto exposure: the
    // next frame snaps instead of adapting from stale history.
    void Reset() { m_history = false; }
    uint32_t Current() const { return m_target; }

private:
    uint32_t m_target = 1;
    bool m_history = false;
    std::chrono::steady_clock::time_point m_last{};
};

// Bloom renders into a half-resolution mip chain. Levels stop before the
// smallest mip gets narrower than about eight pixels.
constexpr uint32_t MaxBloomLevels = 6;
inline uint32_t BloomLevelCount(uint32_t width, uint32_t height)
{
    uint32_t levels = 0;
    uint32_t side = std::min(width, height) / 2u;
    while (levels < MaxBloomLevels && side >= 8u)
    {
        ++levels;
        side /= 2u;
    }
    return std::max(levels, 1u);
}
inline uint32_t BloomLevelExtent(uint32_t fullExtent, uint32_t level)
{
    return std::max(1u, (fullExtent / 2u) >> level);
}

// Shaders/PostProcess/PostProcess.hlsl, for backends that compile at runtime:
// a project's own beside it, else the engine's.
inline std::string PostProcessShaderPath()
{
    const auto relative = std::filesystem::path("PostProcess") / "PostProcess.hlsl";
    const auto own = std::filesystem::path("Engine") / "Shaders" / relative;
    std::error_code ignored;
    return (std::filesystem::is_regular_file(own, ignored) ? own : std::filesystem::path(ENGINE_SHADERS_PATH) / relative).string();
}
}
