// Part of Object.hlsl: included in order from there, not standalone.
// PBR BRDF terms and environment (SH, cube atlas, reflection) radiance.

static const float PI = 3.14159265359;

float DistributionGGX(float3 n, float3 h, float roughness)
{
    float alpha = roughness * roughness;
    float alpha2 = alpha * alpha;
    float nDotH = saturate(dot(n, h));
    float denominator = nDotH * nDotH * (alpha2 - 1.0) + 1.0;
    return alpha2 / max(PI * denominator * denominator, 0.000001);
}

float GeometrySchlickGGX(float nDotDirection, float roughness)
{
    float r = roughness + 1.0;
    float k = r * r / 8.0;
    return nDotDirection /
        max(nDotDirection * (1.0 - k) + k, 0.000001);
}

float GeometrySmith(float3 n, float3 v, float3 l, float roughness)
{
    return GeometrySchlickGGX(saturate(dot(n, v)), roughness) *
        GeometrySchlickGGX(saturate(dot(n, l)), roughness);
}

float3 FresnelSchlick(float cosine, float3 f0)
{
    return f0 + (1.0 - f0) * pow(saturate(1.0 - cosine), 5.0);
}

float3 RotateEnvironmentDirection(float3 direction, float radians)
{
    float sine = sin(-radians);
    float cosine = cos(-radians);
    direction.xz = float2(
        cosine * direction.x - sine * direction.z,
        sine * direction.x + cosine * direction.z);
    return direction;
}

void EnvironmentBasis(float3 direction, out float basis[9])
{
    basis[0] = 0.282095;
    basis[1] = 0.488603 * direction.y;
    basis[2] = 0.488603 * direction.z;
    basis[3] = 0.488603 * direction.x;
    basis[4] = 1.092548 * direction.x * direction.y;
    basis[5] = 1.092548 * direction.y * direction.z;
    basis[6] = 0.315392 * (3.0 * direction.z * direction.z - 1.0);
    basis[7] = 1.092548 * direction.x * direction.z;
    basis[8] = 0.546274 * (direction.x * direction.x - direction.y * direction.y);
}

float3 EvaluateEnvironmentRadiance(ObjectData objectData, float3 direction)
{
    float basis[9];
    EnvironmentBasis(RotateEnvironmentDirection(direction,
        objectData.environmentParams.y), basis);
    float3 radiance = 0.0;
    [unroll]
    for (uint coefficient = 0; coefficient < 9; ++coefficient)
        radiance += objectData.environmentSH[coefficient].rgb * basis[coefficient];
    return max(radiance, 0.0);
}

float3 EvaluateCustomReflectionRadiance(ObjectData objectData, float3 direction)
{
    float basis[9];
    EnvironmentBasis(RotateEnvironmentDirection(direction,
        objectData.reflectionEnvironmentParams.y), basis);
    float3 radiance = 0.0;
    [unroll]
    for (uint coefficient = 0; coefficient < 9; ++coefficient)
        radiance += objectData.reflectionEnvironmentSH[coefficient].rgb *
            basis[coefficient];
    return max(radiance, 0.0) * objectData.reflectionEnvironmentParams.x;
}

float2 CubeAtlasUv(float3 direction, float lod, uint atlasWidth)
{
    float3 absoluteDirection = abs(direction);
    float2 local;
    uint face;
    if (absoluteDirection.x >= absoluteDirection.y &&
        absoluteDirection.x >= absoluteDirection.z)
    {
        if (direction.x >= 0.0)
        {
            face = 0;
            local = float2(-direction.z, direction.y) / absoluteDirection.x;
        }
        else
        {
            face = 1;
            local = float2(direction.z, direction.y) / absoluteDirection.x;
        }
    }
    else if (absoluteDirection.y >= absoluteDirection.z)
    {
        if (direction.y >= 0.0)
        {
            face = 2;
            local = float2(direction.x, -direction.z) / absoluteDirection.y;
        }
        else
        {
            face = 3;
            local = float2(direction.x, direction.z) / absoluteDirection.y;
        }
    }
    else if (direction.z >= 0.0)
    {
        face = 4;
        local = float2(direction.x, direction.y) / absoluteDirection.z;
    }
    else
    {
        face = 5;
        local = float2(-direction.x, direction.y) / absoluteDirection.z;
    }
    local = float2(local.x * 0.5 + 0.5, 0.5 - local.y * 0.5);
    const float baseFaceSize = max((float)atlasWidth / 3.0, 1.0);
    const float faceSize = max(baseFaceSize / exp2(floor(lod)), 1.0);
    const float inset = 0.5 / faceSize;
    local = clamp(local, inset, 1.0 - inset);
    return (float2((float)(face % 3), (float)(face / 3)) + local) /
        float2(3.0, 2.0);
}

float3 EvaluateDirectReflectionRadiance(
    ObjectData objectData, float3 direction, float roughness)
{
    const bool customEnvironment =
        objectData.reflectionEnvironmentParams.z > 0.5;
    const float rotation = customEnvironment
        ? objectData.reflectionEnvironmentParams.y
        : objectData.environmentParams.y;
    direction = RotateEnvironmentDirection(direction, rotation);
    uint width = 0, height = 0, mipLevels = 1;
    environmentMap.GetDimensions(0, width, height, mipLevels);
    // The cached 3x2 cubemap atlas stores one GGX convolution per mip.
    const float lod = roughness * max((float)mipLevels - 1.0, 0.0);
    const float2 uv = CubeAtlasUv(direction, lod, width);
    const float exposure = customEnvironment
        ? objectData.reflectionEnvironmentParams.x
        : objectData.environmentParams.x;
    return max(environmentMap.SampleLevel(materialSampler, uv, lod).rgb, 0.0) *
        exposure;
}

float3 EvaluateEnvironmentIrradiance(ObjectData objectData, float3 normal)
{
    float basis[9];
    EnvironmentBasis(RotateEnvironmentDirection(normal,
        objectData.environmentParams.y), basis);
    const float bandScale[9] = {
        PI, 2.0943951, 2.0943951, 2.0943951,
        0.7853982, 0.7853982, 0.7853982, 0.7853982, 0.7853982 };
    float3 irradiance = 0.0;
    [unroll]
    for (uint coefficient = 0; coefficient < 9; ++coefficient)
        irradiance += objectData.environmentSH[coefficient].rgb *
            basis[coefficient] * bandScale[coefficient];
    return max(irradiance, 0.0);
}

// Terrain's ambient per unit albedo: the scene's flat ambient plus the sky's
// irradiance, scaled as objects' environment diffuse is (ambient + diffuse
// environment in the object path). Terrain had the flat ambient alone, so
// ground in shadow got a fraction of the light objects beside it did and
// shaded city streets came out nearly black (2026-12-02).
float3 TerrainSkyAmbient(ObjectData objectData, float3 normal)
{
    float3 light = objectData.ambientUnlit.rgb;
    [branch] if (objectData.environmentParams.x > 0.0 && objectData.environmentParams.z > 0.0)
        light += EvaluateEnvironmentIrradiance(objectData, normal) *
            (objectData.environmentParams.z * objectData.environmentParams.x / PI);
    return light;
}

float3 EvaluatePbrBrdf(
    float3 baseColor, float metallic, float roughness, float3 f0,
    float3 n, float3 v, float3 l, float materialDetail)
{
    // Use the base tint for rough metals too when distant reflections are omitted.
    const float3 distantDiffuse = baseColor / PI;
    [branch] if (materialDetail <= 0.0) return distantDiffuse;
    float3 h = normalize(v + l);
    float3 fresnel = FresnelSchlick(saturate(dot(h, v)), f0);
    float distribution = DistributionGGX(n, h, roughness);
    float geometry = GeometrySmith(n, v, l, roughness);
    float denominator = max(
        4.0 * saturate(dot(n, v)) * saturate(dot(n, l)), 0.0001);
    float3 specular = distribution * geometry * fresnel / denominator;
    float3 diffuseWeight = (1.0 - fresnel) * (1.0 - metallic);
    return lerp(distantDiffuse, diffuseWeight * baseColor / PI + specular, materialDetail);
}
