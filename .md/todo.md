# Todo

Open work only, as checkboxes. Finished items go to todo_history.md; notes, research and plans are in landscape_notes.md, foliage_notes.md, grass_notes.md and engine_notes.md. Code comments that cite "todo.md Foliage Phase N" (the Grass phases were replaced by "Grass to the horizon" on 2026-11-25) or a todo.md section: the open items are here under the same heading, the description in the matching notes file.

## City scene: Manhattan

Goal: a good base city first: a playable Manhattan, intact and as it stands today, built from open survey data,
dressed with ground, streets, facades, street furniture and LOD from street level to the skyline. The
destruction theming comes later ("Later: the setting" at the end); base work keeps its hooks (a damage state per
building record, road wear, a spare paint layer). Measurements, data sources, the ground paint, road and mesh
stamp plans are in city_notes.md; building design in buildings_notes.md.

### Base city: next, in order (2026-12-01)

1. **Roads finished** ("Road system" below): the city's remaining curb faults (overlapping roadways, highway edges); markings on far
   tiles; curb colliders walked.
2. **Ground:** paved plazas painted as such (Parks feature codes); textures for asphalt and concrete (plain
   colours today); street-level clutter in the footprint data (kiosks, subway entrances standing in Times Square
   streets); Hudson Yards' rail yard pit.
3. **Buildings:** the piece plan is done (outlines, hollow shells, interiors, floor kits, streaming, the
   building tool's bays, outline and interior modes: 2026-12-03, todo_history.md); next the other kits (6),
   landmarks (11), and towers over 60 m assembled too (today boxes in the always-loaded skyline layer: they
   need a far form that reaches the whole island, the distance rings' merged shells). Follow-ups below.
4. **Streetscape:** species-matched street trees; street furniture as instanced layers (street lights, traffic
   lights and signs at junctions, hydrants, benches, bus shelters, subway entrances, newsstands).
5. **Play:** walkable collision, navigation, player start and routes (12).

### Road system (2026-11-30; phases 1-2 done 2026-12-01)

Proposal in city_notes.md; done parts in todo_history.md (2026-12-03: highways without curbs, gores, grade,
corners computed once, T ends, cross-section preview).
- [ ] City curb faults left (540 open curb ends not at a highway, from 1,210; 2026-12-03 night): curbs
  ending a few metres short of a highway's edge; roadways whose beds overlap along a stretch without
  crossing (each draws its curb through the other: a sliver island; dropping edge curb inside another bed
  left more open ends, 1,910, so it was reverted); a step where a narrow road ends end to end on a wide one
  (x 1,505, z -7,504). Measure with `ROAD_CITY_ROADS` + `ROAD_CURB_DUMP` (export Roads as `lanes|x z ...`,
  `#nocurbs ` before uncurbed ones; `ROAD_PRINT_STATIONS` lists the junction stations).
- [ ] Colliders on the curbs: added but not yet walked (Play in the road test, walk up and along a curb and
  round a corner).
- [ ] Check by hand in the editor: the Road inspector's cross-section strips (a preset, a custom spec, end
  lanes); gore settings and grade length editing live; dragging a road's end with a T on it.

### Later: the setting (destruction and post-apocalyptic theming)

Not now: these come after the base city above is in good shape (user, 2026-12-01). Collected here so base work
leaves room for them.

- [ ] **Ruin and decay (was stage 10):** collapsed or broken-off buildings (cut heights plus rubble), collapsed Da
  upper floors, damaged facades, rubble and abandoned cars along streets, flooded low ground (sea level rise from
  the DEM), dust haze (~4-8 km visibility) and ash. The damage state per building record (stage 4) is the
  cheapest source of visual variety. Rubble piles, craters, sinkholes, collapsed street sections and exposed
  subway trenches use the terrain detail and mesh stamps (10a, 10c).
- [ ] **Overgrowth:** the grass and foliage systems seeded from street trees and parks; grass allowed back onto
  chosen roads and stamps (`growOnStamps`); heavier weeds through the lushness channel.
- [ ] **Worn streets:** road paint faded and broken (`Road` wear: the base city uses 0.1, `city_streets.py`
  `ROAD_WEAR`; 0.35 read broken), cracked asphalt; dead trees and stumps from
  the census (1,802 and 1,194).
- [ ] **Interiors:** gutted and burned variants of the fake interiors (stage 7).
- [ ] **Ground:** a rubble layer for collapse zones (the gravel paint layer).

#### Setting: abandoned city (started 2026-12-03)

Plan, decisions and where the assets live: apocalypse_notes.md. Everything of the setting is under
`Assets/Apocalypse/` and `Scenes/Apocalypse/`.

- [x] Phase 0, first content: 26 scanned props, 22 vehicle prefabs (generated: taxi, sedan, compact, SUV,
  van, pickup, bus; paints and burnt shells), the test scene, the city scene with the setting's
  atmosphere, road wear 0.6 and its own terrain copy.
- [ ] 60 fps in the apocalypse city on the dev PC (user, 2026-12-05; engine_notes.md "Apocalypse city
  benchmark"). Done: cull groups, incremental shared parts, far meshes (HLOD, baked for the whole city by
  `BuildingFarMeshBake`), shadow casting distances and hoisted shadow culls (shadow GPU 11.3 → 2 ms):
  far meshes merged on a worker, road kit checks only when kits change: Midtown loop 68 → 33 ms, limited
  by the simulation thread (engine_notes.md "CPU profile, Midtown loop (2026-12-05...").
  Plan (engine_notes.md "Speed-up plan, 2026-12-05"; nothing here hides or fakes what a player sees):
  - [x] retained draw records (2026-12-05; ~99 % reused, verified byte for byte): setup and material
    ~3-6 → ~1 ms a camera pass. Next in that loop: the filter (1.5-3.5 ms, now the largest part);
  - [x] door leaves drawn with their building (2026-12-05): door objects keep collider and state, do not
    draw; candidates 1,648 → 1,435. A frame-level A/B of both is still due on a quiet machine;
  - [x] the camera thread's waits on `m_recordingMutex` (2026-12-05): camera-only state on its own lock,
    shader caches on short locks; camera waits 0, camera recording 15.3 → ~13 ms;
  - [ ] building colliders: each building near the camera builds a triangle-mesh collider (~18k
    triangles); `RigidBody::EnsureBody` 3 % and `BulletPhysicsAdapter::PrepareStep` 4 % of the
    simulation thread. Box shapes for walls and floors (decision for the user);
  - [ ] parallel draw preparation and LOD/batching over `RenderJobs` (2.8 ms LOD and batching);
  - [ ] render thread: bindless texture table (descriptor indexing) and one per-frame constant ring, in
    place of `VulkanTextureSystem::Bind` / `SetConstantBuffer` descriptor hashing (~40 % of the thread);
  - [ ] GPU: exclusive stage timing (barrier between stages, A/B only) to split the 19.4 ms whole frame;
    depth-only shadow pipelines for opaque casters (17.5M shadow pixel-shader invocations a frame);
  - [ ] far-mesh glass: 94 of the 115 far-mesh draws are glass materials (merge needs a user decision);
  - [ ] simulation thread: `PreparePrefabInstances` 7 %, `PrepareFrameItems` 7 %, texture publishing 5 %;
  - settings last: render scale, shadow distance, near distance of the far meshes;
  - far meshes shipped with the building archive (not `.local/cache`) once the format settles.
- [ ] 80 fps in the city (user, 2026-12-05 night: "really want 80+"; 12.5 ms). Review of the bench: Vulkan
  Midtown loop 23-24 ms median, p95 35-38; DX12 (the game's default) ~55 ms in the same bench, measured
  before pipelined recording, which DX12 does not have. All three limits are over 12.5 ms: simulation
  thread ~23 (update 4.7, scene prepare 4.5 with p95 22, recording ~14), render thread 9.7, GPU 12-13.
  The cost follows what is loaded (50k objects, 750k placements, 1,600 draws + 1,400 cull batches at
  ~9 µs each), not what is drawn (0.15 % of the triangles), so the remaining gains are structural.
  Gains below are estimates, not measurements. In order:
  - [x] 0. Baseline (2026-12-05 22:07, quiet machine, `.local/apocalypse/bench/base80.sh`, interleaved):
    Midtown loop Vulkan 23.0 / 23.3 ms median (p95 33 / 37), DX12 45.0 / 45.1 ms (p95 70 / 71). DX12 runs
    every stage back to back: update 6.3 + scene prepare 11.1 + recording 17.9 + replay 11.3. DX12 GPU:
    cull 6.3 ms (Vulkan 3.7), opaque 11.4 (7.4). A faster route for streaming spikes is still to add.
  - [ ] 1. DX12 gap. DX12 stays the main renderer (user, 2026-12-05: for features planned later), so
    every step below is built and measured on DX12 first, Vulkan kept working. Done 2026-12-05 night
    (engine_notes.md "80 fps plan, step 1"): Midtown loop DX12 45 → 34.3 / 34.4 ms (two pairs):
    - [x] pipelined recording for DX12 (off: 41.9 / 42.9 ms);
    - [x] compute passes without per-dispatch transitions (DX12 GPU frame 17.6 → 9.3 ms, cull
      6.6 → 0.35, opaque 12.3 → 4.7; now below Vulkan's 12.4). Ruins view image unchanged but wind;
    - [x] shared texture heap bound once per context; buffer keep-alive once per resource and frame;
    - [x] `gpu_frame_ms` on DX12;
    - [ ] what is left: DX12's simulation thread is slower than Vulkan's in backend-neutral work too
      (update 6.2 vs 3.5, scene prepare 7.8 vs 4.2, recording 17.4 vs 14.7 ms). Profile (city_dx12):
      committed buffer creation 5.4 % of the sim thread (Vulkan suballocates), packet buffer tracking
      hash set 3.6 %, prefab source probe one source a frame 3 %, far-merge winding/bounds 2 %; render
      thread 21 % in the keep-alive hash set. Written, to measure: D3D12BufferRecycler
      (`ENGINE_DX12_RECYCLE_BUFFERS=0` for A/B), generation stamps on buffers/textures instead of
      hash sets (keep-alive and packet tracking), cached GPU address, probe finishing in one frame,
      far-merge geometry prepared on the worker. Result: DX12 34.3 → 28.0/28.5 ms (recycler off
      30.8/33.6; Vulkan 22.9). Left vs Vulkan: scene prepare 6.4 vs 3.6 (items 2.45 vs 0.96; graphics
      and commit p95 ~5 vs <1.3), update 5.0 vs 3.4. Then: misses placed in shared 64 MB heaps
      (`ENGINE_DX12_PLACED_BUFFERS=0` for A/B), render-slot pruning by the scene's object-id map
      instead of sorting every object, cheaper stamps: 27.0/26.4 ms (placed off 27.2/27.9; p95 40
      vs 45). Ruins view image unchanged but wind. DX12 34.3 → ~26.7 ms; Vulkan 22.9.
    - [ ] still open on DX12: shadow batches kept 720 frames create buffers for every new key while
      streaming (PersistentInstanceBatches::Acquire ~2.7 %); texture creation is committed
      (D3D12TextureFactory::Create 2 %); scene prepare 6.4 vs Vulkan 3.6 ms partly from more
      prefab layers streamed (973 vs 834), to compare at equal content.
  - [ ] 2. GPU-driven submission (the main new feature; recording ~14 → ~4 ms, render thread 9.7 → ~3):
    a. bindless texture table and one per-frame constant ring (already listed; ~40 % of the render thread);
    b. one material/draw record buffer on the GPU, indexed per instance, so draws that differ only by
       material or mesh share a pipeline state;
    c. one cull compute pass over all placement runs writing indirect arguments and counts, drawn with
       multi-draw-indirect-count per pipeline bucket (Vulkan `vkCmdDrawIndexedIndirectCount`, DX12
       `ExecuteIndirect`): 1,600 draws + 1,400 cull batches become tens of calls;
    d. the same path for shadow cascades.
    Order (2026-12-05 night, DX12 first, Vulkan/DX11 keep today's path; camera recording 14.5 ms:
    instanced batches ~6.5 (1,326 batches ≈ 3.3 µs each + tiles + batching), ordinary draws 3.1):
    - [x] 2.1 arenas: small upload/readback buffers are views into large mapped buffers (no state, so
      sharing is safe); batch outputs/retests/compacts in role arenas. No per-batch resource creation
      (Acquire still created buffers: 2 % of the sim thread). Done 2026-12-06 (engine_notes "step 2.1"):
      no timing change on its own (DX12 26.4/26.8 vs 26.5/26.0 ms), image same but wind;
    - [x] 2.2 one cull dispatch per pass over a job table (tile → job), outputs at arena offsets.
      Done 2026-12-06 for the hoisted camera culls (InstanceCullJobs.hlsl; `ENGINE_CULL_JOBS=0`): ~120
      culls → 1-2 tables, render thread 5.9/6.1 → 4.8/4.7 ms, camera record 13.6/14.1 → 13.3/13.5,
      frame 26.1/27.3 → 25.9/25.9 ms (sim thread bound). Shadow culls still per batch (2.5);
    - Profile after 2.2 (2026-12-06, DX12 Midtown loop, sim thread ~26 ms): Render 44 % (instance
      batching Prepare 6.8, submit lambdas ~5, Acquire 2.9 of which the key map 1.4 → hash map now),
      PrepareRenderFrame 29 % (texture streaming `Texture::StreamFrame` 4.8 %: walks every texture each
      frame with shared_ptr copies; PrepareFrameItems 6.2), Game::Update 21 %, packet TrackBuffer 3.8 %
      (its per-packet hash sets removed; the stamp alone keeps one reference). Neither change measurable.
    - [ ] 2.3 ExecuteIndirect draws: command = draw CBV, visible-list SRV, VBV, IBV, indexed args; one
      call per pipeline/texture run;
    - [ ] 2.4 bindless textures on DX12 (texture indices with the object data), runs per pipeline only;
    - [x] 2.5 shadow cascades on the same path: already so (hoistCulls defers every cascade's culls into
      runDeferredCulls, one job table per cascade view).
    - Usage (user, 2026-12-06: "cpu and gpu only reaching 45% or less"): GPU 8.2 of 25 ms; the frame is
      the simulation thread's serial chain (update 4.7 + scene prepare 5.4 + recording 13.4 ms), one of
      32 hardware threads; workers block when idle (no spinning). Profile after commit 9b7feac0: Render
      40 %, PrepareRenderFrame 31 % (prefab instances 7.5, items 6.1, Texture::PublishQueued 6.1 with
      committed texture creation 2.6), Game::Update 23 % (waiting on its worker jobs). So the next
      step is moving serial work onto idle cores, ahead of 2.3/2.4 (they shrink the render thread, 4.8 ms,
      not the limit):
    - [x] Texture footprints off the camera pass's critical path (2026-12-06; engine_notes.md "Texture
      footprints"): the per-pass join wait (`render_retained_ui_ms`) 1.99 → 0.02 ms, camera record
      12.7 → 11.4/11.6, frame 25.1 → 23.5/24.6 ms DX12, Vulkan 22.9 → 20.9 ms; texture residency unchanged
      (~1.0-1.05 GiB both).
    - [x] 2.7a parallel draw preparation (2026-12-06; engine_notes.md "Parallel draw preparation";
      `ENGINE_PARALLEL_DRAW_PREP=0` for A/B): the per-draw loop's filters and retained records run on
      workers, rebuilds (~200 terrain draws) in order. Draw loop 2.4 → ~1.7 ms, camera record −0.5 ms,
      frame 22.65/23.09 → 22.28/22.01 ms DX12. Scheduler: a thread waiting on its loop helps only that
      loop (JobSchedulerTests). Left: the shadow pass records ~1.2 ms slower while the camera loop
      holds the workers (it runs alongside, not on the frame's path today); terrain rebuilds stay
      serial (on workers they queued on the camera mutex: 2.15 vs 1.7 ms).
    - Camera pass split (2026-12-06, DX12 Midtown, ENGINE_RENDER_SLOW_LOG): ~10.4 ms = draw list 1.6,
      per-draw loop 2.7, LOD/upload/batching 2.2, hoisted instance groups 2.2, prepass 0.6, colour
      draws 0.7. Recording the colour draws in chunks (the original 2.7) can save at most ~0.5 ms;
      the hoisted group setup (batch acquire, serial) is next. Measured the same night: hoisted setup
      ~2.0 ms = parallel gather 0.65 + in-order loop 1.15 (~1,030 groups; `PersistentInstanceBatches::
      Acquire` 0.55 of it for ~690 GPU batches, recording-lock wait 0.01) + cull tables 0.2. A fast
      path like the draw loop's (workers look up unchanged batches, the rest in order) could save
      ~0.5-0.8 ms at most (open; 2.8 is worth more).
    - [x] 2.7b parallel tile inputs (2026-12-06; engine_notes.md "Parallel tile inputs"): the batching
      tile-input build looks up unchanged pool registrations on workers
      (`PersistentInstancePool::FindUnchanged`), registers the 2-45 misses a pass in order, then fills
      inputs on workers. Tile prepare 1.11 → 0.74/0.77 ms, shadow record 5.87 → 4.97/5.14, frame
      19.41 → 18.85/19.00 ms DX12; Vulkan capture renders placements as before.
    - [x] 2.7c camera occlusion buffer off the critical path (2026-12-06; engine_notes.md "Camera
      occlusion buffer"): build scheduled urgent (`JobScheduler::UrgentScope`, JobSchedulerTests),
      scratch reused. Camera wait 1.23 → 0.75 ms, camera record 9.9 → 9.5 ms DX12. Left: 0.75 ms wait;
      the build starts only ~0.4 ms before the camera needs it (started by the shadow pass). Starting it
      at the end of scene prepare, or a coarser terrain occluder (70k triangles for 3.7k rasterized,
      must stay below the surface to be conservative), would remove the rest.
    - [x] 2.7d batch prefetch in the parallel gather + editor-outline test skipped in game views
      (2026-12-06; engine_notes.md "Hoisted instance groups"): camera record 9.87 → 9.18 ms DX12.
    - [ ] 2.7 parallel camera recording: the camera pass's draws recorded in chunks on workers into
      their own packets, replayed in order (the shadow pass already records on a worker);
    - [ ] 2.8 (shelved 2026-12-06 by the user; code in git stash "2.8 pipelined recording experiment")
      update of frame N+1 overlapped with preparation/recording of frame N. Scoped 2026-12-06:
      prepare mutates the scene (adds components, interiors, road kits) and recording reads the frame
      items prepare rewrites, so only update N+1 ∥ record N can overlap (frame ≈ prepare + record ≈
      16 ms, −4.8). Object adds/removes are already queued during the update pass, but recording reads
      28 component types through live pointers (Mesh, Material, Texture, Camera, TerrainManager,
      TerrainObjectLayer, ...), and the Midtown update is mostly exactly those: serial update loop
      3.1 ms over 4,026 objects = TerrainManager 0.95 (streams cells: inserts/erases `m_loaded`, which
      terrain recording iterates), PrimitiveObjectCollider ×2,144 0.70, TerrainObjectLayer ×681 0.24,
      ~1.1 loop overhead; physics 1.3. Needs a recording-side snapshot of the camera and of each
      streaming system's draw state (or their mutations deferred to a commit after recording) first.
      Experiment 2026-12-06 (stashed; `ENGINE_PIPELINED_UPDATE=1`, off by default): the frame records
      on its own thread while the next update runs; every structural change (commit, immediate removal,
      background fence) waits for it (`Scene::FenceRenderReaders`); the window thread renders one frame
      later and skips its first present. Off: unchanged (19.57 ms). On, unfenced streaming: crash once
      the path camera moved (occlusion build reading a building occluder mesh's CPU vertices while the
      update changed it). On, with TerrainManager/TerrainObjectLayer updates fencing first: no crash, no
      gain (19.83 ms): streaming runs early in the object loop, so the update waits out the whole
      recording (update_objects 12.5 ms). What could still overlap is ~1.6 ms (transforms 0.4, physics
      1.0, the rest of the loop), and only after moving streaming behind the commit; the path camera and
      physics still write transforms the recording reads (camera pose needs a copy).
    - [x] Update-side cuts (2026-12-06; engine_notes.md "Update cuts"): update 4.84 → 3.0-3.3 ms, frame
      22.28 → 19.4/20.3 ms DX12 Midtown. Components with no per-frame callback (Collider, RigidBody,
      Camera, Light, Model, Skeleton, Sprite) opt out of the update loop (4,026 → ~1,700 objects); the
      physics step skips bodies whose inputs did not change (`RigidBody::EnsureBodyIfChanged`; setup
      0.89 → ~0.57 ms) and disabled bodies with nothing to tear down; the transform gather (every
      object, rerun nearly every frame because the structure revision moves while streaming) runs in
      chunks on the workers (1.3 → 0.33 ms). Bench frames now log `physics_setup/simulation/post_ms`.
      Left in the update: TerrainManager 0.95 (far-object streaming 0.75), object layers 0.24, physics
      setup 0.57 + simulation 0.3.
    - Texture streaming fix (2026-12-06): `Texture::StreamFrame` keeps its scratch lists, uses raw
      candidates and one residency snapshot per frame: 4.8 → 3.6 % of the sim thread (Snapshot gone;
      left: own walk 1.8, UploadMipTail 1.0, PollUploads 0.5).
    - [x] 2.6 retained batch tables: the CPU touches only batches whose members or tiles changed.
      Done 2026-12-06. Acquire copies/compares tiles only on change and compares 16 bytes of
      constants; batch keys carry bound texture slots only (was 30); tile-cache age sweep once a frame;
      deferred-cull/retest lists sized from the last pass; draw batch keys rewritten in place in a
      retained staging list (`DrawBatchPreparation::PrepareStaged`, no per-draw allocation); the regroup
      uses dense per-slot/per-identity tables instead of hash sets/maps (the visible set changes every
      frame while flying, so a full regroup runs nearly every view). Midtown loop DX12: batch build 0.53
      → 0.26 ms, camera batching 0.96 → 0.58, submission 3.9 → 3.0, camera record 13.3 → 12.8, shadow
      record 5.3 → 4.9, frame 25.9/25.9 → 25.1/24.9/25.2 ms. Not done: a Batch pointer per group instead
      of the key lookup (≤ 1.3 %, the key is half its old size; several batches per group would need
      their own invalidation).
    - [x] Static item cache and generated buildings (checked 2026-12-06, Midtown loop DX12): the cache
      already covers what is drawn. Only ~20 items a frame are built from scratch (none of them building
      LOD meshes); ~820 static items and ~1,440 instanced items reuse. A first survey had counted ~750
      building parts a frame as misses, but those are disabled prefab instances (TerrainPrefabInstances
      keeps out-of-range/pooled instances disabled) skipped right after the cache test. A cache for
      per-object LOD chains was written, A/B'd (items 1.50-1.52 vs 1.56-1.60 ms, noise) and reverted.
      The frame log now has `prepare_static_items_reused` / `_updated`.
    - [x] Disabled objects passed over first in item preparation (2026-12-06; `ENGINE_SKIP_DISABLED_ITEMS=0`
      for A/B): ~630 a frame on the Midtown loop skip material validation, the cache erase and mesh
      checks, and keep their cached item. They stay in the lookup (enabling sends no notification; a
      structure notification would invalidate the prepared transforms). Items 1.56-1.63 → 1.41-1.46 ms,
      scene prepare 5.3-5.6 → 4.7-5.0 ms; Times Square and ruins views identical but wind.
    - [x] In-game performance overlay header shows CPU % (process over all logical processors) and
      SIM % (simulation thread), sampled every 250 ms (2026-12-06; the editor's Performance view
      already had them).
  - [ ] 3. Streaming off the frame (scene prepare p95 22 → ≤ 3 ms). Written, to verify: far-mesh cells
    unloaded while baking or merging no longer `wait()` on the frame (their futures retire once ready,
    `BuildingFarMeshes::RetireFinishedJobs`). Left: building assembly, door spawning,
    shared-part merges, road kit geometry and far-mesh cell changes built on workers and committed under
    `runtimeBuildBudgetMs`; no `job.wait()` on the simulation thread; prefab instancing from a pool.
  - [ ] 4. Hierarchical far city (fewer things loaded at all): far-mesh cells merged again per ring
    (256 m → 1 km → 4 km), holding the stand-in boxes (63k, always loaded), road kit items and street
    trees past their near range, baked with the city; 570k placements a frame are tested only to be
    rejected today.
  - [ ] 5. Update cost with 50k objects (4.7 → ≤ 2 ms): only objects that asked for it get `Update`;
    box colliders for building walls and floors (user decision, listed above).
  - [ ] 6. GPU (12-13 → ≤ 10 ms): depth-only shadow pipelines, static shadow cascades cached, exclusive
    stage timing; render scale and upscaling on Vulkan (DX12 only today).
  - [ ] 7. Then update N+1 overlapping record N (retained render scene), if the simulation thread is
    still the limit; settings last.
- [ ] Phase 1, decals (engine): confirm the mesh-decal design (apocalypse_notes.md), then the Decal
  component and draw path, the terrain drape, the decal atlas tool, the test scene's decal row.
  **Waits until the prefabs (kits, ruins) are done** (user, 2026-12-04).
- [ ] Doors as objects (user, 2026-12-04): kit modules carry their door leaves as prefabs of their own
  (kit.json `doors`, `BuildingAssembly` makes them runtime objects under the building). Open: a door
  component (open/close, interact) and, for the city's archive buildings (instances, not objects),
  promoting the doors near the player to objects.
- [x] Phase 2, RoadKit items with their own materials and detail levels (`parts`), `parking` and `centre`
  anchors, weighted groups, scattered rows (chance, jitter along, across and in yaw), the kit's `mergeCell`;
  the setting's road kit (`tools/apocalypse_road_kit.py`) on every road of the city scene: parked cars, lane
  traffic, sidewalk rubbish, wrecks on highways. Times Square view 12.0 ms median. Open: colliders on kit
  items (none, as before); a moving benchmark; the row properties checked by hand in the inspector.
- [ ] Building fit faults (user, 2026-12-03; seen in the apocalypse scene, check the kit city too):
  - [x] windows cut through at the top and at the bottom of a building: done 2026-12-05. Box facades
    fit whole storeys to the box height as they did bays to the wall (`BoxFacadeMapping`,
    ObjectVertex.hlsli); kit buildings round to whole floors with the crown on top (city_kit_test), and
    their bottoms are on the base course now;
  - [x] the bottoms of buildings cut by the terrain, the ground floor partly buried or the base on a slope:
    done 2026-12-05, buildings raised onto a concrete base course with entrance steps
    (apocalypse_notes.md "Buildings on the ground"); the kit city itself is not changed;
  - [x] building heights that do not match the kit's sizing: done 2026-12-05. The assembled buildings
    are whole floors by construction; their distant stand-in boxes ("Assembled buildings" layer) kept the
    blockout heights and now end at their building's roof (`apocalypse_ruin_rule.fit_stand_ins`, 63,037
    boxes). The intact kit city's stand-ins are not changed;
  - [x] towers drawn as vertical strips with sky between ("floating windows", walls missing): cause found
    2026-12-03. `Scenes/City/manhattan_kits.scene` and `world_kits.objects` (written 2026-12-02) were older
    than the kits: tower pieces became one bay wide on 2026-12-03, the archive still placed one piece per
    four bays. The apocalypse scene now lays the kit buildings out afresh on every build
    (`build_apocalypse_city.kit_city`). **The kit city itself is still stale: run
    `python tools/city_kit_test.py` (it rewrites `manhattan_kits.scene`; user to decide).**
  - one-bay tower pieces are about four times the tower modules: frame cost to measure once nothing else
    is using the machine (29 ms on the avenue view while agents were baking in Blender; not a valid number).
- [ ] Modelled kits (user, 2026-12-04: pieces modelled, not generated): the brick tenement first
  (`tools/blender/kit_tenement.py`, `tools/apocalypse_kit_tenement.py`, `Assets/Apocalypse/Kits/BrickTenement`;
  in progress), shown assembled in the test scene for a go-ahead, then the other kits.
- [ ] NYC street models (`tools/apocalypse_street_models.py`, `Assets/Apocalypse/Street`, 56 prefabs) and
  their placement from open map data (`tools/apocalypse_street_furniture.py`, some 94k items in the city's
  object archive; seen in the city at a junction on 2026-12-04). Open: the subway entrance is a canopy
  model, not the classic stair with railings and globe lamps (to model; needs a hole in the sidewalk);
  sidewalk sheds are dense (37k pieces); water tanks stand at the footprint's roof height (check).
- [ ] Ruins (`tools/apocalypse_ruins.py`, `tools/blender/ruins.py`, `Assets/Apocalypse/Ruins`): 68 pieces
  (rubble, chunks, slabs, reinforcing bars, beams, walls with holes, fallen floors) and four examples
  (`Example_*`), in the test scene west of the pad (views "Ruins ..."). Open: place them in the city (which
  buildings are ruined is a design decision: by hand in the editor, or a painted rule), and ruined
  variants of the kit modules so a standing building can have a broken bay.
- [ ] Ruined buildings (user, 2026-12-04: a seeded noise rule picks ordinary buildings to ruin):
  `tools/apocalypse_ruin_rule.py`, settings `Assets/Apocalypse/Ruins/ruin_rule.json`, run by the city build.
  Each building's state is its `BuildingAssembly.ruin` (saved in the setting's `world.buildings`, editable
  in the inspector: partly collapsed drops crown and roof props, collapsed assembles nothing); rubble,
  wall ends and blockages are placements in the "Ruins" layer. Bays left out of ruined facades: done
  2026-12-05 (`BreakOpenings`, `BuildingAssembly.ruinOpenings`: clusters of upper bays, a ragged top on
  partly collapsed ones). Jagged wall stubs in each kit's own wall material and colour now edge the
  openings (kit.json "ruin", 2026-12-05). Open: kit-specific broken exterior pieces (user, 2026-12-05:
  to add later; the stubs reuse the ruin set's brick wall ends), a ruin brush (user: not needed yet), ivy
  hung across an opening (the ivy tool does not know which bays are gone), and the near prefab layers (ruins, ivy, furniture) not drawing within a normal capture warmup
  at `nearObjectBlockCells="2"` (some ruin LOD0 meshes were 30 MB; being remade).
- [ ] Interiors (`tools/apocalypse_interiors.py`, `tools/blender/interiors.py`, `Assets/Apocalypse/Interiors`):
  221 furniture and fixture prefabs in four sets (Housing, Offices, Grocery, Business) and sample rooms in
  the test scene (views "Room ..."). 2026-12-04: every kit building furnished on every floor (floor kits,
  stair core, doors as objects with saved state, clear glass, wrecked ruin floors; the whole city through
  `tools/apocalypse_interior_rule.py`; apocalypse_notes.md "Interiors in the buildings"). Open: wall and
  ceiling materials, door texture, core ground floor (terrain under the stair, stretched), floor holes in
  ruins, undo for door edits, cost of the city's interiors on the target machine.
- [ ] Performance: the avenue view measured 25 ms (40 fps) on 2026-12-04 with one-bay towers, 40 vehicle
  types and ivy, from 13 ms before them. Road kit rows trimmed to about twenty vehicle types; measure
  again, then the tower modules and the ivy sheets.
- [ ] Remodelling in Blender beyond vehicles (apocalypse_notes.md "Remodelling in Blender", order to
  confirm): street furniture, facade kit detail pieces, roof props and furniture, landmarks.
- [ ] Phase 3, the setting's kits: ruined copies of the facade kits under `Assets/Apocalypse/Kits`,
  overgrowth overlays, the setting's object archive pointed at them.
- [ ] Phase 4, ground and overgrowth. Done 2026-12-03: overgrowth layers along every road
  (`tools/apocalypse_overgrowth.py`: 102k trees, 274k bushes, 914k weed patches in the setting's object
  archive); the setting's ground materials (`tools/apocalypse_ground.py`: cracked asphalt Asphalt021,
  stained paving, weathered curb); dust haze through the height fog with light shafts (the physical sky's
  aerial perspective off). Open: lushness paint, dead trees, rubble, ivy on facades (agent at work).
- [x] Building decay, first step (2026-12-03): `Material::weathering` above 1 adds a decay tier in
  `Object.hlsl` (`WeatheringDecay`: fade, dark washes, moss, most on ledges); the setting's own copies of
  the building materials and prefabs use it (`tools/apocalypse_buildings.py`, `Assets/Apocalypse/Kits`),
  glass dusty over dark rooms. Open: flat roofs come out almost all moss; broken and boarded windows.
- [ ] Phase 5, atmosphere tuned against the look targets; performance pass on the Midtown loop.
- [ ] Check by hand in the editor: the two scenes open; a prop and a vehicle prefab (levels, collider).
- [ ] Vehicles from found models (CC Attribution, credits in `.md/ATTRIBUTION.md`;
  `tools/apocalypse_vehicle_models.py` runs `tools/blender/import_vehicle.py`: real size, one baked 2K
  atlas, glass as its own blended part, three detail levels). Done 2026-12-03: `Taxi_CrownVic` (33k / 9k /
  2.2k triangles, interior), `Bus_Town` (40k / 10k / 2.5k, seats), `Wreck_Burnt_A` and `_B` (2k / 1.2k /
  0.5k); in the test scene and the road kit's groups. Open: replace the generated stand-ins still used
  (sedan, compact, SUV, van, pickup) from the downloads in `.local/apocalypse/models/` (seven more there,
  not reviewed; dozens more candidates in `sketchfab_candidates.json`); the taxi's grille badge blanked;
  abandoned variants (heavier dirt, broken glass, flat tyres); raw scans (1-2.5 M triangles) need a
  high-to-low bake; textures are 1024 px from the mirror (the originals need a Sketchfab account).
- [ ] The hand-built Blender taxi (`tools/blender/taxi.py`) was judged too far from the references (user,
  2026-12-03) and is not used; kept as a starting point if an own version is wanted later (an own version
  traced from a CC BY model still needs its credit).
- [ ] Remodelling in Blender beyond vehicles (apocalypse_notes.md "Remodelling in Blender", order to
  confirm): street furniture, facade kit detail pieces, roof props and furniture, landmarks.
- [ ] Phase 3, the setting's kits: ruined copies of the facade kits under `Assets/Apocalypse/Kits`,
  overgrowth overlays, the setting's object archive pointed at them.
- [ ] Phase 4, ground and overgrowth on the setting's terrain copy: lushness, grass on roads, cracked
  paving materials, dead trees, rubble.
- [ ] Phase 5, atmosphere tuned against the look targets; performance pass on the Midtown loop.
- [ ] Check by hand in the editor: the two scenes open; a prop and a vehicle prefab (levels, collider).
- [ ] Vehicles modelled in Blender to real vehicles, with interiors and see-through glass (.claude/rules/modelling-assets.md):
  the taxi first for the user's go-ahead, then sedan, compact, SUV, van, pickup, bus;
  they replace the generated stand-ins in the road kit. Taxi in progress (2026-12-03): `tools/blender/taxi.py`
  (helpers in `vehicle_lib.py`), references in `.local/reference-images/vehicles/taxi/`, renders and the
  `.blend` in `.local/apocalypse/blender/`. Done: body to the real dimensions, panel gaps, glass, lights,
  grille, bumpers, mirrors, handles, roof light, wheels and wells, interior (seats, dashboard, steering
  wheel, partition); about 33,000 triangles. Open: nose and tail shapes, wheel design, wipers, wear and
  texture bake, detail levels, export to the engine, wrecked variants.
  The hand-built taxi was judged too far from the references (user, 2026-12-03). Found instead: CC
  Attribution vehicle models and scans on Sketchfab, downloadable from the Objaverse mirror
  (`.local/apocalypse/models/`: glb, `sources.md`, renders in `preview/`): a Crown Victoria taxi game prop
  with interior (34k triangles), a town bus with seats, burned-out car scans (3.4k), wrecked and abandoned
  car, van and truck scans. Waiting on the user: use these with author credits?

## Foliage and LOD (2026-12-03)

Far impostors, the impostor bake tool and the LOD priority chain are done (todo_history.md).

- [ ] Check far impostors in the landscape demo on the game PC (not the dev PC): trees past 4 km switch to
  their impostor without a pop, shadows and colour match; the far-block path has not run yet.
- [ ] Check by hand in the editor: Tools > Bake tree impostors (list, bake, rescan); a layer's "Far
  impostors" and "Keep LOD detail"; a prefab mesh's "Own LOD distances" winning over its layer.

## Editor modeling tools (2026-12-01)

The mesh edit mode already has extrude, inset, bevel, loop cut, split edge, delete, duplicate faces,
weld selected, fill, bridge, transform with snapping, UV unwrap/pack and a UV map editor (one mesh at a
time; an object has one Mesh and one Material, no slots). Order agreed: 1, 3, 2, 4.

All four phases are done (2026-12-01; descriptions in todo_history.md). Open:

- [ ] Check by hand in the editor: Combine into mesh (menu, window, undo, save and reload; a combined
  object's prefab output), Merge materials on a textured kit building (atlas size vs. cell clamp, mip
  bleed at a distance), each Mesh tool (undo, save), Mesh boolean.
- [ ] Weld modes for selected vertices (at centre, at last).
- [ ] Combine: cells clamp at the cell size, so a uv range spanning many tiles loses resolution.
- [ ] Knife cuts along a whole plane through the selected faces, not just between the two clicks.
- [ ] Normals are not recomputed after smooth, soft or symmetric moves (as with Transform).
- [ ] Booleans: LOD levels are dropped (the report says so); no Hierarchy context entry; booleans inside
  mesh edit mode (selected faces as the cutter).

## Graphics settings and quality profiles (2026-12-04)

Goal: the options in graphics_settings_research.md as named profiles (Low, Medium, High, plus Reference and
Auto) and one editable Custom profile, chosen in Preferences (project default) and in a bounded in-game
options screen (per player), saved to a file. Research step numbers below refer to graphics_settings_research.md.

Done 2026-12-04 (todo_history.md): project profile with Custom (`GraphicsProfileSettings`,
`ApplyGraphicsProfile`), saved in the project file, Preferences > Rendering (profile, channel sliders, texture
filtering, vsync), vsync in all three game renderers, anisotropic filtering from the profile.

- [ ] **Player file.** Player choice + player Custom in `%LOCALAPPDATA%/<project>/graphics.json` (JSON,
  versioned, unknown keys ignored, values clamped with `GraphicsProfileSettings::Normalize`). Resolve order:
  player file, else project, else Scene. GameBackendCapture ignores the player file unless
  `--graphics-profile <name|file>`, so captures stay reproducible.
- [ ] **Scene setting becomes a cap.** The project profile now replaces `SceneSettings::graphicsQuality.preset`
  outright (Scene profile keeps it). Turn the scene preset into an optional per-scene ceiling ("this scene
  never above Medium shadows") instead.
- [ ] **In-game options screen** (retained UI): same profile dropdown and sliders, bounded by the same limits,
  grouped Display / Graphics / Accessibility; Apply / Revert / Reset; a mark on options needing a restart
  (renderer, MSAA, texture filtering). Writes the player file.
- [ ] **Live texture filtering:** samplers read the level at renderer creation; recreate them on change
  (DX12's is a static sampler in the root signature, so it needs a rebuilt root signature or a heap sampler).
- [ ] **More options into profiles, in research order:** display mode, frame cap, frames queued (step 2),
  FOV, brightness (step 3), effect tiers for AO, clouds, fog, light shafts, particles (step 4). Each one: a
  profile field with bounds, Low/Medium/High values, Preferences + in-game control, the hard-coded value replaced.
- [ ] **Auto profile within limits:** Auto keeps holding the frame-time target but never raises a channel
  above what the player capped.
- [ ] **Check by hand in the editor:** Preferences > Rendering > Graphics Profile (pick each, edit a slider
  -> Custom, Custom from Low, save and reopen the project); the scene inspector's "replaces this preset" note;
  vsync in the standalone game on each backend (frame rate holds at the refresh rate).
