// Sprites (Components/Sprite): one quad, unlit unless the scene has 2D lights (Light2D, below). The filter, the atlas frame's edges, 9-slice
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
    float4 reservedLayout; // ObjectGPUData::textureFilter: x Object.hlsl's filter; y lit, z normal map, w caster id (2D lights)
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
    float4 pictureSize; // blend modes from SpriteScreen on: the view's pixels, the copy's row pitch (Object.hlsl: terrainTrailReserved)
    float4 viewTextureParams;
    float4 shadowAtlasTiles;
    float4 shadowRefreshBlend[2];
    uint4 handoverCells[3];
};

// 2D lights (SceneRendererLights2D.h): LightData entries after the 3D lights.
struct SpriteLight
{
    float4 positionRange;
    float4 colorIntensity;
    float4 params;
    float4 directionCone;
    float4 attenuation;
    float4 cookieRight;
    float4 cookieUp;
    float4 photometry;
};
static const uint Light2DBase = 64u;   // Engine::Model::MaxRealtimeLights
static const uint Light2DMaxLights = 32u;

#ifdef VULKAN
[[vk::push_constant]] DrawConstants draw;
[[vk::binding(7, 0)]] StructuredBuffer<SpriteLight> sceneLights;
[[vk::binding(8, 0)]] StructuredBuffer<ObjectData> objects;
[[vk::binding(0, 0)]] Texture2D baseColorMap;
[[vk::binding(1, 0)]] Texture2D metallicRoughnessMap;
[[vk::binding(2, 0)]] Texture2D normalMap;
[[vk::binding(3, 0)]] Texture2D occlusionMap;
[[vk::binding(4, 0)]] Texture2D emissiveMap;
[[vk::binding(6, 0)]] SamplerState materialSampler;
[[vk::binding(46, 1)]] StructuredBuffer<uint4> spriteBatch;
[[vk::binding(48, 0)]] StructuredBuffer<uint> pictureBelow;
#else
cbuffer DrawBuffer : register(b0) { DrawConstants draw; };
StructuredBuffer<SpriteLight> sceneLights : register(t6);
StructuredBuffer<ObjectData> objects : register(t7);
Texture2D baseColorMap         : register(t0);
Texture2D metallicRoughnessMap : register(t1);
Texture2D normalMap            : register(t2);
Texture2D occlusionMap         : register(t3);
Texture2D emissiveMap          : register(t4);
SamplerState materialSampler   : register(s0);
StructuredBuffer<uint4> spriteBatch : register(t45);
StructuredBuffer<uint> pictureBelow : register(t47);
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
// These read the picture below (SceneRendering.cpp copyPicture).
static const uint SpriteScreen = 4u, SpriteOverlay = 5u, SpriteSoftLight = 6u, SpriteHardLight = 7u, SpriteDarken = 8u,
    SpriteLighten = 9u, SpriteColorDodge = 10u, SpriteColorBurn = 11u, SpriteDifference = 12u;

// A batch of sprites is one instanced draw (SceneRendering): spriteBatch (the mesh-instance
// binding, unused by sprites) holds the number of sprites in its first word, then their object
// slots. A single sprite's draw binds an empty buffer there (a count of 0): draw.objectIndex.
uint SpriteObjectIndex(uint instance)
{
    const uint count = spriteBatch[0].x;
    if (count == 0u) return draw.objectIndex;
    const uint word = 4u + min(instance, count - 1u);
    return spriteBatch[word >> 2][word & 3u];
}

// A tilemap chunk (Components/Tilemap) is one draw of many quads: each vertex carries its
// tile's place in the image in TANGENT (offset, size; z is 0 on a sprite's quad) and the
// chunk's cells along a side in NORMAL.xy (0 on a sprite's quad), so the quad's uv runs 0..1
// across each tile while the mip still follows the whole chunk.
static float4 g_spriteTile = 0.0;
static float2 g_spriteChunkUv = 0.0;

// The instance's slot is handed to the pixel shader.
void VSMain(
    float3 pos : POSITION,
    float3 normal : NORMAL,
    float2 uv : TEXCOORD,
    float4 tangent : TANGENT,
    uint instance : SV_InstanceID,
    out float4 oPos : SV_POSITION,
    out float3 oWorld : TEXCOORD1,
    out float2 oUv : TEXCOORD0,
    out nointerpolation uint oObject : TEXCOORD2,
    out nointerpolation float4 oTile : TEXCOORD3,
    out float2 oChunkUv : TEXCOORD4)
{
    oTile = tangent.z > 0.0 ? tangent : 0.0;
    oChunkUv = pos.xy * normal.xy;
    oObject = SpriteObjectIndex(instance);
    const ObjectData sprite = objects[oObject];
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
// outside the quad. SpriteTexelOf reads another image with the same layout (the normal map).
float4 SpriteTexelOf(Texture2D image, ObjectData sprite, float2 uv, float2 offset)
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
    image.GetDimensions(width, height);
    const float2 size = float2(width, height);
    // Texels for each image pixel: below 1 while only smaller mips are loaded.
    const float2 detail = size * sprite.spriteUvRect.zw / max(frame, 1e-4);
    const float2 first = sprite.spriteUvRect.xy * size, last = first + sprite.spriteUvRect.zw * size;
    float2 texel = first + source * detail;

    const float2 continuous = g_spriteTile.z > 0.0 ? g_spriteChunkUv * drawn : unmoved;
    const float2 alongX = ddx(continuous) * step * detail, alongY = ddy(continuous) * step * detail;
    [branch] if ((flags & SpriteNearest) != 0u)
    {
        const int2 low = (int2)round(first), high = max((int2)round(last) - 1, low);
        texel = clamp(floor(texel), low, high);
        return outside ? 0.0 : image.Load(int3((int2)texel, 0));
    }
    const float lastMip = max(sprite.parallaxParams.y + log2(max(detail.x, 1e-4)), 0.0);
    const float mip = clamp(0.5 * log2(max(max(dot(alongX, alongX), dot(alongY, alongY)), 1e-8)) +
        sprite.viewTextureParams.x, 0.0, lastMip);
    // Half a texel inside the frame: filtering never reaches the frame beside it.
    const float2 inside = min(0.5 * exp2(ceil(mip)), 0.5 * (last - first));
    texel = clamp(texel, first + inside, last - inside);
    return outside ? 0.0 : image.SampleLevel(materialSampler, texel / size, mip);
}

float4 SpriteTexel(ObjectData sprite, float2 uv, float2 offset)
{
    return SpriteTexelOf(baseColorMap, sprite, uv, offset);
}

// True when the segment from p to q crosses the segment from a to b (its ends excluded).
bool SegmentsCross(float2 p, float2 q, float2 a, float2 b)
{
    const float2 r = q - p, s = b - a;
    const float d = r.x * s.y - r.y * s.x;
    if (abs(d) < 1e-8) return false;
    const float2 ap = a - p;
    const float t = (ap.x * s.y - ap.y * s.x) / d;
    const float u = (ap.x * r.y - ap.y * r.x) / d;
    return t > 1e-4 && t < 1.0 - 1e-4 && u >= 0.0 && u <= 1.0;
}

// The 2D lights' colour at `position` (multiplies the sprite): the Global lights' sum, then each
// Point/Spot light by distance, cone, the normal (with a normal map) and shadow segments.
// sprite.reservedLayout: y lit, z normal map, w its own caster's id.
float3 Lighting2D(ObjectData sprite, float2 position, float3 normal, bool hasNormal)
{
    const SpriteLight header = sceneLights[Light2DBase];
    float3 total = header.positionRange.rgb;
    const uint count = min((uint)header.colorIntensity.x, Light2DMaxLights);
    const uint ownCaster = (uint)sprite.reservedLayout.w;
    for (uint index = 0u; index < count; ++index)
    {
        const SpriteLight light = sceneLights[Light2DBase + 1u + index];
        const float2 toLight = light.positionRange.xy - position;
        const float distance = length(toLight);
        const float radius = light.positionRange.w;
        if (distance >= radius) continue;
        const float inner = light.params.y;
        float strength = pow(saturate(1.0 - max(distance - inner, 0.0) / max(radius - inner, 1e-4)), light.params.x);
        [branch] if (light.directionCone.z > -1.5)
        {
            const float along = distance > 1e-4 ? dot(-toLight / distance, light.directionCone.xy) : 1.0;
            strength *= smoothstep(light.directionCone.z, max(light.directionCone.w, light.directionCone.z + 1e-4), along);
        }
        if (hasNormal) strength *= saturate(dot(normal, normalize(float3(toLight, light.params.w))));
        if (strength <= 0.0) continue;
        [branch] if (light.params.z > 0.0)
        {
            const uint first = (uint)light.attenuation.x, segments = (uint)light.attenuation.y;
            for (uint segment = 0u; segment < segments; ++segment)
            {
                const SpriteLight edge = sceneLights[Light2DBase + 1u + Light2DMaxLights + first + segment];
                if (ownCaster != 0u && (uint)edge.colorIntensity.x == ownCaster) continue;
                if (SegmentsCross(position, light.positionRange.xy, edge.positionRange.xy, edge.positionRange.zw))
                {
                    strength *= 1.0 - light.params.z;
                    break;
                }
            }
        }
        total += light.colorIntensity.rgb * light.colorIntensity.w * strength;
    }
    return total;
}

// The sprite's normal in the world's x-y (z toward the camera), from the normal map at `uv`:
// flipped with the sprite and turned with its object.
float3 SpriteNormal(ObjectData sprite, float2 uv)
{
    float3 normal = SpriteTexelOf(normalMap, sprite, uv, 0.0).xyz * 2.0 - 1.0;
    const uint flags = (uint)sprite.parallaxParams.x;
    if ((flags & SpriteFlippedX) != 0u) normal.x = -normal.x;
    if ((flags & SpriteFlippedY) != 0u) normal.y = -normal.y;
    float2 axisX = mul(sprite.world, float4(1.0, 0.0, 0.0, 0.0)).xy;
    axisX = dot(axisX, axisX) > 1e-12 ? normalize(axisX) : float2(1.0, 0.0);
    const float2 axisY = float2(-axisX.y, axisX.x);
    return normalize(float3(normal.x * axisX + normal.y * axisY, max(normal.z, 0.0)));
}

float3 SpriteEncode(float3 color)
{
    color = max(color, 0.0);
    return lerp(1.055 * pow(color, 1.0 / 2.4) - 0.055, color * 12.92, step(color, 0.0031308));
}

float3 SpriteDecode(float3 color)
{
    color = max(color, 0.0);
    return lerp(pow((color + 0.055) / 1.055, 2.4), color / 12.92, step(color, 0.04045));
}

// What was drawn before this sprite.
float3 SpritePicture(ObjectData sprite, float3 worldPos)
{
    const float4 place = mul(sprite.viewProjection, float4(worldPos, 1.0));
    const float2 size = sprite.pictureSize.xy;
    const int2 pixel = clamp((int2)floor(float2(0.5 + 0.5 * place.x / place.w, 0.5 - 0.5 * place.y / place.w) * size), 0, (int2)size - 1);
    const uint index = ((uint)pixel.y * (uint)sprite.pictureSize.z + (uint)pixel.x) * 2u;
    const uint low = pictureBelow[index], high = pictureBelow[index + 1u];
    return float3(f16tof32(low & 0xFFFFu), f16tof32(low >> 16), f16tof32(high & 0xFFFFu));
}

// The blend modes of drawing programs, on colours as these keep them (sRGB).
float3 SpriteOver(uint blend, float3 below, float3 above)
{
    const float3 multiplied = 2.0 * below * above, screened = 1.0 - 2.0 * (1.0 - below) * (1.0 - above);
    if (blend == SpriteScreen) return below + above - below * above;
    if (blend == SpriteOverlay) return lerp(multiplied, screened, step(0.5, below));
    if (blend == SpriteHardLight) return lerp(multiplied, screened, step(0.5, above));
    if (blend == SpriteSoftLight)
        return below + (2.0 * above - 1.0) * lerp(below - below * below, sqrt(below) - below, step(0.5, above));
    if (blend == SpriteDarken) return min(below, above);
    if (blend == SpriteLighten) return max(below, above);
    if (blend == SpriteColorDodge) return lerp(saturate(below / max(1.0 - above, 1e-4)), 0.0, step(below, 0.0));
    if (blend == SpriteColorBurn) return lerp(1.0 - saturate((1.0 - below) / max(above, 1e-4)), 1.0, step(1.0, below));
    return abs(below - above);
}

// The final colour for the sprite's blend mode, with the scene's fog. `color` is not multiplied
// by its alpha, but for Premultiplied, whose image already is.
float4 SpriteOutput(ObjectData sprite, float4 color, float3 worldPos)
{
    const uint blend = (uint)sprite.parallaxParams.z;
    const float3 camera = sprite.viewPositionAlphaCutoff.xyz;
    if (blend != SpritePremultiplied)
        clip(color.a - sprite.viewPositionAlphaCutoff.w);
    if (blend == SpriteAdditive || blend == SpriteMultiply || blend >= SpriteScreen)
    {
        color.a *= AtmosphereFogTransmittance(worldPos, camera, sprite.atmosphereFog[0],
            sprite.atmosphereFog[1], sprite.atmosphereFog[2], sprite.atmosphereFog[3]);
        [branch] if (blend >= SpriteScreen)
        {
            const float3 below = SpriteEncode(SpritePicture(sprite, worldPos));
            const float3 over = SpriteOver(blend, saturate(below), saturate(SpriteEncode(color.rgb)));
            return float4(SpriteDecode(lerp(below, over, color.a)), 1.0);
        }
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

// The shape of a mask (Sprite::clipTo) for the stencil: no colour, only the samples its image covers.
// Without multisampling that is half opaque or more; with it the samples follow the soft edge.
void PSMask(float4 pos : SV_POSITION, float3 worldPos : TEXCOORD1, float2 uv : TEXCOORD0,
    nointerpolation uint object : TEXCOORD2, nointerpolation float4 tile : TEXCOORD3,
    float2 chunkUv : TEXCOORD4, out uint coverage : SV_Coverage)
{
    static const float needed[8] = { 0.5, 0.25, 0.75, 0.125, 0.625, 0.375, 0.875, 0.0625 };
    const float alpha = SpriteTexel(objects[object], uv, 0.0).a;
    coverage = 0u;
    for (uint index = 0u; index < 8u; ++index)
        if (alpha >= needed[index]) coverage |= 1u << index;
    if (coverage == 0u) discard;
}

float4 PSMain(float4 pos : SV_POSITION, float3 worldPos : TEXCOORD1, float2 uv : TEXCOORD0,
    nointerpolation uint object : TEXCOORD2, nointerpolation float4 tile : TEXCOORD3,
    float2 chunkUv : TEXCOORD4) : SV_TARGET
{
    ObjectData sprite = objects[object];
    g_spriteTile = tile;
    g_spriteChunkUv = chunkUv;
    if (tile.z > 0.0) sprite.spriteUvRect = tile;
    float4 color = SpriteTint(sprite, SpriteTexel(sprite, uv, 0.0));
    [branch] if (sprite.reservedLayout.y > 0.5)
    {
        const bool hasNormal = sprite.reservedLayout.z > 0.5;
        const float3 normal = hasNormal ? SpriteNormal(sprite, uv) : float3(0.0, 0.0, 1.0);
        color.rgb *= Lighting2D(sprite, worldPos.xy, normal, hasNormal);
    }
    return SpriteOutput(sprite, color, worldPos);
}
