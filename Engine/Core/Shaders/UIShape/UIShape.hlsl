// Game UI boxes with round corners, borders and shadows (Components/UI/UIShape): distance fields in canvas units, so
// they are smooth at any size, also on a World canvas. Images are read as in UI.hlsl.
#define VSMain UiImageVS
#define PSMain UiImagePS
#define PSOutput UiImageOutputPS
#include "../UI/UI.hlsl"
#undef VSMain
#undef PSMain
#undef PSOutput

struct ShapeVSInput
{
    float2 position : POSITION;
    float2 uv : TEXCOORD0;
    float4 color : COLOR;
    float2 local : TEXCOORD1;       // from the middle of the box, canvas units
    float2 halfSize : TEXCOORD2;
    float4 shape : TEXCOORD3;       // radius, border width, shadow softness, rounded corners (UIShapeVertex)
    float4 clipBox : TEXCOORD4;     // a parent's round box that clips this: middle, half size
    float4 clipAt : TEXCOORD5;      // canvas position; the clip box's radius and rounded corners
    float4 hole : TEXCOORD6;        // a shadow's box, not drawn: its middle, radius, rounded corners
};

struct ShapePSInput
{
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
    float4 color : COLOR;
    float2 local : TEXCOORD1;
    nointerpolation float2 halfSize : TEXCOORD2;
    nointerpolation float4 shape : TEXCOORD3;
    nointerpolation float4 clipBox : TEXCOORD4;
    float4 clipAt : TEXCOORD5;
    nointerpolation float4 hole : TEXCOORD6;
};

ShapePSInput VSMain(ShapeVSInput input)
{
    ShapePSInput output;
    output.position = float4(input.position, 0.0, 1.0);
    output.uv = input.uv;
    output.color = input.color;
    output.local = input.local;
    output.halfSize = input.halfSize;
    output.shape = input.shape;
    output.clipBox = input.clipBox;
    output.clipAt = input.clipAt;
    output.hole = input.hole;
    return output;
}

// The distance to the edge of a box round `at` = 0, below 0 inside it. Bits of `corners`: top left, top right, bottom right,
// bottom left.
float BoxEdge(float2 at, float2 halfSize, float cornerRadius, float corners)
{
    const uint corner = at.x < 0.0 ? (at.y < 0.0 ? 1u : 8u) : (at.y < 0.0 ? 2u : 4u);
    const float radius = ((uint)(corners + 0.5) & corner) != 0u ? cornerRadius : 0.0;
    const float2 q = abs(at) - halfSize + radius;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
}

float4 ShadeShape(ShapePSInput input)
{
    const float unit = max(0.5 * (length(ddx(input.local)) + length(ddy(input.local))), 1e-5);     // canvas units a pixel
    PSInput source;
    source.position = input.position;
    source.uv = input.uv;
    source.color = input.color;
    float4 color = PSImage(source);
    const float glyph = fontAtlas.Sample(fontSampler, input.uv).a;

    const float inClip = input.clipBox.z > 0.0 ? saturate(0.5 - BoxEdge(input.clipAt.xy - input.clipBox.xy, input.clipBox.zw,
        input.clipAt.z, input.clipAt.w) / unit) : 1.0;
    if (input.shape.x < 0.0) return float4(input.color.rgb, input.color.a * glyph * inClip);

    const float edge = BoxEdge(input.local, input.halfSize, input.shape.x, input.shape.w);
    float coverage = saturate(0.5 - edge / unit);
    if (input.shape.z > 0.0)
    {
        const float t = saturate(0.5 - edge / (2.0 * input.shape.z));
        coverage = t * t * (3.0 - 2.0 * t);
    }
    else if (input.shape.y > 0.0) coverage *= saturate(0.5 + (edge + input.shape.y) / unit);
    // Reaches a pixel under the box's edge, which is smoothed and would let the background shine through between them.
    if (input.hole.z >= 0.0)
        coverage *= saturate(1.5 + BoxEdge(input.local - input.hole.xy, input.halfSize, input.hole.z, input.hole.w) / unit);
    return float4(color.rgb, color.a * coverage * inClip);
}

float4 PSMain(ShapePSInput input) : SV_TARGET { return ShadeShape(input); }

// On the presented image, after post-processing (UI.hlsl).
float4 PSOutput(ShapePSInput input) : SV_TARGET
{
    const float4 color = ShadeShape(input);
    float3 output = UiLinearToSrgb(color.rgb);
    // A long gradient has fewer steps in 8 bits than pixels: noise of one step hides the bands. Flat colours stay exact.
    if (dot(fwidth(input.color.rgb), 1.0) > 0.0)
        output += (frac(52.9829189 * frac(dot(input.position.xy, float2(0.06711056, 0.00583715)))) - 0.5) / 255.0;
    return float4(output, color.a);
}
