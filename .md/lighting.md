# Lighting and realism plan

Open lighting work, in the order to build it, with what each feature plugs into. Shipped features and their
measurements are at the top; open items are checkboxes in `todo.md` under "Screen-space ray tracing and camera
effects". Every feature follows the editor-first rule (AGENTS.md): a scene setting, project setting
(Preferences > Rendering Effects switch and quality) or component property, saved and shown in the inspector,
off by default so existing scenes keep their look.

## Shipped (2026-12-14)

Details in `engine_notes.md` "Screen-space ray-traced contact shadows and camera effects".

| Feature | Where | GPU cost, grass_test 1080p, RTX A2000 Laptop, DX12 |
|---|---|---|
| Contact shadows (screen-space ray traced, sun) | AO compute pass `TraceContactShadow`, read by `ScreenContactShadow` in `EvaluateDirectionalShadow` | +0.55 ms (ray march +0.05 ms in the AO stage, the rest the lookup in surface shaders under grass overdraw) |
| Depth of field (thin lens, 48 samples) | `DepthOfFieldPS` after TAA, into the free TAA history image | +2.5 ms |
| Depth of field at half resolution, lens flare, lens dirt (2026-12-15) | `Dof*PS`, `LensFlarePS`, compose | section 9 (other scene) |
| Physical exposure, vignette, grain, chromatic aberration | `CameraEffectsSettings`, compose pass | not measured separately (compose ALU only) |

Vulkan, same scene and GPU: contact shadows +0.9 ms, depth of field +0.45 ms. DX11 renders both but the
capture tool records no DX11 GPU timings.

Building blocks the plan reuses:

- **AO pass** (`Shaders/AmbientOcclusion/AmbientOcclusion.hlsl`): full-resolution depth copy, camera header,
  half-resolution output with temporal history, read by `Object.hlsl` the next frame through structured slot 47.
  Contact shadows added a second plane; more planes (SSGI, specular occlusion) go the same way.
- **Post chain** per backend (`DX11PostProcess`, `DX12PostProcess`, `VulkanPostProcess`): full-screen passes
  that read scene colour and depth and write into the free TAA history image, copied back over the scene
  (`RenderSceneToHistory` on Vulkan). New post passes reuse that shape and need no new images.
- **TAA reprojection** (`PostProcessSettings::taaReprojection`): per-pixel motion for motion blur and for
  reprojecting last frame's colour.
- **Forward shading**: there is no G-buffer. Effects that need normals or roughness per pixel either run in
  `Object.hlsl` (reading a screen buffer from the previous frame, like AO) or rebuild normals from depth.

## Order

1. Screen-space reflections, with local reflection probes as their fallback (city: glass, wet roads, floors).
2. Screen-space indirect light (SSGI), in the AO pass.
3. Contact-hardening soft shadows (PCSS) and specular occlusion: quality of the lighting already there.
4. Local light shadows check, then area lights (night city, interiors).
5. Volumetric fog lit by local lights.
6. Motion blur.
7. Depth of field at half resolution; lens flare and bloom dirt. Done 2026-12-15.
8. Skin subsurface scattering (MMD characters).

Hardware ray tracing (ray queries against BLAS/TLAS, Vulkan/DX12 only) stays the long-term path for exact
reflections, shadows and GI; the screen-space features below are its fallback on DX11 and older GPUs, so they
are not wasted when it comes.

## 1. Screen-space reflections

**Status (2026-12-14): first version in** (engine_notes.md "Screen-space reflections"). Built differently from
the plan below: no new Object.hlsl binding; the scene colour is copied in the AO pass and packed into the AO
buffer at half resolution, and the trace marches that buffer's depth. Open: see todo.md.

Goal: glossy and wet surfaces reflect what is on screen (buildings in glass and puddles, the street in a shop
floor), falling back to reflection probes and then the sky/HDRI.

Approach: the surface shader traces in screen space against last frame's depth (the AO depth copy) and samples
last frame's resolved colour at the hit, reprojected through the camera stored in the AO header (as
`ScreenAmbientOcclusion` does). Tracing in `Object.hlsl` keeps the material's roughness and normal without a
G-buffer. Rough surfaces fade to the probe/environment result; a hierarchical trace on the existing depth
pyramid (`Shaders/DepthPyramid`) keeps steps low.

- New binding: last frame's resolved HDR colour (the TAA history after resolve) for `Object.hlsl` on all three
  backends, next to slot 47. This is the main plumbing cost.
- Settings: scene `screenSpaceReflections` (enabled, max roughness, max distance, steps, thickness, intensity);
  material can opt out; project switch and step scale.
- Watch: transparent/glass surfaces (`glassFresnel` in `ObjectSurface.hlsli`), edges where rays leave the
  screen (fade), TAA ghosting on moving reflections.
- Check: road_test "City street view" (glass towers, wet-road material if one exists), A/B and GPU cost.

## 2. Local reflection probes

**Status: first version in (2026-12-15).**

Goal: interiors and streets reflect their surroundings instead of the sky; SSR's fallback off screen.

- `ReflectionProbe` (Components/Lighting): box size, fade distance, capture offset, intensity, box projection,
  resolution (64/128/256) and the baked file. Bake with Rendering > Lighting in the editor, or
  `GameBackendCapture --bake-reflection-probes` (writes `probes/*.hdr` and `baked.scene` to its output).
- `ReflectionProbeAtlas` packs the sky and up to 16 probes, prefiltered by roughness, into one texture with the
  boxes in its last rows. The shader blends the probes whose boxes hold the surface over the sky
  (`ObjectBrdf.hlsli`, `EvaluateProbeReflectionRadiance`).
- 8-bit skies now light the scene too: their pixels were read in the wrong format.
- Cost, 1280x720, Vulkan, RTX A2000 Laptop, opaque pass: 1.64 ms without probes, 1.72 with one, 2.27 with 16.
- Limits: at most 16; terrain gets no probe reflections; sky reflections drop to the probe face size while
  probes exist; a bake also captures objects that move later.

## 3. Screen-space indirect light (SSGI)

**Status (2026-12-15): first version in** (engine_notes.md "Screen-space indirect light"), as its own pass after
the colour plane rather than inside the GTAO slices, with its own radius. Open: see todo.md.

Goal: one bounce of light from what is on screen: sunlit ground warming walls and the undersides of objects,
coloured light from a red facade.

Approach: extend the GTAO slices in the AO pass to also gather last frame's colour at the horizon samples
(visibility bitmask / SSGI from horizon-based AO), giving an irradiance term per half-resolution texel,
accumulated over frames. Written as a third plane of the AO buffer; `Object.hlsl` adds it to the ambient term
where it now multiplies by AO.

- Needs the same last-frame colour as SSR (build SSR first).
- Settings: scene `screenSpaceGI` (enabled, intensity, radius shares AO's); project switch.
- Watch: energy (no double counting with the HDRI/probe ambient: replace the occluded part, do not add on
  top), noise and lag under TAA, light leaking from off screen (none: off screen gives nothing).

## 4. Contact-hardening soft shadows (PCSS)

**Status (2026-12-15): in**, off by default. `Light` "Soft Shadows" and "Light Angle" (degrees); taps and the widest
penumbra in Project > Realtime Shadows. `SampleSoftShadowTile` in `ObjectShadowMaps.hlsli`:

- The blocker search counts only casters whose own penumbra reaches the tap, so a near caster does not blur a
  far one's edge or the other way round. Nothing above the receiver: lit, no filter.
- Receiver depths follow the triangle's plane, so a wide filter does not shade its own surface, and the bias drops to
  two texels: the gap at a thin caster's foot (the light's bias is 0.76 m at 250 m range) closes.
- The widest penumbra is in metres, the same in every cascade, so cascade borders do not show. The refresh
  blend filters the previous image softly too.
- The map's texel is the sharpest a shadow gets: with the sun's 0.53 degrees, softening starts to show for casters
  several metres away; hazier light needs a larger angle.
- Grass, simplified foliage, distant terrain, fog and subsurface taps keep the one-tap lookup. Near terrain is soft.
- Cost: +1.3 ms GPU (3.9 to 5.2) at 1920x1080 with a lit floor over most of the view, defaults (12 and 20 taps),
  Vulkan, RTX A2000 Laptop, two runs each. Off: unchanged, and the image matches the shader before it.
- Checked: Vulkan, DX12 and DX11 match; walking past cascade refreshes shows no jump; curved and skinned surfaces
  show no acne. Not checked: near terrain (the engine has no terrain scene) and the inspector on screen.

Goal: shadows sharp where the caster touches the receiver and softening with distance (tree trunks against
crowns, poles at street level), matching the new contact shadows.

Approach: in `ObjectShadowMaps.hlsli`, a blocker search over the cascade texel neighbourhood gives the mean
blocker depth; penumbra width = light angular size * (receiver - blocker) distance; the PCF radius follows it,
capped per cascade. The sun's angular size comes from the existing sun disc setting
(`sunDiscAngularDiameter`) or a light property.

- Settings: `Light` "soft shadows" toggle and angular size; project quality (blocker taps, max radius).
- Watch: cost in the grass/foliage shadow lookups (keep the cheap path for grass), cascade seams.

## 5. Specular occlusion

**Status (2026-12-15): in**, AO "Specular Occlusion" strength; not judged by eye yet (todo.md).

Goal: creases, grass bases and under-car areas stop glinting with sky and HDRI reflection.

Approach: derive specular occlusion from the AO value, roughness and view angle (Lagarde's approximation) and
apply it to the environment specular in `ObjectSurface.hlsli`; no new pass. Later, bent normals from the AO
pass make it directional.

- Settings: scene AO "specular occlusion" toggle. Cheapest item on the list.

## 6. Local light shadows (check first), then area lights

Check: `Light` has `castsShadows` for every type, but no cube or spot shadow code was found by search
(2026-12-14). Confirm in the renderer whether point and spot lights draw shadows; if not, that comes before
area lights: spot lights render one atlas tile, point lights six (or a dual-paraboloid), budgeted by screen
size like the directional cascades.

Area lights: rectangle and tube types on `Light` shaded with linearly transformed cosines (LTC; two small lookup
textures), giving correct soft highlights for windows, signs and fluorescent tubes. Shadows approximate from
the light's centre.

## 7. Volumetric fog lit by local lights

Goal: beams under streetlamps and headlights, forest god-rays from any light, not just the sun's shafts.

Approach: a froxel grid (view frustum cells, e.g. 160x90x64), filled by a compute pass with density (height
fog, local fog volumes) and in-scattered light from the sun (cascades) and the clustered local lights, then
integrated front to back; surfaces and sky sample it by screen position and depth instead of the analytic
`AtmosphereFog.hlsli` term. Temporal reprojection hides the low resolution.

- Settings: scene `volumetricFog` (enabled, grid depth, range, anisotropy, local light scale); a `FogVolume`
  component for local density; project switch and grid quality.
- Biggest item after SSR; keep the analytic fog as the off path.

## 8. Motion blur

**Status (2026-12-15): in and checked** on Vulkan and DX12 (camera motion only, no tile max-velocity pass).

Goal: camera and object motion blur sized by the camera's shutter (`CameraEffectsSettings::shutterSpeed`:
blur length = motion per frame * frame rate / shutter speed).

Approach: per-pixel motion from depth and the TAA reprojection (camera motion only; moving objects need a
velocity output later), a tile max-velocity pass, then a gather along the motion direction in the post chain
after TAA and DOF (same history-image shape as DOF).

- Settings: camera effects "motion blur" toggle and strength; project switch and sample count.

## 9. Depth of field at half resolution, lens flare, bloom dirt

Done 2026-12-15 on DX11, DX12 and Vulkan; details in `engine_notes.md`.

- Depth of field: half resolution with a tile max-CoC pass, composited at full resolution; Max Blur up to 10 %.
  On by default, Preferences > Rendering Effects "Half-Resolution Depth of Field" goes back to the old pass.
- Lens flare (ghosts and a halo from the bloom chain, screen-space: a light off screen gives none) and a lens
  dirt texture over bloom and flare: camera effects settings, off by default.
- GPU, small test scene at 1920x1080, DX12, RTX A2000 Laptop, median of 300 frames: depth of field +0.5 ms at
  1 % Max Blur and +0.7 ms at 4 % (old pass +2.3 and +2.2 ms), +0.9 ms at 10 %; lens flare +0.4 ms, dirt under
  0.05 ms.

## 10. Skin subsurface scattering

Goal: soft skin for the MMD characters (light bleeding through ears and nose, no hard terminator).

Check first what `subsurface` in `ObjectSurface.hlsli` / `ObjectVisibility.hlsli` already does (it may be
foliage translucency only). Then a pre-integrated skin BRDF (curvature from normals, a lookup texture) and
shadow-map thickness for transmission, opted in per material; no screen-space blur pass (forward renderer).

## Verifying each feature

- Build the touched targets, compile shaders with dxc (SPIR-V and DXIL) and fxc (DX11 runtime compile).
- A/B captures on Vulkan in the check scenes (grass_test, landscape_demo `--viewpoint ForestEdge`, road_test
  "City street view"), then DX12 and DX11. Scene copies with the setting on go under `.local/lighting/`.
- GPU cost from `frames.jsonl` (`gpu_frame_ms`, stage timings) at 1080p over 300 frames, with a second
  baseline run to measure drift; state the GPU next to every number.
- Settings round trip in `.local/tests/CameraEffectsSettingsTests.cpp` (or a sibling test).
