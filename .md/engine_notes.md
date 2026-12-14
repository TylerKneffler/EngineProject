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

## Next, in order

**Fair visibility (user, 2026-11-24).** A player far away must be hidden by foliage by the same amount
whether seen from near or far, zoomed in or not, on any machine, and both ways round. Review of what
breaks it, most first:
Stand-ins (tree impostors, building far levels, the planned building impostors) and full detail around every
character: [standin_visibility_research.md](standin_visibility_research.md) (2026-12-09).

**Top focus (user, 2026-11-23): seamless transitions.** Seen while walking: trees flicker as they change level
right in front of the camera, and their shadows with them; nearby grass disappears and reappears; bushes appear
in front of the camera; shadows switch at once from far to near quality. Wanted: foliage, terrain and objects
should seem to move closer or come into view, never just appear, flicker or vanish. Suspects, to confirm by
measurement first: the detail budget at its floor (0.64 of authored distances) pulling every switch close and
moving it frame to frame (`DetailRadiusScale`, grass radius); occlusion from last frame's depth (a revealed
object or grass patch missing for a frame); near-block hand-offs at cell crossings; stepped shadow cascades
(1/8-range jumps, plants in a rest pose past the nearest cascade, no blend between cascades); the forest trail's
low crown at eye height. Plan: (1) evidence: still-camera captures with wind frozen (any change between frames
is flicker) and per-frame sequences of slow walks, with per-frame counts of level switches, appearances and
cascade refreshes; (2) fix per system (distances that do not move, fades over distance and over a few frames
for new objects, cascade blending); (3) the same captures after each fix, frame time measured with them.

**Direction (review of 2026-11-21).** Asked: less settings tuning and squeezing, more fundamental changes that
give larger overall gains while keeping the look of the reference frames. What the measurements say:
- The frame is CPU-bound, and CPU cost follows how many scene objects the renderer walks each frame: ~2 ms per
  1,000 prefab batch objects, measured two ways. Vegetation is ~4,000 of the ~5,300 mesh objects (near forest
  ~1,200, near props ~1,000, far blocks ~1,800). By that slope it is ~8 ms of the serial CPU frame (camera record
  7-8 ms, shadow record 3-4, scene prepare ~3); this is an estimate from the slope, not a direct measurement.
- Every vegetation batch is a scene object because placements stream as per-cell layers that create and destroy
  objects. That is also what makes cell crossings hitch (object creation, the 25-35 ms grass commit, the near/far
  block hand-off), and why 16x16 far blocks could not be used.
- The tuning of 2026-11-21 (shadow ranges, pre-pass off, detail distances, reach per plant class) moved the walks
  by about 1 ms either way. The detail budget cannot leave its floor because there is no slack to give it.
- The reference engine streams vegetation instance data and traverses tiles on the GPU ("What is known about
  the reference engine" above).

So: take vegetation out of the scene graph and onto the GPU (1, 2), stop rebuilding the rest of the render scene
every frame (3), then spend the freed time on the look (5-7). Settings tuning waits until 1-3 have landed
("Tuning", at the end of this section). Completed items of the earlier plan are in todo_history.md.

Reference check at full resolution (2026-11-20, `.local/reference-images` against `h1_*` tiles), largest gaps
first: (a) meadow, ref 04: fine thin blades as continuous cover to the horizon; ours is one broad-bladed clump in
rows with soil between, ending at 26 m. (b) forest interior, ref 07: haze between trunks so they fade pale with
depth; ours shows shaded trunks as dark blue-grey posts. (c) vista, ref 08: layered ridge haze and far forest
that still reads as conifer silhouettes; ours is navy blobs on pale untextured mountains and a flat green hedge
at mid distance.

**Far detail and gameplay visibility (user, 2026-11-22).** Paths read as spots, far objects and far terrain disagree,
and actors (players, NPCs, enemies) must render correctly at any distance: not hidden or revealed by grass that is
drawn for one viewer and not another, not floating on coarse far terrain, never culled like scenery. Research,
options and references: [far_detail_and_visibility_research.md](far_detail_and_visibility_research.md). Order:

**Open decisions after the parallel-agent session (2026-11-22; agents/perf, agents/look and agents/terrain
merged into main, worktrees removed; their comparison images are in `.local/agents/<name>/`):**
- Broadleaves at forest edges: placement is in the code but off (`ENGINE_BROADLEAF=all` or `=edge`); every
  variant roofed the ForestEdge camera, and that frame stayed identical across four rule changes, so first check
  the edge rule reaches that tree. Ideas: keep them to the belt's far side from paths and viewpoints, a
  crown-clearance test against trails and viewpoints, or a high-crowned second scanned species.
- Broadleaf LOD0 is ~10.8k triangles (twice a medium oak); only lone meadow trees use it.
- Next for terrain/visibility: cover vegetation with fixed reach and presence, the important-actor render class,
  a test pawn standing and prone in grass at 50-800 m (items 3-6 above).
- Scanned-plant shadows stay off (+0.7 ms shadow GPU, +1.3-2.5 ms forest walk, range-independent); needs a
  cheaper path (caster budget, per-tile caster culling or a shadow-only card level).
- GPU grass: blades lean further in gusts than the mesh grass; the runtime mesh-grass fallback keeps the far
  ring's blade-mode inner radius and does not restore tall_grass_clump.
- First run after a terrain cache-key change rebuilds every cell cache and peaked at 12-13.7 GB (normal runs
  ~3.5 GB); worth bounding.
- More cliff cells with the local-direction sculpt (~3 min each in parallel).

1. **GPU-driven vegetation renderer.** One renderer owns every streamed prefab placement (near cells and far
   blocks) in a GPU placement pool. Streaming a cell uploads or frees its range; no scene objects are created
   for batches. Each view (camera and each shadow cascade) runs one cull pass over the resident ranges: frustum,
   Hi-Z occlusion, per-placement level and dissolve (what InstanceCull.hlsl already does per batch), writing
   compacted instance lists and indirect arguments per mesh part, level and material. Drawing is a fixed set of
   indirect draws per view, however many cells are loaded.
   - Exists: the persistent placement pool (`PersistentInstancePool`), per-placement culling and level choice
     (`InstanceCull.hlsl`), GPU occlusion (on by default), one `ExecuteIndirect` per batch on DX12 with a fixed
     count of 1 (`DX12GraphicsContext.cpp`).
   - New: indirect draws whose count the GPU writes (DX12 `ExecuteIndirect` with a count buffer, Vulkan
     `vkCmdDrawIndexedIndirectCount`). DX11 has no count buffer: it keeps today's path, or draws a fixed
     maximum with zeroed arguments.

         | Run | Frame, >50 ms | Camera record (material / of it draw loop, footprints / tile prep / startup) | Shadow record (its scene prepare) | Scene prepare | Mesh objects / camera-visible items / draws |
         |---|---|---|---|---|---|
         | FieldWalk standing | 23.9, 0 | 9.7 (4.2 / 2.2, 1.7 / 1.2 / 1.5) | 3.5 (2.9) | 3.5 | 5,449 / 1,531 / 320 |
         | Forest walk | 22.4, 12 | 9.4 (3.8 / 2.0, 1.6 / 1.1 / 1.4) | 4.0 (2.8) | 4.1 | 5,576 / 1,428 / 327 |
         | Meadow walk | 25.9, 16 | 11.1 (4.4 / 2.2, 1.9 / 1.3 / 2.4) | 4.6 (3.2) | 4.6 | 5,635 / 1,518 / 314 |
         | Field walk | 26.0, 25 | 10.1 (3.9 / 2.0, 1.6 / 1.3 / 1.5) | 4.4 (3.0) | 4.8 | 5,780 / 1,406 / 316 |
         | Walk + turning | 26.1, 27 | 11.0 (4.2 / 2.2, 1.7 / 1.4 / 1.3) | 4.7 (3.0) | 4.9 | 5,588 / 1,514 / 345 |

         ~5,500 mesh objects and ~1,450 visible items become ~320 draws: the batching already merges parts
         across cells, so recording pays per object, not per draw. Far object blocks: 289.
   - Approach chosen (2026-11-22): shared part objects. Every prefab layer (cells, near and far blocks) goes
     through `TerrainObjectLayer::PreparePrefabInstances`; instead of one object per prefab part, level and
     block per layer, a registry keeps one object per distinct part configuration for the whole scene, and a
     layer attaches its placement blocks (world-space copies) to it. `Mesh` gains instance blocks: each block
     is its own pool range and tile, culled by its world bounds on the CPU and per placement on the GPU. One
     prepared draw per part instead of one per part per cell; streaming edits block lists, creates no objects.
   - Walks, interleaved pairs (2026-11-22, both with the footprint fix; off / on):

     | Walk | Frame median | Frames > 50 ms | Update + prepare + camera + shadow record | GPU (largest) |
     |---|---|---|---|---|
     | Forest | 17.2-17.7 / 15.4-15.7 | 2-4 / 1 | 2.1+3.4+7.5+2.8 / 1.4+1.5+5.6+2.4 | opaque 8.0, shadow 2.9, grass 2.6 |
     | Field | 20.1-20.4 / 18.5-18.6 | 9-10 / 4-5 | 2.9+4.4+8.0+3.0 / 1.7+1.6+5.7+2.7 | grass 9.9, opaque 4.8 |
     | Turning | 21.2-22.1 / 16.3-17.4 | 9-10 / 6 | 2.9+4.5+8.9+3.4 / 1.7+1.7+6.1+2.8 | opaque 8.2, grass 3.3, shadow 2.9 |

     The main thread is no longer the limit: ~10.5-12 ms serial against ~15 ms (forest) and ~17.5 ms (field)
     of GPU. GPU time is next ("Next" 2: grass; the foliage depth pre-pass, leaves, shadows).
   - The parked DX12 hang can now show as a run that records nothing (camera record 0 from the warmup on,
     1.6 ms frames, a grey capture) instead of "device removed at buffer Map": 2 of ~16 runs either way,
     shared parts on or off. The perf runner treats it as a failed run and retries.
   - Expected: camera and shadow recording cost per distinct mesh part instead of per cell; cell crossings
     create no objects; detail distances can rise, since cost then follows visible placements only.
   - Look: same meshes, levels and dissolves. Check with captures at every viewpoint before and after (pixel
     diff), then the walks.
   - Editor: keeps per-cell objects at first (selection, gizmos); move it over once the game path is proven.
2. **Ground cover generated on the GPU, fine grass as blades.** A compute pass generates each tile's plants from
   the terrain heights, paint and density with the same deterministic hash, straight into the pool from 1: no
   CPU tile builds, no tile objects, no build backlog, tiles ready the frame they come into reach. Fine grass
   becomes procedural blade strips (Ghost of Tsushima, GodotGrass; "Research references (grass)"): per-blade
   height, width, bend and facing from Voronoi clumps, fewer and wider blades with distance so coverage holds.
   Shrubs, ferns, bushes and flowers stay meshes, placed the same way.
   - Removes rather than tunes: the 25-35 ms grass commit at cell crossings, late tiles at speed, and the
     tile-size trade-offs worked around on 2026-11-21 (level per plant, the 128-per-tile cap, reach per class).
   - Look: what the meadow references need: fine thin blades as one mass, tall grass fields with seed heads,
     cover to 100 m and beyond ("Fields of tall grass" below; expectations table, "Grass cover").
   - Budget: grass is 6.6 ms of GPU on FieldWalk now. Target 4 ms or less at 1080p for denser and finer cover
     than today, measured on FieldWalk and at MeadowSlope.
3. **Retained render scene for everything else.** `PrepareFrameItems` copies every item each frame (2.6 ms for
   9.1k items at the last count) and the render packet retains two buffers per item (18k shared-pointer copies
   and `RetainBuffer` calls on the render thread). Keep object data in a GPU buffer updated from a dirty list
   (transform, material and enable changes) and rebuild draw lists only when the scene's structure changes.
   After 1 and 2 this covers props, terrain cells and plain scene objects.
4. **Views recorded in parallel**, only if 1-3 leave camera plus shadow recording above ~4 ms: shadow cascades
   and camera on separate workers. Needs the per-view state in `SceneRenderer::Render` split first (light and
   cluster buffers, pass buffers, instance pool and batches, material cache, timing structs). Shorter shadow
   ranges are not a substitute: 2/3 of authored made no measurable difference (2026-11-21).
5. **Far forest that reads as forest, and is ready at once.**
6. **Level chosen by size on screen.** With 1 in place, every placement picks its level from its projected size
   against a pixel-error target (`placementCoverageLod`, `Core/Rendering/Lod/ScreenCoverage.h`), the same for
   trees, props and ground cover. The detail budget becomes an overload guard instead of the policy; as the
   policy it has sat at its floor (0.64 of authored distances) on every walk, which is why trees and props
   switch close to the camera.
7. **Depth before shading for all opaque geometry.** Extend the foliage pre-pass (which saves 4-11 ms of leaf
   shading, 2026-11-21) to bark, props and terrain. That makes contact shadows and screen-space canopy occlusion
   possible: dappled light, darker forest interiors (Foliage Phase 3).

**Look and content, on top of 1-7** (each measured on the walks):

**Tuning, after 1-3** (settings, not structure; revisit once the frame has slack):

## Far stand-ins leave with the buildings (2026-12-04)

A cell's far placements of layers not drawn near (`drawNear` off: the city's "Assembled buildings"
boxes) are kept apart (`FarObjectCell::standIns`) and leave the far block as soon as the loaded cell's
`BuildingAssembly` objects are built (`m_farStandInsReleased`, `FarStandInsReplaced`). Before, they
left only with the whole-cell handover, which waits for every layer of the cell; in the city the
ruins, ivy and kit-test layers take over 1500 frames on this PC, so the box drew over the
building (a second facade, rooms hidden behind it) for minutes. `ENGINE_TRACK_TREES=x,z` now also
prints what a loaded cell waits for and whether its stand-ins are released.
Why the city's cells take so long to hand over (measured here, `ENGINE_PREFAB_LOAD_PROFILE=1`,
Ruins view, 300 frames): ~800 object layers (7x7 loaded cells x ~15 layers, plus near blocks); the
near blocks do not churn (all 456 rebuilds in the first 50 frames). The layer builds themselves
total ~1.9 s, almost all `mesh_buffer_backend_create`, and one buffer upload is allowed a frame
across all layers (`prefabUploadAvailable`), so with hundreds of distinct meshes the handover is
bound by frame count: minutes at this PC's ~120 ms frames, roughly 5-10 s at the target's frame rate
(estimate, not measured). Changed: while Play waits for the world only the build budget limits
uploads, and `SceneSettings::prefabUploadsPerFrame` (Properties, default 1) sets the allowance while
playing. That did not make the city's world wait finish: of its 30 s, 26 s go to terrain cells
streaming in at all ("cell not loaded"), and the cells around the camera keep arriving after play
starts (pending layers 88 at the first frame, ~500 fifty frames later). Next to look at: what a city
cell's load costs (its ~15 object layers, BuildingAssembly builds and colliders; one building made
284,702 collider triangles).

### City cell load profile (2026-12-04)

Profiled with VSDiagnostics CPU sampling + xperf (method of `.local/routes/profile_sim.py`), Ruins view,
`manhattan_apocalypse.scene`, start to 150 measured frames. Summaries in
`.local/apocalypse/profile/city{1,2,3}/profile.txt`. Simulation thread, this PC:

| run | sim samples | sim thread ends | change |
| --- | --- | --- | --- |
| city1 | 126,818 | 50.4 s | before |
| city2 | 81,130 | 35.8 s | kit doors drawn instanced beyond `doorDistance` |
| city3 | 70,369 | 32.8 s | + decoded `.mesh` cache, texture path cache |
| city4 | 66,982 | 31.4 s | + meshes from one file share its GPU buffers |
| city5 | 65,302 | 31.2 s | (rerun for the BuildingAssembly breakdown) |
| city6 | 70,905 | 30.5 s | + Vulkan static uploads not waited for, welded indexed colliders |
| city7 | 70,909 | 28.8 s | + upload slots (staging, pool, fence) recycled |
| city8 | - | 26.7 s | + device-local memory arena (64 MB blocks) |
| city9 | - | 25.4 s | + host-visible buffers in mapped arena blocks |
| city10 | - | 25.2 s | + arena free-list search bounded per block |

Sample counts include the frames after loading, so the end time is the better measure. With city7 the
captures at 400 warmup frames show the ruin, ivy and overgrowth layers that earlier runs had not
handed over by then (same data files).

- **Door objects** were the top cost (SpawnDoors → InstantiatePrefab 20.7 %): every kit door of every
  building was a prefab instance. `BuildingAssembly::doorDistance` (default 60 m, was 0) keeps them
  objects only near the camera; further out `Build` draws the kit's door parts with the modules, posed
  at their state. The parts come from the kit's door `"parts"` (mesh, material, offset, yaw) or else from
  the door prefab's Mesh/Material components (`BuildingKitDoorParts`, cached). A door state change
  rebuilds the drawn doors. Left: 4.9 % for the doors within 60 m (interior doors with the colliders).
- **The same mesh files read again per instance** (Mesh::LoadFromFile 22.6 %, of it
  ValidateAuthoredGeometry 9 %): each object's own load and each of its authored LOD levels
  (`PrepareAuthoredLods`) opened, read and validated the file. `Mesh.cpp` `NativeMeshCache` keeps
  decoded `.mesh` geometry by resolved path (512 MB, least recently used out; write time rechecked at
  most once a second; `SaveNativeFile` clears it). Now 6.9 %, the copies.
- **Buffers per copy** (Mesh::CreateBuffer 9.6 %): the GPU buffers were already shared by content
  (`AcquireMeshBuffer`), but every copy (each object and each of its authored LOD levels) still converted
  its vertices to the surface format, hashed them and compared every byte to find the shared buffer. A
  mesh loaded from a cached file now takes the buffers the first mesh made from it
  (`Mesh::FileBuffers`, weak, per factory), while its configuration revision is the one it had at
  `LoadFromFile` (any later change, geometry or not, goes the normal way). Now 6.2 %, left: generated
  geometry (shadow proxies, curbs, far terrain, first loads of shared parts). A/B captures with the
  sharing and the mesh cache off were identical.
- **Vulkan static buffer creation** (`VulkanBufferFactory::CreateStaticVertexBuffer`, behind every
  `mesh_buffer_backend_create`, so also the prefab layers' handover): each buffer made a staging buffer,
  a command pool and a fence, submitted the copy and waited for the GPU, then freed them all. The copy is
  no longer waited for (same queue as the frames; its barrier orders it before later vertex reads;
  `VulkanPendingUpload`, and destroying a buffer waits for its copy), and finished slots are reused
  (`VulkanUploadRecycler`: 32 slots, 128 MB staging kept). 2,933 -> 1,827 samples; left: the driver's
  device-memory allocation per buffer. `VulkanMemoryArena` now binds static (device-local) and
  host-visible buffers at offsets in 64 MB blocks per memory type (first fit, neighbours merged on free,
  one empty block kept; host-visible blocks mapped once; ranges over 16 MB get their own allocation):
  1,827 -> 683 samples, 28.8 -> 25.2 s. Validation layer: no new errors. DX11/DX12 unchanged.
- **Vulkan upload batching (2026-12-05):** static buffer copies no longer submit one by one.
  `VulkanUploadBatcher` (VulkanGraphicsBuffer.cpp, one per buffer factory, made with its first static
  buffer) records each copy into the open batch: one command buffer and 8 MB of staging per batch
  (copies 16-byte aligned; a buffer over 8 MB gets staging of its own), one transfer -> vertex-input
  barrier at the end. A batch is submitted when it is full and otherwise just before the frame's own
  submit: `VulkanQueueMutex.h` has before-submit hooks (`VulkanAddSubmitHook`/`VulkanRunSubmitHooks`),
  run under the queue mutex in `VulkanRenderCore::EndFrame` and `WaitIdle`, so the copies land on the
  queue ahead of the frame that draws them. Lock order: queue -> hooks -> batcher. A `VulkanPendingUpload`
  is now its batch (slot, fence); waiting on one never yet submitted submits it first. Validation layer:
  no new errors (the pre-existing polygonMode-01507, CopyBuffer-renderpass and PipelineBarrier-07889 ones
  remain); captures unchanged. Load time not measured cleanly yet.
- **BuildingAssembly::Build breakdown** (city5, 15.8k samples): InstancedPartDraws::Build 31 % (mostly
  first loads of distinct kit meshes and levels: genuine, would need loading off the simulation thread),
  BuildDoors 21 % (door objects within 60 m), BuildColliders 14 %, Assemble 13 %, BuildShadowProxy 11 %
  (its buffer creation). Colliders now weld each source mesh's corners once (cached per file) and build
  one indexed mesh: 2,205 -> 387 samples. Assemble lays out every room's furniture and drops it when the
  building is not furnished; skipping it would shift the furnisher's and WreckFloor's random sequences
  (doors and collapsed partitions would move when a building opens), so it stays (~2 %).
- **Texture paths** (`Material.cpp` ResolveTexturePath) asked the filesystem up to four times per texture
  per material load; cached like `Mesh::ResolveFilePath`.
- Left on the simulation thread: BuildingAssembly::Build 23.7 % (InstancedPartDraws::Build 10 %),
  RoadKit::PrepareGeometry 6.9 %, prefab path stats in
  `PreparedPrefab::Load` (worker). Main thread: `Scene::Load` far terrain colours (`ComputeFarColors` →
  `ReadBakedPaint`, ~15 % of it), and shutdown (`~Scene`) is slow on huge vertex vectors.

## City culling (2026-12-04, for interiors in every building)

Four steps so that real interiors everywhere stay cheap (most are behind walls):

1. **Furnishings cast no sun shadows.** `InstancedPartDraws::Part::castShadows`; `BuildingAssembly::Build`
   clears it for meshes placed only with `interior.prop.`/`interior.debris.` roles. Changed the same day:
   the interior structure (floors, partitions, stairs) casts, and a building with an interior gets no solid
   shadow proxy, because the proxy sat inside the walls and leaked sun along them. Shadow passes have no
   occlusion culling, so furnishings were the big part.
2. **Buildings occlude.** `BuildingAssembly::occluder` (on by default, Culling section): the outline prism
   0.3 m outside the walls and above the roof, on the shadow proxy object as `occluderIndices`, with
   `Mesh::cameraOccluderBackFaces`. The CPU occlusion buffer rasterizes only its far side
   (`OcclusionBuffer::Occluder::backFacesOnly`), so it hides what is behind the building, never its own
   rooms seen through windows, and is skipped while the camera is inside its bounds. The buffer also feeds
   the GPU instance cull and whole-block culling. Needs the scene setting `cpuOcclusionCulling` (the city
   scenes had it off; on now in the apocalypse scenes via `apocalypse_test_scene.ENVIRONMENT`;
   `manhattan_kits.scene` is the user's and still has it off). Assembly test: 1 building occluder hid 294
   draw items behind it, the shop interior still visible.
3. **Interiors culled per floor.** Interior meshes with 8+ placements are split into one placement block
   per floor; the renderer culls whole blocks (frustum, distance, CPU occlusion) before any placement test.
4. **Two-phase GPU occlusion** (`SceneSettings::gpuOcclusionTwoPhase`, on; `ENGINE_GPU_OCCLUSION_TWO_PHASE`):
   hoisted pool culls test last frame's pyramid at any move or turn and keep what it hid in the output's
   second half (InstanceCull.hlsl bit 27); before the first transparent draw the pyramid is rebuilt from this
   frame's depth (`SceneRendererLighting::BuildCurrentDepthPyramid`) and mode 3 re-tests that list into
   `Batch::retest`, drawn second. Single objects and GPU grass keep the move/turn limits (past them: the CPU
   buffer). `ENGINE_TWO_PHASE_TEST=1` makes phase 1 hide everything it tests (the image must not change);
   `=2` also skips the retest (the control: the image must lose things). Checked 2026-12-04 on the assembled
   tenement ("Assembly back"): Vulkan stress = normal (max diff 21), control lost the back wall and fire
   escape (53,500 px); DX12 stress = normal. Only pool batches (shared building parts, terrain layers) get
   the retest; prefab objects placed one by one (the apocalypse test scene's sets) are automatic batches.
   The split point of the output travels in `occlusion.y` (DX12 root descriptors have no size for
   GetDimensions), so two-phase is off while the occlusion probe runs.
   Costs a second depth copy and pyramid build per camera frame, and doubles pool output buffers.

## Apocalypse city benchmark (2026-12-05, measured on the dev PC, not the target)

`.local/apocalypse/bench/run.sh` (4 runs, Vulkan 1920x1080, warmup 400, 300 frames; `analyze.py` prints
median/p95 per field). Frame interval median/p95: Times Square 62/70 ms, ruins partly 81/93, ruins collapsed
76/88, Midtown loop (moving) 80/130. Every run logged "world not ready (timed out) after 30 s".

- CPU-bound: the render thread spends 50-69 ms in `prepare_handoff_wait_ms`, waiting on the prepare side.
  Big CPU items: `command_record_ms` 29-48 (camera 28-45), `shadow_record_ms` 15-22 (shadow scene prepare
  8-14), `scene_prepare_ms` 19-28, `detail_geometry_ms` 18-22 (budget 6), `prepare_prefabs_ms` 11-16 over
  ~800-970 prefab layers, `render_submission_ms` 9-18.
- Placement funnel ~1.1M placements tested per frame (765k outside the view, 65k-820k hidden by terrain);
  `instances_submitted` 150k-448k, ~1800 draws, 180-415M triangles submitted.
- GPU ~35-40 ms: opaque 13-16, shadow 10-15 (Midtown p95 41), instance cull 8-10, terrain under 2.
- CPU profile, Midtown loop (`.local/routes/profile_sim.py --tag midtown_loop --backend vulkan --route ""
  --scene .../manhattan_apocalypse.scene --warmup 400 --frames 300 --threads 4`; the script now takes
  `--backend`, `--frames`, `--warmup`, an empty `--route` for the scene's path camera, and `--threads N`
  for the next busiest threads). Simulation thread, inclusive: `PrepareRenderFrame` 45 %
  (`SharedPrefabParts::Flush` → `Apply` 17 %, 12 % in Apply itself; `BuildingAssembly::PrepareGraphicsResources`
  9 %, i.e. buildings rebuilt while moving: `Build` 7 % of which `SpawnDoors` 3 %, `Clear` 2 %;
  `PrepareFrameItems` 5 %, `RoadKit::PrepareGeometry` 4 %), `SceneRenderer::Render` 41 % (the camera cull
  lambda 17 %, of it `OcclusionBuffer::IsBoxHidden` 3.5 %; `SceneInstanceBatching::Prepare` 8.5 %),
  `Game::Update` 10 % (waiting on jobs). Render thread: Vulkan replay, `SetConstantBuffer` 20 % and
  `VulkanTextureSystem::Bind` 18 % (descriptor-set hashing). Leads: SharedPrefabParts::Apply every frame,
  building rebuilds during the flight, doors spawned as objects.
- Fixed (2026-12-05), both from that profile:
  - `SharedPrefabParts::Apply` re-listed every block of a dirty part each frame. On the Midtown loop
    that was ~150 parts a frame and ~1.1M blocks a second (`ENGINE_SHARED_PARTS_LOG=1` prints the parts
    applied and their changes once a second). The cause: road kits (cars, street lights, signs, ~1,400
    blocks per part) still building for the first time, a few a frame for minutes after load ("world not
    ready" in every run). Apply is now incremental: an entry keeps the mesh's block list with a slot per
    loose block and per merge cell, and Attach/Activate/release record changed ids. Apply moves only those
    blocks and re-merges only the touched cells (BuildingAssemblyTests `TestSharedPartsIncremental`).
    Apply went from 21 % to 5.4 % of the simulation thread (self 15 % to 1.2 %; MergeBlocks is the rest).
  - Buildings rebuilt whole whenever the camera opened or closed an interior, its colliders or its door
    objects. BuildingAssembly now splits its draws into the shell (`m_draws`, `Signature`) and the streamed
    part (`m_streamDraws`, `StreamSignature`: furnishings, drawn door leaves, door objects, colliders);
    camera changes call `RebuildStream`, which keeps the shell attached. 10.9 % to 6.7 %; what is left
    is mostly `SpawnDoors` (door prefabs instantiated near the camera).
  - Midtown loop with the profiler attached: frame median 79.5 to 72.1 ms, scene prepare 27.6 to 16.3,
    prepare_prefabs 15.6 to 4.8 (dev PC). Still open: road kits finish their first build minutes after
    load, and the render thread's Vulkan replay (`SetConstantBuffer`, `VulkanTextureSystem::Bind`).
- Performance overlay (2026-12-05): stacked bars for the simulation thread, shadow worker and GPU stages
  with the five biggest parts named, a counts row (triangles, draws, instances, placements tested...).
  `ENGINE_PERF_OVERLAY_IN_CAPTURE=1` keeps the overlay in captured frames to look at it.
- A/B script: `sh .local/apocalypse/bench/ab.sh "tag:ENV=val ..."` (Midtown loop, 1080p Vulkan, warmup 400,
  300 frames) → `.local/apocalypse/bench/ab/<tag>/`; compare with `BENCH_DIR=.local/apocalypse/bench/ab
  RUNS=a,b python .local/apocalypse/bench/analyze.py`. Run-to-run noise on the median is about 5 ms.
- Cost of content (2026-12-05, dev PC, GPU ~50 ms): interiors and road kits together ~20 ms of GPU
  (opaque 17.8, instance cull 11.9, shadow 11.5 with them; ~30 ms total without).
- Per-building cull groups (2026-12-05): every block of one building's shared parts carries an
  `InstanceCullGroup` (the building's box); a camera pass tests the group once (frustum, then terrain
  occlusion) and skips all its blocks. Midtown median 70.4 → 66.0 ms. `ENGINE_CULL_GROUPS=0` for A/B.
- Parallel tile gathering (2026-12-05): the hoisted automatic groups gather their block tests and tile
  lists on the render jobs (`GroupGather`), then capture draws in order. Submission 12.4 → 6.4 ms, but
  `render_other` rose 12.6 → 18.2 ms; median 71.5 → 69.1 (noise). Kept on; `ENGINE_PARALLEL_GATHER=0`.
- Far meshes / HLOD (2026-12-05): `BuildingFarMeshes` (one per scene; on "Manhattan terrain") draws
  buildings past `nearDistance` (150 m) as their baked far mesh: everything the building draws (shell,
  structure, furnishings) merged per level and simplified by vertex clustering (face-direction buckets,
  vertex colours from material colour × texture), glass kept on its own material. A cell whose buildings
  are all far draws as one opaque mesh plus one per glass material. Near buildings keep parts, interiors,
  doors, colliders. Midtown loop median 68.2 → 46.8 ms (clusters 0.15/0.45 m), 41.0 ms with 0.4/1.2 m
  (the defaults now; looks the same through the haze, distant towers lose a little window grid). High view
  over Times Square 48.4 → 25.3 ms, image unchanged. GPU still ~45 ms (opaque 14, instance cull 9, shadow 11).
  - Cache: `.local/cache/far_buildings/<cell key>.farmesh`, format v2 (positions 16-bit in the building's
    box, delta coded; zigzag varint indices; zlib): 2.8 MB per Midtown cell (v1: 7.7). The cell key is
    order-independent (`BuildingFarMeshCellKey` sorts the building keys). `BuildingFarMeshBake <archive>`
    bakes the whole city ahead of play; the runtime bakes a missing or edited cell on first sight, and the
    benchmark's residency wait counts those bakes as unsettled far objects.
  - `ENGINE_FAR_BUILDINGS=0` leaves every building on its parts (A/B); `ENGINE_FAR_BUILDINGS_LOG=1` prints
    cells, bakes and far/near counts.
  - Kept beside the scene: `Assets/Apocalypse/Terrain/Manhattan/FarBuildings/` (2,597 cells, 37,641
    buildings, 7.8 GB; baked in 8.5 min here). Not in git since 2026-12-11 (`*.farmesh` ignored, LFS rule
    dropped): build output, rebuilt on start. `BuildingFarMeshes::Start` (`rebuildOnStart`, default on)
    compares `bake.stamp` in the cache (the archive's path, size and write time; the far settings) and, when
    it differs, bakes every archive cell whose file is missing before the first frame
    (`BakeBuildingFarMeshArchive`, shared with `BuildingFarMeshBake`; `rebuildJobs` workers), deletes the
    files no cell names, then writes the stamp. A fresh checkout bakes it all on its first start (~8.5 min);
    `tools/build_apocalypse_city.py` rewriting the archive triggers it too. `ENGINE_FAR_BUILDINGS_REBUILD=0`
    skips the check for a run, `=force` bakes every cell again.
- Sun shadows in the city (2026-12-05, Midtown loop): cascade 0 is redrawn on ~245 of 300 frames
  (moving camera; `shadow_cascades_refreshed` is the bit mask), and that redraw was 11.3 ms of GPU.
  Bisected by skipping casters by object name (a temporary filter, removed): road kits (cars, props;
  every LOD band cast at every distance) ~4.2 ms, the "Buildings" stand-in layer ~3.1, kit building
  shells ~1.3, doors ~0.3; far meshes and furnishings ~0. Trimming the cascade box behind the receivers
  changed nothing (sun ~57° up). The cost follows placement counts more than geometry: road kit blocks are
  merged per 2048 m cell and stand-in parts hold 56k-138k placements, so every refreshed cascade walks them.
  Fixed: road kit items take `shadowDistance` / `shadowLod` (kit-wide defaults, per item override;
  `InstancedPartDraws::Part::shadowDistance`/`shadowBand` → `runtimeShadowDistance`, `fixedShadowLodBand`);
  the apocalypse kit casts props to 40 m and vehicles to 120 m with LOD 1. The stand-in layer casts with
  LOD 0 only (`shadowLod` 0; it never switches levels, so the image is the same). 11.3 → 8.7 ms, images
  unchanged.
  The real cause of "cost follows group count" was the cull, not the casters: shadow passes culled each
  instanced group just before its draw, and on Vulkan `BeginComputePass` ends the depth render pass and
  `EndComputePass` begins it again with a load (the whole atlas), once per group per cascade (~1,400 per
  frame). Now every redrawn cascade's groups record their culls first (tiles gathered on the workers, as
  the camera's hoisted culls), one compute pass runs them, and the cascades replay the captured draws
  (`DirectionalShadowSubmissionContext::hoistCulls`; `ENGINE_HOIST_SHADOW_CULLS=0` for A/B). Shadow GPU
  9.1 → 1.95 ms median (p95 22.3 → 4.7), frame 39.9 → 37.1 ms; Times Square and ruins images unchanged
  (differences are wind). Caching cascade 0 was dropped: the whole shadow pass is now ~2 ms, and the frame
  is no longer GPU-bound (GPU stages ~28 ms against a 37 ms frame; camera recording 16 ms CPU, prepare
  hand-off wait 26 ms).
- GPU stage timings overlap on Vulkan: each stage begins with a TOP_OF_PIPE timestamp and ends with
  BOTTOM_OF_PIPE, so a stage also counts the tail of the work before it. "Instance cull" (8.8 ms) was only
  ~2 ms of culls: skipping the camera's cull dispatches (temporary switch, removed) left 6.7 ms. Do not sum
  the stages as GPU frame time.
- Placements sent to the camera's GPU cull (temporary per-object tally, Midtown loop, 2026-12-05): ~345k
  a frame from the top 60 parts. Stand-ins and trees ~136k (Primitive/Impostor/Leaves, object-layer blocks
  1.1-1.7 km long), building parts ~113k (blocks under 250 m), road kit ~96k (2,048 m merge cells).
  Tried and reverted:
  - compact object-layer blocks (`PackPlacementBlocks` in Z-order within 2 x 2 group spans; it packs rows
    of 256 m tiles into strips today): blocks 1.6 km → 480 m, but the stand-ins (drawn at every distance,
    mostly in view) still sent 26k instead of 29k; frame 37.1 → 39.4 ms (noise);
  - road kit `mergeCell` 256 m: placements 436k → 298k, but camera recording 16 → 36 ms and frame 65 ms (the
    block count, as the kit tool's note on 512 m says). The GPU cull is not worth more CPU.
- CPU profile, Midtown loop (2026-12-05, after the hoisted shadow culls): the simulation thread is the
  critical path (busy ~98 %; the render thread ~38 % of it). `BuildingFarMeshes::Run` 8.7 % (re-merging a
  cell's far meshes on this thread whenever one of its buildings went near/far: `Append` 5.4 %),
  `PreparePrefabInstances` 7.3 %, `PrepareFrameItems` 7.3 %, `RoadKit::Pending` 4.8 %, texture publishing
  5 %, `SceneRenderer::Render` 36 %. Render thread: `SetConstantBuffer` 21 %, `VulkanTextureSystem::Bind`
  19 %, `DrawInstancesIndirect` 19 %, `DispatchCompute` 12 %.
  Fixed:
  - far meshes merge on a worker (`BuildingFarMeshes::StartMerge`/`ShowMerge`); the cell keeps drawing its
    old objects until the merge shows, and a far building drops its parts only once a shown merge holds
    it. Frame 37.1 → 35.1 ms, p95 85 → 60, scene prepare p95 52 → 27;
  - the road kits' input hash used the scene's structure revision, which far meshes, doors and interiors
    change almost every frame, so every kit's `Pending` check ran again; it now uses the RoadKit component
    revision. 35.1 → 33.2 ms (p95 57).
- 60 fps budget, Midtown loop (2026-12-05, 33.2 ms median, this PC). Per frame → per second at 30 / 60 fps:
  - camera triangles drawn ~2.7M (placements 2.47M, terrain 0.2M, meshes 3k) → 81M / 161M per second;
  - rejected (never vertex-shaded): 1.66 billion triangle-equivalents (beyond distance 977M, outside view
    670M, occluded 12M, terrain 3M); drawn is 0.15 % of what the parts hold;
  - "touched": 447k placements a frame tested by the GPU cull (13.5M / 27M per second, ~2 ms GPU);
    `triangles_submitted` (562M) is those placements times their mesh, not work done;
  - draws 1,639 + cull batches 1,381 a frame (98k draws, 83k cull batches a second at 60);
  - objects 50,214 loaded, 3,421 meshes, 834 prefab layers (17 visited a frame).
  Frame chain (simulation thread): update 4.6 + prepare hand-off 22.1 (scene prepare 5.2, recording 16.2;
  the shadow pass records 7.9 in parallel) + 6.5 not yet itemised = 33.2. For 16.7 ms: update ≤ 4,
  prepare ≤ 3 (p95 24.6 today), recording ≤ 7 (9.3 µs a draw today, so ≤ 4.3 µs at 1,640 draws, or
  fewer draws), the rest ≤ 2. Render thread 9.8 ms fits.
  Added since: `gpu_frame_ms` (top-of-pipe to bottom-of-pipe each frame, not overlapped with the
  previous one) 19.4 ms median, p95 22.4, so the GPU is also ~3 ms over 16.7; `shadow_drawn_triangles`
  159k median, 1.4M p95 (lagging readbacks, approximate).
- Speed-up plan, 2026-12-05 (Midtown loop, this PC). Constraint: nothing a player sees may be faked or
  differ between players, so no impostor interiors, no hidden doors; the gains come from doing the same
  drawing with less CPU per draw.
  - Camera recording 14.6 ms a pass: candidates 0.8, draw preparation 4.7 (filter 1.15, setup 1.9,
    material 0.94), LOD and batching 2.8, terrain VT 0.45, hoisted gather and cull recording 2.7, prepass
    0.25, replay 1.1, AO/pyramid/end 1.75. Setup emplaces a ~2.5 KB `PreparedDraw` per draw and repeats
    path lookups, probe sampling and a shared lock each frame for objects that did not change.
  - Draws by kind (1,649): door objects 273 (interior door leaves 237, roll gates 36, objects inside the
    60 m `doorDistance` / `colliderDistance`), far-mesh objects 115 (94 of them glass), shared prefab
    parts in band and range splits (Primitive 95, Concrete/Break/wall/trim ~43 each), distant terrain 49.
  - GPU, workload counters (`ENGINE_GPU_WORKLOAD_COUNTERS=1`, frame 22.2 ms with counters on): opaque
    other 5.6 ms, 2.57M primitives, 4.5M pixel-shader invocations (~2.2 per pixel at 1080p after the
    depth prepass); terrain 2.1 ms, 1.1M; shadows 2.2 ms with 17.5M pixel-shader invocations for 161k
    primitives (suggests opaque casters still run a fragment shader; not yet checked); trees/foliage < 1.1 ms together; AO 0.6,
    clouds 0.5. The instance-cull timer (9.4) overlaps other stages; exclusive timing is needed to split
    the rest.
  - VRAM: 2.7 GB used of 24 GB; textures 1.37 GB resident of a 10.4 GB budget. Textures are not what
    limits the frame rate (they hit the budget nowhere). Spare VRAM helps speed only where it replaces CPU
    work: retained per-object draw data on the GPU, a bindless texture table, cached static shadow
    cascades, merged geometry kept resident instead of re-merged.
  - Order (todo.md): retained draw records, door leaves drawn with their building while their objects
    keep interaction and state, parallel preparation and LOD/batching, bindless textures and a constant
    ring on the render thread, depth-only shadow pipelines and exclusive GPU timing, then settings.
  - Done 2026-12-05, retained draw records (`Frame/RetainedDraws.h`): a camera draw's finished record
    is kept while its object-side inputs are unchanged (material revision, the material's GPU textures,
    lighting band and switches, blended, spatial manipulator; scene-wide: ambient, sky lighting,
    environment map, shadow and unlit modes); the next pass copies it and rewrites only the per-frame
    fields (`applyRetainedFrameState`, sharing the rebuild's helpers). Sprites, terrain, skinned,
    morphing, posed, warped, preview, light-probed and baked-lit draws always rebuild. Component
    configuration revisions now start at a per-instance value (`Component::FirstConfigurationRevision`)
    so a new material at a reused address never matches an old record. `ENGINE_RETAINED_DRAWS_VERIFY=1`
    rebuilds every hit and compares the bytes: 0 mismatches over the Midtown loop, ~99 % of eligible
    draws reused (1,200-2,500 hits a pass, 0-50 rebuilt). Per-draw loop (`ENGINE_RENDER_PHASE_LOG`):
    setup 0.9-4.0 → ~0.1 ms, material 1.1-1.9 → ~0.2 ms, terrain/texture 0.3 → 0.16, the hits' own
    copy-and-patch ~0.7-1.0 ms; net ~2.5-4 ms less a camera pass; camera recording median 19.9 → 16.5 ms
    (phase-log runs). Filter (1.5-3.5 ms) is untouched and now the largest part. `ENGINE_RETAINED_DRAWS=0`
    turns it off.
  - Done 2026-12-05, doors drawn with their building: running, `BuildingAssembly` draws every door leaf
    (kit doors and interior leaves) in its own `m_doorDraws` at its state, near or far; door objects
    inside `doorDistance` / `colliderDistance` stay for their colliders and `Door` state but do not draw
    (`Mesh::SetDrawnByOther`). A door state change (`Door::SetOpen`, `SetDoorState`) redraws only the
    door draws: objects, colliders and furnishings stay. Interior leaves now cast sun shadows (their
    objects did). Midtown: mesh objects reaching the camera's candidate list 761 → 149, draw candidates
    1,648 → 1,435; submitted draws unchanged (~1,555: the door objects were already merged into
    automatic instanced batches), so the gain is per-draw CPU preparation. Ruins view A/B: identical
    but for wind and one pixel column of a door's glass.
  - Done 2026-12-05, recording lock: the camera waited ~1-2 ms a frame on `m_recordingMutex` (a plain
    recursive mutex despite `LockRecordingShared`), which the parallel shadow pass holds for
    milliseconds through its instance batching (registration, tile preparation, pool upload). Waits
    by call site (temporary per-site timers): the band test's placement LOD-range cache (one lock per
    instanced draw, ~1 ms a frame), its cleanup, the material-record section, the terrain sun-shadow
    map, the shader source cache and the shader pipeline cache. None of these are shadow-pass state
    except the last two: camera-only state now takes `m_cameraRecordingMutex`; the shader source and
    pipeline caches have their own short locks (`m_materialShaderSourcesMutex`,
    `m_materialShaderPipelinesMutex`; publishing happens in frame preparation). Camera waits: 0. The
    filter's band part 1.1-1.5 → ~0.3 ms; the shadow worker now does the (rarer) waiting.
  - Filter after both (per camera pass, phase-log run): early rejections 0.2, LOD scale 0.2 (0.9 every
    ~3rd frame: the detail-cost input every 100 ms), band 0.3-0.4, lighting policy 0.05, retained lookup
    0.4 ms.
  - Clean interleaved A/B, retained records off/on (no phase log, quiet machine): camera recording
    13.0/12.7 and 14.3/13.6 ms, frame 29.6/29.7 and 33.2/32.1 ms (noise ~4 ms). In clean runs retained
    records save ~0.5 ms of recording; the 2.5-4 ms of the per-draw sections were measured with the
    phase log on, which inflates them. Against the morning baseline (`kitrev`: recording 15.3, frame
    33.2) recording is ~13 ms, mostly from the lock change.
- Spikes, evening 2026-12-05 (Midtown loop): p95 frame 60 → 54-59 ms, scene prepare p90 27 → 23.5; median
  unchanged. Causes and fixes: door leaves removed as non-retirable objects drained the GPU (~1,500 drains
  a run; `Door`, `PrimitiveObjectCollider` are now retirable, removal batched in `Scene::RemoveObjects`);
  first-time part meshes loaded on the main thread (~0.9 ms each; now a dedicated reader thread,
  `InstancedPartDraws` `MeshReader`, the part joins a later build; `ENGINE_ASYNC_PART_MESHES=0`); runtime
  graphics preparation and door spawning unbudgeted (scene setting `runtimeBuildBudgetMs`, 4 ms;
  `ENGINE_RUNTIME_BUILD_BUDGET=0`). Left: `BuildingFarMeshes::Update` up to 15 ms (a `job.wait()` on
  unload, per-frame `byCell` rebuild), removing ~360 doors ~9 ms, single building builds 5-18 ms.
- Two-level culling: instance blocks wider than 256 m (9,452 of 20,220; road kits and far blocks span km)
  are Morton-sorted once and cut into ≤128 m / ≤512-placement runs (`InstanceData::cullRuns`); the
  camera tests runs (frustum, terrain occlusion, distance band) and emits only passing spans.
  `ENGINE_CULL_RUNS=0`.
- Opaque depth prepass: opaque instanced groups (kit buildings, props) join the foliage prepass and
  replay depth-equal. Prepass 0.14 → 0.85 ms, opaque shading -1.3 to -1.8 ms; net ~1 ms GPU. Images
  unchanged. `ENGINE_OPAQUE_DEPTH_PREPASS=0`.
- Barrier batching (the big one): every hoisted cull output had its own `vkCmdPipelineBarrier`, and
  every cull readback copy sat between an ALL_COMMANDS barrier and a host barrier (~680 GPU drains a
  frame). Packet replay now hands runs of `StorageBarrier` / `CopyBuffer` to
  `IGraphicsContext::StorageBarriers` / `CopyBuffers` (Vulkan: one global memory barrier; one barrier
  pair around all copies; DX12: one `ResourceBarrier` list). Vulkan Midtown, two pairs: gpu_frame
  20.8 → 13.0-13.4 ms, instance cull 10.4 → 3.8, shadow 1.8 → 0.8; frame 36 → 34 ms (now CPU-bound).
  DX12: no change (cull 6.4 ms either way), and its frame is ~55 ms against Vulkan's ~34 in the same
  bench. `ENGINE_BATCH_BARRIERS=0`.
- Pipelined recording (Vulkan, 2026-12-05): the simulation side recorded frame N+1 only after the render
  thread had replayed frame N (`RenderLoop::BeginFrame` waited for the Draw), so the frame was replay
  (~9.6 ms) plus prepare and record (~19.8 ms) back to back. Now `IGameRenderer::BeginRecording` only waits
  for the GPU to free the recording slot (`VulkanRenderCore::WaitForSerial` on the token of the frame that
  last used it). It selects the per-slot engine resources (`PrepareRecordingFrame`), and the render
  thread begins its own frame (`PrepareReplayFrame`) when it replays. The texture system's upload list is
  locked, because textures are now created while the render thread polls uploads. Midtown, two pairs:
  median frame 29.7/30.5 → 23.0 ms, p95 51 → 35-38 ms, latency 39-40 → 33.5 ms, GPU unchanged (~12 ms).
  `ENGINE_PIPELINED_RECORDING=0`; it is off when worker recording is on.
- TAA on Vulkan (2026-12-05, after the game switched to Vulkan): `VulkanPostProcess::RenderTemporal` runs
  the shared `TemporalResolvePS` (SPIR-V `PostProcess.Temporal.PS.spv`) like DX12. It uses two history
  images and samples the scene depth through a depth-aspect view (the depth goes to the read-only layout
  for the pass), then copies the resolved image over the scene colour before bloom, exposure and compose.
  The game renderer sets `SupportsTemporalAntiAliasing` on its factory, so the camera jitters; editor
  Vulkan views do not yet. Native resolution only (Vulkan has no render-scale upscaling).
  First A/B: TAA cost +2.5 ms of recording (GPU unchanged). The camera pass adopts the CPU occlusion buffer that
  the shadow pass started only when the view-projection is bit-identical, and the jittered matrix never
  matched, so every TAA frame built the buffer twice (DX11/DX12 too). The occlusion buffer now uses the
  unjittered matrix. Midtown after the fix: on 24.1 / off 23.7 ms median, record 14.9 / 14.5 ms.
- 80 fps plan, step 1, DX12 (2026-12-05 night; todo.md "80 fps in the city"). Baseline 22:07, interleaved
  pairs: Vulkan 23.0 / 23.3 ms, DX12 45.0 / 45.1 ms. DX12 ran every stage back to back and its GPU was
  slower (cull 6.3, opaque 11.4 ms). Changes:
  - pipelined recording on DX12 as on Vulkan (`DX12GameRenderer::BeginRecording`; the factory's
    `PrepareRecordingFrame` / `PrepareReplayFrame`; the recording thread waits on its own fence event).
    The factory keeps the scene depth's "copyable" and "single sample" as values, because the target can
    be replaced on the render thread (MSAA change) while recording asks;
  - compute passes: a DX12 transition is a queue-wide wait, and each hoisted cull moved its output to
    unordered access on its own, twice (before the reset and again after the mid-pass barrier run).
    Packet replay now hands each pass's buffers to `PrepareComputePass` (one barrier), and inside a pass
    `StorageBarrier(s)` issue UAV barriers only; `EndComputePass` moves everything to the read state at
    once (an open pass is closed before any draw or depth/colour pass). DX12 GPU frame 17.6 → 9.4 ms,
    instance cull 6.6 → 0.36, opaque 12.3 → 4.7, prepass visibility 1.8 → 0.1. Ruins view A/B: same
    image but wind. `ENGINE_BATCH_BARRIERS=0` / `ENGINE_DX12_DEFER_COMPUTE_READS=0`;
  - the shared texture heap bound once per context (was `SetDescriptorHeaps` per texture), buffer
    keep-alive once per resource and frame (was a lock and set insert per bind);
  - `gpu_frame_ms` on DX12 (queries 0/1 of the timing heap, `StartFrameTiming`).
  Midtown loop, DX12: 45 → 34 ms median (pipelining off: 42). The frame is now the simulation thread:
  update 6.2 + scene prepare 7.8 + recording ~17 ms; render thread 12.6, GPU 9.4.
  Second pass (same night, CPU profile of the DX12 sim thread):
  - `D3D12BufferRecycler` (DX12GraphicsBuffer.h): buffers up to 16 MB get power-of-two sizes; destroyed
    ones return to buckets and are reused once only the pool holds them and 4 frames passed (state
    restarts at the creation state: buffers decay to COMMON). Misses are placed resources in 64 MB
    buffer-only heaps (up to 768 MB per heap type); placed ones always return to the pool, so a heap
    range is never aliased. Contents are not cleared, as with Vulkan's arena. A/B:
    `ENGINE_DX12_RECYCLE_BUFFERS=0`, `ENGINE_DX12_PLACED_BUFFERS=0`.
  - Keep-alive and packet tracking stamp a generation/packet id on each buffer and texture instead of
    per-context hash sets (render thread spent 21 % in them); the GPU address is cached per buffer.
  - Prefab source probe compares all already-resolved sources in one frame (one a frame redid the whole
    lookup each frame); far-building merges orient winding and measure bounds on the worker
    (`Mesh::PrepareTerrainGeometry`); render-slot pruning asks the scene's object-id map instead of
    sorting every object.
  Midtown loop DX12 34.3 → ~26.7 ms (p95 ~40); Vulkan 22.9. Ruins view unchanged but wind.
- 80 fps plan, step 2.1 arenas (2026-12-06; groundwork for one cull dispatch per pass, no timing change:
  Midtown loop DX12 26.4/26.8 ms on vs 26.5/26.0 off, Vulkan 23.4):
  - `D3D12BufferArena`: upload/readback buffers up to 1 MB are views into 32 MB persistently mapped
    chunks (`ENGINE_DX12_BUFFER_ARENA=0`); `IGraphicsBufferFactory::CreateArenaStorageBuffer(role, …)`
    puts GPU-written storage (instance batch outputs, retest lists, prepass compacts) in one Default-heap
    arena per role, 64 MB chunks, ranges up to 16 MB (`ENGINE_DX12_STORAGE_ARENA=0`, or a role mask;
    other backends create an ordinary buffer). A view's GPU address and copy offsets include its range
    offset; freed ranges wait `FreeSettleFrames` (6 frame generations; `ENGINE_DX12_ARENA_SETTLE`).
  - Ranges of a role share their chunk's resource state, so one role per job keeps a dispatch from
    reading and writing one chunk (cull writes Output; retest reads Output, writes Retest; compaction
    reads Output/Retest, writes Compact). Draw-time reads (`SetStructuredBuffer`, indirect draws) now
    restore the full read state when another range's cull or compute read left the chunk in UAV or a
    narrower read state; compute reads no longer narrow a wider read state. D3D12 debug layer: no
    errors with or without the arenas.
  - Step 2.2 job tables (same day): the hoisted camera culls whose input and output share arena chunks,
    placement pool, occlusion buffer and view run as one reset and one cull dispatch per table
    (`InstanceCullJobs.hlsl` CSJobs; `SceneRendering.cpp` runDeferredCulls; `ENGINE_CULL_JOBS=0`). The
    table (`InstanceCullJob`, 48 bytes) gives each batch its byte offsets, its run of the dispatch's
    groups (binary search per group) and its own selection/reach/half; the cull is InstanceCull.hlsl
    `CullTile`, whose buffer access goes through macros (CSMain keeps structured buffers; the jobs build
    reads raw bytes, since arena ranges are 512-byte aligned, not 48-byte records). Bound through
    `IGraphicsContext::ComputeArenaBase` / `SetComputeWriteArena` and a t3 compute root SRV. Shader
    files live in a folder of their own name (`RenderUtilities::ShaderPath`). Midtown loop: ~120 culls
    in 1-2 tables, render thread 5.9/6.1 → 4.8/4.7 ms, frame 26.1/27.3 → 25.9/25.9 ms; Vulkan 23.3.
  - Image checks on the ruins view: runs fall into wind-phase clusters (the tree's shadow on the ground
    moves), which look like a ground-wide difference; compare the ground against several runs of each
    side before suspecting a change.
  - Step 2.6 first part (same day): the per-frame cost of unchanged instance batches.
    `PersistentInstanceBatches::Acquire` copies a batch's tile records and walks its ranges only when
    the records differ; it compares only the 16 bytes of draw constants. Batch keys (`SceneRendering.cpp`)
    carry a count, then the bound texture slots, not all 30. `InstanceTilePreparation` sweeps aged
    entries once a frame. Deferred-cull and retest lists reserve the last pass's size. Camera submission
    3.9 → 3.3 ms; frame unchanged within noise (the sim thread is still bound elsewhere).
    Second part: `DrawBatchPreparation::Staging()`/`PrepareStaged` keep the draw batch keys between
    views (rewritten in place, no allocation; an unchanged list returns the last groups). In a moving
    view the list nearly always changes (draws enter and leave), so the regroup itself was made cheap:
    per-slot and per-identity vectors stamped per build replace the hash set and maps. Batch build
    0.53 → 0.26 ms, camera record 13.3 → 12.8, frame ~25.9 → ~25.0 ms.
- Texture footprints (2026-12-06, `SceneTextureFootprints::Request`, `TextureFootprintCache`). The camera
  pass joined the async footprint request and waited ~1.4-2 ms on it (`render_retained_ui_ms`). Per
  camera view it was gather 4.2 ms (block frustum and cascade tests of every shared part, a cache slot per
  512-placement chunk, ~15k chunks), projection 4.7 ms wall / ~28 ms of worker time (~131k placements
  each projected into the camera and cascades), request 0.4 ms. Now:
  - The cache is keyed per placement source (instance data, revision, draw state) with its chunks as
    slots: one lookup per source, not per chunk.
  - Per-draw aggregate (was only the far forest's): an instanced draw walks its blocks and chunks every
    `RefreshFrames` (8) frames, staggered by draw, and reuses its combined demand in between; a draw
    seen for the first time walks at once. A block entering view can wait up to 8 frames for demand, the
    same latency chunks already had. Texture pointers are not cached: the request uses this frame's
    draws. Gather 4.2 → 1.4 ms.
  - Near chunks keep bounds per 32 placements (`GroupInstances`). A group's box with its largest scale
    bounds each of its placements, so groups are visited by box demand, highest first, and placements
    are projected only while a box can still raise the exact maximum. Skipped groups add their box
    coverage (coverage only ranks textures); groups whose shadow box is finite skip per-placement
    shadows. The demand maximum is unchanged (exact). Worker time 28 → 7.9 ms, projection wall 4.4 →
    1.8 ms; per-placement projections ~100k → ~23k.
  Midtown loop: join wait 1.99 → 0.02 ms, camera record 12.7 → 11.4/11.6, frame DX12 25.1 → 23.5/24.6,
  Vulkan 22.9 → 20.9 ms; texture resident ~1.0-1.05 GiB on both sides. A first try (per-source cache
  alone) did not change the gather: the lookups were not its cost.
- Parallel draw preparation (2026-12-06, SceneRendering.cpp `prepareItem`; `ENGINE_PARALLEL_DRAW_PREP=0`).
  The camera pass's per-draw loop is one lambda run in two modes. Fast (workers, camera views with
  retained records, ≥256 items): filters, and a retained record copied and finished
  (`applyRetainedFrameState`) into a per-item slot; returns 0 rejected, 1 drawn, 2 for the serial run.
  Workers only look up retained entries and placement LOD ranges (no insertion, no recording mutex; a
  missing or stale one goes serial), lock only the view's foliage pipeline map
  (`ResolveObjectPipeline`'s mutex argument), read the scene as `Scene::ReadDelegate`s, and add receiver
  counts to atomics. Then in order: the serial runs (into a scratch list), a prefix sum of places, and the
  records copied to their places on the workers. Retained hits ~1,260 of ~1,500; the ~200 serial items
  are terrain draws (never retained). Rebuilding those on workers was slower (they queue on the camera
  mutex for material records and terrain materials: loop 2.15 vs 1.7 ms) and was reverted.
  Pitfalls found: a lambda does not capture a `thread_local` (on a worker the name is the worker's own
  vector: crash); the placement-range cache's age stamp is written by the serial path only, so a fast
  path that required it fresh sent ~1,100 items serial.
  `JobScheduler::Wait` helped with any queued task, so the shadow thread ran camera-pass jobs (and the
  reverse) while its own loop was done; a loop's tasks now carry a group and a waiting thread helps
  only its own (workers still take anything). Midtown DX12 A/B: draw loop 2.4 → ~1.7 ms (parallel 0.24
  + in order 1.4), camera record 10.80/10.78 → 10.28/10.10, frame 22.65/23.09 → 22.28/22.01 ms. The
  shadow pass, recording alongside, is ~1.2 ms slower (4.8 → 6.0) while the camera loop holds the
  workers. Vulkan the same evening: every build including the pre-change one measured ~23-25 ms with a
  23 ms render thread (20.9 / 11 ms earlier): a machine-state change, not comparable.
- Update cuts (2026-12-06; Midtown DX12, update 4.84 → 3.0-3.3 ms, frame 22.28 → 19.4/20.3 ms).
  - Update loop: `Component::RequiresUpdate` defaults to true, so every object with only a collider,
    body, light or camera sat in the serial loop for an empty `Update` (4,026 objects, ~1,700 with real
    updates). Those types now return false. A new component with an empty `Update` should do the same.
    `ENGINE_UPDATE_TYPE_LOG` costs ~1 ms itself (a clock read and a string per object): never compare a
    logged run with an unlogged one.
  - Physics setup: `PrepareStep` ran `RigidBody::EnsureBody` for all ~900 active bodies every step
    (ancestor walk for a skeleton, two dynamic_cast loops). `EnsureBodyIfChanged` reuses the last good
    check while the owner's component list is pointer-identical (so the recorded colliders and mesh are
    alive and its own), its parent, world revision and portal piece are unchanged, every recorded
    configuration revision (body, colliders, owner mesh, skeleton) matches and no skeleton was added or
    removed (the step's stamp). Not cached: animated (skinned) collision, and empty bodies with a mesh
    collider (its mesh can arrive without a revision). Disabled bodies with no Bullet body return at once
    (~400 a step had torn down nothing). Scene-wide type revisions were tried first and failed: building
    colliders stream in and out somewhere in the city every frame. A process-wide configuration epoch
    failed too: TerrainObjectLayer and Transform mark themselves dirty every frame.
  - Transform gather (`Scene::GatherPreparedTransforms`): rebuilt whenever the structure revision moves,
    which is nearly every frame while streaming; one pass over ~50k objects for ~1,300-1,600 moving
    transforms. Chunks of 2,048 objects on the workers, static ones without a world cache settled after,
    on the owner: 1.3 → 0.33 ms. An incremental list would remove the rest.
- Parallel tile inputs (2026-12-06, `SceneInstanceBatching::Prepare` tile-input section). Each pass has
  ~26k block slots from ~3,450 unique pool registrations, and nearly all are unchanged from the last
  frame (2-45 misses a pass). A serial scan assigns each eligible draw its slot range, workers resolve
  slots with `PersistentInstancePool::FindUnchanged` (key, revision and count match: mark live, return
  the base; `Source::liveEpoch` is atomic for this), the misses `Register` in order (the pool is not
  locked), and workers fill the inputs. The lists are `thread_local`: bind references on the calling
  thread before the lambdas (same crash as the draw loop). Tile prepare 1.11 → 0.74/0.77 ms, shadow
  record 5.87 → 4.97/5.14, frame 19.41 → 18.85/19.00 ms DX12 Midtown; camera record unchanged (~9.9).
  What is left serial is the scan over the slots.
- Camera occlusion buffer off the critical path (2026-12-06, `OcclusionBuffer::Build`,
  `JobScheduler::UrgentScope`). The camera pass waited 1.2 ms (`occlusion_wait_ms`) for the CPU
  occlusion build the shadow pass starts early: ~70k terrain triangles (49k vertices; building boxes add
  ~100) for ~3.7k rasterized. The build was already split over workers, but its loop batches queued
  behind the shadow and camera loops (one FIFO queue), so its own thread ran most of them alone; fresh
  per-occluder vertex arrays (~2 MB a frame, page-faulted) cost another 0.2 ms. Now the build and the
  early job are scheduled urgent (front of the queue) and the projected vertices and triangle lists live
  in per-thread scratch. Wait 1.23 → 0.75 ms, build 1.2 → 0.83, camera record 9.9 → 9.5, command record
  10.5 → 10.2 ms DX12 Midtown; the shadow pass records ~0.5 ms slower (beside the camera, off the path).
  Tried and dropped: erosion as two parallel row loops (0.11 → 0.16 ms), and workers spinning 200/500 us
  before sleeping (frame 19.0 → 21.1/22.4 ms: spinning threads take time and clock from the main
  thread). Lesson: a parallel loop costs ~0.15-0.25 ms to start here (thread wake-ups), so loops under
  ~0.3 ms of work are faster serial. This is also why Task Manager shows ~20 %: the frame is a serial
  chain with short bursts, not long independent jobs like a build.
- Camera occlusion started at the end of frame preparation (2026-12-06,
  `SceneRenderer::StartPreparedCameraOcclusion`; `ENGINE_PREPARED_CAMERA_OCCLUSION=0` for A/B). The camera
  pass records its view (camera, aspect, viewport) when that view is plainly the camera's own (camera
  override, no spatial manipulators in the frame, not 2D); the next `PrepareRenderFrame` starts the build
  for the game camera with the same `proj * view` once the items are final, ~1 ms before the shadow
  pass could. The job holds the items as pointer + count: `TakeNativeRenderPacket` swaps the storage
  into the packet without reallocating. The shadow pass keeps a matching job; the camera pass adopts it
  by the same bit-exact check; `EndNativePacketRecording` joins a job no camera pass adopted before the
  packet can be recycled. 600-frame A/B pairs, DX12 Midtown: camera wait 0.73 → 0.32 ms, camera record
  9.09/9.43 → 8.82/9.00, frame 17.84/18.56 → 17.59/18.19 ms; Vulkan camera record 9.50 → 8.91 ms.
- Hoisted instance groups (2026-12-06): ordered loop ~1.5 ms a camera pass for ~1,000 groups / ~720
  batches; `PersistentInstanceBatches::Acquire` 0.75 of it (map find 0.32, tile compare 0.17 over
  ~680 KB, ~39 batches changed). Batch prefetch (`ENGINE_BATCH_PREFETCH=0` for A/B): each group's
  pipeline is resolved in order first, the parallel gather then sorts each slot's tiles, builds its
  batch key (`buildBatchKey`, shared with the ordered path) and runs `Lookup` (find + tile compare,
  read only) on the worker; the ordered path rebuilds the key and hands the lookup to `Acquire` when
  the keys match and the batch is not yet acquired this frame. Camera and shadow passes now keep
  separate batch caches (`m_shadowPersistentBatches`), so the lookups never meet the shadow pass's
  inserts. Camera record 9.87 (off) → 9.18 ms, render upload 0.50 → 0.25, frame 18.1-18.5 ms DX12
  Midtown; draw and instance counts unchanged, Vulkan capture as before.
- Colour draw loop, measured 2026-12-06: group replays 0.24, ordinary draws 0.14, retests 0.30 ms, and
  0.14 ms in the editor-outline test (a parent walk per draw), now skipped outside editor views.
  Recording the replays and draws in chunks on workers can save at most ~0.3 ms.

- Utilization review (2026-12-06 afternoon; user: "only reaching 30/40 % on either"). DX12 Midtown
  baseline, 600 frames x2: 16.8/16.9 ms median, 18.2/18.4 mean (55 fps); per frame the simulation thread
  runs update 3.3 + scene prepare 4.9 + recording 9.6 ms (means) back to back, the render thread 4.7 and
  the GPU 8.3 ms. So the GPU idles ~55 % of each frame waiting for commands, and of 32 hardware threads
  one is busy the whole frame. Mean minus median (1.3 ms) is streaming in scene prepare (commit p95 4.8,
  graphics preparation p95 3.4, prefabs p95 2.0 ms). Profile (sim thread): Render 41 %, PrepareRenderFrame
  30 % (frame items 7.9, texture publish 5.4 with StreamFrame 4.4, far building meshes 3.6, graphics
  preparation 2.6), Game::Update 19 % (TerrainManager 6.9, physics PrepareStep 4.3), operator new 5.3.
  - Parallel loops (`JobScheduler::For`, `ENGINE_JOB_LOOPS=0` for the old path): a loop was up to 31
    queued tasks (a shared state, a std::function and a promise each), every one woken by the calling
    thread in turn through the one mutex, which is the ~0.2 ms a loop cost to start. Now one record on
    the caller's stack: threads claim chunks from an atomic counter (4 chunks per thread, so a late
    worker still finds work), the caller wakes two workers and starts on the loop, each worker that
    joins wakes two more; workers take urgent tasks, then loops, then other tasks. Test loop (4,096
    items, 120 us serial): 64 -> 40 us. Midtown, interleaved pairs: camera record 8.85 -> 8.2 ms,
    occlusion wait 0.29 -> 0.12, frame mean 18.05 -> 17.55 ms.
  - Spinning workers again, limited to 3 or 6 at once for 300 us after their last work: frame mean
    +0-0.3 / +0.5 ms. Removed. Busy cores slow the simulation thread on this PC.
  - `TerrainManager::UpdateNearObjects` hashes its inputs (loaded cells, layers, revisions, flags) and
    returns when they match the last run that left every block built and prepared
    (`ENGINE_NEAR_OBJECTS_SKIP=0`): update 3.5 -> 3.25 ms mean. `BuildingFarMeshes::Run` looks each
    building up once a run, not four times. Draw, instance and triangle counts unchanged.
  - Runs minutes apart drifted ~3 % (camera record 8.2 -> 8.5 ms with no change to it): compare
    interleaved pairs only. `.local/apocalypse/bench/stages.py tag ...` prints the stages side by side.
  - What would raise utilization for real: frame time = max of the stages, not their sum. That needs
    recording to read only its packet (today it reads scene components all through `Render`), so the
    next update and prepare can run beside it: ~17.5 -> ~9.5 ms, GPU ~90 % busy. See todo.md "Performance: the frame as a pipeline".
- Recording read audit (2026-12-06; todo.md "Performance: the frame as a pipeline", stage 1). Two tools list what recording still reads from
  the live scene, the thing that keeps update, prepare and recording in a row:
  - `Core/Scene/SceneReadAudit.h`: `ENGINE_RECORDING_READ_AUDIT=<file>` counts, between the start of
    recording and `EndNativePacketRecording` (GameApplication.cpp, any thread), every
    `Object::GetComponent<T>`, `Scene::GetComponents<T>`, owner-thread check (`FindGameCamera`,
    `FindObjectById`, `GetObjectId`, ...) and transform matrix/revision read, with three stack frames
    (dbghelp, source lines). The file is rewritten every 256 frames (the capture tool does not leave
    through `exit`). Off: one relaxed atomic load per hook. On: ~+4 ms a frame, not for timing.
  - `tools/recording_reads.py`: text scan of the renderer sources (not frame preparation) for
    `m_scene.` uses and `pointer->member` where the pointer's name is a scene type's (mesh, mat, cam,
    manager, ...). Names decide the type and `.member` reads through references are not seen, so it
    under-counts; `--stage back|front` splits at "Render phase 6", `--lines` prints every site,
    `--audit file` summarises the run-time file.
  - Result, source: 888 reads. Back half (LOD selection, batching, uploads, passes) 270: Mesh 133 over
    27 members (instance ranges/blocks/data, LOD band, bounds), Scene 49 (settings 16, mode2D 12),
    particles 32, Object 17. Front half (visibility, draw preparation) 616: Mesh 235, Material 155 over
    94 members, Scene 78, TerrainManager 40, Camera 27.
  - Result, run time (Midtown loop, 768 frames): 8,429 accessor calls a frame. 6,900 were
    `GetComponent<Mesh>` in `ScreenLodPolicy` (4,410), instance batching (1,553) and LOD selection (934)
    for the object's own Mesh, which is the frame item's mesh: now `PreparedDraw::objectMesh`
    (`ENGINE_OBJECT_MESH_VERIFY=1` compares: 0 mismatches). Left: terrain material ~600
    (`PrepareTerrainMaterial`: Terrain, TerrainBatchAppearance, TerrainManager per terrain draw), UI
    ~540 (`UIRenderer::Render`, `UILayout::Resolve`), owner checks 228 (212 at SceneRendering.cpp:2954),
    spatial manipulators 14, a few component lists (lights, probes, particles, cameras).
  - Writes during recording found on the way: `Camera::GetViewMatrix` → `Transform::UpdateWorldCache`
    (lazy cache), `Texture::Prepare` and particle `PrepareTexture` in draw preparation.
  - Midtown after `objectMesh`: 16.1 ms median, 17.5-17.7 mean (same-hour runs before: 17.9).
- Plan A7, first steps (2026-12-06): recording stops sharing state with preparation.
  - Shadow content checks read the packet's items. In the game `TakeNativeRenderPacket` empties
    `m_frameRenderItems`, so `ShadowCascadeContent` / `ShadowCascadeRegionContent` hashed nothing: middle
    cascades refreshed only by age (120 frames), far regions never. With the casters seen again the
    designed refreshes come back, and the city streams enough that they run constantly. Midtown,
    interleaved pairs: shadow recording 5.1 → 6.7 ms, recording 8.8 → 9.6, GPU 8.3 → 9.2 mean, frame
    17.3 → 18.0 mean. `ENGINE_SHADOW_CONTENT_REFRESH=0` (middle cascades only) takes back about half.
    Kept: streamed casters get their shadows; the cost is shadow-pass work that B1 moves off the frame's
    path. Images: same as before but wind.
  - Recording with a packet never calls `PrepareRenderFrame` or reads `m_renderFramePrepared`. The object
    upload buffers grow only in recording (`SelectRenderPassBuffers`, sized by the packet's
    `renderObjectSlotCount`; portal restores flush `t_passObjectSlotCount`). Shader source lookups made
    while recording count in `RenderCpuTimings::materialShaderResolutions`. Prewarm's bytecode jobs,
    `PublishMaterialShaderPipelines` and `ShaderSourceCache::Poll` take the cache mutexes.
- Plan A1, frame constants (2026-12-06): `SceneRenderer::FrameConstants` (settings copy, quality resolved
  once, elapsed time) is filled in `TakeNativeRenderPacket`. `Render` publishes the packet's copy with
  `JobScheduler::ContextScope`: an inherited context pointer that every task and loop chunk scheduled
  inside the scope (transitively) sees as `JobScheduler::Context()`, so worker jobs of a pass (parallel
  draw preparation, LOD selection) read the same frame as the thread that recorded it. A thread-local
  alone would have dropped back to live settings in those jobs. `FrameSettings()` etc. return the live
  scene outside a recorded pass (preparation, editor immediate paths), so those behave as before. One
  pointer copy per job; Midtown unchanged (18.0 ms mean).
- Plan A1/A2 continued (2026-12-06): the packet's `FrameConstants` also carries mode2D, the camera snapshots,
  the light sources (both charts; `Select` ranks them per view), light probes, the particle frame and the
  terrain managers' render parameters. Recording-time scene reads (audit, Midtown, per frame): ~1,530 before
  → ~800, of which UI ~540 (A3) and terrain cell/batch lookups ~300 (A6). Image and time unchanged
  (interleaved pairs within 0.1 ms). One bench run rendered nothing (6.3 ms, 0 ms recording, no error in
  the log); the rerun was normal: if a run looks too good, check camera_record_ms.
- Plan A4 back half (2026-12-06): `MeshDrawConfig` (scalar mesh config per draw) and `MeshRenderState`
  (`Components/Mesh/MeshRenderState.h`, immutable, shared: buffer owners, counts, format, bounds, instance
  data/ranges/blocks, runtime LOD levels 0..2) replace every live `Mesh` read in recording phases 6-9 and the
  shadow pass (back-half Mesh reads 148 → 0; back-half scene reads 184 → 97). `Mesh::RenderState()` rebuilds
  only when a 64-bit key hash changes (~18 rebuilds a frame in Midtown); the packet holds the frame's states
  (`meshStates`, replaces `meshBuffers`). `ENGINE_MESH_STATE_VERIFY=1` compares config and state with the
  live mesh: 0 mismatches on Midtown, grass_test, spin_test. Images within the wind band; frame time in the
  noise band; prepare_items +0.44 ms (state holds moved from the packet copy; a full key vector cost +0.77 ms).
  Still live: recording scratch on `InstanceData` (pool handle, slices), placements, block revisions;
  `InstanceData` is edited in place (`MarkDirty`), not copy-on-write; front half unchanged.
  `tools/build_spin_test_scene.py` is out of step with `build_grass_test_scene.py` (missing
  `shrubPatchesPerSquareMeter`, `edge_trees` signature).
- Plan B1 (2026-12-06): pipelined frame (`GameApplication.cpp` `SimulationLoop`). Prepare N on the simulation
  thread (packet, game camera, UI overlay, `BeginRecording` slot), then a recording job (`ReadDelegate`)
  records N while update N+1 runs; update waits only for the camera pass's front-half signal
  (`SceneRenderer::t_frontHalfSignal`, fired after phase 6 verify; not with manipulators, portals or a terrain
  warp). Window thread presents one frame later. 3 recording slots (the window-thread `BeginFrame` raced the
  live slot in the stash). Setting `gamePipelinedFrame` (on), `ENGINE_PIPELINED_UPDATE` overrides.
  Races fixed for it: `Scene::GetObjectId` map lookup in LOD selection → `Object::SceneObjectId`;
  `CellHandover` global → copied into `FrameConstants`; phase 7 verify skipped once released.
  Fences: `Scene::FenceRenderReaders/ProbeRenderReaders(site)`, `ENGINE_PIPELINE_FENCE_LOG=1` prints
  per-site waits. With every fence (stash) the terrain update fences waited 5.5 ms/frame (19.16 mean);
  both are probes now (MeshRenderState holds the buffers, handover is in the packet, adds/removes happen at
  the commit). Kept: commit (~2.1 ms wait), immediate removals, background fence, grass blade field rebuild.
  Midtown dx12 pairs (600 frames, mean/median): serial 18.96/17.45, 18.76/17.45; pipelined 17.01/15.90,
  16.79/15.41 (-1.9 ms, plan estimate -3). Update 3.1 → 6.5 ms (4.0 front-half wait + 2.1 commit fence;
  update_objects +0.8 from contention), recording +0.4, GPU busy 48% → 55%. grass_test/spin_test Vulkan:
  neutral (5.0/5.4 ms). Verify 0 mismatches, no crashes; ref views vs a4s within wind (1.6-3.5% > 16).
  Next gains: commit out of the update (2.1 ms), front half packet-only (B2, 4 ms).
- Plan A3 (2026-12-06): the UI as a draw list. `UI::UIDrawList` (Core/UI/UIDrawList.h): triangle-list vertices
  already in NDC (position, uv, colour; the UI pipelines' layout), segments in draw order (first/count,
  texture by `shared_ptr` owner, font or image pipeline), the aspect and pixel height it was built for; no
  component pointers. `UIRenderer::BuildDrawList` (owner thread: `UILayout::Resolve`, images, line graphs,
  buttons with pointer interaction, text wrap and glyph quads, clipping) and `UIRenderer::Replay` (any thread:
  vertex upload into the pooled packet buffers, now under a mutex, and the draws); `Render` = both, for the
  immediate paths. `SceneRenderer::PrepareUiOverlay` / `RecordUiOverlay`; `RenderUiOverlay` = both.
  - Game (pipelined and serial): `PrepareFrame` finds the game camera and builds the list before the read
    audit starts; `RecordFrame` replays it into the overlay packet after both passes. The B1 special case
    (UI recorded on the owner thread in prepare) is removed: the overlay records in the recording job.
    Editor Game view (play pipeline): built before its shadow pass, replayed after the colour pass.
    In-scene UI (Scene view `sceneViewUiOverlay`, renderers without overlay pipelines, immediate
    `Render3D`) still builds inside the camera pass, owner thread only.
  - `Scene::PrepareNativeUiLayout` and the stored `UITextLayout` list (component pointers read by recording)
    are gone, with the resolves at the end of `Game::Update` and after a scene load: the layout is resolved
    once a frame where the list is built (plus `UpdateNativeInteraction` when buttons exist, as before).
  - Run-time audit, Midtown serial: 830 → 335 accessor reads a frame; UI (Canvas, UIObject, UIText, UI
    component lists, UILayout owner check) 495 → 0. Left: terrain material ~410 lookups (A6), spatial
    manipulators 11, component lists of the packet capture. Source scan 639 → 640 (front 542, back 97 → 98:
    the in-scene UI owner check); it does not scan UIRenderer.cpp.
  - Images (1280x720, `ENGINE_PERF_OVERLAY_IN_CAPTURE=1`): ui_test vk/dx12 pipelined and pong vk identical
    (mean 0); perf overlay on grass_test vk/dx12 same layout, differences only in live numbers and wind.
    Serial runs now show the UI: before A3 ui_test/pong serial captured no UI at all, because
    `RecordFrame` skips the camera pass (and the UI recorded in it) when the parallel shadow job has already
    finished at the split check (todo.md A3 "Found"); after, serial = pipelined pixel for pixel.
  - Midtown dx12 interleaved pairs (perf overlay on in the bench, recorded each frame, dropped from the
    captured frame), mean/median: before 17.04/15.36, 17.68/16.11; after 17.21/15.61, 16.81/15.39: in the
    noise band. Text layout is still rebuilt every frame (as before).
- Plan A5 (2026-12-06): materials and textures resolved in prepare. `MaterialRenderRecord`
  (Frame/MaterialRenderRecord.h): what recording reads of a Material, with the Material's field names, plus
  per texture field the Texture (identity) and its GPU texture by `shared_ptr`, the custom shader's resolved
  `ShaderSourceCache::Source`, the custom reflection environment (prepared) and `fastFoliageSurface`.
  - `SceneRenderer::HoldFrameMaterialRecords` (end of `PrepareFrameItems`, before the camera occlusion
    build) sets every frame item's `materialRecord` and `spriteGraphicsTexture`. A material's record is
    rebuilt when its 64-bit key changes (as `MeshRenderState`): configuration revision, each texture field's
    Texture and current GPU texture (streaming swaps it), shader source generation, reflection environment,
    and a hash of the fields recording read live before A5 (shader, alpha mode, sidedness, shadows, edge,
    alpha/LOD scalars, UV sets), because writers skip `MarkConfigurationDirty` (GrassField sets
    `castsShadows`/`shader` every frame). Slot on the material (`Material::RenderRecordCache`), deduped per
    frame by the mesh-state stamp. The packet holds the records (`materialRecords`) and sprite textures
    (`textureOwners`); items and prepared draws carry raw pointers (retained draws take the frame's).
  - Recording (draw loop, retained draws, shadow-only records, `ResolveMaterialRecord`, pipelines,
    batching, footprints, visibility blockers, submission, tree stages, diagnostics) reads the record; the
    Material pointer is identity only (cache keys). Owner checks in `ResolveMaterialRecord` and
    `ResolveMaterialShaderSource` removed (the latter runs in prepare only now).
  - Other textures: skybox and environment lighting in prepare (`CaptureSky` into `FrameConstants::sky`;
    `FrameSky()` outside a packet resolves live), light cookie/IES textures for every snapshot light
    (`FrameConstants::photometry`, `ResolvePhotometryTexture`), particle textures as GPU handles in the
    particle snapshot (`textured` flag keeps the old "has a texture" parameter while one loads).
  - Writes moved: `Material::shaderError` is reported (`ReportMaterialShaderError`, mutex) and applied in
    the next prepare (one frame late; a held material without an error is cleared, also when not drawn).
    `ResolveSkyboxTexture`'s members and `UpdateEnvironmentLighting` run in prepare only.
  - Timing of changes: material texture handles are resolved after the frame's streaming publish, so
    streamed mips show in the same frame as before (serial and pipelined). A physical-sky panorama rebuilt
    during a frame shows one frame later. `MaterialPropertyMorph::Apply` now dirties the material when its
    output changes (before, morphed colours did not reach the revision-keyed render material cache).
  - Source scan: front Material 155 → 23 (all `PrepareTerrainMaterial`, A6), back 8 → 0; Texture front
    6 → 4 (measurement grid, A6; skybox init and environment helpers not called while recording), back 8 → 4
    (prepare-time helpers). recording_reads.py now skips `m_terrainVirtualTexture` (5 false Texture reads)
    and `materialRecord`, and does not scan MaterialRenderRecord.cpp. Run-time audit (Midtown serial):
    341 → 331 reads a frame, OwnerCheck 14.4 → 3.0; terrain ~304 (A6) and spatial manipulators 11 left.
  - `ENGINE_MESH_STATE_VERIFY=1`: 0 mismatches. Images: ref views vs b1p and the before build within wind
    (Times Square 5.4-6.2% > 16, leaf outlines only; after vs after 3.1%; Ruins 1.5-4%); grass_test and
    spin_test Vulkan within run-to-run wind noise (spin after vs after 4-22%).
  - Midtown dx12, three interleaved pairs, mean/median: before 16.45/15.02, 16.81/15.50, 17.41/16.23; after
    17.46/16.21, 17.08/15.71, 17.43/15.80: in the noise band. command_record flat (10.46-10.94 before,
    10.50-10.72 after); scene_prepare mean +0.4 ms (5.09-5.48 → 5.64-5.79), medians +0.2-0.7: the
    per-material key in prepare. Keying on the revision only (after the writers dirty) would trim it.
- Plan A6 (2026-12-06): terrain draw records. `TerrainDrawRecord` (Frame/TerrainDrawRecord.h): what a terrain
  draw read from its Terrain / TerrainBatchAppearance, layer materials (packed layer params, macro colours,
  map masks), parent cell (ground cover, paint map, VolumeTerrain steep layer) and the layer arrays, plus
  shared owners of the three arrays and the paint map. `HoldFrameTerrainRecords` (after
  `HoldFrameMaterialRecords`) builds one per terrain mesh each frame and keeps the previous `shared_ptr`
  while the bytes match (~3 of ~290 change a frame in Midtown); the packet holds them (`terrainRecords`).
  `PrepareTerrainMaterial` reads the record, the packet's `TerrainManagerFrame` and the pass flags.
  - Cost found on the way: `Object::GetComponent` is a `dynamic_cast` per component (MSVC: slow); 2-4
    lookups per item were 0.57 ms a frame. The slot caches the component pointers and rechecks them with
    pointer compares and `typeid` (component counts, still listed, same dynamic type). The layer arrays'
    `Acquire` (mutex + scan of every cached set, 0.18 ms) runs once per material set per frame. Build now
    ~0.25 ms a frame (section timings; the bench noise, ±0.5 ms, hides it).
  - Midtown run-time audit (serial): 331 → 27 recording-time reads a frame, terrain 304 → 0; left:
    `GatherOrderedVolumes` (SpatialManipulator, 11), the packet's own captures, the camera's world matrix.
    Images: Times Square 2.8 %, Ruins 4.0 % (all foliage, checked on the diff mask), grass_test 0.2 % outside
    the overlay against the A3 capture.
- Sim thread in Midtown (2026-12-06, pipelined; `ENGINE_UPDATE_TYPE_LOG=0.3`): ~10.6 ms busy, ~6.2 ms
  waiting on the recording job (front half 3.9, commit fence 2.3). Busy: update ~4.3 (TerrainManager
  streaming decisions 1.2-2.2, 681 TerrainObjectLayers 0.4, 56 VolumeTerrains 0.1, physics 1.3-1.5 with
  nothing moving), prepare ~6 (commit 1.1, items 1.8, assets 0.7, prefabs 0.6, graphics 0.6, packet 0.6).
  No gameplay simulation: a simulation-distance setting would save nothing yet. The perf overlay counted
  recording as sim-thread time after B1; it now shows the busy time (fence waits as WAIT).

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
- Checked on Vulkan (RTX A2000 Laptop, 1280x720): grass_test with contact shadows (1 m rays) 16 % of pixels
  changed, bushes and grass shade themselves; road_test "City street view" no visible change (foreground in
  building shadow, facades 30 m off); grass_test DOF focus 3 m, f/1.4, 70 mm sensor blurs the horizon and
  keeps the near ground sharp; vignette, grain, CA and +0.34 EV physical exposure visible on road_test.
  Round trip: `.local/tests/CameraEffectsSettingsTests.cpp`. Not checked: editor undo of the new fields.
- GPU cost, grass_test 1920x1080, 300 frames, median GPU frame (RTX A2000 Laptop): DX12 base 21.3 ms,
  contact shadows +0.55 ms (AO stage 0.30 -> 0.34 ms, the rest the lookup in surface shaders), DOF 48 samples
  +2.5 ms; Vulkan base 17.1 ms, contact +0.9 ms (AO stage 0.59 -> 0.65 ms), DOF +0.45 ms. DX12 DOF is 5x
  Vulkan's: not looked into. DX11 renders both correctly (DOF visible, matches Vulkan) but the capture tool
  records no GPU timings on DX11. On this laptop DX11 "Auto" picks the Intel iGPU, whose shader compiler
  (`igc64.dll`) crashed after the 511 s fxc warm-up; pass `--device "NVIDIA RTX A2000 Laptop GPU"`.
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
- **Light and air:** bounce lighting; contact shadows (blocked by the forward renderer); soft shadow penumbra; froxel
  fog; depth of field; leaf gloss and wetness; SH sky ambient for grass and meadow plants; cloud shadows matched to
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
