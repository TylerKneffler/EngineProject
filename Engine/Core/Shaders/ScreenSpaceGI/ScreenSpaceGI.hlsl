// Screen-space indirect light (SceneSettings::screenSpaceGI): one bounce of
// diffuse light from what is on screen, at half resolution, accumulated over
// frames. Lit ground warms the walls beside it, a red facade tints the street,
// emissive surfaces light their surroundings.
//
// Horizon slices as in AmbientOcclusion.hlsl, but with a visibility bitmask
// (Therrien, Levesque, Gilet 2023) instead of one horizon angle: the half
// circle above the surface in each slice is 32 sectors; every depth sample
// covers the sectors between its front face and a point `thickness` behind it,
// and the sectors no nearer sample covered receive that sample's colour,
// weighted by the cosine to the surface normal. Light passes behind thin
// objects, and nothing is counted twice.
//
// Runs after ReflectionColor.hlsl, which writes this frame's colour plane and
// the header below into the same buffer. The colour includes the indirect
// light of the frame before, so further bounces build up over frames.
//
// Output buffer layout after the colour plane (AmbientOcclusion.hlsl,
// ReflectionColor.hlsl; N = half width * half height, uints):
//   [28 + 3N .. 28 + 3N + 3]  header: intensity (0 = off; float as asuint), 0, 0, 0
//   [32 + 3N + y * width + x]  RGB9E5 incoming light / pi, before the intensity
//            (Object.hlsl ScreenIndirectLight applies it and the albedo)
//
// Buffers: t0 scene depth (float per full-resolution pixel, row pitch
// extent.w), t1 the previous frame's output (history), u0 the output. Vulkan:
// binding 0 = t0, 1 = u0, 2 = t1.

// cameraPositionScaleX .. extent: as in AmbientOcclusion.hlsl
// params: radius (m), thickness (m), steps per side, frame index
// params2: weight of this frame against history (1 = no history), brightest
//          light a sample gives, unused
#include "../Portable.hlsli"

#ifdef VULKAN
struct ScreenSpaceGIConstants
{
    float4 cameraPositionScaleX;
    float4 cameraRightScaleY;
    float4 cameraUpDepthA;
    float4 cameraForwardDepthB;
    uint4 extent;
    float4 params;
    float4 params2;
};
[[vk::push_constant]] ScreenSpaceGIConstants cb;
#define cameraPositionScaleX cb.cameraPositionScaleX
#define cameraRightScaleY cb.cameraRightScaleY
#define cameraUpDepthA cb.cameraUpDepthA
#define cameraForwardDepthB cb.cameraForwardDepthB
#define extent cb.extent
#define params cb.params
#define params2 cb.params2
[[vk::binding(0, 0)]] StructuredBuffer<float> sceneDepth;
[[vk::binding(1, 0)]] RWStructuredBuffer<uint> occlusionOutput;
[[vk::binding(2, 0)]] StructuredBuffer<uint> occlusionHistory;
#else
cbuffer ScreenSpaceGICB : register(b0)
{
    float4 cameraPositionScaleX;
    float4 cameraRightScaleY;
    float4 cameraUpDepthA;
    float4 cameraForwardDepthB;
    uint4 extent;
    float4 params;
    float4 params2;
};
StructuredBuffer<float> sceneDepth : register(t0);
RWStructuredBuffer<uint> occlusionOutput : register(u0);
StructuredBuffer<uint> occlusionHistory : register(t1);
#endif

static const uint HeaderSize = 16u;
static const float Pi = 3.14159265;
static const uint SliceCount = 2u;
static const float SectorCount = 32.0;

uint2 FullExtent() { return extent.xy; }
uint2 HalfExtent() { return uint2(extent.z & 0xFFFFu, extent.z >> 16); }

float DepthAt(int2 pixel)
{
    pixel = clamp(pixel, int2(0, 0), int2(FullExtent()) - 1);
    return sceneDepth[pixel.y * extent.w + pixel.x];
}

// View space: x right, y up, z forward (= view depth w).
float3 ViewPosition(float2 pixel, float depth)
{
    const float2 size = float2(FullExtent());
    const float2 ndc = float2(pixel.x / size.x * 2.0 - 1.0, 1.0 - pixel.y / size.y * 2.0);
    const float w = cameraForwardDepthB.w / (max(depth, 1e-6) - cameraUpDepthA.w);
    return float3(ndc.x * w / cameraPositionScaleX.w, ndc.y * w / cameraRightScaleY.w, w);
}

float3 ViewPositionAt(int2 pixel)
{
    return ViewPosition(float2(pixel) + 0.5, DepthAt(pixel));
}

float InterleavedGradientNoise(float2 pixel)
{
    return frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))));
}

float3 DecodeRgb9e5(uint packed)
{
    const float scale = exp2((float)(packed >> 27) - 24.0);
    return float3((float)(packed & 511u), (float)((packed >> 9) & 511u),
        (float)((packed >> 18) & 511u)) * scale;
}

// As in ReflectionColor.hlsl.
uint PackRgb9e5(float3 color)
{
    color = clamp(color, 0.0, 65408.0);
    const float largest = max(color.r, max(color.g, color.b));
    int exponent = max(-16, (int)floor(log2(max(largest, 1.0e-20)))) + 16;
    float denominator = exp2((float)(exponent - 15 - 9));
    if (floor(largest / denominator + 0.5) >= 512.0)
    {
        denominator *= 2.0;
        exponent += 1;
    }
    const uint3 mantissa = (uint3)min(floor(color / denominator + 0.5), 511.0);
    return mantissa.r | (mantissa.g << 9) | (mantissa.b << 18) | ((uint)clamp(exponent, 0, 31) << 27);
}

// Normal from the flatter neighbour on each axis, toward the camera.
float3 ViewNormal(int2 pixel, float3 position)
{
    const float3 left = ViewPositionAt(pixel - int2(2, 0));
    const float3 right = ViewPositionAt(pixel + int2(2, 0));
    const float3 up = ViewPositionAt(pixel - int2(0, 2));
    const float3 down = ViewPositionAt(pixel + int2(0, 2));
    const float3 dx = abs(right.z - position.z) < abs(position.z - left.z)
        ? right - position : position - left;
    const float3 dy = abs(up.z - position.z) < abs(position.z - down.z)
        ? up - position : position - down;
    const float3 crossed = cross(dy, dx);
    const float3 normal = crossed * rsqrt(max(dot(crossed, crossed), 1e-20));
    return dot(normal, position) > 0.0 ? -normal : normal;
}

float3 GatherLight(int2 pixel, float2 halfPixel, float3 position)
{
    const uint2 halfExtent = HalfExtent();
    const uint colorBase = 28u + 2u * halfExtent.x * halfExtent.y;
    const float3 view = normalize(-position);
    const float3 normal = ViewNormal(pixel, position);
    const float radius = max(params.x, 0.01);
    const float thickness = params.y;
    const uint steps = clamp(uint(params.z + 0.5), 2u, 32u);
    const float pixelsPerMetre = cameraPositionScaleX.w * 0.5 * float(FullExtent().x) / position.z;
    // Full-resolution pixels; near surfaces stop at a third of the screen.
    const float screenRadius = min(radius * pixelsPerMetre, float(FullExtent().x) * 0.33);
    if (screenRadius < 4.0)
        return 0.0;
    // Just off the surface, so its own plane does not cover its sectors.
    const float3 origin = position + normal * (1.5 / pixelsPerMetre);
    const float2 center = float2(pixel) + 0.5;
    const float noise = InterleavedGradientNoise(halfPixel + params.w * 5.588238);
    const float jitter = InterleavedGradientNoise(halfPixel.yx * 1.37 + params.w * 3.1);

    // No break/continue in these loops (see AmbientOcclusion.hlsl).
    float3 light = 0.0;
    [unroll] for (uint slice = 0u; slice < SliceCount; ++slice)
    {
        const float phi = (float(slice) + noise) * (Pi / float(SliceCount));
        const float2 direction = float2(cos(phi), sin(phi)); // screen, y down
        const float3 sliceDirection = float3(direction.x, -direction.y, 0.0);
        const float3 axis = normalize(cross(sliceDirection, view));
        const float3 ortho = sliceDirection - dot(sliceDirection, view) * view;
        const float3 projected = normal - axis * dot(normal, axis);
        const float projectedLength = max(length(projected), 1e-4);
        const float n = (dot(ortho, projected) < 0.0 ? -1.0 : 1.0) *
            acos(clamp(dot(projected, view) / projectedLength, -1.0, 1.0));
        uint covered = 0u;
        [loop] for (uint index = 0u; index < steps * 2u; ++index)
        {
            // The two sides take turns, nearest first.
            const float side = (index & 1u) ? 1.0 : -1.0;
            const uint stepIndex = index >> 1;
            float t = (float(stepIndex) + jitter) / float(steps);
            t *= t;
            const float offsetPixels = max(t * screenRadius, 2.0 * float(stepIndex) + 2.0);
            const int2 at = int2(floor(center + direction * (side * offsetPixels)));
            const bool inside = all(at >= 0) && all(at < int2(FullExtent()));
            const float depth = inside ? DepthAt(at) : 0.0;
            [branch] if (depth > 0.0)
            {
                const float3 samplePosition = ViewPosition(float2(at) + 0.5, depth);
                const float3 delta = samplePosition - origin;
                const float distanceSquared = max(dot(delta, delta), 1e-8);
                const float3 toSample = delta * rsqrt(distanceSquared);
                const float3 back = normalize(delta - view * thickness);
                // Angles from the view direction, then sectors of the half
                // circle around the projected normal.
                const float front = side * acos(clamp(dot(toSample, view), -1.0, 1.0));
                const float behind = side * acos(clamp(dot(back, view), -1.0, 1.0));
                const float a = saturate((front - n) / Pi + 0.5);
                const float b = saturate((behind - n) / Pi + 0.5);
                // Arcs thinner than a sector cover one in proportion to their width.
                const uint first = uint(min(min(a, b) * SectorCount + jitter, SectorCount));
                const uint last = uint(min(max(a, b) * SectorCount + jitter, SectorCount));
                const uint count = last - first;
                const uint bits = count == 0u ? 0u
                    : (0xFFFFFFFFu >> (32u - count)) << min(first, 31u);
                const uint fresh = bits & ~covered;
                covered |= bits;
                const float falloff = saturate(2.0 - 2.0 * sqrt(distanceSquared) / radius);
                [branch] if (fresh != 0u && falloff > 0.0)
                {
                    const uint2 texel = min(uint2(at) / 2u, halfExtent - 1u);
                    float3 color = DecodeRgb9e5(occlusionOutput[colorBase + texel.y * halfExtent.x + texel.x]);
                    const float brightest = max(color.r, max(color.g, color.b));
                    color *= min(1.0, params2.y / max(brightest, 1e-6));
                    // Seen from behind, the surface's lit side faces away.
                    const float facing = saturate(-4.0 * dot(ViewNormal(at, samplePosition), toSample));
                    // Cosine and solid angle at the middle of the covered arc.
                    const float theta = (0.5 * (a + b) - 0.5) * Pi;
                    const float weight = projectedLength * cos(theta) * abs(sin(theta + n));
                    light += color * (facing * falloff * weight * float(countbits(fresh)) * (Pi / SectorCount));
                }
            }
        }
    }
    return light / float(SliceCount);
}

[numthreads(64, 1, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    const uint2 halfExtent = HalfExtent();
    const uint count = halfExtent.x * halfExtent.y;
    if (id.x >= count)
        return;
    const uint outputIndex = 32u + 3u * count + id.x;
    const uint2 halfPixel = uint2(id.x % halfExtent.x, id.x / halfExtent.x);
    // The nearest surface of the 2x2 block, as the AO pass chose (its stored
    // depth is the one the history and the surfaces match against).
    int2 chosen = int2(halfPixel * 2u) + 1;
    float depth = 0.0, nearest = 3.4e38;
    [unroll] for (uint corner = 0u; corner < 4u; ++corner)
    {
        const int2 at = int2(halfPixel * 2u) + int2(corner & 1u, corner >> 1);
        const float cornerDepth = DepthAt(at);
        const float z = cornerDepth > 0.0
            ? cameraForwardDepthB.w / (cornerDepth - cameraUpDepthA.w) : 3.4e38;
        if (z < nearest) { nearest = z; depth = cornerDepth; chosen = at; }
    }
    if (depth <= 0.0)
    {
        occlusionOutput[outputIndex] = 0u;
        return;
    }
    const float3 position = ViewPosition(float2(chosen) + 0.5, depth);
    float3 light = GatherLight(chosen, float2(halfPixel) + 0.5, position);
    if (ANY_NOT_FINITE(light))
        light = 0.0;

    // Temporal accumulation through the history's camera.
    [branch] if (params2.x < 1.0 && asfloat(occlusionHistory[11]) > 0.5)
    {
        const uint historyPacked = occlusionHistory[15];
        const int2 historyExtent = int2(historyPacked & 0xFFFFu, historyPacked >> 16);
        const uint historyCount = uint(historyExtent.x * historyExtent.y);
        const float3 world = cameraPositionScaleX.xyz + cameraRightScaleY.xyz * position.x +
            cameraUpDepthA.xyz * position.y + cameraForwardDepthB.xyz * position.z;
        const float3 offset = world - asfloat(uint3(occlusionHistory[0], occlusionHistory[1],
            occlusionHistory[2]));
        const float w = dot(offset, asfloat(uint3(occlusionHistory[12], occlusionHistory[13],
            occlusionHistory[14])));
        [branch] if (w > 0.01 && historyCount > 0u &&
            asfloat(occlusionHistory[28u + 3u * historyCount]) > 0.0)
        {
            const float2 ndc = float2(
                asfloat(occlusionHistory[3]) * dot(offset, asfloat(uint3(occlusionHistory[4],
                    occlusionHistory[5], occlusionHistory[6]))),
                asfloat(occlusionHistory[7]) * dot(offset, asfloat(uint3(occlusionHistory[8],
                    occlusionHistory[9], occlusionHistory[10])))) / w;
            const float2 texel = (ndc * float2(0.5, -0.5) + 0.5) * float2(historyExtent) - 0.5;
            const int2 base = int2(floor(texel));
            const float2 f = texel - float2(base);
            float3 history = 0.0;
            float weight = 0.0;
            [unroll] for (uint tap = 0u; tap < 4u; ++tap)
            {
                const int2 offsetTexel = int2(tap & 1u, tap >> 1);
                const int2 unclamped = base + offsetTexel;
                const bool inside = all(unclamped >= 0) && all(unclamped < historyExtent);
                const int2 coordinate = clamp(unclamped, int2(0, 0), historyExtent - 1);
                const uint index = uint(coordinate.y * historyExtent.x + coordinate.x);
                const float storedDepth = f16tof32(occlusionHistory[HeaderSize + index] >> 16);
                const float bilinear = (offsetTexel.x ? f.x : 1.0 - f.x) *
                    (offsetTexel.y ? f.y : 1.0 - f.y);
                const float match = inside && abs(storedDepth - w) <= 0.03 * w + 0.05 ? bilinear : 0.0;
                history += match * DecodeRgb9e5(occlusionHistory[32u + 3u * historyCount + index]);
                weight += match;
            }
            if (weight > 0.25)
                light = lerp(history / weight, light, params2.x);
        }
    }
    occlusionOutput[outputIndex] = PackRgb9e5(light);
}
