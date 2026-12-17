// A material shader for a sprite: an outline, one image pixel wide, in the material's emissive
// colour. The frame needs an empty pixel round the picture, for the outline to show there.
#define PSMain EngineSpritePS
#include "Sprite/Sprite.hlsl"
#undef PSMain

float4 PSMain(float4 pos : SV_POSITION, float3 worldPos : TEXCOORD1, float2 uv : TEXCOORD0) : SV_TARGET
{
    const ObjectData sprite = objects[draw.objectIndex];
    const float4 texel = SpriteTexel(sprite, uv, 0.0);
    const float around = max(
        max(SpriteTexel(sprite, uv, float2(1.0, 0.0)).a, SpriteTexel(sprite, uv, float2(-1.0, 0.0)).a),
        max(SpriteTexel(sprite, uv, float2(0.0, 1.0)).a, SpriteTexel(sprite, uv, float2(0.0, -1.0)).a));
    const float4 color = SpriteTint(sprite, texel);
    const float4 outline = float4(sprite.emissiveOcclusion.rgb, around * sprite.baseColor.a);
    return SpriteOutput(sprite, lerp(outline, color, texel.a), worldPos);
}
