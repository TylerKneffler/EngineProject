// Post-processing for every backend: the bloom mip chain and the final
// compose (bloom mix, exposure, tone mapping, color grading, output encoding).
// DX11 and DX12 compile this file at runtime; Vulkan compiles VSMain, PSMain,
// BloomDownsamplePS and BloomUpsamplePS to SPIR-V at build time.
//
// Constants (112 bytes, see Core/Graphics/PostProcess.h):
//   params0       compose: exposure, operator (uint bits), bloom intensity,
//                 accumulation sample weight (operator 4) or FXAA (w < 0,
//                 see ApplyFxaa); bloom passes: source texel size
//   shadowTint    rgb, w = grading enabled
//   highlightTint rgb, w = shadow/highlight balance (-1..1)
//   grade         contrast, saturation, 1 / bloom levels, auto exposure
//   temporal      TAA resolve values; compose z = sharpening after TAA
//   lens          compose: vignette intensity, vignette falloff, grain
//                 intensity, chromatic aberration (all 0 = off)
//   lensExtra     compose: grain size (pixels), grain frame seed, lens flare
//                 intensity (t4), lens dirt intensity (t3)
//   (auto exposure passes: see MakeExposureConstants)
//
// Operators: 0 none, 1 ACES, 2 Reinhard, 3 HDR10 PQ export, 4 accumulate a
// weighted sample (no tone mapping), 5 linear HDR export, 6 AgX.
//
// Auto exposure (ExposureLuminancePS, ExposureHistogramPS, ExposureAdaptPS)
// meters the scene into a log-luminance histogram and eases an adapted EV
// toward its trimmed mean; compose maps that EV to mid grey (0.18).

#include "../Portable.hlsli"

#ifdef VULKAN
[[vk::binding(0, 0)]] Texture2D<float4> sceneColor;
[[vk::binding(1, 0)]] SamplerState sceneSampler;
[[vk::binding(2, 0)]] Texture2D<float4> bloomColor;
[[vk::binding(3, 0)]] Texture2D<float4> exposureColor;
[[vk::binding(4, 0)]] Texture2D<float4> auxiliaryColor0;
[[vk::binding(5, 0)]] Texture2D<float4> auxiliaryColor1;
struct PostProcessParameters
{
    float4 params0;
    float4 shadowTint;
    float4 highlightTint;
    float4 grade;
    float4 temporal;
    float4 lens;
    float4 lensExtra;
};
[[vk::push_constant]] PostProcessParameters parameters;
#define params0 parameters.params0
#define shadowTint parameters.shadowTint
#define highlightTint parameters.highlightTint
#define grade parameters.grade
#define temporal parameters.temporal
#define lens parameters.lens
#define lensExtra parameters.lensExtra
#else
Texture2D<float4> sceneColor : register(t0);
Texture2D<float4> bloomColor : register(t1);
Texture2D<float4> exposureColor : register(t2);
Texture2D<float4> auxiliaryColor0 : register(t3);
Texture2D<float4> auxiliaryColor1 : register(t4);
SamplerState sceneSampler : register(s0);
cbuffer PostProcessCB : register(b0)
{
    float4 params0;
    float4 shadowTint;
    float4 highlightTint;
    float4 grade;
    float4 temporal;
    float4 lens;
    float4 lensExtra;
};
#endif

struct VertexOutput { float4 position : SV_Position; float2 uv : TEXCOORD0; };

VertexOutput VSMain(uint vertexId : SV_VertexID)
{
    VertexOutput output;
    output.uv = float2((vertexId << 1) & 2, vertexId & 2);
    output.position = float4(output.uv * float2(2.0, -2.0) +
        float2(-1.0, 1.0), 0.0, 1.0);
    return output;
}

// Clamp keeps a stray NaN/Inf or extreme firefly from flooding the chain.
float3 SampleSource(float2 uv)
{
    return min(max(sceneColor.SampleLevel(sceneSampler, uv, 0.0).rgb, 0.0), 32768.0);
}

// 13-tap downsample (Jimenez, "Next Generation Post Processing in Call of
// Duty: Advanced Warfare"): a centre box weighted 0.5 plus four overlapping
// corner boxes at 0.125 each. Avoids the pulsing of a plain 2x2 box.
float4 BloomDownsamplePS(VertexOutput input) : SV_Target
{
    const float2 texel = params0.xy;
    const float2 uv = input.uv;
    float3 a = SampleSource(uv + texel * float2(-2.0, -2.0));
    float3 b = SampleSource(uv + texel * float2( 0.0, -2.0));
    float3 c = SampleSource(uv + texel * float2( 2.0, -2.0));
    float3 d = SampleSource(uv + texel * float2(-1.0, -1.0));
    float3 e = SampleSource(uv + texel * float2( 1.0, -1.0));
    float3 f = SampleSource(uv + texel * float2(-2.0,  0.0));
    float3 g = SampleSource(uv);
    float3 h = SampleSource(uv + texel * float2( 2.0,  0.0));
    float3 i = SampleSource(uv + texel * float2(-1.0,  1.0));
    float3 j = SampleSource(uv + texel * float2( 1.0,  1.0));
    float3 k = SampleSource(uv + texel * float2(-2.0,  2.0));
    float3 l = SampleSource(uv + texel * float2( 0.0,  2.0));
    float3 m = SampleSource(uv + texel * float2( 2.0,  2.0));
    float3 result = (d + e + i + j) * 0.125;
    result += (a + b + f + g) * 0.03125;
    result += (b + c + g + h) * 0.03125;
    result += (f + g + k + l) * 0.03125;
    result += (g + h + l + m) * 0.03125;
    return float4(result, 1.0);
}

// 3x3 tent upsample of the next smaller level, added (blend ONE, ONE) onto
// the current level, so level 0 ends up holding the sum of every level.
float4 BloomUpsamplePS(VertexOutput input) : SV_Target
{
    const float2 texel = params0.xy;
    const float2 uv = input.uv;
    float3 result = SampleSource(uv) * 4.0;
    result += (SampleSource(uv + texel * float2( 0.0, -1.0)) +
               SampleSource(uv + texel * float2(-1.0,  0.0)) +
               SampleSource(uv + texel * float2( 1.0,  0.0)) +
               SampleSource(uv + texel * float2( 0.0,  1.0))) * 2.0;
    result += SampleSource(uv + texel * float2(-1.0, -1.0)) +
              SampleSource(uv + texel * float2( 1.0, -1.0)) +
              SampleSource(uv + texel * float2(-1.0,  1.0)) +
              SampleSource(uv + texel * float2( 1.0,  1.0));
    return float4(result * (1.0 / 16.0), 1.0);
}

static const float3 LuminanceWeights = float3(0.2126, 0.7152, 0.0722);

// Lens flare (Model::CameraEffectsSettings): light bounced between the lens
// elements, from what is on screen. Bright areas of a small bloom level (t0)
// come back as a row of soft discs through the image centre (the ghosts),
// those of a smaller one (t1) as a ring around the light (the halo). The
// compose pass adds it, sharing the bloom's lens dirt.
//   params0    threshold (exposed brightness, 1 = white), ghosts, ghost
//              spacing (share of the light's distance to the centre), halo
//              radius (share of the height)
//   shadowTint halo strength, colour spread, exposure, auto exposure (1/0, t2)
static const float LensFlareLimit = 4.0;
static const float LensFlareGhostRadius = 0.035; // share of the height
static const uint LensFlareGhostTaps = 20u;
static const uint LensFlareHaloTaps = 72u;
// A light fills only a few of the taps around the halo's circle.
static const float LensFlareHaloGain = 3.0;

// What of a colour flares, from a light at uv (it fades out at the border).
float3 LensFlareBright(float3 color, float2 uv)
{
    const float2 edge = saturate((0.5 - abs(uv - 0.5)) * 8.0);
    const float brightness = max(color.r, max(color.g, color.b));
    const float over = max(brightness - params0.x, 0.0);
    // Compressed, so the sun does not give a flare thousands of times white.
    return color * (over / (max(brightness, 1e-4) * (1.0 + over / LensFlareLimit)) * edge.x * edge.y);
}

float3 LensFlareHaloSource(float2 uv, float exposureScale)
{
    return LensFlareBright(min(max(bloomColor.SampleLevel(sceneSampler, uv, 0.0).rgb, 0.0), 32768.0) *
        exposureScale, uv);
}

float4 LensFlarePS(VertexOutput input) : SV_Target
{
    float width, height;
    sceneColor.GetDimensions(width, height);
    const float2 aspect = float2(width / max(height, 1.0), 1.0);
    const float autoScale = shadowTint.w > 0.5 ? 0.18 * exp2(-exposureColor.Load(int3(0, 0, 0)).r) : 1.0;
    const float exposureScale = max(shadowTint.z * autoScale, 1e-6);
    const float2 offset = input.uv - 0.5;
    const float2 turn = float2(-0.7373688, 0.6754904); // the golden angle
    float3 color = 0.0;
    const uint ghosts = uint(params0.y);
    [loop] for (uint i = 0u; i < ghosts; ++i)
    {
        // A ghost at `place` times the light's offset from the centre:
        // across the image mostly, every third on the light's own side.
        const float place = params0.z * float(i + 1u) * (i % 3u == 2u ? 0.6 : -1.0);
        const float2 source = 0.5 + offset / place;
        const float3 tint = 0.6 + 0.4 * cos(6.2831853 * (float(i) * 0.37 + float3(0.0, 0.33, 0.67)));
        // Ghosts further out are larger and fainter.
        const float size = LensFlareGhostRadius * (0.5 + abs(place));
        const float2 outward = normalize(offset * aspect + 1e-5);
        float2 direction = float2(1.0, 0.0);
        float3 ghost = 0.0;
        [loop] for (uint tap = 0u; tap < LensFlareGhostTaps; ++tap)
        {
            direction = float2(direction.x * turn.x - direction.y * turn.y,
                direction.x * turn.y + direction.y * turn.x);
            const float2 disc = direction * sqrt((float(tap) + 0.5) / float(LensFlareGhostTaps));
            const float2 uv = source + disc * size / (place * aspect);
            // The lens bends red and blue a little less and more than green:
            // red leans to one side of the disc, blue to the other.
            const float side = dot(disc, outward) * shadowTint.y;
            ghost += LensFlareBright(SampleSource(uv) * exposureScale, uv) *
                float3(1.0 + side, 1.0, 1.0 - side);
        }
        color += ghost * tint / (float(LensFlareGhostTaps) * max(place * place, 1.0));
    }
    [branch] if (shadowTint.x > 0.0)
    {
        // The light on a circle around this pixel: a ring around the light,
        // blue outside, red inside.
        const float fringe = shadowTint.y * 0.08;
        float3 halo = 0.0;
        [loop] for (uint tap = 0u; tap < LensFlareHaloTaps; ++tap)
        {
            float2 direction;
            sincos((float(tap) + 0.5) * 6.2831853 / float(LensFlareHaloTaps), direction.y, direction.x);
            direction *= params0.w / aspect;
            halo += float3(LensFlareHaloSource(input.uv + direction * (1.0 - fringe), exposureScale).r,
                LensFlareHaloSource(input.uv + direction, exposureScale).g,
                LensFlareHaloSource(input.uv + direction * (1.0 + fringe), exposureScale).b);
        }
        halo *= LensFlareHaloGain / float(LensFlareHaloTaps);
        color += halo * shadowTint.x / (1.0 + max(halo.r, max(halo.g, halo.b)) / LensFlareLimit);
    }
    return float4(color / exposureScale, 1.0);
}

// Exposure map texel: geometric mean luminance of 4x4 bilinear taps over its
// footprint (log2 in r) and a centre-weighted metering weight (g).
// highlightTint.zw = 1 / map size.
float4 ExposureLuminancePS(VertexOutput input) : SV_Target
{
    float logSum = 0.0;
    [unroll] for (int y = 0; y < 4; ++y)
    [unroll] for (int x = 0; x < 4; ++x)
    {
        const float2 offset = (float2(x, y) - 1.5) * 0.25 * highlightTint.zw;
        const float luminance = dot(SampleSource(input.uv + offset), LuminanceWeights);
        logSum += log2(max(luminance, 1e-6));
    }
    const float2 centre = (input.uv - 0.5) * 2.0;
    float weight = lerp(1.0, 0.25, saturate(dot(centre, centre) * 0.5));
    // Ground weighting (temporal.x, 0-1; AutoExposureSettings::groundWeight):
    // the top of the frame (sky, a dark forest wall) counts down to a fifth as
    // much as the lower half, where the ground is (uv.y = 0 at the top).
    weight *= lerp(1.0, lerp(0.2, 1.0, smoothstep(0.3, 0.6, input.uv.y)), temporal.x);
    return float4(logSum / 16.0, weight, 0.0, 1.0);
}

uint ExposureBin(float logLuminance)
{
    const float bins = grade.z;
    const float t = saturate((logLuminance - params0.x) / params0.y);
    return (uint)min(t * bins, bins - 1.0);
}

// One histogram bin per pixel of a bins x 1 target: the metering weight of
// every exposure-map texel (t0) that falls in it.
float4 ExposureHistogramPS(VertexOutput input) : SV_Target
{
    const uint bin = (uint)input.position.x;
    const uint width = (uint)grade.x, texels = width * (uint)grade.y;
    float count = 0.0;
    // One flat loop: fxc mis-compiled a nested, partially unrolled version
    // (DX counted about a tenth of the map).
    [loop] for (uint i = 0; i < texels; ++i)
    {
        const float2 texel = sceneColor.Load(int3(i % width, i / width, 0)).rg;
        count += ExposureBin(texel.r) == bin ? texel.g : 0.0;
    }
    return float4(count, 0.0, 0.0, 1.0);
}

// 1x1: the histogram (t0) trimmed to [shadowTint.x, shadowTint.y] of its
// weight gives the target EV, clamped to [highlightTint.x, highlightTint.y];
// the previous result (t1) eases toward it at shadowTint.z (scene got
// brighter) or shadowTint.w (darker) per second, over params0.z seconds.
// Without history (params0.w = 0) it snaps. Output: adapted EV, 1, target.
float4 ExposureAdaptPS(VertexOutput input) : SV_Target
{
    const uint bins = (uint)grade.z;
    float total = 0.0;
    for (uint i = 0; i < bins; ++i)
        total += sceneColor.Load(int3(i, 0, 0)).r;
    const float low = total * shadowTint.x, high = total * shadowTint.y;
    float cumulative = 0.0, kept = 0.0, logSum = 0.0;
    for (uint b = 0; b < bins; ++b)
    {
        const float count = sceneColor.Load(int3(b, 0, 0)).r;
        const float share = max(min(cumulative + count, high) - max(cumulative, low), 0.0);
        logSum += share * (params0.x + (b + 0.5) / grade.z * params0.y);
        kept += share;
        cumulative += count;
    }
    const bool history = params0.w > 0.5;
    const float previous = history ? bloomColor.Load(int3(0, 0, 0)).r : 0.0;
    float target = kept > 0.0 ? logSum / kept : (history ? previous : 0.0);
    target = clamp(target, highlightTint.x, highlightTint.y);
    float adapted = target;
    if (history)
    {
        const float speed = target > previous ? shadowTint.z : shadowTint.w;
        adapted = previous + (target - previous) * (1.0 - exp(-params0.z * speed));
    }
    return float4(adapted, 1.0, target, 1.0);
}

// Temporal anti-aliasing resolve (before bloom, exposure and compose): this
// frame's jittered scene (t0) blends with the previous result (t1) fetched
// at the pixel's reprojected position, using scene depth (t2, device depth
// in .r). Rows of the reprojection matrix (this clip -> previous clip) are
// params0, shadowTint, highlightTint, grade; temporal = (history weight,
// history valid). History is clipped to the 3x3 neighbourhood's colour
// spread (YCoCg), which keeps moving and animated surfaces from ghosting
// without per-object motion vectors. Blending happens on luminance-weighted
// colour so bright specks do not dominate.
float3 TemporalToYCoCg(float3 c)
{
    return float3(dot(c, float3(0.25, 0.5, 0.25)), dot(c, float3(0.5, 0.0, -0.5)),
        dot(c, float3(-0.25, 0.5, -0.25)));
}

float3 TemporalFromYCoCg(float3 c)
{
    return float3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z);
}

float3 TemporalCompress(float3 c) { return c / (1.0 + dot(c, LuminanceWeights)); }
float3 TemporalExpand(float3 c) { return c / max(1.0 - dot(c, LuminanceWeights), 1e-4); }

// temporal.y: below 0.5 no usable history (mode * 0.125), else
// 1 + mode + 4 * (still clamp quarters + 64 * (still weight percent +
// 100 * still floor percent)) (PostProcess.cpp).
// Mode bit 1: ENGINE_TAA_HISTORY_DEBUG; bit 2: fast settle off.
uint TemporalPacked()
{
    return temporal.y < 0.5 ? uint(temporal.y * 8.0 + 0.5) : uint(temporal.y - 1.0 + 0.5);
}
uint TemporalMode() { return TemporalPacked() & 3u; }
// The history clamp's width for a still pixel, in colour spreads
// (taaStillClip; 1.25, the moving width, without history or when unset).
float TemporalStillClip()
{
    const uint quarters = (TemporalPacked() >> 2) & 63u;
    return quarters > 0u ? float(quarters) * 0.25 : 1.25;
}
// The history weight of a still pixel (taaStillFeedback; the usual weight
// when unset).
float TemporalStillFeedback()
{
    const uint percent = (TemporalPacked() >> 8) % 100u;
    return percent > 0u ? float(percent) * 0.01 : frac(temporal.x);
}
// The smallest clamp box of a still pixel, as a share of its brightness
// (taaStillFloor).
float TemporalStillFloor() { return float((TemporalPacked() >> 8) / 100u) * 0.01; }
// The history clamp box's half size (YCoCg, compressed): the neighbourhood's
// spread, widened for still pixels (taaStillClip) and at least
// taaStillFloor of the brightness there; tighter with fast motion.
float3 TemporalClipExtent(float3 deviation, float3 mean, float motion, float stillness)
{
    const float3 spread = deviation * lerp(lerp(1.25, TemporalStillClip(), stillness), 0.8, motion);
    const float floorSize = TemporalStillFloor() * stillness * max(mean.x, 0.0);
    return max(spread, float3(floorSize, floorSize * 0.5, floorSize * 0.5)) + 1e-4;
}

// ENGINE_TAA_HISTORY_DEBUG=1: red where a pixel has no history (it was off
// screen last frame). The tinted output is next frame's history; the colour
// clamp removes most of it there.
float3 HistoryDebugNone(float3 rgb)
{
    return (TemporalMode() & 1u) != 0u
        ? lerp(rgb, float3(1.0, 0.05, 0.05) * max(0.25, dot(rgb, 0.33)) * 2.0, 0.6) : rgb;
}

// History age (fast settle): the TAA history's alpha also holds how many
// frames each pixel has accumulated, as 2 * age + alpha (alpha in 0..1, age
// 0..TemporalAgeLimit; RGBA16F keeps both exact enough). Plain scene alpha
// (no TAA, or a fresh scene) reads as age 0 and itself. Every reader of the
// resolved scene's alpha decodes it (PSMain).
static const float TemporalAgeLimit = 15.0;
float TemporalAge(float packed) { return floor(max(packed, 0.0) * 0.5); }
float TemporalAlpha(float packed) { return saturate(packed - 2.0 * TemporalAge(packed)); }
float PackTemporalAlpha(float alpha, float age)
{
    return 2.0 * clamp(age, 0.0, TemporalAgeLimit) + saturate(alpha);
}
// The age of the history texel the reprojection lands in (nearest texel: a
// filtered fetch would mix ages and alphas).
float HistoryAge(float2 historyUv, float2 size)
{
    const int2 texel = clamp(int2(historyUv * size), int2(0, 0), int2(size) - 1);
    return TemporalAge(bloomColor.Load(int3(texel, 0)).a);
}
// History weights (temporal.x = fast-motion percent + weight, PostProcess.cpp)
// and how fast this pixel moves: 0 still or slow, 1 at 32+ pixels a frame.
float TemporalFeedback() { return frac(temporal.x); }
float TemporalMotionFeedback() { return min(floor(temporal.x) * 0.01, frac(temporal.x)); }
float TemporalMotion(float2 motionPixels) { return smoothstep(4.0, 32.0, length(motionPixels)); }
// The weight for a pixel moving `motion` (0-1): fast motion keeps less
// history, which also matches the strip a turn reveals to the rest.
float MotionFeedback(float motion)
{
    return lerp(TemporalFeedback(), TemporalMotionFeedback(), motion);
}

// Fast settle: a pixel with `age` frames of history weights this frame by at
// least 1 / (age + 1), a running average over its first frames, until the
// usual blend (taaFeedback) takes over at about 1 / (1 - feedback) frames.
// Without it a pixel new to the history keeps its raw first frame for ~10
// frames at feedback 0.9: the strip a turn reveals shows jitter and dither.
bool FastSettle() { return (TemporalMode() & 2u) == 0u; }
float SettleWeight(float currentWeight, float age)
{
    // Only while the history fills: age stops at TemporalAgeLimit, and the
    // 1 / 16 floor there held every pixel at a history weight of 0.94 at most
    // (0.95 and 0.97 settled the same).
    return FastSettle() && age < TemporalAgeLimit ? max(currentWeight, 1.0 / (age + 1.0)) : currentWeight;
}
// A pixel's first frames are softened toward the 3x3 neighbourhood mean
// (YCoCg, compressed), so dithered fades and aliased edges do not show raw:
// strongly on the first frame, lightly on the second, not after.
// While the view moves fast the rest of the frame keeps less history (sharper,
// its jitter showing more), so a new pixel is softened less to match.
float3 SettleBlur(float3 currentYCoCg, float3 meanYCoCg, float age, float motion = 0.0)
{
    if (!FastSettle()) return currentYCoCg;
    const float first = lerp(0.75, 0.4, motion), second = lerp(0.35, 0.15, motion);
    return lerp(currentYCoCg, meanYCoCg, age < 0.5 ? first : age < 1.5 ? second : 0.0);
}

// History fetch with a Catmull-Rom filter in five bilinear taps (Jimenez,
// "Filmic SMAA", 2016): a bilinear fetch every frame blurs the history as
// the camera moves.
float3 SampleHistoryCatmullRom(float2 uv, float2 size)
{
    const float2 position = uv * size;
    const float2 centre = floor(position - 0.5) + 0.5;
    const float2 f = position - centre;
    const float2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    const float2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    const float2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    const float2 w3 = f * f * (-0.5 + 0.5 * f);
    const float2 w12 = w1 + w2;
    const float2 uv0 = (centre - 1.0) / size;
    const float2 uv3 = (centre + 2.0) / size;
    const float2 uv12 = (centre + w2 / w12) / size;
    const float weights[5] = { w12.x * w0.y, w0.x * w12.y, w12.x * w12.y, w3.x * w12.y, w12.x * w3.y };
    const float2 uvs[5] = { float2(uv12.x, uv0.y), float2(uv0.x, uv12.y), uv12,
        float2(uv3.x, uv12.y), float2(uv12.x, uv3.y) };
    float3 sum = 0.0;
    float weightSum = 0.0;
    [unroll] for (int i = 0; i < 5; ++i)
    {
        sum += bloomColor.SampleLevel(sceneSampler, uvs[i], 0.0).rgb * weights[i];
        weightSum += weights[i];
    }
    return max(sum / max(weightSum, 1e-4), 0.0);
}

// Temporal upscaling: the scene (t0, depth t2) is smaller than the history
// and output (t1). Each output pixel rebuilds this frame's colour from the
// 3x3 scene samples around it, placed where the jitter (temporal.zw, render
// pixels) put them, with a Gaussian of about half an output pixel (an
// approximation of the Blackman-Harris filter). A sample landing close to
// the output pixel centre gets more weight against the history, so the
// jitter sequence fills in detail finer than the render grid over frames.
// History clipping and reprojection work as in TemporalResolvePS.
float4 TemporalUpscale(VertexOutput input, int2 renderSize, int2 outputSize)
{
    const float2 outputPosition = input.position.xy; // pixel centre, output pixels
    const float2 toRender = float2(renderSize) / float2(outputSize);
    const float2 renderPosition = outputPosition * toRender;
    const float2 jitter = temporal.zw;
    // The sample at render pixel i shows the image at i + 0.5 - jitter.
    const int2 nearest = int2(floor(renderPosition + jitter));
    float3 weighted = 0.0, mean = 0.0, meanSquared = 0.0;
    float weightSum = 0.0, nearestDistance = 1e9, alpha = 1.0;
    float closestDepth = 0.0; // reverse-Z: larger is nearer
    int2 closestPixel = clamp(nearest, int2(0, 0), renderSize - 1);
    [unroll] for (int y = -1; y <= 1; ++y)
    [unroll] for (int x = -1; x <= 1; ++x)
    {
        const int2 at = clamp(nearest + int2(x, y), int2(0, 0), renderSize - 1);
        const float4 raw = sceneColor.Load(int3(at, 0));
        const float3 c = TemporalToYCoCg(TemporalCompress(min(max(raw.rgb, 0.0), 32768.0)));
        const float2 offset = renderPosition - (float2(at) + 0.5 - jitter);
        const float distanceSquared = dot(offset, offset);
        // Kernel width in output pixels: measured in render pixels it would
        // be 1 / scale wider on screen and blur the result.
        const float2 outputOffset = offset / toRender;
        const float weight = exp(-2.29 * dot(outputOffset, outputOffset)) + 1e-5;
        weighted += c * weight;
        weightSum += weight;
        mean += c;
        meanSquared += c * c;
        if (distanceSquared < nearestDistance) { nearestDistance = distanceSquared; alpha = raw.a; }
        const float d = exposureColor.Load(int3(at, 0)).r;
        if (d > closestDepth) { closestDepth = d; closestPixel = at; }
    }
    const float3 current = weighted / max(weightSum, 1e-4);
    mean /= 9.0;
    const float3 deviation = sqrt(max(meanSquared / 9.0 - mean * mean, 0.0));
    alpha = TemporalAlpha(alpha);
    // No history (first frame, cut, or reprojected off screen): this frame
    // alone, softened (SettleBlur), is the pixel's first history frame.
    const float4 fresh = float4(TemporalExpand(max(TemporalFromYCoCg(SettleBlur(current, mean, 0.0)), 0.0)),
        PackTemporalAlpha(alpha, 1.0));
    if (temporal.y < 0.5)
        return fresh;
    const float2 uv = (float2(closestPixel) + 0.5 - jitter) / float2(renderSize);
    const float4 clip = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, closestDepth, 1.0);
    const float4 previous = float4(dot(params0, clip), dot(shadowTint, clip),
        dot(highlightTint, clip), dot(grade, clip));
    if (abs(previous.w) < 1e-6)
        return fresh;
    const float2 previousNdc = previous.xy / previous.w;
    const float2 outputUv = outputPosition / float2(outputSize);
    const float2 historyUv = outputUv +
        (float2(previousNdc.x * 0.5 + 0.5, 0.5 - previousNdc.y * 0.5) - uv);
    const float2 motionPixels = (historyUv - outputUv) * float2(outputSize);
    const float motion = TemporalMotion(motionPixels);
    if (any(historyUv < 0.0) || any(historyUv > 1.0))
        return float4(HistoryDebugNone(TemporalExpand(max(TemporalFromYCoCg(
            SettleBlur(current, mean, 0.0, motion)), 0.0))), fresh.a);
    const float age = HistoryAge(historyUv, float2(outputSize));
    float3 history = TemporalToYCoCg(TemporalCompress(
        SampleHistoryCatmullRom(historyUv, float2(outputSize))));
    // Fast motion clips the history tighter (less trailing at edges); a still
    // pixel gets the wider still box (taaStillClip, as TemporalResolvePS).
    const float stillness = 1.0 - smoothstep(0.1, 1.0, length(motionPixels));
    const float3 extent = TemporalClipExtent(deviation, mean, motion, stillness);
    const float3 offset = history - mean;
    const float3 units = abs(offset / extent);
    const float largest = max(units.x, max(units.y, units.z));
    if (largest > 1.0) history = mean + offset / largest;
    const float feedback = lerp(MotionFeedback(motion), TemporalStillFeedback(), stillness);
    // Confidence: how close the nearest sample fell to this output pixel's
    // centre, in output pixels (1 on it, ~0.6 half a pixel away).
    const float scale = 0.5 * (toRender.x + toRender.y);
    const float confidence = exp(-2.0 * nearestDistance / (scale * scale));
    const float currentWeight = SettleWeight(
        saturate((1.0 - feedback) * (0.3 + 1.7 * confidence)), age);
    const float3 resolved = lerp(history, SettleBlur(current, mean, age, motion), currentWeight);
    return float4(TemporalExpand(max(TemporalFromYCoCg(resolved), 0.0)), PackTemporalAlpha(alpha, age + 1.0));
}

// Render size below the output without TAA: a bilinear stretch of the scene.
float4 UpscalePS(VertexOutput input) : SV_Target
{
    return sceneColor.SampleLevel(sceneSampler, input.uv, 0.0);
}

float4 TemporalResolvePS(VertexOutput input) : SV_Target
{
    const int2 pixel = int2(input.position.xy);
    int width, height;
    sceneColor.GetDimensions(width, height);
    {
        int outputWidth, outputHeight;
        bloomColor.GetDimensions(outputWidth, outputHeight);
        if (outputWidth != width || outputHeight != height)
            return TemporalUpscale(input, int2(width, height), int2(outputWidth, outputHeight));
    }
    const float4 centre = sceneColor.Load(int3(pixel, 0));
    const float3 current = TemporalCompress(min(max(centre.rgb, 0.0), 32768.0));
    float3 mean = 0.0, meanSquared = 0.0;
    float closestDepth = 0.0; // reverse-Z: larger is nearer
    int2 closestPixel = pixel;
    [unroll] for (int y = -1; y <= 1; ++y)
    [unroll] for (int x = -1; x <= 1; ++x)
    {
        const int2 at = clamp(pixel + int2(x, y), int2(0, 0), int2(width - 1, height - 1));
        const float3 c = TemporalToYCoCg(TemporalCompress(
            min(max(sceneColor.Load(int3(at, 0)).rgb, 0.0), 32768.0)));
        mean += c;
        meanSquared += c * c;
        const float d = exposureColor.Load(int3(at, 0)).r;
        if (d > closestDepth) { closestDepth = d; closestPixel = at; }
    }
    mean /= 9.0;
    const float3 deviation = sqrt(max(meanSquared / 9.0 - mean * mean, 0.0));
    const float alpha = TemporalAlpha(centre.a);
    // No history (first frame, cut, or reprojected off screen): this frame
    // alone, softened (SettleBlur), is the pixel's first history frame.
    const float4 fresh = float4(TemporalExpand(max(TemporalFromYCoCg(
        SettleBlur(TemporalToYCoCg(current), mean, 0.0)), 0.0)), PackTemporalAlpha(alpha, 1.0));
    if (temporal.y < 0.5)
        return fresh;
    // Reproject the nearest surface in the neighbourhood, so edges take the
    // foreground's motion (the background's would smear them).
    const float2 uv = (float2(closestPixel) + 0.5) / float2(width, height);
    const float4 clip = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, closestDepth, 1.0);
    const float4 previous = float4(dot(params0, clip), dot(shadowTint, clip),
        dot(highlightTint, clip), dot(grade, clip));
    if (abs(previous.w) < 1e-6)
        return fresh;
    const float2 previousNdc = previous.xy / previous.w;
    const float2 historyUv = (input.position.xy / float2(width, height)) +
        (float2(previousNdc.x * 0.5 + 0.5, 0.5 - previousNdc.y * 0.5) - uv);
    const float2 motionPixels = (historyUv - input.position.xy / float2(width, height)) *
        float2(width, height);
    const float motion = TemporalMotion(motionPixels);
    // The strip a turn reveals: softened less while the view moves fast, to
    // match the rest of the frame (which keeps less history then).
    if (any(historyUv < 0.0) || any(historyUv > 1.0))
        return float4(HistoryDebugNone(TemporalExpand(max(TemporalFromYCoCg(
            SettleBlur(TemporalToYCoCg(current), mean, 0.0, motion)), 0.0))), fresh.a);
    const float age = HistoryAge(historyUv, float2(width, height));
    // Catmull-Rom while moving (a bilinear fetch blurs the history each frame
    // it is resampled at a sub-pixel offset); one tap when still.
    float3 history = TemporalToYCoCg(TemporalCompress(length(motionPixels) > 0.25
        ? SampleHistoryCatmullRom(historyUv, float2(width, height))
        : max(bloomColor.SampleLevel(sceneSampler, historyUv, 0.0).rgb, 0.0)));
    // Clip the history toward the neighbourhood mean into its colour box;
    // tighter with fast motion (less trailing at edges). A still pixel gets
    // a wider box (taaStillClip): detail thinner than a pixel is in some
    // jitter positions and not others, and the moving width threw its history
    // away every frame it was missing, so it blinked on a frozen scene. Eased
    // back to the moving width by a pixel of motion a frame.
    const float stillness = 1.0 - smoothstep(0.1, 1.0, length(motionPixels));
    const float3 extent = TemporalClipExtent(deviation, mean, motion, stillness);
    const float3 offset = history - mean;
    const float3 units = abs(offset / extent);
    const float largest = max(units.x, max(units.y, units.z));
    if (largest > 1.0) history = mean + offset / largest;
    // Less history when the pixel moved a lot (taaMotionFeedback), more when
    // it is still (taaStillFeedback).
    const float feedback = lerp(MotionFeedback(motion), TemporalStillFeedback(), stillness);
    const float currentWeight = SettleWeight(1.0 - feedback, age);
    const float3 resolved = lerp(history, SettleBlur(TemporalToYCoCg(current), mean, age, motion),
        currentWeight);
    return float4(TemporalExpand(max(TemporalFromYCoCg(resolved), 0.0)), PackTemporalAlpha(alpha, age + 1.0));
}

// AgX (Troy Sobotka), in the common polynomial fit: a log2 encoding of an
// inset (slightly desaturating) basis, a sigmoid contrast curve, then back to
// linear display values. Bright foliage and sky roll off softly instead of
// clipping to saturated primaries.
float3 AgxContrast(float3 x)
{
    const float3 x2 = x * x;
    const float3 x4 = x2 * x2;
    return 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x +
        0.4298 * x2 + 0.1191 * x - 0.00232;
}

float3 AgxToneMap(float3 color)
{
    // Rows here are the reference GLSL matrix's columns (mul(v, M) == M * v there).
    const float3x3 inset = float3x3(
        0.842479062253094, 0.0423282422610123, 0.0423756549057051,
        0.0784335999999992, 0.878468636469772, 0.0784336,
        0.0792237451477643, 0.0791661274605434, 0.879142973793104);
    const float3x3 outset = float3x3(
        1.19687900512017, -0.0528968517574562, -0.0529716355144438,
        -0.0980208811401368, 1.15190312990417, -0.0980434501171241,
        -0.0990297440797205, -0.0989611768448433, 1.15107367264116);
    const float minEv = -12.47393, maxEv = 4.026069;
    float3 encoded = mul(max(color, 1e-10), MATRIX_ROWS(inset));
    encoded = saturate((clamp(log2(encoded), minEv, maxEv) - minEv) / (maxEv - minEv));
    encoded = AgxContrast(encoded);
    return pow(saturate(mul(encoded, MATRIX_ROWS(outset))), 2.2);
}

float3 ToneMap(uint op, float3 color)
{
    if (op == 6u)
        return AgxToneMap(color);
    if (op == 1u)
        return saturate((color * (2.51 * color + 0.03)) /
            (color * (2.43 * color + 0.59) + 0.14));
    if (op == 2u)
        return color / (1.0 + color);
    return color;
}

// Display-referred split-tone grade: contrast around mid grey, saturation,
// then shadow and highlight tints blended by perceived lightness.
float3 ApplyColorGrade(float3 color)
{
    if (shadowTint.w < 0.5)
        return color;
    const float3 lumaWeights = float3(0.2126, 0.7152, 0.0722);
    color = 0.18 * pow(max(color, 1e-5) / 0.18, grade.x);
    const float luma = dot(color, lumaWeights);
    color = max(lerp(luma.xxx, color, grade.y), 0.0);
    const float lightness = sqrt(saturate(luma));
    const float highlight = smoothstep(0.1, 0.9,
        lightness + highlightTint.w * 0.4);
    return color * lerp(shadowTint.rgb, highlightTint.rgb, highlight);
}

float3 LinearToSrgb(float3 color)
{
    color = max(color, 0.0);
    return lerp(color * 12.92,
        1.055 * pow(color, 1.0 / 2.4) - 0.055,
        step(0.0031308, color));
}

float3 LinearToPq(float3 color)
{
    const float m1 = 2610.0 / 16384.0, m2 = 2523.0 / 32.0;
    const float c1 = 3424.0 / 4096.0, c2 = 2413.0 / 128.0, c3 = 2392.0 / 128.0;
    const float3 l = pow(saturate(color * 0.1), m1);
    return pow((c1 + c2 * l) / (1.0 + c3 * l), m2);
}

// FXAA (after Lottes, FXAA 3.11 "console" edge blend plus a sub-pixel pass),
// run on the HDR scene before bloom, exposure and tone mapping so compose
// still happens once. Edges are found on exposed, compressed luma so the
// threshold matches what reaches the screen; params0.w < 0 enables it and
// carries -(edge threshold in thousandths + subpixel share * 0.999).
float FxaaLuma(float3 hdr, float exposureScale)
{
    const float luma = dot(max(hdr, 0.0), LuminanceWeights) * exposureScale;
    return luma / (1.0 + luma);
}

float3 FxaaSample(float2 uv)
{
    return SampleSource(uv);
}

float3 ApplyFxaa(float2 uv, float3 centre, float exposureScale, float encoded)
{
    const float threshold = floor(encoded) * 0.001;
    const float subpixel = frac(encoded) / 0.999;
    float width, height;
    sceneColor.GetDimensions(width, height);
    const float2 texel = 1.0 / float2(width, height);
    const float3 n = FxaaSample(uv + float2(0.0, -texel.y));
    const float3 s = FxaaSample(uv + float2(0.0, texel.y));
    const float3 e = FxaaSample(uv + float2(texel.x, 0.0));
    const float3 w = FxaaSample(uv + float2(-texel.x, 0.0));
    const float lumaM = FxaaLuma(centre, exposureScale);
    const float lumaN = FxaaLuma(n, exposureScale), lumaS = FxaaLuma(s, exposureScale);
    const float lumaE = FxaaLuma(e, exposureScale), lumaW = FxaaLuma(w, exposureScale);
    const float lumaMax = max(lumaM, max(max(lumaN, lumaS), max(lumaE, lumaW)));
    const float lumaMin = min(lumaM, min(min(lumaN, lumaS), min(lumaE, lumaW)));
    const float range = lumaMax - lumaMin;
    // Flat areas (most of the image) leave after five taps.
    [branch] if (range < max(threshold * lumaMax, 0.0312))
        return centre;
    const float3 nw = FxaaSample(uv + float2(-texel.x, -texel.y));
    const float3 ne = FxaaSample(uv + float2(texel.x, -texel.y));
    const float3 sw = FxaaSample(uv + float2(-texel.x, texel.y));
    const float3 se = FxaaSample(uv + float2(texel.x, texel.y));
    const float lumaNW = FxaaLuma(nw, exposureScale), lumaNE = FxaaLuma(ne, exposureScale);
    const float lumaSW = FxaaLuma(sw, exposureScale), lumaSE = FxaaLuma(se, exposureScale);

    // Edge direction from the diagonals; blend two and four taps along it
    // and keep the wider blend unless it overshoots the local range.
    float2 direction = float2(-((lumaNW + lumaNE) - (lumaSW + lumaSE)),
        (lumaNW + lumaSW) - (lumaNE + lumaSE));
    const float reduce = max((lumaNW + lumaNE + lumaSW + lumaSE) * 0.03125, 1.0 / 128.0);
    const float scale = 1.0 / (min(abs(direction.x), abs(direction.y)) + reduce);
    direction = clamp(direction * scale, -8.0, 8.0) * texel;
    const float3 blendA = 0.5 * (FxaaSample(uv + direction * (1.0 / 3.0 - 0.5)) +
        FxaaSample(uv + direction * (2.0 / 3.0 - 0.5)));
    const float3 blendB = blendA * 0.5 + 0.25 * (FxaaSample(uv - direction * 0.5) +
        FxaaSample(uv + direction * 0.5));
    const float lumaB = FxaaLuma(blendB, exposureScale);
    float3 result = (lumaB < lumaMin || lumaB > lumaMax) ? blendA : blendB;

    // Sub-pixel: a lone pixel unlike its neighbourhood (a blade thinner than
    // a pixel) moves toward the neighbourhood average.
    const float lumaAverage = ((lumaN + lumaS + lumaE + lumaW) * 2.0 +
        (lumaNW + lumaNE + lumaSW + lumaSE)) / 12.0;
    float amount = saturate(abs(lumaAverage - lumaM) / range);
    amount = amount * amount * (3.0 - 2.0 * amount);
    amount = amount * amount * subpixel * 0.75;
    const float3 average = ((n + s + e + w) * 2.0 + (nw + ne + sw + se)) / 12.0;
    return lerp(result, average, amount);
}

// Lens imperfections (Model::CameraEffectsSettings) for the compose pass.
// Distance from the image centre, 1 at the corners, on a round (aspect
// corrected) footprint.
float LensRadius(float2 uv)
{
    float width, height;
    sceneColor.GetDimensions(width, height);
    const float2 aspect = float2(width / max(height, 1.0), 1.0);
    const float2 offset = (uv - 0.5) * aspect;
    return length(offset) / length(0.5 * aspect);
}

// Natural-looking falloff: intensity darkens the corners, falloff (an
// exponent on the radius) keeps it toward the edges.
float Vignette(float2 uv)
{
    return saturate(1.0 - lens.x * pow(saturate(LensRadius(uv)), lens.y));
}

// PCG integer hash: no precision patterns at large pixel coordinates (a
// sin-based hash showed a screen-door grid).
uint GrainPcg(uint value)
{
    const uint state = value * 747796405u + 2891336453u;
    const uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float GrainNoise(uint2 cell, uint seed)
{
    return float(GrainPcg(cell.x + GrainPcg(cell.y + GrainPcg(seed)))) * (1.0 / 4294967295.0);
}

// Display-referred film grain: triangular noise per grain cell, new each
// frame, strongest in the mid tones (grain shows least in black and white).
float3 ApplyGrain(float3 color, float2 pixel)
{
    const uint2 cell = uint2(pixel / max(lensExtra.x, 1.0));
    const uint seed = uint(lensExtra.y) * 2u;
    const float noise = GrainNoise(cell, seed) + GrainNoise(cell, seed + 1u) - 1.0;
    const float luma = saturate(dot(color, LuminanceWeights));
    const float response = 0.35 + 0.65 * 4.0 * luma * (1.0 - luma);
    return saturate(color + noise * lens.z * 0.12 * response);
}

float4 PSMain(VertexOutput input) : SV_Target
{
    float4 source = sceneColor.Sample(sceneSampler, input.uv);
    // Chromatic aberration: red and blue sampled a little in and out along
    // the radius, growing toward the edges (lateral colour of a simple lens).
    [branch] if (lens.w > 0.0)
    {
        const float2 shift = (input.uv - 0.5) * lens.w * 0.012;
        source.r = sceneColor.SampleLevel(sceneSampler, input.uv - shift, 0.0).r;
        source.b = sceneColor.SampleLevel(sceneSampler, input.uv + shift, 0.0).b;
    }
    // After TAA the scene's alpha also holds the history age (PackTemporalAlpha).
    source.a = TemporalAlpha(source.a);
    const uint op = asuint(params0.y);
    if (op == 4u)
        return source * params0.w;
    float3 color = max(source.rgb, 0.0);
    // Sharpening after TAA (temporal.z): unsharp mask against the four
    // neighbours, on compressed colour so bright edges do not ring.
    [branch] if (temporal.z > 0.0)
    {
        float width, height;
        sceneColor.GetDimensions(width, height);
        const float2 texel = 1.0 / float2(width, height);
        const float3 neighbours = (TemporalCompress(SampleSource(input.uv + float2(texel.x, 0.0))) +
            TemporalCompress(SampleSource(input.uv - float2(texel.x, 0.0))) +
            TemporalCompress(SampleSource(input.uv + float2(0.0, texel.y))) +
            TemporalCompress(SampleSource(input.uv - float2(0.0, texel.y)))) * 0.25;
        const float3 centre = TemporalCompress(min(color, 32768.0));
        color = TemporalExpand(max(centre + (centre - neighbours) * temporal.z, 0.0));
    }
    [branch] if (params0.w < 0.0)
    {
        const float autoScale = grade.w > 0.5
            ? 0.18 * exp2(-exposureColor.Load(int3(0, 0, 0)).r) : 1.0;
        color = ApplyFxaa(input.uv, min(color, 32768.0),
            max(params0.x, 0.0) * autoScale, -params0.w);
    }
    // Dirt and smudges on the front element scatter the bloom and flare.
    float3 dirt = 0.0;
    [branch] if (lensExtra.w > 0.0)
        dirt = auxiliaryColor0.SampleLevel(sceneSampler, input.uv, 0.0).rgb * lensExtra.w;
    [branch] if (params0.z > 0.0)
    {
        const float3 bloom = bloomColor.SampleLevel(sceneSampler, input.uv, 0.0).rgb *
            grade.z;
        color = lerp(color, bloom, params0.z) + bloom * params0.z * dirt;
    }
    [branch] if (lensExtra.z > 0.0)
        color += auxiliaryColor1.SampleLevel(sceneSampler, input.uv, 0.0).rgb * lensExtra.z * (1.0 + dirt);
    color *= max(params0.x, 0.0);
    // Auto exposure: the adapted average luminance maps to mid grey.
    [branch] if (grade.w > 0.5)
        color *= 0.18 * exp2(-exposureColor.Load(int3(0, 0, 0)).r);
    // Vignette: light falling off toward the corners, before tone mapping
    // like the lens's own darkening.
    [branch] if (lens.x > 0.0)
        color *= Vignette(input.uv);
    if (op == 5u)
        return float4(color, source.a);
    if (op == 3u)
    {
        color = mul(MATRIX_ROWS(float3x3(0.6274, 0.3293, 0.0433,
                                         0.0691, 0.9195, 0.0114,
                                         0.0164, 0.0880, 0.8956)), color);
        return float4(LinearToPq(color), 1.0);
    }
    color = ApplyColorGrade(ToneMap(op, color));
    [branch] if (lens.z > 0.0)
        color = ApplyGrain(color, input.position.xy);
    return float4(LinearToSrgb(color), source.a);
}

// Depth of field (Model::CameraEffectsSettings): a thin-lens circle of
// confusion per pixel from the scene depth (t2, Vulkan binding 3, as the
// TAA resolve), gathered in one pass on a golden-angle spiral whose radius
// grows to the largest blur (scatter-as-gather, after Gustafsson's
// "Bokeh depth of field in a single pass"). A sample counts where its own
// blur reaches the centre pixel, and samples behind the centre are limited
// to twice the centre's blur, so a sharp subject does not smear onto the
// background while a blurred foreground still spills over the subject.
// Runs after TAA and before bloom, exposure and compose.
//   params0    focus distance (m, <= 0: focus on the screen centre), focal
//              length (m), f-number, max blur radius (share of the height)
//   shadowTint depth A, depth B (view depth w = B / (d - A)), sensor
//              height (m), sample count
// Inverse view depth 1 / w = (d - A) / B at uv (0 for the sky: reverse-Z
// 0 is the far plane). depthSize is the depth texture's size.
float DofInverseDepth(float2 uv, float2 depthSize)
{
    const int2 pixel = clamp(int2(uv * depthSize), int2(0, 0), int2(depthSize) - 1);
    const float depth = exposureColor.Load(int3(pixel, 0)).r;
    return max(depth - shadowTint.x, 0.0) / shadowTint.y;
}

// The view depth auto focus aims at: the nearest of five taps around the
// screen centre, so a thin subject in front of a distant background keeps
// the focus. 1e6 when the centre shows only sky.
float DofCentreFocus(float2 depthSize)
{
    float inverse = DofInverseDepth(float2(0.5, 0.5), depthSize);
    [unroll] for (int tap = 0; tap < 4; ++tap)
    {
        const float2 offset = float2(tap & 1 ? 0.02 : -0.02, tap & 2 ? 0.02 : -0.02);
        inverse = max(inverse, DofInverseDepth(0.5 + offset, depthSize));
    }
    return inverse > 0.0 ? 1.0 / inverse : 1e6;
}

// Auto focus easing (1x1 target): eases the focus toward the centre depth
// at params0.y per second over params0.x seconds, in inverse depth so a
// pull from the sky to a near subject is as smooth as one between two near
// ones. t1 holds last frame's result (r = focus distance).
float4 DofFocusPS(VertexOutput input) : SV_Target
{
    float depthWidth, depthHeight;
    exposureColor.GetDimensions(depthWidth, depthHeight);
    const float target = DofCentreFocus(float2(depthWidth, depthHeight));
    float focus = target;
    [branch] if (params0.z > 0.5 && params0.y > 0.0)
    {
        const float previous = bloomColor.Load(int3(0, 0, 0)).r;
        if (previous > 0.0)
        {
            const float blend = 1.0 - exp(-params0.x * params0.y);
            focus = 1.0 / lerp(1.0 / previous, 1.0 / target, blend);
        }
    }
    return float4(focus, target, 0.0, 1.0);
}

// Polygonal aperture (blades >= 3): the distance from the centre to the edge
// of a regular polygon with circumradius 1 along `angle`, so a disc sample
// at (angle, r) lands inside the polygon at r * PolygonRadius.
float PolygonRadius(float angle, float blades, float rotation)
{
    const float sector = 6.2831853 / blades;
    const float local = angle - rotation;
    const float within = local - sector * floor(local / sector) - 0.5 * sector;
    return cos(0.5 * sector) / cos(within);
}

// The thin lens as (cocScale, cocFocus): the circle of confusion of view depth
// z is cocScale - cocFocus / z, a radius in pixels of an image `height` high,
// negative in front of the focus and positive behind it (the diameter on the
// sensor is f^2 / (N (focus - f)) * |1 - focus / z|). `easedFocus` is the auto
// focus distance DofFocusPS wrote; without one (highlightTint.z 0, or the
// target still empty) auto focus takes the centre depth itself.
float2 DofLensCoc(float easedFocus, float height, float2 depthSize)
{
    float focus = params0.x;
    [branch] if (focus <= 0.0)
    {
        focus = highlightTint.z > 0.5 ? easedFocus : 0.0;
        if (!(focus > 0.0))
            focus = DofCentreFocus(depthSize);
    }
    const float focalLength = params0.y;
    focus = max(focus, focalLength * 1.01);
    const float cocScale = 0.5 * focalLength * focalLength / (params0.z * (focus - focalLength)) /
        shadowTint.z * height;
    return float2(cocScale, cocScale * focus);
}

float4 DepthOfFieldPS(VertexOutput input) : SV_Target
{
    float width, height, depthWidth, depthHeight;
    sceneColor.GetDimensions(width, height);
    exposureColor.GetDimensions(depthWidth, depthHeight);
    const float2 depthSize = float2(depthWidth, depthHeight);
    const float2 texel = 1.0 / float2(width, height);
    const float4 centre = sceneColor.SampleLevel(sceneSampler, input.uv, 0.0);
    const float2 lensCoc = DofLensCoc(bloomColor.Load(int3(0, 0, 0)).r, height, depthSize);
    const float cocScale = lensCoc.x, cocFocus = lensCoc.y;
    const float maxRadius = params0.w * height;
    [branch] if (maxRadius < 0.5)
        return centre;
    const float centreInverse = DofInverseDepth(input.uv, depthSize);
    const float centreSize = min(abs(cocScale - cocFocus * centreInverse), maxRadius);
    const float sampleCount = max(shadowTint.w, 8.0);
    // Radius grows by step / radius per sample: about sampleCount samples
    // reach maxRadius. The direction turns by the golden angle each sample.
    const float step = max(maxRadius * maxRadius / (2.0 * sampleCount), 0.5);
    const float2x2 turn = float2x2(-0.7373688, -0.6754904, 0.6754904, -0.7373688);
    float2 direction = float2(1.0, 0.0);
    float3 color = min(max(centre.rgb, 0.0), 32768.0);
    float total = 1.0;
    float radius = step;
    // Aperture blades: each spiral sample moves onto the polygon (its
    // angle advances by the golden angle, 2.39996 rad, per sample).
    const float blades = highlightTint.x;
    float angle = 0.0;
    [loop] for (uint i = 0u; i < 128u; ++i)
    {
        if (radius >= maxRadius || float(i) >= sampleCount * 1.5)
            break;
        direction = mul(turn, direction);
        angle += 2.3999632;
        const float shape = blades >= 3.0 ? PolygonRadius(angle, blades, highlightTint.y) : 1.0;
        const float2 uv = input.uv + direction * (radius * shape * texel);
        const float3 sampleColor = SampleSource(uv);
        const float sampleInverse = DofInverseDepth(uv, depthSize);
        float sampleSize = min(abs(cocScale - cocFocus * sampleInverse), maxRadius);
        // Behind the centre (smaller inverse depth): limited to twice its blur.
        if (sampleInverse < centreInverse)
            sampleSize = min(sampleSize, centreSize * 2.0);
        // The offset lies inside the sample's own polygon of size sampleSize
        // exactly when radius <= sampleSize (both scale by the same shape).
        const float weight = smoothstep(radius - 0.5, radius + 0.5, sampleSize);
        color += lerp(color / total, sampleColor, weight);
        total += 1.0;
        radius += step / radius;
    }
    return float4(color / total, centre.a);
}

// Depth of field at half resolution (PostProcessSettings::dofHalfResolution),
// the same lens and constants as DepthOfFieldPS in five passes:
//   DofPrefilterPS  scene, focus (t1), depth (t2) -> half resolution colour
//                   and signed circle of confusion (half-resolution pixels)
//   DofTilePS       -> per 16x16 tile: largest blur, largest foreground blur
//   DofDilatePS     -> per tile: the blur that reaches it from the tiles
//                   around it (foreground, any)
//   DofGatherPS     -> blurred colour, share covered by a blurred foreground
//   DofCompositePS  -> full resolution, sharp pixels untouched
static const uint DofTileSize = 16u;
// Half-resolution pixels of blur from which a surface in front of the focus
// spills over what is behind it.
static const float DofForegroundBlur = 0.25;

// Four scene pixels to one: the largest blur of the four, and the colour of
// those that share it. At a silhouette the other surface's colour would be
// spread with this one's blur (bright dashes inside a dark foreground).
float4 DofPrefilterPS(VertexOutput input) : SV_Target
{
    float width, height, depthWidth, depthHeight;
    sceneColor.GetDimensions(width, height);
    exposureColor.GetDimensions(depthWidth, depthHeight);
    const float2 size = float2(width, height), depthSize = float2(depthWidth, depthHeight);
    const float2 lensCoc = DofLensCoc(bloomColor.Load(int3(0, 0, 0)).r, height, depthSize);
    const float maxRadius = params0.w * height;
    const int2 base = int2(input.position.xy) * 2;
    float4 pixels[4];
    float largest = 0.0;
    [unroll] for (int i = 0; i < 4; ++i)
    {
        const int2 pixel = min(base + int2(i & 1, i >> 1), int2(size) - 1);
        const float coc = clamp(lensCoc.x - lensCoc.y *
            DofInverseDepth((float2(pixel) + 0.5) / size, depthSize), -maxRadius, maxRadius);
        pixels[i] = float4(min(max(sceneColor.Load(int3(pixel, 0)).rgb, 0.0), 32768.0), coc);
        largest = abs(coc) > abs(largest) ? coc : largest;
    }
    float3 color = 0.0;
    float total = 0.0;
    [unroll] for (int j = 0; j < 4; ++j)
    {
        const float weight = saturate(1.5 - abs(pixels[j].a - largest) / (0.5 + 0.25 * abs(largest))) + 0.0001;
        color += pixels[j].rgb * weight;
        total += weight;
    }
    return float4(color / total, largest * 0.5);
}

float4 DofTilePS(VertexOutput input) : SV_Target
{
    float width, height;
    sceneColor.GetDimensions(width, height);
    const int2 last = int2(width, height) - 1;
    const uint2 base = uint2(input.position.xy) * DofTileSize;
    float largest = 0.0, foreground = 0.0;
    [loop] for (uint i = 0u; i < DofTileSize * DofTileSize; ++i)
    {
        const int2 texel = min(int2(base + uint2(i % DofTileSize, i / DofTileSize)), last);
        const float coc = sceneColor.Load(int3(texel, 0)).a;
        largest = max(largest, abs(coc));
        foreground = max(foreground, -coc);
    }
    return float4(largest, foreground, 0.0, 1.0);
}

// highlightTint.w = tiles the largest blur can cross.
float4 DofDilatePS(VertexOutput input) : SV_Target
{
    float width, height;
    sceneColor.GetDimensions(width, height);
    const int2 last = int2(width, height) - 1;
    const int2 centre = int2(input.position.xy);
    const int reach = int(highlightTint.w);
    const uint side = uint(reach) * 2u + 1u;
    float2 result = 0.0;
    [loop] for (uint i = 0u; i < side * side; ++i)
    {
        const int2 offset = int2(i % side, i / side) - reach;
        const int2 tile = centre + offset;
        if (any(tile < 0) || any(tile > last))
            continue;
        const float2 blur = sceneColor.Load(int3(tile, 0)).rg;
        // Pixels between the two tiles' nearest edges.
        const float2 gap = float2(max(abs(offset) - 1, 0)) * float(DofTileSize);
        const float distance = length(gap);
        result = max(result, float2(blur.y >= distance ? blur.y : 0.0, blur.x >= distance ? blur.x : 0.0));
    }
    return float4(result, 0.0, 1.0);
}

// The gather of DepthOfFieldPS on the half-resolution image. The spiral
// covers only the blur that can reach this pixel: its own (up to twice, for a
// blurrier background) or a foreground's from the tiles around it, so small
// blurs keep their samples whatever the largest blur allowed.
float4 DofGatherPS(VertexOutput input) : SV_Target
{
    float width, height;
    sceneColor.GetDimensions(width, height);
    const int2 last = int2(width, height) - 1;
    const int2 pixel = int2(input.position.xy);
    const float4 centre = sceneColor.Load(int3(pixel, 0));
    const float2 reach = bloomColor.Load(int3(uint2(pixel) / DofTileSize, 0)).rg;
    const float centreSize = abs(centre.a);
    const float radiusLimit = max(reach.x, min(centreSize * 2.0, reach.y));
    [branch] if (radiusLimit < 0.25)
        return float4(centre.rgb, 0.0);
    const float gatherRadius = radiusLimit + 0.5;
    // Small blurs need no more samples than the pixels they cover.
    const float sampleCount = clamp(ceil(3.1415927 * gatherRadius * gatherRadius), 8.0,
        clamp(shadowTint.w, 8.0, 128.0));
    const float2x2 turn = float2x2(-0.7373688, -0.6754904, 0.6754904, -0.7373688);
    const float blades = highlightTint.x;
    float2 direction = float2(1.0, 0.0);
    float angle = 0.0;
    // Two layers: the blurred foreground, and what is behind it. The share the
    // foreground covers is measured alike on both sides of its edge: each of
    // its samples spreads over its own circle of confusion.
    const bool centreForeground = centre.a < -DofForegroundBlur;
    float4 foreground = float4(centre.rgb, 1.0) * (centreForeground ? 1.0 : 0.0);
    float4 background = float4(centre.rgb, 1.0) * (centreForeground ? 0.0 : 1.0);
    float covered = 0.0;
    [loop] for (float i = 0.0; i < sampleCount; i += 1.0)
    {
        direction = mul(turn, direction);
        angle += 2.3999632;
        const float radius = sqrt((i + 0.5) / sampleCount) * gatherRadius;
        const float shape = blades >= 3.0 ? PolygonRadius(angle, blades, highlightTint.y) : 1.0;
        const int2 texel = clamp(int2(floor(input.position.xy + direction * (radius * shape))), int2(0, 0), last);
        const float4 tap = sceneColor.Load(int3(texel, 0));
        float tapSize = abs(tap.a);
        const bool tapForeground = tap.a < -DofForegroundBlur;
        // Behind the centre: limited to twice the centre's blur. Seen through
        // a blurred foreground: as far as that one is blurred.
        if (!tapForeground && centreForeground)
            tapSize = centreSize;
        else if (tap.a > centre.a)
            tapSize = min(tapSize, centreSize * 2.0);
        const float weight = smoothstep(radius - 0.5, radius + 0.5, tapSize);
        if (tapForeground)
        {
            foreground += float4(tap.rgb, 1.0) * weight;
            // 0.05: what the soft edge of the weight adds to the circle.
            covered += weight / (tapSize * tapSize + 0.05);
        }
        else
            background += float4(tap.rgb, 1.0) * weight;
    }
    // Alpha: the share of the colour that is blurred foreground.
    const float share = background.a > 0.0 ? saturate(covered * gatherRadius * gatherRadius / sampleCount) : 1.0;
    return float4(lerp(background.rgb / max(background.a, 0.001), foreground.rgb / max(foreground.a, 0.001), share), share);
}

// Scene t0, gather t1, depth t2, prefiltered t3, focus t4. A blurred pixel
// takes the gather, from the texels blurred like it; a sharp one keeps its
// own colour under the share a blurred foreground covers. Both blend the 3x3
// texels around the pixel (quadratic B-spline), which hides the gather's
// half-resolution steps.
float4 DofCompositePS(VertexOutput input) : SV_Target
{
    float width, height, depthWidth, depthHeight, halfWidth, halfHeight;
    sceneColor.GetDimensions(width, height);
    exposureColor.GetDimensions(depthWidth, depthHeight);
    bloomColor.GetDimensions(halfWidth, halfHeight);
    const float2 depthSize = float2(depthWidth, depthHeight), halfSize = float2(halfWidth, halfHeight);
    const float4 scene = sceneColor.Load(int3(input.position.xy, 0));
    const float2 lensCoc = DofLensCoc(auxiliaryColor1.Load(int3(0, 0, 0)).r, height, depthSize);
    const float maxRadius = params0.w * height;
    const float coc = clamp(lensCoc.x - lensCoc.y * DofInverseDepth(input.uv, depthSize), -maxRadius, maxRadius);
    const float own = smoothstep(0.5, 2.0, abs(coc));
    const float2 halfPosition = input.position.xy * 0.5;
    [branch] if (own <= 0.0 && bloomColor.SampleLevel(sceneSampler, halfPosition / halfSize, 0.0).a <= 0.0)
        return scene;
    const float3 sharp = min(max(scene.rgb, 0.0), 32768.0);
    const int2 nearest = int2(halfPosition);
    const float2 d = halfPosition - float2(nearest) - 0.5;
    const float2 spline[3] = { 0.5 * (0.5 - d) * (0.5 - d), 0.75 - d * d, 0.5 * (0.5 + d) * (0.5 + d) };
    float3 blurred = 0.0, covered = 0.0;
    float total = 0.0;
    [unroll] for (int y = 0; y < 3; ++y)
    [unroll] for (int x = 0; x < 3; ++x)
    {
        const int3 texel = int3(clamp(nearest + int2(x - 1, y - 1), int2(0, 0), int2(halfSize) - 1), 0);
        const float4 gathered = bloomColor.Load(texel);
        const float4 unblurred = auxiliaryColor0.Load(texel);
        const float share = spline[x].x * spline[y].y;
        const float weight = (share + 0.001) /
            (0.05 + abs(unblurred.a * 2.0 - coc) / max(abs(coc), 1.0));
        blurred += gathered.rgb * weight;
        total += weight;
        // Over a sharp texel the gather holds that texel's own colour under
        // the foreground: take it out, and put this pixel's there instead. On
        // a foreground texel the rest is background already.
        const float behind = 1.0 - gathered.a;
        const float3 over = unblurred.a < -DofForegroundBlur ? gathered.rgb
            : sharp * behind + max(gathered.rgb - unblurred.rgb * behind, 0.0);
        covered += lerp(sharp, over, saturate(gathered.a * 8.0)) * share;
    }
    return float4(lerp(covered, blurred / total, own), scene.a);
}

// Camera motion blur (after TAA and depth of field). Each pixel's motion
// since the last frame comes from its depth and the unjittered reprojection
// (rows in params0/shadowTint/highlightTint/grade, as the temporal resolve
// takes them); temporal = (share of that motion the shutter sees, max blur
// radius in pixels, sample count). The gather runs along the motion,
// centred on the pixel, jittered per pixel against banding. A nearer sample
// only counts where its own blur reaches this pixel, so a sharp foreground
// edge does not smear into the background behind it.
float2 MotionPixels(float2 uv, float device, float2 size)
{
    const float4 clip = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, device, 1.0);
    const float4 previous = float4(dot(params0, clip), dot(shadowTint, clip),
        dot(highlightTint, clip), dot(grade, clip));
    if (abs(previous.w) < 1e-6)
        return 0.0;
    const float2 previousUv = previous.xy / previous.w * float2(0.5, -0.5) + 0.5;
    const float2 motion = (uv - previousUv) * size * temporal.x;
    const float pixels = length(motion);
    return pixels > temporal.y ? motion * (temporal.y / pixels) : motion;
}

float4 MotionBlurPS(VertexOutput input) : SV_Target
{
    float width, height, depthWidth, depthHeight;
    sceneColor.GetDimensions(width, height);
    exposureColor.GetDimensions(depthWidth, depthHeight);
    const float2 size = float2(width, height);
    const float2 depthSize = float2(depthWidth, depthHeight);
    const float4 centre = sceneColor.SampleLevel(sceneSampler, input.uv, 0.0);
    const int2 centrePixel = clamp(int2(input.uv * depthSize), int2(0, 0), int2(depthSize) - 1);
    const float centreDevice = exposureColor.Load(int3(centrePixel, 0)).r;
    const float2 motion = MotionPixels(input.uv, centreDevice, size);
    const float motionLength = length(motion);
    [branch] if (motionLength < 0.5)
        return centre;
    const float sampleCount = clamp(temporal.z, 4.0, 32.0);
    // Interleaved gradient noise (Jimenez): one offset per pixel.
    const float noise = frac(52.9829189 * frac(dot(input.position.xy, float2(0.06711056, 0.00583715))));
    float3 color = min(max(centre.rgb, 0.0), 32768.0);
    float total = 1.0;
    [loop] for (float i = 0.0; i < sampleCount; i += 1.0)
    {
        const float t = (i + noise) / sampleCount - 0.5;
        const float2 offset = motion * t;
        const float2 uv = input.uv + offset / size;
        if (any(uv < 0.0) || any(uv > 1.0))
            continue;
        const int2 pixel = clamp(int2(uv * depthSize), int2(0, 0), int2(depthSize) - 1);
        const float device = exposureColor.Load(int3(pixel, 0)).r;
        float weight = 1.0;
        // Reverse Z: a larger device depth is nearer than the centre.
        [branch] if (device > centreDevice * 1.02 + 1e-6)
        {
            const float reach = 0.5 * length(MotionPixels(uv, device, size));
            weight = saturate(reach - length(offset) + 1.0);
        }
        color += SampleSource(uv) * weight;
        total += weight;
    }
    return float4(color / total, centre.a);
}
