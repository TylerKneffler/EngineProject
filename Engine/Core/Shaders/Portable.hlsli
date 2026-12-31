// What the shader languages do differently. The WebGPU renderer's shaders are made from this
// same HLSL (cmake/Shaders.cmake: DXC to SPIR-V, Tint to WGSL, with WEBGPU defined) and are
// compiled with this file in front, so a shader includes it only when it uses a macro below.
#ifndef ENGINE_PORTABLE_HLSLI
#define ENGINE_PORTABLE_HLSLI

#ifdef WEBGPU
// Tint cannot read matrices the way HLSL keeps them in buffers, so they are declared the other
// way round (-Zpr) and a shader sees them transposed. mul() with its arguments swapped then
// gives the same result; 2x2 matrices are only ever made in the shader and stay as they are.
float4 PortableMul(float4x4 m, float4 v) { return mul(v, m); }
float4 PortableMul(float4 v, float4x4 m) { return mul(m, v); }
float4x4 PortableMul(float4x4 a, float4x4 b) { return mul(b, a); }
float3 PortableMul(float3x3 m, float3 v) { return mul(v, m); }
float3 PortableMul(float3 v, float3x3 m) { return mul(m, v); }
float3x3 PortableMul(float3x3 a, float3x3 b) { return mul(b, a); }
float2 PortableMul(float2x2 m, float2 v) { return mul(m, v); }
float2 PortableMul(float2 v, float2x2 m) { return mul(v, m); }
#define mul PortableMul
// Between a matrix from a buffer (or for mul) and one whose rows are m[0], m[1], ...
#define MATRIX_ROWS(m) transpose(m)

// WGSL has no query for the mip a sample would read.
float PortableLevelOfDetail(Texture2D map, float2 uv)
{
    uint width, height;
    map.GetDimensions(width, height);
    const float2 alongX = ddx(uv) * float2(width, height), alongY = ddy(uv) * float2(width, height);
    return 0.5 * log2(max(max(dot(alongX, alongX), dot(alongY, alongY)), 1e-12));
}
#define LEVEL_OF_DETAIL(map, mapSampler, uv) PortableLevelOfDetail(map, uv)

// Nor tests for NaN and infinity, which it lets a compiler assume away, nor constants of them.
bool PortableNotFinite(float4 v) { return any((asuint(v) & 0x7F800000u) == 0x7F800000u); }
bool PortableNotFinite(float3 v) { return PortableNotFinite(float4(v, 0.0)); }
bool PortableNotFinite(float v) { return PortableNotFinite(float4(v, 0.0, 0.0, 0.0)); }
#define ANY_NAN(v) PortableNotFinite(v)
#define ANY_NOT_FINITE(v) PortableNotFinite(v)
#define NAN_VALUE(notConstant) asfloat(0x7FC00000u | (asuint(notConstant) & 1u))
#else
#define MATRIX_ROWS(m) (m)
#define LEVEL_OF_DETAIL(map, mapSampler, uv) map.CalculateLevelOfDetailUnclamped(mapSampler, uv)
#define ANY_NAN(v) any(isnan(v))
#define ANY_NOT_FINITE(v) (any(isnan(v)) || any(isinf(v)))
#define NAN_VALUE(notConstant) asfloat(0x7FC00000u)
#endif

#endif
