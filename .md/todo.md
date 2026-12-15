# Todo

Open work only, as checkboxes. Finished items go to todo_history.md; notes, research and plans are in engine_notes.md and the research files. Project work (LandscapeCity, NonEuclidean, MMD) is tracked in each project repository's own `.md/todo.md`.

## Screen-space ray tracing and camera effects (started 2026-12-14, engine_notes.md)

- [ ] Screen-space reflections, continue (first version in, engine_notes.md). Done 2026-12-14: hit
  confidence fade (behind-surface tolerance plus depth-edge factor) against banding below an object's base,
  roughness cone blur (5 taps), rough fade from 0.8 x max roughness. Open: check DX11/DX12 on screen;
  measure the 1080p cost on road_test with the GPU idle (the 2026-12-14 runs, +1.5 to +2.7 ms on RTX 4090,
  ran beside a game and do not count); glass; temporal accumulation of the jittered trace.
- [ ] DX12 depth of field costs 2.5 ms against Vulkan's 0.45 ms on grass_test 1080p (RTX A2000 Laptop).
  Suspected cause: depth went to SRV and back per pass; Compose now transitions it once for TAA, DOF and
  motion blur (2026-12-14). Measure DX12 against Vulkan to confirm.
- [ ] Screen-space indirect light, continue (first version in 2026-12-15, engine_notes.md): check on DX11, on
  terrain and foliage, under camera and object motion (lag, noise), and the editor's inspector fields and undo.
- [ ] Specular occlusion (in 2026-12-15) is not judged by eye. 8-bit skies now give environment reflections (they
  were decoded wrongly until 2026-12-15); `river_alcove_4k.exr` and hdri_showcase are not rechecked.
- [ ] Depth of field drops small blurs when Max Blur is large: `DepthOfFieldPS` starts its spiral at
  `maxRadius^2 / (2 x samples)` pixels (0.5 at the default 1 %, 9-14 at 4-5 % of 720p), so a 2-3 px circle of
  confusion gets no samples and stays sharp. Belongs with the half-resolution, tile max-CoC version.
- [ ] The shadow refresh blend is timed in frames (`ENGINE_SHADOW_BLEND_FRAMES`, 20): a quick jump at high frame
  rates. Time it in seconds.
- [ ] Moving shadows (history, 2026-12-15): bench the LandscapeCity streets with traffic and people, where many
  casters move at once (`shadow_moving_regions`, `shadow_cpu_ms`; `ENGINE_SHADOW_MOVING_FRAMES=0` is the old
  way).
- [ ] `GameBackendCapture` on Vulkan stops after about 190 captures in a row (`--capture-every 1`, 640x360):
  `vkAllocateMemory(scene capture)` returns -2. DX12 is fine.
- [ ] SSR leaves thin bright streaks beside the cubes' reflections on a smooth metal floor (roughness 0.25,
  lighting_showcase copy, 2026-12-15).
- [ ] Local reflection probes, continue (first version in 2026-12-15, lighting.md 2): check the editor's bake,
  gizmo, inspector and undo on screen; check DX11; bake on DX12; leave objects that are not static out of a bake;
  a test.
- [ ] The sky is missing for the first ~80 ms of play: turning on texture streaming decodes it again.
- [ ] Contact-hardening shadows, continue (in since 2026-12-15, lighting.md 4): look at near terrain and trees in
  LandscapeCity once its `ObjectSurface.hlsli` override is merged; check the inspector and project settings on screen.
- [ ] Split `Object.hlsl`'s `PSMain` into compile-time variants (terrain against everything else first, then
  subsurface), so that they compile side by side and each is smaller: it is one entry point, which fxc (DX11)
  compiles on one thread for minutes after a shader edit, whatever the core count (all recorded shaders took 255 s
  on 2026-12-15, after the shadow loops and `g_noTerrain` cuts). Needs a pipeline per variant on
  the three backends, the draw's choice of it (watch batching and state changes), the Vulkan shader list in
  `CMakeLists.txt`, `tools/shader_hash_compare.py`, and the projects' shader overrides. `PSFoliageMain` is the precedent.

## Performance: the frame as a pipeline (full CPU and GPU use)

User, 2026-12-06: "I want to make use of my full cpu/gpu and right now we arn't. whatever base engine changes
are required should be in the plan". Target: 80+ fps (12.5 ms) in the apocalypse city on this dev PC, judged
on the DX12 Midtown loop. Earlier steps (60 fps and 80 fps plans, 2026-12-05/06: DX12 gap, arenas, cull job
tables, retained batches, parallel draw preparation, update cuts, job loops) are in todo_history.md
"2026-12-06"; measurements in engine_notes.md from "80 fps plan, step 1" to "Recording read audit".

**Where the frame goes today** (DX12 Midtown, 600-frame pairs, 2026-12-06): 16.1 ms median, ~17.5 ms mean.
The simulation thread runs update 3.3 + scene prepare 4.9 + recording 9.0 ms one after the other, while the
render thread (4.7 ms), the GPU (8.3 ms) and 30 of 32 hardware threads mostly wait. Culling is not the
problem (0.15 % of loaded triangles are drawn); the frame is a serial chain. Goal: frame time = the longest
stage, not the sum: ~9.5 ms after A+B, less after C and D (estimates until measured).

**Tools.** Bench: `sh .local/apocalypse/bench/ab80.sh tag:dx12[:ENV=..] ...` in interleaved pairs (runs minutes
apart drift ~3 %), then `python .local/apocalypse/bench/stages.py tag ...`. Since 2026-12-07 a run is 1800 frames and the view
cycles normal / triangles / cost heat map, 2 s each (`GameBackendCapture --render-mode-cycle -1,5,3
--render-mode-seconds 2`, `render_mode` per frame); stages.py's table uses the normal view's frames and
adds a frame/GPU line per view (`CYCLE=` keeps the normal view throughout). Read inventory:
`ENGINE_RECORDING_READ_AUDIT=<file>` (run-time scene reads during recording, with call sites) and
`python tools/recording_reads.py [--stage back|front] [--type T] [--lines] [--audit file]` (source scan). Both
counts must reach zero for a half before that half may overlap anything. Images: capture A/B, unchanged but
wind.

**A. Recording reads only its packet.** Base-engine changes; each lands alone, keeps the image, and lowers the
two tool counts.
- [ ] A1 Frame constants in the packet, filled at the end of prepare: `Scene::settings` (60 sites), mode2D,
  elapsed time, frame index, profiling flag; the camera (pose, projection, near/far, orthographic: 33 sites;
  `Camera::GetViewMatrix` writes the transform's lazy world cache during recording); the terrain manager's
  render parameters (27 members, ~420 lookups a frame from the terrain material path and the virtual texture).
  - [ ] Frame index, profiling flag, structure revision (few reads; with B1).
- [ ] A2 Lists collected in prepare, not in `Render`: lights (`RealtimeLightingPipeline::CollectLights`), light
  probes and groups, particle emitters' draw data (32 sites;
  `PrepareTexture` writes), far building meshes.
  - [ ] Left: particle GPU simulation (`RecordGpuSimulation` writes emitters while recording), far building
    meshes.
- [ ] A3 UI: `UIRenderer::Render` and `UILayout::Resolve` walk Canvas/UIObject/UIText while recording (~540
  lookups a frame). Resolve the layout in prepare into a UI draw list that the overlay pass replays.
  - [ ] Left: in-scene UI (editor Scene view with `sceneViewUiOverlay`, Game view without the overlay
    pipelines, immediate `Render3D`) still builds and replays inside the camera pass on the owner thread
    (`UIRenderer::Render`); nothing records it off the owner today. Text layout (wrap, glyph quads) is
    rebuilt every frame as before; a per-text cache keyed on text, font, size and rect if it shows up.
- [ ] A4 Mesh render state, the largest piece: the back half reads 27 Mesh members (instance ranges, blocks,
  data and buffer, LOD band, bounds, flags), the front half 58. `Mesh` publishes an immutable
  `MeshRenderState`, replaced when its configuration or geometry revision changes; frame items hold it and
  the packet keeps it alive. Instance arrays copy-on-write (a streaming edit makes a new array; the packet
  keeps the old one). Back-half members first (they gate B1).
  - Design (2026-12-06, back half): (1) `ENGINE_MESH_STATE_VERIFY=1` comparing state with the live mesh, and
    recording_reads.py also counting `objectMesh->`, `policy->`, `GetRuntimeLodMesh(`. (2) Instance blocks
    copy-on-write: `m_instanceBlocks` as `shared_ptr<const vector>`, `SetInstanceBlocks` publishes a new
    `InstanceData` stub instead of `MarkDirty()` in place (check `lodIdentity`-keyed maps). (3)
    `MeshDrawConfig` (~96 B POD on `FrameRenderItem`/`PreparedDraw`, filled every frame on the cache-hit
    and publish paths): `instanceLodBand`, `handoverRole`, grass shadow budget, shadow bounds, transition
    width, padded bounds, policy fields (cullAfterLastLod, finalLodCullDistance, screen LOD pixels,
    aggregate bounds). Scalars need this, not revisions: grass, LOD profiles and part draws write them
    without `MarkConfigurationDirty`, and prepare writes `usesGrassShadowBudget` on LOD meshes
    (SceneRendererFramePreparation.cpp ~599, ~618). (4) `MeshRenderState` (immutable, `shared_ptr<const>`,
    rebuilt on configuration/geometry/CPU-geometry/instance revision): per level vertex/index buffer owners,
    counts, stride, ranges, bounds; instanced/blocks/morph flags; instance data and blocks; no pointer back
    to a Mesh (runtime LOD meshes are destroyed on replace). Items carry a raw pointer; the packet holds the
    states (replaces the per-item `meshBuffers`). (5) Switch the back-half sites, then the tool's back-half
    Mesh count reaches 0; `SceneReadAudit::Note` in Mesh getters for the run-time check.
- [ ] A5 Materials and textures: material records (155 reads in the front half) resolved per material
  revision in prepare (`m_renderMaterialCache` exists), so recording reads records only. `Texture::Prepare` /
  `GetGraphicsTexture` at record time become texture handles resolved in prepare; the packet keeps the GPU
  textures alive across the next prepare's streaming swap.
  - [ ] Left: `PrepareTerrainMaterial`'s material reads and measurement-grid texture (with A6); the per-frame
    live-field hash in the record key exists because writers skip `MarkConfigurationDirty` (GrassField
    `castsShadows`/`shader` every frame): make them dirty the material, then key on the revision only.
    `RequestGraphicsFootprint` calls in recording stay (A7 "texture footprints").
- [ ] A7 Renderer state with one owner each. Prepare and recording share `SceneRenderer` members: the spatial
  index and bounds cache (rebuilt in `PrepareSpatialBounds`, queried by `Render`), the static item cache,
  retained draws, the persistent instance pool and batches, the frame upload buffers
  (`SelectNativeFrameBuffers`), texture footprints. Each is built in prepare and handed over in the packet
  (spatial index: two alternating copies or an immutable snapshot) or owned by recording. Written down as a
  table in `SceneRenderer.h`, asserted by thread in debug builds.
  - [ ] Next: warped buffers retired and held by the packet; occlusion view snapshot (B2: written by
    recording, read by the next prepare); early occlusion job in the packet (B2); packet-owned
    `FrameUploadContext`; double-buffered spatial index; texture swap off the recording path. Old list:
    material cache prune into recording; warped buffers retired and held by the packet; occlusion
    view snapshot and LOD-history clear flag; early occlusion job in the packet; packet-owned
    `FrameUploadContext`; double-buffered spatial index; texture swap off the recording path. Found on the
    way: recording writes `Material::shaderError` (SceneRendererMaterialShaders.cpp) and the skybox
    texture members (`ResolveSkyboxTexture`).
- [ ] A8 Lifetime: after A1-A7 the packet holds no component pointers (object ids for diagnostics only), so a
  commit in the next prepare may destroy objects; GPU buffers and textures stay alive through the packet
  (`meshBuffers`) until the render thread releases it.

**B. The stages run beside each other.**
- [ ] B1 Recording on its own thread; the next update starts once the front half is done, beside the back
  half and the shadow pass (needs A1, A2, A4 back half, A7). About −3 ms. Replaces the shelved experiment in
  git stash "2.8 pipelined recording experiment" (its fences were needed only because state was shared;
  findings in todo_history.md "2026-12-06").
  - Approach (2026-12-06): restore the stash's threading (recording thread, `Scene::FenceRenderReaders`
    in commits, immediate removals, background fences, `TerrainManager::Update` and
    `TerrainObjectLayer::Update`; window thread one frame later) and land it with every fence, then
    remove fences as their mutations become safe. In the experiment the streaming fences made the update
    wait out the whole recording (no gain). What they protect: cell meshes and runtime LOD meshes
    replaced in place (`StoreRuntimeLod` destroys the old level: A4 `MeshRenderState` holds buffer
    owners), instance blocks (A4 copy-on-write), occluder CPU vertices read by the occlusion build (the
    crash in the experiment: occluder geometry into the state too). A debug mode that logs which fence
    would have waited, and on what, lists the remaining ones; commits stay fenced (they run in prepare,
    after recording, in B1).
  - [ ] Remaining fences: non-retired `Scene::RemoveObjects`, `Scene::FenceBackgroundWork`,
    `GrassBlades::Update` (dirty branch only: GPU blade field buffer read by camera batching). The commit
    and retired removals wait only for live-scene recordings since B3 (2026-12-06); the front-half wait
    is gone since B2a.
  - [ ] Occluder CPU vertices: not moved into the state; the early occlusion build stays inside the front
    half (an unadopted job is joined before the signal), which is the fence for them.
  - [ ] Known gaps: a resize or render-scale change between prepare and record records one frame at the
    old size; the recording read audit also counts the concurrent update's reads (audit with
    `ENGINE_PIPELINED_UPDATE=0`).
- [ ] B2 The front half packet-only too (A3, A5, A6, rest of A4): update + prepare of frame N+1 beside
  recording of frame N. Frame ≈ max(update + prepare 8.2, recording 9.0).
  Two parts (2026-12-06 Midtown: update ~5.7, prepare ~6.3, recording ~10.6): B2a prepare N+1 beside
  recording phases 6-9, B2b the front half (phases 1-5) reads only the packet so the update stops waiting
  ~4 ms for the front-half signal. Both are needed for the gain.
  - [ ] B2a shared state, written by prepare and read by phases 6-9 (map 2026-12-06; SR = Passes/
    SceneRendering.cpp, SFP = Frame/SceneFramePreparation.cpp, SRFP = Frame/SceneRendererFramePreparation.cpp):
    - `m_activeFrameUploadContext` and statistics (`m_frameLightCount`, ...): stats only, per-pass pointer.
    - `m_preparedCameraOcclusionView`: written in phase 3, read by the next prepare: fine only while
      prepare starts after the front-half signal.
    - Already safe: packet-moved items and records, prepare-only caches (static items, terrain records,
      slots, lookups), recording-only caches under the recording mutexes. Outside the renderer:
      `PreparePrefabInstances` edits live `InstanceData` in place (`VerifyPacketInstanceData` detects it).
- [ ] B3 Hand-over and pacing: a one-deep queue between simulation, recording and the render thread with
  back-pressure (no stage two frames ahead); per-stage busy and idle time in the bench (`stage_idle_ms`), so
  the limiting stage is one number per frame.
  - [ ] One-deep queue/back-pressure between the stages as written above (no stage two frames ahead).
- [ ] B4 Input latency. Decided (user, 2026-12-06): late-latch the camera (newest mouse/camera input re-read
  just before recording; other input stays one frame later). Was: one more frame between input and image. The camera in
  the packet (A1) can be re-read from the newest input just before recording (late latch) for mouse look.
  - [ ] Not checked: physical mouse feel in Game.exe (user); occlusion adoption after a latch in a scene
    with a look-controlled camera and occlusion (Midtown's camera is a path camera, never latched).
- [ ] B5 Editor: Play uses the same stages; edit mode keeps the serial path (UI code mutates the scene at any
  time).

**C. Each stage shorter, on more cores.**
- [ ] C1 Recording in parallel: with no scene access left, no recording mutex to share. The camera pass in
  parallel sections (draw preparation, batching, hoisted groups with a fast path for unchanged batches,
  colour draws into per-chunk command packets replayed in order); each shadow cascade its own job.
  - Profile (2026-12-07, RTX 4090, DX12 Midtown, recording threads' own samples,
    `.local/routes/fly/c1/render_profile.txt`): camera pass ~7.9 ms: `SceneInstanceBatching::Prepare` 17 %,
    group gather 14 %, job waits 10 %, `TrackBuffer` 6.6 %, instance tile preparation 5 %, PreparedDraw
    resize/value-init 4.4 %, submit 4-5 %. Shadow pass ~6.8 ms: `DirectionalShadowSubmission::Submit` 29 %,
    cascade preparation 16 % (caster signature walks 15 %), batching 17 %, persistent batch `Acquire` 14 %.
  - [ ] The shadow cost is the hoisted culls' serial replay: 1.2-1.8 ms for ~630-790 groups (~2 us each)
    after a 0.15 ms parallel gather; deferred culls 0.15 ms. The replay builds batches and calls
    `PersistentInstanceBatches::Acquire` under the shared recording lock (the camera pass takes it too).
    Next: per-item results (deferred cull slots, counters) and a lock per batch key, so the replay runs on
    the jobs; then the same for the camera pass's group loop.
    - [ ] Shadow replay on the jobs (2026-12-08, written, not yet benched on the RTX 4090): items whose batches all
      exist (gather lookup) and belong to no other item replay in parallel into their own results (counters via
      `SceneRenderer::t_passTimingsOverride`, culls, draws on `GroupGather`), merged in item order; `Acquire`
      takes the recording lock only to create or retire buffers (`createLock`); backends opt in with
      `SupportsConcurrentMappedWrites` (DX12, Vulkan; not DX11). `ENGINE_PARALLEL_SHADOW_REPLAY=0` serial,
      `ENGINE_SHADOW_REPLAY_LOG=1` logs items / parallel / ms every 60th pass. RTX A2000 laptop, DX12 Low,
      Midtown: 96-100 % of items parallel, replay 0.6-2.8 ms for 440-1,500 items vs serial 0.8-5 ms (one 27 ms
      lock wait); whole-frame A/B unusable there (GPU ~240 ms a frame at render scale 0.5, was 12.7 on
      2026-12-07: likely video memory since the far-mesh rebake; not checked). Next: interleaved pairs on the
      RTX 4090 (`shadow_record_ms`, `shadow_submission_ms`), shadow image A/B, then the camera pass's group loop.
- [ ] C2 Prepare: streaming off the frame's path (scene prepare p95 9-11 ms, mean 1.3 ms over median: commit
  p95 4.8, graphics preparation 3.4, prefabs 2.0). Building assembly, door spawning, shared-part merges, road
  kit geometry, far-mesh cells, prefab instancing (`PreparePrefabInstances`) and texture publishing /
  `StreamFrame` / committed texture creation build on workers into finished results; the frame applies what
  is ready, O(changes), and never `wait()`s. Written, to verify: unloaded far-mesh cells retire their
  futures (`BuildingFarMeshes::RetireFinishedJobs`). Frame items updated on change instead of walked (1.3 ms).
  - Profile after B3 (2026-12-06, Midtown, `.local/routes/profile_sim.py --route "" --frames 1000`): the
    simulation thread is 63 % `PrepareRenderFrame` (scene_prepare 8.3 ms mean, 7.0 median), 27 % update.
    Inside prepare: frame items 21 % (`FillMeshDrawConfig` 5.6 % of it memory latency over every mesh,
    `HoldFrameMeshState` 2.1, vector growth 1.7, `GetObjectId` 1.5), `Texture::PublishQueued` 10 %
    (`StreamFrame`'s walk over every texture 4.6 % self, mip-tail uploads 3.8, `PollUploads` 1.3),
    `PreparePrefabInstances` 6.1 (string-keyed map lookups of the periodic full checks),
    `BuildingFarMeshes::Run` 4.9, material records 4.4 (live-field hash per material), terrain records
    3.0, UI overlay draw list 3.2, `GameBenchmark::CollectScene` 2.8 (bench only).
  - Spike frames left (`scene_prepare_ms` > 12, ~8 % of frames, frame p95 ~21 ms): frame items +4 ms
    (instances updated 84 vs 4), graphics +3 (`SharedPrefabParts::Attach` creating a new shared part loads
    its material and textures in place, 130 ms over the loop; `DrawParts` 107; colliders), commit +2.4,
    prefabs +1.5, update +1.8.
  - Checked, no gain (2026-12-07): new shared parts (`SharedPrefabParts::Attach`, ~500 a loop, 100 ms) are
    mostly `Material::LoadFromFile` (75 ms: texture lookups 44, parse 29). Memoizing `Texture::Acquire`'s
    `PathKey` (`std::filesystem::absolute`) and sharing the parsed material tree instead of a deep copy
    changed nothing measurable: ~0.1 ms a call, the multi-ms maxima are preemption. Reverted.
  - Spike frames now (frame > 18 ms, ~8 %): simulation busy 20 vs 9 ms, of it graphics +2.9 (`BuildingAssembly`
    607 ms a loop: furnishing draws, `DrawParts` ~1 ms a build, colliders 7 builds up to 30 ms, shadow
    proxy), update +2.4, prefabs +1.8, commit +1.7, items +1.1; recording +4 beside it.
  - [ ] One bench run (of ~25 on 2026-12-07) failed at 9 s, during loading: "Game benchmark failed: Access
    violation - no RTTI data!" (MSVC `__non_rtti_object`: `typeid`/`dynamic_cast` of a dangling polymorphic
    object, e.g. a deleted component in an object's list, `ComponentRegistry::Refresh`). Not reproduced in 13 more.
    `ENGINE_CRASH_FIRST_CHANCE=1` now writes a dump and stack for the first caught access violations; run with it
    when hunting.
  - Checked, no gain (2026-12-07): render-slot lookups on the workers first (misses added serially after):
    `prepare_items_ms` -0.05..0.1 ms, in noise. Reverted.
  - Simulation-thread profile after these (2026-12-07, Midtown loop, 38k samples): frame items 20.7 %
    (incl. helping the parallel passes), `Texture::PublishQueued` 8.3 (StreamFrame 6.9, mip tails 3.0),
    material records 6.3 (now parallel), `TerrainManager::Update` 6.3, terrain records 4.8
    (`BuildTerrainDrawRecord` 3.8), UI overlay draw list 4.4 (the FPS overlay), `operator new` 4.4 (spread:
    largest a per-frame material set in `PrepareRenderFrame` 0.7), `GetObjectId` 2.7 (fixed above),
    `__std_fs_get_stats` 1.7 (once-a-second file stamps: `PrefabLod::LevelCount` 0.5, prefab path resolving
    for spawned doors 0.9), bench `CollectScene` 3.4.
  - Checked, no gain (2026-12-07): `PreparePrefabInstances` regroups every placement through string maps on
    each frame a layer's build resumes (8 % of the simulation thread in a profile, 3.4 of it map lookups).
    Keeping the grouping across resumes cut it to 3.2 % in the profile, but in two bench pairs only
    `prepare_prefabs_ms` mean moved (0.55/0.56 vs 0.63/0.65; medians, frame equal). Reverted (it held
    placement pointers across frames).
  - [ ] Frame items updated on change instead of walked (now ~1.55 ms). Left: the item copy (~2,300 large
    records a frame), the render-slot pass (0.44 ms, a hash lookup per item), validation (0.24, parallel).
    Approach (user, 2026-12-07): a dirty list. Components that change a frame item's inputs (transform,
    mesh, material, visibility, LOD) put its slot on the list; prepare rewrites only those records and keeps
    the rest from the last frame (records stay in place, keyed by a stable slot, so the render-slot hash
    lookup goes too). A/B switch to the full walk; check records are equal in both modes over a loop.
    - [ ] Stage 2: push-style dirty marking (transform, mesh, material, visibility, LOD) instead of the
      polled test, and the per-frame refresh only for marked items (the refresh rewrites every record today:
      fades, material flags, mesh state); then double-buffered records so unchanged ones are not copied.
- [ ] C3 Update: terrain streaming decisions (`TerrainManager::Update` ~1 ms, far objects 0.75) as a job that
  publishes add/remove requests; physics `PrepareStep` only for bodies marked changed; worker-safe component
  updates in larger parallel segments. Building colliders: each near building builds an ~18k-triangle mesh
  collider (`EnsureBody` + `PrepareStep` ~7 % of the thread); box shapes for walls and floors need a user
  decision (hybrid, done below).
  - Where `TerrainManager::Update` goes now (2026-12-07, Midtown loop on Vulkan, temporary section
    timers, per call during the loop): ~1.9-2.0 ms = distant terrain (`UpdateArchiveMap` → `UpdateFarTerrain`)
    1.4 (node installs 1.0 at ~2.8 nodes a frame, selection 0.27, build preparation 0.07), `StreamCells` 0.35-0.46
    (`TrimMemoryBudget` 0.24: `GetMemoryUsage` walks every far node's mesh though the budget subtracts them
    again), far objects 0.08-0.11, near objects 0.02-0.05. Per distant node install: geometry 0.04, ready
    (`CreateBuffer`/`OnAfterDeserialize`) 0.14 ms; near leaves and object creation are the rest.
  - [ ] Left: near leaf installs on Vulkan (~0.3 ms, no worker vertex buffers there); 72 % of collider
    triangles are walls with window or door openings (would need per-piece box decomposition); A/B timing of
    C3 on the fast machine.
- [ ] C4 Allocations: `operator new` is 5.3 % of the simulation thread (per-frame vectors and maps,
  `PreparedDraw` construction); frame arenas for recording scratch.
- [ ] C5 Less loaded: hierarchical far city. Far-mesh cells merged again per ring (256 m → 1 km → 4 km),
  holding the stand-in boxes (63k, always loaded), road kit items and street trees past their near range,
  baked with the city; ~570k placements a frame are tested only to be rejected. Design and stages:
  city_notes.md "Hierarchical far city (C5)".
- [ ] C6 DX12 leftovers: shadow batches kept 720 frames create buffers for each new key while streaming
  (`PersistentInstanceBatches::Acquire` ~2.7 %); texture creation is committed (`D3D12TextureFactory::Create`
  2 %, placed like buffers).
  - Checked on the Midtown loop (2026-12-07, DX12, 600 frames): recording over 18 ms in 6 frames only; the
    shadow cascades are already staggered (cascade 0 every frame, 1-3 never together: masks 1/9/5/3). The slow
    frames are simulation-bound: the 30 slowest `scene_prepare_ms` average 18.8 vs 4.9 ms calm, spread over
    graphics +4.9, update objects +2.5, commit +2.5, prefabs +2.3, assets +1.2, items +1.1 (150-360 instanced
    items updated vs ~7). Batch buffer creation does not show in them; left until a profile names it.

**D. GPU and render thread** (once A-C bring the CPU stages to ~8-9 ms, the GPU's 8.3 ms is next).
- [ ] D1 GPU-driven submission: ExecuteIndirect draws (command = draw CBV, visible-list SRV, VBV, IBV, indexed
  args; one call per pipeline/texture run) and bindless textures (indices with the object data); on Vulkan a
  bindless table and one per-frame constant ring in place of `VulkanTextureSystem::Bind` /
  `SetConstantBuffer` hashing (~40 % of its render thread). Render thread 4.7 → ~2 ms, smaller recording.
  Staged design: engine_notes.md "D1 GPU-driven submission".
  - [ ] Not checked: editor Game/Scene view on DX12.
  - [ ] Stage 2 ExecuteIndirect runs, stage 3 bindless textures (DX12), stage 4 Vulkan bindless table and
    constant ring, stage 5 retained command records.
- [ ] D2 GPU time: exclusive stage timing (a barrier between stages, A/B only) to split the 8.3 ms;
  depth-only shadow pipelines for opaque casters; static shadow cascades cached; far-mesh glass (94 of 115
  far-mesh draws are glass materials; merging them needs a user decision); render scale and upscaling on
  Vulkan.
  - RTX A2000 Laptop, Midtown loop, 2026-12-07, frame / GPU medians: Vulkan default 76.1 / 74.4 ms,
    Vulkan Low 68.5 / 66.7, DX12 default 33.8 / 34.1, DX12 Low (`ENGINE_QUALITY_PRESET=3`, render scale 0.5)
    12.6 / 12.7 (p95 15.0). Only `DX12GameRenderer` implements `ApplyRenderScale`: Vulkan draws full size
    whatever the preset says. Vulkan ambient occlusion is 20.6 ms against 0.5 on DX12 (terrain 18.6 vs 12.2):
    look at the Vulkan AO pass first.
  - [ ] Vulkan render thread still ~3 ms over DX12: the rest of D1 stage 4 (bindless table, constant ring).
- [ ] D3 Spare GPU time under the target goes to quality through scene settings (render scale, shadow and
  view distances, near distance of the far meshes), not left idle.

Order: A1, A2, A7 → A4 back half → B1 (first measured overlap) → A3, A5, A6 → B2, B3 (B4 decided) → C1, C2 →
D1, then C3-C6 and D2 as the profile says.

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

## Project split leftovers (2026-12-14, project_split.md)

- [ ] The engine's GitHub history holds 29.8 GB of LFS data (3.6 GB also in LandscapeCity; the rest is mostly
  old apocalypse terrain versions found nowhere else). Deferred (user, 2026-12-14). It is in `main`'s own
  history, so removing branches and tags frees nothing: it takes a full backup, a history rewrite, and
  deleting and recreating the GitHub repository, then new engine pins in the projects.

## Static objects (2026-12-15, engine_notes.md)

- [ ] Ordinary objects with an uneven scale: transform normals by the cofactor matrix, as instances do
      (`ObjectVertex.hlsli`, `worldNormal`). Curved meshes are shaded wrongly until then, and change when batched.

## MMD import (moved into the engine 2026-12-15)

- [ ] Check the PMX import dialog by hand in the Assets panel (settings UI, validation). The command-line import
  (`Editor.exe --import-model <file.pmx> <dest>` with `--pmx-*` flags) works.
