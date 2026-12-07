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
apart drift ~3 %), then `python .local/apocalypse/bench/stages.py tag ...`. Read inventory:
`ENGINE_RECORDING_READ_AUDIT=<file>` (run-time scene reads during recording, with call sites) and
`python tools/recording_reads.py [--stage back|front] [--type T] [--lines] [--audit file]` (source scan). Both
counts must reach zero for a half before that half may overlap anything. Images: capture A/B, unchanged but
wind.

- [x] Stage 1, the inventory (2026-12-06; engine_notes.md "Recording read audit"): 888 scene reads in the
  recording sources (back half 270, front half 616), 8,429 accessor calls a frame at run time. 6,900 of them
  were one lookup now carried on the draw (`PreparedDraw::objectMesh`); left ~1,530.

**A. Recording reads only its packet.** Base-engine changes; each lands alone, keeps the image, and lowers the
two tool counts.
- [ ] A1 Frame constants in the packet, filled at the end of prepare: `Scene::settings` (60 sites), mode2D,
  elapsed time, frame index, profiling flag; the camera (pose, projection, near/far, orthographic: 33 sites;
  `Camera::GetViewMatrix` writes the transform's lazy world cache during recording); the terrain manager's
  render parameters (27 members, ~420 lookups a frame from the terrain material path and the virtual texture).
  - [x] Settings, resolved quality and elapsed time (2026-12-06): `SceneRenderer::FrameConstants` in the
    packet, filled in `TakeNativeRenderPacket`; `FrameSettings()` / `FrameQuality()` / `FrameElapsedTime()`
    read it while recording, including in the pass's worker jobs (`JobScheduler::ContextScope`, an
    inherited context pointer), and the live scene elsewhere. Image and time unchanged.
  - [x] mode2D and the camera snapshot (2026-12-06): `FrameConstants::cameras` (game and editor camera:
    view, embedded-warp and 2D views, projection inputs, pose) captured in `TakeNativeRenderPacket`;
    `Camera::RenderProjectionMatrix` is shared, so the projection is bit-identical. No transform writes
    from the camera while recording.
  - [x] Terrain manager parameters (2026-12-06): `TerrainManagerFrame` (Frame/SceneTerrainFrame.h) per
    manager, with the macro colour map and trail bindings fetched once at capture; draws find theirs by
    walking parent pointers. ~410 `GetComponentInParent<TerrainManager>` a frame gone. Still live: the
    long-range sun shadow map (`GetSunShadowMap` follows the view's sun direction; with A6).
  - [ ] Frame index, profiling flag, structure revision (few reads; with B1).
- [ ] A2 Lists collected in prepare, not in `Render`: lights (`RealtimeLightingPipeline::CollectLights`), light
  probes and groups, spatial manipulators and warp volumes, particle emitters' draw data (32 sites;
  `PrepareTexture` writes), far building meshes.
  - [x] Lights, probes, particles (2026-12-06): `RealtimeLightingPipeline::Snapshot` (both charts) and
    per-view `Select`; `LightProbeSnapshot` (`LightProbeSnapshotTests`: bit-identical to the old scan);
    `ParticleFrame` (records, batches, fluid samples, GPU emitters, textures). All in `FrameConstants`.
  - [ ] Left: warp volumes (`GatherOrderedVolumes` via `MapSpatial*` / `SampleSpatialPoint`, 13 a frame;
    `ResolveCameraUsesSourceWarpChart`), particle GPU simulation (`RecordGpuSimulation` writes emitters
    while recording), far building meshes.
- [ ] A3 UI: `UIRenderer::Render` and `UILayout::Resolve` walk Canvas/UIObject/UIText while recording (~540
  lookups a frame). Resolve the layout in prepare into a UI draw list that the overlay pass replays.
  - [x] Game overlay (2026-12-06; engine_notes.md "Plan A3"): `UI::UIDrawList` (Core/UI/UIDrawList.h: NDC
    vertices, segments with shared texture owners and font/image pipeline) built by
    `SceneRenderer::PrepareUiOverlay` in `PrepareFrame` (owner thread, before the read audit), replayed by
    `RecordUiOverlay` in `RecordFrame`, pipelined and serial alike: the B1 special case (UI recorded on the
    owner in prepare) is gone. Editor Game view (play pipeline) builds before its passes and replays after.
    `Scene::PrepareNativeUiLayout` and its stored layout removed. Recording-time UI reads 495 → 0 a frame.
  - [ ] Left: in-scene UI (editor Scene view with `sceneViewUiOverlay`, Game view without the overlay
    pipelines, immediate `Render3D`) still builds and replays inside the camera pass on the owner thread
    (`UIRenderer::Render`); nothing records it off the owner today. Text layout (wrap, glyph quads) is
    rebuilt every frame as before; a per-text cache keyed on text, font, size and rect if it shows up.
  - [x] Found and fixed (2026-12-06): `RecordFrame` with parallel shadow recording skipped the camera pass
    when the shadow job had already finished at the split check (`wait_for(0) == ready` → only
    `shadowJob.get()`), meant for a failed shadow pass. Tiny scenes (ui_test, pong) recorded no camera
    pass in most frames (serial runs lost their UI that way before A3; likely also the blank `a1tm` bench
    run). The branch now records the camera after `shadowJob.get()`.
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
  - [x] Steps 4-5 (2026-12-06): `MeshRenderState` (Components/Mesh/MeshRenderState.h; `Mesh::RenderState()`,
    keyed on revisions, buffers, instance data/blocks/source and the resident levels 0..2) on every frame item
    and prepared draw; the packet holds the states (`meshStates`, replaces `meshBuffers`). The back half and
    the shadow pass read no Mesh (recording_reads.py back-half Mesh count 86 → 0); still reached through the
    state: instance data scratch (pool handle, slices, selection buffer) and block data revisions.
- [ ] A5 Materials and textures: material records (155 reads in the front half) resolved per material
  revision in prepare (`m_renderMaterialCache` exists), so recording reads records only. `Texture::Prepare` /
  `GetGraphicsTexture` at record time become texture handles resolved in prepare; the packet keeps the GPU
  textures alive across the next prepare's streaming swap.
  - [x] Material records (2026-12-06; engine_notes.md "Plan A5"): `MaterialRenderRecord` per material, rebuilt
    in prepare when its key changes; frame items and prepared draws carry it, the packet holds the records and
    through them the GPU textures. Recording reads no Material (source scan front 155 → 23, all
    `PrepareTerrainMaterial`; back 8 → 0); owner checks in `ResolveMaterialRecord` /
    `ResolveMaterialShaderSource` removed (run-time OwnerCheck 14.4 → 3.0 a frame).
  - [x] Texture handles: material, sprite, particle, light cookie/IES and skybox textures resolved in prepare
    (`FrameConstants::sky`, `photometry`); skybox and environment lighting resolved in prepare (`CaptureSky`).
  - [x] Recording-time writes moved: `Material::shaderError` reported to the renderer and applied in the next
    prepare; skybox members (`ResolveSkyboxTexture`) and `UpdateEnvironmentLighting` run in prepare only.
  - [ ] Left: `PrepareTerrainMaterial`'s material reads and measurement-grid texture (with A6); the per-frame
    live-field hash in the record key exists because writers skip `MarkConfigurationDirty` (GrassField
    `castsShadows`/`shader` every frame): make them dirty the material, then key on the revision only.
    `RequestGraphicsFootprint` calls in recording stay (A7 "texture footprints").
- [ ] A6 Terrain draws: `PrepareTerrainMaterial` looks up Terrain, TerrainBatchAppearance and TerrainManager
  per terrain draw (~400 a frame), and terrain draws are never retained (~200 rebuilds a pass). A per-cell
  terrain draw record built in prepare when the cell or its paint changes.
  - [x] Terrain draw records (2026-12-06; engine_notes.md "Plan A6"): `TerrainDrawRecord`
    (Frame/TerrainDrawRecord.h) per terrain item, built in prepare (`HoldFrameTerrainRecords`), kept while
    its bytes are unchanged, held by the packet (`terrainRecords`: layer arrays and paint map owners).
    `PrepareTerrainMaterial` reads only the record, the packet's `TerrainManagerFrame` and the pass flags.
    Midtown run-time audit 331 → 27 reads a frame (terrain 304 → 0); images unchanged but wind.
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
  - [x] First steps (2026-12-06; engine_notes.md "Plan A7, first steps"): shadow content checks read the
    packet's items (they hashed an empty list in the game: designed refreshes back, +1.4 ms shadow pass);
    recording with a packet never prepares; object upload buffers grow only in recording (packet's
    `renderObjectSlotCount`); shader-source counts per pass; shader caches locked where preparation
    touches them.
  - [x] Packet fields (2026-12-06): frame serial and slot (`FrameSerial()` / `FrameSlot()`), material
    preparation serial, the manipulator list; the material cache prune runs in the camera pass on the
    packet's live-material set; `OnObjectsClearing` only requests the LOD-history clear (atomic flag).
    Midtown 18.5 mean after these (17.99 the run before; inside today's noise band, recheck at B1).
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
  - [x] Threading landed (2026-12-06): the simulation thread prepares frame N (game camera and UI overlay
    taken there), a recording job records it while update N+1 runs, the next update starts at the camera
    pass's front-half signal (phase 6), the window thread presents one frame later. Project setting
    `gamePipelinedFrame` (Preferences "Pipelined frame", on by default), `ENGINE_PIPELINED_UPDATE=0/1`
    overrides; editor edit mode and setting-off stay serial. 3 recording slots when pipelined.
  - [x] Checks: Midtown dx12 full loop, grass_test/spin_test Vulkan, `ENGINE_MESH_STATE_VERIFY=1` 0
    mismatches (phase 6 and after recording), no crashes; ref views match a4s (wind only).
  - [x] Fence debug mode `ENGINE_PIPELINE_FENCE_LOG=1` (`[PipelineFence]` per site: calls, in flight, ms).
  - [x] Removed (now probes): `TerrainManager::Update` (-1.2 ms), `TerrainObjectLayer::Update` (-1.4 ms).
    Midtown A/B pairs: 18.96/18.76 serial vs 17.01/16.79 pipelined mean (-1.9 ms; median 17.45 vs 15.4-15.9).
  - [ ] Remaining fences: non-retired `Scene::RemoveObjects`, `Scene::FenceBackgroundWork`,
    `GrassBlades::Update` (dirty branch only: GPU blade field buffer read by camera batching). The commit
    and retired removals wait only for live-scene recordings since B3 (2026-12-06); the front-half wait
    is gone since B2a.
  - [x] Empty commits skip the fence (2026-12-06): a commit with no queued mutations, additions, removals
    or pending starts neither waits nor releases the registry's retired lists. Midtown: 2 of 3 commits
    empty; fence wait 2.3 → 1.1 ms, update 6.7 → 5.7 ms, frame unchanged (interleaved pairs 17.72/18.07
    always-fence vs 18.45/18.20): the frame is recording (10.6) + prepare (6.3) in sequence, the update
    already hidden behind the back half. Prepare beside recording (B2) is the next frame-time gain.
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
    - [x] Native frame buffers (light, bone, cluster, portal aperture, grid and skybox constants): done
      2026-12-06. Preparation swaps only the bones into the members (`SelectNativeFrameBuffers`, its slot),
      the packet carries that slot's bone buffer (`FrameConstants::boneBuffer`, bound through
      `RecordingBoneBuffer()`), and recording swaps in the rest for its own slot
      (`ActivateNativeFrameBuffers` from `SelectRenderPassBuffers`). Preparation no longer resets
      `m_frameLightCount`. Ref views match b2front (wind only); Midtown 17.3 ms median (noise).
    - [x] Render spatial index: two, by frame serial parity (`SpatialIndex(serial)`); each diffs the
      slot bounds against its own last update (2026-12-06).
    - [x] Early camera occlusion: two slots by serial parity (`EarlyOcclusion(serial)`) under
      `m_earlyCameraOcclusionMutex`; `EndNativePacketRecording(packet)` joins the packet's slot, prepare
      joins only a build reading its live items; `m_preparedCameraOcclusionView` behind a mutex.
    - `m_warpedRenderMeshes`: prepare retires and rewrites buffers in place that phase 9 draws bind
      (front-half signal is off with warp volumes today). Fix: new buffer each change, packet-held.
    - `m_frameSpatialManipulatorScratch` read live by portal recording: use `RecordingConstants()->manipulators`.
    - [x] `m_retiredMaterialShaderPipelines` and `m_retiredShadowTextures`: `RetireRenderResource` and
      the take under `m_retiredRenderResourcesMutex` (2026-12-06).
    - Warped buffers and live manipulators: only with portals/warp volumes, where the update keeps
      waiting (`RecordsWithoutFrontHalfWait`).
    - [x] Scene retired buffers: recording pushed into `Scene::m_retiredRenderBuffers` (cluster growth,
      `RetireSceneBuffer`) beside the update's retire/take; now `Scene::QueueRetiredRenderBuffer` and
      `m_retiredBuffersMutex` (2026-12-06).
    - `m_activeFrameUploadContext` and statistics (`m_frameLightCount`, ...): stats only, per-pass pointer.
    - `m_preparedCameraOcclusionView`: written in phase 3, read by the next prepare: fine only while
      prepare starts after the front-half signal.
    - Already safe: packet-moved items and records, prepare-only caches (static items, terrain records,
      slots, lookups), recording-only caches under the recording mutexes. Outside the renderer:
      `PreparePrefabInstances` edits live `InstanceData` in place (`VerifyPacketInstanceData` detects it).
  - [x] B2b front half, Mesh (2026-12-06): phase 5 (`prepareItem`, `BindObjectGeometry` and the shadow
    path that duplicated it, `ResolveObjectPipeline`, projected-size and solid-blocker tests, debug
    heat/density, texture footprints) reads `MeshDrawConfig::front` (placement, wind, shadow proxy,
    formats, counts, deformation buffers, instance-source bounds/UV scale) and `MeshRenderState`
    (buffers, LOD levels, instance data and blocks). The UV-scale cache the footprints filled while
    recording is now filled in preparation. Front-half source scan 353 → 153 reads (Mesh 231 → 31: the
    occluder build). `ENGINE_MESH_STATE_VERIFY=1` 0 mismatches (Midtown loop, ref views); ref views
    match a6 (wind only).
  - [x] Terrain sun shadow map captured in preparation (`TerrainManagerFrame::sunShadow`, owner held by
    the packet) for the frame's sun; recording no longer calls `GetSunShadowMap`. The other TerrainManager
    "reads" in the scan are the packet's `TerrainManagerFrame` (same member names).
  - [x] Occluder CPU geometry (2026-12-06): `Frame/OccluderGeometry.h` (positions and triangle indices,
    occlusion-cache revision, back-faces flag), copied once per mesh in preparation
    (`SceneRenderer::HoldFrameOccluders`, kept while the mesh's CPU/authored revisions and source vectors
    are unchanged, dropped 240 frames after its last use), held by the packet (`occluders`) and pointed to
    by `FrameRenderItem::occluder`. `BuildCameraOcclusionBuffer` rasterizes only these (building boxes and
    terrain surfaces); the `ENGINE_VISIBILITY_OCCLUSION_MESHES=1` instanced-placement path still reads
    live meshes (A/B only). Midtown: 471 meshes, 15 MB, occlusion counts unchanged, build 0.67 → 0.52 ms,
    loop median 16.9 ms (b2b 16.6, noise). landscape_demo Vista: ~4 MB; renders the same (wind and clouds
    only).
  - [x] Item values recording read from live objects (2026-12-06): object layer (LOD scale, detail cost
    weight), BakedLightingData values and sprite colour are copied onto the frame item every frame
    (`RefreshFrameItemValues`, cached items too); the visibility funnel reads `meshConfig.front`.
    Remaining scan hits checked: Camera/Scene/Environment/Texture are fallbacks for packet-less renders,
    owner-thread prepare-end code (`StartPreparedCameraOcclusion`, `CaptureSky`) or debug paths (trace,
    DRED tags, heat names, verifiers); Sprite getters return constants; SpatialManipulator reads only run
    with manipulators, where the front-half signal is already withheld (keep the wait then);
    `ENGINE_VISIBILITY_OCCLUSION_MESHES=1` (A/B) still reads live meshes (keep the wait then too);
    `ENGINE_WIND_FRAME_STEP` reads the live frame index (capture override only).
  - [x] Front-half wait can be dropped (2026-12-06): `SceneRenderer::RecordsWithoutFrontHalfWait` (not
    with manipulators or `ENGINE_VISIBILITY_OCCLUSION_MESHES=1`), `ENGINE_FRONT_HALF_WAIT=0`. Without the
    wait: ref views match (wind only), `ENGINE_MESH_STATE_VERIFY=1` 0 mismatches and 0 instance data
    edited in place. Alone it gained nothing: preparation still harvested the recording first, so
    only the update overlapped it (B2a was not in effect).
  - [x] B2a in effect (2026-12-06): the prepare step prepares the next frame first and harvests after
    (`ENGINE_PREPARE_BESIDE_RECORDING=0`: old order; harvest first anyway with portals/warp volumes).
    Backend per-slot state recording uses outside the renderer (persistent instance pool and batches,
    automatic instancing) follows `IGraphicsContextFactory::GetRecordingFrameSlot/Serial` (set by each
    pass), not the prepared slot that `BeginRecording` advances. The harvested frame keeps its scene
    snapshot. Midtown DX12 medians: old order 16.6 / 16.9, prepare beside 16.2 / 16.2 / 16.2, plus no
    front-half wait (now the default) 15.5 / 15.7 ms. Ref views wind-only, verifiers clean.
    Now the simulation thread is the bound: update 8.1-8.3 + prepare 6.0 ms. The update was 5.2 ms when
    it did not overlap the recording: CPU contention (job workers, memory) to find with B3, then C2/C3.
- [ ] B3 Hand-over and pacing: a one-deep queue between simulation, recording and the render thread with
  back-pressure (no stage two frames ahead); per-stage busy and idle time in the bench (`stage_idle_ms`), so
  the limiting stage is one number per frame.
  - [x] Stage numbers (2026-12-06): `stage_{simulation,recording,render,gpu}_{busy,idle}_ms` and
    `limiting_stage` in frames.jsonl (simulation = update + prepare work without the recording waits),
    `recording_slot_wait_ms`, `render_submit_wait_ms`, `recording_wall_ms`; `.local/apocalypse/bench/stages.py`.
    Midtown: simulation limits 70 % of frames, GPU 14-19 %, recording 11-18 %.
  - [x] Fair job loops (2026-12-06): a worker joins the urgent loop first, else the open loop with the
    fewest workers (`ENGINE_JOB_LOOP_FAIR=0`: first listed). Recording ~0.4 ms shorter, frame within noise.
  - [x] Commit fence (2026-12-06): the update was bimodal (2.5 vs 10-12 ms): structural commits
    (`CommitPendingObjectChanges`) and retired removals waited for the recording in flight, 2.6 ms a frame
    on average. Recording reads only its packet now (the last live read, the SpatialManipulator list in
    `SelectRenderPassBuffers`, reads the packet's), so `Scene::FenceLiveRenderReaders` waits only for a
    recording that still reads the live scene (portals, warp volumes, `ENGINE_VISIBILITY_OCCLUSION_MESHES=1`);
    non-retired removals and background fences still wait. `ENGINE_LIVE_READER_FENCE=all`: old waits.
    Midtown DX12 pairs: 13.19 / 13.25 ms vs 16.43 / 15.44 (p95 23.7 vs 28-31). Packet verifier: 0 instance
    data edited in place. Ref views: no object missing; road detail sharper and one shadow edge softer than
    with the old waits (streaming/shadow cache state at the capture frame?), not explained yet.
  - [ ] One-deep queue/back-pressure between the stages as written above (no stage two frames ahead).
- [ ] B4 Input latency. Decided (user, 2026-12-06): late-latch the camera (newest mouse/camera input re-read
  just before recording; other input stays one frame later). Was: one more frame between input and image. The camera in
  the packet (A1) can be re-read from the newest input just before recording (late latch) for mouse look.
  - [x] Late latch (2026-12-06): `Components/Camera/CameraLateLatch.h` (interface a look controller
    implements; `FirstPersonController` does, its look math split into a side-effect-free
    `ComputeLook`); `SceneRenderer::LateLatchCamera` turns the packet's camera snapshot just before
    recording launches (start of the next update, its input current) and restarts the prepared early
    occlusion build with the latched view (the old one is joined as `superseded`). Only for the camera's
    own view (no warp volumes, not 2D, target look). `ENGINE_CAMERA_LATE_LATCH=0` off (A/B),
    `ENGINE_CAMERA_LATE_LATCH_LOG=1` logs the added turn and skip reasons. spin_test `--look-yaw 20`
    (`--warmup 600`: the scripted click must land after the scripts start): every frame latched, mean
    turn 2.85° = the next update's.
  - [ ] Not checked: physical mouse feel in Game.exe (user); occlusion adoption after a latch in a scene
    with a look-controlled camera and occlusion (Midtown's camera is a path camera, never latched).
- [ ] B5 Editor: Play uses the same stages; edit mode keeps the serial path (UI code mutates the scene at any
  time).

**C. Each stage shorter, on more cores.**
- [ ] C1 Recording in parallel: with no scene access left, no recording mutex to share. The camera pass in
  parallel sections (draw preparation, batching, hoisted groups with a fast path for unchanged batches,
  colour draws into per-chunk command packets replayed in order); each shadow cascade its own job.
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
  - [x] `BuildingFarMeshes::Run`: building index and per-cell lists rebuilt only when the BuildingAssembly
    list or the enabled set changes, object lookups only after the list changed (2026-12-06). Frame within
    noise (12.69 vs 12.50 / 12.83 ms); ref views wind only.
  - [x] `Texture::StreamFrame`: the per-texture demand pass runs on the render jobs, counts gathered after
    it in registry order (2026-12-06; `ENGINE_TEXTURE_STREAM_PARALLEL=0` serial). prepare_assets 0.68 →
    0.42 ms, scene_prepare -0.3-0.5 ms; frames 12.17 / 11.75 vs 11.89 / 12.16 ms (noise), all runs of the
    session now under 12.5 ms median. Ref views wind only.
  - [ ] Frame items updated on change instead of walked.
- [ ] C3 Update: terrain streaming decisions (`TerrainManager::Update` ~1 ms, far objects 0.75) as a job that
  publishes add/remove requests; physics `PrepareStep` only for bodies marked changed; worker-safe component
  updates in larger parallel segments. Building colliders: each near building builds an ~18k-triangle mesh
  collider (`EnsureBody` + `PrepareStep` ~7 % of the thread); box shapes for walls and floors need a user
  decision.
  - [x] Physics body check in parallel (2026-12-06): `PrepareStep` asks each body read-only on job workers
    (`RigidBody::CheckBodyUnchanged`, `NeedsTransformSync`) and runs `EnsureBodyIfChanged`/sync serially only
    for the bodies that need it (`ENGINE_PHYSICS_PARALLEL_CHECK=0` = serial). Midtown DX12: `physics_setup_ms`
    0.70 -> 0.16, `simulation_update_ms` 3.25 -> 2.65; PrepareStep 7.2 % -> 2.5 % of the sim thread.
  - [x] Near terrain object layers cached (2026-12-06): `UpdateNearObjects` keeps the loaded cells'
    `TerrainObjectLayer` children (`m_nearLayers`), rebuilt when the layer component revision or the loaded
    cells change, instead of walking every child of every loaded cell each frame. Midtown DX12 (2 pairs vs a
    baseline exe): `simulation_update_ms` 2.58 -> 2.04, `update_objects_ms` 1.37 -> 0.94,
    `stage_simulation_busy_ms` 9.6 -> 9.0 (medians); frame median ~0.1 ms lower (11.6 ms). Ref views unchanged.
  - [ ] Left: streaming decisions as a job; building collider shapes (user decision).
- [ ] C4 Allocations: `operator new` is 5.3 % of the simulation thread (per-frame vectors and maps,
  `PreparedDraw` construction); frame arenas for recording scratch.
- [ ] C5 Less loaded: hierarchical far city. Far-mesh cells merged again per ring (256 m → 1 km → 4 km),
  holding the stand-in boxes (63k, always loaded), road kit items and street trees past their near range,
  baked with the city; ~570k placements a frame are tested only to be rejected. Design and stages:
  city_notes.md "Hierarchical far city (C5)".
  - [x] Stage 1 merged (2026-12-06): road kit items listed per 256 m square near the camera only
    (`nearCell` / `nearMargin` in road_kit.json; `ENGINE_SHARED_PARTS_NEAR=0` old path). Midtown DX12 pairs
    15.61 / 15.46 ms vs 16.01 / 16.46, instances submitted 459k vs 658k, tile prepare 0.78 vs 0.99 ms; ref
    views differ by wind only. Pop-in (2026-12-06): 12 consecutive-frame pairs along the loop
    (`--capture-every 50 --capture-burst 2`) show motion edges only, no object appearing or vanishing.
- [ ] C6 DX12 leftovers: shadow batches kept 720 frames create buffers for each new key while streaming
  (`PersistentInstanceBatches::Acquire` ~2.7 %); texture creation is committed (`D3D12TextureFactory::Create`
  2 %, placed like buffers).

**D. GPU and render thread** (once A-C bring the CPU stages to ~8-9 ms, the GPU's 8.3 ms is next).
- [ ] D1 GPU-driven submission: ExecuteIndirect draws (command = draw CBV, visible-list SRV, VBV, IBV, indexed
  args; one call per pipeline/texture run) and bindless textures (indices with the object data); on Vulkan a
  bindless table and one per-frame constant ring in place of `VulkanTextureSystem::Bind` /
  `SetConstantBuffer` hashing (~40 % of its render thread). Render thread 4.7 → ~2 ms, smaller recording.
  Staged design: engine_notes.md "D1 GPU-driven submission".
  - [x] Stage 1, fewer and cheaper binds (2026-12-06, branch pipeline-d1): one packet command per instance
    draw (`IGraphicsContext::SubmitInstanceDraw`), DX12 draw-state filter during packet replays, batched
    buffer keep-alive. `ENGINE_D1=0` (or `ENGINE_PACKED_INSTANCE_DRAWS` / `ENGINE_DX12_DRAW_STATE_CACHE` /
    `ENGINE_DX12_BATCHED_RETAIN=0`) for the old path.
  - [x] Stage 1 checked and merged (2026-12-06): Midtown DX12 pairs 15.50 / 15.23 ms vs `ENGINE_D1=0`
    15.64 / 15.67, render thread 6.0 vs 6.9 ms, GPU unchanged; ref views with MSAA off and 4x differ by wind
    only; Vulkan grass_test renders normally.
  - [x] landscape_demo ForestEdge on DX12 (2026-12-06): on vs `ENGINE_D1=0` differs exactly as much as two
    runs with D1 on (30.8 % of pixels, run-to-run variation), so D1 adds nothing.
  - [ ] Not checked: editor Game/Scene view on DX12.
  - [ ] Stage 2 ExecuteIndirect runs, stage 3 bindless textures (DX12), stage 4 Vulkan bindless table and
    constant ring, stage 5 retained command records.
- [ ] D2 GPU time: exclusive stage timing (a barrier between stages, A/B only) to split the 8.3 ms;
  depth-only shadow pipelines for opaque casters; static shadow cascades cached; far-mesh glass (94 of 115
  far-mesh draws are glass materials; merging them needs a user decision); render scale and upscaling on
  Vulkan.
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
- [ ] Remodelling in Blender beyond vehicles (apocalypse_notes.md "Remodelling in Blender", order to
  confirm): street furniture, facade kit detail pieces, roof props and furniture, landmarks.
- [ ] Phase 3, the setting's kits: ruined copies of the facade kits under `Assets/Apocalypse/Kits`,
  overgrowth overlays, the setting's object archive pointed at them.
- [ ] Phase 4, ground and overgrowth. Done 2026-12-03: overgrowth layers along every road
  (`tools/apocalypse_overgrowth.py`: 102k trees, 274k bushes, 914k weed patches in the setting's object
  archive); the setting's ground materials (`tools/apocalypse_ground.py`: cracked asphalt Asphalt021,
  stained paving, weathered curb); dust haze through the height fog with light shafts (the physical sky's
  aerial perspective off). Open: lushness paint, dead trees, rubble, ivy on facades (agent at work).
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
