# Impostors: how they work in this engine

Written 2026-12-09 from the code: `tools/bake_octahedral_impostors.py`,
`Engine/Core/Shaders/Object/ObjectVertex.hlsli` and the other `Object*.hlsli` parts named below. What impostors
mean for gameplay visibility, and the planned building stand-ins, are in
[standin_visibility_research.md](standin_visibility_research.md).

An **impostor** replaces a 3D object with pictures of it, taken ahead of time from many directions, shown on a few
flat quads. Far away, a picture of a tree looks the same as the tree but costs almost nothing. A broadleaf LOD0 is
about 10,800 triangles, plus heavy overdraw from layered alpha leaves. Its impostor is **6 triangles**: three
quads.

## Contents

1. [The family of techniques](#1-the-family-of-techniques)
2. [Octahedral mapping: directions as a grid](#2-octahedral-mapping-directions-as-a-grid)
3. [Baking: what each view stores](#3-baking-what-each-view-stores)
4. [Drawing: the vertex and pixel shaders](#4-drawing-the-vertex-and-pixel-shaders)
5. [Switching from the real tree](#5-switching-from-the-real-tree)
6. [Limits and better techniques](#6-limits-and-better-techniques)
7. [Files and settings](#7-files-and-settings)

---

## 1. The family of techniques

Simplest first:

| Kind | What it is | Weakness |
|---|---|---|
| **Billboard** | One picture on a quad that turns to face the camera | Every angle shows the same picture: the tree looks the same from the side and from above |
| **Cross billboard** | 2-3 fixed quads crossed in an X or asterisk | Visibly flat from some angles; no turning |
| **Multi-view impostor** | Many pictures from different directions; the one nearest the camera's direction is shown | Visible jumps when the camera moves between directions |
| **Octahedral impostor** (this engine) | Many views spread evenly over a sphere or hemisphere in one square texture; the 3 nearest are blended | Flat depth; view jumps where blending is reduced |
| **Depth / parallax impostor** | Adds a depth image; the shader offsets each pixel's depth, or ray-marches the depth, to fake real 3D | More texture and shader cost |
| **Proxy mesh / HLOD** | Not a picture: a merged, simplified mesh with baked textures | More triangles; better for big, solid objects such as buildings |

---

## 2. Octahedral mapping: directions as a grid

The core trick is storing "a picture from every direction" in one square texture.

Picture an **octahedron** (two square pyramids base to base) around the tree. Any viewing direction points at one
spot on its surface. Unfold the octahedron flat and you get a square, where each spot is a direction, spread fairly
evenly. This engine uses the **upper half only** (hemi-octahedral), because trees are never seen from underneath.

The encoding is in the bake script's `view_basis` and must match the shader exactly:

```
grid cell (i, j)  ->  u = i/(N-1) - 0.5,  v = j/(N-1) - 0.5
direction         ->  x = u + v,  z = u - v,  y = 1 - |x| - |z|
```

- The centre of the square is straight down from above.
- The square's border is the horizon, all the way round.
- The default **N = 8** gives 64 views. At 128 px each, the atlas is 1024 x 1024: one colour atlas (with alpha) and
  one normal atlas.

**How far apart the views are** (worked out from the encoding, not measured):
- Round the horizon: 28 border cells over 360 degrees, about **13 degrees** between views.
- Upward: the horizon row and the next row are about **30 degrees** apart in elevation.

Distant trees are almost always seen near the horizon, so most of the atlas (the views from above) is seldom used.
A layout that puts more views near the horizon would use the same texture better.

---

## 3. Baking: what each view stores

For each of the N x N directions, `bake()` in `tools/bake_octahedral_impostors.py`:

1. **Renders LOD0 from that direction** with an orthographic camera (no perspective), framed on a sphere round the
   tree (`radius`, plus 2 %). It renders at 2x resolution (`SUPERSAMPLE`) and downsamples, for smooth edges.
2. **Keeps four things per pixel:**
   - **colour** (the leaf and bark textures' own colour);
   - **alpha**: how much of the pixel the tree covers;
   - **normal**: the surface direction, for lighting;
   - **depth**: used only for the darkening in step 3. **It is not saved**, so impostors have flat depth (section 6).
3. **Fakes self-shadowing.** Pixels deep inside the crown and low down are darkened (`OCCLUSION_FLOOR` 0.15), and
   the darkening is multiplied into the colour. A near tree gets its dark interior from real sun shadows; the
   impostor has to bake it in.
4. **Rounds the normals** toward the crown's shape (55 % real normal, 45 % "points away from the crown centre").
   Otherwise thousands of tiny leaf normals average to noise and the crown lights flat.
5. **Stores the normals relative to the view.** Each view's normals are stored in that view's own frame (right, up,
   forward), so the shader can turn them back to world space for whichever view it draws.
6. **Matches the coverage.** A search finds the alpha cutoff at which the small atlas covers the same share of
   pixels as the full-resolution renders. Far trees then let through as much light and view as LOD0 does.
7. **Fills the empty space.** Colour is smeared outward into transparent areas (`push_pull_fill`), so blurred
   lower-resolution versions of the texture (mips) don't fade to black at the edges.
8. **Writes the outputs:** the textures (`<Tree>_Octa_Color.ktx2`, `<Tree>_Octa_Normal.ktx2`), a mesh of three
   quads, a material (`impostorBillboard: true`) and `Impostors/<Tree>.prefab`. An existing impostor material
   keeps its own settings; only its textures and cutoff are rewritten.

The colour texture is cooked with `--alpha-fill`: alpha stays each texel's covered share at every mip, which the
shader's randomised threshold needs (section 4).

---

## 4. Drawing: the vertex and pixel shaders

### Vertex shader (`ObjectVertex.hlsli`, the octahedral impostor branch)

1. **Direction to the camera, in the tree's own frame.** It uses the placement's X axis (`instanceAxisX`), so a tree
   rotated 40 degrees by its placement picks the view 40 degrees round. For **shadows** it uses the light's
   direction instead, so the shadow is cast from the view that faces the sun.
2. **Encode that direction** with the same octahedral formula to a point on the grid. The point lies between grid
   cells.
3. **Pick the three nearest views**: the corners of the grid triangle the point falls in. Their blend weights come
   from how close the point is to each corner.
4. **Sharpen the weights.** Each weight is raised to the 4th power, weights under 5 % are dropped, and **past
   600 m only the single nearest view draws.** Most of the time one view draws the whole tree. At 4 km, where
   impostors start, there is never any blending: crossing a view boundary swaps the picture at once. That is very
   small on screen at 1x zoom, but a scope magnifies it.
5. **Each of the three quads takes one view.** The shader rebuilds that view's camera frame, turns the quad to lie
   in that view's image plane through the crown centre, and points its corners at that view's cell in the atlas. A
   quad whose view has weight 0 is collapsed to a point and draws nothing.
6. **Blends with a dither, not transparency.** The weights split [0, 1) into three intervals (for example 0-0.7,
   0.7-0.95, 0.95-1). Each screen pixel has a fixed pseudo-random threshold, and a quad draws only the pixels whose
   threshold falls in its interval (`ObjectFades.hlsli`). Every pixel is drawn by exactly one view, fully opaque.
   That needs no sorting, works with the depth pre-pass, and temporal anti-aliasing (TAA) smooths the result into a
   blend. The interval travels to the pixel shader in the spare z, w of UV set 4.
7. **The view's frame becomes the quad's surface frame**, so the baked normals light as if they were the tree's own
   surface: sun direction, ambient light and translucency all respond.

### Pixel shader

- **Alpha uses a randomised threshold per pixel** (`ObjectMaterialSampling.hlsli`, and the same in
  `ObjectPrepass.hlsli`), the same as real leaves. With distance, smaller mips average alpha down. A fixed cutoff
  would then eat away the crown or fill its gaps. With a randomised threshold, a pixel 40 % covered survives 40 % of
  the time, so coverage stays right at every distance. A surviving pixel is then treated as fully solid.
- **Shadow lookups start 14 m toward the sun** (`ObjectVisibility.hlsli`). The camera-facing quads sit inside the
  tree's own shadow-casting quads (those face the light), so without the offset the tree would shadow itself black.
  Hills and other trees still shade it.

### How the shader recognises an impostor

The material sets flag 1024 together with the mask flag 32 (`IsImpostorFlags`: `(flags & 1056) == 1056`). Flag
1024 alone means `vertexAlphaMasksTextures` on opaque materials. The mesh carries the crown centre and radius in UV
set 2 and the grid size and quad index (0-2) in UV set 3. Its positions only set the bounds (a cube round the
crown); the vertex shader places the quads.

---

## 5. Switching from the real tree

- In the far blocks, a tree's last detail level is swapped for its impostor at the layer's `farImpostorDistance`
  (4 km by default), with a dithered crossfade at the switch (`InstallFarBlockPlacements` in
  `TerrainManagerFarObjects.cpp`).
- The impostor is a **separate prefab**, never a detail level of the tree's own prefab. Near and mid-range trees
  must never change picture as you walk round them; only very far trees, where a view jump is under a pixel or two
  at 1x zoom, use it.
- Each prefab has its own impostor (`<prefab folder>/Impostors/<Tree>.prefab`), so the variant is kept. Placement,
  yaw, scale and stretch are copied from the saved placement. Height is not: far placements are moved onto the far
  terrain (`SnapToFarSurface`).
- `IMPOSTOR_TINT` (0.92, written into the material's `baseColor`) is a hand-tuned brightness match to the level it
  replaces. It is needed because the baked darkening doesn't respond to the sun as real shadows do.
- A prefab without an impostor keeps its last level past the distance.

---

## 6. Limits and better techniques

| Limit | Cause | Better technique |
|---|---|---|
| Flat depth | Each pixel has its quad's depth (a plane through the crown centre) | **Depth atlas + per-pixel depth output** ("Pixel Depth Offset" in Unreal's Impostor Baker): correct intersections with the ground and with players, fog and received shadows. With reverse-Z, `SV_DepthLessEqual` keeps early depth rejection. |
| Swimming or ghosting between views | 13-30 degrees between views; three flat pictures of different angles blended | More views; **parallax-corrected blending**, which uses depth to shift each view before blending (Brucks's Fortnite write-up) |
| View jumps far away | A single view past 600 m | Keep a cheap two-view blend, or blend over time |
| Baked lighting | Darkening multiplied into the colour; the 0.92 tint | Store darkening and translucency separately and let the lighting use them |
| Static | No wind | Sway the whole quad gently with the crown-height wind |
| Few views near the horizon | Hemi-octahedral spacing | A horizon-weighted layout |
| Memory | Two 1024 x 1024 atlases per tree species, plus mips | Fewer views for small or uniform trees; 64 px views for saplings |
| Wrong for big solid things | One depth; openings would be painted on | **Proxy mesh / HLOD** with real holes (see the research doc, section 6) |

How these limits affect gameplay visibility (players hidden or revealed wrongly) is covered in
[standin_visibility_research.md](standin_visibility_research.md), sections 3-5.

---

## 7. Files and settings

| What | Where |
|---|---|
| Bake script | `tools/bake_octahedral_impostors.py` (`--prefab`, `--jobs`, `--all`, `--list`): every setting comes from the Impostor component (on a prefab's root, read from the file; or a scene object's, in the editor's job file). Prefab children are placed by their own transforms (position, rotation, scale composed as the engine does). No tree list, family paths or tint/occlusion constants in the script since 2026-12-09 |
| Editor tool | Tools > Bake impostors (`Engine/Editor/Tools/ImpostorBakeWindow.cpp`): lists the open scene's objects with an Impostor component (Bake on) and the prefabs its layers with far impostors place, each with its component's layout, views and size ("no Impostor component" when the root has none); about 40 s per tree at 8 x 8 x 128 px |
| Impostor component | `Engine/Core/Components/Mesh/Impostor.h`: on an object with a Mesh (native `.mesh`) and a Material. Bake settings: `views` (2-32 per side), `viewSize` (16-1024 px), `foliageShading` (tree occlusion and rounded normals; off for solid props), `name`, `outputFolder` (default `Assets/Models/Impostors`, writes `Meshes/`, `Materials/`, `Textures/<name>_Impostor*`). The editor passes each object's mesh, material (file, or the component's own values) and settings in a `--jobs` file. Once baked (and `show` on), `Mesh::PrepareAuthoredLods` installs the impostor as the next level after the Mesh's `lodMeshes` (LOD 1, or LOD 2 when both are used), drawn past that level's Mesh distance; `Material::GetLodMaterial` returns the impostor material for it. Checked 2026-12-09 (Vulkan, RTX 4090): a boulder at LOD 1 = 30 m drew its mesh at 14 m and its impostor at 60 m, same outline and tone |
| Capture layouts | `Impostor::layout` (`ImpostorLayout`; script `LAYOUTS`; the mesh's `uvChannels[3].z`, decoded in `ObjectVertex.hlsli`): hemisphere (views x views over the upper half, trees), sphere (views x views over all directions, full octahedral folded below the equator; ~1.5x the views per side for hemisphere sharpness), ring (N level views round the vertical axis in a ceil(sqrt N) atlas, the two either side blend), billboard (one side view turned to the camera round the axis), cross (2-3 fixed planes, front/side/top; drawn as placed, `uvChannels[3].x` 0). Inspector Preset picks common setups (hemisphere 4/8/12/16, sphere 8/12/16/32, ring 8/16/32, billboard, cross 2/3). Checked 2026-12-09 (Vulkan, RTX 4090): all five from the side, below and at an angle; from below only the sphere shows the underside |
| View weight fix | 2026-12-09: the three view weights were cut at 5 % after the 4th power but before renormalizing, so where all three were near a third (largest 0.47 -> 0.049) every view was dropped and the impostor vanished for that camera direction (trees too). Now renormalized before the cut |
| Outputs | The component's `outputFolder` (`Meshes/`, `Materials/`, `Textures/<name>_Impostor*`) and `prefabOutput` (the impostor prefab, default `<outputFolder>/Prefabs/<name>_Impostor.prefab`). The 23 woodland tree prefabs (Oaks, Conifers, Broadleaf) carry an Impostor on their root pointing at their existing files: `Models/Woodland/<Family>/` and `Prefabs/Woodland/<Family>/Impostors/<Tree>.prefab` (hemisphere 8 x 8, 128 px, foliage shading, tint 0.92, occlusion floor 0.15); `generate_conifers.py` writes it (`woodland_assets.impostor_component`). Previews in `.local/woodland-gen/octahedral` |
| Road kit items | `RoadKitDefinition::Item` `"impostor": {"prefab", "distance"}` (`RoadKit.cpp`): when the prefab's root Impostor is shown and baked (resolved as the kit loads), the item draws three levels for all its parts: each part's LOD 0 and 1, then the impostor in place of every part past `distance`. The setting's kit (`tools/apocalypse_road_kit.py`): every vehicle (40, `Assets/Apocalypse/Vehicles/Impostors/`) from max(220 m, 1.25 x LOD 1) and drawn to 1000 m (was 450 m, meshes only); street lights (to 1200 m) and traffic signals (to 1000 m, `Assets/Apocalypse/Street/Impostors/`). Props (2026-12-09): the 16 sidewalk rubbish props, hydrant and both road barriers (`Assets/Apocalypse/Props/Impostors/`), litter basket and the three signs (`Street/Impostors/`) at 64 px views, from max(50 m, 1.25 x LOD 1), drawn twice as far as before (`PROP_IMPOSTOR_FROM`, `PROP_IMPOSTOR_VIEW_SCALE`). Midtown loop A/B against the vehicles-only kit (Vulkan, RTX 4090, 1080p, 1800 frames, alternated twice, normal-view medians): frame 22.44/23.55 and 24.16/23.69 ms, GPU 13.40/13.55 and 13.88/13.79 ms: no change beyond the run-to-run noise. Solid hemisphere 8 x 8 x 128 px (`woodland_assets.solid_impostor_component`, written by `apocalypse_vehicle_models.py` and `apocalypse_street_models.py`); about 3.5 min a vehicle, `--all` finds them anywhere under Assets. Midtown loop A/B 2026-12-09 (Vulkan, RTX 4090, 1080p, 1800 frames, old kit / impostor kit alternated twice, normal-view medians): frame 23.15/23.81 and 24.85/24.87 ms (unchanged within the 1.5 ms drift between rounds), GPU 14.64 -> 13.85 and 14.20 -> 13.50 ms (-0.7 ms: impostors replace LOD 1 from 220 m), CPU prepare about the same; the loop stays simulation-limited. An avenue view 700 m long now shows the traffic past 450 m |
| Layer settings | `TerrainObjectLayer::farImpostors` and `farImpostorDistance` (also in the terrain manager's per-layer object settings) |
| Far-block switch | `TerrainManagerFarObjects.cpp`: `FarPlacements`, `FarImpostorAsset` (= `Impostor::PlacementImpostor`: the prefab root's Impostor, shown and baked; was the `<dir>/Impostors/<Tree>.prefab` path convention until 2026-12-09), `InstallFarBlockPlacements`. Checked 2026-12-09 (Vulkan, RTX 4090): landscape_demo Vista before/after the switch, far forests unchanged (mean diff 1.7/255; wind and a mid band only) |
| Vertex shader | `Engine/Core/Shaders/Object/ObjectVertex.hlsli` (`IsImpostorFlags`, the octahedral impostor branch) |
| Pixel shader | `ObjectMaterialSampling.hlsli`, `ObjectPrepass.hlsli` (coverage threshold), `ObjectFades.hlsli` (view intervals), `ObjectVisibility.hlsli` (shadow offset) |

Rebake after a tree's meshes, leaf textures or colour change. If the octahedral encoding changes, change the
script's `view_basis` and the shader's decode together.

## References

- Ryan Brucks, *Octahedral Impostors* (shaderbits, 2018; the Fortnite technique):
  https://shaderbits.com/blog/octahedral-impostors
- 80.lv, *Impostor Baker for UE4* (Pixel Depth Offset): https://80.lv/articles/impostor-baker-for-ue4/
- arycama, *Imposter Baking and Rendering* (parallax, 3-frame blend, depth offset):
  https://arycama.github.io/2024/10/05/Imposters.html
- NVIDIA, *GPU Gems 3*, ch. 21 True Impostors:
  https://developer.nvidia.com/gpugems/gpugems3/part-iv-image-effects/chapter-21-true-impostors
- Epic, World Partition HLOD:
  https://dev.epicgames.com/documentation/unreal-engine/world-partition---hierarchical-level-of-detail-in-unreal-engine
