// Aerial perspective shared by the object, particle and outline shaders and
// the skybox, in one of two modes selected by fog0.w:
//
// Height fog (SceneSettings::atmosphereFog, ViewLighting::PackAtmosphereFog):
// density(y) = densityAtBase * exp(-falloff * (y - baseHeight))
// T          = exp(-integral of density along the view ray)
// result     = color * T + inscatter * (1 - T)
//
// Physical (SceneSettings::physicalSky, ViewLighting::PackPhysicalAerialPerspective,
// fog0.w >= 100): the physical sky's atmosphere between camera and surface.
// Rayleigh (per-channel) and Mie extinction, each with its own exponential
// height profile, integrated analytically along the ray; single scattering
// of the sun (Rayleigh and Henyey-Greenstein phases, sun illuminance at the
// camera) plus Hillaire's multiple-scattering term:
// result     = color * T + (S_sun + S_ms) * (1 - T) / tau
// where S are scattering optical depths times their sources and tau the
// extinction optical depth (exact for a homogeneous medium). This is the
// analytic counterpart of Hillaire's aerial-perspective volume, valid for a
// camera in the lower atmosphere.
//
// Cloudy height fog (AtmosphereFogSettings::cloudiness): the same optical
// depth, summed over twelve stretches of the ray and scaled by drifting 3D noise
// in each, so the fog breaks into billows with clear gaps between them.
//
// Light shafts: the sun share of the in-scatter is weighted by how much of
// the fogged ray the sun actually reaches. Shaders that can see the cascade
// shadow map (Object.hlsl: ObjectFogSunVisibility) march it along the ray and
// pass the opacity-weighted visibility to ApplyAtmosphereFogShadowed.

#ifndef ATMOSPHERE_FOG_HLSLI
#define ATMOSPHERE_FOG_HLSLI

// Optical depth of a ray of length `rayLength` starting where the density is
// `densityAtStart`, travelling with vertical direction component `dirY`.
float AtmosphereOpticalDepth(float densityAtStart, float falloff, float dirY,
    float rayLength)
{
    // Integral of exp(-falloff * dirY * t) over [0, rayLength], divided by
    // rayLength. Clamped so long downward rays cannot overflow.
    const float k = clamp(falloff * dirY * rayLength, -60.0, 60.0);
#ifdef WEBGPU
    // A constant 0 / 0 in the branch not taken is an error in WGSL.
    const float shape = abs(k) > 1e-4 ? (1.0 - exp(-k)) / (abs(k) > 1e-4 ? k : 1.0) : 1.0 - 0.5 * k;
#else
    const float shape = abs(k) > 1e-4 ? (1.0 - exp(-k)) / k : 1.0 - 0.5 * k;
#endif
    return densityAtStart * rayLength * shape;
}

// Henyey-Greenstein phase scaled by 4*pi, so isotropic scattering is 1.
float AtmosphereHgPhase(float cosTheta, float g)
{
    const float g2 = g * g;
    const float denominator = max(1.0 + g2 - 2.0 * g * cosTheta, 1e-4);
    return (1.0 - g2) / (denominator * sqrt(denominator));
}

float3 AtmosphereInscatterColor(float3 viewDirection, float3 sunDirection,
    float3 ambientInscatter, float3 sunGlow, float anisotropy)
{
    const float cosTheta = dot(viewDirection, sunDirection);
    return ambientInscatter + sunGlow * AtmosphereHgPhase(cosTheta, anisotropy);
}

// Height fog:
// fog0: density at base height, height falloff, base height,
//       w = 0 disabled, 1 enabled; w >= 2 also requests light shafts:
//       floor(w) - 1 shadow samples, frac(w) / 0.999 shaft strength
// fog1: ambient inscatter rgb, start distance
// fog2: sun direction (toward the sun) xyz, anisotropy g
// fog3: sun glow rgb, max opacity
// Cloudy: fog3.w = 256 * mist extinction / 0.0005 + 2 * percent + max opacity,
// fog0.z = top of the mist (the density is restated at that height), fog2.w = cell size in whole
// metres + g, fog2.xyz = sun direction * (1 + drift in cells)
// Physical (w = 100 + the same shaft encoding minus 1):
// fog0: Mie extinction at the ground (per m), 1 / Mie scale height,
//       ground height, w
// fog1: multiple-scattering source rgb, 1 / Rayleigh scale height
// fog2: sun direction xyz, Mie g
// fog3: sun illuminance at the camera rgb, Rayleigh scale

static const float3 AtmosphereRayleighScattering = float3(5.802e-6, 13.558e-6, 33.1e-6);
static const float AtmosphereMieAlbedo = 3.996 / 4.40;
static const float3 AtmosphereLuminance = float3(0.2126, 0.7152, 0.0722);

bool AtmosphereIsPhysical(float4 fog0)
{
    return fog0.w >= 99.5;
}

// The height-fog w encoding, for either mode.
float AtmosphereModeW(float4 fog0)
{
    return AtmosphereIsPhysical(fog0) ? fog0.w - 99.0 : fog0.w;
}

uint AtmosphereShaftSampleCount(float4 fog0)
{
    const float w = AtmosphereModeW(fog0);
    return w >= 1.5 ? (uint)floor(w) - 1u : 0u;
}

float AtmosphereShaftStrength(float4 fog0)
{
    const float w = AtmosphereModeW(fog0);
    return w >= 1.5 ? saturate(frac(w) / 0.999) : 0.0;
}

// Distance from the camera where the fogged segment starts.
float AtmosphereStartDistance(float4 fog0, float4 fog1)
{
    return AtmosphereIsPhysical(fog0) ? 0.0 : fog1.w;
}

// Physical mode: Rayleigh and Mie density-weighted path lengths (metres of
// ground-level air) over `rayLength` from the camera.
float2 AtmospherePhysicalPaths(float3 cameraPos, float3 viewDirection,
    float rayLength, float4 fog0, float4 fog1)
{
    const float altitude = max(cameraPos.y - fog0.z, 0.0);
    const float rayleigh = AtmosphereOpticalDepth(exp(-fog1.w * altitude), fog1.w,
        viewDirection.y, rayLength);
    const float mie = AtmosphereOpticalDepth(exp(-fog0.y * altitude), fog0.y,
        viewDirection.y, rayLength);
    return float2(rayleigh, mie);
}

float3 AtmospherePhysicalOpticalDepth(float2 paths, float4 fog0, float4 fog3)
{
    return AtmosphereRayleighScattering * fog3.w * paths.x + fog0.x * paths.y;
}

// Scalar optical depth over `rayLength` past the start distance, for
// weighting (light-shaft segments, additive particles). Physical mode uses
// the luminance of the per-channel depth.
float AtmosphereScalarOpticalDepth(float3 cameraPos, float3 viewDirection,
    float rayLength, float4 fog0, float4 fog1, float4 fog3)
{
    [branch] if (AtmosphereIsPhysical(fog0))
        return dot(AtmospherePhysicalOpticalDepth(AtmospherePhysicalPaths(cameraPos,
            viewDirection, rayLength, fog0, fog1), fog0, fog3), AtmosphereLuminance);
    const float startHeight = cameraPos.y + viewDirection.y * fog1.w;
    const float densityAtStart = fog0.x * exp(clamp(-fog0.y * (startHeight - fog0.z), -60.0, 60.0));
    return AtmosphereOpticalDepth(densityAtStart, fog0.y, viewDirection.y, rayLength);
}

// How much paler than the fog the ground mist scatters the sky's light.
static const float AtmosphereMistPaleness = 3.5;
// Cloud cells count their height from this far below fog0.z, the mist's top.
static const float AtmosphereCloudFloor = 1024.0;

struct AtmosphereClouds
{
    float amount;    // 0 = smooth fog
    float size;      // metres per noise cell
    float drift;     // cells
    float mist;      // ground mist extinction per metre
};

// Height fog only: the physical mode uses these slots for its own terms.
AtmosphereClouds AtmosphereFogClouds(float4 fog2, float4 fog3)
{
    AtmosphereClouds clouds;
    clouds.amount = floor(fmod(fog3.w, 256.0) * 0.5) * 0.01;
    clouds.mist = floor(fog3.w / 256.0) * 0.0005;
    clouds.size = max(floor(fog2.w), 1.0);
    clouds.drift = length(fog2.xyz) - 1.0;
    return clouds;
}

float AtmosphereFogMaxOpacity(float4 fog3)
{
    return fog3.w - 2.0 * floor(fog3.w * 0.5);
}

// Value noise in [0, 1]. `wrap` (a power of two minus one) repeats the
// lattice, so a position wrapped at 64 cells stays seamless.
float AtmosphereCloudNoise(float3 p, int wrap)
{
    const float3 cell = floor(p);
    const float3 f = p - cell;
    const float3 s = f * f * (3.0 - 2.0 * f);
    const uint3 a = (uint3)((int3)cell & wrap);
    const uint3 b = (uint3)(((int3)cell + 1) & wrap);
    const uint2 hx = uint2(a.x, b.x) * 1597334677u;
    const uint2 hy = uint2(a.y, b.y) * 3812015801u;
    const uint2 hz = uint2(a.z, b.z) * 2798796415u;
    uint4 low = uint4(hx.x ^ hy.x, hx.y ^ hy.x, hx.x ^ hy.y, hx.y ^ hy.y);
    uint4 high = low ^ hz.y;
    low ^= hz.x;
    low = (low ^ (low >> 15)) * 2246822519u;
    low = (low ^ (low >> 13)) * 3266489917u;
    high = (high ^ (high >> 15)) * 2246822519u;
    high = (high ^ (high >> 13)) * 3266489917u;
    const float4 v = lerp((float4)(low >> 8), (float4)(high >> 8), s.z) / 16777215.0;
    const float2 x = lerp(v.xz, v.yw, s.x);
    return lerp(x.x, x.y, s.y);
}

// x: fog density factor, about 0 in a gap and 1 in a billow (heavy cover:
// roughly a tenth of the field is open); y: brightness of the fog there.
float2 AtmosphereCloudCover(float3 cells)
{
    const float n = AtmosphereCloudNoise(cells, 63) * 0.58 +
        AtmosphereCloudNoise(cells * 2.0 + 7.0, 127) * 0.28 +
        AtmosphereCloudNoise(cells * 4.0 + 19.0, 255) * 0.14;
    // Thin edges glow, thick bellies go dark.
    return float2(smoothstep(0.27, 0.50, n) * 1.2, 1.9 - 1.5 * smoothstep(0.34, 0.66, n));
}

// Ground mist: the same noise at half and smaller sizes, patchier.
float AtmosphereMistCover(float3 cells)
{
    const float n = AtmosphereCloudNoise(cells * 2.0 + 3.0, 127) * 0.55 +
        AtmosphereCloudNoise(cells * 4.0 + 11.0, 255) * 0.30 +
        AtmosphereCloudNoise(cells * 8.0 + 29.0, 511) * 0.15;
    return smoothstep(0.36, 0.64, n) * 2.0;
}

// Metres of full-strength mist below `height` (metres above the mist's top),
// up to a constant: the integral of 1 below 0 and exp(-height / 6) above.
float AtmosphereMistColumn(float height)
{
    return height < 0.0 ? height : 6.0 * (1.0 - exp(-height / 6.0));
}

// Optical depth of unbroken mist along a ray between two heights over its top.
float AtmosphereMistDepth(float from, float to, float rayLength)
{
    const float rise = to - from;
    const float share = abs(rise) > 0.05
        ? (AtmosphereMistColumn(to) - AtmosphereMistColumn(from)) / rise
        : (from < 0.0 ? 1.0 : exp(-from / 6.0));
    return rayLength * share;
}

// Optical depth of the cloudy fog over `rayLength` from `start` metres along
// the ray (x), and the opacity-weighted brightness of what the ray meets (y),
// the share of it that is ground mist (z) and the mist's own optical depth (w).
// originCells: the camera in cloud cells, drift included. The stretches end
// at fixed distances, so a still camera sees a still pattern on every surface.
float4 AtmosphereCloudyDepth(float3 originCells, float3 viewDirection, float start,
    float rayLength, float densityAtStart, float falloff, AtmosphereClouds clouds)
{
    static const uint Steps = 12;
    const float range = 12.0 * clouds.size;
    float depth = 0.0;
    float shade = 0.0;
    float weight = 1e-5;
    float mistSeen = 0.0;
    float mistDepth = 0.0;
    float from = 0.0;
    const float startAboveMist = originCells.y * clouds.size + viewDirection.y * start - AtmosphereCloudFloor;
    [loop] for (uint i = 0; i < Steps && from < rayLength; ++i)
    {
        const float to = min(range * pow((i + 1.0) / Steps, 2.0), rayLength);
        const float cells = (start + 0.5 * (from + to)) / clouds.size;
        const float2 cover = AtmosphereCloudCover(originCells + viewDirection * cells);
        const float density = densityAtStart *
            exp(clamp(-falloff * viewDirection.y * from, -60.0, 60.0));
        // Capped: fog that thickens upward overflows, and a gap (0) times infinity is NaN.
        const float segment = min(AtmosphereOpticalDepth(density, falloff, viewDirection.y,
            to - from), 60.0) * lerp(1.0, cover.x, clouds.amount);
        // Mist: a descending ray meets it at the stretch's far end.
        float mist = 0.0;
        [branch] if (clouds.mist > 0.0)
        {
            const float heightFrom = startAboveMist + viewDirection.y * from;
            const float heightTo = startAboveMist + viewDirection.y * to;
            mist = clouds.mist * AtmosphereMistDepth(heightFrom, heightTo, to - from);
            [branch] if (mist > 1e-4)
                mist *= AtmosphereMistCover(originCells + viewDirection * ((start +
                    lerp(0.5 * (from + to), to, saturate(-4.0 * viewDirection.y))) / clouds.size));
        }
        const float seen = exp(-depth) * (1.0 - exp(-segment - mist));
        shade += seen * (lerp(1.0, cover.y, clouds.amount) * segment + mist) /
            max(segment + mist, 1e-6);
        mistSeen += seen * mist / max(segment + mist, 1e-6);
        weight += seen;
        depth += segment + mist;
        mistDepth += mist;
        from = to;
    }
    [branch] if (rayLength > range)
    {
        const float density = densityAtStart *
            exp(clamp(-falloff * viewDirection.y * range, -60.0, 60.0));
        const float segment = min(AtmosphereOpticalDepth(density, falloff, viewDirection.y,
            rayLength - range), 60.0);
        const float seen = exp(-depth) * (1.0 - exp(-segment));
        shade += seen;
        weight += seen;
        depth += segment;
    }
    return float4(depth, (shade + 1e-5) / weight, mistSeen / weight, mistDepth);
}

// Optical depth (x) and brightness (y) of the height fog, cloudy or smooth.
float3 AtmosphereHeightFogDepth(float3 cameraPos, float3 viewDirection, float rayLength,
    float densityAtStart, float4 fog0, float4 fog1, float4 fog2, float4 fog3)
{
    [branch] if (fog3.w >= 2.0)
    {
        const AtmosphereClouds clouds = AtmosphereFogClouds(fog2, fog3);
        return AtmosphereCloudyDepth(float3(cameraPos.x, cameraPos.y - fog0.z + AtmosphereCloudFloor,
            cameraPos.z) / clouds.size + float3(clouds.drift, 0.0, 0.0),
            viewDirection, fog1.w, rayLength, densityAtStart, fog0.y, clouds).xyz;
    }
    return float3(AtmosphereOpticalDepth(densityAtStart, fog0.y, viewDirection.y, rayLength), 1.0, 0.0);
}

// Physical aerial perspective over `rayLength` from the camera.
// sunShare scales the sun's single scattering (light shafts).
float3 ApplyPhysicalAerialPerspective(float3 color, float3 cameraPos,
    float3 viewDirection, float rayLength, float4 fog0, float4 fog1, float4 fog2,
    float4 fog3, float sunShare)
{
    const float2 paths = AtmospherePhysicalPaths(cameraPos, viewDirection, rayLength,
        fog0, fog1);
    const float3 rayleighScattering = AtmosphereRayleighScattering * fog3.w * paths.x;
    const float mieScattering = fog0.x * AtmosphereMieAlbedo * paths.y;
    const float3 opticalDepth = AtmospherePhysicalOpticalDepth(paths, fog0, fog3);
    const float3 transmittance = exp(-opticalDepth);
    const float cosTheta = dot(viewDirection, fog2.xyz);
    const float rayleighPhase = 0.0596831 * (1.0 + cosTheta * cosTheta); // 3 / (16 pi)
    const float miePhase = AtmosphereHgPhase(cosTheta, fog2.w) * 0.0795775; // / (4 pi)
    const float3 source = (rayleighScattering * rayleighPhase + mieScattering * miePhase) *
        fog3.rgb * sunShare + (rayleighScattering + mieScattering) * fog1.rgb;
    // Each unit of scattering is seen through, on average, the ray's
    // transmittance up to it: (1 - T) / tau (homogeneous-medium exact).
    const float3 seen = (1.0 - transmittance) / max(opticalDepth, 1e-6);
    return color * transmittance + source * seen;
}

// Fog density where the fogged segment of the ray begins (startDistance
// along viewDirection from the camera).
float AtmosphereDensityAtStart(float3 cameraPos, float3 viewDirection,
    float4 fog0, float4 fog1)
{
    const float startHeight = cameraPos.y + viewDirection.y * fog1.w;
    return fog0.x * exp(clamp(-fog0.y * (startHeight - fog0.z), -60.0, 60.0));
}

// sunVisibility: fraction of the fog's opacity that the sun lights, in
// [0, 1]; 1 reproduces the unshadowed fog.
float3 ApplyAtmosphereFogShadowed(float3 color, float3 worldPos,
    float3 cameraPos, float4 fog0, float4 fog1, float4 fog2, float4 fog3,
    float sunVisibility)
{
    [branch] if (fog0.w < 0.5)
        return color;
    const float3 toSurface = worldPos - cameraPos;
    const float distanceToSurface = length(toSurface);
    const float rayLength = max(distanceToSurface - AtmosphereStartDistance(fog0, fog1), 0.0);
    [branch] if (rayLength <= 0.0)
        return color;
    const float3 viewDirection = toSurface / max(distanceToSurface, 1e-4);
    [branch] if (AtmosphereIsPhysical(fog0))
        return ApplyPhysicalAerialPerspective(color, cameraPos, viewDirection, rayLength,
            fog0, fog1, fog2, fog3, lerp(1.0, saturate(sunVisibility),
                AtmosphereShaftStrength(fog0)));
    const float densityAtStart = AtmosphereDensityAtStart(cameraPos,
        viewDirection, fog0, fog1);
    const float3 fog = AtmosphereHeightFogDepth(cameraPos, viewDirection, rayLength,
        densityAtStart, fog0, fog1, fog2, fog3);
    const float opacity = min(1.0 - exp(-fog.x), AtmosphereFogMaxOpacity(fog3));
    const float sunShare = lerp(1.0, saturate(sunVisibility),
        AtmosphereShaftStrength(fog0));
    const float3 inscatter = AtmosphereInscatterColor(viewDirection,
        normalize(fog2.xyz), fog1.rgb * (1.0 + AtmosphereMistPaleness * fog.z), fog3.rgb * sunShare, frac(fog2.w)) * fog.y;
    return lerp(color, inscatter, opacity);
}

float3 ApplyAtmosphereFog(float3 color, float3 worldPos, float3 cameraPos,
    float4 fog0, float4 fog1, float4 fog2, float4 fog3)
{
    return ApplyAtmosphereFogShadowed(color, worldPos, cameraPos,
        fog0, fog1, fog2, fog3, 1.0);
}

// Fraction of light from worldPos that reaches the camera (1 = no fog). For
// additive blends, which must fade into the fog rather than take its color:
// the fog's own in-scatter is already in the surface behind them.
float AtmosphereFogTransmittance(float3 worldPos, float3 cameraPos,
    float4 fog0, float4 fog1, float4 fog2, float4 fog3)
{
    [branch] if (fog0.w < 0.5)
        return 1.0;
    const float3 toSurface = worldPos - cameraPos;
    const float distanceToSurface = length(toSurface);
    const float rayLength = max(distanceToSurface - AtmosphereStartDistance(fog0, fog1), 0.0);
    [branch] if (rayLength <= 0.0)
        return 1.0;
    const float3 viewDirection = toSurface / max(distanceToSurface, 1e-4);
    [branch] if (AtmosphereIsPhysical(fog0))
        return exp(-AtmosphereScalarOpticalDepth(cameraPos, viewDirection, rayLength,
            fog0, fog1, fog3));
    const float opticalDepth = AtmosphereHeightFogDepth(cameraPos, viewDirection, rayLength,
        AtmosphereDensityAtStart(cameraPos, viewDirection, fog0, fog1),
        fog0, fog1, fog2, fog3).x;
    return 1.0 - min(1.0 - exp(-opticalDepth), AtmosphereFogMaxOpacity(fog3));
}

#endif
