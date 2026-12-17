// Sprites (Components/Sprite): one quad, unlit. The filter, the atlas frame's edges, 9-slice
// and tiling are worked out per pixel, so every sprite shares the same quad.
//
// A material shader for a sprite wraps this file as Assets/Shaders/SpriteOutline.hlsl does:
// rename PSMain while including it, then define its own with SpriteTexel and SpriteOutput.

struct DrawConstants
{
    uint objectIndex;
    uint lightCount;
    uint drawFlags;
    uint padding;
};

struct ObjectData
{
    float4x4 viewProjection;
    float4x4 sphereView;
    float4x4 world;
    float4 baseColor;
    float4 ambientUnlit;
    float4 emissiveOcclusion;
    float4 materialParams;
    float4 viewPositionAlphaCutoff;
    float4 bakedDirectional;
    float4 bakedLightDirection;
    float4 parallaxParams;
    float4 spriteUvRect;
    float4 textureUvSets0;
    float4 textureUvSets1;
    float4 skinParams;
    float4 morphParams;
    float4 environmentParams;
    float4 environmentSH[9];
    float4 reflectionEnvironmentParams;
    float4 reflectionEnvironmentSH[9];
    float4x4 shadowViewProjections[4];
    float4 shadowParams;
    float4 shadowCascadeSplits;
    float4 shadowCascadeData;
    float4 shadowCameraData;
    float4 lightingClusterParams;
    float4 lightingCameraData;
    float4 softShadow; // tan(half light angle) or 0, blocker taps, filter taps, largest radius (m)
    float4 reservedLayout; // unused; keeps the ObjectGPUData offsets
    uint4 lightingChannels;
    float4 subsurfaceColorWeight;
    float4 subsurfaceRadiusThickness;
    float4 subsurfaceTransmission;
    float4 blinnPhongSpecularShininess;
    float4 pmxTextureTint;
    float4 pmxSphereTint;
    float4 pmxToonTint;
    float4 pmxEdgeColor;
    float4 pmxParams;
    uint4 terrainMapMasks;
    float4 terrainLayerParams[6];
    float4 terrainMacroColors[6];
    float4 geometryFade; // dither interval, reserved, enabled
    float4 shadowCasterFade;
    float4 grassAnimation;
    float4 textureLodParams; // near, far, maximum mip bias, enabled/shading tier
    float4 alphaLodParams; // maximum alpha mip bias, disable mask at far distance
    float4 grassCapsules[8];
    float4 atmosphereFog[4];
    float4 terrainSunShadow; // map corner x/z, 1 / extent x/z (texture slot 4)
    float4 terrainMacroMap; // map corner x/z, 1 / extent x/z (texture slot 5)
    float4 terrainMacroParams; // blend start, full distance, bound, reserved
    float4 placementFade; // start, end (instanced ground cover)
    float4 groundCoverColor;
    float4 groundCoverRange;
    float4 placementThin; // start, end, minimum share kept (instanced ground cover)
    float4 terrainTrailGrid; // terrain trails (Object.hlsl)
    uint4 terrainTrailKeys;
    float4 terrainTrailOffset;
    float4 terrainSteep;
    float4 terrainTrailReserved;
    float4 viewTextureParams;
    float4 shadowAtlasTiles;
    float4 shadowRefreshBlend[2];
    uint4 handoverCells[3];
};

#ifdef VULKAN
[[vk::push_constant]] DrawConstants draw;
[[vk::binding(8, 0)]] StructuredBuffer<ObjectData> objects;
[[vk::binding(0, 0)]] Texture2D baseColorMap;
[[vk::binding(1, 0)]] Texture2D metallicRoughnessMap;
[[vk::binding(2, 0)]] Texture2D normalMap;
[[vk::binding(3, 0)]] Texture2D occlusionMap;
[[vk::binding(4, 0)]] Texture2D emissiveMap;
[[vk::binding(6, 0)]] SamplerState materialSampler;
#else
cbuffer DrawBuffer : register(b0) { DrawConstants draw; };
StructuredBuffer<ObjectData> objects : register(t7);
Texture2D baseColorMap         : register(t0);
Texture2D metallicRoughnessMap : register(t1);
Texture2D normalMap            : register(t2);
Texture2D occlusionMap         : register(t3);
Texture2D emissiveMap          : register(t4);
SamplerState materialSampler   : register(s0);
#endif

#include "../AtmosphereFog.hlsli"

// The sprite's values in ObjectData (SceneRendering.cpp, Sprite::RenderData):
//   baseColor       tint and alpha
//   spriteUvRect    the frame in the texture: offset, size
//   parallaxParams  flags, the last mip without neighbouring frames, the blend mode
//   textureUvSets0  borders in image pixels: left, top, right, bottom
//   textureUvSets1  the size drawn, the frame's size (image pixels)
static const uint SpriteNearest = 1u, SpriteFlippedX = 2u, SpriteFlippedY = 4u, SpriteTiled = 8u;
static const uint SpriteAdditive = 1u, SpriteMultiply = 2u, SpritePremultiplied = 3u;

void VSMain(
    float3 pos : POSITION,
    float3 normal : NORMAL,
    float2 uv : TEXCOORD,
    out float4 oPos : SV_POSITION,
    out float3 oWorld : TEXCOORD1,
    out float2 oUv : TEXCOORD0)
{
    const ObjectData sprite = objects[draw.objectIndex];
    const float4 world = mul(sprite.world, float4(pos, 1.0));
    oPos = mul(sprite.viewProjection, world);
    oWorld = world.xyz;
    oUv = uv;
}

// One axis of 9-slice and tiling: where in the frame the pixel at `position` of `drawn` reads.
// The borders keep their size (both shrink when they do not fit); `step` is how far the frame
// moves for each pixel drawn.
float SpriteSlice(float position, float drawn, float frame, float first, float last, bool tiled, out float step)
{
    step = 1.0;
    const float shrink = min(1.0, drawn / max(first + last, 1e-4));
    const float start = first * shrink, end = drawn - last * shrink;
    [branch] if (position < start || (last > 0.0 && position >= end))
    {
        step = 1.0 / max(shrink, 1e-4);
        return position < start ? position * step : frame - (drawn - position) * step;
    }
    const float middle = max(frame - first - last, 1e-4);
    if (tiled)
        return first + (position - start) - middle * floor((position - start) / middle);
    step = middle / max(end - start, 1e-4);
    return first + (position - start) * step;
}

// The image at `uv` of the quad, moved by `offset` image pixels, without tint. Transparent
// outside the quad.
float4 SpriteTexel(ObjectData sprite, float2 uv, float2 offset)
{
    const uint flags = (uint)sprite.parallaxParams.x;
    const float2 drawn = sprite.textureUvSets1.xy, frame = sprite.textureUvSets1.zw;
    const float2 unmoved = uv * drawn;
    float2 position = unmoved + offset;
    const bool outside = any(offset != 0.0) && (any(position < 0.0) || any(position >= drawn));
    if ((flags & SpriteFlippedX) != 0u) position.x = drawn.x - position.x;
    if ((flags & SpriteFlippedY) != 0u) position.y = drawn.y - position.y;

    float2 step;
    const bool tiled = (flags & SpriteTiled) != 0u;
    const float2 source = float2(
        SpriteSlice(position.x, drawn.x, frame.x, sprite.textureUvSets0.x, sprite.textureUvSets0.z, tiled, step.x),
        SpriteSlice(position.y, drawn.y, frame.y, sprite.textureUvSets0.y, sprite.textureUvSets0.w, tiled, step.y));

    uint width, height;
    baseColorMap.GetDimensions(width, height);
    const float2 size = float2(width, height);
    // Texels for each image pixel: below 1 while only smaller mips are loaded.
    const float2 detail = size * sprite.spriteUvRect.zw / max(frame, 1e-4);
    const float2 first = sprite.spriteUvRect.xy * size, last = first + sprite.spriteUvRect.zw * size;
    float2 texel = first + source * detail;

    const float2 alongX = ddx(unmoved) * step * detail, alongY = ddy(unmoved) * step * detail;
    [branch] if ((flags & SpriteNearest) != 0u)
    {
        const int2 low = (int2)round(first), high = max((int2)round(last) - 1, low);
        texel = clamp(floor(texel), low, high);
        return outside ? 0.0 : baseColorMap.Load(int3((int2)texel, 0));
    }
    const float lastMip = max(sprite.parallaxParams.y + log2(max(detail.x, 1e-4)), 0.0);
    const float mip = clamp(0.5 * log2(max(max(dot(alongX, alongX), dot(alongY, alongY)), 1e-8)) +
        sprite.viewTextureParams.x, 0.0, lastMip);
    // Half a texel inside the frame: filtering never reaches the frame beside it.
    const float2 inside = min(0.5 * exp2(ceil(mip)), 0.5 * (last - first));
    texel = clamp(texel, first + inside, last - inside);
    return outside ? 0.0 : baseColorMap.SampleLevel(materialSampler, texel / size, mip);
}

// The final colour for the sprite's blend mode, with the scene's fog. `color` is not multiplied
// by its alpha, but for Premultiplied, whose image already is.
float4 SpriteOutput(ObjectData sprite, float4 color, float3 worldPos)
{
    const uint blend = (uint)sprite.parallaxParams.z;
    const float3 camera = sprite.viewPositionAlphaCutoff.xyz;
    if (blend != SpritePremultiplied)
        clip(color.a - sprite.viewPositionAlphaCutoff.w);
    if (blend == SpriteAdditive || blend == SpriteMultiply)
    {
        color.a *= AtmosphereFogTransmittance(worldPos, camera, sprite.atmosphereFog[0],
            sprite.atmosphereFog[1], sprite.atmosphereFog[2], sprite.atmosphereFog[3]);
        return blend == SpriteMultiply ? float4(color.rgb * color.a, color.a) : color;
    }
    [branch] if (sprite.atmosphereFog[0].w >= 0.5)
    {
        const float weight = blend == SpritePremultiplied ? max(color.a, 1e-3) : 1.0;
        color.rgb = weight * ApplyAtmosphereFog(color.rgb / weight, worldPos, camera,
            sprite.atmosphereFog[0], sprite.atmosphereFog[1], sprite.atmosphereFog[2], sprite.atmosphereFog[3]);
    }
    return color;
}

float4 SpriteTint(ObjectData sprite, float4 texel)
{
    const bool premultiplied = (uint)sprite.parallaxParams.z == SpritePremultiplied;
    return texel * float4(sprite.baseColor.rgb * (premultiplied ? sprite.baseColor.a : 1.0), sprite.baseColor.a);
}

float4 PSMain(float4 pos : SV_POSITION, float3 worldPos : TEXCOORD1, float2 uv : TEXCOORD0) : SV_TARGET
{
    const ObjectData sprite = objects[draw.objectIndex];
    return SpriteOutput(sprite, SpriteTint(sprite, SpriteTexel(sprite, uv, 0.0)), worldPos);
}
