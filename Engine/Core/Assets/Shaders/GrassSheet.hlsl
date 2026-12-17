// Distant grass as sheets that follow the ground (GrassField::sheetLayers),
// shaded as the meadow (PSGrassMain). Each sheet shows the grass that reaches
// its height: the texture's alpha is the grass height, the vertex alpha scales
// it against the cutoff.
#define GRASS_SURFACE_SHADING 1
#define GRASS_FIELD_NORMALS 1
#define MATERIAL_VERTEX_OFFSET 1
#include "Shaders/Foliage.hlsl"

// uv1.x: the sheet's height above the ground. Nearer than the field's inner
// radius and toward its reach the grass sinks into the ground and thins, so
// neither edge shows a line or a dither (as the plants shrink, Object.hlsl VSMain).
void MaterialVertexOffset(ObjectData object, float2 uv1, inout float3 position, inout float4 color)
{
    const float range = distance(position, object.viewPositionAlphaCutoff.xyz);
    const float4 fade = object.placementFade, thin = object.placementThin;
    float stand = 1.0;
    if (fade.y > fade.x) stand -= smoothstep(fade.x, fade.y, range);
    if (thin.x > thin.y) stand *= smoothstep(thin.y, thin.x, range);
    // Sunk all the way: a vertex that is not a number drops its triangles, which
    // would otherwise cover the screen under the near grass in the depth prepass.
    if (stand <= 0.0)
    {
        position = asfloat(0x7fc00000u).xxx;
        return;
    }
    const float3 up = float3(0.0, 1.0, 0.0);
    const float3 root = position - up * uv1.x;
    position = root + up * (uv1.x * stand - 0.3 * (1.0 - stand));
    color.a *= stand;
    // The gust fronts of the near grass.
    [branch] if (object.grassAnimation.y > 0.5 && object.shadowCasterFade.z <= 0.5 && uv1.x > 0.0 && stand > 0.0)
    {
        float3 normal = up, tangent = float3(1.0, 0.0, 0.0);
        ApplyGrassWind(object.grassAnimation.x, object.grassAnimation.z, root, up,
            uv1.x * stand, 0.0, position, normal, tangent, 0.0);
    }
    // The broad dry and lush patches the blades take per root (GrassColorVariation).
    const float3 leaf = float3(0.06, 0.10, 0.026);
    color.rgb *= GrassPatchVariation(leaf, root) / leaf;
}
