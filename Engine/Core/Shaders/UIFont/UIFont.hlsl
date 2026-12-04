#ifdef VULKAN
[[vk::binding(0, 0)]] Texture2D fontAtlas;
[[vk::binding(6, 0)]] SamplerState fontSampler;
#else
Texture2D fontAtlas : register(t0);
SamplerState fontSampler : register(s0);
#endif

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
    const float coverage = fontAtlas.Sample(fontSampler, input.uv).a;
    clip(coverage - (1.0 / 255.0));
    return float4(UiLinearToSrgb(input.color.rgb), input.color.a * coverage);
}

float4 PSMain(PSInput input) : SV_TARGET
{
    // Atlases are oversampled grayscale coverage at the requested font size,
    // so no distance-field threshold or artificial outline is required.
    const float coverage = fontAtlas.Sample(fontSampler, input.uv).a;
    // Never write the empty area surrounding a glyph. This preserves the
    // background even if a graphics backend carries stale blend state.
    clip(coverage - (1.0 / 255.0));
    return float4(input.color.rgb, input.color.a * coverage);
}
