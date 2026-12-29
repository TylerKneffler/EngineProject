// Part of Object.hlsl: included in order from there, not standalone.
// Relief: height maps marched as real depth in world space, for terrain (layers,
// cliff projections, triplanar rock) and triplanar meshes. Meshes with their own
// UVs use ParallaxOcclusion (ObjectMaterialSampling.hlsli).
//
// The surface is the relief's mean height, so what stands on it (grass, stones,
// feet) neither floats nor sinks. Terrain marches up to two layers as one
// surface, weighted as the shading weights them, so stones rise out of the soil
// around them. All projections share one march, and one offset along the surface
// moves every projection's lookup.

struct ReliefLayer
{
    float slice, repeats;   // terrain: array slice, texture repeats per metre
    float depth, mean;      // lowest to highest texel (ReliefField units); mean height 0..1
    float weight, blend;    // terrain: paint share, height blend strength
    bool hex;
};

// Lengths are metres for terrain, texture repeats for meshes.
struct ReliefField
{
    ReliefLayer layers[2];
    bool second;            // layers[1] takes part
    bool mesh;              // heightMap by SampleTriplanar's projections; else the terrain arrays
    bool heightIsDepth;     // mesh
    float3 position, positionDx, positionDy;
    float3 normal;
    float3 weights;         // projections: top, x-facing, z-facing
    float2 sideSigns;       // terrain: u direction of the two side projections
    float top, bottom;      // above and below the surface
};

float2 ReliefSideX(ReliefField field, float3 p) { return float2(p.z * field.sideSigns.x, p.y); }
float2 ReliefSideZ(ReliefField field, float3 p) { return float2(p.x * field.sideSigns.y, p.y); }

float ReliefLayerHeight(ReliefField field, ReliefLayer layer, float3 p)
{
    if (field.mesh)
    {
        const float value = SampleTriplanar(heightMap, p, field.positionDx, field.positionDy,
            field.weights.yxz).r;
        return field.heightIsDepth ? 1.0 - value : value;
    }
    const float r = layer.repeats;
    float height = 0.0;
    [branch] if (field.weights.x > 0.0)
        height += SampleTerrainHeight(p.xz * r, field.positionDx.xz * r, field.positionDy.xz * r,
            layer.slice, layer.hex) * field.weights.x;
    [branch] if (field.weights.y > 0.0)
        height += SampleTerrainHeight(ReliefSideX(field, p) * r, ReliefSideX(field, field.positionDx) * r,
            ReliefSideX(field, field.positionDy) * r, layer.slice, false) * field.weights.y;
    [branch] if (field.weights.z > 0.0)
        height += SampleTerrainHeight(ReliefSideZ(field, p) * r, ReliefSideZ(field, field.positionDx) * r,
            ReliefSideZ(field, field.positionDy) * r, layer.slice, false) * field.weights.z;
    return height;
}

// Means and range, once the layers are set. The last mip holds a map's mean.
void ReliefMeasure(inout ReliefField field)
{
    field.top = 0.0;
    field.bottom = 0.0;
    [unroll] for (uint i = 0u; i < 2u; ++i)
    {
        [branch] if (i == 0u || field.second)
        {
            float mean;
            if (field.mesh)
            {
                mean = heightMap.SampleLevel(materialSampler, float2(0.5, 0.5), 16.0).r;
                if (field.heightIsDepth) mean = 1.0 - mean;
            }
            else mean = terrainAlbedoHeight.SampleLevel(materialSampler,
                float3(0.5, 0.5, field.layers[i].slice), 16.0).a;
            field.layers[i].mean = mean;
            field.top = max(field.top, field.layers[i].depth * (1.0 - mean));
            field.bottom = max(field.bottom, field.layers[i].depth * mean);
        }
    }
}

// Height above the surface of the relief at a point of the surface.
float ReliefHeight(ReliefField field, float3 p)
{
    const float height = ReliefLayerHeight(field, field.layers[0], p);
    const float first = (height - field.layers[0].mean) * field.layers[0].depth;
    [branch] if (!field.second) return first;
    const float other = ReliefLayerHeight(field, field.layers[1], p);
    // The terrain shading's height-lerp (ObjectSurface.hlsli), on two layers.
    const float2 value = float2(field.layers[0].weight + field.layers[0].blend * height,
        field.layers[1].weight + field.layers[1].blend * other);
    const float2 share = max(value - (max(value.x, value.y) - 0.2), 0.0);
    const bool byHeight = field.layers[0].blend + field.layers[1].blend > 0.0;
    return lerp(first, (other - field.layers[1].mean) * field.layers[1].depth,
        byHeight ? share.y / max(share.x + share.y, 1e-6) : field.layers[1].weight);
}

// How far a ray slides along the surface per unit it rises off it. Limited at
// grazing angles, where the relief would smear.
float3 ReliefSlide(float3 direction, float3 normal, float least)
{
    const float facing = dot(direction, normal);
    return (direction - normal * facing) / max(facing, least);
}

// Follows the view ray down to the relief. Returns the offset along the
// surface of the point it meets, that point's height and the height lookups.
float3 ReliefMarch(ReliefField field, float3 toCamera, float maximumSteps, out float hitHeight, out float lookups)
{
    hitHeight = 0.0;
    lookups = 0.0;
    const float range = field.top + field.bottom;
    const float3 slide = ReliefSlide(toCamera, field.normal, 0.15);
    const float pixelSize = sqrt(max(length(cross(field.positionDx, field.positionDy)), 1e-12));
    const float pixels = length(slide) * range / pixelSize;
    [branch] if (pixels < 0.5) return 0.0;
    // One step per two pixels of travel, then two bisections and a secant step.
    const float stepHeight = range / clamp(ceil(pixels * 0.5), 4.0, clamp(maximumSteps, 4.0, 64.0));
    float height = field.top, above = field.top, below = -field.bottom;
    float aboveGap = 0.0, belowGap = 0.0;
    int refined = -1;
    [loop] for (int i = 0; i < 68; ++i)
    {
        const float gap = height - ReliefHeight(field, field.position + slide * height);
        lookups += 1.0;
        if (gap <= 0.0) { below = height; belowGap = -gap; if (refined < 0) refined = 0; }
        else { above = height; aboveGap = gap; }
        if (refined >= 0)
        {
            if (refined >= 2) break;
            ++refined;
            height = 0.5 * (above + below);
        }
        else
        {
            if (height <= -field.bottom) break;
            height = max(height - stepHeight, -field.bottom);
        }
    }
    hitHeight = lerp(above, below, aboveGap / max(aboveGap + belowGap, 1e-6));
    return slide * hitHeight;
}

// Soft self-shadow of the relief toward a light (Tatarchuk): from the hit up
// to the relief's top, keeping the strongest occluder, weighted down with
// distance. Samples crowd near the hit, where contact shadows are.
// 1 = lit, 0 = fully occluded.
float ReliefShadow(ReliefField field, float3 offset, float hitHeight, float3 toLight, float maximumSteps)
{
    const float rise = field.top - hitHeight;
    const float range = max(field.top + field.bottom, 1e-6);
    [branch] if (rise <= 0.001 * range || dot(toLight, field.normal) <= 0.0) return 1.0;
    const float3 slide = ReliefSlide(toLight, field.normal, 0.1);
    const float steps = clamp(round(maximumSteps * 0.5 * rise / range), 3.0, 16.0);
    float occlusion = 0.0;
    [loop] for (float i = 1.0; i <= steps; i += 1.0)
    {
        const float along = i / steps;
        const float up = rise * along * sqrt(along);
        const float surface = ReliefHeight(field, field.position + offset + slide * up);
        occlusion = max(occlusion, (surface - hitHeight - up) / range * (1.0 - (i - 1.0) / steps));
    }
    return 1.0 - saturate(occlusion * 8.0);
}
