#ifdef VULKAN
[[vk::binding(0, 0)]] Texture2D fontAtlas;
[[vk::binding(6, 0)]] SamplerState fontSampler;
#else
Texture2D fontAtlas : register(t0);
SamplerState fontSampler : register(s0);
#endif

#include "../Portable.hlsli"

struct VSInput
{
    float2 position : POSITION;
    float2 uv : TEXCOORD;
    float4 color : COLOR;
};

struct PSInput
{
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD;
    float4 color : COLOR;
};

PSInput VSMain(VSInput input)
{
    PSInput output;
    output.position = float4(input.position, 0.0, 1.0);
    output.uv = input.uv;
    output.color = input.color;
    return output;
}

// UVs past NEAREST_UV_OFFSET (UIDrawList.h NearestUvOffset) mark a Nearest image: the texel
// under the pixel, in the mip the sampler would pick (rounded to one level).
static const float NEAREST_UV_OFFSET = 4.0;

float4 PSImage(PSInput input) : SV_TARGET
{
    [branch] if (input.uv.x > NEAREST_UV_OFFSET - 1.0)
    {
        const float2 uv = input.uv - NEAREST_UV_OFFSET;
        uint width = 1u, height = 1u, levels = 1u;
        fontAtlas.GetDimensions(0, width, height, levels);
        const float lod = LEVEL_OF_DETAIL(fontAtlas, fontSampler, uv);
        const uint level = (uint)clamp(round(lod), 0.0, (float)levels - 1.0);
        const float2 size = float2(max(width >> level, 1u), max(height >> level, 1u));
        const float2 texel = clamp(floor(uv * size), 0.0, size - 1.0);
        return fontAtlas.SampleLevel(fontSampler, (texel + 0.5) / size, (float)level) * input.color;
    }
    return fontAtlas.Sample(fontSampler, input.uv) * input.color;
}

// Presented-image overlay (UI drawn after post-processing, onto the 8-bit
// output): UI colours are linear like the scene's, so encode them as the
// composition pass encodes its output; no exposure or tone mapping.
float3 UiLinearToSrgb(float3 color)
{
    color = saturate(color);
    return lerp(color * 12.92, 1.055 * pow(color, 1.0 / 2.4) - 0.055,
        step(0.0031308, color));
}

float4 PSOutput(PSInput input) : SV_TARGET
{
    const float4 color = PSImage(input);
    return float4(UiLinearToSrgb(color.rgb), color.a);
}

// Offline Vulkan shader packaging expects the conventional entry point.
float4 PSMain(PSInput input) : SV_TARGET
{
    return PSImage(input);
}
