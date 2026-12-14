// Water under a roof (a flooded tunnel, a cellar): Water.hlsl's waves and
// Fresnel, reflecting a dim enclosure instead of the open sky. The engine
// surface path still adds the glints of nearby lights from the low roughness.
float3 CoveredWaterReflection(float3 direction)
{
    // Dim concrete and tile overhead, a little brighter straight up where
    // tunnel lights run along the crown.
    return lerp(float3(0.030, 0.030, 0.028), float3(0.070, 0.068, 0.060), saturate(direction.y));
}
#define WATER_REFLECTED_COLOR CoveredWaterReflection
#include "Water.hlsl"
