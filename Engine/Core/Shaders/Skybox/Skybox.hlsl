// Equirectangular panorama skybox rendered as a fullscreen triangle, plus an
// optional sun disc and forward-scattering glow toward the brightest
// directional light. The scene's height fog (AtmosphereFog.hlsli) hazes it
// toward the horizon.
//
// 128 bytes, the Vulkan push-constant limit (SceneRendererLighting::
// SkyboxConstants). The view ray is affine in NDC, so three vectors replace
// the inverse view-projection and their w components carry fog terms:
// rayX/rayY/rayOrigin: world ray = rayX * ndc.x + rayY * ndc.y + rayOrigin;
//                      w = fog density at the camera, height falloff, ray length
// displayParams: 2D background, exposure scale (negative: fog only, over the clouds), rotation (radians), sun glow
// sunDirection:  world direction toward the sun, w = cos(disc radius)
// sunRadiance:   light radiance rgb, w = disc intensity; zero disables
// fogInscatter:  ambient inscatter rgb, w = Henyey-Greenstein anisotropy
// fogSunGlow:    fog sun glow rgb
// Cloudy fog (ViewLighting::SetSkyboxFog; displayParams.x < 0) adds the camera
// in cloud cells, x = -1 - displayParams.x, y = |sunDirection| - 1 (from
// AtmosphereCloudFloor below the ground mist's top),
// z = fogSunGlow.w; frac(ray length) / 0.9 = cloudiness; the integer part of
// fogInscatter.w = cell size + 4096 * mist extinction / 0.0005.

#include "../AtmosphereFog.hlsli"

#ifdef VULKAN
struct SkyboxConst
{
    float4 rayX; float4 rayY; float4 rayOrigin; float4 displayParams;
    float4 sunDirection; float4 sunRadiance; float4 fogInscatter; float4 fogSunGlow;
};
[[vk::push_constant]] SkyboxConst cb;
#define rayX cb.rayX
#define rayY cb.rayY
#define rayOrigin cb.rayOrigin
#define displayParams cb.displayParams
#define sunDirection cb.sunDirection
#define sunRadiance cb.sunRadiance
#define fogInscatter cb.fogInscatter
#define fogSunGlow cb.fogSunGlow
[[vk::binding(0, 0)]] Texture2D skyTexture;
[[vk::binding(6, 0)]] SamplerState skySampler;
#else
cbuffer SkyboxCB : register(b0)
{
    float4 rayX;
    float4 rayY;
    float4 rayOrigin;
    float4 displayParams;
    float4 sunDirection;
    float4 sunRadiance;
    float4 fogInscatter;
    float4 fogSunGlow;
};
Texture2D skyTexture : register(t0);
SamplerState skySampler : register(s0);
#endif

void VSMain(uint id : SV_VertexID,
            out float4 oPos : SV_POSITION,
            out float2 oNDC : TEXCOORD0)
{
    oNDC.x = (id == 1) ? 3.0 : -1.0;
    oNDC.y = (id == 2) ? 3.0 : -1.0;
    oPos = float4(oNDC, 0.0, 1.0); // far plane (reverse-Z)
}

// The fog before the sky along `direction`: its light (premultiplied), opacity.
float4 SkyFog(float3 direction)
{
    const float density = rayX.w;
    const float rayLength = rayOrigin.w;
    [branch] if (density <= 0.0 || rayLength <= 0.0)
        return 0.0;
    float opticalDepth = min(AtmosphereOpticalDepth(density, rayY.w,
        direction.y, rayLength), 60.0);
    float shade = 1.0;
    float paleness = 0.0;
    [branch] if (displayParams.x < -0.5)
    {
        // Billows drifting by within some hundred metres, thin enough overhead
        // to see the sky (and its volumetric clouds) through, and haze that
        // closes toward the horizon. The smooth depth alone, which grows
        // without end when fog thickens upward, would be a lid.
        AtmosphereClouds clouds;
        clouds.amount = saturate(frac(rayLength) / 0.9);
        clouds.size = max(floor(fmod(fogInscatter.w, 4096.0)), 1.0);
        clouds.drift = 0.0;
        clouds.mist = floor(fogInscatter.w / 4096.0) * 0.0005;
        const float3 camera = float3(-1.0 - displayParams.x,
            length(sunDirection.xyz) - 1.0, fogSunGlow.w);
        const float4 fog = AtmosphereCloudyDepth(camera, direction, 0.0,
            min(rayLength, 12.0 * clouds.size), 0.25 * density, 0.0, clouds);
        const float horizon = saturate(1.0 - 2.2 * direction.y);
        const float cloudy = fog.x - fog.w + 3.5 * horizon * horizon;
        opticalDepth = min(opticalDepth, lerp(opticalDepth, cloudy, clouds.amount)) + fog.w;
        shade = fog.y;
        paleness = AtmosphereMistPaleness * fog.z;
    }
    const float opacity = 1.0 - exp(-opticalDepth);
    const float3 inscatter = AtmosphereInscatterColor(direction,
        normalize(sunDirection.xyz), fogInscatter.rgb * (1.0 + paleness), fogSunGlow.rgb,
        frac(fogInscatter.w)) * shade;
    return float4(inscatter * opacity, opacity);
}

// Disc with limb darkening, antialiased over one pixel, and a
// Henyey-Greenstein lobe (g = 0.76) for the bright haze around it.
float3 SunContribution(float3 direction)
{
    const float3 sunColor = sunRadiance.rgb;
    if (dot(sunColor, sunColor) <= 0.0)
        return 0.0;
    const float cosTheta = dot(direction, normalize(sunDirection.xyz));
    const float cosRadius = sunDirection.w;
    const float rim = max(fwidth(cosTheta), 1e-6);
    const float disc = saturate((cosTheta - cosRadius) / rim + 0.5);
    const float radial = saturate((1.0 - cosTheta) / max(1.0 - cosRadius, 1e-6));
    const float limb = 1.0 - 0.6 * (1.0 - sqrt(saturate(1.0 - radial)));
    const float g = 0.76;
    const float phase = (1.0 - g * g) /
        (12.5663706 * pow(max(1.0 + g * g - 2.0 * g * cosTheta, 1e-4), 1.5));
    return sunColor * (sunRadiance.w * disc * limb + displayParams.w * phase);
}

float4 PSMain(float4 position : SV_POSITION,
              float2 ndc : TEXCOORD0) : SV_TARGET
{
    float3 sampledColor;
    if (displayParams.x > 0.5)
    {
        float2 backgroundUv = float2(
            ndc.x * 0.5 + 0.5,
            0.5 - ndc.y * 0.5);
        sampledColor = skyTexture.Sample(skySampler, backgroundUv).rgb *
            displayParams.y;
    }
    else
    {
        const float3 worldDirection = normalize(rayX.xyz * ndc.x +
            rayY.xyz * ndc.y + rayOrigin.xyz);
        // The fog alone, blended over the volumetric clouds.
        [branch] if (displayParams.y < 0.0)
            return SkyFog(worldDirection);
        float3 direction = worldDirection;
        float sine = sin(-displayParams.z);
        float cosine = cos(-displayParams.z);
        direction.xz = float2(
            cosine * direction.x - sine * direction.z,
            sine * direction.x + cosine * direction.z);

        const float inverseTwoPi = 0.1591549431;
        const float inversePi = 0.3183098862;
        float2 uv;
        uv.x = 0.5 + atan2(direction.z, direction.x) * inverseTwoPi;
        uv.y = acos(clamp(direction.y, -1.0, 1.0)) * inversePi;
        // u wraps from 1 to 0 where atan2 jumps (world -X before rotation).
        // Implicit derivatives across that jump select the smallest mip and
        // draw a dashed vertical line through the sky, so take each u
        // derivative from whichever of u and frac(u + 0.5) is continuous here.
        const float wrappedU = frac(uv.x + 0.5);
        const float2 dx = float2(abs(ddx(uv.x)) <= abs(ddx(wrappedU))
            ? ddx(uv.x) : ddx(wrappedU), ddx(uv.y));
        const float2 dy = float2(abs(ddy(uv.x)) <= abs(ddy(wrappedU))
            ? ddy(uv.x) : ddy(wrappedU), ddy(uv.y));
        sampledColor = skyTexture.SampleGrad(skySampler, uv, dx, dy).rgb *
            displayParams.y;
        // The sun belongs to the world, not the rotated panorama; the fog
        // then hazes sky and sun together.
        sampledColor += SunContribution(worldDirection);
        const float4 fog = SkyFog(worldDirection);
        sampledColor = max(sampledColor, 0.0) * (1.0 - fog.a) + fog.rgb;
    }
    return float4(max(sampledColor, 0.0), 1.0);
}
