// Part of Object.hlsl: included in order from there, not standalone.
// What a project draws into the terrain's ground (TerrainGroundOverlay: trails,
// roads). The engine has no overlay: a project replaces this file in its
// Engine/ folder, keeping these functions. Called only with an overlay bound
// (terrainTrailKeys.w not 0): its texture is occlusionMap (slot 3), its
// constants terrainTrailGrid and terrainTrailKeys, the manager's world x, z
// terrainTrailOffset.xy.

// The ground overlay's part of a pixel on loaded terrain (GroundOverlayLayers).
struct GroundOverlayHit
{
    float share;        // 0..1 of the ground taken by the overlay's surface
    float3 farColor;    // that surface's colour where the macro map shows
    float paint;        // 0..1 paint over the finished ground
    float3 paintColour;
};

// Distant tiles: colour is the ground's albedo.
void GroundOverlayFar(ObjectData objectData, float3 worldPos, float3 surfaceNormal, inout float3 colour)
{
}

// Loaded cells: weights are the ground's layers at the pixel, changed where
// the overlay shows a layer of its own. dx, dy: the pixel's ground
// derivatives (x, z), metres.
GroundOverlayHit GroundOverlayLayers(ObjectData objectData, float3 worldPos, float2 dx, float2 dy,
    inout float weights[6])
{
    GroundOverlayHit hit;
    hit.share = 0.0; hit.farColor = 0.0; hit.paint = 0.0; hit.paintColour = 0.0;
    return hit;
}

// Meshes with Material::groundOverlayPaint: colour is the surface's albedo;
// uvDx, uvDy are uv's pixel derivatives.
void GroundOverlayMesh(ObjectData objectData, float3 worldPos, float2 uv, float2 uv1, float2 uvDx, float2 uvDy,
    inout float3 colour)
{
}
