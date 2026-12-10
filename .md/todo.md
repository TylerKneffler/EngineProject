# Todo

Open work only, as checkboxes. Finished items go to todo_history.md; notes, research and plans are in landscape_notes.md, foliage_notes.md, grass_notes.md and engine_notes.md. Code comments that cite "todo.md Foliage Phase N" (the Grass phases were replaced by "Grass to the horizon" on 2026-11-25) or a todo.md section: the open items are here under the same heading, the description in the matching notes file.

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
  probes and groups, spatial manipulators and warp volumes, particle emitters' draw data (32 sites;
  `PrepareTexture` writes), far building meshes.
  - [ ] Left: warp volumes (`GatherOrderedVolumes` via `MapSpatial*` / `SampleSpatialPoint`, 13 a frame;
    `ResolveCameraUsesSourceWarpChart`), particle GPU simulation (`RecordGpuSimulation` writes emitters
    while recording), far building meshes.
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
- [ ] A6 Terrain draws: `PrepareTerrainMaterial` looks up Terrain, TerrainBatchAppearance and TerrainManager
  per terrain draw (~400 a frame), and terrain draws are never retained (~200 rebuilds a pass). A per-cell
  terrain draw record built in prepare when the cell or its paint changes.
  - [ ] Left: terrain draws are still never retained (rebuilt every pass; the stable record pointer allows
    it now); `TerrainFrame::Find` walks `Object::Parent` while recording; the measurement-grid texture
    (debug) is acquired while recording. Record build ~0.25 ms a frame in prepare (290 items): reading the
    layer materials each frame; a revision on Terrain/batch/material fields would make it O(changes).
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
    - `m_warpedRenderMeshes`: prepare retires and rewrites buffers in place that phase 9 draws bind
      (front-half signal is off with warp volumes today). Fix: new buffer each change, packet-held.
    - `m_frameSpatialManipulatorScratch` read live by portal recording: use `RecordingConstants()->manipulators`.
    - Warped buffers and live manipulators: only with portals/warp volumes, where the update keeps
      waiting (`RecordsWithoutFrontHalfWait`).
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

## City scene: Manhattan

Goal: a good base city first: a playable Manhattan, intact and as it stands today, built from open survey data,
dressed with ground, streets, facades, street furniture and LOD from street level to the skyline. The
destruction theming comes later ("Later: the setting" at the end); base work keeps its hooks (a damage state per
building record, road wear, a spare paint layer). Measurements, data sources, the ground paint, road and mesh
stamp plans are in city_notes.md; building design in buildings_notes.md.

### Base city: next, in order (2026-12-01)

1. **Roads finished** ("Road system" below): the city's remaining curb faults (busy junctions, width steps); curb colliders
   walked.
2. **Ground:** paved plazas painted as such (Parks feature codes); textures for asphalt and concrete (plain
   colours today); street-level clutter in the footprint data (kiosks, subway entrances standing in Times Square
   streets); Hudson Yards' rail yard pit.
3. **Buildings:** the piece plan is done (outlines, hollow shells, interiors, floor kits, streaming, the
   building tool's bays, outline and interior modes: 2026-12-03, todo_history.md); next the other kits (6),
   landmarks (11). Towers over 60 m are assembled since 2026-12-07 (below). Follow-ups below.
4. **Streetscape:** species-matched street trees; street furniture as instanced layers (street lights, traffic
   lights and signs at junctions, hydrants, benches, bus shelters, subway entrances, newsstands).
5. **Play:** walkable collision, navigation, player start and routes (12).

- [ ] **Default interiors for every kit building (2026-12-07, branch building-interiors):** done: kit.json
  "interior" (Modular in all 12 kits) is the default, a building's own setting overrides it ("Kit's default"
  -1); new floor kits OfficeTower (meeting rooms, restrooms, offices, pantry, desks, cubicles, elevators) and
  TowerLobby in both settings, elevators on the core in the other floor kits; floor window for furnishings and
  colliders, GPU cull of furnishings past interiorDistance (buildings_notes.md "Default interiors"). Open:
  capture a tower and a street view (rebakes the base far cache); measure interiorDistance 400 m vs the 1000 m
  default on the target machine; hero buildings (own interiors, None where wanted); towers over 60 m and box
  buildings still have none; kits for institutional and industrial (art deco done 2026-12-08: ArtDecoTower; tall post-war on the concrete kits); apocalypse restroom
  stalls; rebake the apocalypse tower far meshes and rebuild the city so pinned "Offices" towers use OfficeTower.

- [ ] **Special towers assembled; art deco kit (2026-12-08, user):** done: the 88 towers over 200 m (plain extruded
  meshes at every distance) are skyline boxes assembled from the tower kits (buildings_notes.md "Art deco towers and
  the special towers"); new kit ArtDecoTower (30 Rockefeller Plaza), setbacks for art deco towers over 120 m; city,
  apocalypse city and road test rebuilt, far meshes rebaked. Open: hero tops for the landmarks (the Empire State
  Building's mast, the Chrysler crown; they end flat now); a limestone texture set for the kit (Concrete034 tinted);
  `manhattan_kits.scene` still holds the old special meshes (stale, see "Building fit faults"); render mode 8
  checked in a wide view only.
- [ ] Fog off in the apocalypse scenes (user, 2026-12-08) showed the harbor water plane (y 0, a mirror) past the
  loaded cells and in Central Park. Cause: captures counted warmup before the far terrain's first node set
  (541 nodes, ~14 s) swapped in; the far terrain itself draws. Fixed: the benchmark residency wait
  (`--wait-for-residency`) also needs every TerrainManager `IsReadyForPlay` (new `terrainReady`); shot.sh passes
  it. Streaky far towers fixed: the stand-in and blockout boxes' weathering noise (0.2-0.8 m octaves) aliased
  into vertical stripes past ~1 km; each octave now fades to its mean by the pixel footprint
  (`WeatheringOctave`, ObjectWeatheringFoliage.hlsli). Flat roofs drew parallel moss/stain stripes (the noise
  took (along the wall, height), constant on a roof): up-facing surfaces use x, z (`WeatheringFace`). Glass towers' clear glass: see buildings_notes.md
  "Clear glass". Open: a shorter first far set (play waits for it, up to the 30 s gate); an access
  violation in one wide capture (GameBackendCapture+0x40cc5, not reproduced on rerun). Intermittent crash in a
  street capture: `TrackBuffer` in the shadow
  deferred culls (`SceneRendering.cpp` runDeferredCulls), not reproduced in 4 reruns.
- [ ] **Building impostors (2026-12-09, user):** cheaper stand-ins that look like the buildings they replace and
  keep players behind windows visible. Plan: [building_impostor_plan.md](building_impostor_plan.md) (review scene
  and `standInMode` override first, then the facade shell R4, measured against today's levels). Next: stage 0
  (measure today's far levels), stage 1 (review scene).
- [ ] **Towers over 60 m assembled; far building fixes (2026-12-07, user report: walls missing, flat far
  copies, buildings flashing in the street):** done: `city_building_archive.py` assembles the skyline towers
  (3,864 of 4,255; GlassTowerContemporary 245, GlassTowerModernist 289, GlassResidential 1,899); their boxes
  stand in from the archive's "Assembled buildings" (to ~6 km) and the new scene layer "Far skyline", drawn only
  past `TerrainObjectLayer::minimumDistance` 5,500 m (new property, per-block skip in both passes). Cause of the
  street flash: `city_kit_test` module towers (no stand-in, popped in with their cells; one on a 3 x 3 m lot in
  a roadbed at (205, -2710)), dropped on assembled lots. Far meshes keep glass as its own surface with the
  kit's clear glass when the building has an interior.
  - [ ] Walk p95 left (DX12, RTX 4090): GPU shadow refreshes (cascades redrawn 4-5 ms on alternate frames,
    0.4 ms between: GPU busy p95 15 ms against median 11); cell unloads (one commit removes ~110 cell
    subtrees in 25-27 ms, 2-3 a walk); furnishing part lists when an interior opens (`DrawParts` 5-10 ms for
    20-44k floor-kit pieces, could go on a job like the shell's).
  - [ ] High loop p95 30 ms (DX12, RTX 4090): scene prepare spikes in frames 1000-1400 (graphics 12 ms,
    commit 12 ms, prefabs 6 ms mean over the worst 90 frames); not looked into yet.
  - [ ] Far meshes show floors through clear glass (2026-12-08, user report: dark far shells hid the
    interiors past 150 m): done in code (`floorLevels`, key revision 3, `TestFarMeshFloors`; buildings_notes
    "Floors behind clear glass"); apocalypse far meshes rebaked and committed (2,727 cells, 2,125 MB, was
    2,194). Checked on the dev laptop (RTX A2000, Vulkan, low preset, 1280x720): Times Square street view,
    far meshes draw (render mode 8 green); floors behind the glass not made out at that size in the fog.
    Open, on the RTX 4090 PC: look at towers 150-400 m away for the floors; bench the walk against
    11.8-12.0 ms / p95 18 ms (DX12); towers may show through between floors (no cores in the far meshes).
    The base city's `.local` far cache rebakes on first run.
  - [ ] Base city far meshes: bake again (shell only) and check captures at Times Square and the Midtown
    walk's end.

### Road system (2026-11-30; phases 1-2 done 2026-12-01)

Proposal in city_notes.md; done parts in todo_history.md (2026-12-03: highways without curbs, gores, grade,
corners computed once, T ends, cross-section preview).
- [ ] City curb faults left: 400 open curb ends not at a highway, and 1,894 m of curb more than 0.5 m inside another curbed bed (589 ends and 5,787 m before cutting; see city_notes "Curb lines: chain, cut, heal", 2026-12-09; `.local/roads/faults/inside.py` measures the metres). Measure with `ROAD_CITY_ROADS` + `ROAD_CURB_DUMP`: export Roads as `lanes|x z ...` and put `#nocurbs ` before uncurbed roads. The remaining kinds:
  - Curbs ending 4-15 m short of a highway's edge (57, from 113 after the 2026-12-09 fix: mostly a road continuing end to end into a narrower ramp, where the curb rightly ends with the road).
  - About 390 cuts are undone because their ends do not heal (the other curb ends 2-6 m away):
    - busy junctions: several roads crossing in one spot, divided roads entering a cross street;
    - two collinear roads end to end with caps (a width step, e.g. x 1,505, z -7,504);
    - a tiny capped road lying over another;
    - shallow grazes where a curve runs just inside a neighbouring bed.
  - Curbs still inside another curbed bed (about 140).
- [ ] Curb build cost: cutting curbs in roadbeds raised the city's curb build from about 55 to about 245 ms (load time). A distance pre-check per span would skip most samples.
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

- [ ] Frame rate in the city: see "Performance: the frame as a pipeline" at the top. Content-side left
  from the 60 fps plan: far meshes shipped with the building archive (not `.local/cache`) once the
  format settles.
- [ ] Phase 1, decals (engine): confirm the mesh-decal design (apocalypse_notes.md), then the Decal
  component and draw path, the terrain drape, the decal atlas tool, the test scene's decal row.
  **Waits until the prefabs (kits, ruins) are done** (user, 2026-12-04).
- [ ] Doors as objects (user, 2026-12-04): kit modules carry their door leaves as prefabs of their own
  (kit.json `doors`, `BuildingAssembly` makes them runtime objects under the building). Open: a door
  component (open/close, interact) and, for the city's archive buildings (instances, not objects),
  promoting the doors near the player to objects.
- [ ] Road kit follow-ups (RoadKit parts, anchors, groups and scattered rows done 2026-12-03): colliders
  on kit items; a moving benchmark; the row properties checked by hand in the inspector.
- [ ] Building fit faults (user, 2026-12-03), what is left (windows cut at top and bottom, buried bases and
  mismatched heights were fixed 2026-12-05, todo_history.md "2026-12-06"):
  - the intact kit city is stale: `Scenes/City/manhattan_kits.scene` and `world_kits.objects` predate the
    one-bay tower pieces (towers drawn as strips with sky between). The apocalypse scene lays its kit
    buildings out afresh on every build; for the kit city run `python tools/city_kit_test.py` (it rewrites
    `manhattan_kits.scene`; user to decide);
  - one-bay tower pieces are about four times the tower modules: frame cost to measure on a quiet machine.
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
- [ ] Combined prefabs (user, 2026-12-07: "street lamps, lights etc. should be 1 object with a combined
  mesh"). Audit done (apocalypse_notes.md "Prefab parts and scene objects"): already so. Every street
  prefab is one object with one atlas-baked mesh per level and no Light; only booth, shelter and vehicle
  glass (alpha blend) is a second part, and parts are shared scene-wide (`SharedPrefabParts`), so no
  prefab makes objects per placement and merging changes ~0 objects. The per-placement objects are
  streamed colliders, one object per collider per placement near the camera (Midtown loop: ~590
  enabled + ~580 disabled). Proposed, for the user to pick:
  - engine (built 2026-12-07, todo_history.md "Compound colliders built"): `TerrainObjectLayer` collider streaming makes one static body per (layer, collider square)
    with a compound of the placements' boxes (RigidBody already builds box compounds,
    `PrepareBoxesAndTriangles`) instead of an object each: ~1,170 objects on the loop down to ~100
    (~50 enabled; offline estimate). About 200 lines and a unit test; a hit then reports the square's object, not the prop
    (a child-index to placement map if gameplay needs the prop);
  - content: sidewalk sheds collide as a solid 2.9 x 3.7 x 3.5 m box (you cannot walk under them;
    39 % of the loop's colliders): a deck-only box instead; roof units and water tanks (20 %) without
    colliders if roofs are out of reach;
  - optional: glass baked opaque into the body atlas for vehicles and booths (~95 shared objects
    city-wide; loses see-through windows).
- [ ] Remodelling in Blender beyond vehicles (apocalypse_notes.md "Remodelling in Blender", order to
  confirm): street furniture, facade kit detail pieces, roof props and furniture, landmarks.
- [ ] Phase 3, the setting's kits: ruined copies of the facade kits under `Assets/Apocalypse/Kits`,
  overgrowth overlays, the setting's object archive pointed at them.
- [ ] Phase 4, ground and overgrowth. Done 2026-12-03: overgrowth layers along every road
  (`tools/apocalypse_overgrowth.py`: 102k trees, 274k bushes, 914k weed patches in the setting's object
  archive); the setting's ground materials (`tools/apocalypse_ground.py`: cracked asphalt Asphalt021,
  stained paving, weathered curb); dust haze through the height fog with light shafts (the physical sky's
  aerial perspective off). Open: lushness paint, dead trees, rubble, ivy on facades (agent at work).
- [ ] City on the dev laptop (RTX A2000 Laptop, 4 GB; 2026-12-08): at the default preset the Times Square
  view runs out of video memory (`vkAllocateMemory(static geometry)` / `(scene capture)`, VkResult -2) in
  2 of 3 Vulkan captures; the low preset (`ENGINE_QUALITY_PRESET=3`) runs. After such a failed frame the
  game crashes tearing the scene down (`Scene::~Scene` -> `Component::~Component` erasing from the
  scene's component snapshot cache, `TerrainBatchAppearance` destructor): the failure is now logged
  ("[Game] simulation frame failed"), the teardown crash is not fixed.
- [ ] Building decay follow-ups (first decay tier done 2026-12-03): flat roofs come out almost all moss;
  broken and boarded windows.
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

### Bridges (plan: `bridges_plan.md`, 2026-12-10)

- [ ] Phase 1, deck spans on a Road (no carve, no paint, no grade crossing; deck mesh, collider, markings);
  test road over the kit street's channel in `apocalypse_test.scene`; RoadSystemTests cases.
- [ ] Phase 2, RoadKit on decks (abandoned traffic and wrecks on a test bridge).
- [ ] Phase 3, approaches: embankment and viaduct ramps, piers.
- [ ] Phase 4, Manhattan's crossings (`tools/apocalypse_bridges.py`) joining the city to the outskirts roads.
- [ ] Phase 5, the outskirts' own crossings (parametric girders and trusses).
- [ ] Phase 6, setting state (damage, roadblocks), far meshes, perf pass.
- [ ] Outskirts: far canopy for the land beyond the 3 km belt; secondary roads if wanted.

## Foliage and LOD (2026-12-03)

Far impostors, the impostor bake tool and the LOD priority chain are done (todo_history.md).

- [ ] Check far impostors in the landscape demo on the game PC (not the dev PC): trees past 4 km switch to
  their impostor without a pop, shadows and colour match; the far-block path has not run yet.
- [ ] Check by hand in the editor: Tools > Bake impostors (list, bake, rescan; Impostor component
  inspector: presets, layouts, round-trip and undo); a layer's "Far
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
