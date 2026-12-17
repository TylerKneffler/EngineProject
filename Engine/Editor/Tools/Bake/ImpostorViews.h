// The directions an impostor's views look from, for the baker that renders
// them. The vertex shader that draws them has the same formulas (VSMain in
// Core/Shaders/Object/ObjectVertex.hlsli): change both together.
// ImpostorBaker.cpp includes this file with glm's float2 and float3.
//
// captureLayout is Impostor::layout: 0 hemisphere (octahedral over the upper
// half), 1 sphere (octahedral, all directions), 2 ring (gridSize views round
// the vertical axis, level), 3 billboard, 4 cross. Directions are in the
// object's frame, from the object toward the camera.

// Cells per side of the atlas.
float ImpostorAtlasCells(uint captureLayout, float gridSize)
{
    if (captureLayout <= 1u) return gridSize;
    if (captureLayout == 2u) return ceil(sqrt(gridSize) - 1.0e-4f);
    return captureLayout == 3u ? 1.0f : 2.0f;
}

// The view in a cell of the atlas, for the layouts with a grid or a ring.
float3 ImpostorViewDirection(uint captureLayout, float gridSize, float2 cell)
{
    if (captureLayout == 0u)
    {
        const float2 centered = cell / (gridSize - 1.0f) - 0.5f;
        const float px = centered.x + centered.y;
        const float pz = centered.x - centered.y;
        return normalize(float3(px, max(1.0f - abs(px) - abs(pz), 0.0f), pz));
    }
    if (captureLayout == 1u)
    {
        const float2 p = cell / (gridSize - 1.0f) * 2.0f - 1.0f;
        const float height = 1.0f - abs(p.x) - abs(p.y);
        // Below the equator the corners fold over.
        if (height < 0.0f)
            return normalize(float3((1.0f - abs(p.y)) * (p.x >= 0.0f ? 1.0f : -1.0f), height,
                (1.0f - abs(p.x)) * (p.y >= 0.0f ? 1.0f : -1.0f)));
        return normalize(float3(p.x, height, p.y));
    }
    const float angle = (cell.y * ImpostorAtlasCells(captureLayout, gridSize) + cell.x) / gridSize * 6.2831853f;
    return float3(cos(angle), 0.0f, sin(angle));
}

// The image's right axis for a view along `forward`, `height` the view's y in
// the object's frame; its up axis is cross(forward, right).
float3 ImpostorViewRight(float3 forward, float height, float3 axisY, float3 axisZ)
{
    return normalize(cross(abs(height) > 0.999f ? -axisZ : axisY, forward));
}
