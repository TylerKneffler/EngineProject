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

// Reflection probes: environmentMap holds the sky and the probes as 3x2 face
// blocks stacked downwards (ReflectionProbeAtlas.cpp packs it), block 0 the sky.
float3 SampleReflectionBlock(float3 direction, uint block, float lod, float faceSize, float atlasHeight)
{
    // ceil: the smaller mip of the trilinear pair must stay inside its face too.
    const float2 faces = CubeAtlasUv(direction, ceil(lod), (uint)(faceSize * 3.0)) * float2(3.0, 2.0);
    const float2 uv = float2(faces.x / 3.0, (faces.y + 2.0 * block) * faceSize / atlasHeight);
    return max(environmentMap.SampleLevel(materialSampler, uv, lod).rgb, 0.0);
}

// The probes around worldPos, smallest box first, each taking the share its
// weight leaves; the sky takes the rest.
float3 EvaluateProbeReflectionRadiance(
    ObjectData objectData, float3 worldPos, float3 direction, float roughness)
{
    uint width = 0, height = 0, mipLevels = 1;
    environmentMap.GetDimensions(0, width, height, mipLevels);
    const float faceSize = width / 3.0;
    const float lod = roughness * max((float)mipLevels - 1.0, 0.0);
    const uint count = (uint)environmentMap.Load(int3(0, height - 1, 0)).x;
    float3 radiance = 0.0;
    float remaining = 1.0;
    [loop]
    for (uint probe = 0; probe < count && remaining > 0.001; ++probe)
    {
        const int row = (int)(height - 2 - probe);
        const float4 centerFade = environmentMap.Load(int3(0, row, 0));
        const float4 axisX = environmentMap.Load(int3(1, row, 0));
        const float4 axisY = environmentMap.Load(int3(2, row, 0));
        const float4 axisZ = environmentMap.Load(int3(3, row, 0));
        const float3 halfSize = float3(axisX.w, axisY.w, axisZ.w);
        const float3 offset = worldPos - centerFade.xyz;
        const float3 local = float3(dot(offset, axisX.xyz), dot(offset, axisY.xyz), dot(offset, axisZ.xyz));
        const float3 beyond = max(abs(local) - halfSize, 0.0);
        const float outside = length(beyond);
        const float weight = saturate(1.0 - outside / max(centerFade.w, 0.0001));
        [branch] if (weight <= 0.0) continue;
        const float4 captureIntensity = environmentMap.Load(int3(4, row, 0));
        float3 sampleDirection = direction;
        [branch] if (environmentMap.Load(int3(5, row, 0)).x > 0.5)
        {
            // Where the ray leaves the box, seen from the capture point.
            float3 ray = float3(dot(direction, axisX.xyz), dot(direction, axisY.xyz), dot(direction, axisZ.xyz));
            ray = float3(abs(ray.x) < 0.00001 ? 0.00001 : ray.x, abs(ray.y) < 0.00001 ? 0.00001 : ray.y,
                abs(ray.z) < 0.00001 ? 0.00001 : ray.z);
            // Around a point in the fade outside the box, the box grows to as far
            // beyond the point: rays leaving at once would break the reflection.
            const float3 walls = halfSize + beyond * 2.0;
            const float3 exits = (float3(ray.x > 0.0 ? walls.x : -walls.x,
                ray.y > 0.0 ? walls.y : -walls.y,
                ray.z > 0.0 ? walls.z : -walls.z) - local) / ray;
            const float3 hit = local + ray * max(min(exits.x, min(exits.y, exits.z)), 0.0);
            sampleDirection = centerFade.xyz + axisX.xyz * hit.x + axisY.xyz * hit.y +
                axisZ.xyz * hit.z - captureIntensity.xyz;
            // On the capture point itself: any direction, but a finite one.
            [flatten] if (dot(sampleDirection, sampleDirection) < 0.000001) sampleDirection = direction;
        }
        radiance += SampleReflectionBlock(sampleDirection, probe + 1, lod, faceSize, height) *
            (captureIntensity.w * weight * remaining);
        remaining *= 1.0 - weight;
    }
    [branch] if (remaining > 0.001 && objectData.environmentParams.x > 0.0)
        radiance += SampleReflectionBlock(
            RotateEnvironmentDirection(direction, objectData.environmentParams.y), 0, lod, faceSize, height) *
            (objectData.environmentParams.x * remaining);
    return radiance;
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
