// The editor's own UI toolkit (Core/UI/Kit). Boxes, lines, circles and shadows are distance fields; glyphs come
// from a byte per texel in a buffer. ShadePixel in Core/UI/Kit/SoftwareRenderer.cpp is the same code.
struct Constants
{
    float2 surface;     // pixels
    uint2 fontSize;     // texels
};

#ifdef VULKAN
[[vk::push_constant]] Constants constants;
[[vk::binding(0, 0)]] ByteAddressBuffer fontPixels;
[[vk::combinedImageSampler]][[vk::binding(0, 1)]] Texture2D image;
[[vk::combinedImageSampler]][[vk::binding(0, 1)]] SamplerState imageSampler;
#else
cbuffer ConstantBuffer : register(b0) { Constants constants; };
ByteAddressBuffer fontPixels : register(t1);
Texture2D image : register(t0);
SamplerState imageSampler : register(s0);
#endif

struct VSInput
{
    float2 position : POSITION;
    float2 uv : TEXCOORD0;
    float4 color : COLOR;
    float2 local : TEXCOORD1;
    float2 halfSize : TEXCOORD2;
    float4 shape : TEXCOORD3;       // radius, stroke, softness, mode + 8 * corners
};

struct PSInput
{
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
    float4 color : COLOR;
    float2 local : TEXCOORD1;
    nointerpolation float2 halfSize : TEXCOORD2;
    nointerpolation float4 shape : TEXCOORD3;
};

// VertexMode in DrawList.h
static const uint ModeSolid = 0, ModeBox = 1, ModeBoxStroke = 2, ModeShadow = 3, ModeGlyph = 4, ModeImage = 5, ModeMesh = 6;

PSInput VSMain(VSInput input)
{
    PSInput output;
    const float2 unit = input.position / constants.surface;
#ifdef VULKAN
    output.position = float4(unit * 2.0 - 1.0, 0.0, 1.0);       // the viewport is not flipped
#else
    output.position = float4(unit.x * 2.0 - 1.0, 1.0 - unit.y * 2.0, 0.0, 1.0);
#endif
    output.uv = input.uv;
    output.color = input.color;
    output.local = input.local;
    output.halfSize = input.halfSize;
    output.shape = input.shape;
    return output;
}

float BoxDistance(PSInput input, uint corners)
{
    const uint corner = input.local.x < 0.0 ? (input.local.y < 0.0 ? 1u : 8u) : (input.local.y < 0.0 ? 2u : 4u);
    const float radius = (corners & corner) != 0u ? input.shape.x : 0.0;
    const float2 q = abs(input.local) - input.halfSize + radius;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
}

float4 Shade(PSInput input, float4 texel, uint mode, uint corners)
{
    float4 color = input.color;
    if (mode == ModeGlyph)
    {
        const uint2 at = (uint2)max(input.uv, 0.0);
        float coverage = 0.0;
        if (at.x < constants.fontSize.x && at.y < constants.fontSize.y)
        {
            const uint offset = at.y * constants.fontSize.x + at.x;
            coverage = (float)((fontPixels.Load(offset & ~3u) >> ((offset & 3u) * 8u)) & 255u) / 255.0;
        }
        return float4(color.rgb, color.a * coverage);
    }
    if (mode == ModeImage || mode == ModeMesh) color *= texel;
    if (mode == ModeSolid || mode == ModeMesh) return color;
    const float distance = BoxDistance(input, corners);
    float coverage = saturate(0.5 - distance);
    if (mode == ModeBoxStroke) coverage *= saturate(0.5 + distance + input.shape.y);
    if (mode == ModeShadow)
    {
        const float t = saturate(0.5 - distance / (2.0 * input.shape.z));
        coverage = t * t * (3.0 - 2.0 * t);
    }
    return float4(color.rgb, color.a * coverage);
}

// Draws without a texture of the program's: no image needs to be bound.
float4 PSMain(PSInput input) : SV_TARGET
{
    const uint packed = (uint)(input.shape.w + 0.5);
    return Shade(input, 1.0, packed & 7u, packed >> 3);
}

float4 PSTextured(PSInput input) : SV_TARGET
{
    const uint packed = (uint)(input.shape.w + 0.5);
    return Shade(input, image.Sample(imageSampler, input.uv), packed & 7u, packed >> 3);
}
