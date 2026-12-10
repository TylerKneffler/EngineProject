// Part of Object.hlsl: included in order from there, not standalone.
// LOD/handover helpers, box facade mapping and the vertex entry points
// (VSMain, VSSurfaceMain, VSTerrainMain).

// Near/far cell handover progress of a placement's cell (CellHandover.h);
// fallback when the cell is not listed. The vertex shader packs it into the
// instance LOD distance (ReadInstanceLodDistance).
static const float HandoverPackStep = 4096.0;
float HandoverProgress(ObjectData data, float3 worldPosition, float fallback)
{
    const int2 cell = int2(floor((worldPosition.xz - data.viewTextureParams.yz) *
        abs(data.viewTextureParams.w)));
    // CellHandover: an 11 x 11 grid of 3-bit cells around the camera's cell,
    // packed bit after bit (a cell may straddle two uints; CellHandover::Value).
    if (abs(cell.x) > 5 || abs(cell.y) > 5) return fallback;
    const uint index = uint((cell.y + 5) * 11 + cell.x + 5);
    const uint bit = index * 3u, word = bit >> 5u, shift = bit & 31u;
    uint value = data.handoverCells[word >> 2u][word & 3u] >> shift;
    [branch] if (shift > 29u)
        value |= data.handoverCells[(word + 1u) >> 2u][(word + 1u) & 3u] << (32u - shift);
    value &= 7u;
    return value == 7u ? fallback : (float)value / 6.0;
}
// Per-placement switch distance jitter, as a share (see VSMain). Keep in
// step with InstanceCull.hlsl and SceneRendering.cpp InstanceLodJitter.
#define InstanceLodJitter 0.08
float InstanceLodJitterHash(float3 root)
{
    const float3 cell = floor(root * 4.0);
    return frac(sin(dot(cell, float3(12.9898, 78.233, 37.719))) * 43758.5453);
}

// Review position (ObjectData skinParams.w packed as -(1 + position); C++
// ScreenCoverage.h ReviewLodPosition): the distance at which a placement with
// switches `first` and `second` shows that point of its level scale. A node
// (0, 1, 2) sits just outside a dissolve, so it shows one level whole; between
// two nodes the distance crosses that switch's dissolve (half-width
// ReviewLodFadeWidth, as InstanceLodFadeWidth uses in review), so the
// placement shows the real transition at that progress. Chains of two
// (second unused, >= 1e19) stop at their last level.
float ReviewLodFadeWidth(float switchDistance)
{
    return clamp(switchDistance * 0.06, 0.5, switchDistance * 0.5);
}
float ReviewLodDistance(float position, float first, float second)
{
    const float last = second >= 1.0e19 ? 1.0 : 2.0;
    const float p = clamp(position, 0.0, last);
    const float w1 = ReviewLodFadeWidth(first);
    if (p <= 1.0) return lerp(first - w1, first + w1, p);
    const float w2 = ReviewLodFadeWidth(second);
    return lerp(second - w2, second + w2, p - 1.0);
}


float3 TerrainSkyAmbient(ObjectData objectData, float3 normal);   // below (environment SH)

// Box facades (Material::facadeBays; texture flag 8388608, the grid in the
// PMX sphere tint lane: metres per repeat, bays and storeys per repeat, tint
// variation). The mesh is a unit box (pivot at its base centre) scaled per
// placement: the facade is laid out in the placement's own frame, a whole
// number of bays across each wall from its left corner and a whole number of
// storeys up from its base, so window columns end at the box's edges and
// floors at the ground and the roof whatever the box's size or heading. Each building shifts the
// pattern by whole bays and storeys and takes its own brightness, so
// neighbours made from one texture differ.
void BoxFacadeMapping(float4 grid, float3 position, float3 normal, InstanceTransform instance,
    out float2 facadeUv, out float3 right, out float3 tint)
{
    const float3 scale = float3(length(float3(instance.row0.x, instance.row1.x, instance.row2.x)),
        length(float3(instance.row0.y, instance.row1.y, instance.row2.y)),
        length(float3(instance.row0.z, instance.row1.z, instance.row2.z)));
    const float repeatMetres = max(grid.x, 0.01);
    const float bays = max(grid.y, 1.0), storeys = max(grid.z > 0.0 ? grid.z : grid.y, 1.0);
    // Per building, not per box: a building's boxes (its footprint split
    // into rectangles, build_city_blockout.py) share their base and their
    // height, which carries a per-building roof jitter, so three hashes of
    // those give every part of one building the same variation.
    const float2 building = float2(instance.row1.w, scale.y);
    const float3 hash = frac(sin(float3(dot(building, float2(12.9898, 78.233)),
        dot(building, float2(39.3468, 11.1351)), dot(building, float2(73.156, 52.235)))) * 43758.5453);
    tint = 1.0 + (hash.z * 2.0 - 1.0) * grid.w;
    if (abs(normal.y) > 0.5)
    {
        // Roof and floor: plain metres (the walls' vertex alpha masks the
        // facade off them).
        right = float3(1.0, 0.0, 0.0);
        facadeUv = float2((position.x + 0.5) * scale.x, (position.z + 0.5) * scale.z) / repeatMetres;
        return;
    }
    // Looking at the wall: right along it, up the box.
    right = normalize(cross(float3(0.0, 1.0, 0.0), normal));
    const float across = saturate(dot(position, right) + 0.5);
    const float width = abs(right.x) * scale.x + abs(right.z) * scale.z;
    const float wallBays = max(1.0, round(width / (repeatMetres / bays)));
    // Whole storeys up the box too (each a little taller or shorter than the
    // texture's), so the top row of windows ends at the roof, not cut through.
    const float boxStoreys = max(1.0, round(scale.y / (repeatMetres / storeys)));
    const float u = (across * wallBays + floor(hash.x * bays)) / bays;
    const float v = (position.y * boxStoreys + floor(hash.y * storeys)) / storeys;
    // Images run down from v = 0: up the wall is decreasing v.
    facadeUv = float2(u, -v);
}

// Octahedral tree impostors (Material::impostorBillboard): flag 1024 with the
// mask flag 32. 1024 alone is vertexAlphaMasksTextures (opaque materials).
bool IsImpostorFlags(uint flags)
{
    return (flags & 1056u) == 1056u;
}

void VSMain(
    float3 pos : POSITION,
    float3 normal : NORMAL,
    float2 uv : TEXCOORD,
    float4 tangent : TANGENT,
    float2 uv1 : TEXCOORD1,
    float4 color : COLOR,
    float4 joints0 : JOINTS0,
    float4 weights0 : WEIGHTS0,
    float4 joints1 : JOINTS1,
    float4 weights1 : WEIGHTS1,
    float4 uvChannels0 : TEXCOORD3,
    float4 uvChannels1 : TEXCOORD4,
    float4 uvChannels2 : TEXCOORD5,
    float4 uvChannels3 : TEXCOORD6,
    float4 uvChannels4 : TEXCOORD7,
    float4 sdefCenterAndMode : TEXCOORD8,
    float4 sdefRadius0 : TEXCOORD9,
    float4 sdefRadius1 : TEXCOORD10,
    uint vertexId : SV_VertexID,
    uint instanceId : SV_InstanceID,
    out float4 oPos : SV_POSITION,
    out float3 oWorldPos : TEXCOORD2,
    out float3 oNormal : NORMAL,
    out float2 oUv : TEXCOORD,
    out float2 oUv1 : TEXCOORD1,
    out float4 oColor : COLOR,
    out float4 oTangent : TANGENT,
    out float4 oUvChannels0 : TEXCOORD3,
    out float4 oUvChannels1 : TEXCOORD4,
    out float4 oUvChannels2 : TEXCOORD5,
    out float4 oUvChannels3 : TEXCOORD6,
    out float4 oUvChannels4 : TEXCOORD7,
    out nointerpolation uint oObjectIndex : TEXCOORD11,
    out float oInstanceLodDistance : TEXCOORD12,
    // Prepass visibility (PSFoliageIdMain): pool index + 1, 0 off the pool.
    out nointerpolation uint oPlacement : TEXCOORD13)
{
    oObjectIndex = ResolveObjectIndex(instanceId);
    ObjectData objectData = objects[oObjectIndex];
    oInstanceLodDistance = -1.0;
    oPlacement = 0u;
    float4 localPosition = float4(pos, 1.0);
    float3 localNormal = normal;
    float3 localTangent = tangent.xyz;
    float3 grassRoot = float3(0, 0, 0);
    float3 grassUp = float3(0, 1, 0);
    float3 grassScaleRow = float3(1, 0, 0);
    // Octahedral impostors (below): the crown centre (uvChannels2.xyz) and the
    // placement's own X axis, through the instance transform.
    float3 octahedralCenter = uvChannels2.xyz;
    float3 instanceAxisX = float3(1, 0, 0);
    bool facadeMapped = false;
    float2 facadeUv = 0.0;
    float3 facadeTint = 1.0;
    [branch] if ((draw.drawFlags & 0x20000000u) != 0u)
    {
        InstanceTransform instance = meshInstances[(draw.drawFlags & 0x01000000u) != 0u ? instanceId * 2 + 1 :
            ((draw.drawFlags & 0x02000000u) != 0u ? instanceId * 2 : instanceId)];
        [branch] if((draw.drawFlags & 0x00080000u) != 0u)
        {
            PersistentInstance placement=persistentInstances[asuint(meshInstances[instanceId+1].row0.y)];
            oPlacement = asuint(meshInstances[instanceId+1].row0.y) + 1u;
            instance.row0=placement.row0; instance.row1=placement.row1; instance.row2=placement.row2;
        }
        grassRoot = float3(instance.row0.w, instance.row1.w, instance.row2.w);
        grassUp = float3(instance.row0.y, instance.row1.y, instance.row2.y);
        grassScaleRow = instance.row0.xyz;
        instanceAxisX = float3(instance.row0.x, instance.row1.x, instance.row2.x);
        octahedralCenter = float3(dot(instance.row0, float4(octahedralCenter, 1.0)),
            dot(instance.row1, float4(octahedralCenter, 1.0)),
            dot(instance.row2, float4(octahedralCenter, 1.0)));
        [branch] if (((uint)objectData.materialParams.w & 8388608u) != 0u)
        {
            facadeMapped = true;
            BoxFacadeMapping(objectData.pmxSphereTint, pos, normal, instance, facadeUv, localTangent, facadeTint);
        }
        localPosition = float4(dot(instance.row0, localPosition),
            dot(instance.row1, localPosition), dot(instance.row2, localPosition), 1.0);
        // Normals by the cofactor matrix (det * inverse transpose), so they stay
        // perpendicular under a per-axis stretch; the sign of det keeps them
        // outward under a mirror. Made unit length here (morph deltas add to it).
        {
            const float3 c0 = float3(instance.row0.x, instance.row1.x, instance.row2.x);
            const float3 c1 = float3(instance.row0.y, instance.row1.y, instance.row2.y);
            const float3 c2 = float3(instance.row0.z, instance.row1.z, instance.row2.z);
            const float3 c12 = cross(c1, c2);
            const float detSign = dot(c0, c12) < 0.0 ? -1.0 : 1.0;
            localNormal = detSign * (c12 * localNormal.x + cross(c2, c0) * localNormal.y +
                cross(c0, c1) * localNormal.z);
            const float normalLengthSq = dot(localNormal, localNormal);
            localNormal = normalLengthSq > 1e-20 ? localNormal * rsqrt(normalLengthSq) : localNormal;
        }
        localTangent = float3(dot(instance.row0.xyz, localTangent),
            dot(instance.row1.xyz, localTangent), dot(instance.row2.xyz, localTangent));
    }
    float4 localUv = float4(uv, uv1);
    float4 fullUv0 = float4(uv, uvChannels0.zw);
    float4 fullUv1 = float4(uv1, uvChannels1.zw);
    float4 fullUv2 = uvChannels2;
    float4 fullUv3 = uvChannels3;
    float4 fullUv4 = uvChannels4;
    uint activeMorphCount = (uint)objectData.morphParams.x;
    uint morphVertexCount = (uint)objectData.morphParams.y;
    uint morphStride = (uint)objectData.morphParams.w;
    [loop] for (uint active = 0; active < activeMorphCount; ++active)
    {
        float2 morph = morphWeights[active].xy;
        uint target = (uint)morph.x;
        float weight = morph.y;
        uint base = (target * morphVertexCount + vertexId) * morphStride;
        localPosition.xyz += morphDeltas[base].xyz * weight;
        if (morphStride >= 3)
        {
            localNormal += morphDeltas[base + 1].xyz * weight;
            localTangent += morphDeltas[base + 2].xyz * weight;
        }
        if (morphStride >= 4)
            localUv += morphDeltas[base + 3] * weight;
        if (morphStride >= 9)
        {
            fullUv0.zw += morphDeltas[base + 4].zw * weight;
            fullUv1.zw += morphDeltas[base + 5].zw * weight;
            fullUv2 += morphDeltas[base + 6] * weight;
            fullUv3 += morphDeltas[base + 7] * weight;
            fullUv4 += morphDeltas[base + 8] * weight;
        }
    }
    // Terrain geomorph (VolumeTerrain ApplyGeomorphTargets): a volume chunk's
    // vertex moves to the next coarser level's surface over 60-88 % of its
    // level's range, so the level swap happens between matching shapes.
    // uvChannels3.z: height to the coarse surface; .w: the switch distance
    // (negative: coarse surface faces down); uvChannels0.xy: coarse normal x, z.
    [branch] if (objectData.terrainSteep.w > 0.5 && uvChannels3.w != 0.0)
    {
        const float switchDistance = abs(uvChannels3.w);
        const float3 placed = mul(objectData.world, localPosition).xyz;
        // Complete by 0.88 of the switch: the level swaps 10 % either side of
        // it (VolumeTerrain::LevelAt hysteresis), finer at 0.9.
        const float morph = smoothstep(switchDistance * 0.6, switchDistance * 0.88,
            length(placed - objectData.viewPositionAlphaCutoff.xyz));
        localPosition.y += uvChannels3.z * morph;
        const float coarseY = sqrt(saturate(1.0 - dot(uvChannels0.xy, uvChannels0.xy))) * sign(uvChannels3.w);
        localNormal = lerp(localNormal, float3(uvChannels0.x, coarseY, uvChannels0.y), morph);
    }
    if (dot(localNormal, localNormal) > 0.000001)
        localNormal = normalize(localNormal);
    if (dot(localTangent, localTangent) > 0.000001)
        localTangent = normalize(localTangent);
    uint jointCount = (uint)objectData.skinParams.y;
    if (jointCount > 0)
    {
        uint paletteOffset = (uint)objectData.skinParams.x;
        SkinDeform(localPosition, localNormal, localTangent,
            joints0, weights0, joints1, weights1, sdefCenterAndMode,
            sdefRadius0, sdefRadius1, paletteOffset, jointCount);
        localNormal = normalize(localNormal);
        if (dot(localTangent, localTangent) > 0.0001)
            localTangent = normalize(localTangent);
    }
    // Resolve world space first, then use the shared view-projection matrix.
    // Adjacent terrain patches can own different transforms while still
    // producing bit-identical clip positions along their common border.
    float4 worldPosition = mul(objectData.world, localPosition);
    // Instanced LOD bands choose a band per placement (see ApplyGeometryFade):
    // every vertex of a placement carries the distance to its origin, so the
    // interpolated value is constant across it. With screen coverage
    // (geometryFade.w 5) a placement scaled by s covers s times the pixels,
    // so its distance counts as distance / s; InstanceCull.hlsl (bit 32)
    // divides the same way.
    if ((draw.drawFlags & 0x20000000u) != 0u && objectData.geometryFade.w >= 4.0)
    {
        const float3 placementRoot = mul(objectData.world, float4(grassRoot, 1.0)).xyz;
        oInstanceLodDistance = length(placementRoot - objectData.viewPositionAlphaCutoff.xyz);
        // Each placement switches at its own distance, up to InstanceLodJitter
        // either side of the layer's (a hash of where it stands), so a
        // forest's switches scatter through it instead of sweeping it as one
        // front the eye follows (user, 2026-11-27). InstanceCull.hlsl and
        // SceneRendering widen their tile tests by the same share.
        oInstanceLodDistance *= 1.0 + InstanceLodJitter * (InstanceLodJitterHash(placementRoot) * 2.0 - 1.0);
        // 5 and 7 are the screen-coverage variants of 4 (instanced bands)
        // and 6 (ground cover with a detail level per placement).
        if ((objectData.geometryFade.w >= 4.5 && objectData.geometryFade.w < 5.5) ||
            objectData.geometryFade.w >= 6.5)
            oInstanceLodDistance /= clamp(length(grassScaleRow), 0.25, 4.0);
        if (objectData.skinParams.w < 0.0)
            oInstanceLodDistance = ReviewLodDistance(-objectData.skinParams.w - 1.0,
                objectData.geometryFade.y, objectData.geometryFade.z);
    }
    // Near/far cell handover (Rendering/CellHandover.h): this placement's
    // cell's progress, packed into the LOD distance (ReadInstanceLodDistance).
    [branch] if ((draw.drawFlags & 0x20000000u) != 0u && objectData.viewTextureParams.w != 0.0 &&
        objectData.shadowCasterFade.z < 0.5)
    {
        const float3 root = mul(objectData.world, float4(grassRoot, 1.0)).xyz;
        const bool nearRole = objectData.viewTextureParams.w > 0.0;
        const float progress = HandoverProgress(objectData, root, nearRole ? 1.0 : 0.0);
        [branch] if (nearRole ? progress < 0.999 : progress > 0.001)
        {
            const float distance = oInstanceLodDistance >= 0.0 ? oInstanceLodDistance
                : length(root - objectData.viewPositionAlphaCutoff.xyz);
            oInstanceLodDistance = min(distance, 4095.0) + HandoverPackStep * (1.0 + round(progress * 62.0));
        }
    }
    // Detail view occlusion debug: -2 marks a placement the cull would hide.
    [branch] if (objectData.morphParams.z < -50.0 && ResolveOcclusionMark(instanceId))
        oInstanceLodDistance = -2.0;
    // Instanced ground cover fades out per placement (Mesh::placementFadeStart
    // /End): each plant shrinks toward its root along its own up axis (right
    // on slopes) and narrows a little, so the range edge has no tile squares
    // and no dither. A per-placement offset spreads the edge so it never
    // forms a ring; it only brings the fade forward, so every placement is
    // gone by the end distance.
    //
    // Distance thinning (Mesh::placementThin*): past placementThin.x the
    // share of plants kept falls toward placementThin.z by placementThin.y.
    // Each plant has a fixed random rank and shrinks away as the share drops
    // past it (no popping); survivors widen by 1 / sqrt(share) so the cover
    // stays as dense on screen while far fewer plants are drawn.
    float placementScale = 1.0;
    float placementWiden = 1.0;
    // Shrubs and bushes (placementReach bit 10) dissolve in at the range edge
    // at their full size instead of rising out of the ground: their range fade
    // goes to the pixel shader (uvChannels4.w, g_placementOpacity), which
    // clips it with the screen dither. Grass keeps the shrink.
    float placementOpacity = 1.0;
    const bool placementDissolve = (draw.drawFlags & 0x20000000u) != 0u && (draw.placementReach & 1024u) != 0u;
    const bool placementFadeOn = objectData.placementFade.y > objectData.placementFade.x;
    // start > end runs the thinning backwards: a fade-in (far grass ring).
    const bool placementThinOn = objectData.placementThin.z < 1.0 &&
        objectData.placementThin.y != objectData.placementThin.x;
    [branch] if ((draw.drawFlags & 0x20000000u) != 0u && (placementFadeOn || placementThinOn))
    {
        const float3 root = mul(objectData.world, float4(grassRoot, 1.0)).xyz;
        // Fine grass ends sooner than the shrubs of the same tile: measuring
        // its distance longer by 1 / reach is the same as scaling every fade
        // and thinning distance by reach. InstanceCull.hlsl scales to match.
        const float cameraDistance = length(root - objectData.viewPositionAlphaCutoff.xyz) *
            ((draw.placementReach & 1023u) != 0u ? 1024.0 / (float)(draw.placementReach & 1023u) : 1.0);
        if (placementFadeOn)
        {
            const float band = objectData.placementFade.y - objectData.placementFade.x;
            const uint hash = GrassWindHash(int2(floor(root.xz * 16.0)), 0x68e31da4u);
            const float advance = (float)(hash & 1023u) / 1023.0 * 0.35 * band;
            placementScale = 1.0 - smoothstep(objectData.placementFade.x, objectData.placementFade.y,
                cameraDistance + advance);
            if (placementDissolve) { placementOpacity = placementScale; placementScale = 1.0; }
        }
        // Bit 10: the range is not thinned (shrubs, bushes).
        if (placementThinOn && (draw.placementReach & 1024u) == 0u)
        {
            const float share = lerp(1.0, saturate(objectData.placementThin.z), smoothstep(
                objectData.placementThin.x, objectData.placementThin.y, cameraDistance));
            const uint rankHash = GrassWindHash(int2(floor(root.xz * 16.0)), 0x1b873593u);
            const float rank = (float)(rankHash & 4095u) / 4095.0;
            placementScale *= saturate((share - rank) / 0.06);
            placementWiden = objectData.placementThin.w > 0.5 ? 1.0 : rsqrt(max(share, 0.05));
        }
        const float3 placementUp = normalize(mul((float3x3)objectData.world, grassUp));
        const float3 offset = worldPosition.xyz - root;
        const float rise = dot(offset, placementUp);
        const float lateral = placementScale > 0.0 ? lerp(0.5, 1.0, placementScale) * placementWiden : 0.0;
        worldPosition.xyz = root + placementUp * (rise * placementScale) +
            (offset - placementUp * rise) * lateral;
    }
    float3 worldNormal = normalize(mul((float3x3)objectData.world, localNormal));
    float3 worldTangent = mul((float3x3)objectData.world, localTangent);
    float3 worldUp = mul((float3x3)objectData.world, grassUp);
    float upLength = max(length(worldUp), 0.0001);
    // Hemi-octahedral impostor (tools/bake_octahedral_impostors.py): N x N
    // views of the tree over the upper hemisphere, view (i, j) from the
    // direction that decodes from (i, j) / (N - 1). The mesh is three quads;
    // each takes one of the three views around the direction to the camera (or
    // the light, for shadows), lies in that view's image plane through the
    // crown centre, and draws the screen pixels of its weight's dither
    // interval, so the three views blend without overlapping. The view's
    // camera basis becomes the quad's tangent frame, so the baked normals
    // light as the tree's own. Drawn only far out (TerrainManager::
    // farImpostorDistance), where the change of view as the camera moves is
    // under a pixel or two.
    float billboardFade = 1.0;
    float billboardStart = 0.0;
    [branch] if (IsImpostorFlags((uint)objectData.materialParams.w) && fullUv3.x > 0.5)
    {
        const float3 axis = worldUp / upLength;
        const bool shadowView = objectData.shadowCasterFade.z > 0.5;
        const float gridSize = fullUv3.x;
        const uint quad = (uint)(fullUv3.y + 0.5);
        const float3 center = mul(objectData.world, float4(octahedralCenter, 1.0)).xyz;
        const float3 worldAxisX = mul((float3x3)objectData.world, instanceAxisX);
        const float radius = uvChannels2.w * length(worldAxisX);
        const float3 objectX = normalize(worldAxisX);
        const float3 objectZ = normalize(cross(objectX, axis));
        // Shadow views: the light axis (light-space depth is
        // dot(viewProjection[2], p)); either sign is the same line, take the
        // upper one.
        float3 toView = shadowView
            ? -objectData.viewProjection[2].xyz
            : objectData.viewPositionAlphaCutoff.xyz - center;
        if (shadowView && dot(toView, axis) < 0.0)
            toView = -toView;
        // Capture layout (uvChannels3.z, Impostor::layout): 0 hemisphere
        // (octahedral over the upper half), 1 full sphere (octahedral, all
        // directions), 2 ring (gridSize views round the vertical axis, level),
        // 3 billboard (one view turned to face the camera round the axis).
        // Cross planes (4) are static quads and never reach this branch.
        const uint captureLayout = (uint)(fullUv3.z + 0.5);
        float3 local = float3(dot(toView, objectX), dot(toView, axis), dot(toView, objectZ));
        if (captureLayout != 1u) local.y = max(local.y, 0.0);
        local /= max(abs(local.x) + abs(local.y) + abs(local.z), 1.0e-6);
        float atlasCells = gridSize;
        float2 cells[3];
        float weights[3];
        [branch] if (captureLayout <= 1u)
        {
            float2 encoded;
            if (captureLayout == 0u)
                encoded = float2(local.x + local.z, local.x - local.z) * 0.5 + 0.5;
            else
            {
                float2 folded = local.xz;
                if (local.y < 0.0)
                    folded = (1.0 - abs(folded.yx)) * float2(folded.x >= 0.0 ? 1.0 : -1.0,
                        folded.y >= 0.0 ? 1.0 : -1.0);
                encoded = folded * 0.5 + 0.5;
            }
            const float2 grid = saturate(encoded) * (gridSize - 1.0);
            const float2 base = clamp(floor(grid), 0.0, gridSize - 2.0);
            const float2 f = saturate(grid - base);
            if (f.x + f.y < 1.0)
            {
                cells[0] = base; cells[1] = base + float2(1, 0); cells[2] = base + float2(0, 1);
                weights[0] = 1.0 - f.x - f.y; weights[1] = f.x; weights[2] = f.y;
            }
            else
            {
                cells[0] = base + float2(1, 1); cells[1] = base + float2(1, 0); cells[2] = base + float2(0, 1);
                weights[0] = f.x + f.y - 1.0; weights[1] = 1.0 - f.y; weights[2] = 1.0 - f.x;
            }
        }
        else if (captureLayout == 2u)
        {
            // Views k = 0..N-1 at azimuth 2 pi k / N, laid out row by row in a
            // ceil(sqrt N) square atlas; the two either side blend.
            atlasCells = ceil(sqrt(gridSize) - 1.0e-4);
            const float around = frac(atan2(local.z, local.x) * 0.15915494 + 1.0) * gridSize;
            const float first = min(floor(around), gridSize - 1.0);
            const float second = first + 1.0 >= gridSize ? 0.0 : first + 1.0;
            cells[0] = float2(fmod(first, atlasCells), floor(first / atlasCells));
            cells[1] = float2(fmod(second, atlasCells), floor(second / atlasCells));
            cells[2] = cells[0];
            weights[1] = saturate(around - first);
            weights[0] = 1.0 - weights[1];
            weights[2] = 0.0;
        }
        else
        {
            atlasCells = 1.0;
            cells[0] = 0.0; cells[1] = 0.0; cells[2] = 0.0;
            weights[0] = 1.0; weights[1] = 0.0; weights[2] = 0.0;
        }
        // Sharpened (weights^4, renormalized): the nearest view draws the
        // whole tree most of the time and the dither only runs near the
        // boundaries between views. Views under 5 % are dropped, and past
        // 600 m only the nearest view draws: a zero-weight quad collapses to
        // the centre and is not rasterized.
        // Renormalized before the 5 % cut: the powers of three weights near a
        // third each are all under 5 % (0.47^4 = 0.049), and cutting first
        // dropped every view there, so the impostor vanished for those
        // camera directions (2026-12-09).
        [unroll] for (uint k = 0u; k < 3u; ++k)
            weights[k] = pow(saturate(weights[k]), 4.0);
        const float powerSum = max(weights[0] + weights[1] + weights[2], 1.0e-6);
        [unroll] for (uint q = 0u; q < 3u; ++q)
            weights[q] /= powerSum;
        const bool singleView = length(objectData.viewPositionAlphaCutoff.xyz - center) > 600.0;
        const uint nearest = weights[0] >= weights[1] && weights[0] >= weights[2] ? 0u
            : (weights[1] >= weights[2] ? 1u : 2u);
        [unroll] for (uint d = 0u; d < 3u; ++d)
            weights[d] = singleView ? (d == nearest ? 1.0 : 0.0) : (weights[d] < 0.05 ? 0.0 : weights[d]);
        const float weightSum = max(weights[0] + weights[1] + weights[2], 1.0e-6);
        [unroll] for (uint m = 0u; m < 3u; ++m)
            weights[m] /= weightSum;
        const float2 cell = quad == 0u ? cells[0] : (quad == 1u ? cells[1] : cells[2]);
        const float weight = quad == 0u ? weights[0] : (quad == 1u ? weights[1] : weights[2]);
        const float start = quad == 0u ? 0.0 : (quad == 1u ? weights[0] : weights[0] + weights[1]);
        // The view's direction and camera basis (as the baker's view_basis).
        float3 viewLocal;
        if (captureLayout == 0u)
        {
            const float2 centered = cell / (gridSize - 1.0) - 0.5;
            const float px = centered.x + centered.y, pz = centered.x - centered.y;
            viewLocal = normalize(float3(px, max(1.0 - abs(px) - abs(pz), 0.0), pz));
        }
        else if (captureLayout == 1u)
        {
            float2 p = cell / (gridSize - 1.0) * 2.0 - 1.0;
            const float height = 1.0 - abs(p.x) - abs(p.y);
            if (height < 0.0)
                p = (1.0 - abs(p.yx)) * float2(p.x >= 0.0 ? 1.0 : -1.0, p.y >= 0.0 ? 1.0 : -1.0);
            viewLocal = normalize(float3(p.x, height, p.y));
        }
        else if (captureLayout == 2u)
        {
            const float angle = (cell.y * atlasCells + cell.x) / gridSize * 6.2831853;
            viewLocal = float3(cos(angle), 0.0, sin(angle));
        }
        else
            viewLocal = dot(local.xz, local.xz) > 1.0e-8 ? normalize(float3(local.x, 0.0, local.z))
                : float3(0.0, 0.0, 1.0);
        const float3 forward = normalize(objectX * viewLocal.x + axis * viewLocal.y +
            objectZ * viewLocal.z);
        const float3 referenceUp = abs(viewLocal.y) > 0.999 ? -objectZ : axis;
        const float3 right = normalize(cross(referenceUp, forward));
        const float3 up = cross(forward, right);
        const float2 corner = localUv.xy; // 0..1, v down
        worldPosition.xyz = weight > 0.0 ? center + (right * (corner.x * 2.0 - 1.0) +
            up * (1.0 - corner.y * 2.0)) * radius : center;
        localUv.xy = (cell + corner) / atlasCells;
        worldNormal = forward;
        worldTangent = right;
        // Interval mode for ApplyGeometryFade: w = 3 + end, z = start.
        billboardFade = 3.0 + start + weight;
        billboardStart = start;
    }
#ifdef GRASS_CAPSULE_INTERACTION
    float3 restWorldPosition = worldPosition.xyz;
    float3 restWorldNormal = worldNormal;
    float3 restWorldTangent = worldTangent;
#endif
    // Wind must not deform shadow casters; otherwise shadow maps redraw for
    // every shader-driven vertex change while the mesh is still static in the
    // light pass.
    // grassAnimation.y: 1 grass bend, 2 tree wind (Mesh::foliageWindTree).
    const bool useTreeWind = objectData.grassAnimation.y > 1.5 &&
        objectData.shadowCasterFade.z <= 0.5;
    const bool useGrassWind = objectData.grassAnimation.y > 0.5 && !useTreeWind &&
        objectData.shadowCasterFade.z <= 0.5;
    float windHeight = max(0.0, pos.y) * upLength * placementScale;
#ifdef GRASS_SURFACE_SHADING
    // Instanced meadow meshes carry a wind response in vertex alpha: 1 for
    // grass blades (the default), lower for woody shrubs, which then sway
    // and give way underfoot as if they were shorter.
    if ((draw.drawFlags & 0x20000000u) != 0u)
        windHeight *= saturate(color.a);
#endif
    // Tree wind moves what is rasterized, but shading keeps the rest position:
    // shadow casters stay static, and a swaying leaf or trunk compared
    // against its own unmoved caster shadows itself in diagonal acne bands.
    float3 shadingPosition = 0.0;
    bool shadeAtRest = false;
    // All vertex wind fades out from WindFadeStart to WindFadeEnd from the
    // camera: farther off the sway is under a pixel, and TAA (which follows
    // only the camera's motion) cannot settle moving edges, so swaying
    // distant foliage edges crawled (2026-11-29). The ground's wind sheen
    // (GrassGroundWind) still shows gusts out there.
    static const float WindFadeStart = 60.0, WindFadeEnd = 100.0;
    [branch] if (useTreeWind)
    {
        shadingPosition = worldPosition.xyz;
        shadeAtRest = true;
        // Far crowns are too small to show it and skip the work. Cooked leaf
        // meshes carry their canopy shell in uv1.
        const float3 treeRoot = mul(objectData.world, float4(grassRoot, 1)).xyz;
        const float fade = 1.0 - smoothstep(WindFadeStart, WindFadeEnd,
            distance(treeRoot, objectData.viewPositionAlphaCutoff.xyz));
        const float leafShell = uv1.y > 3.5 ? saturate(uv1.x) : 0.0;
        if (fade > 0.0)
            ApplyTreeWind(objectData.grassAnimation.x, objectData.grassAnimation.z * fade,
                treeRoot, worldUp / upLength, leafShell, worldPosition.xyz, worldNormal);
    }
    if (useGrassWind)
    {
        const float3 windRoot = mul(objectData.world, float4(grassRoot, 1)).xyz;
        const float windDistance = distance(windRoot, objectData.viewPositionAlphaCutoff.xyz);
        const float fade = 1.0 - smoothstep(WindFadeStart, WindFadeEnd, windDistance);
        if (fade > 0.0)
            ApplyGrassWind(objectData.grassAnimation.x, objectData.grassAnimation.z * fade,
                windRoot, worldUp / upLength,
                windHeight, GrassBladePhase(pos),
                worldPosition.xyz, worldNormal, worldTangent,
                GrassWindBladeDetail(windDistance));
    }
#ifdef GRASS_CAPSULE_INTERACTION
    if (objectData.shadowCasterFade.z <= 0.5)
        ApplyGrassFootBend(objectData.grassCapsules, (uint)objectData.grassAnimation.w,
            mul(objectData.world, float4(grassRoot, 1)).xyz, worldUp / upLength,
            windHeight, restWorldPosition, restWorldNormal, restWorldTangent,
            worldPosition.xyz, worldNormal, worldTangent);
#endif
#ifdef GRASS_SURFACE_SHADING
    // Grass minimum width (RenderingEffects): a blade thinner than
    // placementFade.z pixels widens across itself (its UV u axis, the vertex
    // tangent) until it is that wide, so distant blades stay solid strokes
    // instead of breaking into sparkling dots. Centre-line vertices (u = 0.5:
    // midribs, tips) stay put. Blade widths are not stored per vertex; 1.2 cm
    // (scaled with the placement) is the generators' typical blade width.
    [branch] if ((draw.drawFlags & 0x20000000u) != 0u && objectData.placementFade.z > 0.0 &&
        objectData.shadowCasterFade.z <= 0.5)
    {
        const float tangentLength = length(worldTangent);
        if (tangentLength > 1e-5)
        {
            const float depth = distance(worldPosition.xyz, objectData.viewPositionAlphaCutoff.xyz);
            const float minimumWidth = objectData.placementFade.z * objectData.placementFade.w * depth;
            const float bladeWidth = 0.012 * clamp(length(grassScaleRow), 0.25, 4.0);
            // Plants shrinking at the range edge (placementScale) thin out too.
            const float extra = max(0.0, minimumWidth - bladeWidth) * placementScale;
            worldPosition.xyz += worldTangent / tangentLength * ((saturate(uv.x) - 0.5) * extra);
        }
    }
#endif
    oPos = mul(objectData.viewProjection, worldPosition);
    // Portal apertures are stencil masks rather than visible surfaces. Keep a
    // mask in front of the near plane rasterizable while the camera approaches
    // it, otherwise the connected view abruptly disappears before crossing.
    if ((draw.drawFlags & 0x40000000u) != 0u && oPos.w > 0.0)
        oPos.z = min(oPos.z, oPos.w); // reverse-Z: the near plane is z = w
    // Portal depth reset draws reuse the procedural aperture geometry but
    // place it at the far plane, clearing local-scene depth only inside the
    // aperture's stencil mask before the connected view is rendered.
    if ((draw.drawFlags & 0x80000000u) != 0u)
        oPos.z = 0.0; // reverse-Z far plane
    oWorldPos = shadeAtRest ? shadingPosition : worldPosition.xyz;
    oNormal = worldNormal;
    oUv = objectData.spriteUvRect.xy + localUv.xy * objectData.spriteUvRect.zw;
    oUv1 = localUv.zw;
    oUvChannels0 = float4(localUv.xy, fullUv0.zw);
    oUvChannels1 = float4(localUv.zw, fullUv1.zw);
    oUvChannels2 = fullUv2;
    oUvChannels3 = fullUv3;
    oUvChannels4 = fullUv4;
    oColor = color;
    if (facadeMapped)
    {
        oUv = facadeUv;
        oUvChannels0.xy = facadeUv;
        oColor.rgb *= facadeTint;
    }
    // Impostor views carry their dither interval in the spare z, w of UV
    // set 4 (their materials never sample that set).
    if (IsImpostorFlags((uint)objectData.materialParams.w))
    {
        oUvChannels4.z = billboardStart;
        oUvChannels4.w = billboardFade;
    }
    // Shrubs and bushes: their range-edge opacity (see placementDissolve).
    // Ground-cover materials never sample UV set 4.
    else if (placementDissolve)
        oUvChannels4.w = placementOpacity;
#ifdef GRASS_SURFACE_SHADING
    if ((draw.drawFlags & 0x20000000u) != 0u)
    {
        oColor.rgb = GrassColorVariation(oColor.rgb,
            mul(objectData.world, float4(grassRoot, 1)).xyz);
        oColor.a = 1.0; // the wind response above, not coverage
    }
#endif
    // Distant tiles are lit here only when the pixel shader has neither the
    // long-range shadow map nor the macro color map to light them with.
    if (((uint)objectData.materialParams.w & 16384u) != 0u &&
        objectData.terrainSunShadow.z <= 0.0 && objectData.terrainMacroParams.z <= 0.5)
    {
        float sunFacing = saturate(dot(oNormal,
            objectData.bakedLightDirection.xyz));
        const float3 sunLight = objectData.bakedDirectional.rgb *
            (sunFacing * 0.31830988618);
        const float3 light = TerrainSkyAmbient(objectData, oNormal) + sunLight;
        oColor.rgb *= light;
        // Alpha carries the sun's share of the light (distant tiles are
        // opaque), so the pixel shader can remove it where shadowed.
        const float3 luma = float3(0.2126, 0.7152, 0.0722);
        oColor.a = saturate(dot(sunLight, luma) / max(dot(light, luma), 1.0e-4));
    }
    if (objectData.morphParams.z > 0.0)
    {
        uint selectedJoint = (uint)objectData.morphParams.z - 1u;
        float weight = 0.0;
        [unroll] for (uint influence = 0; influence < 4; ++influence)
        {
            if ((uint)joints0[influence] == selectedJoint)
                weight += weights0[influence];
            if ((uint)joints1[influence] == selectedJoint)
                weight += weights1[influence];
        }
        weight = saturate(weight);
        float3 heat = weight < 0.3333
            ? lerp(float3(0.70, 0.70, 0.70), float3(0.13, 0.45, 1.0),
                weight * 3.0)
            : (weight < 0.6667
                ? lerp(float3(0.13, 0.45, 1.0), float3(1.0, 0.92, 0.12),
                    (weight - 0.3333) * 3.0)
                : lerp(float3(1.0, 0.92, 0.12), float3(1.0, 0.12, 0.08),
                    (weight - 0.6667) * 3.0));
        oColor = float4(heat, 1.0);
    }
    // Box facades: the bitangent runs down the image (increasing v), down the wall.
    oTangent = float4(normalize(worldTangent), facadeMapped ? -1.0 : tangent.w);
}

// Lean static input (Model::SurfaceVertex, 72 bytes; Mesh::CreateBuffer
// uploads it for meshes whose skin, SDEF and extra UV channels are all zero):
// VSMain with those inputs zero, so the result is identical. Shaders that
// rename VSMain (GrassBlades.hlsl) define their own.
#ifndef VSMain
void VSSurfaceMain(
    float3 pos : POSITION,
    float3 normal : NORMAL,
    float2 uv : TEXCOORD,
    float4 tangent : TANGENT,
    float2 uv1 : TEXCOORD1,
    float4 color : COLOR,
    uint vertexId : SV_VertexID,
    uint instanceId : SV_InstanceID,
    out float4 oPos : SV_POSITION,
    out float3 oWorldPos : TEXCOORD2,
    out float3 oNormal : NORMAL,
    out float2 oUv : TEXCOORD,
    out float2 oUv1 : TEXCOORD1,
    out float4 oColor : COLOR,
    out float4 oTangent : TANGENT,
    out float4 oUvChannels0 : TEXCOORD3,
    out float4 oUvChannels1 : TEXCOORD4,
    out float4 oUvChannels2 : TEXCOORD5,
    out float4 oUvChannels3 : TEXCOORD6,
    out float4 oUvChannels4 : TEXCOORD7,
    out nointerpolation uint oObjectIndex : TEXCOORD11,
    out float oInstanceLodDistance : TEXCOORD12,
    out nointerpolation uint oPlacement : TEXCOORD13)
{
    const float4 none = 0.0;
    VSMain(pos, normal, uv, tangent, uv1, color, none, none, none, none,
        float4(uv, 0.0, 0.0), float4(uv1, 0.0, 0.0), none, none, none, none, none, none,
        vertexId, instanceId, oPos, oWorldPos, oNormal, oUv, oUv1, oColor, oTangent,
        oUvChannels0, oUvChannels1, oUvChannels2, oUvChannels3, oUvChannels4,
        oObjectIndex, oInstanceLodDistance, oPlacement);
}
#endif

// Compact indexed terrain input. Terrain has no skin, morph target, secondary
// UV, or authored tangent stream. Its UVs are planar X/Z coordinates, so
// reconstruct a tangent aligned with +X and project it onto the surface.
void VSTerrainMain(
    uint instanceId : SV_InstanceID,
    float3 pos : POSITION,
    float3 normal : NORMAL,
    float2 uv : TEXCOORD,
    float4 color : COLOR,
    out float4 oPos : SV_POSITION,
    out float3 oWorldPos : TEXCOORD2,
    out float3 oNormal : NORMAL,
    out float2 oUv : TEXCOORD,
    out float2 oUv1 : TEXCOORD1,
    out float4 oColor : COLOR,
    out float4 oTangent : TANGENT,
    out float4 oUvChannels0 : TEXCOORD3,
    out float4 oUvChannels1 : TEXCOORD4,
    out float4 oUvChannels2 : TEXCOORD5,
    out float4 oUvChannels3 : TEXCOORD6,
    out float4 oUvChannels4 : TEXCOORD7,
    out nointerpolation uint oObjectIndex : TEXCOORD11,
    out float oInstanceLodDistance : TEXCOORD12)
{
    oObjectIndex = ResolveObjectIndex(instanceId);
    ObjectData objectData = objects[oObjectIndex];
    oInstanceLodDistance = -1.0;
    const float3 localNormal = normalize(normal);
    float3 localTangent = float3(1.0, 0.0, 0.0) -
        localNormal * localNormal.x;
    if (dot(localTangent, localTangent) < 0.000001)
    {
        localTangent = float3(0.0, 0.0, 1.0) -
            localNormal * localNormal.z;
    }
    localTangent = normalize(localTangent);
    float3 morphed = pos;
    // Distant tiles' per-vertex morph (TerrainManagerFarVolume, todo.md
    // "Unified terrain LOD" Phase 3): uv = (metres to the parent's surface,
    // -switch distance, the morph distance / 0.88). At and past the morph
    // distance the vertex lies on the parent's surface, so a split or merge
    // swaps identical shapes. The near leaves' curve (VSMain geomorph), so a
    // vertex a near leaf and a distant tile share moves alike: no crack.
    [branch] if ((((uint)objectData.materialParams.w) & 16384u) != 0u && uv.y < 0.0)
    {
        const float3 placed = mul(objectData.world, float4(pos, 1.0)).xyz;
        const float switchDistance = -uv.y;
        morphed.y += uv.x * smoothstep(switchDistance * 0.6, switchDistance * 0.88,
            length(placed - objectData.viewPositionAlphaCutoff.xyz));
    }
    const float4 worldPosition = mul(objectData.world, float4(morphed, 1.0));
    oPos = mul(objectData.viewProjection, worldPosition);
    if ((draw.drawFlags & 0x40000000u) != 0u && oPos.w > 0.0)
        oPos.z = min(oPos.z, oPos.w); // reverse-Z: the near plane is z = w
    if ((draw.drawFlags & 0x80000000u) != 0u)
        oPos.z = 0.0; // reverse-Z far plane
    oWorldPos = worldPosition.xyz;
    oNormal = normalize(mul((float3x3)objectData.world, localNormal));
    oUv = objectData.spriteUvRect.xy + uv * objectData.spriteUvRect.zw;
    oUv1 = uv;
    oUvChannels0 = float4(uv, 0.0, 0.0);
    oUvChannels1 = float4(uv, 0.0, 0.0);
    oUvChannels2 = 0.0;
    oUvChannels3 = 0.0;
    oUvChannels4 = 0.0;
    oColor = color;
    // cross(+Y, +X) points toward -Z, while terrain V increases toward +Z.
    oTangent = float4(normalize(mul((float3x3)objectData.world,
        localTangent)), -1.0);
}
