// Screen-space reflections, colour side: the scene colour as drawn this frame
// (IGraphicsContext::CopySceneColor, opaque surfaces before transparents and
// post effects; linear HDR) downsampled to the ambient occlusion buffer's half
// resolution and packed into a plane of that buffer, behind a header with the
// scene's reflection settings. Object.hlsl traces reflection rays through the
// buffer's half-resolution view depth next frame (ScreenSpaceReflection in
// ObjectResources.hlsli) and takes the colour where they hit.
//
// Runs after AmbientOcclusion.hlsl's CSMain, which writes the camera header and
// the depth into the same buffer. With reflections and indirect light both off
// only the headers are written. ScreenSpaceGI.hlsl gathers from the same colour.
//
// Output buffer layout after the AO and contact planes (AmbientOcclusion.hlsl;
// N = half width * half height, uints):
//   [20 + 2N .. 20 + 2N + 7]  header: intensity (0 = off), max roughness,
//            max distance (m), thickness (m), ray steps, edge fade, specular
//            occlusion strength (AmbientOcclusionSettings), 0 (floats as asuint)
//   [28 + 2N + y * width + x]  RGB9E5 colour
//   [28 + 3N .. 28 + 3N + 3]  indirect light header (ScreenSpaceGI.hlsl):
//            intensity (0 = off), 0, 0, 0
//
// Buffers: t0 scene colour (two uints per full-resolution pixel: f16 r | g << 16,
// b | a << 16; row pitch extent.w pixels), u0 the AO output. Vulkan: binding 0 =
// t0, 1 = u0.

#include "../Portable.hlsli"

#ifdef VULKAN
struct ReflectionColorConstants
{
    uint4 extent;
    float4 params;
    float4 params2;
};
[[vk::push_constant]] ReflectionColorConstants cb;
#define extent cb.extent
#define params cb.params
#define params2 cb.params2
[[vk::binding(0, 0)]] StructuredBuffer<uint> sceneColor;
[[vk::binding(1, 0)]] RWStructuredBuffer<uint> occlusionOutput;
#else
// extent: full width, full height, half width | half height << 16, colour row
//         pitch (pixels)
// params: intensity, max roughness, max distance (m), thickness (m)
// params2: ray steps, edge fade, indirect light intensity (0 = off), specular
//          occlusion strength
cbuffer ReflectionColorCB : register(b0)
{
    uint4 extent;
    float4 params;
    float4 params2;
};
StructuredBuffer<uint> sceneColor : register(t0);
RWStructuredBuffer<uint> occlusionOutput : register(u0);
#endif

// Shared-exponent RGB (9-bit mantissas, 5-bit exponent, bias 15): HDR colour in
// one uint, up to 65408.
uint PackRgb9e5(float3 color)
{
    const float maximum = 65408.0;
    color = clamp(color, 0.0, maximum);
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

float3 LoadColor(uint2 pixel)
{
    const uint index = (pixel.y * extent.w + pixel.x) * 2u;
    const uint rg = sceneColor[index];
    const uint ba = sceneColor[index + 1u];
    const float3 color = float3(f16tof32(rg & 0xFFFFu), f16tof32(rg >> 16), f16tof32(ba & 0xFFFFu));
    // NaN or negative output from a shader must not spread through reflections.
    return ANY_NAN(color) ? float3(0.0, 0.0, 0.0) : max(color, 0.0);
}

[numthreads(64, 1, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    const uint halfWidth = extent.z & 0xFFFFu;
    const uint halfHeight = extent.z >> 16;
    const uint count = halfWidth * halfHeight;
    const uint headerBase = 20u + 2u * count;
    if (id.x == 0u)
    {
        occlusionOutput[headerBase + 0u] = asuint(params.x);
        occlusionOutput[headerBase + 1u] = asuint(params.y);
        occlusionOutput[headerBase + 2u] = asuint(params.z);
        occlusionOutput[headerBase + 3u] = asuint(params.w);
        occlusionOutput[headerBase + 4u] = asuint(params2.x);
        occlusionOutput[headerBase + 5u] = asuint(params2.y);
        occlusionOutput[headerBase + 6u] = asuint(params2.w);
        occlusionOutput[headerBase + 7u] = 0u;
        const uint indirectBase = headerBase + 8u + count;
        occlusionOutput[indirectBase + 0u] = asuint(params2.z);
        occlusionOutput[indirectBase + 1u] = 0u;
        occlusionOutput[indirectBase + 2u] = 0u;
        occlusionOutput[indirectBase + 3u] = 0u;
    }
    if (!(params.x > 0.0 || params2.z > 0.0) || id.x >= count)
        return;
    const uint2 texel = uint2(id.x % halfWidth, id.x / halfWidth);
    const uint2 base = texel * 2u;
    const uint2 last = uint2(extent.x - 1u, extent.y - 1u);
    // Box average of the 2x2 full-resolution pixels under the texel.
    const float3 color = 0.25 * (LoadColor(min(base, last)) + LoadColor(min(base + uint2(1, 0), last)) +
        LoadColor(min(base + uint2(0, 1), last)) + LoadColor(min(base + uint2(1, 1), last)));
    occlusionOutput[headerBase + 8u + id.x] = PackRgb9e5(color);
}
