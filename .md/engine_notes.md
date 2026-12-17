# Engine work notes

Moved out of todo.md on 2026-11-24: plans, findings, reverted attempts and indexes. Open work is in todo.md.

## Former todo.md introduction

One plan for the landscape demo: look, foliage, grass and performance. `grass.md` and `foliage.md` were merged into
this file on 2026-11-19; their phases are the "Foliage" and "Grass" sections below, and code comments that say
`.md/todo.md Foliage Phase N` point there. Finished work is in [todo_history.md](todo_history.md), oldest first; completed items were last moved there on 2026-11-22.

**Goal:** the landscape demo meets the expectations below (the look of the Chlorophyll Engine frames in
`.local/reference-images/chlorophyll-video/`) and holds 60+ fps at 1920x1080 on the RTX 4090 **while walking and
turning**. 100+ fps on typical poses stays the aim. **Current target (user, 2026-11-25): a steady 80 fps average
(12.5 ms median) while moving and looking around**, with terrain that does not pop or flicker; plan in todo.md
("Now: 80 fps while moving"). The earlier reference sets in `.local/reference-images/` (eight
images, and six in `first-set/`) are variants to reach afterwards: water with reeds, fog, forest interiors.

## Static objects (2026-11-20)

`Object::isStatic` ("Static" checkbox under Enabled/Layer in Properties; scene attribute `static="true"`, written
only when set; children are static through their parent). Code: `Engine/Core/Scene/StaticObjects.{h,cpp}`, called
from `Game::Start` and `Game::Update`.

On Play, two or more qualifying static instances of a prefab (rules in `StaticObjects.h`) go to a batch builder
(2026-12-15; before that only LandscapeCity baked). The default, `StaticObjectBatches.cpp`, makes one instanced
mesh per prefab mesh, detail level and square of the scene setting Static Batch Size; instances with colliders
stay as objects without their mesh and material. LandscapeCity installs its own with `SetBatchBuilder`
(`TerrainStaticBatches`, placements on a `TerrainObjectLayer`). Off: scene setting Batch Static Objects, or
`ENGINE_STATIC_BAKE=0` for one run. How batches differ from the objects they replace:
- Detail levels dissolve instead of switching, at a distance jittered by up to 8 % and divided by the
  instance's scale with screen coverage on (the rules of every instanced band).
- The full mesh casts the shadow at every distance (`fixedShadowLodBand` 0). Left to switch, a band's shadow
  changes level at 30 % of the mesh's switch distance.
- Unevenly scaled curved meshes are shaded correctly; ordinary objects transform normals by the world matrix
  (`ObjectVertex.hlsli`, `worldNormal`), which is wrong for them.
- A scene with light probes is not batched: probes light each object by its own position.
Test: `StaticObjectBatchTests`. 1,602 instances of two prefabs, 1280x720, Vulkan, RTX A2000 Laptop: median frame
10.7 ms as objects, 7.2 ms batched (one run each; 7.8 against 7.2 from a nearer view).

## D1 GPU-driven submission

Plan item D1 (todo.md "Performance: the frame as a pipeline"). Written 2026-12-06 from the code and the
2026-12-06 profiles; no run on the dev PC behind the stage-1 numbers yet (the main session benches it).

**Where the DX12 render thread goes** (Midtown, b2anw run: `scene_replay_ms` ~5.0, `render_thread_ms` ~6.5
median; ~2,300 draws, ~700 of them foliage-prepass draws, ~100 terrain, ~50 ordinary meshes: nearly all
draws are `PreparedInstanceDraw`s). Each instance draw was 9 packet commands (pipeline, b0, t45 visible
list, t46 placements, t10/t11 empty morph buffers, VB, IB, `ExecuteIndirect` of one draw), each a ~150 B
`Command`, a virtual call and a D3D12 call. Render-thread profile (2026-12-06 afternoon, inclusive):
`Replay` 80 %, `D3D12BufferFrameOwners::Retain` 8.2 (a lock and a set insert per buffer first bound in a
frame), `SetVertexBuffer` 7.1 (mostly that retain), `SetPipeline` 6.0 (of it `BoundSceneSamples` 2.9: a
mutex and a map find per call), `SetTexture` 4.9, `SetConstantBuffer` 4.3, `SetStructuredBuffer` 3.4,
`DrawInstancesIndirect` 2.8; the compute side (`CopyBuffers` 8.6, `PrepareComputePass` 5.2,
`StorageBarriers` 4.8) is the culls' and stays. Vulkan: `SetConstantBuffer` ~20 % (push constants) and
`VulkanTextureSystem::Bind` ~20 % (a ~600 B key of 30 views and 10 buffers hashed per draw).

**Stages** (each alone, image unchanged, A/B switch; `ENGINE_D1=0` turns all of stage 1 off):
1. Fewer and cheaper binds (done 2026-12-06, branch pipeline-d1, not yet measured):
   - `IGraphicsContext::SubmitInstanceDraw(InstanceDrawCommand)`: `PreparedInstanceDraw::Submit` hands the
     whole draw to the context; `GraphicsCommandPacket` records it as one command (record in a side array),
     so a packet holds 1 command instead of 9 per instance draw; the default implementation calls the same
     setters in the same order (DX11, Vulkan unchanged). An occlusion-skipped replay still applies the
     bindings, as before. `ENGINE_PACKED_INSTANCE_DRAWS=0`: the setters one by one.
   - DX12 draw-state filter while a packet replays (`BeginPacketReplay`/`EndPacketReplay`): the context
     skips a pipeline (same pipeline and sample count), root CBV b0, root SRVs, descriptor tables, vertex
     buffer 0, index buffer and topology that repeat what it bound last; the scene sample count is read
     once (not a mutex per `SetPipeline`). Reset at every replay start and end, at compute pipelines (one
     PSO slot), pass begin/end (their restore callbacks), the depth copy, the scene ID pass, and tables on a
     heap change. `MakeDrawReadable` barriers and keep-alive still run per bind.
     `ENGINE_DX12_DRAW_STATE_CACHE=0`: every bind reaches the list.
   - Batched keep-alive: a context collects the buffers it is first to retain this frame and hands them to
     `D3D12BufferFrameOwners` under one lock at the end of each replay (and on destruction); no set insert.
     `ENGINE_DX12_BATCHED_RETAIN=0`: one locked retain each.
   Expected: per instance draw ~4 D3D12 calls instead of ~10 (t46/t10/t11, topology and mostly the pipeline
   repeat within a group), no lock per bind; render thread perhaps -1 to -1.5 ms (estimate).
2. ExecuteIndirect runs for instance draws (DX12). Command signature: root CBV b0, root SRV t45, VBV, IBV,
   DRAW_INDEXED (68 B stride, created against the material root signature). One `ExecuteIndirect` per run of
   instance draws with the same pipeline, textures, placements pool and morph buffers (MaxCommandCount =
   run length). The draw arguments sit in each visible list's header (instance count accumulated by the
   cull's atomics), so a small gather dispatch at the end of the cull compute pass copies each run member's
   5 argument words from its job output (`InstanceCullJob::offsets.y` in the arena chunk) into the run's
   command records; the CPU part (addresses) goes into an upload ring, rewritten only for changed batches
   (persistent batches keep their records). The prepass replay uses the compacted lists (a second record
   array). Prerequisite: draws grouped by pipeline/texture run in the recording (already mostly the case
   inside automatic groups). Target: ~1 call per run instead of ~4 per draw.
3. Bindless textures (DX12 first). Material textures as indices: per `MaterialRenderRecord` a contiguous
   descriptor block in the shared heap (copied once per record revision), bound as one table; then SM 6.6
   `ResourceDescriptorHeap` indices in the object/instance constants so runs (stage 2) cross materials and
   the texture binds leave the draw loop entirely. Object.hlsl change: follow the shader guide, behaviour
   checked by capture (not hash-identical by design).
4. Vulkan: one bindless sampled-image array (descriptor indexing, updated on texture create/destroy) with the
   stage-3 indices, so `VulkanTextureSystem::Bind` no longer builds and hashes a key per draw; per-frame
   constant ring (one dynamic-offset uniform buffer per frame) instead of push constants copied from mapped
   memory per draw; `vkCmdDrawIndexedIndirect` with drawCount for runs sharing vertex/index buffers.
5. Recording: unchanged persistent instance batches keep their command records between frames, so the
   recording thread emits only changed batches (with C1).
Target after 1-3: render thread 4.7 → ~2 ms, recording smaller by the per-draw commands.

## Screen AO flicker under TAA (2026-12-08, user: "regular flickering in reflective material")

- Still camera at "Times Square street", 24 frames: rows of specks on tower glass changed every
  frame (809 pixels > 24/255 a frame in a 300 x 300 crop). AO off: 53; TAA off: 311; GPU and CPU
  occlusion off, AO temporal blend 0.02: no change.
- Cause: AmbientOcclusion.hlsl took one fixed pixel of each 2x2 block. The depth is rendered
  jittered (TAA), so at thin details (mullions, furniture behind the blended glass) that pixel lay
  on the near or the far surface from frame to frame: the history matched neither (a fresh noisy
  estimate every frame) and ScreenAmbientOcclusion's depth-matched lookup picked other texels.
- Fix: each AO texel is computed at the nearest surface of its block (stable under the jitter):
  84 a frame. Farthest instead: 648. Cost: surfaces behind a thin detail lose some AO (under a car
  31 vs 27 before, 48 without AO, 8-bit grey). Grass and leaves still change with the wind.

## TAA flicker on still sub-pixel detail (2026-12-09, user: "windows going back and forth in color")

- Measured with `tools/flicker_overlay.py` (max diff within 4-frame still bursts, > 12/255, red overlay):
  "Times Square street", Vulkan, RTX 4090, 1920x1080, `ENGINE_FREEZE_TIME=10` (clouds, wind, animation
  stopped). Old TAA: 2.70% of pixels flicker; TAA off: 0.29% (aliased but stable).
- Cause: thin mullions, sills and grid lines cover a pixel under some of the 8 jitter offsets and not
  under others. The YCoCg clamp (1.25 sigma) let each new sample pull the history across, the history weight
  0.9 re-converged within a few frames, and the 0.25 sharpen amplified the swing. Each pixel's colour
  changes with the jitter phase.
- Fix (PostProcess.hlsl `TemporalClipExtent`, `TemporalStillFeedback`): pixels whose motion is under ~1
  pixel use a wider clamp (`taaStillClip` 3 sigma), a higher history weight (`taaStillFeedback` 0.97),
  and a floor on the clamp extent (`taaStillFloor` 0.1 x luma). Moving pixels keep the old values (blend by
  motion length 0.1-1 px). Project settings with sliders in Preferences; `ENGINE_TAA_STILL_*` override.
- Results (frozen): clip 3: 1.96%; + still weight 0.95: 0.81%; 0.97: 0.48%; floor 0/0.1/0.2:
  0.46/0.45/0.44%; sharpen 0 also: 0.37% (sharpen left at 0.25). Live (wind/clouds on): 4.34% → 1.20%.
  Turning (look-yaw 6): no visible ghosting or trailing compared with the old TAA.
- What remains is lines thinner than the jitter pattern itself; those need min-width geometry or cards.

## Screen-space ray-traced contact shadows and camera effects (2026-12-14)

User asked for ray tracing and realistic lighting with camera and scene controls; chose screen-space ray
tracing (all three backends) over hardware RT (BLAS/TLAS for every mesh, Vulkan/DX12 only).

- **Contact shadows** (`SceneSettings::contactShadows`, inspector "Contact Shadows"; project switch and step
  scale in Preferences > Rendering Effects). Traced in the AO compute pass (`AmbientOcclusion.hlsl`
  `TraceContactShadow`) from the same depth copy: per half-res texel a ray toward the shadow-casting sun
  (`m_directionalShadowCachedDirection`) is marched through full-res depth; a hit is the ray passing behind
  a surface by less than the occluder thickness. Accumulated over frames with the AO history. The AO buffer
  gained a plane after the AO plane: 4-word contact header (sun direction, intensity; 0 = off) then one f16
  per texel. `ObjectResources.hlsli` `ScreenContactShadow` reads it like `ScreenAmbientOcclusion` and
  `EvaluateDirectionalShadow` multiplies it into the sun's shadow, for the light whose direction matches.
  The pass now runs when AO or contact shadows are on (AO plane holds 1 with AO off). Needs a shadowed sun.
  Ray tolerance is about one pixel's footprint (min 2 cm): three pixels missed window recesses at 30 m.
- **Camera effects** (`Model/Settings/CameraEffectsSettings.h`): per scene (`SceneSettings::cameraEffects`),
  overridable per `Camera` (`overrideSceneEffects` + `effects`, carried in `CameraSnapshot`). Physical
  exposure: EV100 = log2(N^2 / t) - log2(ISO/100) against `referenceEv100` shifts the output exposure.
  Depth of field: thin lens, focal length from the camera FOV on `sensorHeight`; `DepthOfFieldPS` gathers a
  golden-angle spiral (scatter-as-gather) after TAA into the history image TAA is done with, copied back
  over the scene (DX11/DX12/Vulkan; not with MSAA). Lens: vignette, chromatic aberration, film grain (PCG
  hash; a sin hash showed a grid) in compose. `PostProcessConstants` grew 80 -> 112 bytes (`lens`,
  `lensExtra`).
- **Half-resolution depth of field** (2026-12-15, `PostProcessSettings::dofHalfResolution`, project setting
  `DepthOfFieldHalfResolution`, on; `ENGINE_DOF_HALF_RESOLUTION=0/1` for A/B): `DofPrefilterPS` (colour and
  signed CoC), `DofTilePS` / `DofDilatePS` (largest blur per 16x16 tile, spread to the tiles it reaches),
  `DofGatherPS`, `DofCompositePS`. The gather keeps two layers, blurred foreground and what is behind it, and
  measures the foreground's coverage alike on both sides of its edge; one shared running mean gave dashes and a
  double line along silhouettes. The prefilter averages only the pixels that share the texel's CoC, for the
  same reason.
- **Lens flare and dirt** (2026-12-15): `LensFlarePS` at quarter resolution, between bloom down- and upsampling,
  so exposure is metered before bloom. Ghosts gather a small disc of a bloom level of at most 72 rows; the halo
  gathers a circle around each pixel of one of at most 36 rows, which rings the light wherever it is (the usual
  single-tap halo is a ring only for a light near the image centre). Dirt: `lensDirtTexture`,
  `Assets/Textures/Lens/lens_dirt.png` (made by `generate.py` beside it).
- `gpu_frame_ms` in captures does not move with post passes on Vulkan (DOF and flare read +0.00 ms there): measure
  them on DX12.
- Default sky (`editor-default-sky.png`, 2026-12-15): the lower half fades from the horizon to near black; it was
  blue. Skybox lighting from below is darker with it.
- Checked on Vulkan (RTX A2000 Laptop, 1280x720): grass_test with contact shadows (1 m rays) 16 % of pixels
  changed, bushes and grass shade themselves; road_test "City street view" no visible change (foreground in
  building shadow, facades 30 m off); grass_test DOF focus 3 m, f/1.4, 70 mm sensor blurs the horizon and
  keeps the near ground sharp; vignette, grain, CA and +0.34 EV physical exposure visible on road_test.
  Round trip: `.local/tests/CameraEffectsSettingsTests.cpp`. Not checked: editor undo of the new fields.
- GPU cost, grass_test 1920x1080, 300 frames, median GPU frame (RTX A2000 Laptop): DX12 base 21.3 ms,
  contact shadows +0.55 ms (AO stage 0.30 -> 0.34 ms, the rest the lookup in surface shaders), DOF 48 samples
  +2.5 ms; Vulkan base 17.1 ms, contact +0.9 ms (AO stage 0.59 -> 0.65 ms), DOF +0.45 ms. DX12 DOF is 5x
  Vulkan's: not looked into. DX11 renders both correctly (DOF visible, matches Vulkan) but the capture tool
  records no GPU timings on DX11. On this laptop DX11 "Auto" picked the Intel iGPU, whose shader compiler
  (`igc64.dll`) crashed after the 511 s fxc warm-up; since 2026-12-16 "Auto" takes the fastest GPU.
- **Screen-space reflections** (`SceneSettings::screenSpaceReflections`, inspector "Screen-Space
  Reflections"; project switch and `reflectionStepScale` in Preferences). No new binding for Object.hlsl: in
  the AO pass `IGraphicsContext::CopySceneColor` (new; Vulkan and DX12 copy the RGBA16F scene target into a
  buffer, DX11 a compute copy of render target 0; not with MSAA on DX12/Vulkan) takes the colour drawn so far,
  and `Shaders/ReflectionColor/ReflectionColor.hlsl` packs it at half resolution (RGB9E5) into the AO
  buffer behind an 8-word header (intensity, max roughness, distance, thickness, steps, edge fade).
  `ScreenSpaceReflection` (ObjectResources.hlsli) marches the reflection ray in screen space over the
  buffer's half-res view depth next frame, detects the in-front -> behind crossing, bisects it (6 steps)
  and accepts it within the thickness; the colour replaces the environment reflection radiance in
  `ObjectSurface.hlsli` (also in scenes without an environment: black on a miss). Off, one group writes a
  zero header. Accepting only samples within the thickness (first version) missed faces a long stride landed
  deep behind: per-column hit/miss banding.
- Checked on Vulkan (RTX A2000 Laptop, 1280x720): lighting_showcase floor (roughness 0.3) reflects the cubes;
  1.22 -> 1.46 ms GPU frame (AO pass off before, so this includes the depth copy and AO pass itself).
  hdri_showcase renders its objects black in captures even with SSR off (environment not ready), not usable.
  Not checked: DX11/DX12 on screen (compiles with dxc and fxc), road_test/1080p cost, glass.
- **Screen-space indirect light** (2026-12-15, `SceneSettings::screenSpaceGI`, inspector "Screen-Space Indirect
  Light"; project switch and `giStepScale` in Preferences). `Shaders/ScreenSpaceGI/ScreenSpaceGI.hlsl`, a compute
  pass after ReflectionColor in the AO stage: two horizon slices with a 32-sector visibility bitmask gather
  this frame's half-resolution colour plane (written when reflections or indirect light are on), accumulated
  with the AO history's camera. Output: a 4-word header (intensity) and an RGB9E5 plane (light / pi) at the end
  of the AO buffer; no new binding. `ScreenIndirectLight` (ObjectResources.hlsli) adds it x albedo in the
  surface, terrain, foliage and grass paths, not scaled by the AO. The colour holds last frame's bounce, so
  further bounces build up. Light beyond the AO radius is added on top of the ambient (not replaced).
- **Specular occlusion** (2026-12-15, `AmbientOcclusionSettings::specularOcclusion`, 0 = as before): Lagarde's
  lobe term from AO, view angle and roughness, for reflections only. Strength in word 6 of the reflection header.
- Checked (RTX A2000 Laptop, 1280x720): lighting_showcase copy with a red cube and an emissive green one; the
  floor takes green and red light and the cube's shadow lifts, the same on Vulkan and DX12. Off, the image is
  unchanged (max difference 1/255). Cost at 1920x1080, Vulkan, 300 frames, two runs: AO stage 0.50 -> 1.78 ms,
  GPU frame 2.25 -> 3.48 ms (8 steps). Round trip in `CameraEffectsSettingsTests`.
- Motion blur checked 2026-12-15 on Vulkan and DX12 with a camera turning 120 deg/s (a `Rotate` component on the
  camera: `--look-yaw` does nothing in the showcases, which have no controller). Aperture blades (Vulkan) and
  focus easing (both) change the image. Easing is a small difference, not judged as a sequence.
- A wide FOV gives physically shallow blur (67 deg on full frame is an 18 mm lens: a road 5 m off blurs
  ~0.5 px focused far); a larger sensor or a narrower FOV gives the telephoto look.

## Did not work / reverted

- Foliage depth pre-pass off (2026-11-21, to free GPU time): leaves went 1.0 → 4.8 ms on the field walk and
  1.5 → 13 ms in the forest (frame 19.1 → 20.9 and 18.8 → 25.3 ms). It pays for itself many times; kept on.
- Shorter shadow ranges for trees, props and undergrowth (2/3 of authored): no measurable change; see
  "Next" 4.
- Glossier oak leaves (roughness 0.6): white sun glints on crowns; reverted.
- Raising the meadow ground tint (0.5 → 0.8): no effect on the pale ground; reverted.
- Shifting the dissolve dither per frame: left diagonal hatching; replaced by rotating thresholds.
- Generated cliff blocks and crags: an outcrop, not a cliff (see Foliage Phase 7).
- Single-run CPU timings: machine-wide swings of ±30 % hid every CPU change; only profiler shares or
  interleaved A/B pairs are usable.
- Texture pointers out of the instance batch key: no measurable change while turning; reverted (Landscape look 0).
- Sky saturation through the atmosphere settings (`mieScale` 4 → 1.2, `rayleighScale` 1.5) under AgX: 0.32-0.45,
  never the reference's 0.56; the tone curve was the limit (ACES reaches it).
- Metering auto exposure on the brighter 30 % (`lowPercent` 0.7): the open meadow went too dark; reverted.
- Rebinding the light cookies before the camera's draws: no change (the texture had never loaded); removed.
- A shrub belt of the pack's bushes along forest edges: under 2 m, cartoon leaves, and not drawn past ~25 m;
  removed (2026-11-20).
- Generated spire, overhang and ledge shapes as cliff filler: stood through the canopy as rows of columns;
  no longer placed.

## Not done (index; details in the sections below)

- **Look:** brightness, colour and sky rows pass at the old MeadowSlope pose (not re-measured at the new one);
  grass reach, far-forest texture and tree variety do not; the forest edge is closed and the terrain has
  hills and an escarpment as of 2026-11-20 (expectations table, "Terrain and forest edge pass").
- **Frame rate:** 60 fps standing or moving (Status above).
- **World:** streams and rivers; vines on trees; more than six terrain paint layers (mud, moss, litter, scree);
  sculpted cliffs map-wide (one escarpment so far, "Cliffs as sculpted terrain"); scanned shrubs; water with
  reeds and lily pads; far-terrain silhouettes (128 m polygons).
- **Light and air:** soft shadow penumbra; froxel
  fog; leaf gloss and wetness; SH sky ambient for grass and meadow plants; cloud shadows matched to
  the volumetric clouds; long-range shadow on non-terrain objects.
- **Trees:** oak-pack impostors not re-baked with the leaf lighting; octahedral impostors; trimmed leaf cards;
  standalone (non-instanced) prefab trees take 64 ms of shadow submission; more tree models without the per-asset
  CPU cost.
- **Grass:** fade band still visible at ~25-35 m; far palette not matched to the cover colour; LOD distances not
  re-evaluated after thinning; clumping; tiles built ahead of the camera; bushes limited to the grass radius; pale
  ground between blades in the test meadow; blade-mottling cost not measured.
- **Shaders (DX12):** compiled with DXC to shader model 6.0 (DXIL) since 2026-11-26; fxc 5.0 only with
  `ENGINE_SHADER_DXC=0`, for DX11, or without dxcompiler.dll. Shader edits recompile in seconds; the
  cache key is the preprocessed text (comment-only edits never miss).
- **Antialiasing:** Vulkan has no MSAA and no TAA; temporal upscaling is DX12 only (game renderer). TAA and the
  upscaler reproject with depth and the camera only: no per-pixel motion vectors, which FSR, DLSS and frame
  generation all need (frame_pipeline_research.md; todo.md Step 5 P4-P5).
- **Editor:** terrain generation window; asset-generator tool not exercised in a running editor; AO in editor
  viewports; optional 3D LUT for grading.
- **Not measured:** cost of the 9-tap AO lookup; cliff pieces per cell; the detail model against measured GPU cost
  while turning.

## To investigate

### Video memory in the apocalypse city (2026-12-08, Vulkan, RTX A2000 Laptop 4 GB, 1920x1080)

`ENGINE_VULKAN_MEMORY_LOG=1` tallies every `vkAllocateMemory` by what it was for (`VulkanMemoryTag`),
prints the totals each time they pass another 256 MB, when one fails and at shutdown, prints images of 32 MB
or more, and the geometry arena's held / used bytes when it adds a block. City start view, peak:

| What | MB | Notes |
|---|---|---|
| Geometry arena (device, 64 MB blocks) | 1,664 held / 1,599 used | static vertex/index buffers; not fragmented |
| Textures (~870 images) | 966 | incl. two 4096^2 RGBA8 uncompressed with mips (85 MB each: likely the terrain macro colour and macro normal, `TerrainManagerMacroColor.cpp`) and three 2048^2 cubemaps (32 MB each) |
| Mapped arena (device local + host visible, type 5) | 384 | per-frame instance / upload data |
| Render targets | 509 | (before the fix below) the sun shadow atlas 4096x6144 (3 rows: refresh blend) as D32S8, 192 MB, **plus a 192 MB RGBA16F colour image** `VulkanTextureSystem::CreateDepthTexture` makes beside every depth texture only so shadow passes share the scene render pass (never loaded or stored) |
| Own static buffers (> 16 MB) | 136 | |
| Host-visible (system RAM, not VRAM) | ~680 | mapped buffers |

Device-local heap: 3,659 of 3,965 MB used, so one allocation sometimes fails (`vkAllocateMemory(static
geometry)`, VkResult -2), at 1080p more than at 720p.
- Distant far cells (`ENGINE_FAR_BUILDINGS_DISTANT=0`, stand-in boxes instead): peak 4,414 -> 3,606 MB, arena
  1,664 -> 1,216 MB. Far meshes are uploaded as `TerrainVertex` (48 bytes; the cache stores 20).
- Far buildings off (`ENGINE_FAR_BUILDINGS=0`): out of memory (every building on its parts: 1.7 GB of instance
  buffers, arena 1,792 MB). The far meshes save memory overall.
- Done (2026-12-08): shadow maps are depth-only D32 (`VulkanShadowDepthFormat`), in their own render pass
  (`VulkanCreateDepthOnlyRenderPass`); each scene pipeline makes a depth-only twin the first time it is bound
  in one (`VulkanPipelineState::GetDepthOnlyPipeline`). Render targets at peak 508.9 -> 220.9 MB (-288 MB,
  RTX A2000 Laptop 4 GB, 1920x1080); captures of grass_test, landscape_demo ForestEdge and the city match the
  old binary within run-to-run noise.
- Cheapest cuts left: the macro maps compressed or the normal at 2048 (~130 MB), compact far mesh vertices (~250 MB of the far cells' share). The arena's other ~1.15 GB is not
  broken down by feature yet (tag the buffer creations by caller to split it).
- One run with the tally crashed in the NVIDIA driver at shutdown after the report (nvoglv64); not
  reproduced in three more runs.

---

## Moving shadow casters in the cached cascades (2026-12-15)

- Cascades past the nearest are cached; their content signature covers which casters are there, not where they
  stand. Movement is `MovingShadowCasters`: one matrix comparison per item, a palette hash for skinned items
  (bounds: the posed joints plus a quarter of the skeleton's size), then a rectangle per cascade over the old
  and new shadow. `PrepareResult::regionMask` marks cascades drawn as a rectangle; the far cascade's
  streaming refresh uses the same path. A region keeps the tile's projection, age and blend.
- The refresh blend leaves out one rectangle per slot (`FadeExclusion`: nearest movers, up to a quarter of the
  tile), packed into `shadowRefreshBlend.w`. `ObjectGPUData::reservedLayout` is not free: NonEuclidean's portals
  use it.
- Automatic skips the far cascade; Every Frame includes it for objects beyond the near range. Morph targets,
  instanced blocks and shader animation are not seen as movement: use Every Frame there.
- Needs `SupportsDepthRectangleClear` and stepped cascades. A/B: `ENGINE_SHADOW_MOVING_FRAMES` (0 = off).
